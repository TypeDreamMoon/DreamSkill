// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCameraSampler.h"
#include "DskTestExamples.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillComponent.h"
#include "DreamSkillMinimalBackend.h"
#include "DreamSkillPresentationComponent.h"
#include "DskPublish.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Tests/AutomationCommon.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Tests::RigPlayback
{
	using EPolicy = EDreamSkillViewPolicy;
	using FHandle = FDreamSkillActionHandle;

	struct FSeat
	{
		APlayerController* PC = nullptr;
		ACameraActor* Base = nullptr;
		EPolicy Policy = EPolicy::World;

		bool Create(UWorld& World, EPolicy InPolicy)
		{
			Policy = InPolicy;
			PC = World.SpawnActor<APlayerController>();
			Base = World.SpawnActor<ACameraActor>();
			if (!PC || !PC->PlayerCameraManager || !Base) { return false; }
			PC->SetAsLocalPlayerController();
			// The test controllers have no viewport or net connection. Drive the actual camera
			// manager explicitly, including its view-target and post-processing paths.
			PC->PlayerCameraManager->bUseClientSideCameraUpdates = false;
			auto* Lens = Base->GetCameraComponent();
			Lens->SetPostProcessBlendWeight(1.f);
			Lens->PostProcessSettings.bOverride_AutoExposureBias = true;
			Lens->PostProcessSettings.AutoExposureBias = .25f;
			Lens->PostProcessSettings.bOverride_BloomIntensity = true;
			Lens->PostProcessSettings.BloomIntensity = Policy == EPolicy::World ? .5f : .75f;
			PC->SetViewTarget(Base);
			return PC->GetViewTarget() == Base;
		}

		bool Restored() const
		{
			return PC->GetViewTarget() == Base && !PC->IsMoveInputIgnored() && !PC->IsLookInputIgnored();
		}

		const FMinimalViewInfo& Read() const
		{
			PC->PlayerCameraManager->UpdateCamera(0.f);
			return PC->PlayerCameraManager->GetCameraCacheView();
		}
	};

	struct FFixture
	{
		FTestWorldWrapper World;
		TStrongObjectPtr<UDreamSkillSet> Set;
		UDreamSkillComponent* Host = nullptr;
		UDreamSkillPresentationComponent* Show = nullptr;
		ACameraActor* Mount = nullptr;
		ACameraActor* Subject = nullptr;
		FSeat A, B;
		const FDreamSkillAction* Action = nullptr;
		FHandle H;

		~FFixture() { if (IsValid(Host)) { Host->Unequip(); } }

		bool Open(FAutomationTestBase& Test, bool bIndependentRoles = false)
		{
			Compiler::FCompiledSet Draft;
			TArray<Compiler::FIssue> Issues;
			const FString Source = UE::DreamSkill::Tests::ExampleRoot() / TEXT("CameraRig/CameraRig.dsks");
			auto Report = [&]()
			{
				for (const auto& Issue : Issues) { Test.AddError(Issue.File + TEXT(" ") + Issue.Diagnostic.Message); }
				return false;
			};
			if (!Compiler::CompileSet(Source, Draft, Issues)) { return Report(); }
			auto* Orbit = Draft.Slots.Find(TEXT("Orbit"));
			if (!Test.TestTrue(TEXT("Minimal rig example without a stage"),
				Draft.Backend == TEXT("Minimal") && Draft.Stages.IsEmpty() && Orbit && Orbit->Actions.Num() == 1)) { return false; }
			if (bIndependentRoles)
			{
				// In-memory variant only. Exercise separate role lifetimes and a nonzero per-seat exposure.
				auto& Cast = Orbit->Actions[0];
				Cast.CameraRig.Anchor = TEXT("Mount");
				Cast.CameraRig.LookAt = TEXT("Subject");
				Cast.View.Exposure = -1.25f;
				Cast.View.bBlockMove = Cast.View.bBlockLook = true;
			}
			UDreamSkillSet* Preview = nullptr;
			const FString Destination = TEXT("/Game/RigPlayback_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			if (!Compiler::PublishSet(Draft, Destination, false, Preview, Issues)) { return Report(); }
			Set.Reset(Preview);
			if (!Test.TestTrue(TEXT("Only transient objects are published"), Preview && Preview->GetOuter() == GetTransientPackage()
				&& Preview->HasAnyFlags(RF_Transient) && Preview->Stages.IsEmpty())) { return false; }
			if (!World.CreateTestWorld(EWorldType::Game) || !World.BeginPlayInTestWorld())
			{
				World.ForwardErrorMessages(&Test);
				return false;
			}
			auto* Level = World.GetTestWorld();
			auto* Owner = Level->SpawnActor<ACameraActor>(FVector(110, -230, 40), FRotator(0, 33, 0));
			Mount = bIndependentRoles ? Level->SpawnActor<ACameraActor>() : Owner;
			Subject = bIndependentRoles ? Level->SpawnActor<ACameraActor>(FVector(230, 40, 0), FRotator::ZeroRotator) : Owner;
			if (!Test.TestTrue(TEXT("Subjects and local seats"), Owner && Mount && Subject
				&& A.Create(*Level, EPolicy::Override) && B.Create(*Level, EPolicy::World))) { return false; }
			Host = NewObject<UDreamSkillComponent>(Owner);
			Host->bAutoAdvance = false;
			Host->RegisterComponent();
			auto* Backend = NewObject<UDreamSkillMinimalBackend>(Host);
			Host->Execute = Backend->MakeExecutor();
			Show = NewObject<UDreamSkillPresentationComponent>(Owner);
			Show->RegisterComponent();
			FString Error;
			if (!Host->Equip(Preview, Backend, Error) || !Show->Bind(Host, Preview) ||
				!Show->SetViewer(A.PC, A.Policy) || !Show->SetViewer(B.PC, B.Policy))
			{
				Test.AddError(TEXT("Minimal camera host setup failed: ") + Error);
				return false;
			}
			if (bIndependentRoles)
			{
				Show->Actors.Add(TEXT("Mount"), Mount);
				Show->Actors.Add(TEXT("Subject"), Subject);
			}
			return true;
		}

		bool Start(FAutomationTestBase& Test, FName Slot)
		{
			const auto* Skill = Set->FindSkill(Slot);
			Action = Skill ? Skill->FindAction(TEXT("Cast")) : nullptr;
			if (!Test.TestTrue(TEXT("Timed camera rig retained on published action"),
				Action && Action->CameraRig.bEnabled && Action->View.bEnabled && Action->View.RecoverMs == 3400)) { return false; }
			const auto Reply = Host->Request(Slot);
			H = Host->Current();
			return Test.TestTrue(TEXT("Two seats take over on ") + Slot.ToString() + TEXT(" ") + Reply.Reason.ToString() + TEXT(" ") + Show->LastError(),
				Reply.Result == EDreamSkillResult::CommittedRunning && Show->IsViewing(A.PC) && Show->IsViewing(B.PC)
				&& A.PC->GetViewTarget() != A.Base && B.PC->GetViewTarget() != B.Base && A.PC->GetViewTarget() != B.PC->GetViewTarget());
		}

		bool Matches(FAutomationTestBase& Test, const FSeat& Seat, int32 Ms) const
		{
			const auto& Rig = Action->CameraRig;
			FMinimalViewInfo Expected;
			Seat.Base->CalcCamera(0.f, Expected);
			const FTransform Target = Subject->GetActorTransform();
			if (!Test.TestTrue(TEXT("Pure sample"), FDreamSkillCameraSampler::Sample(Rig, Ms, Mount->GetActorTransform(),
				Rig.LookAt.IsNone() ? nullptr : &Target, Expected))) { return false; }
			const auto& Actual = Seat.Read();
			const auto& Lens = Actual.PostProcessSettings;
			const auto& Base = Expected.PostProcessSettings;
			const auto Policy = FDreamSkillViewer::Evaluate(Action->View, Seat.Policy, Ms);
			const FString Label = FString::Printf(TEXT("Live %s camera and lens at %d ms"), Seat.Policy == EPolicy::World ? TEXT("world") : TEXT("override"), Ms);
			return Test.TestTrue(Label, Show->IsViewing(Seat.PC) && Cast<ACameraActor>(Seat.PC->GetViewTarget()) &&
				Actual.Location.Equals(Expected.Location, .01) && Actual.Rotation.Equals(Expected.Rotation, .01)
				&& FMath::IsNearlyEqual(Actual.FOV, Expected.FOV, .001f) && Actual.PostProcessBlendWeight == 1.f
				&& Lens.bOverride_DepthOfFieldFocalDistance && Lens.bOverride_DepthOfFieldFstop
				&& FMath::IsNearlyEqual(Lens.DepthOfFieldFocalDistance, Base.DepthOfFieldFocalDistance, .01f)
				&& FMath::IsNearlyEqual(Lens.DepthOfFieldFstop, Base.DepthOfFieldFstop, .001f)
				&& Lens.bOverride_BloomIntensity && Lens.BloomIntensity == Base.BloomIntensity
				&& FMath::IsNearlyEqual(Lens.AutoExposureBias, Base.AutoExposureBias + Policy.Exposure, .001f));
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigCadence, "DreamSkill.Presentation.CameraRig.Playback.Cadence",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FRigCadence::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		FVector Reference = FVector::ZeroVector;
		for (int32 Rate : {30, 60, 120, 0})
		{
			if (!F.Start(*this, TEXT("Orbit")) || !F.Matches(*this, F.A, 0)) { return false; }
			// A zero rate takes a single long frame straight to the same non-key sample.
			for (int32 I = 1; Rate > 0 && I * 1000 / Rate < 1327; ++I)
			{
				if (!TestTrue(TEXT("Advance manual action clock"), F.Host->AdvanceTo(F.H, I * 1000 / Rate))) { return false; }
			}
			if (!F.Host->AdvanceTo(F.H, 1327) || !F.Matches(*this, F.A, 1327) || !F.Matches(*this, F.B, 1327)) { return false; }
			const auto& Live = F.A.Read();
			if (Rate == 30) { Reference = Live.Location; }
			TestTrue(TEXT("Frame rate independent motion and authored roll"), Reference.Equals(Live.Location, .001) && FMath::Abs(Live.Rotation.Roll) > 1.);
			auto Still = F.Action->CameraRig;
			for (auto& Key : Still.Keys) { Key.ShakeCm = 0; }
			FMinimalViewInfo Fixed;
			const FTransform Anchor = F.Mount->GetActorTransform();
			TestTrue(TEXT("Live camera includes spatial shake"), FDreamSkillCameraSampler::Sample(Still, 1327, Anchor, &Anchor, Fixed)
				&& FVector::Dist(Fixed.Location, Live.Location) > .01);
			if (!F.Host->AdvanceTo(F.H, 2600) || !F.Matches(*this, F.A, 2600)) { return false; }
			const auto& Later = F.A.Read();
			// Check the published Pulse key independently of the shared sampler, allowing its 1.1 cm shake.
			const FVector Pulse = Anchor.TransformPositionNoScale(FVector(0, 0, 125)
				+ FVector(0, 530, -65).RotateAngleAxis(115., FVector::UpVector));
			TestTrue(TEXT("Pulse orbit, roll and lens"), FVector::Dist(Pulse, Later.Location) <= 1.11
				&& FMath::IsNearlyEqual(Later.FOV, 50.f, .001f) && FMath::IsNearlyEqual(Later.Rotation.Roll, 4., .01)
				&& FMath::IsNearlyEqual(Later.PostProcessSettings.DepthOfFieldFocalDistance, 535.f, .01f)
				&& FMath::IsNearlyEqual(Later.PostProcessSettings.DepthOfFieldFstop, 4.5f, .001f));
			TestTrue(TEXT("Camera recovery leaves the authoritative action running"), F.Host->AdvanceTo(F.H, 3400)
				&& F.Host->Current() == F.H && !F.Show->IsPlaying() && F.A.Restored() && F.B.Restored());
			if (!TestTrue(TEXT("Stop before next rate"), F.Host->Stop(F.H, false))) { return false; }
		}
		if (!F.Start(*this, TEXT("Dolly"))) { return false; }
		return TestTrue(TEXT("Linear manual rotation without LookAt"), F.Action->CameraRig.LookAt.IsNone()
			&& F.Host->AdvanceTo(F.H, 1013) && F.Matches(*this, F.B, 1013)) && !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigPolicies, "DreamSkill.Presentation.CameraRig.Playback.Viewers",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FRigPolicies::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Open(*this, true) || !F.Start(*this, TEXT("Orbit"))) { return false; }
		F.Mount->SetActorTransform(FTransform(FRotator(0, -27, 0), FVector(85, -15, 50), FVector(2.)));
		F.Subject->SetActorTransform(FTransform(FRotator(20, 15, 0), FVector(300, 170, 25), FVector(.5)));
		if (!F.Host->AdvanceTo(F.H, 1250) || !F.Matches(*this, F.A, 1250) || !F.Matches(*this, F.B, 1250)) { return false; }
		TestTrue(TEXT("World and override differ only by local policy and each player's baseline"),
			FMath::IsNearlyEqual(F.A.Read().PostProcessSettings.AutoExposureBias - F.B.Read().PostProcessSettings.AutoExposureBias, -1.25f));
		const auto First = F.H;
		TestTrue(TEXT("Early skip restores only the chosen seat"), F.Show->SkipViewer(First, F.A.PC) && F.A.Restored()
			&& !F.Show->SkipViewer(First, F.A.PC) && F.Show->IsViewing(F.B.PC) && F.B.PC->IsMoveInputIgnored() && F.Host->Current() == First);
		F.Subject->SetActorLocation(FVector(-240, 330, 135));
		if (!F.Host->AdvanceTo(First, 1550) || !F.Matches(*this, F.B, 1550)) { return false; }
		if (!F.Host->Stop(First, false) || !F.Start(*this, TEXT("Orbit"))) { return false; }
		TestFalse(TEXT("Stale skip cannot affect a later cast"), F.Show->SkipViewer(First, F.A.PC));
		auto* External = F.World.GetTestWorld()->SpawnActor<ACameraActor>();
		if (!TestNotNull(TEXT("External shot"), External)) { return false; }
		F.A.PC->SetViewTarget(External);
		TestTrue(TEXT("External takeover cannot be overwritten on advance or exit"), F.Host->AdvanceTo(F.H, 1900)
			&& !F.Show->IsViewing(F.A.PC) && F.A.PC->GetViewTarget() == External && !F.A.PC->IsLookInputIgnored()
			&& F.Matches(*this, F.B, 1900) && F.Host->AdvanceTo(F.H, 3500) && F.B.Restored() && F.A.PC->GetViewTarget() == External);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigLostRole, "DreamSkill.Presentation.CameraRig.Playback.LostRole",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FRigLostRole::RunTest(const FString&)
	{
		for (bool bAnchor : {true, false})
		{
			FFixture F;
			if (!F.Open(*this, true) || !F.Start(*this, TEXT("Orbit"))) { return false; }
			if (!F.Host->AdvanceTo(F.H, 700) || !F.Matches(*this, F.A, 700)) { return false; }
			(bAnchor ? F.Mount : F.Subject)->Destroy();
			TestTrue(bAnchor ? TEXT("Missing anchor") : TEXT("Missing look target"),
				F.Host->AdvanceTo(F.H, 800) && !F.Show->IsPlaying() && F.A.Restored() && F.B.Restored()
				&& !F.Show->LastError().IsEmpty() && F.Host->Current() == F.H && F.Host->AdvanceTo(F.H, 2800));
		}
		return !HasAnyErrors();
	}
}
#endif
