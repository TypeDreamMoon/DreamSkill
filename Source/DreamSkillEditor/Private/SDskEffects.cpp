// Copyright DreamMoon. All Rights Reserved.

#include "SDskEffects.h"
#include "DskSlate.h"
#include "SDskPreview.h"
#include "SDskSkillProperties.h"
#include "SDskWorkspace.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Layout/SScrollBox.h"

namespace UE::DreamSkill::Editor
{
	namespace EffectUI
	{
		using EKind = EDreamSkillEffectKind;
		using ELayer = EDreamSkillEffectLayer;
		struct FTrack { EKind Kind; const TCHAR* Title; FSlateColor Tint; };
		static const FTrack Tracks[] = {
			{EKind::Niagara, TEXT("Niagara"), FStyleColors::AccentPurple},
			{EKind::Material, TEXT("材质"), FStyleColors::AccentBlue},
			{EKind::Light, TEXT("灯光"), FStyleColors::AccentOrange},
			{EKind::Screen, TEXT("屏幕"), FStyleColors::AccentRed},
			{EKind::Sound, TEXT("音效"), FStyleColors::AccentGreen},
			{EKind::Music, TEXT("音乐"), FStyleColors::AccentPink}
		};

		static const TCHAR* LayerName(ELayer Layer)
		{
			return Layer == ELayer::Realm ? TEXT("演出世界") : Layer == ELayer::Battlefield ? TEXT("战场") : TEXT("双层");
		}
	}

	void SDskEffects::Construct(const FArguments&, TSharedPtr<SDskPreview> InPreview)
	{
		Preview = InPreview;
		SetClipping(EWidgetClipping::ClipToBounds);
		SetToolTipText(INVTEXT("点击轨道名称打开对应属性，拖动标尺或曲线定位动作时间。曲线为原始包络，右侧显示过滤后的模拟强度。"));
	}

	void SDskEffects::Populate(const FDreamSkillAction* Action)
	{
		const FGuid Next = Action ? Action->StableId : FGuid();
		if (Next != ActionId) { Selection = NAME_None; bMuted = false; bOnlyCurrent = false; }
		ActionId = Next;
		Duration = Action ? Action->DurationMs : 0;
		Events.Reset();
		if (Action) { Events = Action->Effects; }
		RebuildRows();
	}

	void SDskEffects::Filter(bool bEnable)
	{
		bOnlyCurrent = bEnable;
		RebuildRows();
	}

	void SDskEffects::RebuildRows()
	{
		Rows.Reset();
		if (!Events.IsEmpty())
		{
			for (const auto& Track : EffectUI::Tracks)
			{
				const int32 First = Rows.Num();
				for (const auto& Event : Events)
				{
					if (bOnlyCurrent && (Time < Event.StartMs || Time >= Event.EndMs)) { continue; }
					if (Event.Kind == Track.Kind) { Rows.Add(Event); }
				}
				if (Rows.Num() == First) { Rows.AddDefaulted_GetRef().Kind = Track.Kind; }
			}
			if (!Picked())
			{
				const auto* First = Rows.FindByPredicate([](const auto& Row) { return !Row.Id.IsNone(); });
				Selection = First ? First->Id : NAME_None;
			}
		}
		Invalidate(EInvalidateWidgetReason::Layout);
	}

