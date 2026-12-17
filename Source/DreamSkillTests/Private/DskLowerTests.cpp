// Copyright DreamMoon. All Rights Reserved.

#include "DskLower.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Lowering
{
	static bool Read(FAutomationTestBase& Test, const FString& Text, FDreamSkillDefinition& Skill, const TCHAR* ExpectedError = nullptr)
	{
		Lang::FDocument Doc;
		TArray<Lang::FDiagnostic> Errors;
		if (!Lang::Parse(Text, Doc, Errors, TEXT("Probe.dsk")))
		{
			Test.AddError(TEXT("Expected a syntactically valid input: ") + Text);
			return false;
		}
		TArray<Compiler::FIssue> Issues;
		const bool bBuilt = Compiler::LowerSkill(Doc, 60, Skill, Issues);
		if (ExpectedError)
		{
			return Test.TestTrue(TEXT("Reject with source location: ") + Text, !bBuilt && !Issues.IsEmpty()
				&& Issues.Last().Diagnostic.Code == ExpectedError && Issues.Last().Diagnostic.Span.Line > 0);
		}
		if (!bBuilt || !Issues.IsEmpty())
		{
			Test.AddError(Issues.IsEmpty() ? TEXT("Lowering failed without a diagnostic.") : Issues[0].Diagnostic.Message);
			return false;
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskLowerSkill, "DreamSkill.Compiler.Lower.NamedAction",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskLowerSkill::RunTest(const FString& Parameters)
	{
		const FString Source = TEXT(R"DSK(Skill Probe {
    Name = "霜刃"
    Entry = Slash
    Ability = GA_DreamSkill
    Tags = [Ability.Melee, Damage.Ice]
    Require { Blocked = [State.Dead] }
    Cost { Stamina = 20 }
    Cooldown = 1.5s
    Params { Float Scale = Table(DT_Rank, Level, Damage) }
    Hit Cut {
        Shape = Box
        Socket = Hand_L
        HalfExtent = (16cm, 28cm, 70cm)
        Policy = Interval(250ms)
        Power = Caster.Attack * Params.Scale
    }
    Action Slash {
        Duration = 1s
        Stage = "FrozenWorld.dstage"
        StageClock = Action
        Roles { Hero = Self }
        Timeline {
            hit
                100ms..600ms detect Cut every 125ms
            combo
                420ms..620ms window Chain
        }
        OnHit Cut once PerTarget { Sound(S_Ice, Hit.Point) }
        OnHit Cut once PerAction { Shake(CS_Heavy) }
        Transitions {
            Next -> Return on Input.Light within Chain when CanAct(Self) priority Medium else End
        }
    }
    Action Return { Duration = 300ms }
})DSK");
		FDreamSkillDefinition Skill;
		if (!Read(*this, Source, Skill)) { return false; }
		TestTrue(TEXT("Symbolic tags survive without registration"), Skill.TagNames.Num() == 2
			&& Skill.TagNames.Contains(TEXT("Damage.Ice")) && Skill.BlockedTagNames.Contains(TEXT("State.Dead")));
		TestTrue(TEXT("Skill-level costs"), Skill.CooldownMs == 1500 && Skill.Cost.FindRef(TEXT("Stamina")) == 20.f);
		TestTrue(TEXT("Preserve typed expression"), Skill.ParameterTypes.FindRef(TEXT("Scale")) == TEXT("Float")
			&& Skill.Parameters.FindRef(TEXT("Scale")) == TEXT("Table(DT_Rank, Level, Damage)"));
		const auto* Cut = Skill.FindHit(TEXT("Cut"));
		TestTrue(TEXT("Box and power expression"), Cut && Cut->HalfExtentCm == FVector(16, 28, 70) && Cut->RepeatIntervalMs == 250
			&& Cut->Power == TEXT("Caster.Attack * Params.Scale"));
		const auto* Action = Skill.FindAction(Skill.Entry);
		if (!TestTrue(TEXT("Action and edge"), Action && Action->Transitions.Num() == 1)) { return false; }
		TestTrue(TEXT("Separate hit interval"), Action->HitEvents.Num() == 1 && Action->HitEvents[0].EveryMs == 125);
		TestTrue(TEXT("Stage path and roles"), Action->Stage == TEXT("FrozenWorld.dstage") && Action->Roles.FindRef(TEXT("Hero")) == TEXT("Self"));
		TestTrue(TEXT("Keep each once scope"), Action->Handlers.Num() == 2 && Action->Handlers[0].Once == TEXT("PerTarget")
			&& Action->Handlers[1].Once == TEXT("PerAction"));
		const FDreamSkillTransition& Edge = Action->Transitions[0];
		TestTrue(TEXT("Internal route"), Edge.Id == TEXT("Next") && Edge.Target == TEXT("Return") && Edge.Window == TEXT("Chain")
			&& Edge.Priority == EDreamSkillPriority::Medium && Edge.Fallback == TEXT("End") && Edge.Guard == TEXT("CanAct(Self)"));
		TestTrue(TEXT("Named edge provenance"), Edge.SourceFile == TEXT("Probe.dsk") && Edge.SourceLine == 31);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskLowerKinds, "DreamSkill.Compiler.Lower.ProjectileAndPassive",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskLowerKinds::RunTest(const FString& Parameters)
	{
		FDreamSkillDefinition Skill;
		if (!Read(*this, TEXT(R"DSK(Skill Probe {
    Entry = Release
    Params { Float Charge = 0.6 }
    Projectile Arrow {
        Actor = BP_Arrow
        Speed = 4800cm/s
        Lifetime = 3s
        Policy = FirstTarget
        Power = Curve(CV_Power, Snapshot.Charge)
    }
    Action Release {
        Duration = 450ms
        Cost { Ammo = 1 }
        Snapshot { Charge = Params.Charge }
        Timeline {
            projectile
                3f spawn Arrow at BowTip toward Aim
        }
    }
})DSK"), Skill)) { return false; }
		TestTrue(TEXT("Projectile units"), Skill.Projectiles.Num() == 1 && Skill.Projectiles[0].SpeedCmPerSecond == 4800.f
			&& Skill.Projectiles[0].LifetimeMs == 3000 && Skill.Projectiles[0].Policy == TEXT("FirstTarget"));
		TestTrue(TEXT("Action cost separate from skill"), Skill.Cost.IsEmpty() && Skill.Actions.Num() == 1
			&& Skill.Actions[0].Cost.FindRef(TEXT("Ammo")) == 1.f && Skill.Actions[0].Snapshot.FindRef(TEXT("Charge")) == TEXT("Params.Charge"));
		if (!Read(*this, TEXT("Skill Probe {\nType = Passive\nEntry = Protect\nTrigger {\nOn = Combat.Damaged\nChance = 0.25\n}\n")
			TEXT("Action Protect {\nInstant = true\nExecute { Emit(Combat.ArmorGranted) }\n}\n}"), Skill)) { return false; }
		TestTrue(TEXT("Replace with instant passive"), Skill.Projectiles.IsEmpty() && Skill.bPassive && Skill.Trigger.FindRef(TEXT("Chance")) == TEXT("0.25")
			&& Skill.Actions.Num() == 1 && Skill.Actions[0].bInstant && Skill.Actions[0].Handlers.Num() == 1
			&& Skill.Actions[0].Handlers[0].Event == TEXT("Execute") && Skill.Actions[0].Handlers[0].Calls.Num() == 1);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskLowerFailures, "DreamSkill.Compiler.Lower.RejectInvalid",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskLowerFailures::RunTest(const FString& Parameters)
	{
		FDreamSkillDefinition Skill;
		Skill.SkillId = TEXT("Previous");
		const FString Prefix = TEXT("Skill Probe {\nEntry = A1\n");
		const FString Suffix = TEXT("\nAction A1 { Duration = 1s }\n}");
		for (const TCHAR* Bad : { TEXT("Cost { Stamina = 20cm }"), TEXT("Cooldown = 60cm"), TEXT("Typo = 1"),
			TEXT("Params { Float A = Params.Unknown }"), TEXT("Params {\nFloat A = Params.B\nFloat B = Params.A\n}"),
			TEXT("Hit Bad {\nShape = Capsule\nRadius = 20ms\n}"), TEXT("Trigger {\nOn = Combat.Damaged\nChance = 2\n}") })
		{
			Read(*this, Prefix + Bad + Suffix, Skill, TEXT("DSK4101"));
		}
		Read(*this, Prefix + TEXT("Cost { None = 5 }") + Suffix, Skill, TEXT("DSK1101"));
		Lang::FDocument Parsed;
		TArray<Lang::FDiagnostic> Errors;
		TestTrue(TEXT("Parser rejects case-insensitive duplicate before lowering"),
			!Lang::Parse(Prefix + TEXT("Cost {\nMana = 2\nmana = 5\n}") + Suffix, Parsed, Errors, TEXT("Probe.dsk"))
			&& !Errors.IsEmpty() && Errors[0].Code == TEXT("DSK2004"));
		for (const TCHAR* Bad : { TEXT("Transitions { Next -> Missing on Completed }"),
			TEXT("Transitions { Next -> End on Input.Light within Missing }"), TEXT("OnGrant Missing once PerAction { Shake(CS_Test) }"),
			TEXT("Timeline {\n hit\n   5ms detect Missing\n}"), TEXT("Timeline {\n projectile\n   5ms spawn Missing at BowTip toward Aim\n}") })
		{
			Read(*this, Prefix + TEXT("Action A1 {\nDuration = 1s\n") + Bad + TEXT("\n}\n}"), Skill, TEXT("DSK2101"));
		}
		TestEqual(TEXT("Retain previous definition"), Skill.SkillId, FName(TEXT("Previous")));
		return true;
	}
}
#endif
