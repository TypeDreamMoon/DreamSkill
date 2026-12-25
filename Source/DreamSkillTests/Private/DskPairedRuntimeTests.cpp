// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillPairParticipant.h"
#include "DskTestExamples.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillComponent.h"
#include "DreamSkillMinimalBackend.h"
#include "DskPublish.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Camera/CameraActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Tests/AutomationCommon.h"
#include "Components/SkeletalMeshComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimMontage.h"
#include "Engine/SkeletalMesh.h"

namespace UE::DreamSkill::Tests::Pairs
{
	using FFrame = FDreamSkillPairFrame;
	using FEndpoint = UDreamSkillPairParticipant;
	struct FScene
	{
		FTestWorldWrapper World;
		UDreamSkillSet* Set = nullptr;
		TSharedPtr<FDreamSkillLeaseTable> Table = MakeShared<FDreamSkillLeaseTable>();
		FEndpoint *Hero = nullptr, *Other = nullptr, *Partner = nullptr;
		UDreamSkillComponent *A = nullptr, *B = nullptr;
		int32 Health = 100, Guard = 60, Phases = 0, DamageEvents = 0, Rescues = 0;
		int32 Locks = 0, Restores = 0, Commits = 0;
		bool bEligible = true, bDown = true;
		FName TargetClass = TEXT("Normal");
		TArray<FName> Marks;
		FFrame Contact;

		~FScene()
		{
			if (IsValid(A)) { A->Unequip(); }
			if (IsValid(B)) { B->Unequip(); }
		}

		FEndpoint* Actor(double X, double Y, double Angle)
		{
			auto* Body = World.GetTestWorld()->SpawnActor<ACharacter>(FVector(X, Y, 200), FRotator(0, Angle, 0));
			if (!Body) { return nullptr; }
			Body->GetCapsuleComponent()->SetCapsuleSize(30.f, 88.f);
			Body->GetCharacterMovement()->SetMovementMode(MOVE_Flying);
			auto* End = NewObject<FEndpoint>(Body);
			End->RegisterComponent();
			End->OnControl.AddLambda([this](const FFrame&, bool bLock) { if (bLock) { ++Locks; } else { ++Restores; } });
			return End;
		}

		UDreamSkillComponent* Equip(FEndpoint* End, FAutomationTestBase& Test)
		{
			auto* Host = NewObject<UDreamSkillComponent>(End->GetOwner());
			Host->RegisterComponent();
			Host->bAutoAdvance = false;
			FString Error;
			if (!Host->Equip(Set, NewObject<UDreamSkillMinimalBackend>(Host), Error)) { Test.AddError(Error); return nullptr; }
			if (!Host->BindRoles([this](const FDreamSkillActionHandle&, const FDreamSkillRoleDeclaration& R,
				TArray<FDreamSkillRoleValue>& Out, FString&)
			{
				if (R.Source != TEXT("Target") || !IsValid(Partner)) { return false; }
				auto& Value = Out.AddDefaulted_GetRef();
				Value.Id = 2;
				Value.Object = Partner->GetOwner();
				return true;
			}, Table)) { return nullptr; }
			return Host;
		}

