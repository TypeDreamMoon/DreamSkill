// Copyright DreamMoon. All Rights Reserved.

#include "SDskTimeline.h"
#include "DreamSkillCameraSampler.h"
#include "DskSlate.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Framework/Application/SlateApplication.h"
#include "Animation/AnimSequence.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Fonts/FontMeasure.h"
#include "Styling/CoreStyle.h"

namespace UE::DreamSkill::Editor
{
	void SDskTimeline::Populate(const FDreamSkillAction* Action, int32 Rate, TConstArrayView<FDskCameraMarker> Shots,
		const TMap<FName, FName>& Channels)
	{
		AssetLane = HoverMs = INDEX_NONE;
		++Revision;
		CancelGesture();
		Selection.Reset();
		Before.Reset();
		Cameras = Shots;
		PairSpec = Action ? Action->Pair : FDreamSkillPairSpec{};
		Viewer = Action ? Action->View : FDreamSkillViewSpec{};
		Space = Action ? Action->Space : FDreamSkillSpaceSpec{};
		Rig = Action ? Action->CameraRig : FDreamSkillCameraRig{};
		if (Rig.bEnabled && !Rig.Keys.IsEmpty())
		{
			MinLens = MaxLens = Rig.Keys[0].FOV;
			for (const auto& Key : Rig.Keys)
			{
				MinLens = FMath::Min(MinLens, Key.FOV);
				MaxLens = FMath::Max(MaxLens, Key.FOV);
			}
			const float Pad = FMath::Max(6.f, (MaxLens - MinLens) * .15f);
			MinLens = FMath::Max(5.f, MinLens - Pad);
			MaxLens = FMath::Min(170.f, MaxLens + Pad);
		}
		RigSelection = NAME_None;
		HeldA = HeldB = INDEX_NONE;
		ActionId = Action ? Action->StableId : FGuid();
		ChannelsByName.Reset();
		Channels.GetKeys(ChannelsByName);
		ChannelsByName.Sort(FNameLexicalLess());
		Rows.Reset();
		Markers.Reset();
		Drag = INDEX_NONE;
		Duration = Action ? Action->DurationMs : 0;
		FrameRate = FMath::Max(Rate, 1);
		if (Action) { Rows = Action->Clips; Markers = Action->Markers; }
		Span = Duration;
		for (const auto& Marker : Cameras) { Span = FMath::Max(Span, Marker.EndMs); }
		RebuildLanes();
	}

	void SDskTimeline::Zoom(float Factor)
	{
		Width = FMath::Clamp(FMath::Max(Width, float(GetCachedGeometry().GetLocalSize().X)) * Factor, 480.f, 8000.f);
		Invalidate(EInvalidateWidgetReason::Layout);
	}

