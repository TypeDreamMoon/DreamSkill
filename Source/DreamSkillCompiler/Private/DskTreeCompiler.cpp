// Copyright DreamMoon. All Rights Reserved.

#include "DskTreeCompiler.h"

#if DSK_WITH_TREE && WITH_EDITOR
#include "AssetRegistry/AssetRegistryModule.h"
#include "DreamSkillTreeBridge.h"
#include "DstDriver.h"
#include "HAL/FileManager.h"
#include "Misc/FeedbackContext.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "StateTree.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectHash.h"
#endif

namespace UE::DreamSkill::Compiler
{
	FString SkillTreePackage(const UDreamSkillSet& Set, const FString& Folder)
	{
		return Folder / (TEXT("ST_") + Set.SetId.ToString() + TEXT("_") + Set.Fingerprint);
	}

#if DSK_WITH_TREE && WITH_EDITOR
	namespace TreeCompiler
	{
		namespace Dst = UE::DreamStateTree::Compiler;

		static bool Emit(const UDreamSkillSet& Set, const FString& PackageName, FString& Text, TArray<FIssue>& Issues)
		{
			TArray<FName> States = { TEXT("Idle"), TEXT("Hit"), TEXT("Recover"), TEXT("Dead") };
			TMap<FName, const FDreamSkillAction*> Actions;
			TArray<FName> Slots;
			Set.Skills.GetKeys(Slots);
			Slots.Sort(FNameLexicalLess());
			for (const FName Slot : Slots)
			{
				for (const FDreamSkillAction& Action : Set.FindSkill(Slot)->Actions)
				{
					const FString Key = Slot.ToString() + TEXT(".") + Action.Id.ToString();
					if (Key.Len() >= NAME_SIZE)
					{
						Issues.Add(FIssue{ Set.SourceFile, { TEXT("DSK7201"), TEXT("Action path exceeds the engine name limit."), {} } });
						return false;
					}
					const FName Name(*Key);
					States.Add(Name);
					Actions.Add(Name, &Action);
				}
			}

			// Selection consults the host's single winner. No trigger, window or priority
			// evaluation is copied into the tree. The task consumes that selection once.
			Text = FString::Printf(TEXT("StateTree(Name=\"%s\", Schema=Component)\n{\n")
				TEXT("    Parameters = { FString DreamSkillFingerprint = \"%s\"; }\n    State Root {\n"),
				*PackageName.RightChop(6), *Set.Fingerprint);
			TSet<FGuid> Ids;
			TMap<FName, TSet<FName>> EdgeNames;
			const auto Destination = [&States](FName Key) { return Key == TEXT("End") || States.Contains(Key); };
			for (int32 Index = 0; Index < Set.Routes.Num(); ++Index)
			{
				const FDreamSkillRoute& Route = Set.Routes[Index];
				const auto& Edge = Route.Edge;
				const FDreamSkillAction* Source = Actions.FindRef(Route.From);
				if (!Route.StableId.IsValid() || Ids.Contains(Route.StableId) || Edge.Id.IsNone() || Edge.Trigger.IsNone()
					|| !States.Contains(Route.From) || Route.From == TEXT("Dead") || EdgeNames.FindOrAdd(Route.From).Contains(Edge.Id)
					|| !Destination(Edge.Target) || (!Edge.Fallback.IsNone() && !Destination(Edge.Fallback))
					|| (!Edge.Window.IsNone() && (!Source || !Source->FindWindow(Edge.Window))))
				{
					const FString Message = FString::Printf(TEXT("Invalid or duplicate linked route %d (%s.%s)."),
						Index, *Route.From.ToString(), *Edge.Id.ToString());
					Issues.Add(FIssue{ Edge.SourceFile.IsEmpty() ? Set.SourceFile : Edge.SourceFile,
						{ TEXT("DSK7202"), Message, { 0, 0, FMath::Max(1, Edge.SourceLine), 1 } } });
					return false;
				}
				Ids.Add(Route.StableId);
				EdgeNames.FindChecked(Route.From).Add(Edge.Id);
				Text += FString::Printf(
					TEXT("        // Route %s\n        State Try_%d {\n")
					TEXT("            if DreamSkillChosen(Edge = %d)\n")
					TEXT("            do DreamSkillRoute(Edge = %d)\n")
					TEXT("            -> Root on Succeeded\n            -> TreeFailed on Failed\n        }\n"),
					*Route.StableId.ToString(EGuidFormats::Digits), Index, Index, Index);
			}

			// Reselect from the actual host state, including external stops and asynchronous
			// resolutions. This takes one transition per observer rather than one per pair.
			TSet<FName> Leaves;
			for (const FName State : States)
			{
				const FString Action = State.ToString();
				const FString Base = Action.Len() + 24 < NAME_SIZE ? TEXT("Observe_") + Action.Replace(TEXT("."), TEXT("_"))
					: TEXT("Observe_State_") + FString::FromInt(Leaves.Num());
				FString Leaf = Base;
				for (int32 Suffix = 1; Leaves.Contains(FName(*Leaf)); ++Suffix)
				{
					Leaf = Base + TEXT("_") + FString::FromInt(Suffix);
				}
				Leaves.Add(FName(*Leaf));
				Text += FString::Printf(
					TEXT("        State %s {\n            if DreamSkillObserving(Action = \"%s\")\n")
					TEXT("            do DreamSkillRoute(Action = \"%s\")\n            -> Root on Tick\n        }\n"),
					*Leaf, *Action, *Action);
			}
			Text += TEXT("    }\n}\n");
			return true;
		}

