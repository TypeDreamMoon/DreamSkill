// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class AActor;
class ADreamCourtMode;
class UWorld;

namespace UE::GlassCourt
{
	bool BuildOrrery(ADreamCourtMode& Court, UWorld& World, AActor& Proxy);
	void AnimateOrrery(AActor& Proxy, int32 Ms);
}
