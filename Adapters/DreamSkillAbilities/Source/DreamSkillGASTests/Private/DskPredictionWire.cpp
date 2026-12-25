// Copyright DreamMoon. All Rights Reserved.

#include "DskPredictionWire.h"
#include "DreamSkillComponent.h"
#include "DreamSkillCombatComponent.h"
#include "Components/SphereComponent.h"
#include "DreamSkillGASBackend.h"
#include "DreamSkillNetComponent.h"
#include "DreamSkillRouter.h"
#include "DreamSkillScheduler.h"
#include "DskNetFixture.h"
#include "DskTreeCompiler.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "StateTree.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UE::DreamSkill::Tests::Prediction
{
	constexpr int32 SplitMs = 594;
	constexpr int32 LeadMs = 10;

	// Identical data on both peers. Only the authority's input grace setting differs.
	static void AddReleaseWindows(UDreamSkillSet& Set)
	{
		auto& Actions = Set.Skills.FindChecked(TEXT("Sword"))->Definition.Actions;
		auto Late = Actions[1];
		Late.Id = TEXT("A3");
		Late.StableId = FGuid::NewDeterministicGuid(TEXT("A3"));
		Actions.Add(MoveTemp(Late));
		for (const bool bLate : {false, true})
		{
			auto& Window = Actions[0].Windows.AddDefaulted_GetRef();
			Window.Id = bLate ? TEXT("Late") : TEXT("Early");
			Window.Kind = TEXT("combo");
			Window.StartMs = bLate ? SplitMs : 0;
			Window.EndMs = bLate ? Actions[0].DurationMs : SplitMs;
		}
		Set.Routes[1].Edge.Window = TEXT("Early");
		auto Branch = Set.Routes[1];
		Branch.StableId = FGuid::NewDeterministicGuid(TEXT("ReleaseLate"));
		Branch.Edge.Id = TEXT("ReleaseLate");
		Branch.Edge.Target = TEXT("Sword.A3");
		Branch.Edge.Window = TEXT("Late");
		Branch.Edge.SourceLine = 5;
		Set.Routes.Add(MoveTemp(Branch));
		auto Finish = Set.Routes[3];
		Finish.StableId = FGuid::NewDeterministicGuid(TEXT("FinishLate"));
		Finish.From = TEXT("Sword.A3");
		Finish.Edge.Id = TEXT("FinishLate");
		Finish.Edge.SourceLine = 6;
		Set.Routes.Add(MoveTemp(Finish));
		Set.Fingerprint = TEXT("1d0a1c4911f341a5952c11183c010467");
	}

	static bool Enabled()
	{
		FString Address;
		const TCHAR* Args = FCommandLine::Get();
		return !GIsEditor && !IsRunningCommandlet() && FParse::Param(Args, TEXT("DskPredictionWire"))
			&& FParse::Value(Args, TEXT("MULTIHOME="), Address) && Address == TEXT("127.0.0.1");
	}

	static bool Local(UNetConnection* Connection)
	{
		return Connection && Connection->LowLevelGetRemoteAddress(false) == TEXT("127.0.0.1");
	}

	static void Fail(const FString& Why)
	{
		UE_LOG(LogTemp, Error, TEXT("DSKPRED FAIL %s"), *Why);
		FPlatformMisc::RequestExitWithStatus(false, 1);
	}
}

ADskPredictionPeer::ADskPredictionPeer()
{
	bReplicates = true;
	bOnlyRelevantToOwner = true;
	PrimaryActorTick.bCanEverTick = true;
	Host = CreateDefaultSubobject<UDreamSkillComponent>(TEXT("Skills"));
	Router = CreateDefaultSubobject<UDreamSkillRouter>(TEXT("Routes"));
	Link = CreateDefaultSubobject<UDreamSkillNetComponent>(TEXT("Inputs"));
}

