// Copyright DreamMoon. All Rights Reserved.

#include "SDskTimeline.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "InputCoreTypes.h"

namespace UE::DreamSkill::Editor
{
	float SDskTimeline::LensY(float FOV) const
	{
		const float Alpha = FMath::Clamp((FOV - MinLens) / (MaxLens - MinLens), 0.f, 1.f);
		return ViewTop() - 8.f - Alpha * (LensHeight - 16.f);
	}

	int32 SDskTimeline::FindLensKey(const FGeometry& Geo, FVector2f Point) const
	{
		if (!Rig.bEnabled || Point.Y < RigTop() + RowHeight || Point.Y >= ViewTop()) { return INDEX_NONE; }
		int32 Best = INDEX_NONE;
		float Nearest = 81.f;
		for (int32 I = 0; I < Rig.Keys.Num(); ++I)
		{
			const auto& Key = Rig.Keys[I];
			const float D = (FVector2f(X(Geo, Key.TimeMs), LensY(Key.FOV)) - Point).SizeSquared();
			if (D < Nearest) { Best = I; Nearest = D; }
		}
		return Best;
	}

	void SDskTimeline::DragLens(const FGeometry& Geo, FVector2f Point, const FPointerEvent& Event)
	{
		// Use the range frozen on mouse down. Refitting while dragging makes values run away.
		const FVector2f Delta = Point - StartPoint;
		LensPreview = Rig.Keys[LensIndex];
		if (LensIndex > 0 && !Event.IsControlDown() && FMath::Abs(Delta.X) >= 3.f)
		{
			const int32 MaxTime = Rig.Keys.IsValidIndex(LensIndex + 1) ? Rig.Keys[LensIndex + 1].TimeMs - 1 : Viewer.RecoverMs;
			const int32 Time = ToTime(Geo, X(Geo, LensPreview.TimeMs) + Delta.X, Event.IsShiftDown());
			LensPreview.TimeMs = FMath::Clamp(Time, Rig.Keys[LensIndex - 1].TimeMs + 1, MaxTime);
		}
		if (FMath::Abs(Delta.Y) >= 3.f)
		{
			const float Value = LensPreview.FOV - Delta.Y * (MaxLens - MinLens) / (LensHeight - 16.f);
			LensPreview.FOV = FMath::Clamp(FMath::RoundToFloat(Value * 10.f) * .1f, 5.f, 170.f);
		}
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	TSharedRef<SWidget> SDskTimeline::LensMenu(int32 KeyIndex)
	{
		FMenuBuilder Menu(true, nullptr);
		const auto Key = Rig.Keys[KeyIndex];
		Menu.BeginSection(NAME_None, FText::FromString(Key.Id.ToString() + TEXT("  ·  到下一关键帧")));
		const TCHAR* Names[] = { TEXT("线性"), TEXT("平滑"), TEXT("阶梯"), TEXT("轨道") };
		for (int32 I = 0; I < UE_ARRAY_COUNT(Names); ++I)
		{
			const auto Ease = EDreamSkillCameraEase(I);
			const bool bHasNext = Rig.Keys.IsValidIndex(KeyIndex + 1);
			Menu.AddMenuEntry(FText::FromString(Names[I]), INVTEXT("插值应用于这段镜头的全部通道。最后一帧没有后续区间。"), {},
				FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this, Key, Ease, Stamp = Revision]
				{
					if (Stamp != Revision || !OnRigEdit || Key.Ease == Ease) { return; }
					auto Updated = Key;
					Updated.Ease = Ease;
					OnRigEdit(Updated);
				}), FCanExecuteAction::CreateLambda([bHasNext] { return bHasNext; }),
				FIsActionChecked::CreateLambda([Selected = Key.Ease, Ease] { return Selected == Ease; })),
				NAME_None, EUserInterfaceActionType::RadioButton);
		}
		Menu.EndSection();
		return Menu.MakeWidget();
	}
}
