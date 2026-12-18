// Copyright DreamMoon. All Rights Reserved.

#include "DskPairPose.h"

#include "DskPoseLayers.h"
#include "DreamSkillPairMotion.h"
#include "Animation/AnimSequence.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "TwoBoneIK.h"

namespace UE::DreamSkill::Editor::PairPose
{
	static double Ramp(int32 Time, int32 Start, int32 End)
	{
		const double T = FMath::Clamp(double(Time - Start) / FMath::Max(1, End - Start), 0., 1.);
		return T * T * (3. - 2. * T);
	}

	struct FPhase
	{
		double Prepare, Reach, Hold, React, Recover, Weight;

		FPhase(const FDreamSkillAction& Action, int32 Time)
		{
			const int32 Align = Action.Markers.FindRef(TEXT("Align")), Contact = Action.Markers.FindRef(TEXT("Contact"));
			const int32 Commit = Action.Markers.FindRef(TEXT("Commit")), Release = Action.Markers.FindRef(TEXT("Release"));
			const double Enter = Ramp(Time, 0, Align);
			Reach = Ramp(Time, Align, Contact);
			Hold = Ramp(Time, Contact, Commit);
			React = Ramp(Time, Commit, Release);
			Recover = Ramp(Time, Release, Action.DurationMs);
			Prepare = Enter * (1. - Reach);
			Weight = Reach * (1. - React);
		}
	};

	// Work in one shared world for constraints. Publish rotations in parent space only,
	// preserving the imported limb lengths even for an unreachable effector.
	struct FActorPose
	{
		const FDskPairSource& Source;
		UPoseableMeshComponent& Body;
		const FReferenceSkeleton& Ref;
		FVector Forward, Side;
		int32 Pelvis, Spine, Contact;

		FActorPose(const FDskPairSource& Input, UPoseableMeshComponent& Component, FVector Facing, FName Bone)
			: Source(Input), Body(Component), Ref(Input.Mesh->GetRefSkeleton()), Forward(Facing),
			Side(FVector::CrossProduct(FVector::UpVector, Facing)), Pelvis(Ref.FindBoneIndex(TEXT("pelvis"))),
			Spine(Ref.FindBoneIndex(TEXT("spine_01"))), Contact(Ref.FindBoneIndex(Bone))
		{
		}

		bool HasChain(int32 End) const
		{
			return End > 0 && Ref.GetParentIndex(End) > 0 && Ref.GetParentIndex(Ref.GetParentIndex(End)) > 0;
		}

		FTransform World(int32 Bone, bool bRest = false) const
		{
			const auto& Local = bRest ? Ref.GetRefBonePose() : Body.BoneSpaceTransforms;
			FTransform Out = FTransform::Identity;
			for (int32 I = Bone; I != INDEX_NONE; I = Ref.GetParentIndex(I)) { Out *= Local[I]; }
			return Out * Source.World;
		}

		FTransform Read(int32 Bone) const
		{
			return Body.GetComponentSpaceTransforms()[Bone] * Body.GetComponentTransform();
		}

		void Rotate(int32 Bone, FQuat WorldRotation)
		{
			const FQuat Parent = World(Ref.GetParentIndex(Bone)).GetRotation();
			Body.BoneSpaceTransforms[Bone].SetRotation((Parent.Inverse() * WorldRotation).GetNormalized());
		}

		void Shift(int32 Bone, FVector Offset)
		{
			Body.BoneSpaceTransforms[Bone].AddToTranslation(World(Ref.GetParentIndex(Bone)).InverseTransformVector(Offset));
		}

		FQuat Grip(int32 Hand) const
		{
			const auto Rest = World(Hand, true);
			const auto Axis = (Rest.GetLocation() - World(Ref.GetParentIndex(Hand), true).GetLocation()).GetSafeNormal();
			return (FQuat::FindBetweenNormals(Axis, Forward) * Rest.GetRotation()).GetNormalized();
		}

		void Solve(int32 End, FVector Goal, FVector Pole, const FQuat& Rotation, double Alpha = 1.)
		{
			if (Alpha <= 0.) { return; }
			const int32 Mid = Ref.GetParentIndex(End), Base = Ref.GetParentIndex(Mid);
			FTransform Upper = World(Base), Lower = World(Mid), Tip = World(End);
			const auto Target = FMath::Lerp(Tip.GetLocation(), Goal, Alpha);
			const auto Aim = FQuat::Slerp(Tip.GetRotation(), Rotation, Alpha);
			AnimationCore::SolveTwoBoneIK(Upper, Lower, Tip, Pole, Target, false, 1., 1.);
			Rotate(Base, Upper.GetRotation());
			Rotate(Mid, Lower.GetRotation());
			Rotate(End, Aim);
		}

