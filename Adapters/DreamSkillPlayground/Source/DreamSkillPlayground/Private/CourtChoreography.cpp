// Copyright DreamMoon. All Rights Reserved.

#include "CourtChoreography.h"
#include "DreamCourt.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimNodeBase.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"

namespace UE::GlassCourt
{
namespace Choreography
{
	// Centimetres above the mesh origin. Each performer faces their own +X.
	// Aim is a point on the blade, so both hands and both weapon types share a contact.
	struct FBeat
	{
		float Time;
		FVector Hips;
		float Lean, Turn, Chin;
		FVector Grip, Aim, OffHand;
	};

	static const FBeat LastWord[] =
	{
		{   0, { 0, 0, -6},  6,  10,  -4, {20, 27,102}, { 55,-44,133}, {26,-29,125}},
		{ 210, {-7, 4,-17}, 13,  36,   2, { 9, 35, 95}, {-53, 62, 64}, {41,-17,136}},
		{ 450, {-5, 3,-13},  4,  26,  -6, { 3, 47,128}, {-30, 96,190}, {36,-13,145}},
		{ 630, { 8, 0,-13}, 10, -15,  -1, {40, 24,116}, { 68,  9,146}, {29,-31,136}},
		{ 704, { 6, 0,-15}, 11, -11,  -3, {38, 26,113}, { 68,  9,146}, {31,-29,131}},
		{ 802, { 1, 1,-20}, 13,  18,   2, {15, 31, 95}, { 94, 21,111}, {34,-28,131}},
		{ 890, {16, 1,-20}, 19, -31,   5, {64, 15,111}, {122,  0,131}, {-8,-49,112}},
		{ 947, {17, 1,-21}, 20, -34,   5, {67, 13,112}, {122,  0,131}, {-9,-52,109}},
		{1085, { 9, 1,-13},  9, -20,  -2, {42, 41,149}, { 72, 90,214}, { 4,-45,108}},
		{1260, {-2, 0, -9},  2,  16, -11, { 0, 45,108}, {-66, 90, 58}, {28,-19,117}},
		{1460, { 0, 0, -5},  4,   8,  -7, {21, 27,105}, { 56,-44,135}, {27,-25,119}}
	};

	static const FBeat Regent[] =
	{
		{   0, {  0, 0, -6},  9,   7,  -7, {22, 25,106}, { 62,-42,131}, {22,-26,122}},
		{ 210, { -4, 0,-13}, 23,  14, -19, {19, 39, 83}, { 63, 77, 34}, {28, -9,110}},
		{ 450, { -1, 0,-11}, 12,  18,   2, {19, 37,128}, { 43, 63,201}, {34,-25,129}},
		{ 630, {  5, 0,-14}, 10, -14,   0, {30, 23,115}, { 54, -9,146}, {34,-28,139}},
		{ 704, {  1, 1,-17},  6, -10,   8, {26, 26,110}, { 54, -9,146}, {28,-33,144}},
		{ 802, { -6, 1,-13}, -9,  25,  11, { 0, 53,146}, {-14, 95,211}, {23,-49,134}},
		{ 890, { -2, 1,-12},  2,  20,  -8, { 1, 55,130}, {-42,111,173}, {25,-39,118}},
		{ 972, {-10, 3,-16},-23,  26,  23, {-9, 63,127}, {-69,123,145}, {15,-49,136}},
		{1100, { -9, 2,-32}, 14,  16, -18, { 0, 43, 70}, {-52, 98, 22}, {24, -8, 96}},
		{1210, { -8, 2,-42}, 34, -12, -22, {21, 34, 46}, { 83, 76, 18}, {27, -7, 83}},
		{1260, { -8, 2,-43}, 35, -13, -22, {22, 33, 45}, { 83, 76, 18}, {27, -7, 82}}
	};

