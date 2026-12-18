// Copyright DreamMoon. All Rights Reserved.

#include "DskSparring.h"
#include "Animation/AnimSequence.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "PreviewScene.h"
#include "PrimitiveDrawingUtils.h"
#include "Styling/StyleColors.h"

namespace UE::DreamSkill::Editor
{
	namespace Sparring
	{
		static void Publish(UPoseableMeshComponent& Body)
		{
			Body.UpdateBounds();
			Body.MarkRenderDynamicDataDirty();
		}

		static bool Compatible(const UPoseableMeshComponent& Body, const UAnimSequence* Clip)
		{
			const auto* Mesh = Cast<USkeletalMesh>(Body.GetSkinnedAsset());
			return Mesh && Clip && Clip->GetSkeleton() == Mesh->GetSkeleton();
		}

		static void Reaction(TArray<FDskPoseLayer>& Layers, UPoseableMeshComponent& Body, UAnimSequence* Asset,
			const FDskDuelState& Contact, int32 Ms)
		{
			if (!Contact.bReacting || !Compatible(Body, Asset)) { return; }
			FDskPoseLayer Layer;
			Layer.Sequence = Asset;
			Layer.Layer.bAdditive = Asset->IsValidAdditive();
			Layer.Layer.Sync = EDreamSkillSync::Normalized;
			Layer.Layer.StartMs = FMath::Clamp(FMath::FloorToInt(Contact.LastMs), 0, MAX_int32 - FDskDuelState::ReactionMs);
			Layer.Layer.EndMs = Layer.Layer.StartMs + FDskDuelState::ReactionMs;
			if (Ms < Layer.Layer.EndMs) { Layers.Add(Layer); }
		}

		// Read the original authored poses, never the displayed hit reaction. This makes seeking
		// independent of the preceding frame and prevents reactions from recursively changing contacts.
		static bool Bake(FDskDuelPreview& Track, const FDreamSkillDefinition& Skill, const FDreamSkillAction& Action,
			UPoseableMeshComponent& Body, TConstArrayView<FDskPoseLayer> Input, TConstArrayView<FDskDuelTarget> Targets, FString& Error)
		{
			int32 Cached = INDEX_NONE;
			bool bValid = false;
			return Track.Build(Skill, Action, Targets, [&](double Time, FName Name, FTransform& Frame)
			{
				if (Name == TEXT("Self")) { Frame = Body.GetComponentTransform(); return true; }
				if (!Body.DoesSocketExist(Name)) { return false; }
				const int32 At = FMath::Clamp(FMath::RoundToInt(Time), 0, FMath::Max(Action.DurationMs - 1, 0));
				if (Cached != At)
				{
					FString Issue;
					bValid = SamplePoseLayers(Body, At, Input, Issue);
					Cached = At;
				}
				if (!bValid) { return false; }
				Frame = Body.GetSocketTransform(Name);
				return true;
			}, Error);
		}
	}

	void FDskSparring::Defaults(USkeletalMesh* Mesh, UAnimSequence* Idle, UAnimSequence* Reaction)
	{
		Template.Reset(Mesh);
		Stand.Reset(Idle);
		React.Reset(Reaction);
		Invalidate(true);
	}

	void FDskSparring::Configure(const FDreamSkillDefinition* InSkill)
	{
		Skill = {};
		if (InSkill) { Skill.SkillId = InSkill->SkillId; Skill.Hits = InSkill->Hits; }
		Invalidate();
	}

	void FDskSparring::Invalidate(bool Arrange)
	{
		bArrange |= Arrange;
		bDirty = true;
	}

	void FDskSparring::Hide()
	{
		for (auto& Handle : Bodies)
		{
			if (auto* Body = Handle.Get()) { Body->SetVisibility(false); }
		}
		States.Reset();
		Received = {};
		Outgoing.Reset();
		Incoming.Reset();
		Diagnostic.Reset();
		bCounterReady = false;
	}

	void FDskSparring::Reset()
	{
		Hide();
		for (auto& Body : Bodies) { if (Body.IsValid()) { Body->SetSkinnedAssetAndUpdate(nullptr); } }
		for (auto& Partner : Partners) { Partner = FPartner{}; }
		Count = 1;
		Active = 0;
		DelayMs = 180;
		bEnabled = bMirror = bCapsules = false;
		Template.Reset();
		Stand.Reset();
		React.Reset();
		Invalidate(true);
	}