		bool BasePose(int32 Time, int32 Duration, FVector Entry, FString& Error)
		{
			if (Body.GetSkinnedAsset() != Source.Mesh) { Body.SetSkinnedAssetAndUpdate(Source.Mesh); }
			Body.SetWorldTransform(Source.World);
			FDskPoseLayer Layer;
			Layer.Layer.Channel = TEXT("Body");
			Layer.Layer.Sync = EDreamSkillSync::Normalized;
			Layer.Layer.EndMs = Duration;
			Layer.Sequence = Source.Sequence;
			const TConstArrayView<FDskPoseLayer> Layers(&Layer, Source.Sequence ? 1 : 0);
			if (!SamplePoseLayers(Body, FMath::Min(Time, Duration - 1), Layers, Error)) { return false; }
			// The pair owns travel. Never apply a source clip's root trajectory a second time.
			Body.BoneSpaceTransforms[0] = Ref.GetRefBonePose()[0];
			Shift(0, Entry);
			return true;
		}

		void Shape(const FPhase& P, bool bHero, bool bRescue, bool bCapture, FVector Target)
		{
			const int32 Left = Ref.FindBoneIndex(TEXT("foot_l")), Right = Ref.FindBoneIndex(TEXT("foot_r"));
			const FTransform L = World(Left), R = World(Right);
			const FVector Up = FVector::UpVector;
			const double Push = P.Weight, Recoil = P.React * (1. - P.Recover), Pull = P.Hold * Push;
			double Advance, Drop, Lean, Twist;
			if (bHero && bRescue)
			{
				Advance = 6. * Push - 10. * Pull;
				Drop = 12. * P.Prepare + 22. * Push - 17. * Pull;
				Lean = 12. * Push - 21. * Pull;
				Twist = -11. * Push;
			}
			else if (bHero && bCapture)
			{
				// Catch with an extended arm, then sink into the rear leg as the partner is drawn in.
				Advance = 12. * Push - 10. * Pull;
				Drop = 5. * P.Prepare + 12. * Push + 21. * Pull;
				Lean = 7. * Push - 18. * Pull;
				Twist = 12. * P.Prepare - 28. * Push + 9. * Pull;
			}
			else if (bHero)
			{
				// Side-on thrust. Lead with the shoulder instead of pushing the face into the target.
				Advance = -6. * P.Prepare + 11. * Push;
				Drop = 12. * P.Prepare + 11. * Push;
				Lean = -8. * P.Prepare + 5. * Push;
				Twist = 26. * P.Prepare - 46. * Push;
			}
			else if (bRescue)
			{
				Advance = 4. * Push;
				Drop = 48. * (1. - P.Hold) + 14. * Push;
				Lean = 14. * (1. - P.Hold) - 4. * Push;
				Twist = 12. * Push;
			}
			else if (bCapture)
			{
				Advance = 5. * Push + 11. * Pull;
				Drop = 7. * Push + 9. * Pull + 18. * Recoil;
				Lean = 7. * Push + 5. * Pull + 20. * Recoil;
				Twist = -12. * Push + 44. * Pull + 19. * Recoil;
			}
			else
			{
				Advance = 4. * Push - 12. * Recoil;
				Drop = 4. * Push + 24. * Recoil;
				Lean = 4. * Push - 17. * Recoil;
				Twist = -12. * Pull - 25. * Recoil;
			}
			Shift(Pelvis, Forward * Advance - Up * Drop);
			Rotate(Spine, FQuat(Up, FMath::DegreesToRadians(Twist)) * FQuat(Side, FMath::DegreesToRadians(Lean)) * World(Spine).GetRotation());
			// Keep the thoracic contact pivot in place while opening the silhouette above it.
			const int32 ChestBone = Ref.FindBoneIndex(TEXT("spine_04"));
			const int32 Neck = Ref.FindBoneIndex(TEXT("neck_01"));
			const double Arch = bHero ? -6. * Push : bRescue ? -7. * Push : bCapture ? -10. * Push : -12. * Push - 11. * Pull;
			const double Bank = bHero ? 7. * Push : bCapture ? 17. * Pull : -9. * Pull;
			if (ChestBone > 0)
			{
				Rotate(ChestBone, FQuat(Forward, FMath::DegreesToRadians(Bank)) * FQuat(Side, FMath::DegreesToRadians(Arch))
					* World(ChestBone).GetRotation());
			}
			if (Neck > 0)
			{
				const double Nod = bHero ? 4. * Push : bCapture ? 7. * Pull : -7. * Pull;
				Rotate(Neck, FQuat(Up, FMath::DegreesToRadians(-Twist * .65)) * FQuat(Side, FMath::DegreesToRadians(Nod))
					* World(Neck).GetRotation());
			}

			if (bHero && Push > 0)
			{
				const int32 Elbow = Ref.GetParentIndex(Contact), Shoulder = Ref.GetParentIndex(Elbow);
				const FVector S = World(Shoulder).GetLocation(), E = World(Elbow).GetLocation();
				const double Span = FVector::Distance(S, E) + FVector::Distance(E, World(Contact).GetLocation());
				const FVector Delta = Target - S;
				const double Correction = FMath::Clamp(Delta.Size() - Span + 1.5, 0., 16.) * Push;
				Shift(Pelvis, Delta.GetSafeNormal() * Correction);
			}

			// Preserve support points through the crouch. The lead foot plants ahead during the lunge.
			if (HasChain(Left) && HasChain(Right))
			{
				const double Step = bHero ? 19. * (P.Prepare + Push) : bRescue ? 12. * (1. - P.Hold) : bCapture ? 13. * Pull : 0.;
				const double Trail = bHero ? (bCapture ? -17. * Pull : -7. * Push) : bRescue ? -21. * (1. - P.Hold) : 0.;
				const FVector Knee = World(Pelvis).GetLocation() + Forward * 60.;
				Solve(Left, L.GetLocation() + Forward * Step, Knee - Side * 18., L.GetRotation());
				Solve(Right, R.GetLocation() + Forward * Trail, Knee + Side * 18., R.GetRotation());
			}
			const FVector Chest = World(Spine).GetLocation() + Up * 20.;
			for (int32 Sign : {-1, 1})
			{
				const int32 Hand = Ref.FindBoneIndex(Sign < 0 ? TEXT("hand_l") : TEXT("hand_r"));
				if (!HasChain(Hand)) { continue; }
				const FVector Outer = Side * double(Sign);
				const double Windup = bHero && Hand == Contact ? P.Prepare : 0.;
				FVector Guard = Chest + Outer * (19. + 10. * Windup) + Forward * (24. - 25. * Windup)
					+ Up * (14. * Windup - 10. * Recoil);
				if (!bRescue && !bHero)
				{
					Guard += (Outer * (bCapture ? 9. : 24.) - Forward * (bCapture ? 49. : 34.) + Up * (Sign * 12.)) * Pull;
				}
				else if (bHero && Hand != Contact)
				{
					Guard += bCapture ? (Forward * 25. + Up * 14.) * Pull : (Outer * 22. - Forward * 45.) * Push;
				}
				Solve(Hand, Guard, Chest + Outer * 62. - Up * 45., Grip(Hand),
					Source.Sequence ? 0.45 + 0.5 * FMath::Max(Windup, Push) : 1.);
			}
		}
	};
}

