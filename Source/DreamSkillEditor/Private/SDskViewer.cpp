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
				.Visibility_Lambda([this, Value]
				{
					const bool bSpaceOnly = Value == EPolicy::Full || Value == EPolicy::LowBudget;
					return bSpaceOnly && !Action.Space.bEnabled ? EVisibility::Collapsed : EVisibility::Visible;
				})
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
		Option(EPolicy::Full, TEXT("完整"), TEXT("按 Space 的完整输出尺寸预演切入与交还，不加载独立世界"));
		Option(EPolicy::LowBudget, TEXT("低预算"), TEXT("预演低预算输出请求。这里的像素数来自声明，不是性能测量。"));
		Option(EPolicy::World, TEXT("原场景"), TEXT("World   ·   在原场景采样镜头，不应用局部曝光"));
		Option(EPolicy::Override, TEXT("局部覆盖"), TEXT("Override   ·   在同一场景按时间区间应用本地曝光补偿"));
		Option(EPolicy::Short, TEXT("短版"), TEXT("Short   ·   仅预览切入前的起手镜头"));
		Option(EPolicy::Off, TEXT("关闭"), TEXT("Off   ·   停止本地演出，动作时间和角色姿态继续推进"));
		return SNew(SBox).Visibility_Lambda([this] { return Action.View.bEnabled ? EVisibility::Visible : EVisibility::Collapsed; })
			[Studio::Surface(FStyleColors::Panel, Choices, FMargin(6, 4))];
	}

	FString SDskPreview::SpaceStatus() const
	{
		const auto& Spec = Action.Space;
		if (!Spec.bEnabled) { return {}; }
		const auto State = SpaceSample(TimeMs);
		if (State.bSkipped) { return FString::Printf(TEXT("已跳过本地显示    ·    %d ms"), SkipMs); }
		if (State.bFallback)
		{
			return State.LocalPolicy == EDreamSkillViewPolicy::Short ? TEXT("首帧未就绪    ·    回退短版") : TEXT("首帧未就绪    ·    回退原场景");
		}
		if (TimeMs >= Spec.ReturnMs && State.bRequested) { return TEXT("交还后    ·    主场景"); }
		if (State.bInside) { return FString::Printf(TEXT("独立空间时段    ·    请求 %d × %d"), State.Size.X, State.Size.Y); }
		if (State.bRequested && TimeMs < Spec.EnterMs) { return TEXT("切入前    ·    预热时段"); }
		if (Policy == EDreamSkillViewPolicy::Off) { return TEXT("关闭    ·    无空间请求"); }
		if (Policy == EDreamSkillViewPolicy::Short) { return TEXT("短版    ·    无空间请求"); }
		return TEXT("仅原场景    ·    无空间请求");
	}

	TSharedRef<SWidget> SDskPreview::SpaceInspector()
	{
		auto Box = SNew(SVerticalBox);
		const auto& Spec = Action.Space;
		const FString Kind = Spec.Mode == EDreamSkillSpaceMode::Hybrid ? TEXT("混合") : TEXT("独立");
		const FString Fallback = Spec.Fallback == EDreamSkillSpaceFallback::Short ? TEXT("短版") : TEXT("原场景");
		const auto Info = FString::Printf(TEXT("%s   /   %s   ·   %s   ·   失败回退%s"), *Spec.Scene.ToString(),
			*Spec.Role.ToString(), *Kind, *Fallback);
		Box->AddSlot().AutoHeight().Padding(0, 1, 0, 4)
			[Studio::Label(Info, FStyleColors::ForegroundHeader, 10, true)];
		Box->AddSlot().AutoHeight()
		[
			SNew(STextBlock).AutoWrapText(true).Font(Studio::Font(9, true))
				.ColorAndOpacity_Lambda([this]
				{
					const auto State = SpaceSample(TimeMs);
					return State.bFallback || State.bSkipped ? FStyleColors::AccentOrange : FStyleColors::AccentBlue;
				})
				.Text_Lambda([this] { return FText::FromString(SpaceStatus()); })
		];
		Box->AddSlot().AutoHeight().Padding(0, 3)
		[
			SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Foreground).AutoWrapText(true)
				.Text_Lambda([this]
				{
					const FIntPoint Full = Action.Space.Size, Low = Action.Space.BudgetSize;
					const double Ratio = 100. * Low.X * Low.Y / FMath::Max(1., double(Full.X) * Full.Y);
					return FText::FromString(FString::Printf(TEXT("完整 %d × %d    ·    低预算 %d × %d（%.0f%% 像素）"),
						Full.X, Full.Y, Low.X, Low.Y, Ratio));
				})
		];
		auto Controls = SNew(SHorizontalBox);
		auto Button = [&](bool bSkip)
		{
			Controls->AddSlot().FillWidth(1).Padding(1, 2)
			[
				SNew(SBox).IsEnabled_Lambda([this, bSkip]
				{
					if (bSkip) { return SkipMs >= 0 || LocalView.bActive; }
					return Policy == EDreamSkillViewPolicy::Authored || Policy == EDreamSkillViewPolicy::Full
						|| Policy == EDreamSkillViewPolicy::LowBudget;
				})
				[
					Studio::Surface(FStyleColors::SelectParent, Studio::Click(
						SNew(STextBlock).Justification(ETextJustify::Center).Font(Studio::Font(9, true))
							.ColorAndOpacity(FStyleColors::ForegroundHeader)
							.Text_Lambda([this, bSkip]
							{
								if (bSkip) { return SkipMs >= 0 ? INVTEXT("撤销跳过") : INVTEXT("跳过本地显示"); }
								return bSpaceReady ? INVTEXT("模拟首帧未就绪") : INVTEXT("重演首帧就绪");
							}),
						[this, bSkip]
						{
							if (bSkip) { SkipLocalView(SkipMs < 0); }
							else { SetSpaceReady(!bSpaceReady); }
						}, bSkip ? TEXT("从当前帧停止本地显示，倒拖到该帧之前可复查。动作和命中标记不变。")
							: TEXT("从起点重新预演首帧条件。错过切入时机时按声明回退。"), FMargin(3, 4)), 0, true)
				]
			];
		};
		Button(true);
		Button(false);
		Box->AddSlot().AutoHeight()[Controls];
		Box->AddSlot().AutoHeight().Padding(0, 3, 0, 0)
			[SNew(STextBlock).Font(Studio::Font(9)).AutoWrapText(true).ColorAndOpacity(FStyleColors::Foreground)
				.Text(INVTEXT("离线预演时序与机位，未加载独立世界。HUD 和输入仅显示策略。"))];
		return Studio::Surface(FStyleColors::Panel, Box, FMargin(8, 6), true);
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
					if (Action.Space.bEnabled && SpaceSample(TimeMs).bSkipped) { return INVTEXT("本地预览    /    已跳过"); }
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
		if (Action.Space.bEnabled) { Panel->AddSlot().AutoHeight().Padding(0, 4)[SpaceInspector()]; }
		else { Panel->AddSlot().AutoHeight().Padding(0, 5, 0, 6)
		[
			SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FStyleColors::Foreground).Font(Studio::Font(9))
				.Text(INVTEXT("仅当前视口改变曝光。HUD 和输入显示本地玩家的策略，不控制编辑器或其他玩家。"))
		]; }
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
