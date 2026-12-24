// Copyright DreamMoon. All Rights Reserved.

#include "DskRigViewport.h"
#include "DskCameraPreview.h"
#include "DreamSkillCameraSampler.h"
#include "DreamSkillDefinition.h"
#include "Components/SkinnedMeshComponent.h"
#include "Input/Events.h"
#include "Layout/Geometry.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneView.h"
#include "Styling/StyleColors.h"

namespace UE::DreamSkill::Editor
{
	void FDskRigViewport::Configure(const FDreamSkillAction& Action, FString Fingerprint)
	{
		DragIndex = SampleMs = INDEX_NONE;
		Revision = MoveTemp(Fingerprint);
		Rig = Action.CameraRig;
		Roles = Action.Roles;
		Error.Reset();
		Path.Reset();
		Points.Reset();
		Hits.Reset();
		Select(Selected);
	}

	void FDskRigViewport::Select(FName Id)
	{
		if (Dragging() && Id != Selected) { return; }
		Selected = Rig.Keys.ContainsByPredicate([Id](const auto& Key) { return Key.Id == Id; }) ? Id : NAME_None;
	}

	bool FDskRigViewport::Basis(FTransform& OutAnchor, FTransform& OutTarget) const
	{
		if (!Enabled() || SampleMs < 0 || Dragging()) { return false; }
		OutAnchor = Anchor;
		OutTarget = Rig.LookAt.IsNone() ? FTransform::Identity : Target;
		return true;
	}

	bool FDskRigViewport::Resolve(const USkinnedMeshComponent* Body, const USkinnedMeshComponent* Partner, FName Role,
		FTransform& Out, const FDskCameraPreview* Frames)
	{
		const FName* Alias = Roles.Find(Role);
		const FName Name = Alias ? *Alias : (Frames ? Frames->RoleSymbol(Role) : Role);
		const bool bTarget = Name == TEXT("Target") || Name == TEXT("Enemy")
			|| (Name == TEXT("TargetOrSelf") && IsValid(Partner));
		const auto* Subject = bTarget ? Partner : Body;
		if (IsValid(Subject) && Subject->GetSkinnedAsset())
		{
			if (Name == TEXT("Self") || Name == TEXT("TargetOrSelf") || bTarget)
			{
				Out = Frames ? Frames->ActorFrame(Subject, bTarget) : Subject->GetComponentTransform();
				return true;
			}
			FString Socket = Name.ToString();
			if (Socket.RemoveFromStart(TEXT("Socket(Self,")) && Socket.RemoveFromEnd(TEXT(")"))) { Socket.TrimStartAndEndInline(); }
			if (Subject->DoesSocketExist(FName(*Socket)))
			{
				Out = Subject->GetSocketTransform(FName(*Socket), RTS_World);
				return true;
			}
		}
		Error = TEXT("缺少摄影机角色或挂点    ") + Role.ToString();
		return false;
	}

	bool FDskRigViewport::Sample(const USkinnedMeshComponent* Body, const USkinnedMeshComponent* Partner, int32 TimeMs,
		const FDskCameraPreview* Frames)
	{
		Error.Reset();
		SampleMs = INDEX_NONE;
		FTransform Frame;
		if (!Rig.bEnabled || !Resolve(Body, Partner, Rig.Anchor, Frame, Frames)
			|| (!Rig.LookAt.IsNone() && !Resolve(Body, Partner, Rig.LookAt, Target, Frames))) { return false; }
		if (Path.IsEmpty() || !Frame.Equals(Anchor))
		{
			Anchor = Frame;
			BuildPath();
		}
		if (!FDreamSkillCameraSampler::Sample(Rig, TimeMs, Anchor, Rig.LookAt.IsNone() ? nullptr : &Target, Lens))
		{
			Error = TEXT("当前时刻无法解析镜头，请检查机位和注视点是否重合。");
			return false;
		}
		SampleMs = TimeMs;
		return true;
	}

