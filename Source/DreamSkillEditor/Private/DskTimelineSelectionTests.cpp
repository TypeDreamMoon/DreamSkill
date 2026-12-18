// Copyright DreamMoon. All Rights Reserved.

#include "SDskTimeline.h"
#include "SDskWorkspace.h"
#include "SDskPreview.h"
#include "DskInsertClip.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTimelineSelectionTest, "DreamSkill.Editor.Workspace.TimelineGestures",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTimelineSelectionTest::RunTest(const FString&)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		const auto Panel = SNew(SDskWorkspace);
		if (!TestTrue(TEXT("Open layered example"), Plugin && Panel->Open(Plugin->GetBaseDir() / TEXT("Examples/Layered/Layered.dsks"))
			&& Panel->Document->Valid())) { return false; }
		auto& Lane = *Panel->Timeline;
		const auto& Doc = *Panel->Document;
		const auto Original = Doc.Set().Fingerprint;
		const int32 Count = Lane.Rows.Num();
		const FGeometry Geo = FGeometry::MakeRoot(FVector2f(1088, 320), FSlateLayoutTransform());
		const TSet<FKey> Buttons{EKeys::LeftMouseButton};
		const FModifierKeysState Ctrl(false, false, true, false, false, false, false, false, false);
		auto Mouse = [&](int32 Ms, int32 Row, bool Toggle = false)
		{
			const FVector2f Point(Lane.X(Geo, Ms), Lane.Top() + (Row + .5f) * Lane.RowHeight);
			return FPointerEvent(0, Point, Point, Buttons, EKeys::LeftMouseButton, 0, Toggle ? Ctrl : FModifierKeysState());
		};
		auto Key = [&](FKey K, bool WithControl = true)
		{
			return Lane.OnKeyDown(Geo, FKeyEvent(K, WithControl ? Ctrl : FModifierKeysState(), 0u, false, 0, 0)).IsEventHandled();
		};
		auto Find = [&](FName Track) { return Lane.Rows.IndexOfByPredicate([Track](const auto& C) { return C.Track == Track; }); };
		const int32 FX = Find(TEXT("vfx")), Hit = Find(TEXT("hit"));
		if (!TestTrue(TEXT("Authored adjacent event and range"), FX >= 0 && Hit == FX + 1)) { return false; }
		Lane.OnMouseButtonDown(Geo, Mouse(200, FX));
		Lane.OnMouseMove(Geo, Mouse(500, Hit));
		Lane.OnMouseButtonUp(Geo, Mouse(500, Hit));
		TestEqual(TEXT("Marquee selects the two overlapping clips"), Lane.Selection.Num(), 2);
		Lane.OnMouseButtonDown(Geo, Mouse(270, FX, true));
		TestEqual(TEXT("Ctrl removes one"), Lane.Selection.Num(), 1);
		Lane.OnMouseButtonDown(Geo, Mouse(270, FX, true));
		TestEqual(TEXT("Ctrl adds one"), Lane.Selection.Num(), 2);
		Lane.OnMouseButtonDown(Geo, Mouse(270, FX));
		Lane.OnMouseMove(Geo, Mouse(320, FX));
		Key(EKeys::Escape, false);
		TestTrue(TEXT("Escape restores selection without an edit"), Lane.Selection.Num() == 2 && !Doc.Dirty());
		Lane.OnMouseButtonDown(Geo, Mouse(270, FX));
		Lane.OnMouseMove(Geo, Mouse(320, FX));
		Lane.OnMouseButtonUp(Geo, Mouse(320, FX));
		if (!TestTrue(TEXT("Group move preserves separation"), Lane.Rows[FX].StartMs == 320 && Lane.Rows[Hit].StartMs == 470
			&& Lane.Rows[Hit].EndMs == 590 && Lane.Selection.Num() == 2)) { return false; }
		TestTrue(TEXT("Copy selection"), Key(EKeys::C) && Panel->Clipboard.Num() == 2);
		Panel->Seek(600);
		TestTrue(TEXT("Paste both with one command"), Key(EKeys::V) && Lane.Rows.Num() == Count + 2 && Lane.Selection.Num() == 2);
		TestTrue(TEXT("Delete pasted batch"), Key(EKeys::Delete, false) && Lane.Rows.Num() == Count && Lane.Selection.IsEmpty());
		TestTrue(TEXT("Three undos restore working copy"), Key(EKeys::Z) && Key(EKeys::Z) && Key(EKeys::Z)
			&& Doc.Set().Fingerprint == Original && !Doc.Dirty());
		Lane.FoldAll();
		TestTrue(TEXT("Fold three animation tracks"), Lane.Lanes.Num() == Count - 2 && Lane.Rows.Num() == Count);
		Lane.FoldAll();
		TestEqual(TEXT("Expand again"), Lane.Lanes.Num(), Count);
		Lane.SetSelection({Lane.Rows[FX].StableId});
		Lane.Drag = FX;
		TestEqual(TEXT("Magnetic pull within 7px of impact"), Lane.Snapped(Geo, 145, false), 150);
		TestEqual(TEXT("Shift bypass"), Lane.Snapped(Geo, 145, true), 145);
		Lane.bMagnet = false;
		TestEqual(TEXT("Disable magnets"), Lane.Snapped(Geo, 145, false), 145);
		Lane.CancelGesture();
		TestTrue(TEXT("External shots and restore"), Lane.Cameras.Num() == 4 && Lane.EndTime() == 1150 && Lane.Duration == 900);
		if (Lane.Cameras.Num() >= 2)
		{
			const FVector2f CutPoint(Lane.X(Geo, 330), Lane.Ruler + 8);
			Lane.OnMouseButtonDown(Geo, FPointerEvent(0, CutPoint, CutPoint, Buttons, EKeys::LeftMouseButton, 0, FModifierKeysState()));
			TestTrue(TEXT("Shot click seeks and resolves its file"), Panel->PositionMs == 320 && Doc.Current() == TEXT("StrikeCamera.dstage"));
		}
		Panel->AddClip(720, EInsertClip::Cut, TEXT("Windup"));
		if (!TestTrue(TEXT("Create a local cut without rewriting the stage"), Doc.Dirty(TEXT("CrossStrike.dsk"))
			&& !Doc.Dirty(TEXT("StrikeCamera.dstage")) && Doc.Text().Contains(TEXT("720ms cut -> Windup hard"))))
		{
			AddError(Panel->Status);
			return false;
		}
		Panel->AddClip(770, EInsertClip::Push, {});
		TestTrue(TEXT("Bounded push"), Doc.Text().Contains(TEXT("770ms push 30cm over 0.13s")));
		TestTrue(TEXT("Undo camera commands without editing authored stage"), Key(EKeys::Z) && Key(EKeys::Z)
			&& Doc.Set().Fingerprint == Original && !Doc.Dirty());
		Panel->ClosePanes();
		return !HasAnyErrors();
	}
}
#endif
