// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UDreamSkillSet;
class UTextureRenderTarget2D;
class ACharacter;
class UGameInstance;

namespace UE::DreamSkill::Sandbox
{
	enum class EMap : uint8 { Court, Barricade, Level };
	enum class ECommand : uint8 { Move, Strike, Bolt, Execute, Ultimate, Draft, Cancel, Skip, ToggleAI, Target };
	struct FInput
	{
		ECommand Command = ECommand::Strike;
		FVector2D Axis = FVector2D::ZeroVector;
		FName Slot;
	};
	struct FConfig
	{
		EMap Map = EMap::Court;
		FSoftObjectPath Level;
		int32 Enemies = 1, HeroHP = 100, EnemyHP = 100, Distance = 170;
		bool bAI = false, bFriendly = false;
		FName DraftSlot;
	};
	struct FEvent
	{
		int32 Ms = 0;
		FName Kind;
		int32 Source = 0, Target = 0, Value = 0;
		FString Detail;
	};
	struct FUnit
	{
		int32 Id = 0, Team = 0, HP = 0, MaxHP = 0;
		FVector Position = FVector::ZeroVector;
		FName Action;
		int32 ActionMs = 0;
		TWeakObjectPtr<ACharacter> Body;
	};
	struct FFrame
	{
		int32 Ms = 0, Target = 1, Projectiles = 0;
		TArray<FUnit> Units;
		bool bAI = false, bSkipped = false;
		FName Slot;
	};
	struct FState
	{
		FFrame Frame;
		FString Status, Error;
		bool bReady = false, bPaused = true, bReplay = false, bRealm = false;
		int32 Commands = 0, Steps = 0, LengthMs = 0, SeekingMs = INDEX_NONE;
	};
}