		static bool Usable(const UStateTree& Tree, const UDreamSkillSet& Set)
		{
			return Tree.IsReadyToRun() && UDreamSkillTreeBridge::MatchesFingerprint(&Tree, Set.Fingerprint);
		}

		static void Detach(UStateTree& Tree)
		{
			UPackage* Package = Tree.GetPackage();
			// -game and -server can build transient test trees in an editor binary.
			// They do not own an editable asset registry.
			if (GIsEditor) { FAssetRegistryModule::AssetDeleted(&Tree); }
			UE::StateTree::Compiler::RenameObjectToTransientPackage(&Tree);
			Package->SetDirtyFlag(false);
		}

		static bool Diagnostics(const Dst::FDstFileResult& Result, TArray<FIssue>& Issues)
		{
			for (const auto& Message : Result.Diagnostics.GetDiagnostics())
			{
				const FString Full = Message.Hint.IsEmpty() ? Message.Message : Message.Message + TEXT(" ") + Message.Hint;
				if (Message.Severity == UE::DreamStateTree::Lang::EDstSeverity::Error)
				{
					const auto& S = Message.Span;
					Issues.Add(FIssue{ Message.FilePath, { Message.Code, Full, { S.Offset, S.Length, S.Line, S.Column } } });
				}
				else
				{
					UE_LOG(LogTemp, Display, TEXT("%s(%d,%d): %s %s"), *Message.FilePath,
						Message.Span.Line, Message.Span.Column, *Message.Code, *Full);
				}
			}
			return Result.Succeeded();
		}
	}
#endif

	bool BuildSkillTree(const UDreamSkillSet& Set, const FString& Folder, bool bSave, UStateTree*& Out, TArray<FIssue>& Issues)
	{
		auto Reject = [&](const TCHAR* Code, FString Message)
		{
			Issues.Add(FIssue{ Set.SourceFile, { Code, MoveTemp(Message), {} } });
			return false;
		};
#if DSK_WITH_TREE && WITH_EDITOR
		using namespace TreeCompiler;
		static bool bBuilding = false;
		if (!IsInGameThread() || bBuilding) { return Reject(TEXT("DSK7203"), TEXT("Build route trees serially on the game thread.")); }
		TGuardValue<bool> Guard(bBuilding, true);
		FString Error;
		if (!Set.Validate(Error)) { return Reject(TEXT("DSK7204"), MoveTemp(Error)); }
		const FString PackageName = SkillTreePackage(Set, Folder.IsEmpty() && !bSave ? FString(TEXT("/Game/DreamSkillPreview")) : Folder);
		FString Filename;
		if (Set.Fingerprint.IsEmpty()
			|| !PackageName.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) || PackageName.Len() >= NAME_SIZE
			|| !FPackageName::IsValidLongPackageName(PackageName)
			|| !FPackageName::TryConvertLongPackageNameToFilename(PackageName, Filename, FPackageName::GetAssetPackageExtension()))
		{
			return Reject(TEXT("DSK7205"), TEXT("Expected a fingerprinted set and a destination under /Game."));
		}
		for (const TCHAR Ch : Set.Fingerprint)
		{
			if (!FChar::IsHexDigit(Ch)) { return Reject(TEXT("DSK7205"), TEXT("Expected a hexadecimal set fingerprint.")); }
		}

