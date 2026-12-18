// Copyright DreamMoon. All Rights Reserved.

#include "DskShapeGizmo.h"
#include "DskShapeEditor.h"
#include "Engine/EngineTypes.h"
#include "Input/Events.h"
#include "Layout/Geometry.h"
#include "PrimitiveDrawInterface.h"
#include "SceneView.h"
#include "Styling/StyleColors.h"

namespace UE::DreamSkill::Editor
{
	void FShapeGizmo::Project(const FShapeDraft& Draft, const FShapePose& Pose, const FMatrix& WorldToClip, const FIntRect& Rect)
	{
		Handles.Reset();
		if (Draft.bReadOnly || Rect.Width() <= 0 || Rect.Height() <= 0) { return; }
		const auto& Hit = Draft.Hit;
		const auto& Frame = Pose.Frame;
		const FVector Center = Frame.GetLocation();
		const FVector2D Half(Rect.Width() * .5, Rect.Height() * .5);
		const FVector2D Middle(Rect.Min.X + Half.X, Rect.Min.Y + Half.Y);
		const FVector2D Scale(Half.X, -Half.Y);
		const FVector Axes[] = { Frame.GetUnitAxis(EAxis::X), Frame.GetUnitAxis(EAxis::Y), Frame.GetUnitAxis(EAxis::Z) };

		// Pick the visible end of each local axis. A circular cross section can use either
		// perpendicular axis. Keep its direction stable while the mouse is captured.
		auto Add = [&](EField Field, double Value, int32 First, int32 Count)
		{
			double Best = 0.;
			FHandle Choice;
			for (int32 I = First; I < First + Count; ++I)
			{
				for (const double Sign : { 1., -1. })
				{
					const FVector Axis = Axes[I] * Sign;
					if (Active() && Selected.Field == Field && (Selected.Axis | Axis) < .9) { continue; }
					const FVector Tip = Center + Axis * Value;
					const FVector4 Clip = WorldToClip.TransformFVector4(FVector4(Tip, 1.));
					if (Clip.W <= UE_SMALL_NUMBER || Clip.Z < 0. || Clip.Z > Clip.W || Clip.ContainsNaN()) { continue; }
					const FVector4 Step = WorldToClip.TransformFVector4(FVector4(Axis, 0.));
					const FVector2D Ndc(Clip.X / Clip.W, Clip.Y / Clip.W);
					// Differentiate clip.xy / clip.w at the physical end of the dimension.
					const FVector2D Velocity = Scale * (FVector2D(Step.X, Step.Y) - Ndc * Step.W) / Clip.W;
					const double Speed = Velocity.Size();
					const double Depth = Step.W / Clip.W;
					constexpr double Stem = 18.;
					if (Speed < .05 || Speed - Stem * Depth <= UE_SMALL_NUMBER) { continue; }
					const FVector2D Pixel = Middle + Scale * Ndc + Velocity * (Stem / Speed);
					if (FMath::Abs(Pixel.X - Middle.X) > Half.X - 7. || FMath::Abs(Pixel.Y - Middle.Y) > Half.Y - 7.) { continue; }
					const bool bOverlaps = Handles.ContainsByPredicate([&](const FHandle& H)
					{
						return (H.Pixel - Pixel).SizeSquared() < 20. * 20.;
					});
					if (bOverlaps || Speed <= Best) { continue; }
					Best = Speed;
					// A fixed screen-length stem keeps tiny radii usable without changing the
					// actual collision shape. Solve the same perspective equation as MoveTo.
					const FVector Position = Tip + Axis * (Stem / (Speed - Stem * Depth));
					Choice = { Field, Axis, Position, Pixel, Velocity, Depth, Value };
				}
			}
			if (Best > 0.) { Handles.Add(Choice); }
		};

		if (Hit.Shape == EDreamSkillHitShape::Box)
		{
			Add(EField::X, Hit.HalfExtentCm.X, 0, 1);
			Add(EField::Y, Hit.HalfExtentCm.Y, 1, 1);
			Add(EField::Z, Hit.HalfExtentCm.Z, 2, 1);
		}
		else
		{
			if (Hit.Shape == EDreamSkillHitShape::Capsule) { Add(EField::HalfHeight, Hit.HalfHeightCm, 2, 1); }
			Add(EField::Radius, Hit.RadiusCm, 0, Hit.Shape == EDreamSkillHitShape::Sphere ? 3 : 2);
		}
	}