void ADskPredictionPeer::BeginPlay()
{
	Super::BeginPlay();
	using namespace UE::DreamSkill::Tests::Prediction;
	if (!Enabled()) { SetActorTickEnabled(false); return; }
	const auto* Driver = GetWorld()->GetNetDriver();
	if (!Driver || !Local(HasAuthority() ? GetNetConnection() : Driver->ServerConnection.Get())) { Fail(TEXT("loopback required")); return; }
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && DSK_WITH_TREE
	bEnabled = true;
	auto* Set = MakeDskNetSet(this);
	auto& Definition = Set->Skills.FindChecked(TEXT("Sword"))->Definition;
	auto& Hit = Definition.Hits.AddDefaulted_GetRef();
	Hit.Id = TEXT("Impact");
	Hit.Origin = TEXT("Self");
	Hit.RadiusCm = 100.f;
	for (auto& Action : Definition.Actions)
	{
		Action.DurationMs = 3500;
		if (Action.Id == TEXT("A2"))
		{
			auto& Event = Action.HitEvents.AddDefaulted_GetRef();
			Event.Hit = Hit.Id;
			Event.StartMs = 0;
		}
	}
	Set->Fingerprint = TEXT("fe122e16c63546c1a1ed3427dc2a6de9");
	bGrace = FParse::Param(FCommandLine::Get(), TEXT("DskPredictionGrace"));
	if (bGrace) { AddReleaseWindows(*Set); }
	if (HasAuthority())
	{
		ASC->AddAttributeSetSubobject(Attributes.Get());
		ASC->InitAbilityActorInfo(this, this);
		Attributes->SetMana(0.f);
		auto* Backend = NewObject<UDreamSkillGASBackend>(this);
		Backend->Costs.Attributes.Add(TEXT("Mana"), UDskGasAttributes::GetManaAttribute());
		UStateTree* Tree = nullptr;
		TArray<UE::DreamSkill::Compiler::FIssue> Issues;
		FString Why;
		// One isolated physical target per connection. Even if the fixtures overlap in
		// space, a query cannot touch another peer's contact account.
		AActor* Target = GetWorld()->SpawnActor<AActor>();
		if (!Target) { Fail(TEXT("spawn target")); return; }
		ContactTarget = Target;
		auto* Shape = NewObject<USphereComponent>(Target);
		Target->SetRootComponent(Shape);
		Shape->InitSphereRadius(20.f);
		Shape->SetCollisionObjectType(ECC_Pawn);
		Shape->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Shape->SetCollisionResponseToAllChannels(ECR_Block);
		Shape->RegisterComponent();
		Target->SetActorLocation(FVector(40, 0, 0));
		auto* Combat = NewObject<UDreamSkillCombatComponent>(this);
		Combat->RegisterComponent();
		Combat->CanTarget = [Victim = ContactTarget](FName, AActor& Candidate) { return &Candidate == Victim.Get(); };
		Combat->ApplyEffect = [Victim = ContactTarget](const FDreamSkillImpact& Value)
		{
			return Victim.IsValid() && Value.Target == Victim && Value.Hit == TEXT("Impact");
		};
		Combat->OnImpact.AddWeakLambda(this, [this](const FDreamSkillImpact& Value)
		{
			const FName ExpectedAction = bGrace && !bCompensate ? TEXT("A3") : TEXT("A2");
			if (++Impacts != 1 || Value.Target != ContactTarget || Value.Handle.ActionId != ExpectedAction)
			{
				UE::DreamSkill::Tests::Prediction::Fail(FString::Printf(TEXT("contact count=%d correctTarget=%d expected=%s actual=%s"),
					Impacts, int32(Value.Target == ContactTarget), *ExpectedAction.ToString(), *Value.Handle.ActionId.ToString()));
			}
		});
		Link->InputGraceMs = 120;
		if (!UE::DreamSkill::Compiler::BuildSkillTree(*Set, {}, false, Tree, Issues)
			|| !Host->Equip(Set, Backend, Why) || !Combat->Bind(Host, Router) || !Link->StartAuthority(Host, Router, Set, Tree, Why))
		{
			Fail(TEXT("wire setup: ") + (Issues.Num() ? Issues[0].Diagnostic.Message : Why));
			return;
		}
		const auto* Spec = ASC->FindAbilitySpecFromHandle(Backend->FindSpec(TEXT("Sword")));
		const auto* Instance = Spec ? Cast<UDreamSkillGameplayAbility>(Spec->GetPrimaryInstance()) : nullptr;
		if (!Instance || !Spec->SourceObject.IsExplicitlyNull() || Instance->GetDreamSkillBackend() != Backend)
		{
			Fail(TEXT("server ability grant must be local to its authority instance"));
			return;
		}
		Host->OnStarted.AddWeakLambda(this, [this](FDreamSkillActionHandle) { ++Started; });
		Host->OnActionEntered.AddWeakLambda(this, [this](FDreamSkillActionHandle)
		{
			++Entered;
			// Freeze only this test actor on A1. Its real release RPC will be queued
			// but deliberately left unresolved until the transport disconnects.
			if (bInterrupt && Entered == 1) { Link->bAutoStep = false; }
		});
		Host->OnFinished.AddWeakLambda(this, [this](FDreamSkillActionHandle) { ++Ended; });
		UE_LOG(LogTemp, Display, TEXT("DSKPRED SERVER READY session=%s"), *Link->Snapshot().Session.ToString());
		return;
	}
	if (!Link->BindClient(Set)) { Fail(TEXT("bind client")); return; }
	ReadyAt = FPlatformTime::Seconds() + (bGrace ? 3. : 1.);
	Link->OnResolution.AddWeakLambda(this, [this](FGuid Id, FName Reason, const FDreamSkillNetState& State)
	{
		if (!bEnabled) { return; }
		const auto Predicted = Link->PresentationCursor();
		UE_LOG(LogTemp, Display, TEXT("DSKPRED RESULT %d reason=%s authority=%s shown=%s unresolved=%d"),
			Replies, *Reason.ToString(), *State.State.ToString(), *Predicted.State.ToString(), Predicted.Unresolved);
		if (Replies == 0 && Id == Denied && Reason == TEXT("Cost") && State.State == TEXT("Idle")
			&& Predicted.State == State.State && !Predicted.Prediction.IsValid() && Predicted.Unresolved == 0)
		{
			++Replies;
			ServerRefill();
			return;
		}
		if (Replies == 1 && Id == Press && (Reason.IsNone() || Reason == TEXT("Superseded")))
		{
			++Replies;
			if (bInterrupt)
			{
				if (!Reason.IsNone() || State.State != TEXT("Sword.A1"))
				{
					UE::DreamSkill::Tests::Prediction::Fail(TEXT("disconnect missing A1 confirmation"));
					return;
				}
				Release = Link->PredictInput(TEXT("IA_Light"), true);
				if (!Release.IsValid()) { UE::DreamSkill::Tests::Prediction::Fail(TEXT("disconnect release")); }
			}
			return;
		}
		if (bInterrupt && Replies == 2 && Id == Release && Reason == TEXT("Disconnected") && !State.Session.IsValid())
		{
			++Replies;
			return;
		}
		const FName ExpectedState = bGrace && !bCompensate ? TEXT("Sword.A3") : TEXT("Sword.A2");
		if (Replies == 2 && Id == Release && Reason.IsNone() && State.State == ExpectedState
			&& Predicted.State == State.State && !Predicted.Prediction.IsValid() && Predicted.Unresolved == 0)
		{
			++Replies;
			ServerReconciled(PriorSession);
			return;
		}
		UE::DreamSkill::Tests::Prediction::Fail(TEXT("unexpected resolution: ") + Reason.ToString());
	});
#else
	Fail(TEXT("requires uncooked editor, DreamTree and development tests"));
#endif
}