	static const FBeat Zenith[] =
	{
		{   0, { 0, 0, -7},  7,  10,  -6, {21, 28,103}, { 57,-44,131}, {24,-23,122}},
		{ 355, {-6, 3,-21}, 16,  34, -17, {12, 27, 87}, {-56, 52, 67}, {33,-14,110}},
		{ 560, {-4, 4,-19}, 14,  36, -15, { 8, 39, 95}, {-39, 98, 72}, {36,-12,126}},
		{ 960, { 0, 2,-11},  5,  15,   2, {25, 52,131}, { 46,126,175}, {39,-33,145}},
		{1270, { 3, 0, -9}, -2,  -8,  11, {34, 24,148}, { 59, 41,231}, {37,-21,159}},
		{1450, { 3, 0, -8}, -4, -16,   9, {31,  9,153}, { 32,  8,247}, {32, -8,148}},
		{1810, { 2, 0, -9}, -7, -12,  15, {29, 11,164}, { 22, 11,260}, {28,-14,156}},
		{2140, {-5, 3,-18}, -9,  17,   6, {10, 32,179}, {-58, 60,241}, {42,-28,133}},
		{2305, {-6, 4,-23}, -5,  27,  -3, { 5, 44,177}, {-70, 79,209}, {43,-34,121}},
		{2380, { 6, 2,-19},  9, -12,   0, {47, 31,161}, {102, 58,231}, {20,-47,107}},
		{2420, {15, 0,-24}, 23, -31,   5, {69, 15,112}, {167,-12,102}, {-7,-51,109}},
		{2550, {16, 0,-26}, 27, -40,   3, {57, -6, 78}, {128,-54, 39}, {-9,-45,124}},
		{2680, {14, 0,-25}, 25, -35,   1, {57, -3, 79}, {131,-49, 38}, {-8,-42,120}},
		{2930, { 4, 0,-16}, 12, -12,  -7, {31, 47,101}, { 61,124, 52}, {12,-36,103}},
		{3100, {-1, 0, -9},  4,  14, -11, { 8, 36,109}, {-61, 82, 74}, {29,-20,115}},
		{3300, { 0, 0, -6},  4,   7,  -7, {21, 27,105}, { 56,-44,135}, {27,-25,119}}
	};

	struct FPerformance
	{
		FBeat Beat{};
		FVector Axis = FVector::ZeroVector;
		float Weight = 0;
		bool bLance = false;
		bool bReceiver = false;
	};

