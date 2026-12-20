// Copyright DreamMoon. All Rights Reserved.

#include "SDskSandbox.h"
#include "DreamSkillSandbox.h"
#include "DskSlate.h"
#include "DskWorkspace.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "PropertyCustomizationHelpers.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SOverlay.h"
#include "Engine/World.h"

namespace UE::DreamSkill::Editor
{
	// SceneCapture final color can carry zero alpha even in a fully opaque arena.
	class SDskBattleImage final : public SImage
	{
	public:
		virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
			FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle&, bool) const override
		{
			const auto* Image = GetImageAttribute().Get();
			if (Image && Image->GetResourceObject())
			{
				FSlateDrawElement::MakeBox(Elements, Layer, Geometry.ToPaintGeometry(), Image, ESlateDrawEffect::IgnoreTextureAlpha);
			}
			return Layer;
		}
	};

	void SDskSandbox::Construct(const FArguments&, TSharedPtr<FWorkspace> InDocument)
	{
		Document = MoveTemp(InDocument);
		SetDefaults();
		Activation = FSlateApplication::Get().OnApplicationActivationStateChanged().AddSP(this, &SDskSandbox::OnAppActivation);
		Brush.DrawAs = ESlateBrushDrawType::Image;
		Brush.SetImageSize(FVector2f(1280, 720));
		TSharedPtr<SDskBattleImage> Image;
		auto Preview = SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
				[
					SAssignNew(Image, SDskBattleImage).Image(&Brush).OnMouseButtonDown(this, &SDskSandbox::Mouse)
				]
			]
			+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Font(Studio::Font(13, true)).Justification(ETextJustify::Center).AutoWrapText(true)
				.Visibility_Lambda([this] { return Brush.GetResourceObject() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
				.Text_Lambda([this]
				{
					if (State().SeekingMs != INDEX_NONE) { return Hint(); }
					if (!Message.IsEmpty()) { return FText::FromString(Message); }
					if (!State().Error.IsEmpty()) { return FText::FromString(State().Error); }
					return Session ? FText::FromString(State().Status) : INVTEXT("选择场地和角色参数，点击「开始实战」\n使用当前草稿，不保存技能文件");
				})
			];
		Screen = Image;
		ChildSlot
		[
			Studio::Surface(FStyleColors::Background, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Transport()]
			+ SVerticalBox::Slot().FillHeight(1).Padding(0, 4)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
				[
					SNew(SBox).WidthOverride(284).Visibility_Lambda([this] { return bSettings ? EVisibility::Visible : EVisibility::Collapsed; })
					[
						Studio::Surface(FStyleColors::Panel, SNew(SScrollBox)
						+ SScrollBox::Slot()[Settings()]
						+ SScrollBox::Slot().Padding(0, 14, 0, 0)[Controls()], FMargin(10, 8))
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						Studio::Surface(FStyleColors::Header, SNew(STextBlock).Text(this, &SDskSandbox::Summary)
							.Font(Studio::Font(10, true)).OverflowPolicy(ETextOverflowPolicy::Ellipsis), FMargin(10, 7))
					]
					+ SVerticalBox::Slot().FillHeight(1).Padding(0, 3)[Studio::Surface(FStyleColors::Background, Preview)]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0)
						[SNew(STextBlock).Font(Studio::Font(10, true)).ColorAndOpacity(FStyleColors::AccentBlue).Text_Lambda([this]
						{ return FText::FromString(FString::Printf(TEXT("%d / %d ms"), ScrubMs >= 0 ? ScrubMs : State().Frame.Ms, State().LengthMs)); })]
						+ SHorizontalBox::Slot().FillWidth(1).Padding(6, 4)
						[
							SNew(SSlider).IsEnabled_Lambda([this] { return CanControl() && State().LengthMs > 0; })
							.Value_Lambda([this] { return float(ScrubMs >= 0 ? ScrubMs : State().Frame.Ms) / FMath::Max(1, State().LengthMs); })
							.OnMouseCaptureBegin_Lambda([this]
							{
								if (!CanControl()) { return; }
								ReleaseKeys();
								Session->Pause(true);
								ScrubMs = State().Frame.Ms;
							})
							.OnValueChanged_Lambda([this](float Value)
							{
								const int32 At = FMath::RoundToInt(Value * State().LengthMs);
								if (ScrubMs >= 0) { ScrubMs = At; }
								else { Seek(At); }
							})
							.OnMouseCaptureEnd_Lambda([this]
							{
								const int32 At = ScrubMs;
								ScrubMs = INDEX_NONE;
								if (At >= 0 && At != State().Frame.Ms) { Seek(At); }
							})
							.ToolTipText(INVTEXT("在记录中定位并暂停。继续输入会改写之后的记录。"))
						]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SNew(SBox).WidthOverride(92).IsEnabled_Lambda([this] { return CanControl(); })
							[SNew(SNumericEntryBox<int32>).MinValue(0).Value_Lambda([this] { return TOptional<int32>(State().Frame.Ms); })
								.OnValueCommitted_Lambda([this](int32 At, ETextCommit::Type Why) { if (Why == ETextCommit::OnEnter) { Seek(At); } })
								.ToolTipText(INVTEXT("输入毫秒数后按 Enter 定位"))]
						]
					]
					+ SVerticalBox::Slot().FillHeight(.30f).MaxHeight(170).Padding(0, 4, 0, 0)[Monitor()]
				]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				Studio::Surface(FStyleColors::Header, SNew(STextBlock).Text(this, &SDskSandbox::Hint).ToolTipText(this, &SDskSandbox::Hint)
					.Font(Studio::Font(10)).OverflowPolicy(ETextOverflowPolicy::Ellipsis).ColorAndOpacity_Lambda([this]
					{ return !State().Error.IsEmpty() || Listening != INDEX_NONE ? FStyleColors::AccentOrange : FStyleColors::ForegroundHeader; }), FMargin(10, 6))
			], FMargin(5))
		];
	}

	TSharedRef<SWidget> SDskSandbox::Transport()
	{
		auto Buttons = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool({}, TEXT("设置"), [this] { bSettings = !bSettings; }, TEXT("展开或收起场地和按键设置"))]
			+ SHorizontalBox::Slot().AutoWidth().Padding(3, 0)
			[Studio::Surface(FStyleColors::Primary, Studio::Tool("Icons.Play", TEXT("开始实战"), [this] { Start(); },
				TEXT("以当前设置和内存草稿开启新记录，替换上一局"), FStyleColors::ForegroundHover), 0, true)]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SHorizontalBox).IsEnabled_Lambda([this] { return State().bReady && State().SeekingMs == INDEX_NONE; })
				+ SHorizontalBox::Slot().AutoWidth()
				[Studio::Click(SNew(STextBlock).Text_Lambda([this] { return State().bPaused ? INVTEXT("继续") : INVTEXT("暂停"); }),
					[this] { ReleaseKeys(); Session->Pause(!State().bPaused); FSlateApplication::Get().SetKeyboardFocus(AsShared()); }, {}, FMargin(10, 5))]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool({}, TEXT("单步"), [this] { ReleaseKeys(); Session->Pause(true); Session->SingleStep(); }, TEXT("推进 16 ms"))]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool({}, TEXT("重置"), [this] { Reset(); }, TEXT("沿用本局的配置和草稿，清空记录并重新开始"))]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool({}, TEXT("回放"), [this] { ReleaseKeys(); Session->Replay(); UpdateOutput(); })]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Save", TEXT("导出记录"), [this]
				{
					FString File;
					Message = Session->SaveTrace(File) ? TEXT("已导出    ") + File : FString(TEXT("导出记录失败"));
				})]
			]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool({}, TEXT("结束"), [this] { Stop(); }, TEXT("关闭当前世界并清空记录"))];

		return Studio::Surface(FStyleColors::Panel, SNew(SScrollBox).Orientation(Orient_Horizontal)
			+ SScrollBox::Slot()[Buttons], FMargin(4));
	}

	TSharedRef<SWidget> SDskSandbox::SlotMenu()
	{
		FMenuBuilder Menu(true, nullptr);
		TArray<FName> Names;
		Document->Set().Slots.GetKeys(Names);
		Names.Sort(FNameLexicalLess());
		for (FName Name : Names)
		{
			Menu.AddMenuEntry(FText::FromName(Name), {}, {}, FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this),
				[this, Name] { Config.DraftSlot = Name; })));
		}
		return Menu.MakeWidget();
	}

	TSharedRef<SWidget> SDskSandbox::Settings()
	{
		using Sandbox::EMap;
		auto Maps = SNew(SHorizontalBox);
		for (EMap Map : { EMap::Court, EMap::Barricade, EMap::Level })
		{
			const TCHAR* Label = Map == EMap::Court ? TEXT("演武场") : Map == EMap::Barricade ? TEXT("路障场") : TEXT("测试关卡");
			Maps->AddSlot().FillWidth(1)[Studio::Click(SNew(STextBlock).Text(FText::FromString(Label)).Justification(ETextJustify::Center)
				.ColorAndOpacity_Lambda([this, Map] { return Config.Map == Map ? FStyleColors::AccentBlue : FStyleColors::Foreground; }),
				[this, Map] { Config.Map = Map; }, {}, FMargin(4, 6))];
		}
		auto Box = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Studio::Label(TEXT("开局设置"), FStyleColors::ForegroundHeader, 11, true)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 7)[Studio::Surface(FStyleColors::Header, Maps, 2, true)]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SVerticalBox).Visibility_Lambda([this] { return Config.Map == EMap::Level ? EVisibility::Visible : EVisibility::Collapsed; })
				+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FStyleColors::AccentOrange)
					.Text(INVTEXT("仅选择获准运行的非流式测试关卡。启动时可能执行关卡的 BeginPlay。"))]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 5)
				[SNew(SObjectPropertyEntryBox).AllowedClass(UWorld::StaticClass()).DisplayThumbnail(false)
					.ObjectPath_Lambda([this] { return Config.Level.ToString(); })
					.OnObjectChanged_Lambda([this](const FAssetData& Asset) { Config.Level = Asset.GetSoftObjectPath(); })]
			];
		auto Number = [&Box](const TCHAR* Title, int32& Value, int32 Min, int32 Max)
		{
			Box->AddSlot().AutoHeight().Padding(2, 2)
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Studio::Label(Title)]
				+ SHorizontalBox::Slot().FillWidth(1)
				[SNew(SNumericEntryBox<int32>).AllowSpin(true).MinValue(Min).MaxValue(Max)
					.Value_Lambda([&Value] { return TOptional<int32>(Value); })
					.OnValueChanged_Lambda([&Value](int32 V) { Value = V; })
					.OnValueCommitted_Lambda([&Value, Min, Max](int32 V, ETextCommit::Type) { Value = FMath::Clamp(V, Min, Max); })]];
		};
		Number(TEXT("玩家生命"), Config.HeroHP, 1, 9999);
		Number(TEXT("对手数量"), Config.Enemies, 1, 3);
		Number(TEXT("对手生命"), Config.EnemyHP, 1, 9999);
		Number(TEXT("距离  cm"), Config.Distance, 100, 1200);
		auto Check = [](const TCHAR* Title, bool& Value)
		{
			return SNew(SCheckBox).IsChecked_Lambda([&Value] { return Value ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([&Value](ECheckBoxState V) { Value = V == ECheckBoxState::Checked; })[Studio::Label(Title)];
		};
		Box->AddSlot().AutoHeight().Padding(2, 8)
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1)[Check(TEXT("首位友方"), Config.bFriendly)]
				+ SHorizontalBox::Slot().FillWidth(1)[Check(TEXT("开局 AI"), Config.bAI)]];
		Box->AddSlot().AutoHeight().Padding(2, 2)
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Studio::Label(TEXT("草稿槽"))]
				+ SHorizontalBox::Slot().FillWidth(1)[SNew(SComboButton).OnGetMenuContent(this, &SDskSandbox::SlotMenu)
					.ButtonContent()[SNew(STextBlock).Text_Lambda([this] { return FText::FromName(Slot()); }).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]]];
		Box->AddSlot().AutoHeight().Padding(2, 5)[Studio::Label(TEXT("场地和角色设置在开始实战时生效"), FStyleColors::Foreground, 9)];
		return Box;
	}

	TSharedRef<SWidget> SDskSandbox::Controls()
	{
		auto Box = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Studio::Label(TEXT("操作与按键"), FStyleColors::ForegroundHeader, 11, true)]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool({}, TEXT("恢复默认"), [this] { SetDefaults(); })]];
		Box->AddSlot().AutoHeight().Padding(0, 2, 0, 6)[Studio::Label(TEXT("点击动作施放，点击键名改键"), FStyleColors::Foreground, 9)];
		for (int32 Index = 0; Index < Bindings.Num(); ++Index)
		{
			const auto& Binding = Bindings[Index];
			TSharedRef<SWidget> Title = Studio::Label(Binding.Label);
			if (Binding.Command != Sandbox::ECommand::Move)
			{
				Title = SNew(SBox).IsEnabled_Lambda([this] { return CanControl(); })
				[Studio::Click(Studio::Label(Binding.Label, FStyleColors::AccentBlue), [this, Command = Binding.Command]
				{
					Activate(Command);
					FSlateApplication::Get().SetKeyboardFocus(AsShared());
				}, TEXT("发送战斗指令"), FMargin(0, 3))];
			}
			Box->AddSlot().AutoHeight().Padding(4, 1)
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Title]
				+ SHorizontalBox::Slot().FillWidth(1)
				[Studio::Surface(FStyleColors::Header, Studio::Click(SNew(STextBlock).Justification(ETextJustify::Center)
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text_Lambda([this, Index]
					{ return Listening == Index ? INVTEXT("按下新键…") : Bindings[Index].Key.GetDisplayName(); }), [this, Index]
					{
						ReleaseKeys();
						Listening = Index;
						FSlateApplication::Get().SetKeyboardFocus(AsShared());
					}, TEXT("改键仅本工作区有效，重复按键将互换"), FMargin(4, 3)), 0, true)]];
		}
		return Box;
	}
}