	void SDskTimeline::Seek(int32 Ms)
	{
		CursorMs = FMath::Clamp(Ms, 0, Span);
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	FVector2D SDskTimeline::ComputeDesiredSize(float) const
	{
		return FVector2D(Width, Top() + RowHeight * FMath::Max(1, Lanes.Num()));
	}

	float SDskTimeline::PlotWidth(const FGeometry& Geo)
	{
		return FMath::Max(float(Geo.GetLocalSize().X) - Header - 22.f, 1.f);
	}

	float SDskTimeline::X(const FGeometry& Geo, int32 Ms) const
	{
		return Header + PlotWidth(Geo) * (double(Ms) / FMath::Max(1, Span));
	}

	int32 SDskTimeline::ToTime(const FGeometry& Geo, float Pixel, bool bFree) const
	{
		double Ms = FMath::Clamp(double(Pixel - Header) / PlotWidth(Geo), 0.0, 1.0) * Span;
		if (bSnap && !bFree && Ms < Span)
		{
			Ms = FMath::RoundToDouble(Ms * FrameRate / 1000.0) * 1000.0 / FrameRate;
		}
		return int32(FMath::Min<int64>(FMath::RoundToInt64(Ms), Span));
	}

	int32 SDskTimeline::OnPaint(const FPaintArgs&, const FGeometry& Geo, const FSlateRect&, FSlateWindowElementList& Out,
		int32 Layer, const FWidgetStyle& Style, bool) const
	{
		const auto* White = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));
		const auto Size = Geo.GetLocalSize();
		auto Box = [&](int32 Z, float Left, float Top, float W, float H, FSlateColor Color, bool Round = false)
		{
			FSlateDrawElement::MakeBox(Out, Layer + Z, Geo.ToPaintGeometry(FVector2f(W, H),
				FSlateLayoutTransform(FVector2f(Left, Top))), Round ? &Studio::Round : White, ESlateDrawEffect::None, Color.GetColor(Style));
		};
		auto Label = [&](float Left, float Top, const FString& Value, FSlateColor Color, bool Bold = false)
		{
			FSlateDrawElement::MakeText(Out, Layer + 5, Geo.ToPaintGeometry(FVector2f(Size.X, RowHeight),
				FSlateLayoutTransform(FVector2f(Left, Top))), Value, Studio::Font(9, Bold), ESlateDrawEffect::None, Color.GetColor(Style));
		};
		Box(0, 0, 0, Size.X, Size.Y, FStyleColors::Background);
		if (Duration <= 0)
		{
			Label(16, 14, TEXT("选择一个有时长的动作以查看轨道"), FStyleColors::Foreground);
			return Layer + 5;
		}
		Box(1, 0, 0, Size.X, Ruler - 1, FStyleColors::Panel);
		const bool bAnimation = Rows.IsValidIndex(Drag) && Rows[Drag].Track == TEXT("anim") && !bTrim && Selection.Num() == 1;
		Label(9, 5, PairSpec.bEnabled && Rows.IsEmpty() ? FString(TEXT("双人同步轨道"))
			: FString::Printf(TEXT("%d 段 · 选中 %d"), Rows.Num(), Selection.Num()), FStyleColors::ForegroundHeader, true);
		if (!TrackCounts.IsEmpty())
		{
			const auto& View = TrackView();
			const auto Tint = View.Solo.IsNone() && View.Hidden.IsEmpty() ? FStyleColors::AccentBlue : FStyleColors::AccentOrange;
			Label(103, 5, !View.Solo.IsNone() ? TEXT("独显") : !View.Hidden.IsEmpty() ? TEXT("已隐藏") : TEXT("轨道组"), Tint);
			FSlateDrawElement::MakeBox(Out, Layer + 5, Geo.ToPaintGeometry(FVector2f(12, 12),
				FSlateLayoutTransform(FVector2f(142, 7))), FAppStyle::GetBrush("Icons.ChevronDown"), ESlateDrawEffect::None, Tint.GetColor(Style));
		}
		if (!MovingTrack.IsNone()) { Label(9, 23, TEXT("移动轨道组   /   ") + MovingTrack.ToString(), FStyleColors::AccentBlue); }
		else if (!DropIssue.IsEmpty()) { Label(9, 23, DropIssue, FStyleColors::Warning); }
		else if (bAnimation) { Label(9, 23, TEXT("纵向改通道，横向调时间"), FStyleColors::AccentBlue); }
		else { Label(9, 23, FString::Printf(TEXT("%d fps     /     %d ms"), FrameRate, Duration), FStyleColors::Foreground); }
		// Use integral, evenly spaced ticks at every zoom level.
		const double Ideal = double(Span) * 70 / PlotWidth(Geo);
		int32 Step = 1;
		while (Step < Ideal && Step < 1000000000) { Step *= 10; }
		if (Step / 5 >= Ideal) { Step /= 5; }
		else if (Step / 2 >= Ideal) { Step /= 2; }
		for (int64 T = 0; T <= Span; T += Step)
		{
			const float At = X(Geo, int32(T));
			Box(2, At, 17, 1, Size.Y - 17, FStyleColors::Secondary);
			const float Spacing = PlotWidth(Geo) * double(Step) / Span;
			for (int32 K = 1; K < 5 && At + Spacing * K / 5 < X(Geo, Span); ++K)
			{
				Box(2, At + Spacing * K / 5, 17, 1, 4, FStyleColors::Secondary);
			}
			Label(At - 4, 1, FString::FromInt(int32(T)), FStyleColors::Foreground);
		}
		TArray<FName> Pins;
		Markers.GetKeys(Pins);
		Pins.Sort([this](FName A, FName B) { return Markers[A] < Markers[B]; });
		float Reserved = Header;
		for (FName Pin : Pins)
		{
			const float At = X(Geo, Markers[Pin]);
			Box(2, At, 27, 1, Size.Y - 27, FMath::Lerp(FStyleColors::Panel.GetColor(Style), FStyleColors::AccentOrange.GetColor(Style), 0.2f));
			Box(3, At - 2, 29, 5, 5, FStyleColors::AccentOrange);
			if (At >= Reserved)
			{
				Label(At + 6, 23, Pin.ToString(), FStyleColors::AccentOrange);
				Reserved = At + Pin.ToString().Len() * 8 + 14;
			}
		}
		if (Cameras.Num())
		{
			Box(1, 0, Ruler, Size.X, RowHeight - 1, FStyleColors::SelectParent);
			Label(12, Ruler + 6, TEXT("镜头   /   DreamStage"), FStyleColors::AccentBlue, true);
			float Last = Header;
			const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
			for (const auto& Marker : Cameras)
			{
				const float Left = X(Geo, Marker.StartMs);
				const auto Tint = Marker.bRestore ? FStyleColors::AccentGreen : Marker.bCue ? FStyleColors::AccentOrange : FStyleColors::AccentBlue;
				const float Length = FMath::Max(4.f, X(Geo, Marker.EndMs) - Left);
				Box(3, Left, Ruler + 5, Length, RowHeight - 10, FMath::Lerp(FStyleColors::Panel.GetColor(Style), Tint.GetColor(Style), 0.2f), true);
				Box(4, Left, Ruler + 4, 3, RowHeight - 8, Tint);
				if (Left >= Last)
				{
					Label(Left + 6, Ruler + 6, Marker.Label, FStyleColors::ForegroundHover);
					Last = Left + Measure->Measure(Marker.Label, Studio::Font(9)).X + 10;
				}
			}
		}
		if (Rig.bEnabled && !Rig.Keys.IsEmpty())
		{
			const float Y = RigTop();
			FDreamSkillCameraRig Preview;
			const bool bDragging = Rig.Keys.IsValidIndex(LensIndex);
			if (bDragging) { Preview = Rig; Preview.Keys[LensIndex] = LensPreview; }
			const auto& Show = bDragging ? Preview : Rig;
			Box(1, 0, Y, Size.X, RowHeight - 1, FStyleColors::Header);
			Box(1, 0, Y + RowHeight, Size.X, LensHeight - 1, FStyleColors::Recessed);
			Label(12, Y + 5, TEXT("摄影机   /   关键点"), FStyleColors::AccentBlue, true);
			FDreamSkillCameraKey AtCursor;
			if (FDreamSkillCameraSampler::Interpolate(Show, bDragging ? LensPreview.TimeMs : CursorMs, AtCursor))
			{
				Label(12, Y + RowHeight + 5, FString::Printf(TEXT("视场角    %.1f°"), AtCursor.FOV), FStyleColors::AccentGreen, true);
			}
			Label(12, Y + RowHeight + 27, bDragging ? FString::FromInt(LensPreview.TimeMs) + TEXT(" ms")
				: FString(TEXT("拖点调整  ·  右键插值")), FStyleColors::Foreground);
			Label(12, Y + RowHeight + 49, TEXT("Ctrl 锁时  ·  Shift 自由"), FStyleColors::Foreground);
			Box(2, Header, LensY((MinLens + MaxLens) * .5f), PlotWidth(Geo), 1, FStyleColors::Secondary);
			TArray<FVector2f> Curve;
			// Include exact segment boundaries. A stepped lens must jump vertically even at high zoom.
			for (int32 I = 0; I < Show.Keys.Num(); ++I)
			{
				const auto& Key = Show.Keys[I];
				Curve.Emplace(X(Geo, Key.TimeMs), LensY(Key.FOV));
				const int32 End = Show.Keys.IsValidIndex(I + 1) ? Show.Keys[I + 1].TimeMs : Duration;
				if (Key.Ease == EDreamSkillCameraEase::Step || !Show.Keys.IsValidIndex(I + 1))
				{
					Curve.Emplace(X(Geo, End), LensY(Key.FOV));
				}
				else if (Key.Ease != EDreamSkillCameraEase::Linear)
				{
					const int32 Steps = FMath::Clamp(FMath::CeilToInt((X(Geo, End) - X(Geo, Key.TimeMs)) / 6.f), 1, 96);
					for (int32 S = 1; S < Steps; ++S)
					{
						const int32 T = Key.TimeMs + int32(int64(End - Key.TimeMs) * S / Steps);
						FDreamSkillCameraKey Value;
						if (FDreamSkillCameraSampler::Interpolate(Show, T, Value)) { Curve.Emplace(X(Geo, T), LensY(Value.FOV)); }
					}
				}
			}
			if (Curve.Num() > 1) { FSlateDrawElement::MakeLines(Out, Layer + 4, Geo.ToPaintGeometry(), Curve,
				ESlateDrawEffect::None, FStyleColors::AccentGreen.GetColor(Style), true, 1.8f); }
			const auto TextSize = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
			for (int32 I = 0; I < Show.Keys.Num(); ++I)
			{
				const auto& Key = Show.Keys[I];
				const float At = X(Geo, Key.TimeMs);
				const float Next = I + 1 < Show.Keys.Num() ? X(Geo, Show.Keys[I + 1].TimeMs) : float(Size.X);
				const auto Tint = Key.Id == RigSelection || CursorMs == Key.TimeMs ? FStyleColors::AccentOrange : FStyleColors::AccentBlue;
				Box(4, At - 5, LensY(Key.FOV) - 5, 10, 10, FStyleColors::Background, true);
				Box(5, At - 3.5f, LensY(Key.FOV) - 3.5f, 7, 7, Tint, true);
				const float Mid = Y + RowHeight * .5f;
				FSlateDrawElement::MakeLines(Out, Layer + 4, Geo.ToPaintGeometry(),
					TArray<FVector2f>{{At, Mid - 6}, {At + 6, Mid}, {At, Mid + 6}, {At - 6, Mid}, {At, Mid - 6}},
					ESlateDrawEffect::None, Tint.GetColor(Style), true, 2.f);
				const FString Name = Key.Id.ToString();
				const float W = TextSize->Measure(Name, Studio::Font(9, true)).X;
				if (Next - At > W + 20) { Label(At + 10, Y + 5, Name, Tint, true); }
			}
		}
		const auto Requested = ReadViewPolicy ? ReadViewPolicy() : EDreamSkillViewPolicy::Authored;
		auto AtSpace = [&](int32 Ms)
		{
			return ReadSpaceDemo ? ReadSpaceDemo(Ms) : FDreamSkillSpacePlayer::Evaluate(Space, Requested, Ms, true, false);
		};
		if (Viewer.bEnabled)
		{
			const auto Policy = Space.bEnabled ? AtSpace(CursorMs).LocalPolicy : Requested;
			const auto Sample = FDreamSkillViewer::Evaluate(Viewer, Policy, Viewer.EnterMs);
			const bool bOverride = Sample.Mode == EDreamSkillViewMode::Override;
			const float Y = ViewTop();
			Box(1, 0, Y, Size.X, RowHeight - 1, FStyleColors::Header);
			Label(12, Y + 5, TEXT("本地演出"), FStyleColors::ForegroundHeader, true);
			auto Block = [&](int32 Begin, int32 End, FSlateColor Color, const TCHAR* Name)
			{
				const float Left = X(Geo, Begin), Length = X(Geo, End) - Left;
				if (Length <= 1.f) { return; }
				const float Alpha = Begin <= CursorMs && CursorMs < End ? .38f : .16f;
				Box(3, Left, Y + 3, Length - 1, RowHeight - 7,
					FMath::Lerp(FStyleColors::Panel.GetColor(Style), Color.GetColor(Style), Alpha), true);
				Box(4, Left, Y + 3, 2, RowHeight - 7, Color);
				if (Length > 70.f) { Label(Left + 7, Y + 5, Name, FStyleColors::ForegroundHeader); }
			};
			if (Policy == EDreamSkillViewPolicy::Off)
			{
				Label(Header + 8, Y + 5, Space.bEnabled && AtSpace(CursorMs).bSkipped
					? TEXT("已跳过本地显示    ·    动作时间继续") : TEXT("已关闭    ·    动作时间继续"), FStyleColors::Foreground);
			}
			else
			{
				Block(0, Viewer.EnterMs, FStyleColors::AccentBlue, Policy == EDreamSkillViewPolicy::Short ? TEXT("短版") : TEXT("起手"));
				if (Policy == EDreamSkillViewPolicy::Short) { Label(X(Geo, Viewer.EnterMs) + 6, Y + 5, TEXT("恢复自由视角"), FStyleColors::Foreground); }
				else
				{
					Block(Viewer.EnterMs, Viewer.ReturnMs, bOverride ? FStyleColors::AccentPurple : FStyleColors::AccentBlue,
						bOverride ? TEXT("局部覆盖") : TEXT("原场景"));
					Block(Viewer.ReturnMs, Viewer.RecoverMs, FStyleColors::AccentGreen, TEXT("回场"));
					if (bOverride && !FMath::IsNearlyZero(Viewer.Exposure))
					{
						TArray<FVector2f> Points;
						for (int32 K = 0; K <= 96; ++K)
						{
							const int32 T = Viewer.EnterMs + int32(int64(Viewer.ReturnMs - Viewer.EnterMs) * K / 96);
							const float Exposure = FDreamSkillViewer::Evaluate(Viewer, Policy, T).Exposure;
							Points.Emplace(X(Geo, T), Y + 13 - Exposure * 8.f / FMath::Abs(Viewer.Exposure));
						}
						FSlateDrawElement::MakeLines(Out, Layer + 4, Geo.ToPaintGeometry(), Points, ESlateDrawEffect::None,
							FStyleColors::AccentPurple.GetColor(Style), true, 1.5f);
					}
				}
			}
		}
		if (Space.bEnabled)
		{
			const float Y = SpaceTop(), Enter = X(Geo, Space.EnterMs), Return = X(Geo, Space.ReturnMs);
			const auto State = AtSpace(CursorMs);
			const auto Color = State.bFallback || State.bSkipped ? FStyleColors::AccentOrange
				: State.bInside ? FStyleColors::AccentPurple : FStyleColors::Foreground;
			Box(1, 0, Y, Size.X, RowHeight - 1, FStyleColors::Recessed);
			Label(12, Y + 5, TEXT("演出空间   /   Space"), FStyleColors::ForegroundHeader, true);
			Box(3, Enter, Y + 3, FMath::Max(1.f, Return - Enter), RowHeight - 7,
				FMath::Lerp(FStyleColors::Panel.GetColor(Style), Color.GetColor(Style), State.bInside ? .29f : .12f), true);
			Box(4, Enter, Y + 2, 3, RowHeight - 5, FStyleColors::AccentPurple);
			Box(4, Return, Y + 2, 3, RowHeight - 5, FStyleColors::AccentGreen);
			const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
			const FString BeginText = FString::Printf(TEXT("切入  %d"), Space.EnterMs);
			const FString EndText = FString::Printf(TEXT("交还  %d"), Space.ReturnMs);
			const float BeginWidth = Measure->Measure(BeginText, Studio::Font(9, true)).X;
			const float EndWidth = Measure->Measure(EndText, Studio::Font(9, true)).X;
			if (Return - Enter > BeginWidth + 14.f) { Label(Enter + 8, Y + 5, BeginText, FStyleColors::AccentPurple, true); }
			if (Size.X - Return > EndWidth + 12.f) { Label(Return + 8, Y + 5, EndText, FStyleColors::AccentGreen, true); }
			const FString Text = State.bSkipped ? TEXT("跳过") : State.bFallback
				? FString(State.LocalPolicy == EDreamSkillViewPolicy::Short ? TEXT("首帧失败 → 短版") : TEXT("首帧失败 → 原场景"))
				: State.bRequested ? FString::Printf(TEXT("%s    ·    %d × %d"), *Space.Scene.ToString(), State.Size.X, State.Size.Y)
				: FString(TEXT("无独立空间请求"));
			const float Available = Return - Enter - BeginWidth - 20.f;
			const float W = Measure->Measure(Text, Studio::Font(9, true)).X;
			if (Available >= W)
			{
				Label(Enter + BeginWidth + 14.f + (Available - W) * .5f, Y + 5, Text, FStyleColors::ForegroundHeader, true);
			}
		}
		if (PairSpec.bEnabled)
		{
			const int32 Times[] = { 0, Markers.FindRef(TEXT("Align")), Markers.FindRef(TEXT("Contact")),
				Markers.FindRef(TEXT("Commit")), Markers.FindRef(TEXT("Release")), Duration };
			for (int32 I = 0; I < 2; ++I)
			{
				const float Y = PairTop() + I * RowHeight;
				const int32 Held = I ? HeldB : HeldA;
				const auto Tint = I ? FStyleColors::AccentPurple : FStyleColors::AccentBlue;
				const auto Name = I ? PairSpec.Receiver : PairSpec.Initiator;
				const auto Pose = I ? PairSpec.ReceiverPose : PairSpec.InitiatorPose;
				Box(1, 0, Y, Size.X, RowHeight - 1, FStyleColors::Recessed);
				Box(3, 0, Y, 4, RowHeight - 1, Tint);
				Label(12, Y + 5, Name.ToString().Left(10), Tint, true);
				Label(105, Y + 5, Held >= 0 ? TEXT("已固定") : TEXT("同步"), FStyleColors::Foreground);
				for (int32 K = 0; K < 5; ++K)
				{
					const float Left = X(Geo, Times[K]);
					const int32 Time = Held >= 0 ? Held : CursorMs;
					const float Alpha = Time >= Times[K] && Time < Times[K + 1] ? .48f : .19f;
					Box(3, Left, Y + 3, FMath::Max(1.f, X(Geo, Times[K + 1]) - Left - 2), RowHeight - 7,
						FMath::Lerp(FStyleColors::Panel.GetColor(Style), Tint.GetColor(Style), Alpha), true);
				}
				Label(Header + 8, Y + 5, Pose.ToString(), FStyleColors::ForegroundHover, true);
				if (Held >= 0) { Box(7, X(Geo, Held) - 2, Y + 1, 4, RowHeight - 2, Tint); }
			}
			const float Y = PairTop() + 2 * RowHeight;
			const float Start = X(Geo, Times[2]);
			const float WidthPx = X(Geo, Times[3]) - Start;
			Label(12, Y + 5, TEXT("接触约束"), FStyleColors::AccentOrange, true);
			Box(3, Start, Y + 3, WidthPx, RowHeight - 7, FStyleColors::SelectParent, true);
			Box(4, Start, Y + 3, 3, RowHeight - 7, FStyleColors::AccentOrange);
			Box(4, X(Geo, Times[3]), Y + 3, 3, RowHeight - 7, FStyleColors::AccentOrange);
			Label(Start + 7, Y + 5, PairSpec.FromBone.ToString() + TEXT(" → ") + PairSpec.ToBone.ToString(), FStyleColors::AccentOrange);
		}
		const auto Fonts = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		auto Fit = [&](const FString& Value, int32 Pixels, bool Bold)
		{
			const auto Font = Studio::Font(9, Bold);
			if (Fonts->Measure(Value, Font).X <= Pixels) { return Value; }
			const int32 Last = Fonts->FindLastWholeCharacterIndexBeforeOffset(FStringView(Value), Font, Pixels - 14);
			return Value.Left(Last + 1) + TEXT("…");
		};
		for (int32 Index = 0; Index < Lanes.Num(); ++Index)
		{
			const auto& Lane = Lanes[Index];
			const float Y = Top() + Index * RowHeight;
			const auto Tint = Studio::Tint(Lane.Track);
			const bool bPicked = Lane.Members.ContainsByPredicate([this](int32 Id) { return Selection.Contains(Rows[Id].StableId); });
			Box(1, 0, Y, Size.X, RowHeight - 1, bPicked ? FStyleColors::SelectParent : (Index % 2 ? FStyleColors::Recessed : FStyleColors::Panel));
			Box(2, 0, Y, Header - 1, RowHeight - 1, MovingTrack == Lane.Track ? FStyleColors::SelectParent
				: bPicked ? FStyleColors::SelectInactive : FStyleColors::Header);
			if (Lane.bHead && CanReorder())
			{
				for (int32 Dot = 0; Dot < 6; ++Dot)
				{
					Box(3, Grip + 5 + Dot % 2 * 5, Y + 7 + Dot / 2 * 5, 2.5f, 2.5f,
						MovingTrack == Lane.Track ? FStyleColors::AccentBlue : FStyleColors::Foreground);
				}
			}
			if (Lane.bToggle)
			{
				FSlateDrawElement::MakeBox(Out, Layer + 3, Geo.ToPaintGeometry(FVector2f(12, 12),
					FSlateLayoutTransform(FVector2f(3, Y + 7))), FAppStyle::GetBrush(Lane.Folded() ? "Icons.ChevronRight" : "Icons.ChevronDown"),
					ESlateDrawEffect::None, FStyleColors::Foreground.GetColor(Style));
			}
			const bool bLocked = TrackView().Locked.Contains(Lane.Track);
			FSlateDrawElement::MakeBox(Out, Layer + 3, Geo.ToPaintGeometry(FVector2f(16, 16),
				FSlateLayoutTransform(FVector2f(19, Y + 5))), bLocked ? FAppStyle::GetBrush("Sequencer.Column.Locked") : Icons::Brush(Icons::Track(Lane.Track)),
				ESlateDrawEffect::None, (bLocked ? FStyleColors::AccentOrange : Tint).GetColor(Style));
			if (Lane.Track == TEXT("anim") && !Lane.Channel.IsNone())
			{
				Label(40, Y + 5, Fit(Lane.Channel.ToString(), 104, true), bPicked ? Tint : FStyleColors::ForegroundHeader, true);
				if (Lane.Members.IsEmpty()) { Label(Header + 10, Y + 5, TEXT("空通道   ·   拖入动画片段"), FStyleColors::Foreground); }
			}
			else
			{
				Label(40, Y + 5, Fit(Lane.Track.ToString(), 56, true), bPicked ? Tint : FStyleColors::ForegroundHeader, true);
				const FString Verb = Lane.Folded() ? FString::Printf(TEXT("× %d"), Lane.Members.Num()) : Rows[Lane.Members[0]].Verb.ToString();
				Label(100, Y + 5, Fit(Verb, 45, false), FStyleColors::Foreground);
			}
			if (TargetLane == Index || AssetLane == Index)
			{
				const auto Color = DropIssue.IsEmpty() ? FStyleColors::AccentBlue : FStyleColors::Warning;
				Box(6, 0, Y, Size.X, 2, Color);
				Box(6, 0, Y + RowHeight - 2, Size.X, 2, Color);
				Box(6, Header + 2, Y + 2, Size.X - Header - 2, RowHeight - 4, FStyleColors::Header);
				const FString Prompt = AssetLane == Index ? TEXT("添加到  ") + Lane.Channel.ToString()
					: DropIssue.IsEmpty() ? TEXT("松开改到  ") + Lane.Channel.ToString() + TEXT("    ·    保持时间") : DropIssue;
				FSlateDrawElement::MakeText(Out, Layer + 7, Geo.ToPaintGeometry(FVector2f(Size.X - Header, RowHeight),
					FSlateLayoutTransform(FVector2f(Header + 10, Y + 5))), Prompt, Studio::Font(9, true), ESlateDrawEffect::None, Color.GetColor(Style));
			}
			for (const int32 I : Lane.Members)
			{
				const auto& Clip = Rows[I];
				const bool bSelected = Selection.Contains(Clip.StableId);
				const bool bMoving = Drag != INDEX_NONE && bSelected;
				const bool bRange = Clip.EndMs != INDEX_NONE;
				const int32 Start = Clip.StartMs + (bMoving && !bTrim ? Offset : 0);
				const int32 End = bRange ? Clip.EndMs + (bMoving ? Offset : 0) : INDEX_NONE;
				const float Left = X(Geo, Start);
				const float W = bRange ? FMath::Max(4.f, X(Geo, End) - Left) : 7.f;
				const bool bActive = Start <= CursorMs && (bRange ? CursorMs < End : Start == CursorMs);
				if (bRange)
				{
					if (bSelected) { Box(3, Left - 1, Y + 2, W + 2, RowHeight - 4, FStyleColors::ForegroundHeader, true); }
					Box(4, Left, Y + 3, W, RowHeight - 6, FMath::Lerp(FStyleColors::Background.GetColor(Style), Tint.GetColor(Style), bActive ? 0.30f : 0.15f), true);
					Box(5, Left + W - 4, Y + 8, 2, RowHeight - 16, Tint);
				}
				else
				{
					const float Mid = Y + RowHeight * 0.5f;
					FSlateDrawElement::MakeLines(Out, Layer + 4, Geo.ToPaintGeometry(),
						TArray<FVector2f>{{Left, Mid - 5}, {Left + 5, Mid}, {Left, Mid + 5}, {Left - 5, Mid}, {Left, Mid - 5}},
						ESlateDrawEffect::None, (bSelected ? FStyleColors::ForegroundHover : Tint).GetColor(Style), true, 2.5f);
				}
				if (Lane.Folded()) { continue; }
				const FString Info = bMoving && Offset ? FString::FromInt(bTrim ? End : Start) + TEXT(" ms") : Clip.Arguments.Left(48);
				float TextX = bRange && W > Info.Len() * 7 + 18 ? Left + 8 : Left + W + 5;
				if (TextX + Info.Len() * 7 > Size.X) { TextX = FMath::Max(Header + 4, Left - 8 - Info.Len() * 7); }
				Label(TextX, Y + 5, Info, FStyleColors::ForegroundHover);
			}
		}
		if (InsertLine != INDEX_NONE)
		{
			const float Y = FMath::Min(float(Size.Y) - 3.f, Top() + InsertLine * RowHeight - 1.f);
			Box(7, 0, Y, Size.X, 2.5f, FStyleColors::AccentBlue);
			Box(7, 1, Y - 3, 9, 8, FStyleColors::AccentBlue, true);
		}
		if (bSelecting)
		{
			const auto Min = StartPoint.ComponentMin(EndPoint);
			const auto Max = StartPoint.ComponentMax(EndPoint);
			auto Fill = FStyleColors::Select.GetColor(Style);
			Fill.A = 0.25f;
			Box(6, Min.X, Min.Y, Max.X - Min.X, Max.Y - Min.Y, Fill);
			FSlateDrawElement::MakeLines(Out, Layer + 7, Geo.ToPaintGeometry(),
				TArray<FVector2f>{Min, {Max.X, Min.Y}, Max, {Min.X, Max.Y}, Min}, ESlateDrawEffect::None,
				FStyleColors::AccentBlue.GetColor(Style), true, 1.f);
		}
		if (Magnet >= 0) { Box(7, X(Geo, Magnet), Ruler, 2, Size.Y - Ruler, FStyleColors::AccentOrange); }
		const int32 Needle = Magnet >= 0 ? Magnet : HoverMs >= 0 ? HoverMs : CursorMs;
		const auto NeedleColor = Magnet >= 0 || HoverMs >= 0 ? FStyleColors::AccentOrange : FStyleColors::AccentBlue;
		const float Head = X(Geo, Needle);
		Box(6, Head, 19, 1.5f, Size.Y - 19, NeedleColor);
		const FString Readout = FString::FromInt(Needle);
		const float TagWidth = Readout.Len() * 8 + 16;
		const float At = FMath::Clamp(Head - TagWidth / 2, Header - 5, float(Size.X) - TagWidth);
		Box(7, At, 0, TagWidth, 20, NeedleColor, true);
		FSlateDrawElement::MakeText(Out, Layer + 8, Geo.ToPaintGeometry(FVector2f(TagWidth, 20),
			FSlateLayoutTransform(FVector2f(At + 8, 2))), Readout, Studio::Font(9, true), ESlateDrawEffect::None, FStyleColors::ForegroundInverted.GetColor(Style));
		return Layer + 8;
	}

	int32 SDskTimeline::DropTime(const FGeometry& Geo, const FPointerEvent& Event) const
	{
		const float Pixel = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()).X;
		return FMath::Min(Pixel < Header ? CursorMs : ToTime(Geo, Pixel, Event.IsShiftDown()), FMath::Max(0, Duration - 1));
	}

	FReply SDskTimeline::OnDragOver(const FGeometry& Geo, const FDragDropEvent& Event)
	{
		const auto Op = Event.GetOperationAs<FAssetDragDropOp>();
		if (!Op) { return FReply::Unhandled(); }
		const auto& Items = Op->GetAssets();
		const bool bSupported = Duration > 0 && Items.Num() == 1 && ((Items[0].IsInstanceOf(UAnimSequence::StaticClass()) && AllowsTrack(TEXT("anim")))
			|| (Items[0].IsInstanceOf(UNiagaraSystem::StaticClass()) && AllowsTrack(TEXT("vfx")))
			|| (Items[0].IsInstanceOf(USoundBase::StaticClass()) && AllowsTrack(TEXT("audio"))));
		HoverMs = bSupported ? DropTime(Geo, Event) : INDEX_NONE;
		const int32 Row = LaneAt(Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()).Y);
		AssetLane = bSupported && OnChannelAsset && Items[0].IsInstanceOf(UAnimSequence::StaticClass())
			&& Lanes.IsValidIndex(Row) && !Lanes[Row].Channel.IsNone() ? Row : INDEX_NONE;
		Op->SetCursorOverride(bSupported ? EMouseCursor::GrabHandClosed : EMouseCursor::SlashedCircle);
		Invalidate(EInvalidateWidgetReason::Paint);
		return FReply::Handled();
	}

	void SDskTimeline::OnDragLeave(const FDragDropEvent& Event)
	{
		AssetLane = HoverMs = INDEX_NONE;
		if (auto Op = Event.GetOperationAs<FAssetDragDropOp>()) { Op->SetCursorOverride(TOptional<EMouseCursor::Type>()); }
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	FReply SDskTimeline::OnDrop(const FGeometry& Geo, const FDragDropEvent& Event)
	{
		auto Op = Event.GetOperationAs<FAssetDragDropOp>();
		if (!Op) { return FReply::Unhandled(); }
		OnDragLeave(Event);
		if (Duration > 0 && Op->GetAssets().Num() == 1 && OnAsset)
		{
			const auto& Asset = Op->GetAssets()[0];
			const int32 Row = LaneAt(Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()).Y);
			const int32 Time = DropTime(Geo, Event);
			if (OnChannelAsset && Asset.IsInstanceOf(UAnimSequence::StaticClass()) && Lanes.IsValidIndex(Row) && !Lanes[Row].Channel.IsNone())
			{
				OnChannelAsset(Asset, Time, Lanes[Row].Channel);
			}
			else { OnAsset(Asset, Time); }
		}
		else if (OnError) { OnError(TEXT("请选中有时长的动作，每次只拖入一个资产。")); }
		return FReply::Handled();
	}

	FReply SDskTimeline::OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event)
	{
		if (!Duration) { return FReply::Unhandled(); }
		if (!MovingTrack.IsNone() || Drag != INDEX_NONE || LensIndex != INDEX_NONE || bSelecting || bScrub) { return FReply::Handled(); }
		const FVector2f Point = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
		const int32 TrackRow = LaneAt(Point.Y);
		const bool bTrackTitle = Point.X < Header && Lanes.IsValidIndex(TrackRow);
		if (!TrackCounts.IsEmpty() && ((Point.Y < Ruler && Point.X >= 100 && Point.X < Header &&
			Event.GetEffectingButton() == EKeys::LeftMouseButton) || (bTrackTitle && Event.GetEffectingButton() == EKeys::RightMouseButton)))
		{
			FSlateApplication::Get().PushMenu(SharedThis(this), FWidgetPath(), TrackMenu(bTrackTitle ? Lanes[TrackRow].Track : NAME_None),
				Event.GetScreenSpacePosition(), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
			return FReply::Handled();
		}
		if (Lanes.IsValidIndex(TrackRow) && !AllowsTrack(Lanes[TrackRow].Track))
		{
			if (OnError) { OnError(TEXT("此轨道组已锁定。右键轨道名称解锁。")); }
			return FReply::Handled();
		}
		const int32 LensHit = FindLensKey(Geo, Point);
		if (LensHit != INDEX_NONE && OnRigEdit && Event.GetEffectingButton() == EKeys::RightMouseButton)
		{
			FSlateApplication::Get().PushMenu(SharedThis(this), FWidgetPath(), LensMenu(LensHit), Event.GetScreenSpacePosition(),
				FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
			return FReply::Handled();
		}
		const int32 I = HitClip(Geo, Point);
		if (OnMenu && Event.GetEffectingButton() == EKeys::RightMouseButton)
		{
			if (I != INDEX_NONE && !Selection.Contains(Rows[I].StableId)) { SetSelection({Rows[I].StableId}); NotifySelection(); }
			const int32 At = DropTime(Geo, Event);
			if (OnSeek) { OnSeek(At); }
			FSlateApplication::Get().PushMenu(SharedThis(this), FWidgetPath(), OnMenu(At), Event.GetScreenSpacePosition(),
				FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
			return FReply::Handled();
		}
		if (Event.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Unhandled(); }
		auto Focus = [this]() { return FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::Mouse); };
		Before = Selection;
		StartPoint = EndPoint = Point;
		Drag = Magnet = INDEX_NONE;
		bTrim = bSelecting = bScrub = false;
		Offset = 0;
		Anchor = ToTime(Geo, Point.X, Event.IsShiftDown());
		if (Point.Y < Ruler)
		{
			bScrub = true;
			if (OnSeek) { OnSeek(Anchor); }
		}
		else if (Point.Y < RigTop())
		{
			const FDskCameraMarker* Chosen = nullptr;
			for (const auto& Shot : Cameras)
			{
				if (X(Geo, Shot.StartMs) <= Point.X + 5 && (!Chosen || Shot.StartMs > Chosen->StartMs)) { Chosen = &Shot; }
			}
			if (Chosen && OnShot) { OnShot(*Chosen); }
			else if (OnSeek) { OnSeek(Anchor); }
			return Focus();
		}
		else if (Point.Y < ViewTop())
		{
			if (LensHit != INDEX_NONE && OnRigEdit)
			{
				LensIndex = LensHit;
				LensPreview = Rig.Keys[LensIndex];
				SelectRigKey(LensPreview.Id);
				if (OnRigPick) { OnRigPick(LensPreview.Id, LensPreview.TimeMs); }
				return Focus().CaptureMouse(SharedThis(this));
			}
			if (Point.X < Header) { return Focus(); }
			const FDreamSkillCameraKey* Best = nullptr;
			float Nearest = 10.f;
			for (const auto& Key : Rig.Keys)
			{
				const float Gap = FMath::Abs(X(Geo, Key.TimeMs) - Point.X);
				if (Gap <= Nearest) { Best = &Key; Nearest = Gap; }
			}
			if (Best && Point.Y < RigTop() + RowHeight)
			{
				SelectRigKey(Best->Id);
				if (OnRigPick) { OnRigPick(Best->Id, Best->TimeMs); }
				else if (OnSeek) { OnSeek(Best->TimeMs); }
				return Focus();
			}
			bScrub = true;
			if (OnSeek) { OnSeek(Anchor); }
		}
		else if (Point.Y < PairTop())
		{
			if (Point.X < Header) { return Focus(); }
			float Nearest = 7.f;
			if (Space.bEnabled && Point.Y >= SpaceTop())
			{
				for (int32 Edge : { Space.EnterMs, Space.ReturnMs })
				{
					const float Gap = FMath::Abs(X(Geo, Edge) - Point.X);
					if (Gap <= Nearest) { Anchor = Edge; Nearest = Gap; }
				}
			}
			for (const auto& Marker : Markers)
			{
				const float Gap = FMath::Abs(X(Geo, Marker.Value) - Point.X);
				if (Gap < Nearest) { Anchor = Marker.Value; Nearest = Gap; }
			}
			bScrub = true;
			if (OnSeek) { OnSeek(Anchor); }
		}
		else if (Point.Y < Top())
		{
			const int32 Actor = FMath::FloorToInt((Point.Y - PairTop()) / RowHeight);
			if (Point.X < Header)
			{
				if (Actor < 2 && OnPairHold) { OnPairHold(Actor); }
				return Focus();
			}
			bScrub = true;
			if (OnSeek) { OnSeek(Anchor); }
		}
		else if (I != INDEX_NONE)
		{
			const auto& Clip = Rows[I];
			const int32 Row = FMath::FloorToInt((Point.Y - Top()) / RowHeight);
			if (Point.X >= Grip && Point.X < Header && Lanes[Row].bHead && CanReorder() && !Event.IsControlDown())
			{
				MovingTrack = Clip.Track;
				Invalidate(EInvalidateWidgetReason::Paint);
				return Focus().CaptureMouse(SharedThis(this));
			}
			if (Lanes[Row].bToggle && (Point.X < 18 || (Lanes[Row].Folded() && Point.X < Header)))
			{
				ToggleFold(Clip.Track);
				return Focus();
			}
			if (Event.IsControlDown())
			{
				if (!Selection.Remove(Clip.StableId)) { Selection.Add(Clip.StableId); }
				NotifySelection();
				return Focus();
			}
			if (Point.X < Header)
			{
				SetSelection({Clip.StableId});
				NotifySelection();
				return Focus();
			}
			FocusClip(Clip.StableId);
			Drag = I;
			bTrim = Selection.Num() == 1 && Clip.EndMs >= 0 && Point.X >= X(Geo, Clip.EndMs) - 6;
		}
		else if (Point.X < Header) { return Focus(); }
		else
		{
			bSelecting = true;
			bAdditive = Event.IsControlDown();
		}
		Invalidate(EInvalidateWidgetReason::Paint);
		return Focus().CaptureMouse(SharedThis(this));
	}

	FReply SDskTimeline::OnMouseMove(const FGeometry& Geo, const FPointerEvent& Event)
	{
		const FVector2f Point = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
		if (LensIndex != INDEX_NONE)
		{
			DragLens(Geo, Point, Event);
			return FReply::Handled();
		}
		if (!MovingTrack.IsNone())
		{
			InsertLine = Insertion(Point.Y);
			Invalidate(EInvalidateWidgetReason::Paint);
			return FReply::Handled();
		}
		if (Drag == INDEX_NONE && !bScrub && !bSelecting) { return FReply::Unhandled(); }
		const int32 Now = ToTime(Geo, Point.X, Event.IsShiftDown());
		if (bSelecting) { BoxSelect(Geo, Point); }
		else if (Rows.IsValidIndex(Drag))
		{
			const int32 Base = ToTime(Geo, StartPoint.X, Event.IsShiftDown());
			if (ChannelDrop(Point, Drag)) { Offset = 0; Magnet = INDEX_NONE; }
			else { Offset = Snapped(Geo, Now - Base, Event.IsShiftDown()); }
			Invalidate(EInvalidateWidgetReason::Paint);
		}
		else if (bScrub && OnSeek) { OnSeek(Now); }
		return FReply::Handled();
	}

	FReply SDskTimeline::OnMouseButtonUp(const FGeometry& Geo, const FPointerEvent& Event)
	{
		const FVector2f Point = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
		if (Rig.Keys.IsValidIndex(LensIndex) && Event.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			const auto& Source = Rig.Keys[LensIndex];
			LensIndex = INDEX_NONE;
			Invalidate(EInvalidateWidgetReason::Paint);
			if (OnRigEdit && (Source.TimeMs != LensPreview.TimeMs || Source.FOV != LensPreview.FOV)) { OnRigEdit(LensPreview); }
			return FReply::Handled().ReleaseMouseCapture();
		}
		if (!MovingTrack.IsNone() && Event.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			if (FMath::Abs(Point.Y - StartPoint.Y) >= 4.f) { FinishReorder(Point.Y); }
			else { CancelGesture(); }
			return FReply::Handled().ReleaseMouseCapture();
		}
		if ((Drag == INDEX_NONE && !bScrub && !bSelecting) || Event.GetEffectingButton() != EKeys::LeftMouseButton)
		{
			return FReply::Unhandled();
		}
		const int32 Index = Drag;
		Drag = Magnet = INDEX_NONE;
		bScrub = false;
		if (bSelecting)
		{
			bSelecting = false;
			if ((Point - StartPoint).SizeSquared() < 9)
			{
				Selection = Before;
				if (OnSeek) { OnSeek(Anchor); }
			}
			else { BoxSelect(Geo, Point); NotifySelection(); }
		}
		else if (Rows.IsValidIndex(Index))
		{
			const auto Clip = Rows[Index];
			if (ChannelDrop(Point, Index))
			{
				const FName Target = Lanes.IsValidIndex(TargetLane) ? Lanes[TargetLane].Channel : NAME_None;
				FString Issue = MoveTemp(DropIssue);
				TargetLane = INDEX_NONE;
				Selection = Before;
				if (Issue.IsEmpty() && !Target.IsNone()) { OnChangeChannel(Clip.StableId, Target); }
				else if (OnError) { OnError(MoveTemp(Issue)); }
			}
			else if (Offset && Selection.Num() > 1 && OnBatchMove) { OnBatchMove(Selection, Offset); }
			else if (Offset && OnCommit)
			{
				OnCommit(Clip.StableId, bTrim ? Clip.StartMs : Clip.StartMs + Offset, Clip.EndMs < 0 ? INDEX_NONE : Clip.EndMs + Offset);
			}
			else { SetSelection({Clip.StableId}); NotifySelection(); }
		}
		Offset = 0;
		Invalidate(EInvalidateWidgetReason::Paint);
		return FReply::Handled().ReleaseMouseCapture();
	}

	void SDskTimeline::OnMouseCaptureLost(const FCaptureLostEvent&)
	{
		CancelGesture();
	}
}