	static FPerformance Sample(const ADreamCourtFighter& Fighter)
	{
		const bool Receiver = Fighter.bCaught && Fighter.Partner && Fighter.Partner->Move == TEXT("Execute");
		const bool SuperMove = Fighter.Move == TEXT("Ultimate");
		if (!Receiver && !SuperMove && Fighter.Move != TEXT("Execute")) { return {}; }

		const float T = Receiver ? Fighter.Partner->Local : Fighter.Local;
		const auto Keys = Receiver ? MakeArrayView(Regent) : SuperMove ? MakeArrayView(Zenith) : MakeArrayView(LastWord);
		int32 I = 1;
		while (I+1 < Keys.Num() && T > Keys[I].Time) { ++I; }
		const FBeat& A = Keys[I-1];
		const FBeat& B = Keys[I];
		const float U = FMath::SmoothStep(A.Time, B.Time, T);
		FPerformance P;
		P.Beat = {T, FMath::Lerp(A.Hips,B.Hips,U), FMath::Lerp(A.Lean,B.Lean,U),
			FMath::Lerp(A.Turn,B.Turn,U), FMath::Lerp(A.Chin,B.Chin,U), FMath::Lerp(A.Grip,B.Grip,U),
			FMath::Lerp(A.Aim,B.Aim,U), FMath::Lerp(A.OffHand,B.OffHand,U)};
		P.bReceiver = Receiver;
		P.bLance = Fighter.bLance;
		P.Weight = FMath::SmoothStep(0.f, SuperMove ? 270.f : 150.f,T) *
			(1.f-FMath::SmoothStep(Keys.Last().Time - (Receiver ? 165.f : 200.f), Keys.Last().Time, T));

		// A polearm leads with the left hand. Pull its rear grip back and out so the
		// leading hand can actually reach the shaft, even at full extension.
		auto RearGrip = [&P](FVector Grip)
		{
			if (P.bLance)
			{
				Grip.X = FMath::Min(Grip.X, 20.);
				Grip.Y = FMath::Clamp(Grip.Y, 12., 31.);
				Grip.Z = FMath::Clamp(Grip.Z - 12., 92., 144.);
			}
			return Grip;
		};
		P.Beat.Grip = FMath::Lerp(RearGrip(A.Grip),RearGrip(B.Grip),U);
		if (A.Aim.Equals(B.Aim))
		{
			// Keep a fixed bind or strike point throughout the held beat.
			P.Axis = (A.Aim-P.Beat.Grip).GetSafeNormal();
		}
		else
		{
			// During a flourish the two aim points can pass close to the grip.
			// Interpolate the direction on the sphere to avoid a one-frame reversal.
			const FVector From = (A.Aim-RearGrip(A.Grip)).GetSafeNormal();
			const FVector To = (B.Aim-RearGrip(B.Grip)).GetSafeNormal();
			const FQuat Arc = FQuat::FindBetweenNormals(From,To);
			P.Axis = FQuat::Slerp(FQuat::Identity, Arc, U).RotateVector(From);
		}
		return P;
	}

	// Work on a fresh reference pose to keep the joins independent of the source
	// montage. Only the named chains blend into the evaluated pose. The slot still
	// owns fingers, curves, attributes and all root-motion extraction.
	struct FSolver
	{
		using FBone = FCompactPoseBoneIndex;
		FCompactPose Target;
		TArray<FBone,TInlineAllocator<32>> Driven;
		const FQuat ToActor = FRotator(0,-90,0).Quaternion();

		FBone Find(FName Name) const
		{
			const auto& Bones = Target.GetBoneContainer();
			return Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Bones.GetPoseBoneIndexForBoneName(Name)));
		}

		FTransform At(FBone Bone) const
		{
			FTransform Result = FTransform::Identity;
			for (; Bone.IsValid(); Bone = Target.GetParentBoneIndex(Bone)) { Result *= Target[Bone]; }
			return Result * FTransform(ToActor);
		}

		void SetRotation(FBone Bone, const FQuat& Rotation)
		{
			const FQuat Parent = At(Target.GetParentBoneIndex(Bone)).GetRotation();
			Target[Bone].SetRotation((Parent.Inverse() * Rotation).GetNormalized());
			Driven.Add(Bone);
		}

		void Turn(FName Name, double Pitch, double Yaw, double Roll = 0)
		{
			const FBone Bone = Find(Name);
			if (Bone.IsValid())
			{
				SetRotation(Bone, FRotator(Pitch,Yaw,Roll).Quaternion() * At(Bone).GetRotation());
			}
		}

