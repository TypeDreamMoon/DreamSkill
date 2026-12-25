// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillResources.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillComponent.h"
#include "DreamSkillMinimalBackend.h"
#include "DreamSkillPresentationComponent.h"
#include "DskPublish.h"
#include "DskTestWorld.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/Paths.h"
#include "UObject/GarbageCollection.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Tests::Resources
{
	using EState = EDreamSkillLoadState;
	using ETier = EDreamSkillLoadTier;
	static const FSoftObjectPath Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static const FSoftObjectPath Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static const FSoftObjectPath Cone(TEXT("/Engine/BasicShapes/Cone.Cone"));

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskResourceShutdown, "DreamSkill.Resources.WorldShutdown",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskResourceShutdown::RunTest(const FString&)
	{
		FDskTestWorld Game;
		if (!Game.Open(*this) || !Game.BeginPlay()) { return false; }
		auto* Cache = Game.World.GetTestWorld()->GetSubsystem<UDreamSkillResources>();
		if (!TestNotNull(TEXT("World-local cache"), Cache)) { return false; }
		TestFalse(TEXT("Empty asset"), Cache->Acquire({}).IsValid());
		TestFalse(TEXT("Negative estimate"), Cache->Acquire(Cube, ETier::Normal, -1).IsValid());
		TestFalse(TEXT("Script class"), Cache->Acquire(FSoftObjectPath(TEXT("/Script/Engine.Actor"))).IsValid());
		Cache->SetConcurrency(1);
		const auto Old = Cache->Acquire(Cube);
		const auto Wait = Cache->Acquire(Sphere, ETier::Background);
		const auto Later = Cache->Acquire(Cone, ETier::Normal);
		const auto Raise = Cache->Acquire(Sphere, ETier::Urgent);
		const auto Info = Cache->Stats();
		TestTrue(TEXT("One dispatch, two queued paths and one promotion"), Info.Leases == 4 && Info.Merged == 1
			&& Info.Loading == 1 && Info.Queued == 2 && Info.Started == 1 && Cache->State(Wait) == EState::Queued);
		TestTrue(TEXT("Cancellation schedules the promoted sibling before the normal tier"),
			Cache->Release(Old) && Cache->State(Wait) == EState::Loading && Cache->State(Later) == EState::Queued);
		TestTrue(TEXT("Duplicate release and cancellation of a queued path"),
			!Cache->Release(Old) && Cache->Release(Later) && Cache->Stats().Canceled == 2 && !Cache->Find(Later));
		TestTrue(TEXT("Do not cancel another caller's load"), Cache->Release(Raise) && Cache->Stats().Loading == 1);
		TStrongObjectPtr<UDreamSkillResources> Keep(Cache);
		if (!Game.World.DestroyTestWorld(false)) { Game.World.ForwardErrorMessages(this); return false; }
		TestTrue(TEXT("Teardown drains queued/loading references and closes the cache"),
			Cache->Stats().Entries == 0 && Cache->Stats().Leases == 0 && Cache->Stats().Loading == 0
			&& !Cache->Acquire(Sphere).IsValid() && !Cache->Release(Wait));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskWarmupBindings, "DreamSkill.Resources.PresentationBindings",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskWarmupBindings::RunTest(const FString&)
	{
		FDskTestWorld Game;
		if (!Game.Open(*this) || !Game.BeginPlay()) { return false; }
		auto* Cache = Game.World.GetTestWorld()->GetSubsystem<UDreamSkillResources>();
		if (!TestNotNull(TEXT("World cache"), Cache)) { return false; }
		Cache->SetConcurrency(1);
		auto* Host = NewObject<UDreamSkillComponent>(Game.Fighter);
		Host->RegisterComponent();
		auto* Adapter = NewObject<UDreamSkillMinimalBackend>(Host);
		Host->Execute = Adapter->MakeExecutor();
		auto* Show = NewObject<UDreamSkillPresentationComponent>(Game.Fighter);
		Show->RegisterComponent();
		auto Bind = [Show](FName Key, FSoftObjectPath Path, ETier Tier)
		{
			auto& Spec = Show->WarmupAssets.Add(Key);
			Spec.Asset = TSoftObjectPtr<UObject>(Path);
			Spec.Tier = Tier;
			Spec.EstimateKiB = 8;
		};
		Bind(TEXT("Idle"), Sphere, ETier::Background);
		Bind(TEXT("Urgent"), Cube, ETier::Urgent);
		Bind(TEXT("Skip"), Cone, ETier::Urgent);
		Bind(TEXT("Empty"), {}, ETier::Normal);
		Show->Assets.Add(TEXT("Skip"), Game.Fighter);
		TestTrue(TEXT("Invalid bind has no streaming side effects"), !Show->Bind(Host, nullptr) && !Cache->Stats().Leases);
		Compiler::FCompiledSet Draft;
		TArray<Compiler::FIssue> Issues;
		UDreamSkillSet* Preview = nullptr;
		FString Error;
		if (!Compiler::CompileDraft(FPaths::ProjectDir() / TEXT("Prewarm.dsks"),
			[](const FString& Path, FString& Text)
			{
				Text = Path.EndsWith(TEXT(".dsks")) ? TEXT("SkillSet Prewarm {\n Backend = Minimal\n Skills { Step = Pose }\n}")
					: TEXT("Skill Pose {\n Ability = GA_DreamSkill\n Entry = Stand\n Action Stand { Duration = 300ms }\n}");
				return true;
			}, Draft, Issues) || !Compiler::PublishSet(Draft, TEXT("/Game/ResourcePreviewTest"), false, Preview, Issues)
			|| !Host->Equip(Preview, Adapter, Error) || !Show->Bind(Host, Preview))
		{
			for (const auto& I : Issues) { AddError(I.Diagnostic.Message); }
			AddError(TEXT("Bind failed: ") + Error);
			return false;
		}
		TestTrue(TEXT("Urgent entries dispatch first and explicit assets win"),
			Show->RejectedWarmups() == 1 && Show->PreloadState(TEXT("Urgent")) == EState::Loading
			&& Show->PreloadState(TEXT("Idle")) == EState::Queued && Cache->Stats().Leases == 2
			&& Cache->Stats().PinnedBytes == 16384 && Show->PreloadState(TEXT("Skip")) == EState::Invalid);
		Show->SetEnabled(false);
		TestTrue(TEXT("Disable cancels even before first cue"), Cache->Stats().Entries == 0 && Cache->Stats().Leases == 0
			&& Show->Assets.FindRef(TEXT("Skip")).Get() == Game.Fighter);
		Show->SetEnabled(true);
		TestTrue(TEXT("Releasing a pending alias does not affect siblings"), Show->ReleasePreload(TEXT("Idle"))
			&& !Show->ReleasePreload(TEXT("Idle")) && Cache->Stats().Leases == 1);
		Show->OnRevision(*Preview);
		TestTrue(TEXT("No duplicate users across revision"), Cache->Stats().Leases == 2);
		Host->Unequip();
		TestTrue(TEXT("Unequip cleans even without an action"), Cache->Stats().Entries == 0 && Cache->Stats().Leases == 0);
		return !HasAnyErrors();
	}

	class FInspectResourceLifetime final : public IAutomationLatentCommand
	{
	public:
		explicit FInspectResourceLifetime(FAutomationTestBase* InTest) : Test(InTest) {}
		virtual ~FInspectResourceLifetime() override
		{
			if (!World) { return; }
			if (World->HasBegunPlay())
			{
				World->BeginTearingDown();
				World->EndPlay(EEndPlayReason::Quit);
			}
			if (auto* Instance = World->GetGameInstance()) { Instance->Shutdown(); }
			if (GEngine) { GEngine->DestroyWorldContext(World); }
			World->DestroyWorld(false);
		}

		virtual bool Update() override
		{
			if (!Cache)
			{
				if (!Setup()) { Test->AddError(TEXT("Cannot set up asynchronous resource test.")); return true; }
				return false;
			}
			if (Cache->Stats().Failed || FPlatformTime::Seconds() > Deadline)
			{
				Test->AddError(TEXT("Timed out or failed to stream the engine test meshes."));
				return true;
			}
			if (Cache->State(A) != EState::Ready || Cache->State(B) != EState::Ready) { return false; }
			UObject* First = Cache->Find(A);
			UObject* Other = Cache->Find(B);
			if (!Test->TestTrue(TEXT("Loaded two distinct assets"), First && Other && First != Other)) { return true; }
			Test->TestTrue(TEXT("Merged request resolves the same object"), First == Cache->Find(Shared)
				&& Show->PreloadState(TEXT("Gear")) == EState::Ready && Cache->Stats().Started == 3);
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
			Test->TestTrue(TEXT("Lease pins object across GC"), IsValid(First) && First == Cache->Find(A));
			Test->TestTrue(TEXT("Preloading does not install a binding before activation"), !Show->Assets.Contains(TEXT("Gear")));
			Host->Request(TEXT("Step"));
			if (!Test->TestTrue(TEXT("Presentation receives preloaded asset at action entry"),
				Host->IsActiveSkill() && Show->Assets.FindRef(TEXT("Gear")).Get() == First && !Show->ReleasePreload(TEXT("Gear"))))
			{
				return true;
			}
			Host->Stop(Host->Current());
			Show->Assets.Add(TEXT("Gear"), Other);
			Host->Unequip();
			Test->TestTrue(TEXT("Detaching releases only its own lease and preserves explicit overrides"),
				Show->Assets.FindRef(TEXT("Gear")).Get() == Other && Show->PreloadState(TEXT("Gear")) == EState::Invalid);
			Show->Assets.Reset();
			Test->TestTrue(TEXT("Last release alone returns a path to idle"),
				Cache->Release(A) && !Cache->Find(A) && !Cache->Stats().RetainedBytes && Cache->Release(Shared));
			const auto FirstBytes = Cache->Stats().RetainedBytes;
			Test->TestTrue(TEXT("Account resident assets and preserve in-use paths"),
				FirstBytes >= 1024 * 1024 && Cache->Stats().PinnedBytes > 0);
			const auto Reuse = Cache->Acquire(Cube);
			Test->TestTrue(TEXT("Idle hit with no new dispatch"), First == Cache->Find(Reuse) &&
				Cache->Stats().Hits == 1 && Cache->Stats().RetainedBytes == 0 && Cache->Stats().Started == 3);
			Cache->Release(B);
			Cache->Release(Reuse);
			Cache->SetBudget(FirstBytes);
			const auto Last = Cache->Acquire(Cube);
			Test->TestTrue(TEXT("LRU evicts the older sphere only"), Cache->Stats().Evicted == 1 &&
				Cache->Stats().Entries == 1 && Cache->Find(Last) == First);
			Cache->SetBudget(0);
			Cache->Trim();
			Test->TestTrue(TEXT("Zero budget cannot evict a live lease"), Cache->Find(Last) == First);
			Cache->Release(Last);
			const auto Stats = Cache->Stats();
			Test->TestTrue(TEXT("Last byte returned"), Stats.Entries == 0 && Stats.Leases == 0 && Stats.PinnedBytes == 0
				&& Stats.RetainedBytes == 0 && Stats.Evicted == 2);
			Test->AddInfo(FString::Printf(TEXT("Async resource audit: requests=%llu merged=%llu cacheHits=%llu canceled=%llu evicted=%llu releasedBytes=%lld"),
				Stats.Started, Stats.Merged, Stats.Hits, Stats.Canceled, Stats.Evicted, FirstBytes));
			return true;
		}

	private:
		FAutomationTestBase* Test;
		// This latent test spans real rendering frames. FTestWorldWrapper restores
		// its initial frame number on EndPlay, which would rewind the editor clock.
		UWorld* World = nullptr;
		UDreamSkillResources* Cache = nullptr;
		UDreamSkillPresentationComponent* Show = nullptr;
		UDreamSkillComponent* Host = nullptr;
		FGuid A, Shared, B;
		double Deadline = 0.;

		bool Setup()
		{
			if (!GEngine) { return false; }
			World = UWorld::CreateWorld(EWorldType::Game, false);
			if (!World) { return false; }
			World->SetShouldTick(false);
			auto* Instance = NewObject<UGameInstance>(GEngine);
			auto& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
			Context.OwningGameInstance = Instance;
			World->SetGameInstance(Instance);
			Context.SetCurrentWorld(World);
			Instance->Init();
			World->GetWorldSettings()->DefaultGameMode = AGameModeBase::StaticClass();
			FURL URL;
			World->SetGameMode(URL);
			if (!World->GetAuthGameMode()) { return false; }
			World->InitializeActorsForPlay(URL);
			World->BeginPlay();
			auto* Fighter = World->SpawnActor<AActor>();
			if (!Fighter) { return false; }
			Cache = World->GetSubsystem<UDreamSkillResources>();
			if (!Cache) { return false; }
			Compiler::FCompiledSet Draft;
			TArray<Compiler::FIssue> Issues;
			UDreamSkillSet* Preview = nullptr;
			if (!Compiler::CompileDraft(FPaths::ProjectDir() / TEXT("ResourcePreview.dsks"),
				[](const FString& Path, FString& Text)
				{
					Text = Path.EndsWith(TEXT(".dsks")) ? TEXT("SkillSet ResourcePreview {\n Backend = Minimal\n Skills { Step = Still }\n}")
						: TEXT("Skill Still {\n Ability = GA_DreamSkill\n Entry = IdlePose\n Action IdlePose { Duration = 400ms }\n}");
					return true;
				}, Draft, Issues) || !Compiler::PublishSet(Draft, TEXT("/Game/ResourcePreviewTest"), false, Preview, Issues))
			{
				for (const auto& I : Issues) { Test->AddError(I.Diagnostic.Message); }
				return false;
			}
			Host = NewObject<UDreamSkillComponent>(Fighter);
			Host->bAutoAdvance = false;
			Host->RegisterComponent();
			auto* Adapter = NewObject<UDreamSkillMinimalBackend>(Host);
			Host->Execute = Adapter->MakeExecutor();
			Show = NewObject<UDreamSkillPresentationComponent>(Fighter);
			Show->RegisterComponent();
			FString Error;
			if (!Host->Equip(Preview, Adapter, Error) || !Show->Bind(Host, Preview)) { Test->AddError(Error); return false; }

			Cache->SetBudget(1024ll * 1024 * 1024);
			const auto Original = Cache->Acquire(Cube, ETier::Background);
			if (!Cache->Release(Original)) { return false; }
			A = Cache->Acquire(Cube, ETier::Normal, 1024 * 1024);
			Shared = Cache->Acquire(Cube, ETier::Urgent);
			B = Cache->Acquire(Sphere, ETier::Normal);
			Deadline = FPlatformTime::Seconds() + 60.;
			return A.IsValid() && Shared.IsValid() && B.IsValid() && Show->PreloadAsset(TEXT("Gear"), Cube)
				&& !Show->PreloadAsset(TEXT("Gear"), Cone) && !Show->PreloadAsset(NAME_None, Cone)
				&& Cache->Stats().Merged == 2 && Cache->Stats().Leases == 4 && Cache->Stats().Canceled == 1;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskStreamLifetime, "DreamSkill.Resources.StreamLifetime",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FDskStreamLifetime::RunTest(const FString&)
	{
		ADD_LATENT_AUTOMATION_COMMAND(FInspectResourceLifetime(this));
		return true;
	}
}
#endif