namespace UE::DreamSkill::Editor
{
	FVector PairEntryOffset(const FDreamSkillAction& Action, int32 AtMs, const FDskPairSource& A, const FDskPairSource& B)
	{
		const int32 Start = Action.Markers.FindRef(TEXT("Contact")), End = Action.Markers.FindRef(TEXT("Commit"));
		if (End <= Start || AtMs <= Start) { return FVector::ZeroVector; }
		const float Alpha = FMath::Min(1.f, float(AtMs - Start) / (End - Start));
		return FDreamSkillPairMotion::Travel(A.World, B.World, Action.Pair) * Alpha;
	}

	bool SamplePairPose(const FDreamSkillAction& Action, int32 AtMs, const FDskPairSource& A, const FDskPairSource& B,
		UPoseableMeshComponent& BodyA, UPoseableMeshComponent& BodyB, FDskPairResult& Result, FString& Error, int32 HeroMs, int32 PartnerMs)
	{
		using namespace PairPose;
		Error.Reset();
		Result = {};
		const auto& Pair = Action.Pair;
		if (!Pair.bEnabled || &BodyA == &BodyB) { Error = TEXT("请指定双人动作与两个独立的预览组件。"); return false; }
		if (!Pair.Validate(Action, Error)) { return false; }
		for (const auto* Source : {&A, &B})
		{
			if (!IsValid(Source->Mesh) || !Source->Mesh->GetSkeleton() || !Source->World.IsValid() || Source->World.GetScale3D().GetMin() <= 0
				|| (Source->Sequence && (!IsValid(Source->Sequence) || Source->Sequence->GetSkeleton() != Source->Mesh->GetSkeleton()
					|| Source->Sequence->GetAdditiveAnimType() != AAT_None)))
			{
				Error = TEXT("请使用正比例、带骨架的网格和同骨架非叠加序列。");
				return false;
			}
		}
		const FVector Direction = (B.World.GetLocation() - A.World.GetLocation()).GetSafeNormal2D();
		if (Direction.IsNearlyZero()) { Error = TEXT("双方不能在同一水平位置。"); return false; }
		FActorPose Hero(A, BodyA, Direction, Pair.FromBone), Partner(B, BodyB, -Direction, Pair.ToBone);
		const bool bHands = Pair.ToBone == TEXT("hand_l") || Pair.ToBone == TEXT("hand_r");
		if (Hero.Pelvis < 0 || Partner.Pelvis < 0 || Hero.Spine < 0 || Partner.Spine < 0 ||
			!Hero.HasChain(Hero.Contact) || Partner.Contact < 0 || (bHands && !Partner.HasChain(Partner.Contact)))
		{
			Error = FString::Printf(TEXT("需要 pelvis、spine_01、接触骨骼 %s / %s 及完整的手臂骨链。"), *Pair.FromBone.ToString(), *Pair.ToBone.ToString());
			return false;
		}
		HeroMs = FMath::Clamp(HeroMs < 0 ? AtMs : HeroMs, 0, Action.DurationMs);
		PartnerMs = FMath::Clamp(PartnerMs < 0 ? AtMs : PartnerMs, 0, Action.DurationMs);
		const bool bRescue = Pair.Effect == TEXT("Rescue"), bCapture = Pair.Effect == TEXT("Capture");
		auto PosePartner = [&](int32 Time)
		{
			const FVector Offset = PairEntryOffset(Action, Time, A, B);
			if (!Partner.BasePose(Time, Action.DurationMs, Offset, Error)) { return false; }
			const FPhase P(Action, Time);
			Partner.Shape(P, false, bRescue, bCapture, FVector::ZeroVector);
			if (bHands)
			{
				const FVector Mid = (A.World.GetLocation() + B.World.GetLocation()) * .5 + Offset;
				const FVector Goal = Mid + FVector::UpVector * (88. + 46. * P.Hold) + Hero.Side * 14.;
				const FVector Pole = Partner.World(Partner.Spine).GetLocation() + Hero.Side * 60. - FVector::UpVector * 20.;
				Partner.Solve(Partner.Contact, Goal, Pole, Partner.Grip(Partner.Contact), P.Weight);
			}
			BodyB.RefreshBoneTransforms();
			return true;
		};

		// Evaluate both halves at the hero's instant first. A frozen hero must not chase a moving partner.
		if (!PosePartner(HeroMs) || !Hero.BasePose(HeroMs, Action.DurationMs, PairEntryOffset(Action, HeroMs, A, B), Error)) { return false; }
		const FPhase Phase(Action, HeroMs);
		const FTransform Target = Partner.Read(Partner.Contact);
		const FQuat Seat = bHands ? Partner.Grip(Partner.Contact) : Partner.World(Partner.Contact, true).GetRotation();
		const FQuat Grip = Seat.Inverse() * Hero.Grip(Hero.Contact);
		Hero.Shape(Phase, true, bRescue, bCapture, Target.GetLocation());
		Result.BeforeIK = Hero.World(Hero.Contact).GetLocation();
		const double Side = Pair.FromBone == TEXT("hand_l") ? -1. : 1.;
		const FVector Pole = Hero.World(Hero.Spine).GetLocation() + Hero.Side * (60. * Side) - FVector::UpVector * 30.;
		Hero.Solve(Hero.Contact, Target.GetLocation(), Pole, (Target.GetRotation() * Grip).GetNormalized(), Phase.Weight);
		BodyA.RefreshBoneTransforms();
		if (PartnerMs != HeroMs && !PosePartner(PartnerMs)) { return false; }
		Result.HeroRoot = Hero.Read(0).GetLocation();
		Result.PartnerRoot = Partner.Read(0).GetLocation();
		Result.From = Hero.Read(Hero.Contact);
		Result.To = Partner.Read(Partner.Contact);
		Result.To.SetRotation((Result.To.GetRotation() * Grip).GetNormalized());
		if (!Result.From.IsValid() || !Result.To.IsValid()) { Error = TEXT("配对姿势产生无效变换。"); return false; }
		Result.DistanceCm = float(FVector::Distance(Result.From.GetLocation(), Result.To.GetLocation()));
		Result.AngleDeg = float(FMath::RadiansToDegrees(Result.From.GetRotation().AngularDistance(Result.To.GetRotation())));
		Result.Weight = float(Phase.Weight);
		Result.bReachable = Result.DistanceCm <= 5.f && Result.AngleDeg <= 5.f;
		return true;
	}
}
