// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::DreamSkill::Definition
{
	inline bool IsIdentifier(const FString& Text)
	{
		if (Text.IsEmpty() || Text.Equals(TEXT("None"), ESearchCase::IgnoreCase)) { return false; }
		for (int32 Index = 0; Index < Text.Len(); ++Index)
		{
			const TCHAR C = Text[Index];
			// iswalpha depends on the C locale. Keep Chinese IDs portable across hosts.
			if (C != TEXT('_') && !FChar::IsAlpha(C) && !(C >= 0x3400 && C <= 0x9fff) && !(Index > 0 && FChar::IsDigit(C)))
			{
				return false;
			}
		}
		return true;
	}
}
