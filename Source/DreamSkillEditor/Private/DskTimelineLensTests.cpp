// Copyright DreamMoon. All Rights Reserved.

#include "SDskTimeline.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "SDskWorkspace.h"
#include "DreamSkillCameraSampler.h"
#include "DskInsertClip.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"

namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTimelineLensTest, "DreamSkill.Editor.Workspace.TimelineLensAndFilters",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FTimelineLensTest::RunTest(const FString&)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		const auto Panel = SNew(SDskWorkspace);
		if (!TestTrue(TEXT("Open the CameraRig set"), Plugin &&
			Panel->Open(Plugin->GetBaseDir() / TEXT("Examples/CameraRig/CameraRig.dsks")))) { return false; }
		Panel->Select(TEXT("Dolly.Cast"), 0);
		auto& Lane = *Panel->Timeline;
		if (!TestTrue(TEXT("An editable FOV curve is wired"), Lane.Rig.Keys.Num() == 5 && Lane.OnRigEdit)) { return false; }
		const auto Initial = Panel->Document->Set().Fingerprint;
		const FGeometry Geo = FGeometry::MakeRoot(FVector2f(1280, 600), FSlateLayoutTransform());
		const TSet<FKey> Buttons{ EKeys::LeftMouseButton };
		const FModifierKeysState Ctrl(false, false, true, false, false, false, false, false, false);
		auto Mouse = [&](FVector2f At, bool bCtrl = false)
		{
			return FPointerEvent(0, At, At, Buttons, EKeys::LeftMouseButton, 0, bCtrl ? Ctrl : FModifierKeysState());
		};
		auto KeyPress = [&](FKey Key, bool bCtrl = false)
		{
			Lane.OnKeyDown(Geo, FKeyEvent(Key, bCtrl ? Ctrl : FModifierKeysState(), 0u, false, 0, 0));
		};
		const auto Approach = Lane.Rig.Keys[1];
		const FVector2f Point(Lane.X(Geo, Approach.TimeMs), Lane.LensY(Approach.FOV));
		const FVector2f End(Lane.X(Geo, 1200), Point.Y - 9.f);
		Lane.OnMouseButtonDown(Geo, Mouse(Point));
		Lane.OnMouseMove(Geo, Mouse(End));
		TestTrue(TEXT("Drag previews both axes in memory only"), Lane.LensIndex == 1 && Lane.LensPreview.TimeMs == 1200 &&
			Lane.LensPreview.FOV > Approach.FOV && !Panel->Document->Dirty());
		KeyPress(EKeys::Escape);
		Lane.OnMouseButtonUp(Geo, Mouse(End));
		TestTrue(TEXT("Escape cancels the whole gesture"), Lane.LensIndex == INDEX_NONE && !Panel->Document->Dirty());

		Lane.OnMouseButtonDown(Geo, Mouse(Point));
		Lane.OnMouseMove(Geo, Mouse(End, true));
		TestTrue(TEXT("Ctrl protects key time"), Lane.LensPreview.TimeMs == Approach.TimeMs && Lane.LensPreview.FOV > Approach.FOV);
		Lane.OnMouseMove(Geo, Mouse(End));
		const float NewLens = Lane.LensPreview.FOV;
		Lane.OnMouseButtonUp(Geo, Mouse(End));
		if (!TestTrue(TEXT("Release writes both axes to the compiled action"), Panel->Document->Dirty() &&
			Lane.Rig.Keys[1].FOV == NewLens && Lane.Rig.Keys[1].TimeMs == 1200 && Panel->PositionMs == 1200))
		{
			AddError(Panel->Status);
			return false;
		}
		auto Stepped = Lane.Rig.Keys[1];
		Stepped.Ease = EDreamSkillCameraEase::Step;
		Lane.OnRigEdit(Stepped);
		FDreamSkillCameraKey Between;
		TestTrue(TEXT("Outgoing interpolation reaches runtime sampling"),
			FDreamSkillCameraSampler::Interpolate(Lane.Rig, 1650, Between) && Between.FOV == NewLens);
		KeyPress(EKeys::Z, true);
		TestTrue(TEXT("One undo preserves the previous retime"), Lane.Rig.Keys[1].TimeMs == 1200 && Lane.Rig.Keys[1].Ease == Approach.Ease);
		KeyPress(EKeys::Z, true);
		TestTrue(TEXT("Second undo restores source"), !Panel->Document->Dirty() && Panel->Document->Set().Fingerprint == Initial);

		if (!TestTrue(TEXT("Open layered skill"), Panel->Open(Plugin->GetBaseDir() / TEXT("Examples/Layered/Layered.dsks")))) { return false; }
		using EOp = SDskTimeline::ETrackOp;
		const int32 Count = Lane.Lanes.Num();
		const int32 Hit = Lane.Rows.IndexOfByPredicate([](const auto& Item) { return Item.Track == TEXT("hit"); });
		if (!TestTrue(TEXT("Contains a hit lane"), Hit != INDEX_NONE)) { return false; }
		const auto Id = Lane.Rows[Hit].StableId;
		Lane.SetSelection({Id});
		KeyPress(EKeys::C, true);
		if (!TestEqual(TEXT("A real hit is on the local clipboard"), Panel->Clipboard.Num(), 1)) { return false; }
		Lane.ChangeTrackView(TEXT("hit"), EOp::Lock);
		TestTrue(TEXT("Lock drops selected clips"), Lane.Selection.IsEmpty() && !Lane.AllowsClip(Id));
		Panel->Seek(0);
		KeyPress(EKeys::V, true);
		Panel->EditTiming(Id, 100, 300);
		Panel->AddClip(100, EInsertClip::Hit, TEXT("Fist"));
		TestTrue(TEXT("Paste, retime and insert refused before touching a draft"), !Panel->Document->Dirty() &&
			Panel->Status.Contains(TEXT("解锁")));
		Lane.ChangeTrackView(TEXT("anim"), EOp::Hide);
		TestTrue(TEXT("All animation channels hidden"), Lane.Lanes.Num() == Count - 3 && !Lane.CanReorder());
		KeyPress(EKeys::A, true);
		TestTrue(TEXT("Select all skips hidden and locked clips"), Lane.Selection.Num() == Lane.Rows.Num() - 4);
		Lane.ChangeTrackView(TEXT("vfx"), EOp::Solo);
		TestTrue(TEXT("Isolate only filters visible lanes"), Lane.Lanes.Num() == 1 && Lane.Selection.Num() == 1 &&
			Lane.Lanes[0].Track == TEXT("vfx") && Lane.Rows.Num() == Count);
		Panel->Refresh();
		TestTrue(TEXT("Filter survives refresh"), Lane.Lanes.Num() == 1 && !Lane.AllowsTrack(TEXT("hit")));
		Lane.ChangeTrackView(TEXT("vfx"), EOp::Solo);
		TestTrue(TEXT("Ending isolation restores hidden groups"), Lane.Lanes.Num() == Count - 3);
		Lane.ChangeTrackView(NAME_None, EOp::Reveal);
		TestTrue(TEXT("Show all preserves locks"), Lane.Lanes.Num() == Count && !Lane.AllowsClip(Id));
		Lane.ChangeTrackView(NAME_None, EOp::Reset);
		TestTrue(TEXT("Reset clears all guards without editing source"), Lane.AllowsClip(Id) && Lane.CanReorder() && !Panel->Document->Dirty());
		return !HasAnyErrors();
	}
}
#endif
