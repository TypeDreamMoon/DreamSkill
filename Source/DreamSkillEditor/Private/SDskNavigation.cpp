// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "SDskRigPanel.h"
#include "DskSlate.h"
#include "SDskPreview.h"
#include "SDskRoles.h"
#include "SDskPair.h"
#include "SDskTimeline.h"
#include "SDskEffects.h"
#include "SDskRegisteredTracks.h"
#include "SDskBatch.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::DreamSkill::Editor
{
	TSharedRef<SWidget> SDskWorkspace::Actions()
	{
		FMenuBuilder Menu(true, nullptr);
		TArray<FName> Names = Document->States();
		Names.Insert(TEXT("Idle"), 0);
		for (const auto& Route : Document->Set().Routes) { Names.AddUnique(Route.From); }
		for (FName Name : Names)
		{
			Menu.AddMenuEntry(FText::FromName(Name), {}, FSlateIcon(), FUIAction(FExecuteAction::CreateSPLambda(
				SharedThis(this), [this, Name] { Visit(Name); })));
		}
		return Menu.MakeWidget();
	}

	void SDskWorkspace::StepFrame(int32 Sign)
	{
		bPlaying = false;
		const double Rate = FMath::Max(Document->Set().FrameRate, 1);
		const double Frame = FMath::RoundToDouble(PositionMs * Rate / 1000.0) + Sign;
		Seek(int32(FMath::Clamp<int64>(FMath::RoundToInt64(Frame * 1000.0 / Rate), 0, MAX_int32)));
	}

	TSharedRef<SWidget> SDskWorkspace::Transport()
	{
		return Studio::Surface(FStyleColors::Header, SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SComboButton).ButtonStyle(&Studio::Flat()).ContentPadding(FMargin(5, 2))
				.ToolTipText(INVTEXT("拖动轨道名旁的六点手柄调整顺序，纵向拖动动画可切换通道。也可以右键点击时间轴，或从内容浏览器拖入动画、Niagara 和声音。"))
				.IsEnabled_Lambda([this] { const auto* A = Document->FindAction(Selected); return A && A->DurationMs > 0; })
				.OnGetMenuContent_Lambda([this] { bPlaying = false; return InsertMenu(PositionMs); })
				.ButtonContent()[Studio::Label(TEXT("+ 轨道"), FStyleColors::AccentBlue, 10, true)]
			]
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(2, 0, 6, 0)
			[
				SNew(SComboButton).OnGetMenuContent(this, &SDskWorkspace::Actions)
				.ButtonStyle(&Studio::Flat()).ContentPadding(FMargin(6, 2))
				.ButtonContent()[SNew(STextBlock).Font(Studio::Font(10, true)).ColorAndOpacity(FStyleColors::ForegroundHeader)
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis).ToolTipText_Lambda([this] { return FText::FromName(Selected); })
					.Text_Lambda([this] { return FText::FromName(Selected); })]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 6, 0)
			[
				SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Mono", 10)).ColorAndOpacity(FStyleColors::AccentBlue)
				.Text_Lambda([this]
				{
					if (Horizontal && Horizontal->GetCachedGeometry().GetLocalSize().X < 890.f)
					{
						return FText::FromString(FString::Printf(TEXT("%04d ms"), PositionMs));
					}
					return FText::FromString(FString::Printf(TEXT("%04d ms   %03lld f"), PositionMs,
						FMath::RoundToInt64(double(PositionMs) * Document->Set().FrameRate / 1000.0)));
				})
				.ToolTipText_Lambda([this] { return FText::FromString(FString::Printf(TEXT("第 %lld 帧"),
					FMath::RoundToInt64(double(PositionMs) * Document->Set().FrameRate / 1000.0))); })
			]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Animation.Backward_End", {}, [this] { bPlaying = false; Seek(0); }, TEXT("回到起点"))]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Animation.Backward_Step", {}, [this] { StepFrame(-1); }, TEXT("上一帧"))]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				Studio::Surface(FStyleColors::SelectParent, Studio::Click(SNew(SBox).WidthOverride(17).HeightOverride(17)
				[SNew(SImage).ColorAndOpacity(FStyleColors::AccentBlue).Image_Lambda([this] { return FAppStyle::GetBrush(bPlaying ? "Animation.Pause" : "Animation.Forward"); })],
					[this] { TogglePlay(); }, TEXT("播放 / 暂停    默认空格"), FMargin(11, 5)), 0, true)
			]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Animation.Forward_Step", {}, [this] { StepFrame(1); }, TEXT("下一帧"))]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Animation.Forward_End", {}, [this] { bPlaying = false; Seek(MAX_int32); }, TEXT("跳到末尾"))]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				Studio::Click(SNew(SBox).WidthOverride(17).HeightOverride(17)
					[SNew(SImage).Image(FAppStyle::GetBrush("Animation.Loop.Enabled"))
						.ColorAndOpacity_Lambda([this] { return FSlateColor(bLoop ? FStyleColors::AccentBlue : FStyleColors::Foreground); })],
					[this] { bLoop = !bLoop; SavePreferences(); }, TEXT("循环播放"), FMargin(8, 4))
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				Studio::Click(SNew(SBox).WidthOverride(43).HAlign(HAlign_Center)
					[SNew(STextBlock).Font(Studio::Font(10, true)).ColorAndOpacity(FStyleColors::ForegroundHeader)
						.Text_Lambda([this] { return FText::FromString(FString::Printf(TEXT("%g×"), Speed)); })],
					[this] { Speed = Speed >= 2.f ? 0.25f : Speed * 2.f; SavePreferences(); }, TEXT("播放速度   0.25× / 0.5× / 1× / 2×"), FMargin(0, 4))
			]
			+ SHorizontalBox::Slot().FillWidth(0.32f)[SNew(SBox)]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.ChevronDown", TEXT("折叠"), [this] { Timeline->FoldAll(); }, TEXT("折叠或展开所有同类轨道，单独切换可点轨道左侧箭头"))]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				Studio::Click(SNew(STextBlock).Text(INVTEXT("磁吸")).Font(Studio::Font(9))
					.ColorAndOpacity_Lambda([this] { return Timeline && Timeline->bMagnet ? FStyleColors::AccentBlue : FStyleColors::Foreground; }),
					[this] { Timeline->bMagnet = !Timeline->bMagnet; SavePreferences(); }, TEXT("吸附到时间标记、相邻片段、播放头和镜头。Shift 暂停全部吸附。"), FMargin(5, 5))
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				Studio::Click(SNew(STextBlock).Text(INVTEXT("帧吸附")).Font(Studio::Font(9))
					.ColorAndOpacity_Lambda([this] { return FSlateColor(Timeline && Timeline->bSnap ? FStyleColors::AccentBlue : FStyleColors::Foreground); }),
					[this] { Timeline->bSnap = !Timeline->bSnap; SavePreferences(); }, TEXT("按帧吸附，按住 Shift 临时精确到毫秒"), FMargin(6, 5))
			]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Minus", {}, [this] { Timeline->Zoom(0.67f); }, TEXT("缩小"))]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Plus", {}, [this] { Timeline->Zoom(1.5f); }, TEXT("放大"))]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool(NAME_None, TEXT("适配"), [this] { Timeline->Zoom(0); Horizontal->ScrollToStart(); }, TEXT("显示整个动作"))],
			FMargin(7, 5));
	}

	void SDskWorkspace::Seek(int32 AtMs)
	{
		PositionMs = FMath::Clamp(AtMs, 0, Timeline->EndTime());
		Timeline->Seek(PositionMs);
		Effects->Seek(PositionMs);
		Preview->Sample(PositionMs);
		Paired->Sample(PositionMs);
		Rig->Sample(PositionMs);
		Registered->Seek(PositionMs);
	}

	void SDskWorkspace::TogglePlay()
	{
		if (bPlaying) { bPlaying = false; return; }
		const auto* Action = Document->FindAction(Selected);
		if (!Action || !Action->DurationMs) { return; }
		bPlaying = true;
		ElapsedMs = PositionMs == Timeline->EndTime() ? 0 : PositionMs;
		if (!Clock.IsValid())
		{
			Clock = RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SDskWorkspace::Play));
		}
	}

	EActiveTimerReturnType SDskWorkspace::Play(double Now, float Delta)
	{
		const auto* Action = Document->FindAction(Selected);
		if (bPlaying && Action)
		{
			ElapsedMs += Delta * Speed * 1000.0;
			const int32 End = Timeline->EndTime();
			if (bLoop && End && ElapsedMs >= End)
			{
				ElapsedMs = FMath::Fmod(ElapsedMs, double(End));
			}
			ElapsedMs = FMath::Min(ElapsedMs, double(End));
			Seek(int32(ElapsedMs));
			if (PositionMs < End) { return EActiveTimerReturnType::Continue; }
		}
		bPlaying = false;
		Clock.Reset();
		return EActiveTimerReturnType::Stop;
	}

	void SDskWorkspace::Pick(FGuid Id, bool bDefinition)
	{
		const auto* Mapping = Document->Set().ClipSources.Find(Id);
		if (!Mapping) { return; }
		Clip = Id;
		bSkillSheet = false;
		bPlaying = false;
		const auto& Site = bDefinition && !Mapping->DefinitionFile.IsEmpty() ? Mapping->Definition : Mapping->Site;
		Show(bDefinition && !Mapping->DefinitionFile.IsEmpty() ? Mapping->DefinitionFile : Mapping->File, Site.Line, Site.Column);
		Timeline->FocusClip(Id);
		FocusPane(EPane::Details);
		BuildDetails();
		if (bDefinition) { FocusPane(EPane::Source); }
		BuildLibrary();
		if (const auto* Action = Document->FindAction(Selected))
		{
			for (const auto& Item : Action->Clips)
			{
				if (Item.StableId == Id) { Seek(Item.StartMs); break; }
			}
		}
	}

	void SDskWorkspace::Select(FName State, int32 AtMs, FGuid Via)
	{
		bPlaying = false;
		Selected = State;
		Clip.Invalidate();
		FString Slot, Action;
		if (State.ToString().Split(TEXT("."), &Slot, &Action)) { Expanded.Add(FName(*Slot)); }
		if (CompiledDetails || PaneManager->FindExistingLiveTab(FTabId("DreamSkill.Compiled"))) { InspectCompiledAction(); }
		Preview->Configure(*Document, State);
		Roles->Configure(Document->Set(), Document->FindAction(State), State);
		Timeline->Populate(Document->FindAction(State), Document->Set().FrameRate, Preview->Shots().Markers(), Document->Set().Channels);
		Paired->Configure(Document->FindAction(State));
		Effects->Populate(Document->FindAction(State));
		Registered->Configure(State);
		Rig->Configure(Document, State);
		BuildLibrary();
		BuildDetails();
		Seek(AtMs);
		DrawRoutes(Via);
		if (BatchPanel) { BatchPanel->Refresh(Document, Selected); }
	}

}