	void FShapeGizmo::Draw(const FSceneView* View, FPrimitiveDrawInterface* PDI, const USkinnedMeshComponent* Body,
		const TSharedPtr<FShapeEditor>& Editor)
	{
		Handles.Reset();
		Owner = Editor;
		const auto Draft = Editor ? Editor->Selection() : nullptr;
		Shown = Draft;
		FShapePose Pose;
		FString Error;
		if (!View || !PDI || !Draft || Draft->bReadOnly || !Shapes::OnMesh(*Draft, Body, Pose, Error)) { return; }
		const auto& Bounds = View->UnconstrainedViewRect;
		ViewSize = FVector2D(Bounds.Width(), Bounds.Height());
		Project(*Draft, Pose, View->ViewMatrices.GetWorldToClip(), View->UnscaledViewRect - Bounds.Min);
		const FVector Center = Pose.Frame.GetLocation();
		for (const auto& Handle : Handles)
		{
			const bool bActive = Drag == Draft && Handle.Field == Selected.Field;
			const auto Tint = bActive ? FStyleColors::AccentYellow
				: Handle.Field == EField::X ? FStyleColors::AccentRed
				: Handle.Field == EField::Y || Handle.Field == EField::Radius ? FStyleColors::AccentGreen
				: FStyleColors::AccentBlue;
			const auto Color = Tint.GetSpecifiedColor();
			const auto Outline = FStyleColors::Background.GetSpecifiedColor();
			PDI->DrawLine(Center, Handle.Position, Outline, SDPG_Foreground, 3.5f, 0.f, true);
			PDI->DrawLine(Center, Handle.Position, Color, SDPG_Foreground, 1.6f, 0.f, true);
			PDI->DrawPoint(Handle.Position, Outline, bActive ? 17.f : 14.f, SDPG_Foreground);
			PDI->DrawPoint(Handle.Position, Color, bActive ? 13.f : 10.f, SDPG_Foreground);
		}
	}

	bool FShapeGizmo::BeginAt(const TSharedPtr<FShapeDraft>& Draft, FVector2D Pixel, double Tolerance)
	{
		if (Active() || !Draft || Draft->bReadOnly || Draft != Shown.Pin()) { return false; }
		double Nearest = Tolerance * Tolerance;
		for (const auto& Handle : Handles)
		{
			const double Distance = (Pixel - Handle.Pixel).SizeSquared();
			if (Distance <= Nearest)
			{
				Nearest = Distance;
				Selected = Handle;
				Grab = Pixel;
				Drag = Draft;
			}
		}
		return Active();
	}

	bool FShapeGizmo::Begin(const FGeometry& Geo, const FPointerEvent& Event)
	{
		const auto Editor = Owner.Pin();
		const FVector2f Size = Geo.GetLocalSize();
		if (!Editor || Size.X <= 0. || Size.Y <= 0.) { return false; }
		const FVector2D Scale = ViewSize / FVector2D(Size);
		const FVector2f Local = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
		return BeginAt(Editor->Selection(), FVector2D(Local) * Scale, 10. * FMath::Max(1., Scale.X));
	}

	void FShapeGizmo::Move(const FGeometry& Geo, const FPointerEvent& Event)
	{
		const auto Editor = Owner.Pin();
		const FVector2f Size = Geo.GetLocalSize();
		if (!Active() || !Editor || Editor->Selection() != Drag || Size.X <= 0. || Size.Y <= 0.) { return; }
		const FVector2f Local = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
		MoveTo(FVector2D(Local) * ViewSize / FVector2D(Size));
	}

	void FShapeGizmo::MoveTo(FVector2D Pixel)
	{
		if (!Drag || Drag->bReadOnly) { return; }
		// Project pointer motion onto the handle's screen direction. For change d along
		// the axis the displacement is PixelsPerCm * d / (1 + DepthRate * d).
		const FVector2D V = Selected.PixelsPerCm;
		const double Along = ((Pixel - Grab) | V) / V.SizeSquared();
		const double Denominator = 1. - Along * Selected.DepthRate;
		if (Denominator <= UE_SMALL_NUMBER) { return; }
		const double Value = Selected.Initial + Along / Denominator;
		if (!FMath::IsFinite(Value) || Value > MAX_flt) { return; }
		SetValue(FMath::Max(.001, Value));
	}

	void FShapeGizmo::SetValue(double Value)
	{
		auto& Hit = Drag->Hit;
		switch (Selected.Field)
		{
		case EField::X: Hit.HalfExtentCm.X = Value; break;
		case EField::Y: Hit.HalfExtentCm.Y = Value; break;
		case EField::Z: Hit.HalfExtentCm.Z = Value; break;
		case EField::Radius:
			Hit.RadiusCm = Hit.Shape == EDreamSkillHitShape::Capsule
				? FMath::Min(static_cast<float>(Value), Hit.HalfHeightCm) : static_cast<float>(Value);
			break;
		case EField::HalfHeight: Hit.HalfHeightCm = FMath::Max(static_cast<float>(Value), Hit.RadiusCm); break;
		}
	}

	void FShapeGizmo::End(bool bCancel)
	{
		if (Drag && bCancel) { SetValue(Selected.Initial); }
		Drag.Reset();
	}
}
