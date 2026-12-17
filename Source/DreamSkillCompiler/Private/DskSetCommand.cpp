// Copyright DreamMoon. All Rights Reserved.

#include "DskSetCommand.h"

#include "DskPublish.h"
#include "DskTreeCompiler.h"
#include "StateTree.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

namespace UE::DreamSkill::Compiler::Command
{
	DEFINE_LOG_CATEGORY_STATIC(LogDreamSkillSet, Log, All);

	bool FOptions::Read(TConstArrayView<FString> Switches)
	{
		bool bCheck = false;
		for (const FString& Switch : Switches)
		{
			FString Key, Value;
			const bool bValue = Switch.Split(TEXT("="), &Key, &Value);
			if (!bValue) { Key = Switch; }
			Key.ToLowerInline();
			FString* Path = Key == TEXT("file") ? &File : Key == TEXT("root") ? &Root : Key == TEXT("set") ? &Set
				: Key == TEXT("out") ? &Out : Key == TEXT("inspect") ? &Inspect : Key == TEXT("buildtree") ? &BuildTree : nullptr;
			if (Path)
			{
				Value = Value.TrimQuotes();
				if (!bValue || !Path->IsEmpty() || Value.TrimStartAndEnd().IsEmpty() || Value.Contains(TEXT("\""))) { return false; }
				*Path = MoveTemp(Value);
				continue;
			}
			bool* Flag = Key == TEXT("check") ? &bCheck : Key == TEXT("build") ? &bBuild
				: Key == TEXT("nosave") ? &bNoSave : Key == TEXT("routes") ? &bRoutes : nullptr;
			if (Flag)
			{
				if (bValue || *Flag) { return false; }
				*Flag = true;
			}
			// Additional engine switches such as -unattended and -NullRHI are independent.
		}
		if (!BuildTree.IsEmpty())
		{
			return !bBuild && !bCheck && !bRoutes && Set.IsEmpty() && File.IsEmpty() && Root.IsEmpty()
				&& Inspect.IsEmpty() && !Out.IsEmpty();
		}
		if (!Inspect.IsEmpty())
		{
			return !bBuild && !bCheck && !bNoSave && !bRoutes && Set.IsEmpty() && File.IsEmpty() && Root.IsEmpty() && Out.IsEmpty();
		}
		if (!Set.IsEmpty())
		{
			return File.IsEmpty() && Root.IsEmpty() && !bRoutes && (bBuild != bCheck)
				&& (bBuild ? !Out.IsEmpty() : Out.IsEmpty() && !bNoSave);
		}
		return bCheck && !bBuild && !bNoSave && Out.IsEmpty() && (File.IsEmpty() != Root.IsEmpty());
	}

	static int32 ReportIssues(const TArray<FIssue>& Issues)
	{
		for (const FIssue& Issue : Issues)
		{
			const auto& D = Issue.Diagnostic;
			UE_LOG(LogDreamSkillSet, Error, TEXT("%s(%d,%d): %s %s"), *Issue.File, D.Span.Line, D.Span.Column, *D.Code, *D.Message);
		}
		if (Issues.IsEmpty()) { UE_LOG(LogDreamSkillSet, Error, TEXT("Set operation failed without a diagnostic.")); }
		return 1;
	}

	// Keep the same ordered output for a source-only check, a preview and a subsequent disk inspection.
	struct FReport
	{
		TSet<FGuid> Ids;
		TSet<FName> RequiredStages;
		int32 Actions = 0;
		int32 Clips = 0;
		bool bValid = true;
		bool bPrint = true;

		void Record(const TCHAR* Kind, const FString& Path, const FGuid& Id)
		{
			if (!Id.IsValid() || Ids.Contains(Id))
			{
				UE_LOG(LogDreamSkillSet, Error, TEXT("Missing or duplicate stable ID for %s %s"), Kind, *Path);
				bValid = false;
				return;
			}
			Ids.Add(Id);
			if (bPrint)
			{
				UE_LOG(LogDreamSkillSet, Display, TEXT("StableId %s %s %s"), Kind, *Path, *Id.ToString(EGuidFormats::Digits));
			}
		}