	void FDskRigViewport::BuildPath()
	{
		Path.Reset();
		Cuts.Reset();
		Points.Reset();
		auto Location = [this](const FDreamSkillCameraKey& Key)
		{
			return Anchor.TransformPositionNoScale(Rig.Pivot + (Key.Position - Rig.Pivot).RotateAngleAxis(Key.OrbitDeg, FVector::UpVector));
		};
		for (int32 I = 0; I < Rig.Keys.Num(); ++I)
		{
			const auto& Key = Rig.Keys[I];
			if (I && Rig.Keys[I - 1].Ease == EDreamSkillCameraEase::Step) { Cuts.Add(Path.Num()); }
			const FVector Position = Location(Key);
			Points.Add(Position);
			Path.Add(Position);
			if (Key.Ease == EDreamSkillCameraEase::Step || I + 1 == Rig.Keys.Num()) { continue; }
			const int32 Span = Rig.Keys[I + 1].TimeMs - Key.TimeMs;
			const int32 Samples = FMath::Min(Span, 32);
			for (int32 N = 1; N < Samples; ++N)
			{
				FDreamSkillCameraKey Interpolated;
				if (FDreamSkillCameraSampler::Interpolate(Rig, Key.TimeMs + int32(int64(Span) * N / Samples), Interpolated))
				{
					Path.Add(Location(Interpolated));
				}
			}
		}
	}

	void FDskRigViewport::Fit(double Aspect, FMinimalViewInfo& Out) const
	{
		// Reserve the right third for the second POV and keep the complete rail plus
		// the subject inside the remaining frustum, including on compact workspaces.
		FBox Bounds(ForceInit);
		Bounds += Anchor.GetLocation() - FVector(36., 36., 0.);
		Bounds += Anchor.GetLocation() + FVector(36., 36., 195.);
		for (const FVector& Point : Path) { Bounds += Point; }
		const FVector Center = Bounds.GetCenter();
		const FRotator Rotation(-26., Bounds.GetSize().Y > Bounds.GetSize().X ? 14. : -75., 0.);
		const FVector Right = Rotation.RotateVector(FVector::RightVector);
		const double Tangent = FMath::Tan(FMath::DegreesToRadians(Out.FOV * .5));
		double Distance = 200.;
		auto Include = [&](const FVector& Point)
		{
			const FVector P = Rotation.UnrotateVector(Point - Center);
			const double Horizontal = FMath::Abs(P.Y) / (.55 * Tangent);
			const double Vertical = FMath::Abs(P.Z) * Aspect / (.70 * Tangent);
			Distance = FMath::Max(Distance, FMath::Max(Horizontal, Vertical) - P.X);
		};
		for (const FVector& Point : Path) { Include(Point); }
		Include(Anchor.GetLocation());
		Include(Anchor.GetLocation() + FVector(0., 0., 195.));
		Out.Location = Center - Rotation.Vector() * Distance + Right * (.32 * Distance * Tangent);
		Out.Rotation = Rotation;
	}

	void FDskRigViewport::Draw(const FSceneView* View, FPrimitiveDrawInterface* PDI)
	{
		Hits.Reset();
		if (!bFree || !Enabled() || !View || !PDI || Points.IsEmpty()) { return; }
		const auto& Bounds = View->UnconstrainedViewRect;
		ViewSize = FVector2D(Bounds.Width(), Bounds.Height());
		Rect = View->UnscaledViewRect - Bounds.Min;
		Inverse = View->ViewMatrices.GetClipToWorld();
		Normal = View->GetViewDirection();
		if (Rect.Width() <= 0 || Rect.Height() <= 0) { return; }

		const auto Track = FStyleColors::AccentBlue.GetSpecifiedColor();
		const auto Gold = FStyleColors::AccentOrange.GetSpecifiedColor();
		const auto Bright = FStyleColors::ForegroundHeader.GetSpecifiedColor();
		const auto Aim = FStyleColors::AccentGreen.GetSpecifiedColor();
		auto Line = [PDI](FVector A, FVector B, FLinearColor Color, float Size)
		{
			PDI->DrawLine(A, B, Color, SDPG_Foreground, Size, 0.f, true);
		};
		for (int32 I = 1; I < Path.Num(); ++I)
		{
			if (!Cuts.Contains(I)) { Line(Path[I - 1], Path[I], Track, .85f); }
		}
		for (int32 I = 0; I < Points.Num(); ++I)
		{
			const FVector Center = Points[I];
			FVector2D Pixel;
			if (!FSceneView::ProjectWorldToScreen(Center, Rect, View->ViewMatrices.GetWorldToClip(), Pixel)) { continue; }
			const bool bSelected = Rig.Keys[I].Id == Selected;
			const double Radius = (bSelected ? 5.5 : 3.9) * 2. * View->WorldToScreen(Center).W
				/ (Rect.Width() * View->ViewMatrices.GetViewToClipNoAA().M[0][0]);
			const FVector X = View->GetViewRight() * Radius;
			const FVector Y = View->GetViewUp() * Radius;
			for (double Sign : { -1., 1. })
			{
				Line(Center + Sign * X, Center - Y, bSelected ? Gold : Bright, .92f);
				Line(Center + Sign * X, Center + Y, bSelected ? Gold : Bright, .92f);
			}
			Hits.Add({ Pixel, I });
		}
		if (SampleMs < 0) { return; }
		const FVector End = Lens.Location + Lens.Rotation.Vector() * 62.;
		const FVector Focus = Rig.LookAt.IsNone()
			? Lens.Location + Lens.Rotation.Vector() * Lens.PostProcessSettings.DepthOfFieldFocalDistance
			: Target.TransformPositionNoScale(Rig.Pivot);
		const double W = 62. * FMath::Tan(FMath::DegreesToRadians(Lens.FOV * .5));
		const FVector Right = Lens.Rotation.RotateVector(FVector::RightVector) * W;
		const FVector Up = Lens.Rotation.RotateVector(FVector::UpVector) * (W * 9. / 16.);
		const FVector Corners[] = { End + Right + Up, End + Right - Up, End - Right - Up, End - Right + Up };
		for (int32 I = 0; I < 4; ++I)
		{
			Line(Lens.Location, Corners[I], Gold, .70f);
			Line(Corners[I], Corners[(I + 1) % 4], Gold, .8f);
		}
		for (int32 I = 0; I < 14; ++I)
		{
			Line(FMath::Lerp(End, Focus, I / 14.), FMath::Lerp(End, Focus, (I + .45) / 14.), Aim, .65f);
		}
		DrawCircle(PDI, Focus, View->GetViewRight(), View->GetViewUp(), Aim, 12., 24, SDPG_Foreground, .65f, 0.f, true);
	}

