// Copyright DreamMoon. All Rights Reserved.

#include "SDskEffects.h"
#include "SDskPreview.h"
#include "SDskSkillProperties.h"
#include "SDskWorkspace.h"
#include "InputCoreTypes.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEffectsWorkspace, "DreamSkill.Editor.Workspace.Effects",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FEffectsWorkspace::RunTest(const FString&)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		const auto Panel = SNew(SDskWorkspace);
		auto& Doc = *Panel->Document;
		if (!TestTrue(TEXT("Compile the Starfall example"), Plugin && Panel->Open(Plugin->GetBaseDir() /
			TEXT("Examples/Starfall/Starfall.dsks")) && Doc.Valid())) { return false; }
		const FString Version = Doc.Set().Fingerprint;
		const FString File = TEXT("StarfallCast.dsk");
		const FString Source = Doc.Draft(File);
		Panel->Select(TEXT("Ultimate.Cast"), 1200);
		Panel->FocusPane(SDskWorkspace::EPane::Effects);
		auto& Lane = *Panel->Effects;
		const auto Preview = Panel->Preview;
		Preview->SetViewPolicy(EDreamSkillViewPolicy::Full);
		TSet<EDreamSkillEffectKind> Kinds;
		auto Visible = [&Lane](FName Name)
		{
			const auto* Row = Lane.Rows.FindByPredicate([Name](const auto& R) { return R.Id == Name; });
			return Row && !Lane.Suppression(*Row);
		};
		for (const auto& Row : Lane.Rows) { if (!Lane.Suppression(Row)) { Kinds.Add(Row.Kind); } }
		TestTrue(TEXT("Six active kinds in the native dock"), Kinds.Num() == 6 &&
			Panel->PaneManager->FindExistingLiveTab(FTabId(TEXT("DreamSkill.Effects"))).IsValid());
		Lane.Filter(true);
		Lane.Mute(true);
		TestTrue(TEXT("Mute affects sound and music only"), !Visible(TEXT("Gather")) && !Visible(TEXT("Overture"))
			&& Visible(TEXT("Arc")) && Visible(TEXT("Rim")));
		Preview->SetViewPolicy(EDreamSkillViewPolicy::LowBudget);
		TestTrue(TEXT("Optional cues suppressed at the same instant"), !Visible(TEXT("Arc")) && !Visible(TEXT("Disperse"))
			&& Visible(TEXT("Sparks")) && Visible(TEXT("Mantle")) && Lane.Time == 1200);
		Lane.Mute(false);
		Preview->SetSpaceReady(false);
		TestTrue(TEXT("Failed entry excludes realm but preserves both-layer music"), !Visible(TEXT("Sparks")) && Visible(TEXT("Overture")));
		Preview->SetSpaceReady(true);
		Preview->SetViewPolicy(EDreamSkillViewPolicy::Full);
		Panel->Seek(2600);
		TestTrue(TEXT("Release in the realm"), Visible(TEXT("Rush")) && !Visible(TEXT("Strike")));
		Panel->Seek(2800);
		TestTrue(TEXT("Impact in the battlefield"), Visible(TEXT("Strike")) && Visible(TEXT("GroundBurst")) && !Visible(TEXT("Rush")));
		Preview->SkipLocalView(true);
		TestTrue(TEXT("Skip suppresses both layers"), !Visible(TEXT("Strike")) && !Visible(TEXT("Overture")));
		Panel->Seek(1200);
		TestTrue(TEXT("Reverse scrub before skip restores current rows"), Visible(TEXT("Focus")) && Visible(TEXT("Overture")));
		Preview->SkipLocalView(false);
		Lane.Filter(false);
		const int32 Row = Lane.Rows.IndexOfByPredicate([](const auto& Event) { return Event.Id == TEXT("Focus"); });
		if (!TestTrue(TEXT("Find the selected screen event"), Row != INDEX_NONE)) { return false; }
		const auto Geo = FGeometry::MakeRoot(FVector2f(1220, 500), FSlateLayoutTransform());
		const FVector2f Point(Lane.X(Geo, 1190), Lane.Ruler + (Row + .5f) * Lane.Height);
		const TSet<FKey> Down{EKeys::LeftMouseButton};
		const FPointerEvent Click(0, Point, Point, Down, EKeys::LeftMouseButton, 0, FModifierKeysState());
		Lane.OnMouseButtonDown(Geo, Click);
		Lane.OnMouseButtonUp(Geo, Click);
		TestTrue(TEXT("Pick and seek to the middle of the fade"), Lane.Picked() && Lane.Picked()->Id == TEXT("Focus")
			&& Lane.Time == 1190 && Panel->PositionMs == Lane.Time && FMath::IsNearlyEqual(Lane.Picked()->Weight(Lane.Time), .5f));
		Panel->InspectEffect(true);
		TArray<FString> Lines;
		Source.ParseIntoArrayLines(Lines, false);
		TestTrue(TEXT("Reveal the exact event without modifying any source"), Doc.Current() == File && Panel->ViewMode == SDskWorkspace::EView::Source
			&& Lines.IsValidIndex(Panel->Caret - 1) && Lines[Panel->Caret - 1].Contains(TEXT("Focus {")) && !Doc.Dirty());
		Panel->InspectEffect(false);
		const auto Properties = Panel->Properties;
		if (!TestTrue(TEXT("Open the effects form"), Properties && Properties->EffectGroups.Contains(TEXT("Focus")))) { return false; }
		int32 Start = INDEX_NONE, Strength = INDEX_NONE;
		for (const auto& Group : Properties->Sheet.Groups())
		{
			if (Group.EffectId != TEXT("Focus")) { continue; }
			for (int32 Index : Group.Fields)
			{
				if (Properties->Sheet.Field(Index).Key == TEXT("Start")) { Start = Index; }
				if (Properties->Sheet.Field(Index).Key == TEXT("Strength")) { Strength = Index; }
			}
		}
		if (!TestTrue(TEXT("Editable local timing and intensity"), Start != INDEX_NONE && Strength != INDEX_NONE)) { return false; }
		Properties->EditValue(Start, INVTEXT("2000ms"));
		Properties->EditValue(Strength, INVTEXT("0.64"));
		Properties->Apply();
		TestTrue(TEXT("Invalid edit preserves both pending values, source and undo stack"), Properties->HasPending()
			&& !Properties->Error.IsEmpty() && !Doc.Dirty() && !Doc.Undo() && Doc.Set().Fingerprint == Version);
		Properties->EditValue(Start, INVTEXT("1050ms"));
		Properties->Apply();
		TestTrue(TEXT("Successful batch resamples the selected event"), Doc.Dirty() && Lane.Picked() && Lane.Picked()->Id == TEXT("Focus")
			&& Lane.Picked()->StartMs == 1050 && FMath::IsNearlyEqual(Lane.Picked()->Strength, .64f) && Lane.Time == 1190);
		TestTrue(TEXT("One undo returns to byte-identical source and clean fingerprint"), Doc.Undo() && !Doc.Dirty()
			&& Doc.Draft(File).Equals(Source, ESearchCase::CaseSensitive) && Version == Doc.Set().Fingerprint);
		Panel->Refresh();
		Panel->Select(NAME_None, 0);
		TestTrue(TEXT("Deselect clears all effect rows"), Lane.Rows.IsEmpty() && !Lane.Picked());
		Panel->ClosePanes();
		return !HasAnyErrors();
	}
}
#endif
