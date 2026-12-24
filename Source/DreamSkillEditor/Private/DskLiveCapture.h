// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCombatComponent.h"
#include "DreamSkillComponent.h"
#include "DreamSkillRouter.h"

namespace UE::DreamSkill::Editor
{
	struct FLiveEvent
	{
		int64 GameMs = 0;
		int32 LocalMs = 0;
		FString Action, Kind, Detail;
		bool bWarning = false;
		FString Line() const;
	};

	/** A single authoritative PIE host. Captured values remain readable after world teardown. */
	class FLiveCapture : public TSharedFromThis<FLiveCapture>
	{
	public:
		~FLiveCapture();
		static bool Available(const UDreamSkillComponent* Host);
		static TArray<TWeakObjectPtr<UDreamSkillComponent>> Choices();
		bool Attach(UDreamSkillComponent* NewHost);
		void Detach();
		void Poll();
		void Freeze(bool bInFrozen);
		void Clear();
		bool Frozen() const { return bFrozen; }
		bool Connected() const { return Available(Host.Get()); }
		const FString& Label() const { return Identity; }
		const FString& Fingerprint() const { return Revision; }
		const FString& Readout() const { return Summary; }
		const TArray<TSharedPtr<const FLiveEvent>>& History() const { return Events; }
		uint64 Serial() const { return Changed; }
		FString Replay() const;
		FString Json() const;
		bool Export(FString& Path) const;

	private:
		void Observe(UDreamSkillRouter* NextRouter, UDreamSkillCombatComponent* NextDriver);
		void Add(FString Kind, FString Detail, bool bWarning = false);
		void Probe(FName Kind, FName Name, FName Reason);
		void Decision(FGuid Id, FDreamSkillActionHandle Handle, FDreamSkillReply Reply);
		void Start(FDreamSkillActionHandle Handle);
		void Finish(FDreamSkillActionHandle Handle);
		void Marker(FDreamSkillActionHandle Handle, FName Name, int32 Ms);
		void Impact(const FDreamSkillImpact& Hit);
		void Fault(FDreamSkillActionHandle Handle, FName Reason);
		void Route(const FDreamSkillRouteTrace& Row);
		void Filtered(const FString& Detail);
		void Input(FName Trigger, int64 At, uint64 Id);
		void Step(int64 Now, const FDreamSkillContext& Context);

		TWeakObjectPtr<UDreamSkillComponent> Host;
		TWeakObjectPtr<UDreamSkillRouter> Router;
		TWeakObjectPtr<UDreamSkillCombatComponent> Driver;
		TArray<TSharedPtr<const FLiveEvent>> Events;
		TArray<FString> Rounds;
		TArray<TPair<int64, FName>> Queued;
		FString Identity, Summary, Revision, Grants;
		uint64 Changed = 0;
		int32 Dropped = 0;
		bool bFrozen = false, bApproximate = false;
	};
}
