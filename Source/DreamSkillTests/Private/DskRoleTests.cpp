// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillRoles.h"
#include "DreamSkillExecution.h"
#include "Curves/CurveFloat.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/SpringArmComponent.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::RoleBindings
{
	using FRole = FDreamSkillRoleDeclaration;
	using EKind = EDreamSkillRoleKind;
	using ETiming = EDreamSkillRoleTiming;
	using ELoss = EDreamSkillRoleLoss;
	using FValues = TArray<FDreamSkillRoleValue>;

	static FDreamSkillActionHandle NewHandle()
	{
		return {FGuid::NewGuid(), FGuid::NewGuid(), TEXT("Open"), 1, 1};
	}

	static FRole Declare(FName Name, EKind Kind, ETiming Timing = ETiming::Cast)
	{
		FRole Role;
		Role.Name = Name;
		Role.Source = TEXT("Project");
		Role.SourceFile = TEXT("Gate.dsk");
		Role.SourceLine = 12;
		Role.SourceColumn = 5;
		Role.Kind = Kind;
		Role.Timing = Timing;
		if (Kind == EKind::Socket) { Role.Socket = USpringArmComponent::SocketName; }
		if (Kind == EKind::Temporary) { Role.Access = EDreamSkillRoleAccess::Write; }
		if (Kind == EKind::Collection) { Role.MinCount = 0; Role.MaxCount = 4; }
		return Role;
	}

	static FDreamSkillRoleValue& Add(FValues& Out, uint64 Id, UObject* Object)
	{
		auto& Value = Out.AddDefaulted_GetRef();
		Value.Id = Id;
		Value.Object = Object;
		return Value;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoleTypes, "DreamSkill.Core.Roles.Types",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FRoleTypes::RunTest(const FString& Parameters)
	{
		const auto H = NewHandle();
		FString Error;
		auto* Host = NewObject<AActor>();
		auto* Arm = NewObject<USpringArmComponent>(Host);
		auto* Asset = NewObject<UCurveFloat>(CreatePackage(*(TEXT("/Game/RoleFixture_") + FGuid::NewGuid().ToString(EGuidFormats::Digits))),
			TEXT("Profile"), RF_Public);
		FValues Read;
		FDreamSkillRoleBindings Scope;
		auto Provider = [&](const FDreamSkillActionHandle&, const FRole& Role, FValues& Out, FString&)
		{
			switch (Role.Kind)
			{
			case EKind::Asset: Add(Out, 1, Asset); break;
			case EKind::Component:
			case EKind::Socket: Add(Out, 2, Arm); break;
			case EKind::WorldPoint: Add(Out, 3, nullptr).World.SetLocation(FVector(5, 6, 7)); break;
			default: Add(Out, 4, Host); break;
			}
			return true;
		};
		TArray<FRole> Roles = {Declare(TEXT("Switch"), EKind::Object), Declare(TEXT("Hinge"), EKind::Component),
			Declare(TEXT("Profile"), EKind::Asset), Declare(TEXT("Grip"), EKind::Socket), Declare(TEXT("Aim"), EKind::WorldPoint)};
		Roles[0].Source = TEXT("Self");
		if (!Scope.Begin(Host, H, Roles, Provider, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("Worldless actor, component and asset"), Scope.Contains(H, TEXT("Switch"), 4, 1)
			&& Scope.Contains(H, TEXT("Hinge"), 2, 1) && Scope.Contains(H, TEXT("Profile"), 1, 1));
		TestTrue(TEXT("Socket on a non-skeletal component"), Scope.Read(H, TEXT("Grip"), Read)
			&& Read.Num() == 1 && Read[0].World.Equals(Arm->GetSocketTransform(USpringArmComponent::SocketName)));
		TestTrue(TEXT("Position without object"), Scope.Read(H, TEXT("Aim"), Read) && Read.Num() == 1
			&& !Read[0].Object.IsValid() && Read[0].World.GetLocation().Equals(FVector(5, 6, 7)));
		Scope.End(H);
		Roles[3].Socket = TEXT("MissingSocket");
		TestTrue(TEXT("Missing socket with location"), !Scope.Begin(Host, H, Roles, Provider, Error)
			&& Error.Contains(TEXT("Gate.dsk:12:5")) && Error.Contains(TEXT("Grip")));
		for (auto Kind : {EKind::Object, EKind::Component, EKind::Asset, EKind::Socket, EKind::WorldPoint, EKind::Collection, EKind::Temporary})
		{
			auto Role = Declare(TEXT("Bad"), Kind);
			if (Kind == EKind::Collection) { Role.MinCount = 5; }
			else if (Kind == EKind::Temporary) { Role.Timing = ETiming::Hit; }
			else if (Kind == EKind::Object || Kind == EKind::Component) { Role.MaxCount = 2; }
			else { Role.Access = EDreamSkillRoleAccess::Write; }
			TestTrue(TEXT("Typed role rejected at declaration"), !Role.Validate(Error) && Error.Contains(TEXT("Bad")));
		}
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoleSnapshot, "DreamSkill.Core.Roles.AuthoritySnapshot",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FRoleSnapshot::RunTest(const FString& Parameters)
	{
		FTestWorldWrapper Fixture;
		if (!Fixture.CreateTestWorld(EWorldType::Game)) { return false; }
		auto* World = Fixture.GetTestWorld();
		auto* Host = World->SpawnActor<AActor>();
		auto* First = World->SpawnActor<AActor>();
		auto* Second = World->SpawnActor<AActor>();
		const auto H = NewHandle();
		FString Error;
		FValues Read;
		int32 Calls = 0;
		TArray<FRole> Roles = {Declare(TEXT("AtRelease"), EKind::Collection, ETiming::Release),
			Declare(TEXT("AtHit"), EKind::Collection, ETiming::Hit)};
		for (auto& Role : Roles) { Role.Loss = ELoss::Continue; }
		auto Provider = [&](const FDreamSkillActionHandle&, const FRole&, FValues& Out, FString&)
		{
			++Calls;
			if (Calls == 1) { Add(Out, 9, Second); Add(Out, 4, First); Add(Out, 9, Second); }
			if (Calls == 2) { Add(Out, 4, First); }
			return true;
		};
		FDreamSkillRoleBindings Scope;
		Host->SwapRoles();
		TestTrue(TEXT("Non-authority cannot install candidates"), !Scope.Begin(Host, H, Roles, Provider, Error) && Calls == 0);
		Host->SwapRoles();
		if (!Scope.Begin(Host, H, Roles, Provider, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("Release queried just once"), Calls == 0 && Scope.Resolve(H, ETiming::Release, Error)
			&& Scope.Resolve(H, ETiming::Release, Error) && Calls == 1);
		TestTrue(TEXT("Sorted, deduplicated"), Scope.Read(H, TEXT("AtRelease"), Read) && Read.Num() == 2 && Read[0].Id == 4 && Read[1].Id == 9);
		Add(Read, 100, Host);
		TestFalse(TEXT("Editing returned copy cannot extend authority"), Scope.Contains(H, TEXT("AtRelease"), 100, 1));
		TestTrue(TEXT("Re-query on each hit"), Scope.Resolve(H, ETiming::Hit, Error) && Scope.Contains(H, TEXT("AtHit"), 4, 1)
			&& !Scope.Contains(H, TEXT("AtHit"), 9, 1) && Scope.Resolve(H, ETiming::Hit, Error)
			&& Scope.Read(H, TEXT("AtHit"), Read) && Read.IsEmpty() && Calls == 3);
		Second->Destroy();
		TestTrue(TEXT("Lost member pruned without another query"), Scope.Refresh(H, Error) && Calls == 3
			&& Scope.Contains(H, TEXT("AtRelease"), 4, 1) && !Scope.Contains(H, TEXT("AtRelease"), 9, 1));
		auto Stale = H;
		++Stale.Generation;
		TestTrue(TEXT("Foreign generation cannot query or end"), !Scope.Resolve(Stale, ETiming::Hit, Error)
			&& !Scope.End(Stale) && Calls == 3 && Scope.End(H));
		auto* Next = World->SpawnActor<AActor>();
		auto* Candidate = First;
		uint32 Generation = 1;
		auto Dynamic = [&](const FDreamSkillActionHandle&, const FRole&, FValues& Out, FString&)
		{
			Add(Out, 4, Candidate).Generation = Generation;
			return true;
		};
		Roles.SetNum(1);
		Roles[0].Timing = ETiming::Continuous;
		const FName Name = Roles[0].Name;
		TestTrue(TEXT("Initial continuous query"), Scope.Begin(Host, H, Roles, Dynamic, Error)
			&& Scope.Resolve(H, ETiming::Continuous, Error) && Scope.Contains(H, Name, 4, 1));
		Candidate = Next;
		Generation = 2;
		TestTrue(TEXT("New generation replaces the old participant"), Scope.Resolve(H, ETiming::Continuous, Error)
			&& !Scope.Contains(H, Name, 4, 1) && Scope.Contains(H, Name, 4, 2));
		Generation = 1;
		TestTrue(TEXT("An older identity cannot return"), !Scope.Resolve(H, ETiming::Continuous, Error)
			&& !Scope.Read(H, Name, Read) && Error.Contains(Name.ToString()));
		Roles[0] = Declare(TEXT("Caster"), EKind::Object);
		Roles[0].Source = TEXT("Self");
		TestFalse(TEXT("Provider cannot replace the initiating actor"), Scope.Begin(Host, H, Roles, Dynamic, Error));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoleLifetime, "DreamSkill.Core.Roles.Lifetime",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FRoleLifetime::RunTest(const FString& Parameters)
	{
		auto* Host = NewObject<AActor>();
		const auto H = NewHandle();
		FString Error;
		int32 Released = 0;
		auto* Guest = NewObject<AActor>();
		bool bOwn = false;
		auto Provider = [&](const FDreamSkillActionHandle& Handle, const FRole& Role, FValues& Out, FString&)
		{
			if (Role.Name == TEXT("Absent")) { return true; }
			auto& Value = Add(Out, 7, Guest);
			if (bOwn) { return Value.Own(Handle, [&](UObject& Object) { if (&Object == Guest) { ++Released; } }); }
			return true;
		};
		TArray<FRole> Roles = {Declare(TEXT("Clone"), EKind::Temporary)};
		FDreamSkillRoleBindings Scope;
		TestTrue(TEXT("No cleanup authority over borrowed objects"), !Scope.Begin(Host, H, Roles, Provider, Error) && Released == 0);
		bOwn = true;
		Roles.Add(Declare(TEXT("Absent"), EKind::Object));
		TestTrue(TEXT("Partial binding unwound"), !Scope.Begin(Host, H, Roles, Provider, Error) && Released == 1);
		Roles.SetNum(1);
		TestTrue(TEXT("Only the current generation transfers ownership"), Scope.Begin(Host, H, Roles, Provider, Error)
			&& !Scope.Transfer(H, TEXT("Clone"), 7, 2) && Scope.Transfer(H, TEXT("Clone"), 7, 1) && Scope.End(H) && Released == 1);
		TestTrue(TEXT("Owned temporary released once"), Scope.Begin(Host, H, Roles, Provider, Error)
			&& Scope.End(H) && !Scope.End(H) && Released == 2);
		bOwn = false;
		for (auto Loss : {ELoss::Release, ELoss::Abort})
		{
			Guest = NewObject<AActor>();
			Roles[0] = Declare(TEXT("Partner"), EKind::Object);
			Roles[0].Loss = Loss;
			if (!Scope.Begin(Host, H, Roles, Provider, Error)) { AddError(Error); return false; }
			Guest->MarkAsGarbage();
			TestFalse(TEXT("Invalid weak handle immediately unreadable"), Scope.Contains(H, TEXT("Partner"), 7, 1));
			TestEqual(TEXT("Loss policy controls remaining scope"), Scope.Refresh(H, Error), Loss == ELoss::Release);
			TestEqual(TEXT("Abort already ended scope"), Scope.End(H), Loss == ELoss::Release);
		}
		return !HasAnyErrors();
	}
}
#endif
