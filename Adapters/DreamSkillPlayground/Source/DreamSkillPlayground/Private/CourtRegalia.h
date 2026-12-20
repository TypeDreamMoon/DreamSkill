// Copyright DreamMoon. All Rights Reserved.

#pragma once

class ADreamCourtFighter;
class USkinnedMeshComponent;

namespace UE::GlassCourt
{
	void Dress(ADreamCourtFighter& Fighter, USkinnedMeshComponent& Body);
	void UpdateDress(USkinnedMeshComponent& Body, float TimeMs, bool bFinisher);
}
