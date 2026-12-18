// Copyright DreamMoon. All Rights Reserved.

#include "SDskPreview.h"
#include "DskSlate.h"

namespace UE::DreamSkill::Editor
{
	TSharedRef<SWidget> SDskPreview::ViewerBar()
	{
		using EPolicy = EDreamSkillViewPolicy;
		auto Choices = SNew(SHorizontalBox);
		auto Option = [&](EPolicy Value, const TCHAR* Title, const TCHAR* Tip)
		{
			Choices->AddSlot().FillWidth(1).Padding(2, 0)
			[
				SNew(SBorder).BorderImage(&Studio::Round).Padding(0)
				.BorderBackgroundColor_Lambda([this, Value] { return Policy == Value ? FStyleColors::SelectParent : FStyleColors::Panel; })
				[
					Studio::Click(SNew(STextBlock).Text(FText::FromString(Title)).Font(Studio::Font(9, true))
						.Justification(ETextJustify::Center).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						.ColorAndOpacity_Lambda([this, Value] { return Policy == Value ? FStyleColors::AccentBlue : FStyleColors::Foreground; }),
						[this, Value] { SetViewPolicy(Value); }, Tip, FMargin(4, 5))
				]
			];
		};
		Option(EPolicy::Authored, TEXT("按声明"), TEXT("按当前动作的 View 声明采样，不修改源码"));
		Option(EPolicy::World, TEXT("原场景"), TEXT("World   ·   在原场景采样镜头，不应用局部曝光"));
		Option(EPolicy::Override, TEXT("局部覆盖"), TEXT("Override   ·   在同一场景按时间区间应用本地曝光补偿"));
		Option(EPolicy::Short, TEXT("短版"), TEXT("Short   ·   仅预览切入前的起手镜头"));
		Option(EPolicy::Off, TEXT("关闭"), TEXT("Off   ·   停止本地演出，动作时间和角色姿态继续推进"));
		return SNew(SBox).Visibility_Lambda([this] { return Action.View.bEnabled ? EVisibility::Visible : EVisibility::Collapsed; })
			[Studio::Surface(FStyleColors::Panel, Choices, FMargin(6, 4))];
	}

	TSharedRef<SWidget> SDskPreview::ViewInspector(TFunction<void(int32)> Jump, TFunction<void()> Edit)
	{
		auto Panel = SNew(SVerticalBox);
		Panel->AddSlot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Font(Studio::Font(10, true)).ColorAndOpacity(FStyleColors::AccentBlue)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Text_Lambda([this]
				{
					if (Policy == EDreamSkillViewPolicy::Off) { return INVTEXT("本地预览    /    已关闭"); }
					if (!LocalView.bActive) { return INVTEXT("本地预览    /    已恢复"); }
					if (Policy == EDreamSkillViewPolicy::Short) { return INVTEXT("本地预览    /    短版起手"); }
					if (TimeMs >= Action.View.ReturnMs) { return INVTEXT("本地预览    /    回场"); }
					if (TimeMs < Action.View.EnterMs) { return INVTEXT("本地预览    /    起手"); }
					return LocalView.Mode == EDreamSkillViewMode::Override ? INVTEXT("本地预览    /    局部覆盖") : INVTEXT("本地预览    /    原场景");
				})
			]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.C++", TEXT("编辑声明"), MoveTemp(Edit),
				TEXT("技能属性中的「观看者演出 · View」可调整时间、曝光与本地输入限制"))]
		];
		Panel->AddSlot().AutoHeight().Padding(0, 4)
		[
			SNew(STextBlock).Font(Studio::Font(10, true)).ColorAndOpacity(FStyleColors::ForegroundHeader).AutoWrapText(true)
			.Text_Lambda([this]
			{
				FMinimalViewInfo Final;
				int32 At;
				const bool bInset = RigVisible() && RigFrame(Final, At);
				const TCHAR* Shot = bInset ? TEXT("画中画") : ViewerCamera() ? TEXT("演出镜头") : TEXT("自由视角");
				return FText::FromString(FString::Printf(TEXT("%d ms     ·     %s  %.1f°     ·     曝光补偿  %+.2f EV"), TimeMs, Shot, bInset ? Final.FOV : ViewAngle(), LocalView.Exposure));
			})
		];
		auto Flags = SNew(SHorizontalBox);
		auto Flag = [&](const TCHAR* Label, bool FDreamSkillViewSample::*Field, const TCHAR* Active, const TCHAR* Inactive)
		{
			Flags->AddSlot().FillWidth(1).Padding(1, 2)
			[
				Studio::Surface(FStyleColors::Recessed, SNew(STextBlock).Font(Studio::Font(9, true)).Justification(ETextJustify::Center)
					.Text_Lambda([this, Label, Field, Active, Inactive]
					{
						return FText::FromString(FString(Label) + TEXT("   ") + (LocalView.*Field ? Active : Inactive));
					})
					.ColorAndOpacity_Lambda([this, Field] { return LocalView.*Field ? FStyleColors::AccentOrange : FStyleColors::Foreground; }),
					FMargin(3, 5), true)
			];
		};
		Flag(TEXT("HUD"), &FDreamSkillViewSample::bHideHUD, TEXT("隐藏"), TEXT("保留"));
		Flag(TEXT("移动"), &FDreamSkillViewSample::bBlockMove, TEXT("限制"), TEXT("放行"));
		Flag(TEXT("视角"), &FDreamSkillViewSample::bBlockLook, TEXT("限制"), TEXT("放行"));
		Panel->AddSlot().AutoHeight()[Flags];
		Panel->AddSlot().AutoHeight().Padding(0, 5, 0, 6)
		[
			SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FStyleColors::Foreground).Font(Studio::Font(9))
				.Text(INVTEXT("仅当前视口改变曝光。HUD 和输入显示本地玩家的策略，不控制编辑器或其他玩家。"))
		];
		TArray<FName> Pins;
		Action.Markers.GetKeys(Pins);
		Pins.Sort([this](FName A, FName B) { return Action.Markers[A] < Action.Markers[B]; });
		for (int32 Start = 0; Start < Pins.Num(); Start += 3)
		{
			auto Row = SNew(SHorizontalBox);
			for (int32 I = Start; I < FMath::Min(Pins.Num(), Start + 3); ++I)
			{
				const FName Name = Pins[I];
				const int32 Ms = Action.Markers.FindChecked(Name);
				Row->AddSlot().FillWidth(1).Padding(1, 2)
				[
					Studio::Surface(FStyleColors::Panel, Studio::Click(SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[SNew(STextBlock).Font(Studio::Font(9, true)).Justification(ETextJustify::Center)
							.OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text(FText::FromName(Name))
							.ColorAndOpacity_Lambda([this, Ms] { return TimeMs == Ms ? FStyleColors::AccentOrange : FStyleColors::ForegroundHeader; })]
						+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
						[Studio::Label(FString::FromInt(Ms) + TEXT(" ms"), FStyleColors::Foreground, 9)],
						[Jump, Ms] { Jump(Ms); }, TEXT("播放头跳到 ") + Name.ToString(), FMargin(3, 4)), 0, true)
				];
			}
			Panel->AddSlot().AutoHeight()[Row];
		}
		return Studio::Surface(FStyleColors::Header, Panel, FMargin(9, 6), true);
	}
}
