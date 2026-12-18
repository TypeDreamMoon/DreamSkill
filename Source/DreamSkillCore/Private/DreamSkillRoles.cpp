// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillRoles.h"
#include "DreamSkillExecution.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/Package.h"

namespace UE::DreamSkill::Roles
{
	using EKind = EDreamSkillRoleKind;
	using ETiming = EDreamSkillRoleTiming;
	using ELoss = EDreamSkillRoleLoss;

	static bool ValidHandle(const FDreamSkillActionHandle& H)
	{
		return H.Owner.IsValid() && H.ExecutionId.IsValid() && H.Generation && !H.ActionId.IsNone() && H.Version > 0;
	}

	static bool Authoritative(const AActor* Actor)
	{
		if (!IsValid(Actor) || Actor->IsTemplate() || Actor->IsActorBeingDestroyed() || !Actor->HasAuthority()) { return false; }
		// A locally spawned actor can have ROLE_Authority even in a client world.
		if (const UWorld* World = Actor->GetWorld())
		{
			return !World->bIsTearingDown && World->GetNetMode() != NM_Client;
		}
		// A standalone host can use a transient actor without a level. Never use this as a
		// fallback for a network client or a level actor whose world went away.
		if (Actor->GetOuter() != GetTransientPackage()) { return false; }
		if (GEngine)
		{
			for (const auto& Context : GEngine->GetWorldContexts())
			{
				if (Context.World() && Context.World()->GetNetMode() == NM_Client) { return false; }
			}
		}
		return true;
	}

	static bool Live(const AActor& Host, const FDreamSkillRoleDeclaration& Role, const FDreamSkillRoleValue& Value)
	{
		if (!Value.Id || !Value.Generation) { return false; }
		if (Role.Kind == EKind::WorldPoint) { return Value.Object.IsExplicitlyNull() && Value.World.IsValid(); }
		UObject* Object = Value.Object.Get();
		if (!Object || Object->IsTemplate()) { return false; }
		// An external level actor can report IsAsset() for editor save dialogs.
		if (Role.Kind == EKind::Asset) { return !Object->IsA<AActor>() && !Object->IsA<UActorComponent>() && Object->IsAsset(); }
		if (Object->GetWorld() != Host.GetWorld()) { return false; }
		const auto* Component = Cast<UActorComponent>(Object);
		if (Component && Component->IsBeingDestroyed()) { return false; }
		const auto* Actor = Component ? Component->GetOwner() : Cast<AActor>(Object);
		if (Actor && (!IsValid(Actor) || Actor->IsActorBeingDestroyed())) { return false; }
		if (Role.Source == TEXT("Self") && Actor != &Host) { return false; }
		switch (Role.Kind)
		{
		case EKind::Object:
		case EKind::Collection: return Actor && !Component;
		case EKind::Component: return Component != nullptr;
		case EKind::Socket:
			if (const auto* Scene = Cast<USceneComponent>(Component))
			{
				// Some components (e.g. a spring arm) publish sockets through QuerySupportedSockets.
				return Scene->DoesSocketExist(Role.Socket) || Scene->GetAllSocketNames().Contains(Role.Socket);
			}
			return false;
		case EKind::Temporary: return Object != &Host && (Component || Actor);
		default: return false;
		}
	}

	static bool Capture(const AActor& Host, const FDreamSkillRoleDeclaration& Role, FDreamSkillRoleValue& Value)
	{
		if (!Live(Host, Role, Value)) { return false; }
		if (Role.Kind != EKind::WorldPoint)
		{
			Value.World = FTransform::Identity;
			if (const auto* Scene = Cast<USceneComponent>(Value.Object.Get()))
			{
				Value.World = Role.Kind == EKind::Socket ? Scene->GetSocketTransform(Role.Socket, RTS_World) : Scene->GetComponentTransform();
			}
			else if (const auto* Actor = Cast<AActor>(Value.Object.Get())) { Value.World = Actor->GetActorTransform(); }
		}
		return Value.World.IsValid();
	}
}

FString FDreamSkillRoleDeclaration::Diagnostic(const FString& Reason) const
{
	return FString::Printf(TEXT("%s:%d:%d Role '%s': %s"), SourceFile.IsEmpty() ? TEXT("<runtime>") : *SourceFile,
		SourceLine, SourceColumn, *Name.ToString(), *Reason);
}

