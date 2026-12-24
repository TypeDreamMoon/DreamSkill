// Copyright DreamMoon. All Rights Reserved.

#include "DskProductionCommand.h"
#include "DskProductionAudit.h"
#include "DskLoadouts.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Compiler::Command
{
	DEFINE_LOG_CATEGORY_STATIC(LogSkillProduction, Log, All);

	static int32 Usage()
	{
		UE_LOG(LogSkillProduction, Error,
			TEXT("Use -Audit -Root=<skills> [-CheckAssets] [-References=<name|*>] [-Impact=<relative source>] [-Report=<new.json>] [-Strict] ")
			TEXT("or -Loadouts=<name.loadouts.json> [-WriteLoadouts]. Use only one mode."));
		return 2;
	}

	TOptional<int32> RunProduction(TConstArrayView<FString> Switches)
	{
		TMap<FString, FString> Options;
		bool bInvalid = false;
		static const TSet<FString> Flags{ TEXT("audit"), TEXT("checkassets"), TEXT("strict"), TEXT("writeloadouts") };
		static const TSet<FString> Values{ TEXT("root"), TEXT("report"), TEXT("references"), TEXT("impact"), TEXT("loadouts") };
		static const TSet<FString> OtherModes{ TEXT("check"), TEXT("routes"), TEXT("file"), TEXT("build"), TEXT("set"),
			TEXT("out"), TEXT("nosave"), TEXT("inspect"), TEXT("buildtree") };
		for (const FString& Switch : Switches)
		{
			FString Key, Value;
			const bool bHasValue = Switch.Split(TEXT("="), &Key, &Value);
			Key = (bHasValue ? Key : Switch).ToLower();
			if (OtherModes.Contains(Key)) { bInvalid = true; }
			if (!Values.Contains(Key) && !Flags.Contains(Key)) { continue; }
			Value = Value.TrimQuotes();
			if (Options.Contains(Key) || Values.Contains(Key) != bHasValue ||
				(bHasValue && (Value.TrimStartAndEnd().IsEmpty() || Value.Contains(TEXT("\""))))) { bInvalid = true; }
			Options.Add(Key, MoveTemp(Value));
		}
		auto Has = [&](const TCHAR* Key) { return Options.Contains(Key); };
		auto Get = [&](const TCHAR* Key) { return Options.FindRef(Key); };
		if (!Has(TEXT("audit")) && !Has(TEXT("loadouts")) && !Has(TEXT("writeloadouts"))) { return {}; }
		if (bInvalid) { return Usage(); }
		if (Has(TEXT("loadouts")))
		{
			const bool bWrite = Has(TEXT("writeloadouts"));
			if (Options.Num() != (bWrite ? 2 : 1)) { return Usage(); }
			FLoadoutPlan Plan;
			TArray<FIssue> Issues;
			const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Get(TEXT("loadouts")));
			bool bReady = PlanLoadouts(Path, Plan, Issues);
			for (const auto& Output : Plan.Outputs)
			{
				const TCHAR* Status = Output.Status == ELoadoutStatus::New ? TEXT("create") :
					Output.Status == ELoadoutStatus::Current ? TEXT("current") :
					Output.Status == ELoadoutStatus::Update ? TEXT("update") : TEXT("conflict");
				UE_LOG(LogSkillProduction, Display, TEXT("Loadout %s %s base=%s weapons=%d slots=%d"),
					Status, *Output.Id, *Output.Base, Output.Weapons.Num(), Output.Skills.Num());
			}
			if (bReady && bWrite) { bReady = WriteLoadouts(Plan, Issues); }
			for (const auto& I : Issues)
			{
				const FString Line = FString::Printf(TEXT("%s(%d,%d): %s %s"), *I.File, I.Diagnostic.Span.Line,
					I.Diagnostic.Span.Column, *I.Diagnostic.Code, *I.Diagnostic.Message);
				if (bReady) { UE_LOG(LogSkillProduction, Warning, TEXT("%s"), *Line); }
				else { UE_LOG(LogSkillProduction, Error, TEXT("%s"), *Line); }
			}
			UE_LOG(LogSkillProduction, Display, TEXT("Loadouts %s mode=%s count=%d"),
				bReady ? TEXT("PASS") : TEXT("FAIL"), bWrite ? TEXT("write") : TEXT("preview"), Plan.Outputs.Num());
			return bReady ? 0 : 1;
		}
		if (!Has(TEXT("audit")) || !Has(TEXT("root")) || Has(TEXT("writeloadouts"))) { return Usage(); }
		const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Get(TEXT("root")));
		const bool bCheckAssets = Has(TEXT("checkassets"));
		if (bCheckAssets)
		{
			FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get().SearchAllAssets(true);
		}
		FSourceCollection Snapshot;
		Snapshot.Scan(Root);
		const FString Changed = Has(TEXT("impact")) ? Snapshot.Relative(Get(TEXT("impact"))) : FString();
		if (Has(TEXT("impact")) && (Changed.IsEmpty() || !FSourceCollection::IsSource(Changed))) { return Usage(); }
		const FString Query = Get(TEXT("references"));
		FProductionAudit Audit;
		Audit.Run(Snapshot, bCheckAssets);
		for (const auto& P : Audit.Problems)
		{
			const auto Detail = FString::Printf(TEXT("%s(%d,%d): %s %s [%s]"), *P.File, P.Line, P.Column, *P.Code, *P.Message, *P.Entry);
			if (P.bWarning) { UE_LOG(LogSkillProduction, Warning, TEXT("%s"), *Detail); }
			else { UE_LOG(LogSkillProduction, Error, TEXT("%s"), *Detail); }
		}
		if (!Changed.IsEmpty())
		{
			const auto Sets = Audit.AffectedSets(Changed);
			UE_LOG(LogSkillProduction, Display, TEXT("Affected by %s (%d): %s"), *Changed, Sets.Num(), *FString::Join(Sets, TEXT(", ")));
		}
		if (!Query.IsEmpty())
		{
			const auto Matches = Audit.Index.Find(Query == TEXT("*") ? FString() : Query);
			UE_LOG(LogSkillProduction, Display, TEXT("Reference matches: %d"), Matches.Num());
			if (!Has(TEXT("report")))
			{
				for (const auto& Match : Matches)
				{
					UE_LOG(LogSkillProduction, Display, TEXT("%s(%d,%d): %s %s -> %s(%d)"), *Match.Use.File,
						Match.Use.Line, Match.Use.Column, *Match.Kind, *Match.Symbol, *Match.Definition.File, Match.Definition.Line);
				}
			}
		}
		if (Has(TEXT("report")))
		{
			const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Get(TEXT("report")));
			if (!Path.EndsWith(TEXT(".json")) || FSourceCollection::IsSource(Path) ||
				!FFileHelper::SaveStringToFile(Audit.Report(Snapshot, Query, Changed, Has(TEXT("strict"))), *Path,
					FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_NoReplaceExisting))
			{
				UE_LOG(LogSkillProduction, Error, TEXT("Supply a writable, new .json report path outside authoring files: %s"), *Path);
				return 2;
			}
		}
		const bool bPassed = Audit.Passed() && (!Has(TEXT("strict")) || Audit.Problems.IsEmpty());
		UE_LOG(LogSkillProduction, Display, TEXT("SkillAudit %s files=%d sets=%d manifests=%d profiles=%d passedCases=%d errors=%d warnings=%d"),
			bPassed ? TEXT("PASS") : TEXT("FAIL"), Snapshot.Files.Num(), Audit.Entries.Num(), Audit.Manifests.Num(),
			Audit.Profiles.Num(), Audit.PassedCases, Audit.Errors(), Audit.Problems.Num() - Audit.Errors());
		return bPassed ? 0 : 1;
	}
}