		void Slot(FName Key, const FDreamSkillDefinition& Definition)
		{
			for (const auto& Action : Definition.Actions)
			{
				const FString Path = Key.ToString() + TEXT(".") + Action.Id.ToString();
				Record(TEXT("Action"), Path, Action.StableId);
				++Actions;
				bool bNeedsStage = !Action.Stage.IsEmpty();
				for (int32 Index = 0; Index < Action.Clips.Num(); ++Index)
				{
					const auto& Clip = Action.Clips[Index];
					Record(TEXT("Clip"), FString::Printf(TEXT("%s.%s.%s[%d]"), *Path, *Clip.Track.ToString(), *Clip.Verb.ToString(), Index), Clip.StableId);
					bNeedsStage |= Clip.bPresentation;
					++Clips;
				}
				if (bNeedsStage) { RequiredStages.Add(FName(*Path)); }
			}
		}

		template <typename T>
		int32 End(const TCHAR* Mode, const T& Data, int32 Version, int32 Slots)
		{
			for (const auto& Route : Data.Routes)
			{
				Record(TEXT("Route"), Route.From.ToString() + TEXT(".") + Route.Edge.Id.ToString(), Route.StableId);
			}
			for (const FName Stage : RequiredStages)
			{
				if (!Data.Stages.Contains(Stage))
				{
					UE_LOG(LogDreamSkillSet, Error, TEXT("Missing stage for %s"), *Stage.ToString());
					return 1;
				}
			}
			if (RequiredStages.Num() != Data.Stages.Num())
			{
				UE_LOG(LogDreamSkillSet, Error, TEXT("Unexpected stage entries on %s"), *Data.SetId.ToString());
				return 1;
			}
			if (!bValid) { return 1; }
			if (!bPrint) { return 0; }
			for (const FString& Binding : Data.DeferredBindings)
			{
				UE_LOG(LogDreamSkillSet, Display, TEXT("DeferredBinding %s"), *Binding);
			}
			const FString Revision = Version > 0 ? FString::FromInt(Version) : FString(TEXT("unpublished"));
			UE_LOG(LogDreamSkillSet, Display, TEXT("%s Set=%s Version=%s Fingerprint=%s Source=%s Slots=%d Actions=%d Clips=%d Routes=%d Stages=%d Dependencies=%d Deferred=%d"),
				Mode, *Data.SetId.ToString(), *Revision, *Data.Fingerprint, *Data.SourceFile, Slots, Actions, Clips,
				Data.Routes.Num(), Data.Stages.Num(), Data.Dependencies.Num(), Data.DeferredBindings.Num());
			return 0;
		}
	};

	static int32 ReportAsset(const TCHAR* Mode, const UDreamSkillSet& Asset)
	{
		FString Error;
		if (!Asset.Validate(Error) || Asset.Fingerprint.IsEmpty() || Asset.SourceFile.IsEmpty())
		{
			UE_LOG(LogDreamSkillSet, Error, TEXT("Invalid set or missing compilation metadata in %s. %s"), *Asset.GetPathName(), *Error);
			return 1;
		}
		FReport Report;
		TArray<FName> Keys;
		Asset.Skills.GetKeys(Keys);
		Keys.Sort(FNameLexicalLess());
		for (const FName Key : Keys)
		{
			const UDreamSkillAsset* Child = Asset.Skills.FindChecked(Key);
			if (!IsValid(Child) || Child->GetOuter() != &Asset || Child->Definition.Version != Asset.Version)
			{
				UE_LOG(LogDreamSkillSet, Error, TEXT("Missing, foreign or stale skill in slot %s"), *Key.ToString());
				return 1;
			}
			Report.Slot(Key, Child->Definition);
		}
		for (const FName Key : Report.RequiredStages)
		{
			const UDataAsset* Stage = Asset.Stages.FindRef(Key);
			if (!IsValid(Stage) || Stage->GetOuter() != &Asset)
			{
				UE_LOG(LogDreamSkillSet, Error, TEXT("Missing or foreign stage for %s"), *Key.ToString());
				return 1;
			}
		}
		return Report.End(Mode, Asset, Asset.Version, Keys.Num());
	}