bool FDreamSkillRoleDeclaration::Validate(FString& Error) const
{
	using namespace UE::DreamSkill::Roles;
	Error.Reset();
	auto Fail = [&](const TCHAR* Reason) { Error = Diagnostic(Reason); return false; };
	if (Name.IsNone() || Source.IsNone()) { return Fail(TEXT("A role name and a provider source are required.")); }
	if (Kind > EKind::Temporary || Timing > ETiming::Continuous || Loss > ELoss::Continue ||
		Access > EDreamSkillRoleAccess::Write || Scope > EDreamSkillRoleScope::Everyone)
	{
		return Fail(TEXT("Invalid role kind, timing, loss, access or scope."));
	}
	if (MinCount < 0 || MaxCount < 1 || MinCount > MaxCount || MaxCount > 1024 || (Kind != EKind::Collection && MaxCount != 1))
	{
		return Fail(TEXT("Expected 0 <= Min <= Max, Max in 1..1024 and Max = 1 for single roles."));
	}
	if ((Kind == EKind::Socket) == Socket.IsNone()) { return Fail(TEXT("Only a socket role requires a socket name.")); }
	if ((Kind == EKind::Asset || Kind == EKind::Socket || Kind == EKind::WorldPoint) && Access != EDreamSkillRoleAccess::Read)
	{
		return Fail(TEXT("Assets, sockets and world points are read-only."));
	}
	if (Kind == EKind::Temporary && (Access != EDreamSkillRoleAccess::Write || (Timing != ETiming::Cast && Timing != ETiming::Release)))
	{
		return Fail(TEXT("A temporary requires write access and Cast or Release timing."));
	}
	return true;
}

struct FDreamSkillRoleValue::FOwnership
{
	FDreamSkillActionHandle CreatedFor;
	TWeakObjectPtr<UObject> Created;
	TFunction<void(UObject&)> Release;
	FName ClaimedBy;
	uint64 Id = 0;
	uint32 Generation = 0;
};

bool FDreamSkillRoleValue::Own(const FDreamSkillActionHandle& Handle, TFunction<void(UObject&)> Release)
{
	if (Ownership || !Object.IsValid() || Object->IsTemplate() || !Release || !Id || !Generation ||
		(!Object->IsA<AActor>() && !Object->IsA<UActorComponent>()) || !UE::DreamSkill::Roles::ValidHandle(Handle)) { return false; }
	Ownership = MakeShared<FOwnership>();
	Ownership->CreatedFor = Handle;
	Ownership->Created = Object;
	Ownership->Id = Id;
	Ownership->Generation = Generation;
	Ownership->Release = MoveTemp(Release);
	return true;
}

struct FDreamSkillRoleBindings::FState
{
	struct FIdentity
	{
		uint32 Generation;
		TWeakObjectPtr<UObject> Object;
	};
	struct FSlot
	{
		FDreamSkillRoleDeclaration Role;
		TArray<FDreamSkillRoleValue> Values;
		TMap<uint64, FIdentity> Known;
		bool bCaptured = false, bReleased = false;

		bool Prune(const AActor& Host, FString& Error)
		{
			if (!Values.RemoveAll([&](const auto& Item) { return !UE::DreamSkill::Roles::Live(Host, Role, Item); })) { return true; }
			if (Role.Loss == EDreamSkillRoleLoss::Abort)
			{
				Error = Role.Diagnostic(TEXT("A bound participant was lost."));
				return false;
			}
			if (Role.Loss == EDreamSkillRoleLoss::Release) { Values.Reset(); bReleased = true; }
			return true;
		}
	};
	TWeakObjectPtr<AActor> Host;
	FDreamSkillActionHandle Handle;
	FDreamSkillRoleProvider Provider;
	TArray<FSlot> Slots;
	TArray<TSharedPtr<FDreamSkillRoleValue::FOwnership>> Owned;
};

FDreamSkillRoleBindings::FDreamSkillRoleBindings() = default;
FDreamSkillRoleBindings::~FDreamSkillRoleBindings() { Clear(); }

void FDreamSkillRoleBindings::Clear()
{
	if (!State) { return; }
	TGuardValue<bool> Guard(bBusy, true);
	auto Old = MoveTemp(State);
	for (int32 I = Old->Owned.Num() - 1; I >= 0; --I)
	{
		auto& Ticket = *Old->Owned[I];
		auto Release = MoveTemp(Ticket.Release);
		if (UObject* Created = Ticket.Created.Get(); Created && Release) { Release(*Created); }
	}
}

