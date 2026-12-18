// Copyright DreamMoon. All Rights Reserved.

#include "SDskGraph.h"
#include "DskWorkspace.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::Tests
{
	static bool GraphExample(const TSharedRef<FWorkspace>& Document)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		FString Error;
		return Plugin && Document->Open(Plugin->GetBaseDir() / TEXT("Examples/Training/Training.dsks"), Error) && Document->Valid();
	}

	static FPointerEvent GraphPointer(FVector2f Position, float Wheel = 0)
	{
		const TSet<FKey> Buttons{EKeys::LeftMouseButton};
		return FPointerEvent(0, Position, Position, Buttons, EKeys::LeftMouseButton, Wheel, FModifierKeysState());
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGraphGestures, "DreamSkill.Editor.Workspace.GraphWidget.Gestures",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FGraphGestures::RunTest(const FString&)
	{
		auto Doc = MakeShared<FWorkspace>();
		if (!TestTrue(TEXT("Open graph example"), GraphExample(Doc))) { return false; }
		auto Graph = SNew(SDskGraph, Doc);
		const FName Lean = TEXT("Step.Lean");
		const auto Geo = FGeometry::MakeRoot(FVector2f(640, 300), FSlateLayoutTransform());
		Graph->Populate(Lean);
		Graph->Tick(Geo, 0, 0);
		if (!TestTrue(TEXT("Local view includes entry and both outgoing transitions"),
			Graph->Cards.Num() == 4 && Graph->Wires.Num() == 3 && Graph->Scale > 0.6f)) { return false; }
		for (const auto& Card : Graph->Cards)
		{
			const auto Corner = Graph->Screen(Card.Pos);
			const auto End = Graph->Screen(Card.Pos + FVector2f(SDskGraph::W, Graph->H));
			TestTrue(TEXT("Card fits compact canvas"), Corner.X > 0 && End.X < 640 && Corner.Y > 32 && End.Y < 276);
		}
		const FVector2f Initial = Graph->Cards[0].Pos;
		const FVector2f Center = Graph->Screen(Initial + FVector2f(74, 32));
		const FVector2f Moved = Center + FVector2f(26, 19);
		Graph->OnMouseButtonDown(Geo, GraphPointer(Center));
		Graph->OnMouseMove(Geo, GraphPointer(Moved));
		TestTrue(TEXT("Node follows the pointer"), Graph->Cards[0].Pos != Initial);
		Graph->OnKeyDown(Geo, FKeyEvent(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0));
		TestTrue(TEXT("Escape restores layout"), Graph->Cards[0].Pos == Initial);
		Graph->OnMouseButtonDown(Geo, GraphPointer(Center));
		Graph->OnMouseMove(Geo, GraphPointer(Moved));
		Graph->OnMouseButtonUp(Geo, GraphPointer(Moved));
		const FVector2f Saved = Graph->Cards[0].Pos;
		Graph->Populate(Lean);
		TestTrue(TEXT("Layout survives refresh without source edits"), Saved != Initial && Graph->Cards[0].Pos == Saved && !Doc->Dirty());
		const FVector2f Anchor = Graph->World(Center);
		const float Previous = Graph->Scale;
		Graph->OnMouseWheel(Geo, GraphPointer(Center, 1));
		TestTrue(TEXT("Zoom stays anchored"), Graph->Scale > Previous && (Graph->World(Center) - Anchor).Size() < 0.01f);
		const auto Pan = Graph->Pan;
		Graph->OnMouseButtonDown(Geo, GraphPointer({15, 48}));
		Graph->OnMouseMove(Geo, GraphPointer({60, 80}));
		Graph->OnMouseButtonUp(Geo, GraphPointer({60, 80}));
		TestTrue(TEXT("Blank canvas pans"), Graph->Pan == Pan + FVector2f(45, 32));
		Graph->Mode(true);
		TestTrue(TEXT("All transitions visible"), Graph->Wires.Num() == Doc->Set().Routes.Num());
		const auto* Attempt = Doc->Set().Routes.FindByPredicate([](const auto& R) { return R.Edge.Id == TEXT("LinkStep"); });
		if (!TestNotNull(TEXT("Replay route"), Attempt)) { return false; }
		Graph->Mode(false);
		Graph->Populate(TEXT("Idle"), Attempt->StableId);
		TestTrue(TEXT("Keep the attempted edge even outside current neighbors"),
			Graph->Wires.ContainsByPredicate([&](const auto& Wire) { return Wire.Id == Attempt->StableId && Graph->Attempt == Wire.Id; }));
		FString Source;
		int32 Line = 0;
		Graph->OnSource = [&](FString File, int32 At) { Source = File; Line = At; };
		Graph->Reveal(Lean);
		TestTrue(TEXT("Locate action declaration"), Source == TEXT("Footwork.dsk") && Line > 1);
		Graph->Reveal(NAME_None, Attempt->StableId);
		TestTrue(TEXT("Locate selected transition"), Source == Attempt->Edge.SourceFile && Line == Attempt->Edge.SourceLine);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGraphAuthoring, "DreamSkill.Editor.Workspace.GraphWidget.Authoring",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FGraphAuthoring::RunTest(const FString&)
	{
		auto Doc = MakeShared<FWorkspace>();
		if (!GraphExample(Doc)) { AddError(TEXT("Training example missing")); return false; }
		auto Graph = SNew(SDskGraph, Doc);
		const auto Geo = FGeometry::MakeRoot(FVector2f(640, 300), FSlateLayoutTransform());
		int32 Edits = 0;
		Graph->OnChanged = [&](FName) { ++Edits; };
		Graph->Populate(TEXT("Step.Lean"));
		Graph->NewAction();
		Graph->NameField->SetText(INVTEXT("Strike"));
		Graph->TimeField->SetText(INVTEXT("420"));
		Graph->Apply();
		Graph->Tick(Geo, 0, 0);
		const auto* Strike = Doc->FindAction(TEXT("Step.Strike"));
		if (!TestTrue(TEXT("Create and focus an action"), Strike && Strike->DurationMs == 420 && Graph->bGlobal && Edits == 1))
		{
			AddError(Graph->Failure);
			return false;
		}
		Graph->ConfirmRemoveAction();
		TestTrue(TEXT("Delete opens a separate confirmation"), Graph->bRemoveAction && Doc->FindAction(TEXT("Step.Strike")));
		Graph->CloseForm();
		TestTrue(TEXT("Cancel preserves new action"), !Graph->bRemoveAction && Doc->FindAction(TEXT("Step.Strike")));
		auto Find = [&](FName State) { return Graph->Cards.IndexOfByPredicate([State](const auto& Card) { return Card.State == State; }); };
		const int32 A = Find(TEXT("Step.Lean")), B = Find(TEXT("Step.Strike"));
		if (!TestTrue(TEXT("Both endpoints visible"), A >= 0 && B >= 0)) { return false; }
		const auto Output = Graph->Screen(Graph->Pin(A, true));
		const auto Input = Graph->Screen(Graph->Pin(B, false));
		Graph->OnMouseButtonDown(Geo, GraphPointer(Output));
		Graph->OnMouseMove(Geo, GraphPointer(Input));
		Graph->OnMouseButtonUp(Geo, GraphPointer(Input));
		if (!TestTrue(TEXT("Pin gesture opens a pending edge"), Graph->Form->GetVisibility() == EVisibility::Visible
			&& Graph->Origin == TEXT("Step.Lean") && Graph->Destination && Graph->Destination->GetText().ToString() == TEXT("Step.Strike"))) { return false; }
		Graph->NameField->SetText(INVTEXT("Dash"));
		Graph->Window->SetText(INVTEXT("Missing"));
		Graph->Apply();
		TestTrue(TEXT("Rejected condition keeps form and old draft"), !Graph->Failure.IsEmpty() && Edits == 1 && !Doc->Dirty(TEXT("Footwork.dtr")));
		Graph->Window->SetText(INVTEXT("Link"));
		Graph->Guard->SetText(INVTEXT("HasGrant(Ready)"));
		Graph->Apply();
		const auto* Route = Doc->Set().Routes.FindByPredicate([](const auto& R) { return R.Edge.Id == TEXT("Dash"); });
		if (!TestTrue(TEXT("Commit new conditional route"), Route && Route->Edge.Window == TEXT("Link") && Edits == 2))
		{
			AddError(Graph->Failure);
			return false;
		}
		const FGuid Id = Route->StableId;
		Graph->EditEdge(Id);
		Graph->Guard->SetText(INVTEXT("!HasGrant(Blocked)"));
		Graph->Apply();
		TestTrue(TEXT("Edit existing edge"), Edits == 3 && Doc->Text().Contains(TEXT("!HasGrant(Blocked)")));
		Graph->EditEdge(Id);
		Graph->DeleteEdge();
		TestTrue(TEXT("First click only confirms"), Edits == 3 && Graph->bConfirm);
		Graph->DeleteEdge();
		TestTrue(TEXT("Remove and undo one transition"), Edits == 4 && !Doc->Text().Contains(TEXT("Dash"))
			&& Doc->Undo() && Doc->Text().Contains(TEXT("!HasGrant(Blocked)")));
		return !HasAnyErrors();
	}
}
#endif
