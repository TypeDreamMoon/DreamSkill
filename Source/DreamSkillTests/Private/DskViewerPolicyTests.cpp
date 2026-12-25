// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillViewer.h"
#include "DskTestExamples.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace UE::DreamSkill::Tests::ViewPolicy
{
	using E = EDreamSkillViewPolicy;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnvelope, "DreamSkill.Presentation.Viewer.Envelope",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FEnvelope::RunTest(const FString&)
	{
		FDreamSkillViewSpec S;
		S.bEnabled = S.bHideHUD = S.bBlockMove = S.bBlockLook = true;
		S.Mode = EDreamSkillViewMode::Override;
		S.EnterMs = 350;
		S.ReturnMs = 2750;
		S.FadeMs = 100;
		S.RecoverMs = 3400;
		S.Exposure = -1.5f;
		auto At = [&](E Policy, int32 Time) { return FDreamSkillViewer::Evaluate(S, Policy, Time); };
		TestTrue(TEXT("Short version owns only the opening"), At(E::Short, 349).bActive && !At(E::Short, 350).bActive);
		TestTrue(TEXT("Fade-in and fade-out are symmetric and bounded"),
			At(E::Override, 350).Exposure == 0 && At(E::Override, 400).Exposure == -.75f &&
			At(E::Override, 450).Exposure == -1.5f && At(E::Override, 2650).Exposure == -1.5f &&
			At(E::Override, 2700).Exposure == -.75f && At(E::Override, 2750).Exposure == 0);
		TestTrue(TEXT("Local override expires before input returns"), At(E::Authored, 2800).Exposure == 0 &&
			At(E::Authored, 3399).bBlockMove && !At(E::Authored, 3400).bBlockLook && !At(E::Authored, 3400).bHideHUD);
		TestTrue(TEXT("World and off never borrow exposure"), At(E::World, 1200).Exposure == 0 && At(E::World, 1200).bActive &&
			!At(E::Off, 1200).bActive && !At(E::Off, 1200).bHideHUD && !At(E::World, -1).bActive);
		S.Mode = EDreamSkillViewMode::World;
		S.FadeMs = 0;
		TestTrue(TEXT("Author policy and explicitly forced override can differ without changing the source"),
			At(E::Authored, 350).Exposure == 0 && At(E::Override, 350).Exposure == -1.5f && At(E::Override, 2750).Exposure == 0);
		return !HasAnyErrors();
	}
}
#endif

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
#include "DreamSkillComponent.h"
#include "DreamSkillPresentationComponent.h"
#include "DskPublish.h"
#include "DskHostTests.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Tests/AutomationCommon.h"

namespace UE::DreamSkill::Tests::ViewPolicy
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIndependent, "DreamSkill.Presentation.Viewer.SharedAction",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FIndependent::RunTest(const FString&)
	{
		FTestWorldWrapper World;
		if (!World.CreateTestWorld(EWorldType::Game) || !World.BeginPlayInTestWorld()) { return false; }
		auto* Level = World.GetTestWorld();
		auto* Owner = Level->SpawnActor<ACameraActor>();
		auto* BaseA = Level->SpawnActor<ACameraActor>(FVector(35, 0, 400), FRotator::ZeroRotator);
		auto* BaseB = Level->SpawnActor<ACameraActor>(FVector(0, -120, 700), FRotator::ZeroRotator);
		auto* A = Level->SpawnActor<APlayerController>();
		auto* B = Level->SpawnActor<APlayerController>();
		if (!Owner || !A || !B || !BaseA || !BaseB) { return false; }
		A->SetAsLocalPlayerController();
		B->SetAsLocalPlayerController();
		A->SetViewTarget(BaseA);
		B->SetViewTarget(BaseB);
		auto* Host = NewObject<UDreamSkillComponent>(Owner);
		Host->RegisterComponent();
		Host->bAutoAdvance = false;
		auto* Backend = NewObject<UDskAsyncTestBackend>(Host);
		auto* Show = NewObject<UDreamSkillPresentationComponent>(Owner);
		Show->RegisterComponent();

		Compiler::FCompiledSet Compiled;
		TArray<Compiler::FIssue> Issues;
		UDreamSkillSet* Set = nullptr;
		if (!Compiler::CompileSet(UE::DreamSkill::Tests::ExampleRoot() / TEXT("Starfall/Starfall.dsks"), Compiled, Issues) ||
			!Compiler::PublishSet(Compiled, TEXT("/Game/DskViewerSample"), false, Set, Issues)) { return false; }
		// Exercise two seats on a single action generation. The separate authority matrix covers GAS and hits.
		Set->Backend = Backend->Kind();
		FString Error;
		if (!Host->Equip(Set, Backend, Error) || !Show->Bind(Host, Set) || !Show->SetViewer(A, E::Override) ||
			!Show->SetViewer(B, E::World)) { AddError(TEXT("Viewer setup: ") + Error); return false; }
		const FName Slot(TEXT("Ultimate"));
		if (!TestTrue(TEXT("Both seats take the same authored sequence"), Host->Request(Slot).Committed() &&
			Show->IsViewing(A) && Show->IsViewing(B) && !Show->ClearViewers())) { return false; }
		const auto First = Host->Current();
		TestTrue(TEXT("Advance both"), Host->AdvanceTo(First, 1200));
		auto* ShotA = Cast<ACameraActor>(A->GetViewTarget());
		auto* ShotB = Cast<ACameraActor>(B->GetViewTarget());
		if (!TestTrue(TEXT("Two independent cameras at one pose"), ShotA && ShotB && ShotA != ShotB &&
			ShotA->GetActorLocation().Equals(ShotB->GetActorLocation(), .01) && ShotA->GetCameraComponent()->FieldOfView == 40.f)) { return false; }
		TestTrue(TEXT("Only A sees the local exposure"),
			FMath::IsNearlyEqual(ShotA->GetCameraComponent()->PostProcessSettings.AutoExposureBias -
				ShotB->GetCameraComponent()->PostProcessSettings.AutoExposureBias, -1.5f));
		TestTrue(TEXT("One player's skip leaves the other and the skill alive"),
			Show->SkipViewer(First, A) && !Show->SkipViewer(First, A) && !Show->IsViewing(A) && A->GetViewTarget() == BaseA &&
			!A->IsMoveInputIgnored() && Show->IsViewing(B) && B->GetViewTarget() == ShotB && B->IsMoveInputIgnored() &&
			Host->Current() == First && Host->AdvanceTo(First, 2750) && Host->AdvanceTo(First, 3300));
		const auto Midpoint = (FVector(300,520,235) + BaseB->GetActorLocation()) * .5;
		TestTrue(TEXT("World camera blends back to the correct seat's base pose"),
			ShotB->GetActorLocation().Equals(Midpoint, .05) && Host->AdvanceTo(First, 3400) &&
			B->GetViewTarget() == BaseB && !Show->IsPlaying() && !B->IsLookInputIgnored());
		TestTrue(TEXT("A stale skip cannot suppress the next action"),
			Host->Stop(First, false) && Host->Request(Slot).Committed() && !Show->SkipViewer(First, B) && Show->IsViewing(B));
		const auto Next = Host->Current();
		Show->SetEnabled(false);
		TestTrue(TEXT("Turning off both seats is presentation only"), Host->Current() == Next && !Show->IsPlaying() &&
			!A->IsMoveInputIgnored() && !B->IsMoveInputIgnored() && A->GetViewTarget() == BaseA && B->GetViewTarget() == BaseB);
		Host->Unequip();
		return !HasAnyErrors();
	}
}
#endif
