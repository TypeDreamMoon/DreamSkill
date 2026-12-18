// Copyright DreamMoon. All Rights Reserved.

#include "DskLaneEdit.h"
#include "DskWorkspace.h"
#include "SDskTimeline.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLaneGestureTest, "DreamSkill.Editor.Workspace.LaneGestures",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FLaneGestureTest::RunTest(const FString&)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		FWorkspace Doc;
		FString Error;
		if (!TestTrue(TEXT("Open layered example"), Plugin && Doc.Open(Plugin->GetBaseDir() / TEXT("Examples/Layered/Layered.dsks"), Error)
			&& Doc.Valid())) { return false; }
		const FName State = TEXT("Strike.Cast");
		const auto* Action = Doc.FindAction(State);
		if (!TestTrue(TEXT("Find action"), Action && Action->Clips.Num() >= 5)) { return false; }
		const auto Widget = SNew(SDskTimeline);
		auto& Lane = *Widget;
		const auto Geo = FGeometry::MakeRoot(FVector2f(1088, 440), FSlateLayoutTransform());
		const TSet<FKey> Buttons{EKeys::LeftMouseButton};
		auto Mouse = [&](float X, float Row)
		{
			const FVector2f Point(X, Lane.Top() + Row * Lane.RowHeight);
			return FPointerEvent(0, Point, Point, Buttons, EKeys::LeftMouseButton, 0, FModifierKeysState());
		};
		auto Populate = [&] { Lane.Populate(Doc.FindAction(State), Doc.Set().FrameRate, {}, Doc.Set().Channels); };
		auto RowFor = [&](FName Channel)
		{
			return Lane.Lanes.IndexOfByPredicate([Channel](const auto& Row) { return Row.Channel == Channel; });
		};
		Populate();
		const auto Initial = Doc.Set().Fingerprint;
		const auto First = Action->Clips[0].StableId;
		Lane.SetSelection({First});
		const auto GripDown = Mouse(Lane.Grip + 8, .5f);
		const auto AtEnd = Mouse(30, Lane.Lanes.Num() - .1f);
		Lane.OnMouseButtonDown(Geo, GripDown);
		Lane.OnMouseMove(Geo, AtEnd);
		TestEqual(TEXT("Insertion indicator"), Lane.InsertLine, Lane.Lanes.Num());
		Lane.OnKeyDown(Geo, FKeyEvent(EKeys::Escape, FModifierKeysState(), 0u, false, 0, 0));
		TestTrue(TEXT("Cancel leaves selection and order"), Lane.MovingTrack.IsNone() && Lane.InsertLine < 0
			&& Lane.Selection.Contains(First) && Lane.Lanes[0].Track == TEXT("anim"));
		Lane.OnMouseButtonDown(Geo, GripDown);
		Lane.OnMouseButtonUp(Geo, AtEnd);
		TestTrue(TEXT("Whole animation group moved"), Lane.Lanes.Last().Track == TEXT("anim")
			&& Lane.Lanes.Last(2).bHead && Lane.Rows[0].StableId == First && Doc.Set().Fingerprint == Initial && !Doc.Dirty());
		Lane.FoldAll();
		TestEqual(TEXT("Fold after reorder"), Lane.Lanes.Last().Members.Num(), 3);
		Lane.FoldAll();
		FDreamSkillAction Other = *Action;
		Other.StableId = FGuid::NewGuid();
		Lane.Populate(&Other, 60);
		TestTrue(TEXT("Other action independent"), Lane.Lanes[0].Track == TEXT("anim"));
		Populate();
		TestTrue(TEXT("Return preserves order"), Lane.Lanes.Last().Track == TEXT("anim"));
		Lane.ResetLaneOrder();
		TestTrue(TEXT("Restore author order"), Lane.Lanes[0].Track == TEXT("anim") && Lane.Orders.IsEmpty());

		// Modify only the workspace buffers. None of the example files are saved.
		Doc.Edit(Doc.Text().Replace(TEXT("Channels {"), TEXT("Channels {\n            Spare = Slot(SpareSlot, Group = SpareGroup)\n            Extra = Slot(ExtraSlot, Additive = true)")));
		if (!TestTrue(TEXT("Add vacant channels"), Doc.Valid() && Doc.Select(TEXT("CrossStrike.dsk")))) { return false; }
		Doc.Edit(Doc.Text().Replace(TEXT("on LeftArm sync Normalized"), TEXT("on   LeftArm sync Normalized // on LeftArm")));
		if (!TestTrue(TEXT("Comment retained"), Doc.Valid())) { return false; }
		const FString Before = Doc.Text();
		Populate();
		const int32 Left = RowFor(TEXT("LeftArm")), Right = RowFor(TEXT("RightArm")), Spare = RowFor(TEXT("Spare"));
		if (!TestTrue(TEXT("Distinct target rows"), Left >= 0 && Right >= 0 && Spare >= 0 && Lane.Lanes[Spare].Members.IsEmpty())) { return false; }
		const auto& Clip = Lane.Rows[Lane.Lanes[Left].Members[0]];
		const FGuid Id = Clip.StableId;
		const auto Down = Mouse(Lane.X(Geo, Clip.StartMs), Left + .5f);
		int32 Changes = 0;
		Lane.OnCommit = [this](FGuid, int32, int32) { AddError(TEXT("Vertical drop must not change time")); };
		Lane.OnError = [&](FString Message) { Error = MoveTemp(Message); };
		Lane.OnChangeChannel = [&](FGuid Selected, FName Channel)
		{
			if (ChangeAnimationChannel(Doc, State, Selected, Channel, Error)) { ++Changes; }
		};
		auto DragTo = [&](int32 Row)
		{
			const auto Up = Mouse(Lane.X(Geo, 300), Row + .5f);
			Lane.OnMouseButtonDown(Geo, Down);
			Lane.OnMouseMove(Geo, Up);
			TestTrue(TEXT("Target highlighted without retiming"), Lane.TargetLane == Row && Lane.Offset == 0);
			Lane.OnMouseButtonUp(Geo, Up);
		};
		DragTo(Right);
		TestTrue(TEXT("Occupied channel rejects drop"), Changes == 0 && !Error.IsEmpty() && Doc.Text() == Before);
		TestFalse(TEXT("Compiler also rejects overlapping target"), ChangeAnimationChannel(Doc, State, Id, TEXT("RightArm"), Error));
		TestFalse(TEXT("Unbound target rejected"), ChangeAnimationChannel(Doc, State, Id, TEXT("Missing"), Error));
		TestFalse(TEXT("Runtime additive mismatch rejected"), ChangeAnimationChannel(Doc, State, Id, TEXT("Extra"), Error));
		TestTrue(TEXT("Validation failures leave source intact"), Doc.Text() == Before && Doc.Valid());
		DragTo(Spare);
		const FString Expected = Before.Replace(TEXT("on   LeftArm sync"), TEXT("on   Spare sync"));
		TestTrue(TEXT("Only channel token changed"), Changes == 1 && Error.IsEmpty() && Doc.Text().Equals(Expected, ESearchCase::CaseSensitive)
			&& Doc.Text().Contains(TEXT("// on LeftArm")));
		Populate();
		const int32 Moved = RowFor(TEXT("Spare"));
		TestTrue(TEXT("Recompiled channel and same ID"), Moved >= 0 && Lane.Lanes[Moved].Members.Num() == 1
			&& Lane.Rows[Lane.Lanes[Moved].Members[0]].StableId == Id);
		TestTrue(TEXT("Single undo and redo"), Doc.Undo() && Doc.Text() == Before && Doc.Undo(true) && Doc.Text() == Expected);
		return !HasAnyErrors();
	}
}
#endif
