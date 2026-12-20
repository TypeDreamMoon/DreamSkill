// Copyright DreamMoon. All Rights Reserved.

#include "DskSandboxBattle.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "DskPublish.h"
#include "DreamSkillPairParticipant.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Tests/AutomationCommon.h"

namespace UE::DreamSkill::Sandbox::Tests
{
	IMPLEMENT_COMPLEX_AUTOMATION_TEST(FBattleTest, "DreamSkill.Sandbox.Battle",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	void FBattleTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
	{
		for (const TCHAR* Name : { TEXT("Strike"), TEXT("Flight"), TEXT("Wall"), TEXT("Execution"),
			TEXT("AI"), TEXT("Draft"), TEXT("Teams")
#if DSK_WITH_STAGE
			, TEXT("Starfall")
#endif
		})
		{
			Names.Add(Name);
			Commands.Add(Name);
		}
	}

	bool FBattleTest::RunTest(const FString& Case)
	{
		FTestWorldWrapper Fixture;
		if (!Fixture.CreateTestWorld(EWorldType::Game) || !Fixture.BeginPlayInTestWorld())
		{
			Fixture.ForwardErrorMessages(this);
			return false;
		}
		auto* World = Fixture.GetTestWorld();
		FBattle Battle;
		FConfig Config;
		UDreamSkillSet* Draft = nullptr;
		if (Case == TEXT("Draft"))
		{
			const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
			if (!Plugin) { AddError(TEXT("Missing plugin")); return false; }
			Compiler::FCompiledSet Compiled;
			TArray<Compiler::FIssue> Issues;
			const FString Path = Plugin->GetBaseDir() / TEXT("Examples/Sandbox/Sandbox.dsks");
			auto ReadDraft = [](const FString& File, FString& Source)
			{
				if (!FFileHelper::LoadFileToString(Source, *File)) { return false; }
				Source.ReplaceInline(TEXT("Power = Caster.Attack"), TEXT("Power = 37"));
				return true;
			};
			if (!Compiler::CompileDraft(Path, ReadDraft, Compiled, Issues) ||
				!Compiler::PublishSet(Compiled, TEXT("/Game/DreamSkillSandbox"), false, Draft, Issues))
			{
				AddError(Issues.IsEmpty() ? TEXT("No draft") : Issues[0].Diagnostic.Message);
				return false;
			}
			Config.DraftSlot = TEXT("Strike");
		}
		if (Case == TEXT("Flight") || Case == TEXT("Wall")) { Config.Distance = 900; }
		if (Case == TEXT("Wall"))
		{
			Config.Map = EMap::Barricade;
			auto* Wall = World->SpawnActor<AActor>();
			if (!TestNotNull(TEXT("Wall"), Wall)) { return false; }
			auto* Box = NewObject<UBoxComponent>(Wall);
			Wall->SetRootComponent(Box);
			Box->SetWorldLocation(FVector(300, 0, 115));
			Box->InitBoxExtent(FVector(20, 200, 115));
			Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			Box->SetCollisionObjectType(ECC_WorldStatic);
			Box->SetCollisionResponseToAllChannels(ECR_Block);
			Box->RegisterComponent();
		}
		if (Case == TEXT("AI")) { Config.bAI = true; Config.HeroHP = 10; }
		if (Case == TEXT("Teams") || Case == TEXT("Starfall")) { Config.Enemies = 3; Config.bFriendly = true; }
		FString Error;
		if (!Battle.Initialize(*World, Config, Draft, Error)) { AddError(Error); return false; }
		const auto& Frame = Battle.Frame();
		const auto& Hero = Frame.Units[0];
		const auto& Other = Frame.Units[1];
		auto Press = [&](ECommand Command) { FInput CommandInput; CommandInput.Command = Command; Battle.Input(CommandInput); };
		auto WaitMs = [&](int32 Ms) { for (int32 T = 0; T < Ms; T += 16) { Battle.Step(16); } };
		auto Has = [&](FName Kind)
		{
			return Battle.Events().ContainsByPredicate([Kind](const FEvent& Event) { return Event.Kind == Kind; });
		};
		if (Case == TEXT("Strike"))
		{
			Press(ECommand::Strike);
			WaitMs(144);
			TestTrue(TEXT("Before impact"), Hero.Action == TEXT("Swing") && Hero.ActionMs == 144 && Other.HP == 100);
			Press(ECommand::Cancel);
			WaitMs(64);
			TestTrue(TEXT("Interrupted before contact"), Has(TEXT("Interrupt")) && Other.HP == 100 && Frame.Slot.IsNone());
			Press(ECommand::Strike);
			WaitMs(160);
			TestEqual(TEXT("First sample"), Other.HP, 80);
			WaitMs(320);
			TestTrue(TEXT("Five samples, one payment"), Other.HP == 80 && Frame.Slot.IsNone() && Has(TEXT("Finish")));
		}
		else if (Case == TEXT("Flight"))
		{
			Press(ECommand::Strike);
			WaitMs(480);
			TestEqual(TEXT("No remote melee"), Other.HP, 100);
			Press(ECommand::Bolt);
			WaitMs(160);
			TestTrue(TEXT("Launch at release"), Frame.Projectiles == 1 && Has(TEXT("Launch")));
			Press(ECommand::Cancel);
			WaitMs(704);
			TestTrue(TEXT("Committed shot still travelling"), Frame.Slot.IsNone() && Frame.Projectiles == 1 && Other.HP == 100);
			WaitMs(32);
			TestTrue(TEXT("Delayed impact"), Other.HP == 85 && !Frame.Projectiles);
		}
		else if (Case == TEXT("Wall"))
		{
			Press(ECommand::Bolt);
			WaitMs(960);
			TestTrue(TEXT("Projectile blocked before contact"), Has(TEXT("Blocked")) && !Frame.Projectiles && Other.HP == 100);
			FInput Move;
			Move.Command = ECommand::Move;
			Move.Axis = FVector2D(1., 0.);
			Battle.Input(Move);
			WaitMs(1008);
			TestTrue(TEXT("Capsule blocked by same wall"), Hero.Position.X > 240. && Hero.Position.X <= 248.1);
		}
		else if (Case == TEXT("Execution"))
		{
			auto* Pair = Other.Body->FindComponentByClass<UDreamSkillPairParticipant>();
			if (!TestNotNull(TEXT("Pair endpoint"), Pair)) { return false; }
			Press(ECommand::Execute);
			WaitMs(784);
			TestTrue(TEXT("Contact before commit"), Other.HP == 100 && Other.Action == TEXT("MoonStagger") && Pair->IsPaired());
			Press(ECommand::Cancel);
			TestTrue(TEXT("Abort releases reservation"), !Pair->IsPaired() && Frame.Slot.IsNone() && Other.HP == 100);
			Press(ECommand::Execute);
			WaitMs(800);
			Press(ECommand::Cancel);
			TestTrue(TEXT("Commit is final"), Has(TEXT("Death")) && Other.HP == 0 && Pair->IsPaired() && Hero.Action == TEXT("PairUp"));
			WaitMs(704);
			TestTrue(TEXT("Release precedes tail"), !Pair->IsPaired() && Other.Action.IsNone() && Frame.Slot == TEXT("Execute"));
			WaitMs(304);
			TestTrue(TEXT("Idle after tail"), Frame.Slot.IsNone() && Frame.Target == INDEX_NONE);
		}
		else if (Case == TEXT("AI"))
		{
			WaitMs(688);
			Press(ECommand::Bolt);
			WaitMs(160);
			TestTrue(TEXT("AI approached, player launched"), Other.Position.X < Config.Distance && Frame.Projectiles == 1);
			WaitMs(32);
			TestTrue(TEXT("Death cancels action and own flight"), Hero.HP == 0 && !Frame.Projectiles && Frame.Slot.IsNone());
			Press(ECommand::Strike);
			TestTrue(TEXT("Dead player denied"), Has(TEXT("Reject")) && Frame.Slot.IsNone());
		}
		else if (Case == TEXT("Draft"))
		{
			Press(ECommand::Draft);
			WaitMs(480);
			TestTrue(TEXT("Draft power without editing publication"), Other.HP == 63 && Draft->Backend == TEXT("GAS"));
			Press(ECommand::Strike);
			WaitMs(160);
			TestEqual(TEXT("Default set unaffected"), Other.HP, 43);
		}
		else if (Case == TEXT("Teams"))
		{
			TestEqual(TEXT("Skip friendly"), Frame.Target, 2);
			Press(ECommand::Target);
			TestEqual(TEXT("Cycle enemies"), Frame.Target, 3);
			Press(ECommand::Bolt);
			WaitMs(480);
			TestTrue(TEXT("Aimed flight"), Other.HP == 100 && Frame.Units[2].HP == 100 && Frame.Units[3].HP == 85);
		}
		else if (Case == TEXT("Starfall"))
		{
			Press(ECommand::Ultimate);
			WaitMs(400);
			Press(ECommand::Skip);
			WaitMs(2384);
			TestTrue(TEXT("Skip has no early hit"), Frame.bSkipped && Hero.ActionMs == 2784 && !Has(TEXT("Hit")));
			WaitMs(16);
			TestTrue(TEXT("Impact filters allies"), Other.HP == 100 && Frame.Units[2].HP == 60 && Frame.Units[3].HP == 60);
			WaitMs(800);
			Press(ECommand::Ultimate);
			TestTrue(TEXT("Cooldown after skip"), Frame.Slot.IsNone() && Has(TEXT("Reject")));
		}
		TestFalse(TEXT("No action fault"), Has(TEXT("Fault")));
		if (HasAnyErrors())
		{
			for (const auto& Event : Battle.Events())
			{
				AddInfo(FString::Printf(TEXT("%d %s %d -> %d (%d) %s"), Event.Ms, *Event.Kind.ToString(), Event.Source, Event.Target, Event.Value, *Event.Detail));
			}
		}
		Battle.Shutdown();
		TestTrue(TEXT("Shutdown releases actors and history"), Frame.Units.IsEmpty() && Battle.Events().IsEmpty());
		return !HasAnyErrors();
	}
}
#endif
