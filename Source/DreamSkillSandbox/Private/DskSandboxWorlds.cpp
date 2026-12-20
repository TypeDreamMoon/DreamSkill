// Copyright DreamMoon. All Rights Reserved.

#include "DskSandboxWorlds.h"
#include "DskSandboxAnchor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "PreviewScene.h"
#include "RHI.h"
#include "Subsystems/SubsystemCollection.h"
#include "UObject/StrongObjectPtr.h"
#if DSK_WITH_REALM
#include "DreamRealmSubsystem.h"
#endif

namespace UE::DreamSkill::Sandbox
{
	struct FWorlds::FRun : TSharedFromThis<FRun>
	{
		TWeakObjectPtr<UGameInstance> Owner;
		TStrongObjectPtr<UDskSandboxAnchor> Anchor;
		TUniquePtr<FPreviewScene> Preview;
		uint64 LastStep = MAX_uint64;
		bool bClosed = false;
		FString Failure;
		TWeakObjectPtr<UWorld> Arena, Stage;

#if DSK_WITH_REALM
		TWeakObjectPtr<UDreamRealmSubsystem> Registry;
		TStrongObjectPtr<UDreamRealmSubsystem> PrivateRegistry;
		FObjectSubsystemCollection<UGameInstanceSubsystem> Context;
		FRealmRequestId ArenaRequest, StageRequest;
		FRealmLease ArenaLease, StageLease;

		void Request(const FSoftObjectPath& Level, bool bStage)
		{
			FRealmRequest Spec;
			Spec.Purpose = bStage ? ERealmPurpose::Presentation : ERealmPurpose::Simulation;
			Spec.Backend = ERealmBackend::IsolatedWorld;
			Spec.Label = bStage ? TEXT("SkillSandboxStage") : TEXT("SkillSandboxBattle");
			Spec.Clock = ERealmClock::Manual;
			Spec.Map = TSoftObjectPtr<UWorld>(Level);
			Spec.Required = { ERealmCapability::IndependentScene, ERealmCapability::ActorLifecycle };
			const TWeakPtr<FRun> Weak = AsShared();
			const auto Id = Registry->AcquireAsync(Owner.Get(), Spec, FRealmCompletion::CreateLambda(
				[Weak, bStage, Service = Registry](const FRealmResult& Result)
			{
				const auto Self = Weak.Pin();
				if (!Service.IsValid()) { return; }
				if (!Self || Self->bClosed)
				{
					if (Result.bSuccess) { Service->Release(Result.Lease); }
					return;
				}
				(bStage ? Self->StageRequest : Self->ArenaRequest) = {};
				if (!Result.bSuccess)
				{
					Self->Failure = Result.Reason.IsEmpty() ? TEXT("DreamRealm acquisition failed") : Result.Reason;
					return;
				}
				(bStage ? Self->StageLease : Self->ArenaLease) = Result.Lease;
				(bStage ? Self->Stage : Self->Arena) = Service->Resolve(Result.Lease);
			}));
			if (Id.IsValid()) { (bStage ? StageRequest : ArenaRequest) = Id; }
		}
#endif

		~FRun() { Close(); }

		void Close()
		{
			if (bClosed) { return; }
			bClosed = true;
#if DSK_WITH_REALM
			if (auto* Service = Registry.Get())
			{
				if (StageRequest.IsValid()) { Service->Cancel(StageRequest); }
				if (ArenaRequest.IsValid()) { Service->Cancel(ArenaRequest); }
				if (StageLease.IsValid()) { Service->Release(StageLease); }
				if (ArenaLease.IsValid()) { Service->Release(ArenaLease); }
			}
			if (PrivateRegistry)
			{
				PrivateRegistry->Deinitialize();
				PrivateRegistry.Reset();
			}
#else
			if (auto* World = Arena.Get())
			{
				World->EndPlay(EEndPlayReason::Quit);
				World->DestroyWorld(false);
				GEngine->DestroyWorldContext(World);
			}
#endif
			Arena.Reset();
			Stage.Reset();
			if (Anchor) { Anchor->SetPreviewContext(nullptr); }
			Preview.Reset();
			Anchor.Reset();
		}
	};

	FWorlds::FWorlds() = default;
	FWorlds::~FWorlds() { Stop(); }

