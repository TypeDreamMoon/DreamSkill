// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillExecution.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::ExecutionTests
{
	static FDreamSkillDefinition MakeSword()
	{
		FDreamSkillDefinition Skill;
		Skill.SkillId = TEXT("SwordCombo");
		Skill.Version = 12;
		Skill.Entry = TEXT("A1");
		FDreamSkillAction& First = Skill.Actions.AddDefaulted_GetRef();
		First.Id = Skill.Entry;
		First.DurationMs = 850;
		FDreamSkillWindow& Chain = First.Windows.AddDefaulted_GetRef();
		Chain.Id = TEXT("Chain");
		Chain.Kind = TEXT("Combo");
		Chain.StartMs = 420;
		Chain.EndMs = 620;
		FDreamSkillAction& Second = Skill.Actions.AddDefaulted_GetRef();
		Second.Id = TEXT("A2");
		Second.DurationMs = 900;
		return Skill;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamSkillExecutionIsolation, "DreamSkill.Core.Execution.SharedDefinition",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDreamSkillExecutionIsolation::RunTest(const FString& Parameters)
	{
		FDreamSkillPublication Published;
		FDreamSkillExecution Left;
		FDreamSkillExecution Right;
		const FGuid Owner = FGuid::NewGuid();
		TestFalse(TEXT("cannot start before publication"), Left.Begin(Owner, Published));
		TestFalse(TEXT("empty handle never active"), Left.IsCurrent({}));
		FString Error;
		if (!Published.Publish(MakeSword(), Error)) { AddError(Error); return false; }
		TestFalse(TEXT("owner required"), Left.Begin(FGuid(), Published));
		if (!Left.Begin(Owner, Published) || !Right.Begin(FGuid::NewGuid(), Published))
		{
			AddError(TEXT("Both owners must be able to start."));
			return false;
		}
		const FDreamSkillActionHandle A = Left.GetHandle();
		const FDreamSkillActionHandle B = Right.GetHandle();
		TestTrue(TEXT("share one definition"), Left.GetDefinition() == Right.GetDefinition());
		TestTrue(TEXT("independent identities"), A.Owner != B.Owner && A.ExecutionId != B.ExecutionId);
		TestTrue(TEXT("first owner opens window"), Left.AdvanceTo(A, 420) && Left.IsWindowOpen(TEXT("Chain")));
		TestTrue(TEXT("second owner still before open"), Right.AdvanceTo(B, 419) && !Right.IsWindowOpen(TEXT("Chain")));
		TestFalse(TEXT("foreign callback rejected"), Right.EnterAction(A, TEXT("A2")));
		TestFalse(TEXT("missing target rejected"), Left.EnterAction(A, TEXT("Missing")));
		TestTrue(TEXT("failed entry did not reset state"), Left.IsCurrent(A) && Left.GetLocalTimeMs() == 420);
		TestTrue(TEXT("first owner takes A2"), Left.EnterAction(A, TEXT("A2")));
		TestEqual(TEXT("action clock reset"), Left.GetLocalTimeMs(), 0);
		TestFalse(TEXT("A2 has no A1 window"), Left.IsWindowOpen(TEXT("Chain")));
		TestTrue(TEXT("other cast untouched"), Right.IsCurrent(B) && Right.GetLocalTimeMs() == 419);
		TestTrue(TEXT("right boundary excluded"), Right.AdvanceTo(B, 620) && !Right.IsWindowOpen(TEXT("Chain")));
		TestFalse(TEXT("duplicate sample"), Right.AdvanceTo(B, 620));
		TestFalse(TEXT("backwards sample"), Right.AdvanceTo(B, 420));
		TestFalse(TEXT("past duration"), Right.AdvanceTo(B, 851));
		TestEqual(TEXT("failed samples leave position unchanged"), Right.GetLocalTimeMs(), 620);
		TestTrue(TEXT("finish only the second cast"), Right.Finish(B) && Left.IsActive());
		TestTrue(TEXT("finish first cast"), Left.Finish(Left.GetHandle()));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamSkillExecutionVersions, "DreamSkill.Core.Execution.VersionHandoff",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDreamSkillExecutionVersions::RunTest(const FString& Parameters)
	{
		FDreamSkillDefinition Candidate = MakeSword();
		FDreamSkillPublication Published;
		FDreamSkillExecution Active;
		FDreamSkillExecution Next;
		FString Error;
		if (!Published.Publish(Candidate, Error)) { AddError(Error); return false; }
		if (!Active.Begin(FGuid::NewGuid(), Published)) { AddError(TEXT("Expected an active cast.")); return false; }
		const TWeakPtr<const FDreamSkillDefinition> Old = Active.GetDefinition();
		const FDreamSkillActionHandle A1 = Active.GetHandle();

		Candidate.Version = 13;
		Candidate.Actions[0].Windows[0].StartMs = 500;
		Candidate.Actions[1].DurationMs = -1;
		TestFalse(TEXT("invalid candidate refused"), Published.Publish(Candidate, Error));
		TestFalse(TEXT("invalid candidate diagnosed"), Error.IsEmpty());
		TestTrue(TEXT("last good version remains published"), Published.Acquire() == Active.GetDefinition());
		TestTrue(TEXT("editable input cannot change active window"), Active.AdvanceTo(A1, 420) && Active.IsWindowOpen(TEXT("Chain")));
		Candidate.Actions[1].DurationMs = 600;
		Candidate.SkillId = TEXT("OtherSkill");
		TestFalse(TEXT("different skill refused"), Published.Publish(Candidate, Error));
		Candidate.SkillId = TEXT("SwordCombo");
		if (!Published.Publish(Candidate, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("recovery clears prior error"), Error.IsEmpty());
		TestFalse(TEXT("same version refused"), Published.Publish(Candidate, Error));
		TestFalse(TEXT("out of order publication refused"), Published.Publish(MakeSword(), Error));
		TestFalse(TEXT("cannot replace active cast"), Active.Begin(A1.Owner, Published));
		TestTrue(TEXT("old cast can still chain"), Active.EnterAction(A1, TEXT("A2")));
		TestEqual(TEXT("old chain version"), Active.GetHandle().Version, 12);
		TestTrue(TEXT("A2 has original duration"), Active.AdvanceTo(Active.GetHandle(), 900));
		if (!Next.Begin(FGuid::NewGuid(), Published)) { AddError(TEXT("Expected new cast.")); return false; }
		TestEqual(TEXT("new cast uses new version"), Next.GetHandle().Version, 13);
		TestTrue(TEXT("new window is later"), Next.AdvanceTo(Next.GetHandle(), 420) && !Next.IsWindowOpen(TEXT("Chain")));
		TestTrue(TEXT("new chain"), Next.EnterAction(Next.GetHandle(), TEXT("A2")));
		TestFalse(TEXT("new A2 duration enforced"), Next.AdvanceTo(Next.GetHandle(), 601));
		TestTrue(TEXT("old cast holds retired version"), Old.IsValid());
		TestTrue(TEXT("retire old cast"), Active.Finish(Active.GetHandle()));
		TestFalse(TEXT("retired version released"), Old.IsValid());
		TestTrue(TEXT("current version remains usable"), Next.AdvanceTo(Next.GetHandle(), 600));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamSkillExecutionHandles, "DreamSkill.Core.Execution.StaleCallbacks",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDreamSkillExecutionHandles::RunTest(const FString& Parameters)
	{
		FDreamSkillPublication Published;
		FString Error;
		if (!Published.Publish(MakeSword(), Error)) { AddError(Error); return false; }
		FDreamSkillExecution Execution;
		const FGuid Owner = FGuid::NewGuid();
		if (!Execution.Begin(Owner, Published)) { AddError(TEXT("Expected active cast.")); return false; }
		const FDreamSkillActionHandle First = Execution.GetHandle();
		FDreamSkillActionHandle Wrong = First;
		Wrong.Owner = FGuid::NewGuid();
		TestFalse(TEXT("wrong owner alone"), Execution.Finish(Wrong));
		Wrong = First;
		++Wrong.Version;
		TestFalse(TEXT("wrong version alone"), Execution.Finish(Wrong));
		Wrong = First;
		Wrong.ActionId = TEXT("A2");
		TestFalse(TEXT("wrong action alone"), Execution.Finish(Wrong));

		TestTrue(TEXT("re-enter same action"), Execution.EnterAction(First, First.ActionId));
		const FDreamSkillActionHandle Second = Execution.GetHandle();
		TestTrue(TEXT("new generation within cast"), First.ExecutionId == Second.ExecutionId && Second.Generation == First.Generation + 1);
		TestFalse(TEXT("stale position"), Execution.AdvanceTo(First, 420));
		TestFalse(TEXT("stale transition"), Execution.EnterAction(First, TEXT("A2")));
		TestFalse(TEXT("stale end"), Execution.Finish(First));
		TestTrue(TEXT("new action unchanged"), Execution.IsCurrent(Second) && Execution.GetLocalTimeMs() == 0);
		TestTrue(TEXT("matching end"), Execution.Finish(Second));
		TestFalse(TEXT("duplicate end"), Execution.Finish(Second));
		TestFalse(TEXT("inactive cast has no window"), Execution.IsWindowOpen(TEXT("Chain")));
		TestTrue(TEXT("same owner recasts same version"), Execution.Begin(Owner, Published));
		const FDreamSkillActionHandle Recast = Execution.GetHandle();
		TestTrue(TEXT("same generation but different execution"), First.Generation == Recast.Generation && First.ExecutionId != Recast.ExecutionId);
		TestFalse(TEXT("previous execution cannot finish this cast"), Execution.Finish(First));
		TestTrue(TEXT("new cast still owned"), Execution.IsCurrent(Recast));
		return true;
	}
}
#endif
