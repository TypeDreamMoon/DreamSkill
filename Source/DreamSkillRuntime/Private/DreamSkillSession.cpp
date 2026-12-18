// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSession.h"
#include "DreamSkillSessionPrivate.h"
#include "DreamSkillComponent.h"
#include "GameFramework/Actor.h"

namespace UE::DreamSkill::Session
{
	static const FName Control(TEXT("Control"));
	static const FName Release(TEXT("Release"));
	static const FName Impact(TEXT("Impact"));
}

FDreamSkillSession::~FDreamSkillSession()
{
	if (Pair) { Pair->Finish(); }
	if (Table && Lease.Id.IsValid()) { Table->Release(Lease); }
	Bindings->End(Handle);
}

bool FDreamSkillSession::Reserve(FString& Error, const FDreamSkillSession* Previous)
{
	using namespace UE::DreamSkill::Session;
	if (!Bindings->Refresh(Handle, Error)) { return false; }
	TArray<FDreamSkillLeaseRequest> Writes;
	TArray<FDreamSkillRoleValue> Values;
	for (const auto& Role : Roles)
	{
		if (Role.Access != EDreamSkillRoleAccess::Write || !Bindings->Read(Handle, Role.Name, Values)) { continue; }
		if (!Table) { Error = Role.Diagnostic(TEXT("Write access requires a shared lease table.")); return false; }
		for (const auto& Value : Values)
		{
			Writes.Add(FDreamSkillLeaseRequest{Value.Object.Get(), Control, Role.Name, {}});
		}
	}
	auto SameBatch = [&](const FDreamSkillSession& Prior)
	{
		return Writes.Num() == Prior.Held && !Writes.ContainsByPredicate([&](const auto& Request)
		{
			FDreamSkillLeaseInfo Info;
			return !Table->Find(Request.Target, Control, Info) || Info.Handle != Prior.Lease || Info.Role != Request.Role;
		});
	};
	// Keep the old owner live until the backend has actually committed the transition.
	if (Previous && Previous->Lease.Id.IsValid() && SameBatch(*Previous))
	{
		ToInherit = Previous->Lease;
		Held = Previous->Held;
		return true;
	}
	if (Lease.Id.IsValid())
	{
		if (SameBatch(*this)) { return true; }
		// A revoked lease must never be silently reacquired by a stale callback.
		if (!Table->Release(Lease)) { Error = TEXT("Write lease lost."); return false; }
		Lease = {};
	}
	Held = Writes.Num();
	return !Held || Table->Acquire(Owner.Get(), Handle, Writes, Lease, Error);
}

bool FDreamSkillSession::Resolve(EDreamSkillRoleTiming Timing, FString& Error)
{
	return Bindings->Resolve(Handle, Timing, Error) && Reserve(Error);
}

bool FDreamSkillSession::Step(int32 TimeMs, FString& Error)
{
	if (ToInherit.Id.IsValid())
	{
		if (!Table->Handoff(ToInherit, Handle, Lease)) { Error = TEXT("Write handoff expired."); return false; }
		ToInherit = {};
	}
	TArray<FDreamSkillClockEvent> Events;
	if (!Clocks.AdvanceActionMs(Handle, TimeMs, Events, Error) || !Resolve(EDreamSkillRoleTiming::Continuous, Error)) { return false; }
	if (Pair && Pair->IsLocked())
	{
		if (!Pair->Step(TimeMs, Error)) { return false; }
		if (Pair->bReleased)
		{
			// The recovery tail no longer owns either participant, even if the action continues.
			if (!Bindings->ReleaseBorrowed(Handle, Pair->Spec.Initiator) ||
				!Bindings->ReleaseBorrowed(Handle, Pair->Spec.Receiver) || !Reserve(Error)) { return false; }
		}
	}
	for (const auto& Event : Events)
	{
		if (!Resolve(Event.Id == UE::DreamSkill::Session::Release ? EDreamSkillRoleTiming::Release : EDreamSkillRoleTiming::Hit, Error)) { return false; }
	}
	return true;
}