		// Analytic two-link solve with a separate pole for each side. Align the
		// hinge plane as well as the segment, preserving bind length and twist.
		void Reach(FName EndName, const FVector& Goal, const FVector& Pole, bool bFoot)
		{
			const FBone End = Find(EndName);
			if (!End.IsValid()) { return; }
			const FBone Mid = Target.GetParentBoneIndex(End);
			if (!Mid.IsValid()) { return; }
			const FBone Start = Target.GetParentBoneIndex(Mid);
			if (!Start.IsValid()) { return; }

			const FTransform Base = At(Start), Joint = At(Mid), Tip = At(End);
			const FVector Root = Base.GetLocation();
			const FVector First = Joint.GetLocation()-Root;
			const FVector Second = Tip.GetLocation()-Joint.GetLocation();
			const double A = First.Size(), B = Second.Size();
			if (FMath::Min(A,B) < 1.) { return; }

			const FVector ToGoal = Goal-Root;
			const FVector Dir = ToGoal.GetSafeNormal(UE_SMALL_NUMBER,FVector::ForwardVector);
			const double D = FMath::Clamp(ToGoal.Size(), FMath::Abs(A-B)+.15, A+B-.15);
			const double Along = (A*A-B*B+D*D)/(2.*D);
			const double Height = FMath::Sqrt(FMath::Max(0.,A*A-Along*Along));
			const FVector Across = FVector::VectorPlaneProject(Pole,Dir).GetSafeNormal();
			if (Across.IsNearlyZero()) { return; }
			const FVector Upper = Dir*Along + Across*Height;
			const FVector Lower = Dir*D - Upper;
			const FVector OldNormal = (First ^ Second).GetSafeNormal(UE_SMALL_NUMBER,
				((bFoot ? FVector::ForwardVector : -FVector::ForwardVector) ^ Second).GetSafeNormal());
			const FVector NewNormal = (Across ^ Dir).GetSafeNormal();
			auto Frame = [](const FVector& X, const FVector& Z) { return FRotationMatrix::MakeFromXZ(X,Z).ToQuat(); };
			const FQuat Swing = Frame(Upper,NewNormal) * Frame(First,OldNormal).Inverse();
			const FQuat Bend = Frame(Lower,NewNormal) * Frame(Second,OldNormal).Inverse();
			SetRotation(Start, Swing * Base.GetRotation());
			SetRotation(Mid, Bend * Joint.GetRotation());
			// Keep the sole parallel to the arena while the leg folds.
			if (bFoot) { SetRotation(End, Tip.GetRotation()); }
			else { SetRotation(End, Bend * Tip.GetRotation()); }
		}

