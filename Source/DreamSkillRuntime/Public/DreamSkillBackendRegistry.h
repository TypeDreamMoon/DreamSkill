// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UDreamSkillBackend;
class UDreamSkillComponent;
class UDreamSkillSet;

/** Opaque capability for a single registration. A stale copy cannot remove a replacement. */
struct DREAMSKILLRUNTIME_API FDreamSkillBackendRegistration
{
	bool IsValid() const { return Generation.IsValid(); }

private:
	friend struct FDreamSkillBackendRegistry;
	FName Name;
	FGuid Generation;
};

/**
 * Game thread only. Register at module startup and unregister before unloading its code.
 * Factories must return a new, unbound backend owned by Host. Keep project state per host.
 * Manual Host.Equip remains independent and is never retired by Unregister.
 */
struct DREAMSKILLRUNTIME_API FDreamSkillBackendRegistry
{
	using FFactory = TFunction<UDreamSkillBackend*(UDreamSkillComponent& Host, const UDreamSkillSet& Set, FString& Error)>;

	static FDreamSkillBackendRegistration Register(FName Name, FFactory Factory, FString& Error);
	static bool IsRegistered(FName Name);
	/** Resolve Set->Backend exactly. Minimal is built in. Missing names never fall back to another backend. */
	static bool Equip(UDreamSkillComponent& Host, UDreamSkillSet* Set, FString& Error);
	/** Unequip all matching hosts. A stale token or reentrant removal during a transaction returns false. */
	static bool Unregister(FDreamSkillBackendRegistration Registration);
};
