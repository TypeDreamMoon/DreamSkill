// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskVariant.h"

namespace UE::DreamSkill::Editor::Variants
{
	struct FLiteral
	{
		FString Name, Digits, Unit;
		Lang::FSpan Span;
	};

	/** Only complete, direct number literals qualify. Expressions remain code. */
	TArray<FLiteral> Numbers(const FMember& Member, const FString& Text);

	/** Replace digits without touching units, comments or duplicate values in other fields. */
	bool SetDigits(const FMember& Member, FString& Text, const FLiteral& Before, FString Input, FString& Error);
}
