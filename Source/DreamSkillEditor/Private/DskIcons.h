// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Textures/SlateIcon.h"

struct FSlateBrush;

namespace UE::DreamSkill::Editor::Icons
{
	void Register();
	void Unregister();
	FSlateIcon Get(FName Name);
	const FSlateBrush* Brush(FName Name);
	FName Track(FName Name);
}
