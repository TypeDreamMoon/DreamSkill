// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "DreamSkillBackend.h"
#include "DreamSkillCombatDriver.generated.h"

class UDreamSkillComponent;

struct DREAMSKILLRUNTIME_API FDreamSkillPreparedCombat
{
	virtual ~FDreamSkillPreparedCombat() = default;
};

/** Optional authority-side gameplay tracks. Preparation must never move, spawn, or apply effects. */
UCLASS(Abstract)
class DREAMSKILLRUNTIME_API UDreamSkillCombatDriver : public UActorComponent
{
	GENERATED_BODY()
public:
	virtual FName Prepare(const FDreamSkillRequest& Request, int64 ExecutionMs, TSharedPtr<FDreamSkillPreparedCombat>& Out) { return TEXT("Unavailable"); }
	virtual bool BeginAction(const FDreamSkillRequest& Request, const TSharedPtr<FDreamSkillPreparedCombat>& Prepared) { return false; }
	virtual bool Advance(const FDreamSkillActionHandle& Handle, int32 LocalMs, double ExclusiveCutoffMs) { return false; }
	virtual void EndAction(const FDreamSkillActionHandle& Handle, bool bInterrupted) {}
	virtual bool ImmuneToStagger(double LocalMs) const { return false; }
protected:
	/** Interleave action markers with actual event crossings without splitting physics or resampling poses. */
	static bool BeforeEvent(UDreamSkillComponent& Host, const FDreamSkillActionHandle& Handle, double TimeMs);
};