void ADskPredictionPeer::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bEnabled && bInterrupt && HasAuthority() && !bArmed && !Link->bAutoStep && Link->NumAuthorityInputs() != 0)
	{
		if (Link->NumAuthorityInputs() != 1 || !Host->IsActiveSkill() || Host->Current().ActionId != TEXT("A1")
			|| !ActiveGAS() || Host->IsWorldScheduled() || Router->ConsumedInputs() != 1 || Started != 1 ||
			Entered != 1 || Ended != 0 || Impacts != 0 || Attributes->GetMana() != 95.f)
		{
			UE::DreamSkill::Tests::Prediction::Fail(TEXT("disconnect precondition"));
			return;
		}
		bArmed = true;
		UE_LOG(LogTemp, Display, TEXT("DSKPRED DISCONNECT ARMED session=%s pending=1 action=A1 gas=1 mana=95"), *Session().ToString());
		ClientDisconnectNow();
	}
	if (bEnabled && !HasAuthority() && Host->IsActiveSkill()) { UE::DreamSkill::Tests::Prediction::Fail(TEXT("client gameplay")); return; }
	if (bEnabled && bGrace && !HasAuthority() && Replies == 2 && !Release.IsValid()) { TryGraceRelease(); return; }
	if (!bEnabled || HasAuthority() || (Denied.IsValid() && !bSubmitTap) || !Link->Snapshot().Session.IsValid() ||
		!HasLocalNetOwner() || FPlatformTime::Seconds() < ReadyAt || !Link->PrepareInputClock()) { return; }
	UE_LOG(LogTemp, Display, TEXT("DSKPRED CLOCK READY phase=%d session=%s"), Replies, *Link->Snapshot().Session.ToString());
	if (bSubmitTap)
	{
		bSubmitTap = false;
		SubmitTap(PriorSession);
		return;
	}
	const auto* Copy = ASC->FindAbilitySpecFromClass(UDreamSkillGameplayAbility::StaticClass());
	const auto* Instance = Copy ? Cast<UDreamSkillGameplayAbility>(Copy->GetPrimaryInstance()) : nullptr;
	if (!Copy || !Copy->Handle.IsValid() || !Copy->SourceObject.IsExplicitlyNull() || (Instance && Instance->GetDreamSkillBackend()))
	{
		UE::DreamSkill::Tests::Prediction::Fail(TEXT("client expected a replicated spec without the authority backend"));
		return;
	}
	UE_LOG(LogTemp, Display, TEXT("DSKPRED CLIENT GRANT spec=1 backend=0"));
	Denied = Link->PredictInput(TEXT("IA_Light"));
	const auto Cursor = Link->PresentationCursor();
	if (!Denied.IsValid() || Cursor.Prediction != Denied || Cursor.State != TEXT("Sword.A1") ||
		Link->Snapshot().State != TEXT("Idle") || Host->IsActiveSkill())
	{
		UE::DreamSkill::Tests::Prediction::Fail(TEXT("local revocable start"));
	}
}

