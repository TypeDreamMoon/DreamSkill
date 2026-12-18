// Copyright DreamMoon. All Rights Reserved.

#include "SDskSkillProperties.h"
#include "DskSlate.h"
#include "DskWorkspace.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SExpandableArea.h"

namespace UE::DreamSkill::Editor
{
	namespace PropertyLabels
	{
		struct FLabel { const TCHAR* Key; const TCHAR* Title; const TCHAR* Example; };
		static const FLabel Labels[] = {
			{TEXT("Name"), TEXT("显示名"), TEXT("技能名称")},
			{TEXT("Type"), TEXT("类型"), TEXT("Active / Passive")},
			{TEXT("Ability"), TEXT("能力"), TEXT("GA_Skill")},
			{TEXT("Entry"), TEXT("入口动作"), TEXT("动作 ID")},
			{TEXT("Tags"), TEXT("标签"), TEXT("[Skill.Melee]")},
			{TEXT("Cooldown"), TEXT("冷却"), TEXT("2s")},
			{TEXT("Blocked"), TEXT("阻止标签"), TEXT("[State.Dead]")},
			{TEXT("Target"), TEXT("目标"), TEXT("Enemy")},
			{TEXT("MaxDistance"), TEXT("最大距离"), TEXT("300cm")},
			{TEXT("When"), TEXT("条件"), TEXT("条件表达式")},
			{TEXT("On"), TEXT("触发事件"), TEXT("事件 ID")},
			{TEXT("Chance"), TEXT("概率"), TEXT("0 到 1")},
			{TEXT("Dedup"), TEXT("去重"), TEXT("事件标识")},
			{TEXT("Duration"), TEXT("时长"), TEXT("500ms / 30f")},
			{TEXT("Instant"), TEXT("即时动作"), TEXT("true / false")},
			{TEXT("FrameRate"), TEXT("帧率"), TEXT("60")},
			{TEXT("Stage"), TEXT("演出文件"), TEXT("演出名.dstage")},
			{TEXT("StageClock"), TEXT("演出时钟"), TEXT("Action")},
			{TEXT("Mode"), TEXT("观看模式"), TEXT("World / Override")},
			{TEXT("Enter"), TEXT("切入"), TEXT("@EnterStage")},
			{TEXT("Return"), TEXT("回场"), TEXT("@Return")},
			{TEXT("Recover"), TEXT("恢复"), TEXT("@Recover")},
			{TEXT("Exposure"), TEXT("曝光补偿"), TEXT("-1.5")},
			{TEXT("Fade"), TEXT("淡变时长"), TEXT("100ms")},
			{TEXT("Start"), TEXT("开始"), TEXT("@EnterStage / 350ms")},
			{TEXT("End"), TEXT("结束"), TEXT("@Return / 2750ms")},
			{TEXT("FadeIn"), TEXT("淡入"), TEXT("100ms")},
			{TEXT("FadeOut"), TEXT("淡出"), TEXT("100ms")},
			{TEXT("Strength"), TEXT("强度"), TEXT("1.0")},
			{TEXT("Layer"), TEXT("演出层"), TEXT("Both / Battlefield / Realm")},
			{TEXT("Budget"), TEXT("低预算保留"), TEXT("true / false")},
			{TEXT("HideHUD"), TEXT("隐藏 HUD"), TEXT("true / false")},
			{TEXT("BlockMove"), TEXT("限制移动"), TEXT("true / false")},
			{TEXT("BlockLook"), TEXT("限制视角"), TEXT("true / false")},
			{TEXT("Shape"), TEXT("形状"), TEXT("Sphere / Box / Capsule / SocketSweep")},
			{TEXT("Origin"), TEXT("原点"), TEXT("Self")},
			{TEXT("Socket"), TEXT("挂点"), TEXT("Weapon_R")},
			{TEXT("From"), TEXT("起点"), TEXT("BladeBase")},
			{TEXT("To"), TEXT("终点"), TEXT("BladeTip")},
			{TEXT("Radius"), TEXT("半径"), TEXT("25cm")},
			{TEXT("HalfHeight"), TEXT("半高"), TEXT("60cm")},
			{TEXT("HalfExtent"), TEXT("半尺寸"), TEXT("(10cm, 20cm, 30cm)")},
			{TEXT("Samples"), TEXT("采样数"), TEXT("4")},
			{TEXT("Filter"), TEXT("过滤规则"), TEXT("Enemy")},
			{TEXT("Policy"), TEXT("命中策略"), TEXT("OncePerTarget")},
			{TEXT("Effect"), TEXT("效果"), TEXT("GE_Damage")},
			{TEXT("Power"), TEXT("强度"), TEXT("Caster.Attack * 1.2")},
			{TEXT("Actor"), TEXT("投射物类"), TEXT("BP_Arrow")},
			{TEXT("Speed"), TEXT("速度"), TEXT("1200cm/s")},
			{TEXT("Lifetime"), TEXT("存活时间"), TEXT("1.5s")}
		};
	}