	FVector FDskSparring::Location(int32 Index) const
	{
		const FVector2D Offset = Partners[Index].Offset;
		return Forward * Offset.X + FVector::CrossProduct(FVector::UpVector, Forward) * Offset.Y;
	}

	UPoseableMeshComponent* FDskSparring::Target() const
	{
		return bEnabled && Active >= 0 && Active < Count ? Bodies[Active].Get() : nullptr;
	}

	int32 FDskSparring::Hits() const
	{
		int32 Total = 0;
		for (const auto& State : States) { Total += State.Count; }
		return Total;
	}

	void FDskSparring::Rebuild(FPreviewScene& Scene, UPoseableMeshComponent& Hero, const FDreamSkillAction& Action, TConstArrayView<FDskPoseLayer> Input)
	{
		Hide();
		bDirty = false;
		if (!bEnabled || !Hero.GetSkinnedAsset()) { return; }
		Count = FMath::Clamp(Count, 1, Capacity);
		Active = FMath::Clamp(Active, 0, Count - 1);
		if (bArrange)
		{
			FVector Contact(0, 105, 0);
			if (Action.HitEvents.Num())
			{
				const auto& Event = Action.HitEvents[0];
				if (const auto* Hit = Skill.FindHit(Event.Hit))
				{
					const FName Point = Hit->Shape == EDreamSkillHitShape::SocketSweep ? Hit->To : Hit->Socket;
					FString Error;
					if (!Point.IsNone() && Hero.DoesSocketExist(Point) && SamplePoseLayers(Hero, Event.StartMs, Input, Error))
					{
						const auto P = Hero.GetSocketLocation(Point);
						if (P.Size2D() > 20.) { Contact = P; }
					}
				}
			}
			Forward = Contact.GetSafeNormal2D();
			const double Reach = FMath::Clamp(Contact.Size2D() + 39., 82., 1000.);
			Partners[0].Offset = { Reach, 0. };
			Partners[1].Offset = { Reach + 103., 42. };
			Partners[2].Offset = { Reach + 219., -44. };
			bArrange = false;
		}

		TArray<FDskDuelTarget> Targets;
		for (int32 I = 0; I < Count; ++I)
		{
			auto& Slot = Partners[I];
			auto* Body = Bodies[I].Get();
			if (!Body)
			{
				Body = NewObject<UPoseableMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
				Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Scene.AddComponent(Body, FTransform::Identity);
				Bodies[I] = Body;
			}
			auto* Asset = Slot.Mesh.Get();
			if (!Asset) { Asset = Template.Get(); }
			if (!Asset) { Asset = Cast<USkeletalMesh>(Hero.GetSkinnedAsset()); }
			if (Asset != Body->GetSkinnedAsset()) { Body->SetSkinnedAssetAndUpdate(Asset); }
			Body->SetWorldLocationAndRotation(Location(I), FRotator(0, (-Location(I)).Rotation().Yaw - 90., 0));
			Body->SetVisibility(true);
			Targets.Add({ Location(I) + FVector::UpVector * Slot.HalfHeight, Slot.Radius, Slot.HalfHeight });
		}
		if (!Sparring::Bake(Outgoing, Skill, Action, Hero, Input, Targets, Diagnostic)) { return; }
		if (bMirror && Target())
		{
			if (Target()->GetSkinnedAsset()->GetSkeleton() != Hero.GetSkinnedAsset()->GetSkeleton())
			{
				Diagnostic = TEXT("对练时双方需要同一骨架。");
				return;
			}
			const FDskDuelTarget Self{ FVector(0, 0, 88), 34., 88. };
			bCounterReady = Sparring::Bake(Incoming, Skill, Action, *Target(), Input, {&Self, 1}, Diagnostic);
		}
	}