void ADskPredictionPeer::ServerRefill_Implementation()
{
	using namespace UE::DreamSkill::Tests::Prediction;
	if (!bEnabled || !HasAuthority() || !Local(GetNetConnection())) { return; }
	if (bRefilled || Host->IsActiveSkill() || Attributes->GetMana() != 0.f || Router->ConsumedInputs() || Started)
	{
		Fail(TEXT("refusal altered authority"));
		return;
	}
	bRefilled = true;
	Attributes->SetMana(100.f);
	ClientRetry(PriorSession, bInterrupt, bCompensate);
}

void ADskPredictionPeer::ClientRetry_Implementation(FGuid Retired, bool bLeaveDuringCast, bool bSampleRelease)
{
	if (!bEnabled || HasAuthority() || Replies != 1) { return; }
	bInterrupt = bLeaveDuringCast;
	bCompensate = bSampleRelease;
	PriorSession = Retired;
	bSubmitTap = true;
}

void ADskPredictionPeer::SubmitTap(FGuid Retired)
{
	Press = Link->PredictInput(TEXT("IA_Light"));
	if (bInterrupt || bGrace)
	{
		if (!Press.IsValid()) { UE::DreamSkill::Tests::Prediction::Fail(TEXT("invalid held press")); }
		return;
	}
	Release = Link->PredictInput(TEXT("IA_Light"), true);
	if (Retired.IsValid())
	{
		// A real previous connection supplied this ID. Inject its stale receipt locally
		// before any new server round can resolve the same sequence on this client.
		const auto Before = Link->Snapshot();
		auto Old = Before;
		Old.Session = Retired;
		auto* Function = Link->FindFunctionChecked(TEXT("ClientResult"));
		FStructOnScope Params(Function);
		auto* Memory = Params.GetStructMemory();
		FindFProperty<FUInt32Property>(Function, TEXT("Sequence"))->SetPropertyValue_InContainer(Memory, 2);
		*FindFProperty<FStructProperty>(Function, TEXT("Result"))->ContainerPtrToValuePtr<FDreamSkillNetState>(Memory) = Old;
		Link->ProcessEvent(Function, Memory);
		if (Replies != 1 || Before.Session == Retired || Before.Session != Link->Snapshot().Session ||
			Link->PresentationCursor().Unresolved != 2)
		{
			UE::DreamSkill::Tests::Prediction::Fail(TEXT("receipt from prior connection crossed sessions"));
			return;
		}
		UE_LOG(LogTemp, Display, TEXT("DSKPRED STALE PASS previous=%s active=%s unresolved=2"),
			*Retired.ToString(), *Before.Session.ToString());
	}
	const auto Cursor = Link->PresentationCursor();
	if (!Press.IsValid() || !Release.IsValid() || Cursor.Replayed != 2 || Cursor.Prediction != Release ||
		Cursor.State != TEXT("Sword.A2") || Host->IsActiveSkill())
	{
		UE::DreamSkill::Tests::Prediction::Fail(TEXT("rapid tap did not preview both edges"));
	}
}

