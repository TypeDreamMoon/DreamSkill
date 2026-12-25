// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillInput.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "DreamSkillProjectile.h"
#include "DreamSkillSimulation.h"
#include "DskTestWorld.h"
#include "Misc/AutomationTest.h"

namespace UE::DreamSkill::Tests::Rate
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskRateBoundaries, "DreamSkill.FrameRate.Boundaries",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskRateBoundaries::RunTest(const FString&)
	{
		FDreamSkillInput Buffer;
		const FDreamSkillActionHandle Aim{ FGuid::NewGuid(), FGuid::NewGuid(), TEXT("Aim"), 1, 1 };
		for (int32 Lifetime : { 0, 140 })
		{
			Buffer.Reset(Lifetime);
			const auto Press = Buffer.Push(TEXT("Input.Fire"), 10, {});
			const auto Release = Buffer.Push(TEXT("Input.Fire.Released"), 11, {});
			Buffer.SetAuthoritySample(Release, 200);
			Buffer.Push(TEXT("Input.Jump"), 12, {});
			TestTrue(TEXT("Commit the exact triggering press"), Buffer.ConsumeStarted(Press, Aim, 265));
			Buffer.EndRound(265, Aim);
			if (!TestEqual(TEXT("Only the same-round release transfers"), Buffer.Commands().Num(), 1)) { return false; }
			const auto& Up = Buffer.Commands()[0];
			TestTrue(TEXT("Entry ownership and input ID preserved without prior authorization"),
				Up.Id == Release && Up.PressId == Press && Up.Source == Aim && Up.AuthoredLocalMs == INDEX_NONE &&
				Buffer.Matches(Up, 265, 315, 265, 266));
			TestTrue(TEXT("Paired edge can be consumed only once"), Buffer.Consume(Release) && !Buffer.Consume(Release));

			Buffer.Reset(Lifetime);
			const auto Old = Buffer.Push(TEXT("Input.Fire"), 1, {});
			Buffer.Push(TEXT("Input.Fire.Released"), 2, {});
			Buffer.Tried(Old);
			Buffer.ConsumeStarted(Old, Aim, 30000);
			Buffer.EndRound(30000, Aim);
			TestTrue(TEXT("An old retry cannot resuscitate an expired release"), Buffer.Commands().IsEmpty());

			Buffer.Reset(Lifetime);
			const auto Older = Buffer.Push(TEXT("Input.Fire"), 1, {});
			Buffer.Push(TEXT("Input.Fire.Released"), 2, {});
			const auto Newer = Buffer.Push(TEXT("Input.Fire"), 3, {});
			TestTrue(TEXT("Superseded press rejected"), !Buffer.ConsumeStarted(Older, Aim, 4));
			Buffer.ConsumeStarted(Newer, Aim, 4);
			Buffer.EndRound(4, Aim);
			TestTrue(TEXT("Another tap cannot steal the previous release"), Buffer.Commands().IsEmpty());

			Buffer.Reset(Lifetime);
			const auto Blocked = Buffer.Push(TEXT("Input.Fire"), 10, {});
			Buffer.Push(TEXT("Input.Fire.Released"), 15, {});
			Buffer.DiscardBlocked([](const FDreamSkillCommand& Command) { return Command.At == 10; });
			TestTrue(TEXT("Input locks discard both edges"), !Buffer.ConsumeStarted(Blocked, Aim, 16) && Buffer.Commands().IsEmpty());
		}

		// Reproduce the same handoff through the standalone replay model.
		auto* Set = NewObject<UDreamSkillSet>();
		Set->SetId = TEXT("Tap");
		Set->InputBufferMs = 0;
		Set->Inputs.Add(TEXT("IA_Fire"), TEXT("Input.Fire"));
		auto* Asset = NewObject<UDreamSkillAsset>(Set);
		Set->Skills.Add(TEXT("Gun"), Asset);
		Asset->Definition.SkillId = TEXT("Press");
		Asset->Definition.Ability = TEXT("InstantTap");
		Asset->Definition.Entry = TEXT("Aim");
		for (const FName Id : { FName(TEXT("Aim")), FName(TEXT("Fire")) })
		{
			auto& Action = Asset->Definition.Actions.AddDefaulted_GetRef();
			Action.Id = Id;
			Action.DurationMs = 500;
			Action.StableId = FGuid::NewGuid();
		}
		auto Add = [&](FName From, FName Trigger, FName To, FName Id)
		{
			auto& Route = Set->Routes.AddDefaulted_GetRef();
			Route.From = From;
			Route.StableId = FGuid::NewGuid();
			Route.Edge.Id = Id;
			Route.Edge.Trigger = Trigger;
			Route.Edge.Target = To;
		};
		Add(TEXT("Idle"), TEXT("Input.Fire"), TEXT("Gun.Aim"), TEXT("Press"));
		Add(TEXT("Gun.Aim"), TEXT("Input.Fire.Released"), TEXT("Gun.Fire"), TEXT("Release"));
		TArray<FDreamSkillSimStep> Steps;
		Steps.SetNum(3);
		Steps[0].Commands = { TEXT("IA_Fire"), TEXT("IA_Fire.Released") };
		Steps[1].Now = 270;
		Steps[2].Now = 30000;
		TArray<FDreamSkillSimFrame> Frames;
		FString Error;
		if (!FDreamSkillSimulation::Replay(*Set, Steps, Frames, Error))
		{
			AddError(Error);
			return false;
		}
		TestTrue(TEXT("One winner per round with no repeated cost"), Frames.Num() == 3 &&
			Frames[0].State == TEXT("Gun.Aim") && Frames[1].State == TEXT("Gun.Fire") &&
			Frames[2].State == TEXT("Idle") && Frames[2].Commits == 1 && Frames[2].Consumed == 2);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskRateLifetime, "DreamSkill.FrameRate.ProjectileLifetime",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskRateLifetime::RunTest(const FString&)
	{
		FDskTestWorld Fixture;
		if (!Fixture.Open(*this) || !Fixture.BeginPlay()) { return false; }
		FDreamSkillProjectileLaunch Launch;
		Launch.Caster = Fixture.Fighter;
		Launch.Handle = { FGuid::NewGuid(), FGuid::NewGuid(), TEXT("Fire"), 1, 1 };
		Launch.SkillId = TEXT("RateProbe");
		Launch.Definition.Id = TEXT("Dart");
		Launch.Definition.SpeedCmPerSecond = 250;
		Launch.Definition.LifetimeMs = 1000;
		Launch.Direction = FVector::ForwardVector;
		Launch.bAutoAdvance = false;
		for (const int32 Rate : { 15, 24, 30, 45, 60, 90, 120, 144 })
		{
			auto* Shot = ADreamSkillProjectileActor::Spawn(Launch);
			if (!TestNotNull(TEXT("Manual test projectile"), Shot)) { return false; }
			int32 Retired = 0;
			FVector Location = FVector::ZeroVector;
			const auto Handle = Shot->OnFinished.AddLambda([&](const auto&, EDreamSkillProjectileEnd Reason)
			{
				if (Reason == EDreamSkillProjectileEnd::Expired) { ++Retired; }
				Location = Shot->GetActorLocation();
			});
			for (int32 I = 1; I < Rate && IsValid(Shot); ++I) { Shot->AdvanceFlight(1. / Rate); }
			if (!TestTrue(TEXT("Not one step early"), IsValid(Shot) && !Retired)) { return false; }
			Shot->AdvanceFlight(1. / Rate);
			TestTrue(FString::Printf(TEXT("%d subdivisions retire at exactly one second"), Rate),
				Retired == 1 && !IsValid(Shot) && Location.Equals(FVector(250, 0, 0), .001));
			if (IsValid(Shot)) { Shot->OnFinished.Remove(Handle); Shot->Destroy(); }
		}
		return !HasAnyErrors();
	}
}
#endif