		const FString Name = FPackageName::GetShortName(PackageName);
		const FString ObjectPath = PackageName + TEXT(".") + Name;
		FString Text;
		if (!Emit(Set, PackageName, Text, Issues)) { return false; }
		const FString Origin = TEXT("DreamSkill/Routes/1/") + Set.SourceFile;
		const FString Source = FPaths::ProjectDir() / TEXT("DreamSkillGenerated") / (Name + TEXT(".dtr"));
		Dst::FDstBuildOptions Options;
		Options.bGenerate = false;
		Options.bSave = false;
		Options.Roots.Add(FPaths::GetPath(Source));
		Options.OverrideAssetPath = bSave ? ObjectPath :
			TEXT("/Temp/DreamSkill/") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("/Routes.Routes");
		if (!Diagnostics(Dst::BuildDstText(Source, Text, Options), Issues)) { return false; }

		constexpr const TCHAR* OriginKey = TEXT("DreamSkill.RouteSource");
		constexpr const TCHAR* HashKey = TEXT("DreamSkill.RouteEditorHash");
		if (bSave)
		{
			UPackage* Existing = FindPackage(nullptr, *PackageName);
			const bool bFile = IFileManager::Get().FileExists(*Filename);
			// A failed first build may leave an empty, clean package behind.
			const bool bOccupied = Existing && (Existing->IsDirty() || FindObjectWithOuter(Existing));
			if (bOccupied || bFile || FPackageName::DoesPackageExist(PackageName))
			{
				if (bFile && (!Existing || !Existing->IsFullyLoaded()) && (!Existing || !Existing->IsDirty()))
				{
					Existing = LoadPackage(nullptr, *PackageName, LOAD_NoWarn | LOAD_Quiet);
				}
				UStateTree* Previous = Existing ? FindObject<UStateTree>(Existing, *Name) : nullptr;
				auto Conflict = [&](const TCHAR* Reason)
				{
					return Reject(TEXT("DSK7206"), FString::Printf(TEXT("Refusing to overwrite %s (%s)."), *ObjectPath, Reason));
				};
				if (!bFile || !Previous) { return Conflict(TEXT("foreign or missing package")); }
				if (!Usable(*Previous, Set)) { return Conflict(TEXT("runtime fingerprint mismatch")); }
				auto& Meta = Existing->GetMetaData();
				// The first route packages used the project-relative set path directly.
				// Reuse those only under the same text, editor hash and fingerprint checks.
				const FString& Recorded = Meta.GetValue(Previous, OriginKey);
				if (!Recorded.Equals(Origin, ESearchCase::CaseSensitive) &&
					(Set.SourceFile.IsEmpty() || !Recorded.Equals(Set.SourceFile, ESearchCase::CaseSensitive)))
				{
					return Conflict(TEXT("different source"));
				}
				if (!Meta.GetValue(Previous, Dst::DstSourceMetadataKey).Equals(Text, ESearchCase::CaseSensitive))
				{
					return Conflict(TEXT("generated route text changed"));
				}
				if (Meta.GetValue(Previous, HashKey) != LexToString(Previous->LastCompiledEditorDataHash))
				{
					return Conflict(TEXT("compiled editor data changed"));
				}
				if (Existing->IsDirty()) { return Conflict(TEXT("unsaved edits")); }
				Out = Previous;
				return true;
			}
		}

		Options.bGenerate = true;
		const auto Built = Dst::BuildDstText(Source, Text, Options);
		UStateTree* Tree = Built.Generated ? Built.Generated->Asset : nullptr;
		if (!Diagnostics(Built, Issues) || !Tree || !Built.Generated->bCreated || !Built.Generated->bCompiled || !Usable(*Tree, Set))
		{
			if (Tree && Built.Generated->bCreated) { Detach(*Tree); }
			return Built.Succeeded() ? Reject(TEXT("DSK7207"), TEXT("Expected a runnable StateTree with the set fingerprint.")) : false;
		}
		if (bSave)
		{
			UPackage* Package = Tree->GetPackage();
			Package->GetMetaData().SetValue(Tree, OriginKey, *Origin);
			Package->GetMetaData().SetValue(Tree, HashKey, *LexToString(Tree->LastCompiledEditorDataHash));
			FSavePackageArgs Args;
			Args.TopLevelFlags = RF_Public | RF_Standalone;
			Args.SaveFlags = SAVE_NoError;
			Args.Error = GWarn;
			Args.bSlowTask = false;
			if (IFileManager::Get().FileExists(*Filename) || !UPackage::Save(Package, Tree, *Filename, Args).IsSuccessful())
			{
				Detach(*Tree);
				return Reject(TEXT("DSK7208"), TEXT("Could not publish a new tree at ") + Filename);
			}
		}
		else
		{
			Detach(*Tree);
		}
		Out = Tree;
		return true;
#else
		return Reject(TEXT("DSK7200"), TEXT("Route tree generation needs the DreamTree editor compiler."));
#endif
	}
}
