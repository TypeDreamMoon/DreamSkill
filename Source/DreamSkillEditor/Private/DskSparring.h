// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskDuelPreview.h"
#include "DskPoseLayers.h"

class FPreviewScene;
class FPrimitiveDrawInterface;
class USkeletalMesh;
class UAnimSequence;

namespace UE::DreamSkill::Editor
{
	/** Session-only opponents and deterministic contact tracks. Gameplay actors are never spawned. */
	class FDskSparring
	{
	public:
		static constexpr int32 Capacity = 3;
		struct FPartner
		{
			FVector2D Offset = {120., 0.};
			double Radius = 34., HalfHeight = 88.;
			TStrongObjectPtr<USkeletalMesh> Mesh;
			TStrongObjectPtr<UAnimSequence> Idle, Flinch;
		};
		FPartner Partners[Capacity];
		int32 Count = 1, Active = 0, DelayMs = 180;
		bool bEnabled = false, bCapsules = false, bMirror = false;
		TArray<FDskDuelState> States;
		FDskDuelState Received;
		FString Diagnostic;

		void Configure(const FDreamSkillDefinition* InSkill);
		void Invalidate(bool Arrange = false);
		void Reset();
		void Update(FPreviewScene& Scene, UPoseableMeshComponent& Hero, const FDreamSkillAction& Action,
			TConstArrayView<FDskPoseLayer> Input, int32 Ms);
		void Draw(FPrimitiveDrawInterface* PDI) const;
		void AddHeroReaction(UPoseableMeshComponent& Hero, TArray<FDskPoseLayer>& Pose, int32 Ms) const;
		USkeletalMesh* DefaultMesh() const { return Template.Get(); }
		UAnimSequence* DefaultIdle() const { return Stand.Get(); }
		UAnimSequence* DefaultFlinch() const { return React.Get(); }
		bool CanMirror() const { return bMirror && bCounterReady; }
		UPoseableMeshComponent* Target() const;
		UPoseableMeshComponent* PartnerBody(int32 Index) const
		{
			return bEnabled && Index >= 0 && Index < Count && Index < Capacity ? Bodies[Index].Get() : nullptr;
		}
		int32 Hits() const;
		FVector Location(int32 Index) const;
		bool HasBodies() const { return bEnabled && Bodies[0].IsValid(); }
		void Defaults(USkeletalMesh* Mesh, UAnimSequence* Idle, UAnimSequence* Reaction);

	private:
		TWeakObjectPtr<UPoseableMeshComponent> Bodies[Capacity];
		TStrongObjectPtr<USkeletalMesh> Template;
		TStrongObjectPtr<UAnimSequence> Stand, React;
		FDreamSkillDefinition Skill;
		FDskDuelPreview Outgoing, Incoming;
		bool bDirty = true, bArrange = true, bCounterReady = false;
		FVector Forward = FVector::RightVector;
		void Rebuild(FPreviewScene& Scene, UPoseableMeshComponent& Hero, const FDreamSkillAction& Action, TConstArrayView<FDskPoseLayer> Input);
		void PosePartner(int32 I, TConstArrayView<FDskPoseLayer> Input, int32 Ms);
		void Hide();
	};
}
