// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillPairParticipant.h"
#include "DreamSkillComponent.h"

bool UDreamSkillPairParticipant::Interrupt(const FDreamSkillActionHandle& Expected)
{
	return Host.IsValid() && Ticket == Expected && Host->InterruptPair(Expected, false);
}

bool UDreamSkillPairParticipant::Disconnect(const FDreamSkillActionHandle& Expected)
{
	return Host.IsValid() && Ticket == Expected && Host->InterruptPair(Expected, true);
}

void UDreamSkillPairParticipant::EndPlay(const EEndPlayReason::Type Reason)
{
	Disconnect(Ticket);
	Super::EndPlay(Reason);
}

void UDreamSkillPairParticipant::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	Disconnect(Ticket);
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
