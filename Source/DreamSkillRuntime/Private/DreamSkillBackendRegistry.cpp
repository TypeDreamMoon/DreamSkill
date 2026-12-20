// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillBackendRegistry.h"
#include "DreamSkillComponent.h"
#include "DreamSkillDefinition.h"
#include "DreamSkillMinimalBackend.h"
#include "GameFramework/Actor.h"

namespace UE::DreamSkill::Registry
{
	struct FEntry
	{
		FGuid Generation;
		FDreamSkillBackendRegistry::FFactory Factory;
		TMap<TWeakObjectPtr<UDreamSkillComponent>, FGuid> Hosts;
		int32 PruneAt = 32;
		bool bEquipping = false;
	};

	// Keep the entry stable if a factory registers a different backend during construction.
	static TMap<FName, TUniquePtr<FEntry>>& Entries()
	{
		static TMap<FName, TUniquePtr<FEntry>> Map;
		return Map;
	}

	static FEntry* FindEntry(FName Name)
	{
		const auto* Found = Entries().Find(Name);
		return Found ? Found->Get() : nullptr;
	}
}

FDreamSkillBackendRegistration FDreamSkillBackendRegistry::Register(FName Name, FFactory Factory, FString& Error)
{
	using namespace UE::DreamSkill::Registry;
	Error.Reset();
	if (!IsInGameThread() || !UDreamSkillSet::IsBackendName(Name) || !Factory)
	{
		Error = TEXT("Register a named DreamSkill backend factory on the game thread.");
		return {};
	}
	if (IsRegistered(Name))
	{
		Error = FString::Printf(TEXT("DreamSkill backend '%s' is already registered."), *Name.ToString());
		return {};
	}
	FDreamSkillBackendRegistration Registration;
	Registration.Name = Name;
	Registration.Generation = FGuid::NewGuid();
	auto Entry = MakeUnique<FEntry>();
	Entry->Generation = Registration.Generation;
	Entry->Factory = MoveTemp(Factory);
	Entries().Add(Name, MoveTemp(Entry));
	return Registration;
}

bool FDreamSkillBackendRegistry::IsRegistered(FName Name)
{
	return IsInGameThread() && (Name == TEXT("Minimal") || UE::DreamSkill::Registry::Entries().Contains(Name));
}

bool FDreamSkillBackendRegistry::Equip(UDreamSkillComponent& Host, UDreamSkillSet* Set, FString& Error)
{
	using namespace UE::DreamSkill::Registry;
	Error.Reset();
	if (!IsInGameThread() || !IsValid(&Host) || !IsValid(Host.GetOwner()) || Host.bBusy || Host.Backend ||
		!IsValid(Set) || !UDreamSkillSet::IsBackendName(Set->Backend))
	{
		Error = TEXT("Expected a free host and a set with an explicit backend on the game thread.");
		return false;
	}
	const FName Name = Set->Backend;
	if (Name == TEXT("Minimal"))
	{
		return Host.Equip(Set, NewObject<UDreamSkillMinimalBackend>(&Host), Error);
	}
	FEntry* Entry = FindEntry(Name);
	if (!Entry || Entry->bEquipping)
	{
		Error = FString::Printf(TEXT("DreamSkill backend '%s' is unavailable or already equipping."), *Name.ToString());
		return false;
	}
	if (!Set->Validate(Error)) { return false; }
	TGuardValue<bool> Guard(Entry->bEquipping, true);
	UDreamSkillBackend* Adapter = Entry->Factory(Host, *Set, Error);
	if (!IsValid(Adapter) || Adapter->GetOuter() != &Host || Adapter->OnEnded.IsBound() || Adapter->OnResolved.IsBound())
	{
		if (Error.IsEmpty()) { Error = TEXT("The factory must return a new backend owned by this host."); }
		return false;
	}
	if (Adapter->Kind() != Name || !IsValid(&Host) || !IsValid(Set) || Set->Backend != Name)
	{
		Adapter->Reset();
		Error = TEXT("Backend factory returned a mismatched adapter or invalidated its inputs.");
		return false;
	}
	if (!Host.Equip(Set, Adapter, Error))
	{
		if (Error.IsEmpty()) { Error = TEXT("The backend could not equip this host."); }
		return false;
	}
	// OwnerId changes even when the same component and adapter are manually re-equipped.
	if (Entry->Hosts.Num() >= Entry->PruneAt)
	{
		for (auto It = Entry->Hosts.CreateIterator(); It; ++It)
		{
			const auto* Existing = It.Key().Get();
			if (!Existing || Existing->OwnerId != It.Value()) { It.RemoveCurrent(); }
		}
		Entry->PruneAt = 32 + 2 * Entry->Hosts.Num();
	}
	Entry->Hosts.Add(&Host, Host.OwnerId);
	return true;
}

bool FDreamSkillBackendRegistry::Unregister(FDreamSkillBackendRegistration Registration)
{
	using namespace UE::DreamSkill::Registry;
	if (!IsInGameThread() || !Registration.IsValid()) { return false; }
	FEntry* Entry = FindEntry(Registration.Name);
	if (!Entry || Entry->Generation != Registration.Generation || Entry->bEquipping) { return false; }
	// Reject reentrant shutdown before touching any host. The module can retry after the transaction.
	for (const auto& Pair : Entry->Hosts)
	{
		const auto* Host = Pair.Key.Get();
		if (Host && Host->OwnerId == Pair.Value && Host->bBusy) { return false; }
	}
	// Remove the factory first. End callbacks can reenter the registry or replace another host.
	auto Retired = Entries().FindAndRemoveChecked(Registration.Name);
	for (const auto& Pair : Retired->Hosts)
	{
		auto* Host = Pair.Key.Get();
		if (Host && Host->OwnerId == Pair.Value) { Host->Unequip(); }
	}
	return true;
}