		bool Open(FAutomationTestBase& Test)
		{
			Compiler::FCompiledSet Compiled;
			TArray<Compiler::FIssue> Issues;
			if (!Compiler::CompileSet(UE::DreamSkill::Tests::ExampleRoot() / TEXT("Paired/Paired.dsks"), Compiled, Issues) ||
				!Compiler::PublishSet(Compiled, TEXT("/Game/PairRuntimeProbe"), false, Set, Issues))
			{
				Test.AddError(Issues.Num() ? Issues[0].Diagnostic.Message : TEXT("Paired examples failed publication"));
				return false;
			}
			if (!World.CreateTestWorld(EWorldType::Game) || !World.BeginPlayInTestWorld()) { World.ForwardErrorMessages(&Test); return false; }
			Hero = Actor(0, 0, 15);
			Partner = Actor(170, 0, 180);
			Other = Actor(170, 160, -90);
			if (!Hero || !Partner || !Other) { Test.AddError(TEXT("Could not create three characters")); return false; }
			A = Equip(Hero, Test);
			B = Equip(Other, Test);
			if (!A || !B) { return false; }
			// Example project policy. No skill, target class or damage branch lives in the transport.
			Partner->CanJoin = [this](const FFrame&) { return bEligible; };
			Partner->Effects.FindOrAdd(TEXT("Execution")).Apply = [this](const FFrame&) -> FName
			{
				++Commits;
				if (TargetClass == TEXT("Boss")) { ++Phases; return TEXT("Phase"); }
				if (TargetClass == TEXT("Elite")) { Guard = 0; return TEXT("Stagger"); }
				Health = 0;
				++DamageEvents;
				return TEXT("Defeated");
			};
			Partner->Effects.FindOrAdd(TEXT("Capture")).Apply = [this](const FFrame&) -> FName
			{
				++Commits;
				++DamageEvents;
				Health = FMath::Max(1, Health - 40);
				return TEXT("Captured");
			};
			auto& Rescue = Partner->Effects.FindOrAdd(TEXT("Rescue"));
			Rescue.Eligible = [this](const FFrame&) { return bDown; };
			Rescue.Apply = [this](const FFrame&) -> FName
			{
				++Commits;
				bDown = false;
				++Rescues;
				return TEXT("Standing");
			};
			Hero->OnSample.AddLambda([this](const FFrame& Frame)
			{
				if (!Frame.Marker.IsNone()) { Marks.Add(Frame.Marker); }
				if (Frame.Marker == TEXT("Contact")) { Contact = Frame; }
			});
			return true;
		}

		bool Restored() const
		{
			auto Free = [](FEndpoint* P)
			{
				return !IsValid(P) || !IsValid(P->GetOwner()) || (!P->IsPaired() &&
					CastChecked<ACharacter>(P->GetOwner())->GetCharacterMovement()->MovementMode == MOVE_Flying);
			};
			return Table->Num() == 0 && Free(Hero) && Free(Other) && Free(Partner);
		}

