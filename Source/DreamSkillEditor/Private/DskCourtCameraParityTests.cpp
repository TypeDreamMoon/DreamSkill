// Copyright DreamMoon. All Rights Reserved.

#include "DskCameraPreview.h"

#if WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
#include "DskPreviewProfile.h"
#include "DskPublish.h"
#include "DskWorkspace.h"
#include "DreamSkillBackend.h"
#include "DreamSkillViewer.h"
#include "Camera/CameraActor.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCourtCameraParity, "DreamSkill.Editor.Workspace.CourtCameraParity",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FCourtCameraParity::RunTest(const FString&)
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		if (!TestTrue(TEXT("DreamSkill examples available"), Plugin.IsValid())) { return false; }
		FTestWorldWrapper Fixture;
		if (!Fixture.CreateTestWorld(EWorldType::Game) || !Fixture.BeginPlayInTestWorld())
		{
			Fixture.ForwardErrorMessages(this);
			return false;
		}
		auto* World = Fixture.GetTestWorld();
		auto* PC = World->SpawnActor<APlayerController>();
		auto* Origin = World->SpawnActor<ACameraActor>(FVector(-540, 317, 126), FRotator(-13, 21, 0));
		auto* Hero = World->SpawnActor<ACameraActor>();
		if (!TestTrue(TEXT("Local camera and hero"), PC && Origin && Hero && PC->PlayerCameraManager)) { return false; }
		PC->SetAsLocalPlayerController();
		PC->SetViewTarget(Origin);
		FMinimalViewInfo Base;
		Origin->CalcCamera(0.f, Base);
		// Independent input from ADreamCourtFighter's loadout, not the profile being tested.
		const FTransform MeshRelative(FRotator(0, -90, 0), FVector(0, 0, -90));
		auto* Mesh = NewObject<UPoseableMeshComponent>(Hero, NAME_None, RF_Transient);
		Mesh->SetupAttachment(Hero->GetRootComponent());
		Mesh->SetRelativeTransform(MeshRelative);
		Mesh->RegisterComponent();
		TMap<FName, AActor*> Roles;
		Roles.Add(TEXT("Hero"), Hero);
		Roles.Add(TEXT("Self"), Hero);
		int32 Compared = 0;
		for (const FString& Set : { FString(TEXT("CourtBlade")), FString(TEXT("CourtLance")) })
		{
			const FString Entry = Plugin->GetBaseDir() / TEXT("Examples/Playground") / (Set + TEXT(".dsks"));
			FWorkspace Document;
			FDskPreviewProfile Profile;
			FString Revision, Error;
			if (!Document.Open(Entry, Error) || !Document.Valid() || !FDskPreviewProfile::Read(Entry, Profile, Revision, Error)
				|| Revision.IsEmpty())
			{
				AddError(Entry + TEXT(" requires the skill and its preview profile. ") + Error);
				return false;
			}
			UDreamSkillSet* Published = nullptr;
			TArray<Compiler::FIssue> Issues;
			if (!Compiler::PublishSet(Document.Set(), TEXT("/Game/CourtCameraParity"), false, Published, Issues))
			{
				for (const auto& Issue : Issues) { AddError(Issue.Diagnostic.Message); }
				return false;
			}
			TStrongObjectPtr<UDreamSkillSet> Assets(Published);
			for (bool bUltimate : { true, false })
			{
				const FName Slot = bUltimate ? TEXT("Ultimate") : TEXT("Execute");
				const FName State(*(Slot.ToString() + TEXT(".Cast")));
				const auto* Definition = Document.Set().Slots.Find(Slot);
				const auto* Action = Document.FindAction(State);
				if (!TestTrue(TEXT("Compiled stage and action"), Definition && Action && Assets->Stages.Contains(State))) { return false; }
				FDreamSkillRequest Request;
				Request.Slot = Slot;
				Request.Handle = { FGuid::NewGuid(), FGuid::NewGuid(), TEXT("Cast"), 1, 1 };
				Request.Definition = MakeShared<FDreamSkillDefinition>(*Definition);
				FDskCameraPreview Offline;
				Offline.Configure(Document, State);
				Offline.SetMeshToActor(Profile.MeshToActor);
				// Compare the live, same-world skill camera before optional per-scene grading.
				// Both sides receive the very same free POV for the handoff back to gameplay.
				auto PlaceHero = [Hero](int32 Ms)
				{
					Hero->SetActorLocationAndRotation(FVector(37 + Ms * .1, 115, 92), FRotator(0, 13 + Ms * .04, 0));
				};
				PlaceHero(0); // Begin installs the opening frame. Advance(0) is idempotent.
				FDreamSkillViewer Live;
				if (!Live.Begin(PC, EDreamSkillViewPolicy::Full, Request, Assets->Stages.FindRef(State), Hero, Roles, Error))
				{
					AddError(Set + TEXT(" ") + State.ToString() + TEXT(" takeover failed: ") + Error);
					return false;
				}
				const TArray<int32> Times = bUltimate
					? TArray<int32>{0, 120, 265, 429, 430, 560, 800, 1240, 1449, 1450, 1700, 1979, 1980, 2200, 2419, 2420, 2610, 2680, 2860, 2980, 3099}
					: TArray<int32>{0, 210, 399, 400, 630, 819, 820, 890, 1045, 1210, 1260, 1320, 1429};
				for (const int32 Ms : Times)
				{
					// A moving and turning actor exposes stale caches and mesh-space yaw offsets.
					PlaceHero(Ms);
					FMinimalViewInfo Expected, Actual;
					const FString Label = FString::Printf(TEXT("%s %s %d ms"), *Set, *State.ToString(), Ms);
					if (!TestTrue(Label + TEXT(" active"), Live.Advance(Request.Handle, Ms) && Live.CurrentPOV(Expected)
						&& Offline.Sample(Mesh, Ms, Base, Actual))) { return false; }
					TestTrue(Label + TEXT(" location"), Expected.Location.Equals(Actual.Location, .01));
					TestTrue(Label + TEXT(" rotation"), Expected.Rotation.Equals(Actual.Rotation, .001));
					TestTrue(Label + TEXT(" FOV"), FMath::IsNearlyEqual(Expected.FOV, Actual.FOV, .001f));
					++Compared;
				}
				TestTrue(TEXT("Recover restores the original view and releases input"),
					Live.Advance(Request.Handle, Action->View.RecoverMs) && !Live.IsPlaying()
					&& PC->GetViewTarget() == Origin && !PC->IsMoveInputIgnored() && !PC->IsLookInputIgnored());
			}
			TestFalse(TEXT("The source remains clean"), Document.Dirty());
		}
		AddInfo(FString::Printf(TEXT("%d same-world camera samples compared across both weapons and both actions"), Compared));
		return !HasAnyErrors();
	}
}
#endif
