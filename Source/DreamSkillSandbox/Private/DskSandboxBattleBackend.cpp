// Copyright DreamMoon. All Rights Reserved.

#include "DskSandboxBattleBackend.h"
#include "GameFramework/Actor.h"

bool UDskSandboxBattleBackend::Equip(AActor* Owner, const UDreamSkillSet& Set, FString& Error)
{
	if (!IsValid(Owner) || !Owner->HasAuthority() || Authority.IsValid() || Set.Backend != Kind())
	{
		Error = TEXT("Invalid sandbox authority or skill set.");
		return false;
	}
	Authority = Owner;
	Equipped = &Set;
	return true;
}

void UDskSandboxBattleBackend::Reset()
{
	// An actor can switch sets in idle. Its clock, resources and cooldowns span all of them.
	Authority.Reset();
	Equipped.Reset();
	Running = {};
}

FName UDskSandboxBattleBackend::Check(const FDreamSkillRequest& In, TMap<FName, float>& Prices) const
{
	const auto* Action = In.Action();
	const auto* Skill = Equipped.IsValid() ? Equipped->FindSkill(In.Slot) : nullptr;
	if (!Authority.IsValid() || !Authority->HasAuthority() || !Action || !Skill ||
		Skill->SkillId != In.Definition->SkillId || Skill->Version != In.Handle.Version) { return TEXT("InvalidRequest"); }
	if (In.bInternal)
	{
		if (Running.ExecutionId != In.Handle.ExecutionId || Running.Owner != In.Handle.Owner ||
			Running.Generation + 1 != In.Handle.Generation) { return TEXT("StaleAction"); }
	}
	else if (Running.ExecutionId.IsValid()) { return TEXT("Busy"); }
	else if (NowMs < ReadyAt.FindRef(Skill->SkillId)) { return TEXT("Cooldown"); }
	// This world is driven manually, without character movement or animation ticks.
	if (!Action->Motions.IsEmpty()) { return TEXT("UnsupportedRootMotion"); }
	if (!In.bInternal) { Prices = Skill->Cost; }
	for (const auto& Cost : Action->Cost) { Prices.FindOrAdd(Cost.Key) += Cost.Value; }
	for (const auto& Cost : Prices)
	{
		if (!FMath::IsFinite(Cost.Value) || Cost.Value < 0.f ||
			Cost.Value > Balances.FindRef(Cost.Key, 100.f)) { return TEXT("Cost"); }
	}
	return NAME_None;
}

FName UDskSandboxBattleBackend::Query(const FDreamSkillRequest& In) const
{
	TMap<FName, float> Prices;
	return Check(In, Prices);
}

FDreamSkillReply UDskSandboxBattleBackend::Request(const FDreamSkillRequest& In)
{
	using E = EDreamSkillResult;
	TMap<FName, float> Prices;
	const FName Reason = In.Sequence <= LastSequence ? FName(TEXT("Duplicate")) : Check(In, Prices);
	if (!Reason.IsNone()) { return { Running.ExecutionId.IsValid() ? E::RejectedAlive : E::RejectedStopped, Reason }; }
	LastSequence = In.Sequence;
	for (const auto& Cost : Prices) { Balances.FindOrAdd(Cost.Key, 100.f) -= Cost.Value; }
	if (!In.bInternal) { ReadyAt.Add(In.Definition->SkillId, int64(NowMs) + In.Definition->CooldownMs); }
	Running = In.Action()->bInstant ? FDreamSkillActionHandle{} : In.Handle;
	return { In.Action()->bInstant ? E::CommittedFinished : E::CommittedRunning, NAME_None };
}

bool UDskSandboxBattleBackend::IsLive(const FDreamSkillActionHandle& Handle) const
{
	return Authority.IsValid() && Handle.ExecutionId.IsValid() && Handle == Running;
}

void UDskSandboxBattleBackend::Stop(const FDreamSkillActionHandle& Handle, bool bCancelled)
{
	if (Running == Handle) { Running = {}; }
}