void ADskPredictionPeer::ConfigureGrace(bool bEnabledForPeer)
{
	bCompensate = bEnabledForPeer;
	Link->InputGraceMs = bCompensate ? 120 : 0;
#if WITH_EDITOR
	// After production history sampling, before the router advances the action. Neither
	// the current server cursor nor the historical stamp comes from the test client.
	Router->OnDebugStep.AddWeakLambda(this, [this](int64 Now, const FDreamSkillContext&)
	{
		for (const auto& Command : Router->DebugBuffer())
		{
			if (Command.Phase != EDreamSkillInputPhase::Released || Command.At != Now || Command.bTried) { continue; }
			const auto* PC = Cast<APlayerController>(GetOwner());
			const auto* Info = PC ? PC->GetPlayerState<APlayerState>() : nullptr;
			PingMs = Info ? Info->GetPingInMilliseconds() : 0.f;
			BeforeMs = Host->Snapshot().LocalMs;
			AuthoredMs = Command.AuthoredLocalMs;
			UE_LOG(LogTemp, Display, TEXT("DSKPRED GRACE SAMPLE enabled=%d ping=%.2f before=%d sample=%d split=%d recovered=%d"),
				int32(bCompensate), PingMs, BeforeMs, AuthoredMs, UE::DreamSkill::Tests::Prediction::SplitMs, Link->CompensatedSamples());
		}
	});
#endif
}

void ADskPredictionPeer::TryGraceRelease()
{
	using namespace UE::DreamSkill::Tests::Prediction;
	const auto Pose = Link->PresentationCursor();
	if (Pose.State != TEXT("Sword.A1") || Pose.Unresolved) { Fail(TEXT("grace requires confirmed A1")); return; }
	// Warm the owner clock in A1. Then wait for the ordinary displayed action time.
	// A hitch that skips the target interval invalidates this trial, never adjust the packet.
	if (!bClockReady)
	{
		if (Pose.LocalMs < 500 || !Link->PrepareInputClock()) { return; }
		bClockReady = true;
	}
	const int32 ShownMs = Link->PresentationCursor().LocalMs;
	if (ShownMs < SplitMs - LeadMs) { return; }
	if (ShownMs >= SplitMs) { Fail(FString::Printf(TEXT("grace client missed early window local=%d split=%d"), ShownMs, SplitMs)); return; }
	const auto Before = Link->Snapshot();
	Release = Link->PredictInput(TEXT("IA_Light"), true);
	const auto Preview = Link->PresentationCursor();
	UE_LOG(LogTemp, Display, TEXT("DSKPRED GRACE RELEASE enabled=%d local=%d split=%d shown=%s snapshotServer=%lld snapshotLocal=%d"),
		int32(bCompensate), ShownMs, SplitMs, *Preview.State.ToString(), Before.ServerMs, Before.LocalMs);
	if (!Release.IsValid() || Preview.State != TEXT("Sword.A2") || Preview.Prediction != Release || Preview.Unresolved != 1)
	{
		Fail(TEXT("grace release did not preview early action"));
	}
}

bool ADskPredictionPeer::VerifyGraceRoute() const
{
	using namespace UE::DreamSkill::Tests::Prediction;
	const FName Action = bCompensate ? TEXT("A2") : TEXT("A3");
	const FName Window = bCompensate ? TEXT("Early") : TEXT("Late");
	const auto* Route = Router->Trace().FindByPredicate([](const FDreamSkillRouteTrace& Row)
	{
		return Row.bConsumed && Row.Trigger == TEXT("Input.Light.Released");
	});
	if (!Route || Route->Window != Window || Route->InputAt != Route->Now || Link->Snapshot().Action != Action ||
		!FMath::IsFinite(PingMs) || PingMs <= 0.f || BeforeMs < SplitMs || Link->CompensatedSamples() != int32(bCompensate) ||
		(bCompensate ? (AuthoredMs < 0 || AuthoredMs >= SplitMs) : AuthoredMs != INDEX_NONE)) { return false; }
	UE_LOG(LogTemp, Display, TEXT("DSKPRED GRACE ROUTE enabled=%d action=%s ping=%.2f before=%d sample=%d split=%d recovered=%d"),
		int32(bCompensate), *Action.ToString(), PingMs, BeforeMs, AuthoredMs, SplitMs, Link->CompensatedSamples());
	return true;
}