	bool FDskRigViewport::Unproject(FVector2D Pixel, const FVector& Center, FVector& World) const
	{
		FVector Start, Ray;
		FSceneView::DeprojectScreenToWorld(Pixel, Rect, Inverse, Start, Ray);
		const double Divisor = Ray | Normal;
		if (FMath::Abs(Divisor) < UE_KINDA_SMALL_NUMBER) { return false; }
		const double T = ((Center - Start) | Normal) / Divisor;
		World = Start + Ray * T;
		return T > 0. && !World.ContainsNaN();
	}

	bool FDskRigViewport::GrabPoint(FVector2D Pixel, int32& TimeMs)
	{
		if (Dragging() || !bFree) { return false; }
		int32 Best = INDEX_NONE;
		double Limit = 12. * 12.;
		for (const auto& Hit : Hits)
		{
			const double Dist = (Hit.Pixel - Pixel).SizeSquared();
			if (Dist <= Limit) { Best = Hit.Index; Limit = Dist; }
		}
		if (!Points.IsValidIndex(Best) || !Unproject(Pixel, Points[Best], Grab)) { return false; }
		const auto& Key = Rig.Keys[Best];
		Original = Key.Position;
		Origin = Points[Best];
		Selected = Key.Id;
		DragIndex = Best;
		TimeMs = Key.TimeMs;
		return true;
	}

	bool FDskRigViewport::DragTo(FVector2D Pixel)
	{
		FVector Point;
		if (!Dragging() || !Unproject(Pixel, Origin, Point)) { return false; }
		auto& Key = Rig.Keys[DragIndex];
		const FVector Delta = Anchor.InverseTransformVectorNoScale(Point - Grab);
		Key.Position = Original + Delta.RotateAngleAxis(-Key.OrbitDeg, FVector::UpVector);
		BuildPath();
		return true;
	}

	bool FDskRigViewport::Begin(const FGeometry& Geo, const FPointerEvent& Event, int32& TimeMs)
	{
		const FVector2f Size = Geo.GetLocalSize();
		const FVector2f Local = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
		return Size.X > 0 && Size.Y > 0 && GrabPoint(FVector2D(Local) * ViewSize / FVector2D(Size), TimeMs);
	}

	bool FDskRigViewport::Move(const FGeometry& Geo, const FPointerEvent& Event)
	{
		const FVector2f Size = Geo.GetLocalSize();
		const FVector2f Local = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
		return Size.X > 0 && Size.Y > 0 && DragTo(FVector2D(Local) * ViewSize / FVector2D(Size));
	}

	bool FDskRigViewport::End(bool bCancel, FVector& Position)
	{
		if (!Dragging()) { return false; }
		auto& Key = Rig.Keys[DragIndex];
		Position = Key.Position;
		// The workspace owns the validated draft. Even if the callback rejects the
		// change, the transient guide must never retain the uncommitted position.
		Key.Position = Original;
		DragIndex = INDEX_NONE;
		BuildPath();
		return !bCancel && !Position.Equals(Original, .001);
	}
}