bool FDreamSkillRoleBindings::Begin(AActor* Authority, const FDreamSkillActionHandle& Handle,
	TConstArrayView<FDreamSkillRoleDeclaration> Declarations, FDreamSkillRoleProvider Provider, FString& Error)
{
	using namespace UE::DreamSkill::Roles;
	Error.Reset();
	if (State || bBusy || !ValidHandle(Handle) || !Authoritative(Authority))
	{
		Error = TEXT("Role binding requires an idle scope, a live authority and a valid action handle.");
		return false;
	}
	TSet<FName> Names;
	for (const auto& Role : Declarations)
	{
		if (!Role.Validate(Error)) { return false; }
		if (Names.Contains(Role.Name)) { Error = Role.Diagnostic(TEXT("Duplicate declaration.")); return false; }
		if (!Provider) { Error = Role.Diagnostic(TEXT("No authority provider installed.")); return false; }
		Names.Add(Role.Name);
	}
	State = MakeUnique<FState>();
	State->Host = Authority;
	State->Handle = Handle;
	State->Provider = MoveTemp(Provider);
	for (const auto& Role : Declarations) { State->Slots.AddDefaulted_GetRef().Role = Role; }
	return Resolve(Handle, EDreamSkillRoleTiming::Cast, Error);
}

bool FDreamSkillRoleBindings::Resolve(const FDreamSkillActionHandle& Handle, EDreamSkillRoleTiming Timing, FString& Error)
{
	return Update(Handle, Timing, Error);
}

bool FDreamSkillRoleBindings::Refresh(const FDreamSkillActionHandle& Handle, FString& Error)
{
	return Update(Handle, {}, Error);
}

bool FDreamSkillRoleBindings::Update(const FDreamSkillActionHandle& Handle, TOptional<EDreamSkillRoleTiming> Timing, FString& Error)
{
	using namespace UE::DreamSkill::Roles;
	Error.Reset();
	if (bBusy || !State || State->Handle != Handle)
	{
		Error = TEXT("Stale or reentrant role query.");
		return false;
	}
	TGuardValue<bool> Guard(bBusy, true);
	AActor* Host = State->Host.Get();
	if (!Authoritative(Host)) { Error = TEXT("Role authority was lost."); Clear(); return false; }
	bool bQueried = false;
	for (auto& Slot : State->Slots)
	{
		const auto& Role = Slot.Role;
		auto Fail = [&](const FString& Reason) { Error = Role.Diagnostic(Reason); Clear(); return false; };
		if (!Slot.Prune(*Host, Error)) { Clear(); return false; }
		if (Slot.bReleased) { continue; }
		if (!Timing || Role.Timing != *Timing || (Slot.bCaptured && (*Timing == ETiming::Cast || *Timing == ETiming::Release))) { continue; }

		TArray<FDreamSkillRoleValue> Candidates;
		FString Reason;
		const auto* World = Host->GetWorld();
		bQueried = true;
		const bool bResolved = State->Provider(State->Handle, Role, Candidates, Reason);
		// Capture cleanup before checking success so a failed creation batch is also unwound.
		for (auto& Candidate : Candidates)
		{
			auto& Ticket = Candidate.Ownership;
			if (Role.Kind != EKind::Temporary || !Ticket || !Ticket->ClaimedBy.IsNone() || Ticket->CreatedFor != State->Handle ||
				Ticket->Created != Candidate.Object || !Candidate.Object.IsValid() || Candidate.Object.Get() == Host ||
				Candidate.Object->GetWorld() != World ||
				State->Owned.ContainsByPredicate([&](const auto& Other) { return Other->Created == Candidate.Object; })) { continue; }
			Ticket->ClaimedBy = Role.Name;
			State->Owned.Add(Ticket);
		}
		if (!Authoritative(State->Host.Get())) { return Fail(TEXT("Authority lost during resolution.")); }
		if (!bResolved) { return Fail(Reason.IsEmpty() ? FString(TEXT("Provider failed.")) : Reason); }
		if (Candidates.Num() > 4096) { return Fail(TEXT("Too many candidates.")); }
		Candidates.StableSort([](const auto& A, const auto& B) { return A.Id < B.Id; });
		TArray<FDreamSkillRoleValue> Next;
		TSet<TWeakObjectPtr<UObject>> Objects;
		for (auto& Item : Candidates)
		{
			if (!Capture(*Host, Role, Item)) { return Fail(TEXT("Invalid identity, type, world, object, socket or transform.")); }
			if (Role.Kind == EKind::Temporary)
			{
				const auto& Ticket = Item.Ownership;
				if (!Ticket || Ticket->ClaimedBy != Role.Name || Ticket->Created != Item.Object || Ticket->Id != Item.Id ||
					Ticket->Generation != Item.Generation || !State->Owned.Contains(Ticket))
				{
					return Fail(TEXT("Missing creation ownership for this action."));
				}
			}
			else if (Item.Ownership) { return Fail(TEXT("Only temporary roles may claim ownership.")); }
			if (!Next.IsEmpty() && Next.Last().Id == Item.Id)
			{
				const auto& Last = Next.Last();
				if (Last.Object != Item.Object || Last.Generation != Item.Generation || Last.Ownership != Item.Ownership || !Last.World.Equals(Item.World))
				{
					return Fail(TEXT("Conflicting values share a stable ID."));
				}
				continue;
			}
			if (Item.Object.IsValid() && Objects.Contains(Item.Object)) { return Fail(TEXT("One object has multiple stable IDs.")); }
			Objects.Add(Item.Object);
			if (const auto* Known = Slot.Known.Find(Item.Id))
			{
				if (Known->Generation > Item.Generation || (Known->Generation == Item.Generation && Known->Object != Item.Object))
				{
					return Fail(TEXT("Stale or reused participant identity."));
				}
			}
			Slot.Known.Add(Item.Id, FState::FIdentity{Item.Generation, Item.Object});
			Next.Add(MoveTemp(Item));
		}
		if (Next.Num() < Role.MinCount || Next.Num() > Role.MaxCount) { return Fail(TEXT("Resolved count is outside the declared range.")); }
		Slot.Values = MoveTemp(Next);
		Slot.bCaptured = true;
	}
	// A subsequent provider may have destroyed a participant captured by an earlier one.
	if (bQueried)
	{
		for (auto& Slot : State->Slots)
		{
			if (!Slot.Prune(*Host, Error)) { Clear(); return false; }
		}
	}
	return true;
}

