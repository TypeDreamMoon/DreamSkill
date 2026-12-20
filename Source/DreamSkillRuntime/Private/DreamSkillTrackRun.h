// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillTrackRegistry.h"
#include "DreamSkillBackend.h"

class UDreamSkillComponent;
struct FDreamSkillTrackEntry;

/** Bound before backend submission. A pending request can never acquire a newer provider generation. */
class FDreamSkillTrackRun : public TSharedFromThis<FDreamSkillTrackRun>
{
public:
	FName Prepare(UDreamSkillComponent& Host, const FDreamSkillRequest& Request);
	bool Valid() const;
	bool Revoked() const { return bInvalid; }
	bool Advance(int32 Ms);
	void Finish(bool bCancelled);
	void Revoked(FGuid Token);
private:
	struct FBound
	{
		FDreamSkillTrackContext Context;
		TWeakPtr<FDreamSkillTrackEntry> Provider;
		FGuid Token;
		bool bBegan = false, bEnded = false;
	};
	TWeakObjectPtr<UDreamSkillComponent> Host;
	FDreamSkillActionHandle Handle;
	TArray<FBound> Clips;
	int32 Last = INDEX_NONE;
	bool bStopped = false, bInvalid = false;
	void End(FBound& Clip, int32 Ms, bool bCancelled);
};