bool UDreamSkillComponent::BindRoles(FDreamSkillRoleProvider Provider, TSharedPtr<FDreamSkillLeaseTable> Shared)
{
	if (bBusy || Active || Pending || !Backend || !IsValid(GetOwner()) || !GetOwner()->HasAuthority()) { return false; }
	RoleProvider = MoveTemp(Provider);
	RoleLeases = MoveTemp(Shared);
	return true;
}

FName UDreamSkillComponent::OpenSession(FAttempt& Attempt) const
{
	using namespace UE::DreamSkill::Session;
	auto& Data = Attempt.Data;
	const auto& Action = *Data.Action();
	TArray<FDreamSkillRoleDeclaration> Declarations;
	for (const auto& Pair : SetRoles)
	{
		if (Pair.Value.bExplicit && !Action.RoleDeclarations.Contains(Pair.Key) && !Action.Roles.Contains(Pair.Key)) { Declarations.Add(Pair.Value); }
	}
	for (const auto& Pair : Action.RoleDeclarations) { if (Pair.Value.bExplicit) { Declarations.Add(Pair.Value); } }
	if (Declarations.IsEmpty() && !RoleProvider && !RoleLeases) { return NAME_None; }
	Declarations.Sort([](const auto& A, const auto& B) { return A.Name.LexicalLess(B.Name); });
	// Pure queries never spawn temporary objects.
	if (!Data.Sequence && Declarations.ContainsByPredicate([](const auto& R)
	{
		return R.Kind == EDreamSkillRoleKind::Temporary && R.Timing == EDreamSkillRoleTiming::Cast;
	})) { return TEXT("RequiresSpawn"); }
	auto& New = Attempt.CandidateSession;
	New = MakeShared<FDreamSkillSession>();
	New->Owner = GetOwner();
	New->Table = RoleLeases;
	New->Handle = Data.Handle;
	New->Roles = MoveTemp(Declarations);
	FString Error;
	auto Provider = [Weak = New->Owner, Resolver = RoleProvider](const FDreamSkillActionHandle& Handle,
		const FDreamSkillRoleDeclaration& Role, TArray<FDreamSkillRoleValue>& Out, FString& Why)
	{
		if (Role.Kind == EDreamSkillRoleKind::Object && Role.Source == TEXT("Self"))
		{
			auto& Value = Out.AddDefaulted_GetRef();
			Value.Id = 1;
			Value.Object = Weak.Get();
			return Weak.IsValid();
		}
		return Resolver && Resolver(Handle, Role, Out, Why);
	};
	if (!New->Bindings->Begin(GetOwner(), Data.Handle, New->Roles, MoveTemp(Provider), Error))
	{
		UE_LOG(LogTemp, Verbose, TEXT("DreamSkill binding failed: %s"), *Error);
		return TEXT("RoleBinding");
	}
	Data.Roles = New->Bindings;
	if (Action.Pair.bEnabled)
	{
		if (!New->Table) { return TEXT("PairNeedsSharedTable"); }
		New->Pair = MakeShared<FDreamSkillInteraction>();
		const auto Problem = New->Pair->Prepare(Data);
		if (!Problem.IsNone()) { return Problem; }
	}
	TArray<FDreamSkillClockEvent> Events;
	for (const FName Key : { Release, Impact })
	{
		if (const int32* At = Action.Markers.Find(Key)) { Events.Add(FDreamSkillClockEvent{Key, int64(*At) * 1000}); }
	}
	if (!New->Clocks.BeginAuthority(Data.Handle, Events, Error, EDreamSkillClockDriver::ExternalAction)) { return TEXT("ClockBinding"); }
	return NAME_None;
}

bool UDreamSkillComponent::InterruptPair(const FDreamSkillActionHandle& Expected, bool bForced)
{
	if (Current() != Expected || !Session || !Session->Pair || !Session->Pair->IsLocked() ||
		(!bForced && !Session->Pair->CanInterrupt())) { return false; }
	if (!bBusy) { return Stop(Expected, true); }
	Session->Pair->bStopRequested = true;
	bPairAbort = true;
	return true;
}

bool UDreamSkillComponent::ReadRole(const FDreamSkillActionHandle& Expected, FName Name, TArray<FDreamSkillRoleValue>& Values) const
{
	Values.Reset();
	return Session && Session->Bindings->Read(Expected, Name, Values);
}