	bool FWorlds::Start(UGameInstance* Host, const FConfig& Config, FString& Error)
	{
		if (Run || !GEngine) { Error = TEXT("Sandbox unavailable"); return false; }
		if (Config.Map == EMap::Level)
		{
			const auto& Level = Config.Level;
			if (Level.IsNull() || !Level.GetSubPathString().IsEmpty() ||
				!FPackageName::IsValidLongPackageName(Level.GetLongPackageName()) ||
				!FPackageName::DoesPackageExist(Level.GetLongPackageName()))
			{
				Error = TEXT("请选择已保存的测试关卡资产"); return false;
			}
			if (auto* Existing = Cast<UWorld>(Level.ResolveObject()); Existing && Existing->IsInitialized())
			{
				Error = TEXT("请使用未在编辑器或游戏中运行的测试关卡"); return false;
			}
		}
		const auto S = MakeShared<FRun>();
		Run = S;
		if (!Host)
		{
			S->Preview = MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues().SetEditor(false)
				.SetCreateDefaultLighting(false).SetTransactional(false).SetForceMipsResident(false)
				.SetCreatePhysicsScene(false).ShouldSimulatePhysics(false).AllowAudioPlayback(false));
			auto* AnchorWorld = S->Preview->GetWorld();
			AnchorWorld->SetShouldTick(false);
			S->Anchor.Reset(NewObject<UDskSandboxAnchor>(GEngine, NAME_None, RF_Transient));
			S->Anchor->SetPreviewContext(GEngine->GetWorldContextFromWorld(AnchorWorld));
			Host = S->Anchor.Get();
		}
		S->Owner = Host;
		if (!IsValid(Host) || !Host->GetWorld()) { Error = TEXT("Missing sandbox context"); return false; }
#if DSK_WITH_REALM
		if (S->Anchor)
		{
			// The registry only needs the world context. Initializing every installed game
			// subsystem here would also run project startup in an asset editor.
			S->PrivateRegistry.Reset(NewObject<UDreamRealmSubsystem>(Host, NAME_None, RF_Transient));
			S->PrivateRegistry->Initialize(S->Context);
			S->Registry = S->PrivateRegistry.Get();
		}
		else { S->Registry = Host->GetSubsystem<UDreamRealmSubsystem>(); }
		if (!S->Registry.IsValid()) { Error = TEXT("DreamRealm subsystem unavailable"); return false; }
		S->Request(Config.Map == EMap::Level ? Config.Level : FSoftObjectPath(), false);
		if (S->Failure.IsEmpty() && FApp::CanEverRender() && !GUsingNullRHI && !IsRunningDedicatedServer())
		{
			S->Request({}, true);
		}
		Error = S->Failure;
		return Error.IsEmpty();
#else
		if (Config.Map == EMap::Level) { Error = TEXT("载入外部关卡需要 DreamRealm"); return false; }
		UWorld::InitializationValues Init;
		Init.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(true).ShouldSimulatePhysics(false)
			.CreateNavigation(false).CreateAISystem(false).SetTransactional(false);
		auto* W = UWorld::CreateWorld(EWorldType::GamePreview, false, NAME_None, nullptr, false, Host->GetWorld()->GetFeatureLevel(), &Init);
		if (!W) { Error = TEXT("Could not create private training scene"); return false; }
		S->Arena = W;
		W->SetShouldTick(false);
		GEngine->CreateNewWorldContext(EWorldType::GamePreview).SetCurrentWorld(W);
		W->InitializeActorsForPlay(FURL());
		W->BeginPlay();
		if (!W->GetBegunPlay()) { W->GetWorldSettings()->NotifyBeginPlay(); }
		return true;
#endif
	}

	bool FWorlds::Poll(FString& Error) const
	{
		if (!Run || Run->bClosed || !Run->Owner.IsValid()) { Error = TEXT("Training host lost"); return false; }
#if DSK_WITH_REALM
		if (!Run->Failure.IsEmpty()) { Error = Run->Failure; return false; }
		if (Run->ArenaRequest.IsValid() || Run->StageRequest.IsValid()) { return false; }
		if (!Run->Registry.IsValid() || !Run->Registry->IsOwned(Run->ArenaLease) ||
			(Run->StageLease.IsValid() && (!Run->Registry->IsOwned(Run->StageLease) || !Ocean())))
		{
			Error = TEXT("Training lease expired"); return false;
		}
#endif
		auto* World = Battle();
		if (!World || World->bIsTearingDown || World->ShouldTick() || World->GetGameInstance() || World->GetNetDriver() ||
			World->GetAuthGameMode() || !World->GetPhysicsScene() || !World->HasBegunPlay())
		{
			Error = TEXT("Battle world did not pass isolation checks"); return false;
		}
		return true;
	}

	bool FWorlds::Advance(FString& Error)
	{
		if (!Poll(Error) || Run->LastStep == GFrameCounter) { return false; }
		Run->LastStep = GFrameCounter;
#if DSK_WITH_REALM
		if (!Run->Registry->Step(Run->ArenaLease, .016))
		{
			if (!Run->Registry->IsValidLease(Run->ArenaLease)) { Error = TEXT("Battle lease invalid"); }
			return false;
		}
#else
		if (Run->Owner->GetWorld()->bInTick) { Error = TEXT("Wait until the host tick has ended"); return false; }
		Battle()->Tick(LEVELTICK_All, .016f);
#endif
		return true;
	}

	void FWorlds::Stop() { if (const auto Old = MoveTemp(Run)) { Old->Close(); } }
	UWorld* FWorlds::Battle() const { return Run ? Run->Arena.Get() : nullptr; }
	UWorld* FWorlds::Ocean() const { return Run ? Run->Stage.Get() : nullptr; }
	UGameInstance* FWorlds::Game() const { return Run ? Run->Owner.Get() : nullptr; }
	bool FWorlds::UsesRealm() const { return DSK_WITH_REALM != 0; }
}
