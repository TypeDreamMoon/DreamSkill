// Copyright DreamMoon. All Rights Reserved.

#include "DskProductionAudit.h"
#include "DskAssembly.h"
#include "DskExpand.h"
#include "DskLoadouts.h"
#include "DskProfile.h"
#include "DskRouteCases.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Sound/SoundBase.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"

#if DSK_WITH_STAGE
#include "DreamStageCompiler.h"
#endif

namespace UE::DreamSkill::Compiler
{
	namespace Production
	{
		static FString Sibling(const FString& File, const TCHAR* Suffix)
		{
			return File.LeftChop(FPaths::GetExtension(File, true).Len()) + Suffix;
		}

		// Use registry metadata, without loading meshes or running any asset code.
		// Unsupported skeleton metadata is left for the preview's compatibility checks.
		static void CheckProfileAssets(const FString& File, const FResolvedProfile& Profile,
			TFunctionRef<void(const FString&, const TCHAR*, const FString&, bool)> Note)
		{
			auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
			auto Check = [&](FString Key, const FSoftObjectPath& Asset, UClass* Expected, const FString& Skeleton)
			{
				if (Asset.IsNull()) { return FString(); }
				const FAssetData Data = Registry.GetAssetByObjectPath(Asset);
				const auto Detail = Key + TEXT("  ") + Asset.ToString();
				if (!Data.IsValid())
				{
					Note(File, TEXT("DSK8214"), TEXT("Preview asset unavailable in this project: ") + Detail, false);
					return FString();
				}
				const bool bSequence = Data.IsInstanceOf<UAnimSequence>() || Data.IsInstanceOf<UAnimMontage>();
				if (Expected ? !Data.IsInstanceOf(Expected) : !bSequence && !Data.IsInstanceOf<USoundBase>() &&
					Data.AssetClassPath != FTopLevelAssetPath(TEXT("/Script/Niagara.NiagaraSystem")))
				{
					Note(File, TEXT("DSK8223"), TEXT("Incompatible preview asset class: ") + Detail, false);
					return FString();
				}
				FString Value;
				if ((bSequence || Data.IsInstanceOf<USkeletalMesh>()) && Data.GetTagValue(TEXT("Skeleton"), Value))
				{
					Value = FPackageName::ExportTextPathToObjectPath(Value);
					if (bSequence && !Skeleton.IsEmpty() && !Value.IsEmpty() && Value != Skeleton)
					{
						Note(File, TEXT("DSK8224"), TEXT("Preview animation and mesh have different skeletons: ") + Detail, false);
					}
				}
				return Value;
			};
			const auto Hero = Check(TEXT("Mesh"), Profile.Mesh, USkeletalMesh::StaticClass(), {});
			const auto Other = Check(TEXT("Opponent"), Profile.Opponent, USkeletalMesh::StaticClass(), {});
			Check(TEXT("Weapon"), Profile.Weapon, UStaticMesh::StaticClass(), {});
			Check(TEXT("ReferencePose"), Profile.ReferencePose, UAnimSequence::StaticClass(), Hero);
			Check(TEXT("Idle"), Profile.Idle, UAnimSequence::StaticClass(), Profile.Opponent.IsNull() ? Hero : Other);
			Check(TEXT("Flinch"), Profile.Flinch, UAnimSequence::StaticClass(), Profile.Opponent.IsNull() ? Hero : Other);
			for (const auto& Pair : Profile.Resources) { Check(Pair.Key.ToString(), Pair.Value, nullptr, Hero); }
		}

		static void CheckUnlinked(const FString& File, const FSourceCollection& Snapshot, TArray<FIssue>& Issues)
		{
			const FString& Source = Snapshot.Files.FindChecked(File);
			if (File.EndsWith(TEXT(".dsk")) || File.EndsWith(TEXT(".dskl")))
			{
				// An unequipped skill may depend on the set's clock, channels and roles.
				// Parse and expand it without fabricating an execution environment.
				auto Read = [&Snapshot](const FString& Path, FString& Text) { return Snapshot.Read(Path, Text); };
				Assembly::FInput Input(Read);
				Input.Root = Snapshot.Root;
				const FString Key = Snapshot.Root / File;
				Input.Texts.Add(Key, Source);
				Lang::FDocument Doc;
				if (Input.Load(Key, Issues)) { Expand(Input.Sources, Key, Doc, Issues); }
			}
			else if (File.EndsWith(TEXT(".dtr")))
			{
				Lang::FRouteDocument Routes;
				TArray<Lang::FDiagnostic> Errors;
				if (!Lang::ParseRoutes(Source, Routes, Errors))
				{
					for (auto& Error : Errors) { Issues.Add(FIssue{ File, MoveTemp(Error) }); }
				}
			}
			else if (File.EndsWith(TEXT(".dstage")) || File.EndsWith(TEXT(".stage")))
			{
#if DSK_WITH_STAGE
				::DreamStage::FStageBuild Build;
				::DreamStage::Syntax::FDnaDiagnosticSink Sink;
				if (!::DreamStage::CompileText({File, Source}, Build, Sink))
				{
					for (const auto& D : Sink.GetDiagnostics())
					{
						Issues.Add(FIssue{File, {D.Code, D.Message.ToString(), {0, 0, D.Span.Line, D.Span.Column}}});
					}
				}
#else
				Issues.Add(FIssue{ File, { TEXT("DSK8212"), TEXT("Install DreamStage to validate this file."), {} } });
#endif
			}
		}
	}