		void Apply(FCompactPose& Output, const FPerformance& P)
		{
			Target.ResetToRefPose(Output.GetBoneContainer());
			const FBone Pelvis = Find(TEXT("pelvis"));
			if (!Pelvis.IsValid()) { return; }
			const FBeat& K = P.Beat;
			const float Width = P.bReceiver ? 17.f : 29.f;
			const FBone Left = Find(TEXT("foot_l")), Right = Find(TEXT("foot_r"));
			if (!Left.IsValid() || !Right.IsValid()) { return; }
			const FVector Lead = At(Left).GetLocation()+FVector(Width,-6,0);
			const FVector Rear = At(Right).GetLocation()+FVector(-Width,8,0);
			const FQuat Parent = At(Target.GetParentBoneIndex(Pelvis)).GetRotation();
			Target[Pelvis].AddToTranslation(Parent.UnrotateVector(K.Hips));
			Driven.Add(Pelvis);
			Reach(TEXT("foot_l"), Lead, FVector(1,-.36,0), true);
			Reach(TEXT("foot_r"), Rear, FVector(1,.64,0), true);

			Turn(TEXT("spine_01"), -K.Lean*.38, K.Turn*.18);
			Turn(TEXT("spine_02"), -K.Lean*.29, K.Turn*.21);
			Turn(TEXT("spine_03"), -K.Lean*.18, K.Turn*.23);
			Turn(TEXT("spine_04"), -K.Lean*.10, K.Turn*.20);
			Turn(TEXT("spine_05"), -K.Lean*.05, K.Turn*.18);
			const double LookUp = K.Chin + K.Lean*(P.bReceiver ? .40 : .83);
			Turn(TEXT("neck_01"), LookUp*.48, -K.Turn*.37);
			Turn(TEXT("neck_02"), LookUp*.18, -K.Turn*.16);
			Turn(TEXT("head"), LookUp*.34, -K.Turn*.31, K.Turn*.12);

			// Include the shoulder girdle in the solved chain. A montage-driven
			// clavicle would move the wrist after the elbow had been solved.
			Turn(TEXT("clavicle_r"), 0, -6, -FMath::Clamp((K.Grip.Z-125.)*.24,0.,14.));
			Turn(TEXT("clavicle_l"), 0, 6);

			const FVector RightPole(-.6,1,-1);
			const FVector LeftPole(-.6,-1,-1);
			Reach(TEXT("hand_r"), K.Grip, RightPole, false);
			FVector Free = K.OffHand;
			if (P.bLance)
			{
				// Let go during the backswing, then slide onto the shaft for the
				// bind, thrust and vertical charge, without dragging a hand through the torso.
				const FBone Hand = Find(TEXT("hand_r"));
				if (Hand.IsValid())
				{
					const FVector FrontGrip = At(Hand).GetLocation()+P.Axis*34.;
					const double Hold = FMath::SmoothStep(4.,22.,FrontGrip.X) *
						(1.-FMath::SmoothStep(20.,35.,FrontGrip.Y));
					Free = FMath::Lerp(Free, FrontGrip, Hold);
				}
			}
			Reach(TEXT("hand_l"), Free, LeftPole, false);
			for (FBone Bone : Driven) { Output[Bone].BlendWith(Target[Bone],P.Weight); }
		}
	};

	// DreamRealm copies local transforms. Solve before the mesh builds component
	// transforms so the real actor and visual proxy consume the same local pose.
	struct FProxy final : FAnimInstanceProxy
	{
		explicit FProxy(UAnimInstance* Instance) : FAnimInstanceProxy(Instance) {}

		FPerformance Performance;

		virtual void PreEvaluateAnimation(UAnimInstance* Instance) override
		{
			FAnimInstanceProxy::PreEvaluateAnimation(Instance);
			const auto* Fighter = Cast<ADreamCourtFighter>(Instance->GetOwningActor());
			Performance = Fighter ? Sample(*Fighter) : FPerformance();
		}

		virtual bool Evaluate_WithRoot(FPoseContext& Output, FAnimNode_Base* Node) override
		{
			if (!Node || Node != GetRootNode() || Performance.Weight <= 0) { return false; }
			EvaluateAnimationNode_WithRoot(Output,Node);
			FSolver Solver;
			Solver.Apply(Output.Pose,Performance);
			return true;
		}

		virtual void PostEvaluate(UAnimInstance* Instance) override
		{
			FAnimInstanceProxy::PostEvaluate(Instance);
			if (Performance.Axis.IsNearlyZero()) { return; }
			auto* Fighter = Cast<ADreamCourtFighter>(Instance->GetOwningActor());
			if (!Fighter || !Fighter->Weapon) { return; }
			const auto* Mesh = Fighter->GetMesh();
			const int32 Hand = Mesh->GetBoneIndex(TEXT("hand_r"));
			// The public socket still holds the previous frame until FinalizeBoneTransform.
			const auto& Next = Mesh->GetEditableComponentSpaceTransforms();
			if (!Next.IsValidIndex(Hand) || Fighter->Weapon->GetAttachParent()!=Mesh) { return; }
			const FQuat ToHand = (Next[Hand].GetRotation().Inverse() * Mesh->GetRelativeRotation().Quaternion().Inverse());
			const FVector Axis = ToHand.RotateVector(Performance.Axis);
			const FQuat Blade = FRotationMatrix::MakeFromZY(Axis,ToHand.RotateVector(FVector::RightVector)).ToQuat();
			Fighter->Weapon->SetRelativeLocationAndRotation(Axis*(Performance.bLance ? 49. : 46.),Blade);
		}
	};
}

FAnimInstanceProxy* CreatePoseProxy(UAnimInstance* Instance)
{
	return new Choreography::FProxy(Instance);
}

FVector WeaponAxis(const ADreamCourtFighter& Fighter)
{
	return Fighter.GetActorQuat().RotateVector(Choreography::Sample(Fighter).Axis);
}
}
