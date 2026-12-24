// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraTypes.h"

class USkinnedMeshComponent;
struct FDnaStageData;
struct FDreamSkillAction;
namespace UE::DreamSkill::Compiler { struct FCompiledSet; }

namespace UE::DreamSkill::Editor
{
	class FWorkspace;

	struct FDskCameraMarker
	{
		int32 StartMs = 0, EndMs = 0;
		int32 SourceLine = 0;
		FString Label, SourceFile;
		FGuid ClipId;
		bool bRestore = false, bCue = false;
	};

	/** The free camera is always supplied by the viewport, never inherited from the previous sample. */
	class FDskCameraPreview
	{
	public:
		void Configure(const FWorkspace& Document, FName State);
		/** Relative mesh transforms on the gameplay actors. Rebind after Configure, before sampling. */
		void SetMeshToActor(const FTransform& Both) { SetMeshToActor(Both, Both); }
		void SetMeshToActor(const FTransform& Self, const FTransform& Target);
		void ResetActorFrames() { SelfRelative.Reset(); TargetRelative.Reset(); }
		FTransform ActorFrame(const USkinnedMeshComponent* Body, bool bOpponent = false) const;
		FName RoleSymbol(FName Role) const;
		TArray<FName> ShotNames() const;
		bool HasCamera() const { return bHasCamera; }
		const TArray<FDskCameraMarker>& Markers() const { return Events; }
		bool Sample(const USkinnedMeshComponent* Body, int32 AtMs, const FMinimalViewInfo& Base, FMinimalViewInfo& Out, const USkinnedMeshComponent* Opponent = nullptr) const;

	private:
		friend class FDskCameraPreviewTest;
		void Load(const Compiler::FCompiledSet& Set, FName State, const FDreamSkillAction* Action);
		TSharedPtr<const FDnaStageData> Stage;
		TOptional<FTransform> SelfRelative, TargetRelative;
		TMap<FName, FName> Roles;
		TArray<FDskCameraMarker> Events;
		bool bHasCamera = false;
	};
}