	int32 FProductionAudit::Errors() const
	{
		int32 Count = 0;
		for (const auto& Issue : Problems) { Count += !Issue.bWarning; }
		return Count;
	}

	TArray<FString> FProductionAudit::AffectedSets(const FString& File) const
	{
		TArray<FString> Sets = Index.AffectedSets(File);
		for (const auto& Row : Entries)
		{
			if (Row.Sources.Contains(File)) { Sets.AddUnique(Row.File); }
		}
		Sets.Sort();
		return Sets;
	}

	void FProductionAudit::Run(const FSourceCollection& Snapshot, bool bCheckAssets,
		TFunction<bool(const FString&)> Continue)
	{
		using namespace Production;
		*this = {};
		bAssetsChecked = bCheckAssets;
		auto Append = [&](const FIssue& Issue, const FString& Entry)
		{
			const auto& D = Issue.Diagnostic;
			const FString Path = FPaths::IsRelative(Issue.File) ? Issue.File : Snapshot.Relative(Issue.File);
			FString Detail = D.Message;
			Detail.ReplaceInline(*(Snapshot.Root + TEXT("/")), TEXT(""));
			Problems.Add(FAuditProblem{Path.IsEmpty() ? Entry : Path, D.Code, Detail, Entry,
				FMath::Max(1, D.Span.Line), FMath::Max(1, D.Span.Column)});
		};
		auto Note = [&](const FString& File, const TCHAR* Code, const FString& Message, bool Warning = false)
		{
			Problems.Add(FAuditProblem{ File, Code, Message, {}, 1, 1, Warning });
		};
		for (const auto& Issue : Snapshot.Issues) { Append(Issue, {}); }
		if (Snapshot.Root.IsEmpty()) { Note(TEXT("."), TEXT("DSK8201"), TEXT("No source root.")); return; }
		const TArray<FString> Ordered = Snapshot.OrderedFiles();
		auto Read = [&](const FString& Path, FString& Text) { return Snapshot.Read(Path, Text); };
		TMap<FString, FString> Ids;
		TMap<FString, FString> Managed;
		TMap<FString, FResolvedProfile> Bindings;
		TSet<FString> Linked;
		TArray<FIssue> Issues;
		TMap<FString, TArray<FString>> Cases;
		for (const FString& File : Ordered)
		{
			if (!File.EndsWith(TEXT(".cases.json"))) { continue; }
			CaseFiles.Add(File);
			Issues.Reset();
			TArray<FString> Sets;
			if (!ReadRouteCaseSets(File, Snapshot.Files.FindChecked(File), Sets, Issues))
			{
				for (const auto& Issue : Issues) { Append(Issue, File); }
				continue;
			}
			for (const auto& Id : Sets)
			{
				const FString Directory = FPaths::GetPath(File);
				const FString Key = (Directory.IsEmpty() ? Id : Directory / Id) + TEXT(".dsks");
				if (!Snapshot.Files.Contains(Key)) { Note(File, TEXT("DSK8221"), TEXT("Missing replay entry: ") + Key); }
				else { Cases.FindOrAdd(Key).Add(File); }
			}
		}
		for (const FString& File : Ordered)
		{
			if (Continue && !Continue(File)) { bCancelled = true; return; }
			if (File.EndsWith(TEXT(".preview.json")))
			{
				Profiles.Add(File);
				FString Error;
				FResolvedProfile Profile;
				if (!ResolveProfile(File, [&Snapshot](const FString& Path, FString& Text)
					{
						if (const FString* Value = Snapshot.Files.Find(Path)) { Text = *Value; return true; }
						return false;
					}, Profile, Error))
				{
					Note(File, TEXT("DSK8213"), Error);
					continue;
				}
				if (bCheckAssets) { CheckProfileAssets(File, Profile, Note); }
				Bindings.Add(File, MoveTemp(Profile));
				continue;
			}
			if (File.EndsWith(TEXT(".loadouts.json")))
			{
				Manifests.Add(File);
				FLoadoutPlan Plan;
				Issues.Reset();
				const bool bValid = PlanLoadoutsDraft(Snapshot.Root / File, Read, Plan, Issues);
				for (const auto& Issue : Issues) { Append(Issue, File); }
				if (!bValid && Issues.IsEmpty()) { Note(File, TEXT("DSK8215"), TEXT("Cannot resolve this loadout manifest.")); }
				for (const auto& Output : Plan.Outputs)
				{
					const auto Key = Snapshot.Relative(Output.Path);
					if (const auto* Previous = Managed.Find(Key))
					{
						Note(File, TEXT("DSK8216"), TEXT("Output also claimed by ") + *Previous + TEXT(": ") + Key);
					}
					else { Managed.Add(Key, File); }
					if (Output.Status != ELoadoutStatus::Current)
					{
						Note(File, TEXT("DSK8217"), TEXT("Missing, conflicting or stale loadout. Review before regenerating: ") + Key);
					}
				}
				continue;
			}
			if (!File.EndsWith(TEXT(".dsks"))) { continue; }
			auto& Row = Entries.AddDefaulted_GetRef();
			Row.File = File;
			FCompiledSet Set;
			Issues.Reset();
			Row.bValid = CompileDraft(Snapshot.Root / File, [&Read, &Snapshot, &Row](const FString& Path, FString& Text)
			{
				Row.Sources.Add(Snapshot.Relative(Path));
				return Read(Path, Text);
			}, Set, Issues);
			if (!Row.bValid)
			{
				for (const auto& Issue : Issues) { Append(Issue, File); }
				if (Issues.IsEmpty()) { Note(File, TEXT("DSK8218"), TEXT("Could not compile this set.")); }
				continue;
			}
			for (const auto& Source : Row.Sources) { Linked.Add(Source); }
			Row.Set = Set.SetId.ToString();
			Row.Character = Set.Character.ToString();
			Row.Backend = Set.Backend.ToString();
			Row.Fingerprint = Set.Fingerprint;
			Row.Slots = Set.Slots.Num();
			for (const auto& Slot : Set.Slots) { Row.Actions += Slot.Value.Actions.Num(); }
			Row.Routes = Set.Routes.Num();
			Row.Bindings = Set.DeferredBindings;
			if (const auto* Scripts = Cases.Find(File))
			{
				for (const auto& CaseFile : *Scripts)
				{
					Row.Sources.AddUnique(CaseFile);
					int32 Count = 0;
					Issues.Reset();
					if (!VerifyRouteCases(Set, CaseFile, Snapshot.Files.FindChecked(CaseFile), Issues, Count) && Issues.IsEmpty())
					{
						Note(CaseFile, TEXT("DSK8222"), TEXT("Cannot simulate ") + File);
					}
					PassedCases += Count;
					Row.PassedCases += Count;
					for (const auto& Issue : Issues) { Append(Issue, File); }
				}
			}
			if (const auto* Previous = Ids.Find(Row.Set.ToLower()))
			{
				Note(File, TEXT("DSK8219"), TEXT("Same set ID as ") + *Previous + TEXT(". Use separate publish directories."), true);
			}
			else { Ids.Add(Row.Set.ToLower(), File); }
		}
		if (Entries.IsEmpty()) { Note(TEXT("."), TEXT("DSK8209"), TEXT("No .dsks entry points found under this directory.")); }

		for (auto& Row : Entries)
		{
			if (const auto* Manifest = Managed.Find(Row.File)) { Row.Sources.AddUnique(*Manifest); }
			else if (Snapshot.Files.FindChecked(Row.File).StartsWith(TEXT("// DreamSkill.Loadout/1 ")))
			{
				Note(Row.File, TEXT("DSK8220"), TEXT("Generated set is no longer claimed by a manifest."));
			}
			const FString Profile = Sibling(Row.File, TEXT(".preview.json"));
			if (const auto* Data = Bindings.Find(Profile)) { Row.Sources.Append(Data->Dependencies); }
			Row.Sources.Sort();
		}
		for (const auto& File : Ordered)
		{
			if (Linked.Contains(File) || File.EndsWith(TEXT(".dsks")) || File.EndsWith(TEXT(".json"))) { continue; }
			Issues.Reset();
			CheckUnlinked(File, Snapshot, Issues);
			for (const auto& Issue : Issues) { Append(Issue, File); }
		}
		Index.Build(Snapshot.Root, Snapshot.Files);
		Problems.Sort([](const FAuditProblem& A, const FAuditProblem& B)
		{
			if (A.File != B.File) { return A.File < B.File; }
			if (A.Line != B.Line) { return A.Line < B.Line; }
			if (A.Column != B.Column) { return A.Column < B.Column; }
			if (A.Code != B.Code) { return A.Code < B.Code; }
			if (A.Entry != B.Entry) { return A.Entry < B.Entry; }
			return A.Message < B.Message;
		});
	}
}