void ADskPredictionPeer::ClientDisconnectNow_Implementation()
{
	using namespace UE::DreamSkill::Tests::Prediction;
	if (!bEnabled || HasAuthority() || !bInterrupt) { return; }
	const auto Speculative = Link->PresentationCursor();
	if (Replies != 2 || Speculative.Unresolved != 1 || Speculative.Prediction != Release ||
		Speculative.State != TEXT("Sword.A2") || Link->Snapshot().State != TEXT("Sword.A1"))
	{
		Fail(TEXT("not holding exactly one unacknowledged release"));
		return;
	}
	Link->Shutdown();
	if (Replies != 3 || Link->Snapshot().Session.IsValid() || Link->PresentationCursor().Prediction.IsValid())
	{
		Fail(TEXT("unresolved release survived disconnect"));
		return;
	}
	bEnabled = false;
	UE_LOG(LogTemp, Display, TEXT("DSKPRED DISCONNECT CLIENT PASS pending=1 retired=1 active=1"));
	FPlatformMisc::RequestExitWithStatus(false, 0);
}

bool ADskPredictionPeer::ActiveGAS() const
{
	return ASC->GetActivatableAbilities().ContainsByPredicate([](const FGameplayAbilitySpec& Spec) { return Spec.IsActive(); });
}

bool ADskPredictionPeer::Released() const
{
	return bInterrupt && bArmed && !bEnabled && !ActiveGAS() && !Host->IsActiveSkill() && Host->IsRecovering()
		&& !Host->HasPending() && !Host->IsRouted() && !Host->IsWorldScheduled() && !Host->IsComponentTickEnabled()
		&& !Link->IsComponentTickEnabled() && !Link->Snapshot().Session.IsValid() && !Link->NumAuthorityInputs()
		&& Router->State().IsNone() && Started == 1 && Entered == 1 && Ended == 1 && Impacts == 0
		&& Attributes->GetMana() == 95.f;
}

bool ADskPredictionPeer::Interrupt()
{
	if (!bEnabled || !HasAuthority() || !bArmed) { return false; }
	bEnabled = false;
	Link->Shutdown();
	// Keep the equipped body and target alive through the quiet interval. This catches
	// a delayed callback or scheduler visit that destroying the fixture would hide.
	SetOwner(nullptr);
	return Released();
}

void ADskPredictionPeer::FinishInterrupted()
{
	Host->Unequip();
	if (ContactTarget.IsValid()) { ContactTarget->Destroy(); }
	Destroy();
}

void ADskPredictionPeer::ServerReconciled_Implementation(FGuid Rejected)
{
	using namespace UE::DreamSkill::Tests::Prediction;
	if (!bEnabled || !HasAuthority() || !Local(GetNetConnection())) { return; }
	if (Rejected != PriorSession || !bRefilled || bReported || Started != 1 || Entered != 2 || Attributes->GetMana() != 95.f || Router->ConsumedInputs() != 2)
	{
		Fail(FString::Printf(TEXT("unexpected accounting starts=%d entered=%d mana=%.1f consumed=%d"),
			Started, Entered, Attributes->GetMana(), Router->ConsumedInputs()));
		return;
	}
	if (bGrace && !VerifyGraceRoute()) { Fail(TEXT("grace requires a late arrival and the matching sampled or current route")); return; }
	bReported = true;
	UE_LOG(LogTemp, Display, TEXT("DSKPRED SERVER CONFIRM session=%s starts=%d entered=%d mana=95 consumed=2"),
		*Link->Snapshot().Session.ToString(), Started, Entered);
}

void ADskPredictionPeer::Finish()
{
	if (bEnabled && HasAuthority() && bReported) { ClientFinish(); }
}

void ADskPredictionPeer::ClientFinish_Implementation()
{
	if (!bEnabled || HasAuthority() || Replies != 3) { return; }
	bEnabled = false;
	Link->Shutdown();
	if (bGrace)
	{
		UE_LOG(LogTemp, Display, TEXT("DSKPRED GRACE CLIENT PASS enabled=%d action=%s denied=1 resolved=3"),
			int32(bCompensate), bCompensate ? TEXT("A2") : TEXT("A3"));
	}
	else { UE_LOG(LogTemp, Display, TEXT("DSKPRED CLIENT PASS denied=1 replayed=2 resolved=3")); }
	FPlatformMisc::RequestExitWithStatus(false, 0);
}

FGuid ADskPredictionPeer::Session() const
{
	return Link->Snapshot().Session;
}

