// Copyright DreamMoon. All Rights Reserved.

#include "DskDiagnostics.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskWorkspace.h"
#include "DreamSkillBackendRegistry.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Editor::Tests
{
	namespace
	{
		bool OpenDiagnosticsExample(FWorkspace& Doc, const TCHAR* Name)
		{
			const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
			FString Error;
			return Plugin && Doc.Open(Plugin->GetBaseDir() / TEXT("Examples") / Name / (FString(Name) + TEXT(".dsks")), Error);
		}

		bool HasResult(const TArray<Audit::FRow>& Rows, Audit::EGroup Group, Audit::ELevel Level, const FString& Name)
		{
			return Rows.ContainsByPredicate([&](const Audit::FRow& Row)
			{
				return Row.Group == Group && Row.Level == Level && Row.Title.Contains(Name);
			});
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskDiagnosticRepair, "DreamSkill.Editor.Diagnostics.SafeDeclarationRepair",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FDskDiagnosticRepair::RunTest(const FString&)
	{
		FWorkspace Doc;
		const FString File = TEXT("Footwork.dsk");
		if (!TestTrue(TEXT("Training draft"), OpenDiagnosticsExample(Doc, TEXT("Training")) && Doc.Valid() && Doc.Select(File))) { return false; }
		const auto Original = Doc.Text();
		Doc.Edit(Original.Replace(TEXT("Skill Footwork"), TEXT("Skill WrongName")));
		const auto Broken = Doc.Text();
		const auto Rows = Audit::Inspect(Doc);
		const auto* Fix = Rows.FindByPredicate([](const auto& Row) { return Row.Session.IsValid(); });
		if (!TestTrue(TEXT("Preflight leaves the broken declaration intact"), !Doc.Valid() && Fix && Fix->Site.File == File
			&& Fix->Site.Line == 1 && Fix->Site.Column == 7 && Doc.Text() == Broken)) { return false; }
		FString Error;
		TestTrue(TEXT("Single repair validates set and restores exact spelling"), Audit::Repair(Doc, *Fix, Error)
			&& Doc.Valid() && Doc.Text().Equals(Original, ESearchCase::CaseSensitive) && Doc.MatchesDisk(File));
		TestTrue(TEXT("Single undo restores invalid draft"), Doc.Undo() && !Doc.Valid() && Doc.Text().Equals(Broken, ESearchCase::CaseSensitive));
		TestTrue(TEXT("Redo intact"), Doc.Undo(true) && Doc.Valid() && Doc.Undo());
		Doc.Edit(Broken.Replace(TEXT("WrongName"), TEXT("OtherName")));
		const auto Changed = Doc.Text();
		TestTrue(TEXT("Stale repair refused without polluting history"), !Audit::Repair(Doc, *Fix, Error) && !Error.IsEmpty()
			&& Doc.Text() == Changed && Doc.Undo() && Doc.Text() == Broken);
		Doc.Edit(Broken.Replace(TEXT("600ms"), TEXT("0ms")));
		TestFalse(TEXT("Do not offer a fix that cannot compile"), Audit::Inspect(Doc).ContainsByPredicate([](const auto& Row) { return Row.Session.IsValid(); }));
		if (!OpenDiagnosticsExample(Doc, TEXT("Training")) || !Doc.Select(File)) { return false; }
		Doc.Edit(Broken);
		TestTrue(TEXT("A new session invalidates identical repair text"), !Audit::Repair(Doc, *Fix, Error) && Doc.Text() == Broken);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskDiagnosticDependencies, "DreamSkill.Editor.Diagnostics.DependencyClosure",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FDskDiagnosticDependencies::RunTest(const FString&)
	{
		using namespace Audit;
		FWorkspace Doc;
		if (!TestTrue(TEXT("Training"), OpenDiagnosticsExample(Doc, TEXT("Training")) && Doc.Valid())) { return false; }
		FBindings Missing;
		Missing.References.Add(TEXT("__Mesh"), FSoftObjectPath(TEXT("/Game/DSKMissing/Absent.Absent")));
		const auto Rows = Inspect(Doc, Missing);
		TestTrue(TEXT("GAS accurately reflects optional adapter"), HasResult(Rows, EGroup::Backend,
			FDreamSkillBackendRegistry::IsRegistered(TEXT("GAS")) ? ELevel::Ready : ELevel::Warning, TEXT("GAS")));
		TestTrue(TEXT("Missing preview reference distinct from deferred project binding"),
			HasResult(Rows, EGroup::Preview, ELevel::Warning, TEXT("Absent")) && HasResult(Rows, EGroup::Project, ELevel::Binding, TEXT("IA_Step"))
			&& HasResult(Rows, EGroup::File, ELevel::Ready, TEXT("Footwork.dtr")) && !Doc.Dirty());
		Doc.Edit(Doc.Text().Replace(TEXT("Step = Footwork"), TEXT("Step = MissingSkill")));
		const auto Broken = Inspect(Doc);
		TestTrue(TEXT("Missing file navigates to Skills reference, not nonexistent file"), Broken.ContainsByPredicate([](const FRow& Row)
		{
			return Row.Group == EGroup::File && Row.Title.Contains(TEXT("MissingSkill.dsk")) && Row.Site.File == TEXT("Training.dsks")
				&& Row.Site.Line == 7 && Row.Site.Column > 1 && !Row.Session.IsValid();
		}));
		TestTrue(TEXT("No old IR after failure"), !HasResult(Broken, EGroup::Project, ELevel::Binding, TEXT("IA_Step")) && Doc.Undo() && !Doc.Dirty());

		if (!OpenDiagnosticsExample(Doc, TEXT("Minimal")) || !Doc.Valid()) { return false; }
		TestTrue(TEXT("Minimal does not require GAS"), HasResult(Inspect(Doc), EGroup::Backend, ELevel::Ready, TEXT("Minimal"))
			&& !HasResult(Inspect(Doc), EGroup::Backend, ELevel::Warning, TEXT("GAS")));
		if (!OpenDiagnosticsExample(Doc, TEXT("Tracks")) || !Doc.Select(TEXT("PulseStrike.dsk"))) { return false; }
		Doc.Edit(Doc.Text().Replace(TEXT("Type = Pulse"), TEXT("Type = UnavailableDiagnosticTrack")));
		TestTrue(TEXT("Missing provider fails at the Type declaration"), HasResult(Inspect(Doc), EGroup::Track, ELevel::Error, TEXT("DSK4107")));

		if (!OpenDiagnosticsExample(Doc, TEXT("Layered")) || !Doc.Select(TEXT("CrossStrike.dsk"))) { return false; }
#if DSK_WITH_STAGE
		FBindings Invalid;
		Invalid.Live.Add(TEXT("MM_Attack_01"), TWeakObjectPtr<UObject>());
		const auto Layered = Inspect(Doc, Invalid);
		TestTrue(TEXT("Stage and unbound previews distinct from stale object"), HasResult(Layered, EGroup::Stage, ELevel::Ready, TEXT("DreamStage"))
			&& HasResult(Layered, EGroup::Preview, ELevel::Warning, TEXT("MM_Attack_01"))
			&& HasResult(Layered, EGroup::Preview, ELevel::Binding, TEXT("MM_Attack_02")));
#else
		TestTrue(TEXT("Unavailable Stage compiler explained"), HasResult(Inspect(Doc), EGroup::Stage, ELevel::Error, TEXT("DSK3203")));
#endif
		Doc.Edit(Doc.Text().Replace(TEXT("StrikeCamera.dstage"), TEXT("MissingStage.dstage")));
		TestTrue(TEXT("Missing Stage file explained"), HasResult(Inspect(Doc), EGroup::Stage, ELevel::Error, TEXT("MissingStage.dstage")));
		return !HasAnyErrors();
	}
}
#endif
