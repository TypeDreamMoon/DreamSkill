// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillControls.h"
#include "DskLower.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Controls
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskControlRanges, "DreamSkill.Runtime.Controls.Ranges",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskControlRanges::RunTest(const FString& Parameters)
	{
		const FString Source = TEXT(R"DSK(Skill Probe {
    Entry = Cast
    Action Cast {
        Duration = 2.5s
        Timeline {
            control
                0s..2.1s block Input . Attack
                2s..2.2s block Input.Dodge
        }
    }
    Action Draw {
        Duration = 300ms
        Timeline {
            control
                0%..100% moveScale 0.65
                100ms..200ms moveScale 0
        }
    }
    Action Hold {
        Duration = 1.2s
        Timeline {
            control
                0%..100% moveScale 0.40
        }
    }
})DSK");
		Lang::FDocument Doc;
		TArray<Lang::FDiagnostic> Errors;
		TArray<Compiler::FIssue> Issues;
		auto* Asset = NewObject<UDreamSkillAsset>();
		if (!TestTrue(TEXT("Parse control tracks"), Lang::Parse(Source, Doc, Errors, TEXT("Probe.dsk")))
			|| !TestTrue(TEXT("Lower timed ranges"), Compiler::LowerSkill(Doc, 60, Asset->Definition, Issues))) { return false; }

		auto* Set = NewObject<UDreamSkillSet>();
		Set->SetId = TEXT("Rin");
		Set->Skills.Add(TEXT("Ultimate"), Asset);
		Set->Inputs.Add(TEXT("IA_Light"), TEXT("Input.Light"));
		Set->Inputs.Add(TEXT("IA_Alt"), TEXT("Input.Light"));
		Set->Inputs.Add(TEXT("IA_Bow"), TEXT("Input.Bow"));
		Set->Inputs.Add(TEXT("IA_Dodge"), TEXT("Input.Dodge"));
		Set->InputGroups.Add(TEXT("Attack"), TEXT("[Input.Light, Input.Bow]"));

		FString Error;
		FDreamSkillControls Binding;
		if (!Set->Validate(Error) || !Binding.Bind(*Set, Error)) { AddError(Error); return false; }
		Set->InputGroups.Reset();
		Set->Inputs.Reset();
		const auto Blocked = [&](FName Trigger, int64 Ms)
		{
			return Binding.IsBlocked(TEXT("Ultimate"), TEXT("Cast"), Ms, Trigger);
		};
		TestTrue(TEXT("Snapshot expands logical names, aliases and both phases"), Blocked(TEXT("Input.Light"), 0)
			&& Blocked(TEXT("IA_Light"), 0) && Blocked(TEXT("IA_Alt.Released"), 1)
			&& Blocked(TEXT("Input.Bow.Released"), 2099) && Blocked(TEXT("IA_Bow"), 2099));
		TestTrue(TEXT("Group closes at 2100 ms"), !Blocked(TEXT("Input.Light"), -1)
			&& !Blocked(TEXT("IA_Light"), 2100) && !Blocked(TEXT("Input.Bow"), MAX_int64));
		TestTrue(TEXT("Single command is independent of the group"), !Blocked(TEXT("IA_Dodge"), 1999)
			&& Blocked(TEXT("Input.Dodge"), 2000) && Blocked(TEXT("IA_Dodge"), 2100) && !Blocked(TEXT("IA_Dodge"), 2200));
		TestTrue(TEXT("Scope excludes signals and unrelated slots or actions"), !Blocked(TEXT("Combat.Death"), 0)
			&& !Binding.IsBlocked(TEXT("Other"), TEXT("Cast"), 0, TEXT("IA_Bow"))
			&& !Binding.IsBlocked(TEXT("Ultimate"), TEXT("Draw"), 0, TEXT("IA_Bow")));
		const auto Draw = [&](int64 Ms) { return Binding.MoveScale(TEXT("Ultimate"), TEXT("Draw"), Ms); };
		TestTrue(TEXT("Most restrictive limit wins during overlap"), Draw(0) == 0.65f && Draw(100) == 0.f
			&& Draw(199) == 0.f && Draw(200) == 0.65f && Draw(300) == 1.f);
		TestTrue(TEXT("Hold starts a fresh local clock"), Binding.MoveScale(TEXT("Ultimate"), TEXT("Hold"), 0) == 0.4f
			&& Binding.MoveScale(TEXT("Ultimate"), TEXT("Hold"), 1200) == 1.f);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskControlValidation, "DreamSkill.Runtime.Controls.Validation",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskControlValidation::RunTest(const FString& Parameters)
	{
		auto* Set = NewObject<UDreamSkillSet>();
		auto* Asset = NewObject<UDreamSkillAsset>();
		Set->SetId = TEXT("Rin");
		Asset->Definition.SkillId = TEXT("SwordCombo");
		Asset->Definition.Entry = TEXT("A1");
		Set->Skills.Add(TEXT("Sword"), Asset);
		Set->Inputs.Add(TEXT("IA_Light"), TEXT("Input.Light"));
		Set->InputGroups.Add(TEXT("Attack"), TEXT("[Input.Light]"));
		auto& Action = Asset->Definition.Actions.AddDefaulted_GetRef();
		Action.Id = TEXT("A1");
		Action.DurationMs = 500;
		auto& Clip = Action.Clips.AddDefaulted_GetRef();
		Clip.Track = TEXT("control");
		Clip.Verb = TEXT("block");
		Clip.Arguments = TEXT("Input.Attack");
		Clip.EndMs = 500;
		FDreamSkillControls Binding;
		FString Error;
		if (!Set->Validate(Error) || !Binding.Bind(*Set, Error)) { AddError(Error); return false; }
		const auto Reject = [&](const FString& Label)
		{
			TestTrue(*Label, !Binding.Bind(*Set, Error) && Error.Contains(TEXT("Sword.A1"))
				&& Binding.IsBlocked(TEXT("Sword"), TEXT("A1"), 0, TEXT("IA_Light")));
		};
		for (const TCHAR* Group : { TEXT("[]"), TEXT("Input.Light"), TEXT("[Input.Unknown]"), TEXT("[Input.Light, Input.Light]") })
		{
			Set->InputGroups.Add(TEXT("Attack"), Group);
			Reject(FString(TEXT("Reject invalid group ")) + Group);
		}
		Set->InputGroups.Add(TEXT("Attack"), TEXT("[Input.Light]"));
		Set->Inputs.Add(TEXT("IA_Attack"), TEXT("Input.Attack"));
		Reject(TEXT("Reject ambiguous command and group"));
		Clip.Arguments = TEXT("Input.Unknown");
		Reject(TEXT("Reject unknown command"));
		Clip.Verb = TEXT("moveScale");
		for (const TCHAR* Value : { TEXT(""), TEXT("-0.1"), TEXT("1.1"), TEXT("NaN"), TEXT("0.7x"), TEXT("0.5.6") })
		{
			Clip.Arguments = Value;
			Reject(FString(TEXT("Reject invalid scale ")) + Value);
		}
		Clip.Arguments = TEXT("0.5");
		Clip.EndMs = 501;
		Reject(TEXT("Reject control beyond duration"));
		Clip.EndMs = 0;
		Reject(TEXT("Reject empty range"));
		Clip.EndMs = 500;
		Clip.bPresentation = true;
		Reject(TEXT("Control cannot be presentation-only"));
		Action.Clips.Reset();
		Set->InputGroups.Add(TEXT("Attack"), TEXT("unused"));
		TestTrue(TEXT("No control tracks clear old limits without reading unused groups"), Binding.Bind(*Set, Error)
			&& Error.IsEmpty() && !Binding.IsBlocked(TEXT("Sword"), TEXT("A1"), 0, TEXT("IA_Light")));
		return !HasAnyErrors();
	}
}
#endif