	void SDskEffects::Seek(int32 TimeMs)
	{
		const bool bRebuild = bOnlyCurrent && Events.ContainsByPredicate([this, TimeMs](const auto& Event)
		{
			return (Time >= Event.StartMs && Time < Event.EndMs) != (TimeMs >= Event.StartMs && TimeMs < Event.EndMs);
		});
		Time = TimeMs;
		if (bRebuild) { RebuildRows(); }
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	void SDskEffects::Mute(bool bEnable)
	{
		bMuted = bEnable;
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	const FDreamSkillEffect* SDskEffects::Picked() const
	{
		return Rows.FindByPredicate([this](const auto& Event) { return !Event.Id.IsNone() && Event.Id == Selection; });
	}

	const TCHAR* SDskEffects::Suppression(const FDreamSkillEffect& Event) const
	{
		using namespace EffectUI;
		if (Time < Event.StartMs) { return TEXT("待开始"); }
		if (Time >= Event.EndMs) { return TEXT("已结束"); }
		const auto View = Preview.Pin();
		if (!View || !View->ViewerSample().bActive) { return TEXT("已停演"); }
		if (bMuted && (Event.Kind == EKind::Sound || Event.Kind == EKind::Music)) { return TEXT("静音"); }
		if (!Event.bBudget && View->ViewPolicy() == EDreamSkillViewPolicy::LowBudget) { return TEXT("低预算"); }
		const bool bRealm = View->SpaceSample(Time).bInside;
		if (Event.Layer != ELayer::Both && (Event.Layer == ELayer::Realm) != bRealm) { return TEXT("其他层"); }
		return nullptr;
	}

	FString SDskEffects::Summary() const
	{
		const auto View = Preview.Pin();
		const auto* Event = Picked();
		if (Events.IsEmpty()) { return TEXT("当前动作没有 Effects 声明"); }
		if (!View || !Event) { return FString::Printf(TEXT("%04d ms    当前时段无事件"), Time); }
		const TCHAR* Scene = !View->ViewerSample().bActive ? TEXT("已停演") :
			View->SpaceSample(Time).bInside ? TEXT("演出世界") : TEXT("战场");
		const auto Binding = Event->Asset.IsNone() ? Event->Parameter : Event->Asset;
		return FString::Printf(TEXT("%04d ms    %s    /    %s%s    [%d, %d)    淡入 %d   淡出 %d    强度 %g"),
			Time, Scene, *Event->Id.ToString(), Binding.IsNone() ? TEXT("") : *(TEXT(" · ") + Binding.ToString()),
			Event->StartMs, Event->EndMs, Event->FadeInMs, Event->FadeOutMs, Event->Strength);
	}

	FVector2D SDskEffects::ComputeDesiredSize(float) const
	{
		return FVector2D(640, Ruler + Height * FMath::Max(1, Rows.Num()));
	}

	float SDskEffects::X(const FGeometry& Geo, int32 Ms) const
	{
		const float Width = FMath::Max(1.f, float(Geo.GetLocalSize().X) - Left - Right);
		return Left + Width * (double(Ms) / FMath::Max(Duration, 1));
	}

	int32 SDskEffects::TimeAt(const FGeometry& Geo, float Pixel) const
	{
		const double Width = FMath::Max(1., double(Geo.GetLocalSize().X) - Left - Right);
		return int32(FMath::RoundToInt64(FMath::Clamp((Pixel - Left) / Width, 0., 1.) * Duration));
	}

	int32 SDskEffects::OnPaint(const FPaintArgs&, const FGeometry& Geo, const FSlateRect&, FSlateWindowElementList& Out,
		int32 Layer, const FWidgetStyle& Style, bool) const
	{
		const float Width = Geo.GetLocalSize().X;
		auto Box = [&](int32 Z, float Px, float Py, float W, float H, FLinearColor Color)
		{
			FSlateDrawElement::MakeBox(Out, Layer + Z, Geo.ToPaintGeometry(FVector2f(W,H), FSlateLayoutTransform(FVector2f(Px,Py))),
				FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox")), ESlateDrawEffect::None, Color);
		};
		auto Label = [&](float Px, float Py, const FString& Text, FSlateColor Color, bool Bold = false)
		{
			FSlateDrawElement::MakeText(Out, Layer + 5, Geo.ToPaintGeometry(FVector2f(Width,Height), FSlateLayoutTransform(FVector2f(Px,Py))),
				Text, Studio::Font(9, Bold), ESlateDrawEffect::None, Color.GetColor(Style));
		};
		if (Rows.IsEmpty() || Duration <= 0)
		{
			Label(12, 12, TEXT("打开「星海终焉示例」，或为带 View 的动作添加 Effects。"), FStyleColors::Foreground);
			return Layer + 5;
		}
		const float End = X(Geo, Duration);
		const float Bottom = Ruler + Rows.Num() * Height;
		Label(12, 5, TEXT("类别"), FStyleColors::Foreground);
		Label(85, 5, TEXT("事件"), FStyleColors::Foreground);
		Label(183, 5, TEXT("演出层"), FStyleColors::Foreground);
		Label(End+12, 5, TEXT("包络"), FStyleColors::Foreground);
		Label(End+70, 5, TEXT("状态"), FStyleColors::Foreground);
		Label(End+135, 5, TEXT("输出"), FStyleColors::Foreground);
		const int32 Ticks = FMath::Clamp(int32((End-Left) / 85.f), 2, 12);
		for (int32 I = 0; I <= Ticks; ++I)
		{
			const int32 Ms = int32(int64(Duration) * I / Ticks);
			const float At = X(Geo, Ms);
			Box(1, At, Ruler - 3, 1, Bottom - Ruler + 3, FStyleColors::Secondary.GetColor(Style));
			Label(At - (I == Ticks ? 38.f : 3.f), 5, FString::FromInt(Ms), FStyleColors::Foreground);
		}
		for (int32 I = 0; I < Rows.Num(); ++I)
		{
			const auto& Event = Rows[I];
			const auto& Track = EffectUI::Tracks[int32(Event.Kind)];
			const float Top = Ruler + I * Height;
			const auto Color = Track.Tint.GetColor(Style);
			const bool bPicked = !Selection.IsNone() && Selection == Event.Id;
			Box(0, 0, Top, Width, Height-1, (bPicked ? FStyleColors::SelectParent : FStyleColors::Panel).GetColor(Style));
			Box(2, 1, Top, 3, Height-1, Color);
			Label(12, Top+5, Track.Title, Track.Tint, true);
			if (Event.Id.IsNone()) { Label(85, Top+5, TEXT("—"), FStyleColors::Foreground); continue; }
			const FString Name = Event.Id.ToString();
			Label(85, Top+5, Name.Len() > 12 ? Name.Left(11) + TEXT("…") : Name, FStyleColors::ForegroundHeader, bPicked);
			Label(183, Top+5, EffectUI::LayerName(Event.Layer), FStyleColors::Foreground);
			const float A = X(Geo, Event.StartMs), B = X(Geo, Event.EndMs);
			const TCHAR* Reason = Suppression(Event);
			const float Weight = Event.Weight(Time);
			const float High = Top + 5, Low = Top + Height - 5;
			Box(2, A, High, FMath::Max(1.f, B-A), Low-High, Color.CopyWithNewOpacity(Reason ? .12f : .3f));
			TArray<FVector2f> Points{{A, Low}, {X(Geo, Event.StartMs + Event.FadeInMs), High},
				{X(Geo, Event.EndMs - Event.FadeOutMs), High}, {B, Low}};
			FSlateDrawElement::MakeLines(Out, Layer+3, Geo.ToPaintGeometry(), MoveTemp(Points), ESlateDrawEffect::None,
				Color.CopyWithNewOpacity(Reason ? .55f : 1.f), true, bPicked ? 2.f : 1.5f);
			if (!Reason) { Box(6, X(Geo, Time)-2, Low - Weight * (Low-High)-2, 5, 5, Color); }
			Label(End+12, Top+5, FString::Printf(TEXT("%.0f%%"), Weight * 100.f), FStyleColors::Foreground);
			Label(End+70, Top+5, Reason ? Reason : TEXT("生效"), Reason ? FStyleColors::Foreground : Track.Tint, !Reason);
			Label(End+135, Top+5, FString::Printf(TEXT("%.4g"), Reason ? 0.f : Weight * Event.Strength), FStyleColors::ForegroundHeader);
		}
		Box(4, X(Geo, Time), Ruler-4, 1.5f, Bottom-Ruler+4, FStyleColors::AccentOrange.GetColor(Style));
		return Layer + 6;
	}

	FReply SDskEffects::OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event)
	{
		if (Event.GetEffectingButton() != EKeys::LeftMouseButton || Rows.IsEmpty()) { return FReply::Unhandled(); }
		const FVector2f At(Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()));
		const int32 Index = FMath::FloorToInt((At.Y - Ruler) / Height);
		if (Rows.IsValidIndex(Index) && !Rows[Index].Id.IsNone())
		{
			Selection = Rows[Index].Id;
			Invalidate(EInvalidateWidgetReason::Paint);
			if (At.X < Left || At.X > X(Geo, Duration))
			{
				if (OnEdit) { OnEdit(); }
				return FReply::Handled();
			}
		}
		if (OnJump) { OnJump(TimeAt(Geo, At.X)); }
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}

	FReply SDskEffects::OnMouseMove(const FGeometry& Geo, const FPointerEvent& Event)
	{
		if (!HasMouseCapture() || !OnJump) { return FReply::Unhandled(); }
		OnJump(TimeAt(Geo, Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()).X));
		return FReply::Handled();
	}

