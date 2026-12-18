// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillBackend.h"
#include "DreamSkillAnimationDriver.generated.h"

/** Kept with one request across asynchronous decisions. Dropping the request releases its assets. */
struct DREAMSKILLRUNTIME_API FDreamSkillPreparedAnimation
{
	virtual ~FDreamSkillPreparedAnimation() = default;
};

/** Optional presentation adapter. The host owns the action generation and all gameplay effects. */
UCLASS(Abstract, Transient)
class DREAMSKILLRUNTIME_API UDreamSkillAnimationDriver : public UObject
{
	GENERATED_BODY()
public:
	virtual void OnRevision(const UDreamSkillSet& Set) {}
	/** Validate without playing. NAME_None indicates success, null output indicates a clock-only action. */
	virtual FName Prepare(const FDreamSkillRequest& Request, TSharedPtr<FDreamSkillPreparedAnimation>& Out) { return TEXT("Unavailable"); }
	virtual bool Play(const FDreamSkillRequest& Request, const FDreamSkillPreparedAnimation& Prepared, UDreamSkillBackend& Backend) { return false; }
	virtual bool Sample(const FDreamSkillActionHandle& Handle, int32 FallbackMs, int32& LocalMs) { return false; }
	virtual void Stop(const FDreamSkillActionHandle& Handle) {}
private:
	friend class UDreamSkillComponent;
	TWeakObjectPtr<UObject> BoundHost;
};
