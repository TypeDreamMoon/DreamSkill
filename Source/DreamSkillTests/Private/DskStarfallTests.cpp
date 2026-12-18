// Copyright DreamMoon. All Rights Reserved.

#include "DskStarfallTests.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
#include "DskGasFixture.h"
#include "DskPublish.h"
#include "DreamSkillCombatComponent.h"
#include "DreamSkillComponent.h"
#include "DreamSkillGASBackend.h"
#include "DreamSkillPresentationComponent.h"
#include "DreamSkillSpacePlayer.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "GameplayEffect.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Tests::Starfall
{
	using EPolicy = EDreamSkillViewPolicy;
	const FName Slot(TEXT("Ultimate"));

	UDreamSkillSet* LoadWireSet(FString& Error)
	{
		Compiler::FCompiledSet Compiled;
		TArray<Compiler::FIssue> Issues;
		UDreamSkillSet* Set = nullptr;
		const FString Path = FPaths::ProjectPluginsDir() / TEXT("DreamSkill/Examples/Starfall/Starfall.dsks");
		if (!Compiler::CompileSet(Path, Compiled, Issues) || !Compiler::PublishSet(Compiled, TEXT("/Game/DskStarfallProbe"), false, Set, Issues))
		{
			Error = Issues.IsEmpty() ? TEXT("Starfall publication failed.") : Issues[0].File + TEXT(" ") + Issues[0].Diagnostic.Message;
			return nullptr;
		}
		return Set;
	}

	static UDreamSkillSet* LoadExample(FAutomationTestBase& Test)
	{
		FString Error;
		auto* Set = LoadWireSet(Error);
		if (!Set) { Test.AddError(Error); return nullptr; }
		const auto* Skill = Set->FindSkill(Slot);
		const auto* Action = Skill ? Skill->FindAction(TEXT("Cast")) : nullptr;
		const auto* Hit = Skill ? Skill->FindHit(TEXT("Pulse")) : nullptr;
		if (!Test.TestTrue(TEXT("Published Starfall defines one point hit and a stage"),
			Action && Skill->Entry == TEXT("Cast") && Skill->Cost.FindRef(TEXT("Energy")) == 100.f && Skill->CooldownMs == 18000 &&
			Action->DurationMs == 3600 && Action->HitEvents.Num() == 1 && Action->HitEvents[0].StartMs == 2800 &&
			Action->HitEvents[0].EndMs == INDEX_NONE && Hit && Hit->RadiusCm == 1200.f && Hit->Shape == EDreamSkillHitShape::Sphere &&
			Hit->Filter == TEXT("Enemy") && Set->Stages.Contains(TEXT("Ultimate.Cast")))) { return nullptr; }
		return Set;
	}

	struct FTarget
	{
		int32 Id;
		bool bEnemy;
		ADskGasFighter* Body;
		UDskStarfallVitals* Vitals;
	};

	struct FRun
	{
		FDskGasFixture Game;
		UDreamSkillComponent* Host = nullptr;
		UDreamSkillGASBackend* Backend = nullptr;
		UDreamSkillCombatComponent* Combat = nullptr;
		UDreamSkillPresentationComponent* Show = nullptr;
		APlayerController* Viewer = nullptr;
		FDelegateHandle PaymentListener, CommitListener;
		TArray<FTarget> Targets;
		FName SkillId;
		FDreamSkillActionHandle Handle;
		TArray<FString> Trace;
		TMap<int32, int32> Inspected, Applied;
		double StartedAt = 0.;
		int32 Payments = 0, Commits = 0, Finishes = 0, WorldMs = 0;
		bool bCorrect = true, bSkipped = false, bOff = false;

		~FRun()
		{
			if (IsValid(Game.ASC))
			{
				Game.ASC->GetGameplayAttributeValueChangeDelegate(UDskGasAttributes::GetEnergyAttribute()).Remove(PaymentListener);
				Game.ASC->AbilityCommittedCallbacks.Remove(CommitListener);
			}
			if (IsValid(Host))
			{
				Host->OnStarted.Clear();
				Host->OnMarker.Clear();
				Host->OnFinished.Clear();
				Host->Unequip();
			}
			if (IsValid(Viewer)) { Viewer->Player = nullptr; }
		}

		static bool Capsule(AActor* Owner, FVector Position)
		{
			auto* Shape = NewObject<UCapsuleComponent>(Owner);
			if (Owner->GetRootComponent()) { Shape->SetupAttachment(Owner->GetRootComponent()); }
			else { Owner->SetRootComponent(Shape); }
			Shape->InitCapsuleSize(20.f, 60.f);
			Shape->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			Shape->SetCollisionObjectType(ECC_Pawn);
			Shape->SetCollisionResponseToAllChannels(ECR_Overlap);
			Shape->SetGenerateOverlapEvents(false);
			Shape->RegisterComponent();
			Shape->SetWorldLocation(Position);
			return Shape->IsPhysicsStateCreated();
		}

		bool Target(const TCHAR* Name, int32 Id, FVector At, bool bEnemy = true, bool bAlive = true)
		{
			FActorSpawnParameters Spawn;
			Spawn.Name = FName(Name);
			auto* Body = Game.Fighter->GetWorld()->SpawnActor<ADskGasFighter>(Spawn);
			if (!Body || !Capsule(Body, At)) { return false; }
			auto* Vitals = NewObject<UDskStarfallVitals>(Body);
			Body->ASC->AddAttributeSetSubobject(Vitals);
			Body->ASC->InitAbilityActorInfo(Body, Body);
			if (!bAlive) { Vitals->SetHealth(0.f); }
			Targets.Add({Id, bEnemy, Body, Vitals});
			return true;
		}

		const FTarget* Find(AActor* Actor) const
		{
			return Targets.FindByPredicate([Actor](const FTarget& Candidate) { return Candidate.Body == Actor; });
		}

		bool Damage(const FDreamSkillImpact& Impact)
		{
			const auto* Victim = Find(Impact.Target.Get());
			if (!Victim || Impact.Source.Get() != Game.Fighter || Impact.Handle != Handle || Impact.Skill != SkillId ||
				Impact.Hit != TEXT("Pulse") || Impact.Effect != TEXT("GE_StarfallDamage") || Impact.AtMs != 2800. || Impact.EventIndex != 0 ||
				Impact.Power != 40.f || !Victim->Body->HasAuthority() || Victim->Body->GetWorld() != Game.Fighter->GetWorld())
			{
				bCorrect = false;
				return false;
			}
			// Project binding for GE_StarfallDamage: apply the compiled power to a real target ASC.
			auto* Effect = NewObject<UGameplayEffect>(GetTransientPackage(), NAME_None, RF_Transient);
			Effect->DurationPolicy = EGameplayEffectDurationType::Instant;
			auto& Modifier = Effect->Modifiers.AddDefaulted_GetRef();
			Modifier.Attribute = UDskStarfallVitals::GetHealthAttribute();
			Modifier.ModifierOp = EGameplayModOp::Additive;
			Modifier.ModifierMagnitude = FScalableFloat(-Impact.Power);
			const float Before = Victim->Vitals->GetHealth();
			const auto Result = Victim->Body->ASC->ApplyGameplayEffectToSelf(Effect, 1.f, Game.ASC->MakeEffectContext());
			if (!Result.WasSuccessfullyApplied() || Victim->Vitals->GetHealth() != Before - Impact.Power)
			{
				bCorrect = false;
				return false;
			}
			++Applied.FindOrAdd(Victim->Id);
			Trace.Add(FString::Printf(TEXT("Hit%d.g%u@2800"), Victim->Id, Handle.Generation));
			return true;
		}

		bool SetupCombat(UDreamSkillSet* Set, FString& Error)
		{
			SkillId = Set->FindSkill(Slot)->SkillId;
			// 101 has two actual capsule components and a separate proxy with the same gameplay ID.
			if (!(Capsule(Game.Fighter, FVector::ZeroVector) &&
				Target(TEXT("SF01"), 101, {300,0,0}) && Capsule(Targets[0].Body, {300,55,0}) &&
				Target(TEXT("SF02"), 101, {400,0,0}) && Target(TEXT("SF03"), 202, {1350,0,0}) &&
				Target(TEXT("SF04"), 303, {0,1150,0}) && Target(TEXT("SF05"), 404, {-300,0,0}, false) &&
				Target(TEXT("SF06"), 505, {0,-300,0}, true, false) && Target(TEXT("SF07"), 606, {-1350,0,0}))) { return false; }
			Host = NewObject<UDreamSkillComponent>(Game.Fighter);
			Host->bAutoAdvance = false;
			Host->RegisterComponent();
			Backend = Game.MakeBackend();
			if (!Host->Equip(Set, Backend, Error)) { return false; }
			Combat = NewObject<UDreamSkillCombatComponent>(Game.Fighter);
			Combat->RegisterComponent();
			Combat->CanTarget = [this](FName Filter, AActor& Actor)
			{
				const auto* Victim = Find(&Actor);
				if (!Victim) { return false; }
				++Inspected.FindOrAdd(Victim->Id);
				return Filter == TEXT("Enemy") && Victim->bEnemy && Victim->Vitals->GetHealth() > 0.f;
			};
			Combat->TargetId = [this](AActor& Actor) -> uint64
			{
				const auto* Victim = Find(&Actor);
				return Victim ? Victim->Id : 0;
			};
			Combat->ApplyEffect = [this](const FDreamSkillImpact& Impact) { return Damage(Impact); };
			if (!Combat->Bind(Host)) { return false; }
			PaymentListener = Game.ASC->GetGameplayAttributeValueChangeDelegate(UDskGasAttributes::GetEnergyAttribute())
				.AddLambda([this](const FOnAttributeChangeData& Data)
			{
				if (Data.NewValue < Data.OldValue)
				{
					++Payments;
					bCorrect &= Data.OldValue == 100.f && Data.NewValue == 0.f && WorldMs == 0;
				}
			});
			CommitListener = Game.ASC->AbilityCommittedCallbacks.AddLambda([this](UGameplayAbility*) { ++Commits; });
			Host->OnStarted.AddLambda([this](FDreamSkillActionHandle Started)
			{
				Handle = Started;
				Trace.Add(TEXT("Start"));
			});
			Host->OnMarker.AddLambda([this](FDreamSkillActionHandle Current, FName Marker, int32 AtMs)
			{
				bCorrect &= Current == Handle;
				Trace.Add(FString::Printf(TEXT("%s@%d"), *Marker.ToString(), AtMs));
			});
			Host->OnFinished.AddLambda([this](FDreamSkillActionHandle Finished)
			{
				bCorrect &= Finished == Handle;
				++Finishes;
				Trace.Add(TEXT("Finish"));
			});
			return true;
		}

		bool Open(FAutomationTestBase& Test, UDreamSkillSet* Set, const FString& Mode, float InitialEnergy = 100.f, bool bSpace = false)
		{
			if (!Game.Open(Test) || !Game.BeginPlay()) { return false; }
			Game.Attributes->SetEnergy(InitialEnergy);
			FString Error;
			if (!SetupCombat(Set, Error)) { Test.AddError(TEXT("Starfall combat setup failed. ") + Error); return false; }
			if (Mode != TEXT("NoPresentation"))
			{
				Viewer = Game.GetWorld()->SpawnActor<APlayerController>();
				if (!Test.TestNotNull(TEXT("Spawn local viewer"), Viewer)) { return false; }
				Viewer->SetAsLocalPlayerController();
				Viewer->bAutoManageActiveCameraTarget = false;
				Viewer->Player = NewObject<ULocalPlayer>(GEngine, NAME_None, RF_Transient);
				Viewer->SpawnDefaultHUD();
				if (!Test.TestNotNull(TEXT("Create HUD without a viewport"), Viewer->GetHUD())) { return false; }
				// Let the standalone controller finish its first input/camera tick before taking a view lease.
				if (!Game.Tick(1.f / 60.f) || !IsValid(Viewer) || !IsValid(Viewer->GetHUD()))
				{
					Test.AddError(TEXT("Viewer lost during setup. ") + ViewState());
					return false;
				}
				Viewer->GetHUD()->bShowHUD = true;
				Viewer->SetViewTarget(Game.Fighter);
				Show = NewObject<UDreamSkillPresentationComponent>(Game.Fighter);
				Show->bAutoTail = false;
				Show->RegisterComponent();
				EPolicy Policy = EPolicy::Override;
				if (Mode == TEXT("World")) { Policy = EPolicy::World; }
				else if (Mode == TEXT("Short")) { Policy = EPolicy::Short; }
				else if (Mode == TEXT("Off")) { Policy = EPolicy::Off; }
				else if (Mode == TEXT("LowBudget")) { Policy = EPolicy::LowBudget; }
				else if (Mode == TEXT("Full") || (bSpace && Mode == TEXT("Skip"))) { Policy = EPolicy::Full; }
				bOff = Policy == EPolicy::Off;
				if (!Test.TestTrue(TEXT("Bind the viewer policy"), Show->Bind(Host, Set) && Show->SetViewer(Viewer, Policy))) { return false; }
			}
			return true;
		}

		float Cooldown() const { return Backend->Costs.Remaining(*Game.ASC, SkillId); }

		FString ViewState() const
		{
			if (!IsValid(Viewer)) { return TEXT("invalid controller"); }
			const auto* Hud = Viewer->GetHUD();
			return FString::Printf(TEXT("local=%d sameWorld=%d player=%s target=%s hud=%s visible=%d moveLocked=%d lookLocked=%d ")
				TEXT("viewing=%d playing=%d failure=%s"), int32(Viewer->IsLocalPlayerController()), int32(Viewer->GetWorld() == Game.GetWorld()),
				*GetNameSafe(Viewer->Player.Get()), *GetNameSafe(Viewer->GetViewTarget()), *GetNameSafe(Hud),
				int32(IsValid(Hud) && Hud->bShowHUD), int32(Viewer->IsMoveInputIgnored()), int32(Viewer->IsLookInputIgnored()),
				int32(Show && Show->IsViewing(Viewer)), int32(Show && Show->IsPlaying()), Show ? *Show->LastError() : TEXT(""));
		}

		bool Start(FAutomationTestBase& Test)
		{
			if (!Test.TestTrue(TEXT("Query is free"), Host->Query(Slot).IsNone() && Payments == 0 && Cooldown() == 0.f)) { return false; }
			const auto Reply = Host->Request(Slot);
			if (!Test.TestTrue(TEXT("Committed via GAS ") + Reply.Reason.ToString(), Reply.Result == EDreamSkillResult::CommittedRunning &&
				Handle == Host->Current() && Handle.Generation == 1 && Payments == 1 && Commits == 1 && Game.Attributes->GetEnergy() == 0.f &&
				FMath::IsNearlyEqual(Cooldown(), 18.f, 0.001f))) { return false; }
			return Test.TestTrue(TEXT("Presentation starts only when explicitly bound"),
				Show ? Show->IsViewing(Viewer) == !bOff && Show->IsPlaying() == !bOff : !Game.Fighter->FindComponentByClass<UDreamSkillPresentationComponent>());
		}

		bool SwapTargets()
		{
			return Targets[2].Body->SetActorLocation(FVector(1150,0,0)) &&
				Targets[3].Body->SetActorLocation(FVector(0,1350,0));
		}

		bool TickWorldTo(int32 End)
		{
			// Keep physics and ASC time moving even when the action is sampled only once across 2700..3600.
			while (WorldMs < End)
			{
				int32 Next = FMath::Min(End, WorldMs + 50);
				if (WorldMs < 2775) { Next = FMath::Min(Next, 2775); }
				if (!Game.Tick((Next - WorldMs) / 1000.f)) { return false; }
				WorldMs = Next;
				if (WorldMs == 2775 && !SwapTargets()) { return false; }
			}
			return true;
		}

		bool Step(int32 Ms)
		{
			if (!TickWorldTo(Ms) || !Host->AdvanceTo(Handle, Ms)) { return false; }
			const int32 Count = Trace.Num();
			// Duplicate and backward delivery must neither re-query nor repeat damage.
			return !Host->AdvanceTo(Handle, Ms) && !Host->AdvanceTo(Handle, Ms - 1) && Trace.Num() == Count &&
				Host->Current() == Handle && Game.Fighter->GetActorLocation().IsNearlyZero() && Game.Fighter->HasAuthority();
		}

		bool CheckHits(bool bHit) const
		{
			if (!bCorrect || !Combat->Stats().Fault.IsNone() || Combat->Stats().Denied != 0) { return false; }
			if (!bHit) { return Combat->Stats().Samples == 0 && Inspected.IsEmpty() && Applied.IsEmpty(); }
			return Combat->Stats().Samples == 1 && Combat->Stats().Confirmed == 2 && Applied.Num() == 2 &&
				Applied.FindRef(101) == 1 && Applied.FindRef(202) == 1 && Inspected.FindRef(101) == 2 &&
				Inspected.FindRef(202) == 1 && Inspected.FindRef(404) == 1 && Inspected.FindRef(505) == 1 &&
				!Inspected.Contains(303) && !Inspected.Contains(606) && Targets[0].Vitals->GetHealth() == 60.f &&
				Targets[1].Vitals->GetHealth() == 100.f && Targets[2].Vitals->GetHealth() == 60.f &&
				Targets[3].Vitals->GetHealth() == 100.f && Targets[4].Vitals->GetHealth() == 100.f &&
				Targets[5].Vitals->GetHealth() == 0.f && Targets[6].Vitals->GetHealth() == 100.f;
		}
	};

	static const FString Expected = TEXT("Start,EnterStage@350,Charge@1200,Release@2600,Return@2750,Impact@2800,")
		TEXT("Hit101.g1@2800,Hit202.g1@2800,Recover@3400,Finish");

	TSharedPtr<FRun> BeginWireBattle(UWorld& World, UDreamSkillSet& Set, FDreamSkillActionHandle& Out, FString& Error)
	{
		if (World.GetNetMode() != NM_DedicatedServer || !Set.FindSkill(Slot)) { return {}; }
		auto Run = MakeShared<FRun>();
		// Use the actual Entry world and its ASC time, never tick a nested automation world here.
		auto& Game = Run->Game;
		Game.Fighter = World.SpawnActor<ADskGasFighter>();
		if (!Game.Fighter || !Game.Fighter->HasAuthority()) { return {}; }
		Game.ASC = Game.Fighter->GetAbilitySystemComponent();
		Game.Attributes = Game.Fighter->Attributes;
		Game.ASC->AddAttributeSetSubobject(Game.Attributes);
		Game.ASC->InitAbilityActorInfo(Game.Fighter, Game.Fighter);
		if (!Run->SetupCombat(&Set, Error)) { return {}; }
		Run->StartedAt = World.GetTimeSeconds();
		const auto Reply = Run->Host->Request(Slot);
		if (!Reply.Committed() || Run->Host->Current() != Run->Handle || Run->Handle.Generation != 1 ||
			Run->Payments != 1 || Run->Commits != 1 || Game.Attributes->GetEnergy() != 0.f ||
			!FMath::IsNearlyEqual(Run->Cooldown(), 18.f, 0.01f))
		{
			Error = TEXT("Authority commit failed. ") + Reply.Reason.ToString();
			return {};
		}
		Out = Run->Handle;
		return Run;
	}

	bool AdvanceWireBattle(FRun& Run, int32 AtMs, FString& Report)
	{
		Run.WorldMs = AtMs;
		if (AtMs == 2775 && !Run.SwapTargets()) { Report = TEXT("Target swap failed."); return false; }
		if (!Run.Host->AdvanceTo(Run.Handle, AtMs) || Run.Host->AdvanceTo(Run.Handle, AtMs) ||
			!Run.Backend->IsLive(Run.Handle) || !Run.CheckHits(AtMs >= 2800))
		{
			Report = TEXT("Timing, payment or hit mismatch. ") + FString::Join(Run.Trace, TEXT(","));
			return false;
		}
		if (AtMs != 3600) { return true; }
		const bool bFinished = Run.Host->Stop(Run.Handle, false);
		const double Elapsed = Run.Game.Fighter->GetWorld()->GetTimeSeconds() - Run.StartedAt;
		const FString Events = FString::Join(Run.Trace, TEXT(","));
		Report = FString::Printf(TEXT("payments=%d commits=%d energy=%.0f cooldown=%.3f elapsed=%.3f samples=%d effects=%d ")
			TEXT("hp101=%.0f hp202=%.0f finished=%d events=%s"), Run.Payments, Run.Commits, Run.Game.Attributes->GetEnergy(),
			Run.Cooldown(), Elapsed, Run.Combat->Stats().Samples, Run.Combat->Stats().Confirmed, Run.Targets[0].Vitals->GetHealth(),
			Run.Targets[2].Vitals->GetHealth(), Run.Finishes, *Events);
		return bFinished && Run.Finishes == 1 && !Run.Host->IsActiveSkill() && !Run.Host->IsRecovering() &&
			!Run.Backend->IsLive(Run.Handle) && Run.Payments == 1 && Run.Commits == 1 && Run.Game.Attributes->GetEnergy() == 0.f &&
			Run.bCorrect && FMath::Abs(Run.Cooldown() + Elapsed - 18.) < 0.03 && Events == Expected;
	}

	static bool RunMatrix(FAutomationTestBase& Test, bool bSpace)
	{
		TStrongObjectPtr<UDreamSkillSet> Set(LoadExample(Test));
		if (!Set.IsValid()) { return false; }
		FString Baseline;
		const TArray<FString> Modes = bSpace
			? TArray<FString>{ TEXT("Off"), TEXT("Full"), TEXT("Short"), TEXT("Skip"), TEXT("LowBudget") }
			: TArray<FString>{ TEXT("NoPresentation"), TEXT("World"), TEXT("Override"), TEXT("Short"), TEXT("Skip") };
		for (const FString& Mode : Modes)
		{
			for (const int32 Rate : {30, 60, 120, 0})
			{
				const FString Label = Mode + TEXT("/") + (Rate ? FString::FromInt(Rate) : FString(TEXT("LongFrame")));
				FRun Run;
				if (!Run.Open(Test, Set.Get(), Mode, 100.f, bSpace) || !Run.Start(Test))
				{
					Test.AddError(Label + TEXT(" setup failed. ") + (Run.Show ? Run.Show->LastError() : FString()));
					return false;
				}
				TArray<int32> Steps;
				if (Rate == 0) { Steps = {100, 350, 1200, 2700, 3600}; }
				else
				{
					for (int32 Frame = 1; Frame <= 36 * Rate / 10; ++Frame)
					{
						Steps.Add(FMath::RoundToInt(Frame * 1000. / Rate));
					}
				}
				FDreamSkillSpaceStatus Space;
				const FString InitialView = Run.Show ? Run.ViewState() : FString();
				for (int32 At : Steps)
				{
					if (!Run.Step(At))
					{
						Test.AddError(FString::Printf(TEXT("%s failed at %d ms. %s"), *Label, At, *Run.Combat->LastError()));
						return false;
					}
					if (bSpace && At == 1200)
					{
						Space = Run.Show->SpaceStatus(Run.Viewer);
						const bool bHybrid = Mode == TEXT("Full") || Mode == TEXT("LowBudget") || Mode == TEXT("Skip");
						Test.TestTrue(Label + TEXT(" no independent output without a binding"), !Space.bShown && Space.Shows == 0 &&
							(bHybrid ? Space.bFallback && Run.Show->IsViewing(Run.Viewer) : !Space.bRequested));
					}
					if (Mode == TEXT("Skip") && At == 1200)
					{
						Run.bSkipped = Run.Show->Skip(Run.Handle);
						Test.TestTrue(TEXT("Skip affects only the viewer"), Run.bSkipped && Run.Host->Current() == Run.Handle &&
							Run.Backend->IsLive(Run.Handle) && !Run.Show->IsPlaying());
					}
					const bool bExpectedView = !Run.bOff && !Run.bSkipped && At < (Mode == TEXT("Short") ? 350 : 3400);
					if (Run.Show && (!IsValid(Run.Viewer) || Run.Show->IsViewing(Run.Viewer) != bExpectedView || Run.Show->IsPlaying() != bExpectedView ||
						!IsValid(Run.Viewer->GetHUD()) || Run.Viewer->GetHUD()->bShowHUD == bExpectedView ||
						Run.Viewer->IsMoveInputIgnored() != bExpectedView || Run.Viewer->IsLookInputIgnored() != bExpectedView))
					{
						Test.AddError(FString::Printf(TEXT("%s unexpected presentation at %d ms expected=%d. Start [%s] now [%s]"),
							*Label, At, int32(bExpectedView), *InitialView, *Run.ViewState()));
						return false;
					}
					if (At < 2800 && !Run.CheckHits(false)) { Test.AddError(Label + TEXT(" queried before impact.")); return false; }
				}
				Test.TestTrue(Label + TEXT(" complete at local 3600"), Run.Host->Snapshot().LocalMs == 3600 &&
					Run.Host->Stop(Run.Handle, false) && !Run.Host->IsActiveSkill() && !Run.Host->IsRecovering() &&
					!Run.Backend->IsLive(Run.Handle) && Run.Finishes == 1 && !Run.Host->SessionSnapshot().Handle.ExecutionId.IsValid());
				const FString Events = FString::Join(Run.Trace, TEXT(","));
				if (bSpace)
				{
					const TCHAR* Path = Space.bFallback ? TEXT("WorldFallback") : Mode == TEXT("Off") ? TEXT("Off") :
						Mode == TEXT("Short") ? TEXT("Short") : TEXT("Unexpected");
					Test.AddInfo(FString::Printf(TEXT("StarfallSpace|case=%s|path=%s|requested=%d|fallback=%d|shown=%d|bound=0|size=%dx%d|")
						TEXT("payments=%d|commits=%d|energy=%.0f|cooldownLeft=%.3f|samples=%d|effects=%d|hp101=%.0f|hp202=%.0f|")
						TEXT("swapMs=2775|endMs=%d|skipped=%d|events=%s|diagnostic=%s"), *Label, Path, int32(Space.bRequested),
						int32(Space.bFallback), int32(Space.bShown), Space.Size.X, Space.Size.Y, Run.Payments, Run.Commits,
						Run.Game.Attributes->GetEnergy(), Run.Cooldown(), Run.Combat->Stats().Samples, Run.Combat->Stats().Confirmed,
						Run.Targets[0].Vitals->GetHealth(), Run.Targets[2].Vitals->GetHealth(), Run.WorldMs, int32(Run.bSkipped), *Events, *Space.Reason));
				}
				else
				{
					Test.AddInfo(FString::Printf(TEXT("Starfall|case=%s|payments=%d|commits=%d|energy=%.0f|cooldownLeft=%.3f|samples=%d|effects=%d|")
						TEXT("hp101=%.0f|hp202=%.0f|endMs=%d|skipped=%d|events=%s"), *Label, Run.Payments, Run.Commits,
						Run.Game.Attributes->GetEnergy(), Run.Cooldown(), Run.Combat->Stats().Samples, Run.Combat->Stats().Confirmed,
						Run.Targets[0].Vitals->GetHealth(), Run.Targets[2].Vitals->GetHealth(), Run.WorldMs, int32(Run.bSkipped), *Events));
				}
				Test.TestTrue(Label + TEXT(" once per target, ally/dead/outside excluded"), Run.CheckHits(true));
				Test.TestTrue(Label + TEXT(" payment and original cooldown survive"), Run.Payments == 1 && Run.Commits == 1 &&
					Run.Game.Attributes->GetEnergy() == 0.f && FMath::IsNearlyEqual(Run.Cooldown(), 14.4f, 0.01f));
				if (Baseline.IsEmpty())
				{
					Test.TestEqual(TEXT("Authoritative event order"), Events, Expected);
					Baseline = Events;
				}
				else { Test.TestEqual(Label + TEXT(" matches the no-view baseline"), Events, Baseline); }
			}
		}
		return !Test.HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStarfallMatrix, "DreamSkill.Starfall.AuthorityMatrix",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FStarfallMatrix::RunTest(const FString&) { return RunMatrix(*this, false); }

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStarfallSpaceMatrix, "DreamSkill.Starfall.SpaceAuthorityMatrix",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FStarfallSpaceMatrix::RunTest(const FString&) { return RunMatrix(*this, true); }

	static bool RunCancel(FAutomationTestBase& Test, bool bSpace)
	{
		TStrongObjectPtr<UDreamSkillSet> Set(LoadExample(Test));
		if (!Set.IsValid()) { return false; }
		for (const int32 At : {2799, 2800})
		{
			FRun Run;
			if (!Run.Open(Test, Set.Get(), bSpace ? TEXT("Full") : TEXT("Override")) || !Run.Start(Test)) { return false; }
			if (bSpace)
			{
				if (!Test.TestTrue(TEXT("Reach charge before cancelling"), Run.Step(1200))) { return false; }
				const auto Space = Run.Show->SpaceStatus(Run.Viewer);
				Test.TestTrue(TEXT("Cancel test runs with local fallback only"), Space.bFallback && !Space.bShown && Run.Show->IsPlaying());
			}
			if (!Test.TestTrue(TEXT("Sample before cancelling"), Run.Step(At))) { return false; }
			Test.TestTrue(TEXT("Cancel closes GAS, viewer and clock"), Run.Host->Stop(Run.Handle, true) && Run.Host->IsRecovering() &&
				!Run.Show->IsPlaying() && !Run.Backend->IsLive(Run.Handle) && Run.Finishes == 1);
			Test.TestTrue(TEXT("No late effect, refund or recovery marker"), Run.TickWorldTo(3600) && !Run.Host->AdvanceTo(Run.Handle, 3600) &&
				Run.CheckHits(At >= 2800) && Run.Trace.Contains(TEXT("Impact@2800")) == (At >= 2800) &&
				!Run.Trace.Contains(TEXT("Recover@3400")) && Run.Payments == 1 && Run.Game.Attributes->GetEnergy() == 0.f &&
				FMath::IsNearlyEqual(Run.Cooldown(), 14.4f, 0.01f));
			Test.AddInfo(FString::Printf(TEXT("%s|cancelMs=%d|payments=%d|effects=%d|cooldownLeft=%.3f|events=%s"),
				bSpace ? TEXT("StarfallSpace") : TEXT("Starfall"), At, Run.Payments, Run.Combat->Stats().Confirmed, Run.Cooldown(), *FString::Join(Run.Trace, TEXT(","))));
		}
		return !Test.HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStarfallCancel, "DreamSkill.Starfall.CancelBoundary",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FStarfallCancel::RunTest(const FString&) { return RunCancel(*this, false); }

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStarfallSpaceCancel, "DreamSkill.Starfall.SpaceCancelBoundary",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FStarfallSpaceCancel::RunTest(const FString&) { return RunCancel(*this, true); }

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStarfallCost, "DreamSkill.Starfall.CostAndCooldown",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FStarfallCost::RunTest(const FString&)
	{
		TStrongObjectPtr<UDreamSkillSet> Set(LoadExample(*this));
		if (!Set.IsValid()) { return false; }
		FRun Run;
		if (!Run.Open(*this, Set.Get(), TEXT("NoPresentation"), 99.f)) { return false; }
		TestTrue(TEXT("99 energy cannot commit or start cooldown"), Run.Host->Request(Slot).Reason == TEXT("Cost") &&
			Run.Cooldown() == 0.f && Run.Payments == 0 && Run.Commits == 0 && Run.Trace.IsEmpty() && Run.CheckHits(false));
		Run.Game.Attributes->SetEnergy(100.f);
		Run.Host->bAutoAdvance = true;
		if (!Run.Start(*this)) { return false; }
		int32 Elapsed = INDEX_NONE;
		const FDelegateHandle Listener = Run.Host->OnElapsed.AddLambda([&](FDreamSkillActionHandle Current)
		{
			if (Current == Run.Handle) { Elapsed = Run.Host->Snapshot().LocalMs; }
		});
		const bool bTicked = Run.TickWorldTo(3600);
		Run.Host->OnElapsed.Remove(Listener);
		TestTrue(TEXT("Native component ticks auto-finish at 3600 ms"), bTicked && Elapsed == 3600 && Run.Finishes == 1 &&
			!Run.Host->IsActiveSkill() && Run.CheckHits(true));
		Run.Game.Attributes->SetEnergy(100.f);
		TestTrue(TEXT("Refilled energy cannot bypass the original cooldown"), Run.TickWorldTo(17950) &&
			Run.Host->Request(Slot).Reason == TEXT("Cooldown") && Run.Payments == 1 && Run.Commits == 1 &&
			Run.Game.Attributes->GetEnergy() == 100.f && FMath::IsNearlyEqual(Run.Cooldown(), 0.05f, 0.01f));
		TestTrue(TEXT("Cooldown expires on the real ASC"), Run.TickWorldTo(18050) && Run.Cooldown() == 0.f &&
			Run.Host->Query(Slot).IsNone() && Run.Commits == 1);
		return !HasAnyErrors();
	}
}
#endif