	FReply SDskEffects::OnMouseButtonUp(const FGeometry&, const FPointerEvent& Event)
	{
		return Event.GetEffectingButton() == EKeys::LeftMouseButton ? FReply::Handled().ReleaseMouseCapture() : FReply::Unhandled();
	}

	TSharedRef<SWidget> SDskWorkspace::EffectsPane()
	{
		auto Lanes = SAssignNew(Effects, SDskEffects, Preview);
		Effects->OnJump = [this](int32 At) { bPlaying = false; Seek(At); };
		Effects->OnEdit = [this] { InspectEffect(false); };
		auto Toolbar = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Studio::Label(TEXT("离线模拟"), FStyleColors::AccentBlue, 10, true)]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Animation.Backward_End", {}, [this] { bPlaying = false; Seek(0); }, TEXT("回到起点"))]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Animation.Forward", TEXT("播放 / 暂停"), [this] { TogglePlay(); })]
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(8,0)
			[
				SNew(STextBlock).Font(Studio::Font(9, true)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Text_Lambda([this] { return FText::FromString(Effects->Summary()); })
				.ToolTipText_Lambda([this] { return FText::FromString(Effects->Summary()); })
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				Studio::Click(SNew(STextBlock).Font(Studio::Font(9, true))
					.ColorAndOpacity_Lambda([this] { return Effects->OnlyCurrent() ? FStyleColors::AccentBlue : FStyleColors::Foreground; })
					.Text_Lambda([this] { return Effects->OnlyCurrent() ? INVTEXT("仅当前时段") : INVTEXT("全部时段"); }),
					[this] { Effects->Filter(!Effects->OnlyCurrent()); }, TEXT("切换全部时段和当前时段。静音或被预算过滤的事件仍保留。"), FMargin(7, 4))
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				Studio::Click(SNew(STextBlock).Font(Studio::Font(9, true))
					.ColorAndOpacity_Lambda([this] { return Effects->Muted() ? FStyleColors::AccentOrange : FStyleColors::Foreground; })
					.Text_Lambda([this] { return Effects->Muted() ? INVTEXT("模拟静音  开") : INVTEXT("模拟静音  关"); }),
					[this] { Effects->Mute(!Effects->Muted()); }, TEXT("仅过滤音效和音乐的模拟输出，编辑器始终不发声。"), FMargin(7, 4))
			]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Edit", TEXT("编辑事件"), [this] { InspectEffect(false); }, TEXT("在技能属性中调整时间、淡入淡出、强度、演出层和预算"))]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Link", TEXT("源码"), [this] { InspectEffect(true); }, TEXT("定位所选事件的声明"))];
		return Studio::Surface(FStyleColors::Background, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Studio::Surface(FStyleColors::Header, Toolbar, FMargin(9,3))]
			+ SVerticalBox::Slot().FillHeight(1)[SNew(SScrollBox) + SScrollBox::Slot()[Lanes]]
			+ SVerticalBox::Slot().AutoHeight().Padding(10, 4)
			[
				SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Foreground)
				.AutoWrapText(true).Text_Lambda([this]
				{
					const FString Budget = Preview->ViewPolicy() == EDreamSkillViewPolicy::LowBudget ? TEXT("低预算开启，过滤 Budget=false") : TEXT("低预算关闭");
					return FText::FromString(Budget + TEXT("    ·    在角色预览切换观看策略。仅模拟包络与过滤，不渲染事件、不播放声音，也不读取运行时实例。"));
				})
			]);
	}

	void SDskWorkspace::InspectEffect(bool bSource)
	{
		const auto* Event = Effects->Picked();
		if (!Event) { Status = TEXT("请先选择演出事件。"); return; }
		bPlaying = false;
		const FName Id = Event->Id;
		if (bSource)
		{
			FSkillProperties Sheet;
			if (!Sheet.Open(*Document, Selected, Status)) { return; }
			const auto* Site = Sheet.EffectSite(Id);
			if (!Site) { Status = TEXT("当前文件没有此事件的本地声明，请检查继承或模板定义。"); return; }
			Reveal(Sheet.File(), Site->Line, Site->Column);
			Status = TEXT("已定位演出事件    ·    ") + Id.ToString();
			return;
		}
		InspectSkill(true);
		if (PropertyState != Selected || PropertyVersion != Document->Set().Fingerprint)
		{
			Status = TEXT("请先应用或重载现有属性输入。");
			return;
		}
		const auto Area = Properties ? Properties->ExpandEffect(Id) : nullptr;
		if (!Area) { Status = TEXT("此事件没有可编辑的本地属性，请核对共享、继承或只读定义。"); return; }
		PropertyScroll->ScrollDescendantIntoView(Area, false, EDescendantScrollDestination::TopOrLeft);
		Status = TEXT("编辑演出事件    ·    ") + Id.ToString() + TEXT("    ·    应用技能属性后可用 Ctrl+Z 撤销");
	}
}
