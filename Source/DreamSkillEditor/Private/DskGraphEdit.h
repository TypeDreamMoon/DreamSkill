// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::DreamSkill::Editor
{
	class FWorkspace;

	namespace GraphEdit
	{
		/** Action references use Slot.Action, including local destinations. Guard omits "when". */
		struct FEdge
		{
			FName From, Id, To, Trigger, Window, Priority, Fallback;
			FString Guard;
		};

		bool AddAction(FWorkspace& Workspace, FName Slot, const FString& Id, int32 DurationMs, FString& Error);
		bool RemoveAction(FWorkspace& Workspace, FName State, FString& Error);
		bool ReadEdge(const FWorkspace& Workspace, FGuid Route, FEdge& Out, FString& Error);
		/** A zero GUID creates a SkillRoutes edge. Existing edges keep their source, ID and override status. */
		bool WriteEdge(FWorkspace& Workspace, FGuid Route, const FEdge& Edge, FString& Error);
		bool RemoveEdge(FWorkspace& Workspace, FGuid Route, FString& Error);
	}
}