	void SDskSkillProperties::Construct(const FArguments& Args)
	{
		Document = Args._Document;
		Applied = Args._OnApplied;
		ShowSource = Args._OnReveal;
		if (!Document || !Sheet.Open(*Document, Args._State, Error))
		{
			ChildSlot[Studio::Label(Error, FStyleColors::Warning)];
			return;
		}
		auto Rows = SNew(SVerticalBox);
		Rows->AddSlot().AutoHeight()[Actions()];
		Rows->AddSlot().AutoHeight().Padding(4, 4, 4, 8)
		[
			SNew(STextBlock).AutoWrapText(true).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Foreground)
			.Text(INVTEXT("名称和演出文件直接填文字，其他值使用源码格式。× 标记移除，再次点击可取消。"))
		];
		for (const auto& Section : Sheet.Groups())
		{
			Rows->AddSlot().AutoHeight().Padding(0, 2)[Group(Section)];
		}
		Rows->AddSlot().AutoHeight().Padding(0, 6)[Actions()];
		ChildSlot[Rows];
	}

	TSharedRef<SWidget> SDskSkillProperties::Actions()
	{
		auto Button = Studio::Tool("Icons.Check", TEXT("应用技能属性"), [this] { Apply(); },
			TEXT("一起校验所有改动。应用后可按 Ctrl+Z 撤销。"), FStyleColors::AccentBlue);
		Button->SetEnabled(TAttribute<bool>::CreateLambda([this] { return HasPending(); }));
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[Button]
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(5, 0)
				[
					SNew(STextBlock).Font(Studio::Font(9)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Text_Lambda([this]
					{
						int32 Pending = Removed.Num();
						for (const auto& Edit : Edits) { Pending += !Removed.Contains(Edit.Key); }
						return FText::FromString(Pending ? FString::Printf(TEXT("%d 项待应用"), Pending) : Sheet.File());
					})
				]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).AutoWrapText(true).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Warning)
				.Visibility_Lambda([this] { return Error.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
				.Text_Lambda([this] { return FText::FromString(Error); })
			];
	}

	TSharedRef<SWidget> SDskSkillProperties::Reveal(int32 Node)
	{
		const auto Site = Sheet.Site(Node);
		return Studio::Tool("Icons.Link", {}, [this, Site]
		{
			ShowSource.ExecuteIfBound(Sheet.File(), Site.Line, Site.Column);
		}, TEXT("定位源码"));
	}

	TSharedRef<SWidget> SDskSkillProperties::Group(const FSkillPropertyGroup& Section)
	{
		auto Rows = SNew(SVerticalBox);
		if (!Section.ReadOnly.IsEmpty())
		{
			Rows->AddSlot().AutoHeight()[SNew(STextBlock).AutoWrapText(true).Font(Studio::Font(9))
				.Text(FText::FromString(Section.ReadOnly)).ColorAndOpacity(FStyleColors::Foreground)];
		}
		for (int32 Index : Section.Fields)
		{
			const auto& Field = Sheet.Field(Index);
			FString Title = Field.bDeclaration ? TEXT("新增") : Field.Key;
			FString Hint = Field.Hint;
			for (const auto& Label : PropertyLabels::Labels)
			{
				if (Field.bBuiltIn && Field.Key == Label.Key) { Title = Label.Title; Hint = Label.Example; break; }
			}
			const FString Tip = Field.Key + TEXT("  ") + Hint;
			Rows->AddSlot().AutoHeight().Padding(0, 2)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SBox).WidthOverride(74).ToolTipText(FText::FromString(Tip))
					[Studio::Label(Title, Field.bDeclaration ? FStyleColors::AccentBlue : FStyleColors::Foreground, 9)]
				]
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[
					SNew(SEditableTextBox).Font(Studio::Font(9)).Text(FText::FromString(Field.Value))
					.IsEnabled_Lambda([this, Index] { return !Removed.Contains(Index); })
					.HintText(FText::FromString(Hint)).ToolTipText(FText::FromString(Tip))
					.OnTextChanged_Lambda([this, Index](const FText& Text) { EditValue(Index, Text); })
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SBox).WidthOverride(23)
					.Visibility(Field.bCanRemove ? EVisibility::Visible : EVisibility::Hidden)
					[
						Studio::Click(SNew(STextBlock).Font(Studio::Font(10, true)).Justification(ETextJustify::Center)
							.Text_Lambda([this, Index] { return Removed.Contains(Index) ? INVTEXT("↶") : INVTEXT("×"); })
							.ColorAndOpacity_Lambda([this, Index] { return Removed.Contains(Index) ? FStyleColors::Warning : FStyleColors::Foreground; }),
							[this, Index]
							{
								if (!Removed.Remove(Index)) { Removed.Add(Index); }
								Error.Reset();
							}, TEXT("标记移除或取消移除。点击应用后统一校验。"), FMargin(3, 2))
					]
				]
			];
		}
		auto Area = SNew(SExpandableArea)
			.InitiallyCollapsed(!Section.bExpanded && Section.ReadOnly.IsEmpty()).AllowAnimatedTransition(false)
			.BorderImage(&Studio::Round).BorderBackgroundColor(FStyleColors::Header)
			.BodyBorderImage(&Studio::Round).BodyBorderBackgroundColor(FStyleColors::Panel)
			.HeaderPadding(FMargin(6, 1)).Padding(FMargin(8, 5))
			.HeaderContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(4, 0)
					[Studio::Label(Section.Title, FStyleColors::ForegroundHeader, 10, true)]
				+ SHorizontalBox::Slot().AutoWidth()[Reveal(Section.Owner)]
			]
			.BodyContent()[Rows];
		if (!Section.EffectId.IsNone()) { EffectGroups.Add(Section.EffectId, Area); }
		return Area;
	}

	TSharedPtr<SWidget> SDskSkillProperties::ExpandEffect(FName Id)
	{
		auto Area = EffectGroups.FindRef(Id);
		if (Area) { Area->SetExpanded(true); }
		return Area;
	}

	void SDskSkillProperties::EditValue(int32 Index, const FText& Text)
	{
		const FString Value = Text.ToString();
		if (Value.Equals(Sheet.Field(Index).Value, ESearchCase::CaseSensitive)) { Edits.Remove(Index); }
		else { Edits.Add(Index, Value); }
		Error.Reset();
	}

	void SDskSkillProperties::Apply()
	{
		if (!Sheet.Apply(*Document, Edits, Error, Removed)) { return; }
		Edits.Reset();
		Removed.Reset();
		Applied.ExecuteIfBound();
	}
}
