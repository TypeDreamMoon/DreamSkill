// Copyright DreamMoon. All Rights Reserved.

#include "DskGraphEdit.h"
#include "SDskReplay.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::GraphEdit::Tests
{
	// The Training graph is only opened for reading. All mutations stay in this test's working copy.
	static bool Open(FWorkspace& Workspace)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		FString Error;
		return Plugin && Workspace.Open(Plugin->GetBaseDir() / TEXT("Examples/Training/Training.dsks"), Error) && Workspace.Valid();
	}

	static FGuid RouteId(const FWorkspace& Workspace, FName From, FName Id)
	{
		for (const auto& Route : Workspace.Set().Routes)
		{
			if (Route.From == From && Route.Edge.Id == Id) { return Route.StableId; }
		}
		return {};
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGraphReplay, "DreamSkill.Editor.Workspace.GraphEdit.CreateAndReplay",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FGraphReplay::RunTest(const FString& Parameters)
	{
		FWorkspace Doc;
		if (!TestTrue(TEXT("Open Training"), Open(Doc))) { return false; }
		FString Error;
		const FString Tree = Doc.Draft(TEXT("Footwork.dtr"));
		if (!AddAction(Doc, TEXT("Step"), TEXT("Strike"), 300, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("Add an action to the skill draft"), Doc.Current() == TEXT("Footwork.dsk") && Doc.FindAction(TEXT("Step.Strike")) &&
			Doc.MatchesDisk(Doc.Current()) && Doc.Dirty(Doc.Current()));
		FEdge Edge;
		Edge.Id = TEXT("Counter");
		Edge.From = TEXT("Step.Lean");
		Edge.To = TEXT("Step.Strike");
		Edge.Trigger = TEXT("IA_Step");
		Edge.Window = TEXT("Link");
		Edge.Priority = TEXT("High");
		Edge.Guard = TEXT("HasTag(Self, State.Ready)");
		if (!WriteEdge(Doc, {}, Edge, Error)) { AddError(Error); return false; }
		const FGuid Route = RouteId(Doc, Edge.From, Edge.Id);
		TestTrue(TEXT("New route in SkillRoutes with the mapped input"), Route.IsValid() && Doc.Current() == TEXT("Footwork.dtr")
			&& Doc.Text().Contains(TEXT("Counter from Step.Lean -> Step.Strike on Input.Step within Link when HasTag(Self, State.Ready) priority High")));
		TArray<FDreamSkillSimFrame> Frames;
		TestTrue(TEXT("Physical input takes higher-priority guarded edge and returns to Idle"),
			RunInputs(Doc, TEXT("0 IA_Step\n220 IA_Step Tag=State.Ready\n520"), Frames, Error) && Frames.Num() == 3
			&& Frames[1].State == TEXT("Step.Strike") && Frames[1].Edge == TEXT("Counter") && Frames[1].bConsumed && Frames[2].State == TEXT("Idle"));
		TestTrue(TEXT("Without the tag the original branch wins"), RunInputs(Doc, TEXT("0 IA_Step\n220 IA_Step"), Frames, Error)
			&& Frames.Num() == 2 && Frames[1].State == TEXT("Step.Pivot"));
		Edge.To = TEXT("Step.Pivot");
		Edge.Fallback = TEXT("Step.Strike");
		Edge.Guard = TEXT("!HasGrant(Blocked)");
		if (!WriteEdge(Doc, Route, Edge, Error)) { AddError(Error); return false; }
		FEdge Read;
		TestTrue(TEXT("Redirect in place, retain scoped ID and apply fallback"), ReadEdge(Doc, Route, Read, Error) && Read.To == Edge.To
			&& Read.Guard == Edge.Guard && Read.Trigger == TEXT("Input.Step") && Read.Fallback == Edge.Fallback);
		TestTrue(TEXT("Delete exactly one line, undo each graph operation separately"), RemoveEdge(Doc, Route, Error)
			&& Doc.Text().Equals(Tree, ESearchCase::CaseSensitive) && Doc.Undo() && Doc.Text().Contains(TEXT("else Step.Strike"))
			&& Doc.Undo() && !Doc.Text().Contains(TEXT("else Step.Strike")) && Doc.Undo() && !Doc.Dirty(TEXT("Footwork.dtr"))
			&& Doc.FindAction(TEXT("Step.Strike")) && Doc.Undo() && !Doc.FindAction(TEXT("Step.Strike")) && !Doc.Dirty());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGraphSource, "DreamSkill.Editor.Workspace.GraphEdit.AuthoredEdges",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FGraphSource::RunTest(const FString& Parameters)
	{
		FWorkspace Doc;
		if (!TestTrue(TEXT("Open Training"), Open(Doc))) { return false; }
		FString Error;
		const FString Skill = TEXT("Footwork.dsk");
		const FString File = TEXT("Footwork.dtr");
		const FString Original = Doc.Draft(Skill).Replace(TEXT("within Link"), TEXT("within Link // preserve"))
			.Replace(TEXT("\r\n"), TEXT("\n")).Replace(TEXT("\n"), TEXT("\r\n"));
		if (!Doc.ApplyDraft(Skill, Original, Error)) { AddError(Error); return false; }
		const FGuid Link = RouteId(Doc, TEXT("Step.Lean"), TEXT("LinkStep"));
		FEdge Edge;
		if (!ReadEdge(Doc, Link, Edge, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("Qualify local destination for the graph"), Edge.To == TEXT("Step.Pivot") && Edge.Window == TEXT("Link"));
		Edge.To = TEXT("Step.Lean");
		Edge.Priority = TEXT("Medium");
		Edge.Guard = TEXT("HasGrant(Ready)");
		Edge.Fallback = TEXT("Step.Pivot");
		if (!WriteEdge(Doc, Link, Edge, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("Rewrite the local transition only"), Doc.Text().Equals(Original.Replace(
			TEXT("LinkStep -> Pivot on Input.Step within Link"),
			TEXT("LinkStep -> Lean on Input.Step within Link when HasGrant(Ready) priority Medium else Pivot")), ESearchCase::CaseSensitive));
		TestTrue(TEXT("Remove a local transition without deleting its comment"), RemoveEdge(Doc, Link, Error)
			&& Doc.Text().Contains(TEXT("// preserve\r\n")) && !Doc.Text().Contains(TEXT("LinkStep")) && Doc.Undo() && Doc.Undo());
		const FString Tree = Doc.Draft(File).Replace(TEXT("Begin from Idle"),
			TEXT("Death from Alive.* -> Dead on Combat.Death priority Critical\n")
			TEXT("        Override Step.Lean.LinkStep -> Step.Pivot on Input.Step within Link priority High // keep\n")
			TEXT("        Begin from Idle"));
		if (!Doc.ApplyDraft(File, Tree, Error)) { AddError(Error); return false; }
		const FGuid Death = RouteId(Doc, TEXT("Step.Lean"), TEXT("Death"));
		TestTrue(TEXT("Wildcard expansion is read-only"), Death.IsValid() && !RemoveEdge(Doc, Death, Error) && !Error.IsEmpty() && Doc.Text() == Tree);
		if (!ReadEdge(Doc, Link, Edge, Error)) { AddError(Error); return false; }
		Edge.Priority = TEXT("Low");
		TestTrue(TEXT("Keep override spelling and inline comment"), WriteEdge(Doc, Link, Edge, Error)
			&& Doc.Text().Contains(TEXT("Override Step.Lean.LinkStep -> Step.Pivot on Input.Step within Link priority Low // keep")));
		TestTrue(TEXT("Deleting the override reveals the underlying edge"), RemoveEdge(Doc, Link, Error)
			&& ReadEdge(Doc, Link, Edge, Error) && Edge.Priority == TEXT("Normal") && Doc.Draft(Skill).Equals(Original, ESearchCase::CaseSensitive));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGraphRemoveAction, "DreamSkill.Editor.Workspace.GraphEdit.RemoveAction",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FGraphRemoveAction::RunTest(const FString& Parameters)
	{
		FWorkspace Doc;
		if (!TestTrue(TEXT("Open Training"), Open(Doc))) { return false; }
		FString Error;
		const FString File = TEXT("Footwork.dsk");
		const FString Tree = TEXT("Footwork.dtr");
		const FString OriginalTree = Doc.Draft(Tree);
		TestTrue(TEXT("Host, entry and referenced action cannot be removed"),
			!RemoveAction(Doc, TEXT("Idle"), Error) && !RemoveAction(Doc, TEXT("Step.Lean"), Error) &&
			!RemoveAction(Doc, TEXT("Step.Pivot"), Error) && Error.Contains(TEXT("LinkStep")) && !Doc.Dirty());

		const FName State = TEXT("Step.Turn");
		const FString Block = TEXT("Action Turn {\r\n        Duration = 200ms\r\n        Transitions { Exit -> End on Completed }\r\n    }");
		const FString Decorated = Doc.Draft(File).Replace(TEXT("\r\n"), TEXT("\n")).Replace(TEXT("\n"), TEXT("\r\n"))
			.Replace(TEXT("    Action Pivot"), *(TEXT("    // before\r\n    ") + Block + TEXT(" // after\r\n    Action Pivot")));
		if (!Doc.ApplyDraft(File, Decorated, Error)) { AddError(Error); return false; }
		FEdge Edge;
		const FGuid Link = RouteId(Doc, TEXT("Step.Lean"), TEXT("LinkStep"));
		if (!ReadEdge(Doc, Link, Edge, Error)) { AddError(Error); return false; }
		Edge.Fallback = State;
		if (!WriteEdge(Doc, Link, Edge, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("Local fallback counts as a reference"), !RemoveAction(Doc, State, Error) && Error.Contains(TEXT("LinkStep")) && Doc.Undo());
		Edge = {};
		Edge.Id = TEXT("Back");
		Edge.From = State;
		Edge.To = TEXT("Step.Lean");
		Edge.Trigger = TEXT("Input.Step");
		if (!WriteEdge(Doc, {}, Edge, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("External outgoing edge blocks removal without editing the tree"),
			!RemoveAction(Doc, State, Error) && Error.Contains(TEXT("Back")) && Doc.Current() == Tree && Doc.Undo());
		Edge.From = TEXT("Step.Pivot");
		Edge.To = State;
		if (!WriteEdge(Doc, {}, Edge, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("External incoming edge also blocks removal"), !RemoveAction(Doc, State, Error) && Error.Contains(TEXT("Back")) && Doc.Undo());

		const FString Set = TEXT("Training.dsks");
		const FString Shared = Doc.Draft(Set).Replace(TEXT("Skills { Step = Footwork }"), TEXT("Skills {\n        Step = Footwork\n        Clone = Footwork\n    }"));
		if (!Doc.ApplyDraft(Set, Shared, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("Protect shared skill"), Doc.FindAction(TEXT("Clone.Turn")) && !RemoveAction(Doc, State, Error) && Doc.Undo());
		if (!RemoveAction(Doc, State, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("Only the requested block disappears, preserving comments and CRLF"),
			!Doc.FindAction(State) && Doc.Text().Equals(Decorated.Replace(*Block, TEXT("")), ESearchCase::CaseSensitive) &&
			Doc.Draft(Tree).Equals(OriginalTree, ESearchCase::CaseSensitive) && !Doc.Dirty(Set) && !Doc.Dirty(Tree) && Doc.MatchesDisk(File));
		TestTrue(TEXT("One undo restores the entire action"), Doc.Undo() && Doc.FindAction(State) &&
			Doc.Text().Equals(Decorated, ESearchCase::CaseSensitive) && Doc.Undo(true) && !Doc.FindAction(State));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGraphReject, "DreamSkill.Editor.Workspace.GraphEdit.RejectInvalid",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FGraphReject::RunTest(const FString& Parameters)
	{
		FWorkspace Doc;
		if (!TestTrue(TEXT("Open Training"), Open(Doc))) { return false; }
		FString Error;
		const FString Before = Doc.Set().Fingerprint;
		if (!AddAction(Doc, TEXT("Step"), TEXT("Roll"), 150, Error) || !Doc.Undo()) { AddError(Error); return false; }
		TestTrue(TEXT("Reject duplicates, reserved names and syntax injection"), !AddAction(Doc, TEXT("Step"), TEXT("lean"), 100, Error)
			&& !AddAction(Doc, TEXT("Step"), TEXT("End"), 100, Error) && !AddAction(Doc, TEXT("Step"), TEXT("X }\nAction Y"), 100, Error));
		FEdge Edge;
		const FGuid Link = RouteId(Doc, TEXT("Step.Lean"), TEXT("LinkStep"));
		if (!ReadEdge(Doc, Link, Edge, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("Refuse duplicate scoped IDs or same-priority overlap"), !WriteEdge(Doc, {}, Edge, Error));
		Edge.Id = TEXT("NewLink");
		TestFalse(TEXT("Refuse overlapping route"), WriteEdge(Doc, {}, Edge, Error));
		Edge.Priority = TEXT("High");
		Edge.Guard = TEXT("HasGrant(Ready)\nExtra from Idle -> Step.Lean on Input.Step");
		TestFalse(TEXT("Reject multiline guard"), WriteEdge(Doc, {}, Edge, Error));
		Edge.Guard = TEXT("HasGrant(Ready) //");
		TestFalse(TEXT("Reject comment swallowing"), WriteEdge(Doc, {}, Edge, Error));
		Edge.Priority = NAME_None;
		Edge.Guard = TEXT("HasGrant(Ready) priority High");
		TestFalse(TEXT("Reject priority injection parsed outside the guard"), WriteEdge(Doc, {}, Edge, Error));
		Edge.Guard.Reset();
		Edge.Priority = TEXT("High");
		Edge.Trigger = TEXT("Input.Unknown");
		TestFalse(TEXT("Refuse an unmapped input"), WriteEdge(Doc, {}, Edge, Error));
		Edge.Trigger = TEXT("Input.Step");
		Edge.Window = TEXT("Unknown");
		TestFalse(TEXT("Refuse a missing window"), WriteEdge(Doc, {}, Edge, Error));
		Edge.Window = TEXT("Link");
		Edge.To = TEXT("Step.Missing");
		TestFalse(TEXT("Refuse a missing destination"), WriteEdge(Doc, {}, Edge, Error));
		TestTrue(TEXT("Failures preserve drafts, active file, compiled data and redo"), !Doc.Dirty() && Doc.Current() == TEXT("Footwork.dsk")
			&& Doc.Set().Fingerprint == Before && Doc.Valid() && Doc.Undo(true) && Doc.FindAction(TEXT("Step.Roll")));
		return !HasAnyErrors();
	}
}
#endif
