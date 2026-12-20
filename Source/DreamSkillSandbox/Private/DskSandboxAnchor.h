// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Engine/GameInstance.h"
#include "DskSandboxAnchor.generated.h"

/** Scope the realm registry to a private preview context. Never run project GameInstance Init,
 * spawn players, install console callbacks or borrow the level editor's world. */
UCLASS(Transient, NotBlueprintable)
class UDskSandboxAnchor final : public UGameInstance
{
	GENERATED_BODY()

public:
	void SetPreviewContext(FWorldContext* Context) { WorldContext = Context; }
};