bool ADskPredictionPeer::Cleanup()
{
	if (!bEnabled || !HasAuthority() || !Complete() || Started != 1 || Entered != 2 || Router->ConsumedInputs() != 2) { return false; }
	bEnabled = false;
	Link->Shutdown();
	const bool bClean = !Host->IsActiveSkill() && !Host->HasPending() && !Link->Snapshot().Session.IsValid()
		&& Router->State().IsNone() && Attributes->GetMana() == 95.f;
	Host->Unequip();
	if (ContactTarget.IsValid()) { ContactTarget->Destroy(); }
	Destroy();
	return bClean;
}

ADskPredictionMode::ADskPredictionMode()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	bStartPlayersAsSpectators = true;
}

void ADskPredictionMode::BeginPlay()
{
	Super::BeginPlay();
	if (!UE::DreamSkill::Tests::Prediction::Enabled() || GetNetMode() != NM_DedicatedServer) { return; }
	FParse::Value(FCommandLine::Get(), TEXT("DskExpectedPlayers="), Expected);
	Expected = FMath::Clamp(Expected, 1, 8);
	FParse::Value(FCommandLine::Get(), TEXT("DskPredictionWaves="), Waves);
	Waves = FMath::Clamp(Waves, 1, 8);
	bDisconnect = FParse::Param(FCommandLine::Get(), TEXT("DskPredictionDisconnect"));
	bGrace = FParse::Param(FCommandLine::Get(), TEXT("DskPredictionGrace"));
	if (bGrace)
	{
		auto* Driver = GetWorld()->GetNetDriver();
		if (!Driver || bDisconnect || Expected != 2 || Waves != 1)
		{
			UE::DreamSkill::Tests::Prediction::Fail(TEXT("grace requires a dedicated driver and one uninterrupted pair"));
			return;
		}
		// Isolated test driver only. More server ticks keep interpolation finer than one-way transport.
		Driver->SetNetServerMaxTickRate(120);
		UE_LOG(LogTemp, Display, TEXT("DSKPRED GRACE DRIVER maxHz=%d"), Driver->GetNetServerMaxTickRate());
	}
	if (bDisconnect && (Expected != 2 || Waves != 1))
	{
		UE::DreamSkill::Tests::Prediction::Fail(TEXT("disconnect mode requires one wave of two peers"));
		return;
	}
	Deadline = FPlatformTime::Seconds() + 120.;
	SetActorTickEnabled(true);
	UE_LOG(LogTemp, Display, TEXT("DSKPRED SERVER LISTEN expected=%d"), Expected);
}

void ADskPredictionMode::PostLogin(APlayerController* NewPlayer)
{
	Super::PostLogin(NewPlayer);
	using namespace UE::DreamSkill::Tests::Prediction;
	if (!Deadline || !NewPlayer || NewPlayer->IsLocalPlayerController()) { return; }
	if (!Local(NewPlayer->GetNetConnection()) || Peers.Num() == Expected) { Fail(TEXT("unexpected peer")); return; }
	FActorSpawnParameters Params;
	Params.Owner = NewPlayer;
	auto* Peer = GetWorld()->SpawnActor<ADskPredictionPeer>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	if (!Peer) { Fail(TEXT("cannot spawn peer")); return; }
	if (bDisconnect && Peers.IsEmpty()) { Peer->ArmDisconnect(); }
	if (bGrace) { Peer->ConfigureGrace(Peers.IsEmpty()); }
	if (Waves > 1)
	{
		const FGuid Session = Peer->Session();
		if (!Session.IsValid() || Sessions.Contains(Session)) { Fail(TEXT("missing or reused session")); return; }
		if (Wave > 1) { Peer->SetPreviousSession(Sessions[(Wave - 2) * Expected + Peers.Num()]); }
		Sessions.Add(Session);
		UE_LOG(LogTemp, Display, TEXT("DSKPRED WAVE JOIN wave=%d slot=%d session=%s"), Wave, Peers.Num(), *Session.ToString());
	}
	Peers.Add(Peer);
}

void ADskPredictionMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Deadline) { return; }
	if (FPlatformTime::Seconds() > Deadline) { UE::DreamSkill::Tests::Prediction::Fail(TEXT("server timeout")); return; }
	if (bDisconnect) { CheckInterruptedPair(); return; }
	if (Waves > 1 && bSettled && Closed == Expected)
	{
		// Logout fires while the old connection is still attached to the driver. Wait
		// for the transport, not just the actor callbacks, before admitting a new wave.
		const auto* Driver = GetWorld()->GetNetDriver();
		if (!Driver || !Driver->ClientConnections.IsEmpty()) { return; }
		if (Sessions.Num() != Wave * Expected || Peers.ContainsByPredicate([](const auto& Peer) { return Peer.IsValid(); }))
		{
			UE::DreamSkill::Tests::Prediction::Fail(TEXT("session or owner survived wave drain"));
			return;
		}
		UE_LOG(LogTemp, Display, TEXT("DSKPRED WAVE PASS wave=%d players=%d accounts=%d cleaned=%d contacts=%d pending=0 connections=0"),
			Wave, Expected, Expected, Closed, Closed);
		if (Wave == Waves)
		{
			Deadline = 0.;
			const int32 Total = Sessions.Num();
			UE_LOG(LogTemp, Display, TEXT("DSKPRED SERVER PASS players=%d accounts=%d cleaned=%d contacts=%d waves=%d"),
				Total, Total, Total, Total, Wave);
			FPlatformMisc::RequestExitWithStatus(false, 0);
			return;
		}
		++Wave;
		Peers.Reset();
		Closed = 0;
		bSettled = false;
		Deadline = FPlatformTime::Seconds() + 120.;
		UE_LOG(LogTemp, Display, TEXT("DSKPRED SERVER LISTEN expected=%d wave=%d"), Expected, Wave);
		return;
	}
	if (!bSettled && Peers.Num() == Expected)
	{
		for (const auto& Peer : Peers) { if (!Peer.IsValid() || !Peer->Complete()) { return; } }
		bSettled = true;
		for (const auto& Peer : Peers) { Peer->Finish(); }
	}
}

void ADskPredictionMode::CheckInterruptedPair()
{
	using namespace UE::DreamSkill::Tests::Prediction;
	if (!Closed) { return; }
	if (!Peers[0].IsValid() || !Peers[0]->Released()) { Fail(TEXT("interrupted actor changed after logout")); return; }
	++QuietTicks;
	if (QuietTicks < 4 || FPlatformTime::Seconds() - ReleasedAt < .5 || Peers.Num() != 2) { return; }
	if (!bSettled)
	{
		if (!Peers[1].IsValid() || !Peers[1]->Complete()) { return; }
		bSettled = true;
		Peers[1]->Finish();
		return;
	}
	const auto* Driver = GetWorld()->GetNetDriver();
	if (Closed != 2 || !Driver || !Driver->ClientConnections.IsEmpty()) { return; }
	const auto* Dispatch = GetWorld()->GetSubsystem<UDreamSkillScheduler>();
	if ((Dispatch && Dispatch->NumScheduled()) || Peers[1].IsValid()) { Fail(TEXT("scheduler or completed actor survived")); return; }
	Deadline = 0.;
	Peers[0]->FinishInterrupted();
	UE_LOG(LogTemp, Display, TEXT("DSKPRED DISCONNECT SERVER PASS players=2 interrupted=1 completed=1 accounts=2 cleaned=2 contacts=1 pending=0 gas=0 scheduled=0 quietTicks=%u"), QuietTicks);
	FPlatformMisc::RequestExitWithStatus(false, 0);
}

void ADskPredictionMode::Logout(AController* Exiting)
{
	if (Deadline)
	{
		for (const auto& Peer : Peers)
		{
			if (!Peer.IsValid() || Peer->GetOwner() != Exiting) { continue; }
			if (bDisconnect && Peers[0] == Peer)
			{
				if (Closed || !Peer->Interrupt()) { UE::DreamSkill::Tests::Prediction::Fail(TEXT("unsettled authority on disconnect")); }
				else
				{
					Closed = 1;
					ReleasedAt = FPlatformTime::Seconds();
					UE_LOG(LogTemp, Display, TEXT("DSKPRED DISCONNECT CLEAN active=0 pending=0 gas=0 mana=95 scheduled=0"));
				}
				break;
			}
			if (!bSettled || !Peer->Cleanup()) { UE::DreamSkill::Tests::Prediction::Fail(TEXT("unclean disconnect")); break; }
			if (++Closed == Expected && Waves == 1 && !bDisconnect)
			{
				if (bGrace)
				{
					UE_LOG(LogTemp, Display, TEXT("DSKPRED GRACE SERVER PASS players=%d accounts=%d cleaned=%d contacts=%d recovered=1 controls=1"), Expected, Expected, Closed, Closed);
				}
				else { UE_LOG(LogTemp, Display, TEXT("DSKPRED SERVER PASS players=%d accounts=%d cleaned=%d contacts=%d"), Expected, Expected, Closed, Closed); }
				FPlatformMisc::RequestExitWithStatus(false, 0);
			}
			break;
		}
	}
	Super::Logout(Exiting);
}