	static int32 Inspect(const FString& Path, const FOptions& Options)
	{
		const FString PackageName = FPackageName::ObjectPathToPackageName(Path);
		const FString Name = FPackageName::GetShortName(PackageName);
		if (!PackageName.StartsWith(TEXT("/Game/")) || PackageName.Len() >= NAME_SIZE
			|| !FPackageName::IsValidLongPackageName(PackageName) || (Path != PackageName && Path != PackageName + TEXT(".") + Name))
		{
			UE_LOG(LogDreamSkillSet, Error, TEXT("Expected -Inspect=/Game/Folder/SetName or the corresponding object path."));
			return 2;
		}
		UPackage* Package = FPackageName::DoesPackageExist(PackageName) ? LoadPackage(nullptr, *PackageName, LOAD_NoWarn | LOAD_Quiet) : nullptr;
		const UDreamSkillSet* Asset = Package ? FindObject<UDreamSkillSet>(Package, *Name) : nullptr;
		if (!Asset || Asset->GetClass() != UDreamSkillSet::StaticClass() || Asset->SetId.ToString() != Name)
		{
			UE_LOG(LogDreamSkillSet, Error, TEXT("Could not load the expected DreamSkill set from %s"), *PackageName);
			return 1;
		}
		const int32 Status = ReportAsset(TEXT("Inspected"), *Asset);
		if (Status || Options.BuildTree.IsEmpty()) { return Status; }

		UStateTree* Tree = nullptr;
		TArray<FIssue> Issues;
		if (!BuildSkillTree(*Asset, Options.Out, !Options.bNoSave, Tree, Issues) || !IsValid(Tree))
		{
			return ReportIssues(Issues);
		}
		UE_LOG(LogDreamSkillSet, Display, TEXT("%s StateTree=%s Set=%s Routes=%d Fingerprint=%s"),
			Options.bNoSave ? TEXT("Preview") : TEXT("Built"), *Tree->GetPathName(), *Name, Asset->Routes.Num(), *Asset->Fingerprint);
		return 0;
	}

	int32 RunSet(const FOptions& Options)
	{
		if (!Options.BuildTree.IsEmpty()) { return Inspect(Options.BuildTree, Options); }
		if (!Options.Inspect.IsEmpty()) { return Inspect(Options.Inspect, Options); }
		FCompiledSet Data;
		TArray<FIssue> Issues;
		if (!CompileSet(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Options.Set), Data, Issues))
		{
			return ReportIssues(Issues);
		}
		FReport Report;
		Report.bPrint = !Options.bBuild;
		TArray<FName> Keys;
		Data.Slots.GetKeys(Keys);
		Keys.Sort(FNameLexicalLess());
		for (const FName Key : Keys) { Report.Slot(Key, Data.Slots.FindChecked(Key)); }
		const int32 Status = Report.End(TEXT("Checked"), Data, 0, Keys.Num());
		if (!Options.bBuild || Status != 0) { return Status; }
		UDreamSkillSet* Asset = nullptr;
		if (!PublishSet(Data, Options.Out, !Options.bNoSave, Asset, Issues) || !Asset) { return ReportIssues(Issues); }
		UE_LOG(LogDreamSkillSet, Display, TEXT("Set asset %s"), *Asset->GetPathName());
		return ReportAsset(Options.bNoSave ? TEXT("Preview") : TEXT("Built"), *Asset);
	}
}