		bool Request(FAutomationTestBase& Test, FName Skill)
		{
			auto Reply = A->Request(Skill);
			if (Reply.Committed()) { return true; }
			Test.AddError(Skill.ToString() + TEXT(" rejected: ") + Reply.Reason.ToString());
			return false;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMoon, "DreamSkill.Runtime.Pairs.MoonExecution",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMoon::RunTest(const FString&)
	{
		for (const auto& Type : { TEXT("Normal"), TEXT("Elite"), TEXT("Boss") })
		{
			FScene S;
			if (!S.Open(*this)) { return false; }
			S.TargetClass = Type;
			S.Hero->Clips.FindOrAdd(TEXT("MoonStrike.Front")).SyncMs = { 150, 310, 620, 1200 };
			S.Partner->Clips.FindOrAdd(TEXT("MoonStagger")).SyncMs = { 190, 490, 700, 1600 };
			if (!S.Request(*this, TEXT("Moon"))) { return false; }
			const auto H = S.A->Current();
			TestTrue(TEXT("Both actors reserved before moving"), S.Table->Num() == 2 && S.Locks == 2 &&
				S.Hero->IsPaired() && S.Partner->IsPaired() && S.A->SessionSnapshot().PairVariant == TEXT("Front"));
			TestTrue(TEXT("Unequal source times share one contact without damage"), S.A->AdvanceTo(H, 450) &&
				S.Contact.TimeMs == 450 && S.Contact.InitiatorMs == 310 && S.Contact.ReceiverMs == 490 &&
				S.Commits == 0 && S.Health == 100 && S.A->AdvanceTo(H, 799) && S.Commits == 0);
			const bool bBoss = S.TargetClass == TEXT("Boss"), bElite = S.TargetClass == TEXT("Elite");
			TestTrue(TEXT("The receiver chooses exactly one outcome"), S.A->AdvanceTo(H, 800) && S.Commits == 1 &&
				S.Health == (bBoss || bElite ? 100 : 0) && S.Guard == (bElite ? 0 : 60) && S.Phases == int32(bBoss) &&
				S.A->SessionSnapshot().PairOutcome == (bBoss ? TEXT("Phase") : bElite ? TEXT("Stagger") : TEXT("Defeated")));
			TestTrue(TEXT("Protected recovery until the release marker"), !S.Partner->Interrupt(H) &&
				S.A->AdvanceTo(H, 1499) && S.Table->Num() == 2 && S.A->AdvanceTo(H, 1500));
			TArray<FDreamSkillRoleValue> Values;
			TestTrue(TEXT("Release both writers before the action tail"), S.Restored() && S.Restores == 2 &&
				S.A->IsActiveSkill() && !S.A->ReadRole(H, TEXT("Partner"), Values) && S.A->AdvanceTo(H, 1800) &&
				S.A->Stop(H, false) && S.Restores == 2 && S.Commits == 1);
			AddInfo(FString::Printf(TEXT("Moon %s: contact 450 ms, commit 800 ms, release 1500 ms; HP %d guard %d phase %d"),
				Type, S.Health, S.Guard, S.Phases));
		}
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChase, "DreamSkill.Runtime.Pairs.NonlethalChase",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FChase::RunTest(const FString&)
	{
		FScene S;
		if (!S.Open(*this)) { return false; }
		S.Health = 15;
		if (!S.Request(*this, TEXT("Chase"))) { return false; }
		const auto H = S.A->Current();
		auto Position = [&] { return S.Partner->GetOwner()->GetActorLocation().X; };
		TestTrue(TEXT("Catch then pull 30 cm before payment"), S.A->AdvanceTo(H, 360) && FMath::IsNearlyEqual(Position(), 170., .1) &&
			S.A->AdvanceTo(H, 500) && FMath::IsNearlyEqual(Position(), 140., .1) && S.Commits == 0);
		TestTrue(TEXT("Victim escapes before commit"), S.Partner->Interrupt(H) && S.Health == 15 && S.Restored() && S.A->Recover());
		S.Marks.Reset();
		const double From = Position();
		if (!S.Request(*this, TEXT("Chase"))) { return false; }
		const auto Next = S.A->Current();
		TestTrue(TEXT("Stale escape cannot cancel the second attempt"), !S.Partner->Interrupt(H) && S.Partner->TicketForPair() == Next);
		TestTrue(TEXT("Single long frame pulls exactly 60 cm and leaves one HP"), S.A->AdvanceTo(Next, 1250) &&
			FMath::IsNearlyEqual(Position(), From - 60., .1) && S.Health == 1 && S.DamageEvents == 1 && S.Restored());
		const TArray<FName> Order = {TEXT("Start"), TEXT("Align"), TEXT("Contact"), TEXT("Commit"), TEXT("Release")};
		TestTrue(TEXT("Long frame visits every marker once"), S.Marks == Order && S.A->Stop(Next, false));
		AddInfo(FString::Printf(TEXT("Capture: travel %.2f cm, HP %d, hits %d"), From - Position(), S.Health, S.DamageEvents));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRescue, "DreamSkill.Runtime.Pairs.PartnerRescue",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FRescue::RunTest(const FString&)
	{
		FScene S;
		if (!S.Open(*this)) { return false; }
		for (auto* Who : { S.Hero, S.Partner })
		{
			if (!S.Request(*this, TEXT("Rescue"))) { return false; }
			const auto H = S.A->Current();
			TestTrue(TEXT("Either participant may leave before the lift"), S.A->AdvanceTo(H, 899) &&
				Who->Interrupt(H) && S.bDown && S.Commits == 0 && S.Restored() && S.A->Recover());
		}
		if (!S.Request(*this, TEXT("Rescue"))) { return false; }
		const auto H = S.A->Current();
		TestTrue(TEXT("Rescue completes without any damage"), S.A->AdvanceTo(H, 900) && S.Rescues == 1 && !S.bDown &&
			S.Health == 100 && S.DamageEvents == 0 && S.Phases == 0 && S.A->SessionSnapshot().PairOutcome == TEXT("Standing"));
		TestTrue(TEXT("Leaving recovery preserves the rescue"), S.Partner->Interrupt(H) && S.Restored() && S.A->Recover() &&
			!S.A->Request(TEXT("Rescue")).Committed() && S.Rescues == 1 && S.Restores == 6);
		AddInfo(FString::Printf(TEXT("Rescue: lifts %d, damage %d, restored %d/%d"), S.Rescues, S.DamageEvents, S.Restores, S.Locks));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FContention, "DreamSkill.Runtime.Pairs.ContentionAndLoss",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FContention::RunTest(const FString&)
	{
		FScene S;
		if (!S.Open(*this)) { return false; }
		S.bEligible = false;
		TestTrue(TEXT("No consent, no movement or resource claim"), !S.A->Request(TEXT("Moon")).Committed() &&
			S.Hero->GetOwner()->GetActorLocation().Equals(FVector(0,0,200)) && S.Restored() && S.Locks == 0);
		S.bEligible = true;
		S.Partner->bRequireAnimation = true;
		TestTrue(TEXT("Missing required clips reject before claiming either actor"), !S.A->Request(TEXT("Moon")).Committed() && S.Restored());
		S.Partner->bRequireAnimation = false;
		if (!S.Request(*this, TEXT("Moon"))) { return false; }
		auto H = S.A->Current();
		TestTrue(TEXT("Competitor cannot join an occupied target"), !S.B->Request(TEXT("Rescue")).Committed() &&
			!S.Other->IsPaired() && S.Table->Num() == 2);
		S.bEligible = false;
		TestTrue(TEXT("Lost eligibility on commit aborts both before damage"), !S.A->AdvanceTo(H, 850) &&
			!S.A->IsActiveSkill() && S.Commits == 0 && S.Restored() && S.A->Recover());
		S.bEligible = true;
		if (!TestTrue(TEXT("Other may now claim target"), S.B->Request(TEXT("Moon")).Committed())) { return false; }
		H = S.B->Current();
		TestTrue(TEXT("Force disconnect during protected recovery"), S.B->AdvanceTo(H, 810) && S.Commits == 1 &&
			!S.Partner->Interrupt(H) && S.Other->Disconnect(H) && S.Restored() && !S.B->IsActiveSkill());
		if (!S.Request(*this, TEXT("Rescue"))) { return false; }
		S.Partner->GetOwner()->Destroy();
		TestTrue(TEXT("Actor EndPlay releases the survivor immediately"), !S.A->IsActiveSkill() && !S.Hero->IsPaired() &&
			!S.Table->Num() && S.Rescues == 0);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInterrupted, "DreamSkill.Runtime.Pairs.InterruptFromContact",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FInterrupted::RunTest(const FString&)
	{
		FScene S;
		if (!S.Open(*this)) { return false; }
		bool bRequested = false;
		S.Partner->OnSample.AddLambda([&](const FFrame& Sample)
		{
			if (Sample.Marker == TEXT("Contact")) { bRequested = S.Partner->Interrupt(Sample.Handle); }
		});
		if (!S.Request(*this, TEXT("Moon"))) { return false; }
		TestTrue(TEXT("A nested contact interruption excludes the commit in the same frame"),
			!S.A->AdvanceTo(S.A->Current(), 1800) && bRequested && S.Commits == 0 && S.Restored() && S.Restores == 2);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalView, "DreamSkill.Runtime.Pairs.LocalCamera",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FLocalView::RunTest(const FString&)
	{
		FScene S;
		if (!S.Open(*this)) { return false; }
		UWorld* World = S.World.GetTestWorld();
		auto* Player = World->SpawnActor<APlayerController>();
		auto* Camera = World->SpawnActor<ACameraActor>();
		auto* Other = World->SpawnActor<ACameraActor>();
		auto* Hero = CastChecked<ACharacter>(S.Hero->GetOwner());
		if (!TestTrue(TEXT("Local player and shots"), Player && Camera && Other)) { return false; }
		// A directly spawned controller has no LocalPlayer, unlike a normal standalone login.
		Player->SetAsLocalPlayerController();
		Player->Possess(Hero);
		Hero->GetCharacterMovement()->SetMovementMode(MOVE_Flying);
		Player->SetViewTarget(Hero);
		S.Hero->LocalShots.Add(TEXT("Execution"), Camera);
		for (bool bReplace : {false, true})
		{
			Hero->GetCharacterMovement()->Velocity = FVector(500,0,0);
			if (!S.Request(*this, TEXT("Moon"))) { return false; }
			auto H = S.A->Current();
			TestTrue(TEXT("Local participant owns camera"), Player->GetViewTarget() == Camera);
			TestTrue(TEXT("Input locked"), Player->IsMoveInputIgnored());
			TestTrue(TEXT("Braked on entry"), Hero->GetVelocity().IsNearlyZero());
			TestTrue(TEXT("Arrives at contact"), S.A->AdvanceTo(H, 450));
			if (bReplace) { Player->SetViewTarget(Other); }
			TestTrue(TEXT("Interrupted close only restores its own shot"), S.Hero->Interrupt(H) &&
				Player->GetViewTarget() == (bReplace ? static_cast<AActor*>(Other) : static_cast<AActor*>(Hero)) &&
				!Player->IsMoveInputIgnored() && S.Restored() && S.A->Recover());
		}
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSync, "DreamSkill.Runtime.Pairs.MontageSync",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FPoseSync::RunTest(const FString&)
	{
		const FString Root = TEXT("/Game/Characters/");
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;
		if (!FPackageName::MountPointExists(Root) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters")))
		{
			const auto Path = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/"));
			if (!FPaths::DirectoryExists(Path)) { AddError(TEXT("Mannequin template content required")); return false; }
			Mount = FPackageName::RegisterMountPoint(Root, Path);
		}
		ON_SCOPE_EXIT { if (Mount.IsValid()) { FPackageName::UnRegisterMountPoint(Mount); } };
		FScene S;
		if (!S.Open(*this)) { return false; }
		auto* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
		auto* Attack = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_Attack_01.MM_Attack_01"));
		auto* Guard = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle"));
		if (!TestTrue(TEXT("Template assets available"), Mesh && Attack && Guard)) { return false; }
		auto Bind = [&](FEndpoint* End, FName Key, UAnimSequence* Asset)
		{
			auto* Body = CastChecked<ACharacter>(End->GetOwner())->GetMesh();
			Body->SetSkeletalMesh(Mesh);
			Body->SetAnimInstanceClass(UAnimInstance::StaticClass());
			End->bRequireAnimation = true;
			auto& Clip = End->Clips.FindOrAdd(Key);
			Clip.Animation = Asset;
			Clip.SyncMs = {50, End == S.Hero ? 100 : 120, 180, 220};
			return Body->GetAnimInstance();
		};
		auto* Lead = Bind(S.Hero, TEXT("MoonStrike"), Attack);
		auto* Follow = Bind(S.Partner, TEXT("MoonStagger"), Guard);
		if (!Lead || !Follow || !S.Request(*this, TEXT("Moon"))) { return false; }
		const auto H = S.A->Current();
		TestTrue(TEXT("Two independent montage instances at the contact poses"), S.A->AdvanceTo(H, 450) &&
			Lead->GetCurrentActiveMontage() && Follow->GetCurrentActiveMontage() &&
			FMath::IsNearlyEqual(Lead->Montage_GetPosition(Lead->GetCurrentActiveMontage()), .10f, .001f) &&
			FMath::IsNearlyEqual(Follow->Montage_GetPosition(Follow->GetCurrentActiveMontage()), .12f, .001f));
		TestTrue(TEXT("Interruption stops both owned instances"), S.Hero->Interrupt(H) &&
			!Lead->GetCurrentActiveMontage() && !Follow->GetCurrentActiveMontage() && S.Restored());
		return !HasAnyErrors();
	}
}
#endif