bool UDreamSkillComponent::ResolveRoles(const FDreamSkillActionHandle& Expected, EDreamSkillRoleTiming Timing, FGuid Occurrence)
{
	if (bBusy || !Session || Session->Handle != Expected || !Occurrence.IsValid() || Session->Signals.Contains(Occurrence)
		|| (Timing != EDreamSkillRoleTiming::Release && Timing != EDreamSkillRoleTiming::Hit)) { return false; }
	FScope Guard(*this);
	FString Error;
	Session->Signals.Add(Occurrence);
	if (Session->Resolve(Timing, Error)) { return true; }
	Close(true, true);
	return false;
}

bool UDreamSkillComponent::TransferTemporary(const FDreamSkillActionHandle& Expected, FName Name, uint64 Id, uint32 Generation)
{
	if (bBusy || !Session || Session->Handle != Expected) { return false; }
	FScope Guard(*this);
	if (!Session->Bindings->Transfer(Expected, Name, Id, Generation)) { return false; }
	FString Error;
	if (!Session->Reserve(Error)) { Close(true, true); }
	return true;
}

bool UDreamSkillComponent::MapClock(const FDreamSkillActionHandle& Expected, EDreamSkillClock Domain, EDreamSkillClock Source, int32 RatePermille, FString& Error)
{
	return !bBusy && Session && Session->Handle == Expected &&
		(!Session->Pair || Domain != EDreamSkillClock::Interaction) && Session->Clocks.Map(Domain, Source, RatePermille, Error);
}

bool UDreamSkillComponent::PauseClock(const FDreamSkillActionHandle& Expected, EDreamSkillClock Domain, bool bPaused)
{
	return !bBusy && Session && Session->Handle == Expected &&
		(!Session->Pair || Domain != EDreamSkillClock::Interaction) && Session->Clocks.Pause(Domain, bPaused);
}

bool UDreamSkillComponent::SampleClocks(const FDreamSkillActionHandle& Expected, int64 AtUs, FDreamSkillClockSample& Out, FString& Error) const
{
	return Session && Session->Handle == Expected && Session->Clocks.SampleAt(AtUs, Out, Error);
}

FDreamSkillSessionSnapshot UDreamSkillComponent::SessionSnapshot() const
{
	FDreamSkillSessionSnapshot View;
	if (!Active) { return View; }
	View.Handle = Current();
	static const FName Domains[] = { TEXT("Combat"), TEXT("Action"), TEXT("Interaction"), TEXT("Input"), TEXT("Presentation"), TEXT("Replay") };
	static_assert(UE_ARRAY_COUNT(Domains) == int32(EDreamSkillClock::Root));
	for (int32 Index = 0; Index < int32(EDreamSkillClock::Root); ++Index)
	{
		View.TimesMs.Add(Domains[Index], Session ? Session->Clocks.TimeMs(EDreamSkillClock(Index)) : Active->GetLocalTimeMs());
	}
	if (!Session) { return View; }
	if (Session->Pair)
	{
		View.PairVariant = Session->Pair->Frame.Variant;
		View.PairOutcome = Session->Pair->Frame.Outcome;
		View.bPairLocked = Session->Pair->IsLocked();
		View.bPairCommitted = Session->Pair->Frame.bCommitted;
	}
	View.Declarations = Session->Roles;
	for (const auto& Role : View.Declarations)
	{
		TArray<FDreamSkillRoleValue> Values;
		if (!Session->Bindings->Read(View.Handle, Role.Name, Values)) { continue; }
		View.Counts.Add(Role.Name, Values.Num());
		TArray<FString> Labels, Writers;
		for (const auto& Value : Values)
		{
			Labels.Add(Value.Object.IsValid() ? GetNameSafe(Value.Object.Get()) : Value.World.GetLocation().ToString());
			FDreamSkillLeaseInfo Info;
			if (Session->Table && Value.Object.IsValid() && Session->Table->Find(Value.Object.Get(), UE::DreamSkill::Session::Control, Info))
			{
				Writers.AddUnique(GetNameSafe(Info.Owner.Get()));
			}
		}
		View.Sources.Add(Role.Name, FString::Join(Labels, TEXT(", ")));
		if (Writers.Num()) { View.Owners.Add(Role.Name, FString::Join(Writers, TEXT(", "))); }
	}
	return View;
}