	void FDskSparring::PosePartner(int32 I, TConstArrayView<FDskPoseLayer> Input, int32 Ms)
	{
		auto* Body = Bodies[I].Get();
		if (!Body) { return; }
		const auto& Slot = Partners[I];
		TArray<FDskPoseLayer> Pose;
		auto* Idle = Slot.Idle ? Slot.Idle.Get() : Stand.Get();
		if (Sparring::Compatible(*Body, Idle))
		{
			auto& Rest = Pose.AddDefaulted_GetRef();
			Rest.Layer.EndMs = MAX_int32;
			Rest.Layer.bLoop = true;
			Rest.Sequence = Idle;
		}
		if (I == Active && CanMirror() && Ms >= DelayMs)
		{
			for (const auto& Layer : Input)
			{
				if (Layer.Layer.EndMs > MAX_int32 - DelayMs) { continue; }
				auto& Copy = Pose.Add_GetRef(Layer);
				Copy.Layer.StartMs += DelayMs;
				Copy.Layer.EndMs += DelayMs;
			}
		}
		if (States.IsValidIndex(I))
		{
			Sparring::Reaction(Pose, *Body, Slot.Flinch ? Slot.Flinch.Get() : React.Get(), States[I], Ms);
		}
		FString Issue;
		if (!SamplePoseLayers(*Body, Ms, Pose, Issue) && Diagnostic.IsEmpty()) { Diagnostic = Issue; }
		if (Diagnostic.IsEmpty() && (!Sparring::Compatible(*Body, Idle) ||
			!Sparring::Compatible(*Body, Slot.Flinch ? Slot.Flinch.Get() : React.Get())))
		{
			Diagnostic = FString::Printf(TEXT("对手 %d 的待机或受击序列缺失或骨架不匹配，请在角色资源中重新绑定。"), I + 1);
		}
		Sparring::Publish(*Body);
	}

	void FDskSparring::Update(FPreviewScene& Scene, UPoseableMeshComponent& Hero, const FDreamSkillAction& Action,
		TConstArrayView<FDskPoseLayer> Input, int32 Ms)
	{
		if (!bEnabled || !Hero.GetSkinnedAsset())
		{
			if (bDirty) { Hide(); bDirty = false; }
			return;
		}
		if (bDirty) { Rebuild(Scene, Hero, Action, Input); }
		Outgoing.Sample(Ms, States);
		Received = {};
		if (CanMirror() && Ms >= DelayMs)
		{
			TArray<FDskDuelState> IncomingState;
			Incoming.Sample(Ms - DelayMs, IncomingState);
			if (IncomingState.Num())
			{
				Received = IncomingState[0];
				if (Received.Count) { Received.FirstMs += DelayMs; Received.LastMs += DelayMs; }
			}
		}
		for (int32 I = 0; I < Count; ++I) { PosePartner(I, Input, Ms); }
	}

	void FDskSparring::AddHeroReaction(UPoseableMeshComponent& Hero, TArray<FDskPoseLayer>& Pose, int32 Ms) const
	{
		Sparring::Reaction(Pose, Hero, React.Get(), Received, Ms);
	}

	void FDskSparring::Draw(FPrimitiveDrawInterface* PDI) const
	{
		if (!HasBodies()) { return; }
		for (int32 I = 0; I < Count; ++I)
		{
			const FVector Base = Location(I);
			const bool bHit = States.IsValidIndex(I) && States[I].bReacting;
			const auto Color = (bHit ? FStyleColors::AccentOrange : I == Active ? FStyleColors::AccentBlue : FStyleColors::Foreground).GetSpecifiedColor();
			DrawCircle(PDI, Base + FVector::UpVector, FVector::ForwardVector, FVector::RightVector, Color, Partners[I].Radius, 48, SDPG_World, .85f, 0.f, true);
			if (bCapsules)
			{
				const auto& P = Partners[I];
				DrawWireCapsule(PDI, Base + FVector::UpVector * P.HalfHeight, FVector::ForwardVector, FVector::RightVector,
					FVector::UpVector, Color, P.Radius, P.HalfHeight, 24, SDPG_World, .4f, 0.f, true);
			}
			if (bHit && States[I].bImpact)
			{
				PDI->DrawPoint(States[I].Point, FStyleColors::AccentYellow.GetSpecifiedColor(), 3.5f, SDPG_Foreground);
			}
		}
	}
}