bool FDreamSkillRoleBindings::Read(const FDreamSkillActionHandle& Handle, FName Name, TArray<FDreamSkillRoleValue>& Out) const
{
	using namespace UE::DreamSkill::Roles;
	Out.Reset();
	if (bBusy || !State || State->Handle != Handle || !Authoritative(State->Host.Get())) { return false; }
	const auto* Slot = State->Slots.FindByPredicate([&](const auto& Item) { return Item.Role.Name == Name; });
	if (!Slot || !Slot->bCaptured || Slot->bReleased) { return false; }
	for (const auto& Item : Slot->Values)
	{
		if (!Live(*State->Host, Slot->Role, Item))
		{
			if (Slot->Role.Loss == ELoss::Continue) { continue; }
			Out.Reset();
			return false;
		}
		Out.Add_GetRef(Item).Ownership.Reset();
	}
	return true;
}

bool FDreamSkillRoleBindings::Contains(const FDreamSkillActionHandle& Handle, FName Name, uint64 Id, uint32 Generation) const
{
	TArray<FDreamSkillRoleValue> Values;
	return Read(Handle, Name, Values) && Values.ContainsByPredicate([&](const auto& Item)
	{
		return Item.Id == Id && Item.Generation == Generation;
	});
}

bool FDreamSkillRoleBindings::ReleaseBorrowed(const FDreamSkillActionHandle& Handle, FName Name)
{
	if (bBusy || !State || State->Handle != Handle) { return false; }
	for (auto& Slot : State->Slots)
	{
		if (Slot.Role.Name != Name || Slot.Role.Kind == EDreamSkillRoleKind::Temporary || Slot.bReleased) { continue; }
		Slot.Values.Reset();
		Slot.bReleased = true;
		return true;
	}
	return false;
}

bool FDreamSkillRoleBindings::Transfer(const FDreamSkillActionHandle& Handle, FName Name, uint64 Id, uint32 Generation)
{
	if (!Contains(Handle, Name, Id, Generation)) { return false; }
	for (auto& Slot : State->Slots)
	{
		if (Slot.Role.Name != Name || Slot.Role.Kind != EDreamSkillRoleKind::Temporary) { continue; }
		Slot.Values[0].Ownership->Release = nullptr;
		Slot.Values.Reset();
		Slot.bReleased = true;
		return true;
	}
	return false;
}

bool FDreamSkillRoleBindings::End(const FDreamSkillActionHandle& Handle)
{
	if (bBusy || !State || State->Handle != Handle) { return false; }
	Clear();
	return true;
}
