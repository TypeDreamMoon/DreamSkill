// Copyright DreamMoon. All Rights Reserved.

#include "SDskSandbox.h"
#include "DreamSkillSandbox.h"
#include "DskSlate.h"
#include "DskWorkspace.h"
#include "Widgets/Layout/SScrollBox.h"

namespace UE::DreamSkill::Editor
{
	FText SDskSandbox::Summary() const
	{
		if (!Session) { return INVTEXT("战斗沙盒     /     尚未启动"); }
		const auto& Data = State();
		const auto& Current = Data.Frame;
		const TCHAR* Mode = Data.bPaused ? TEXT("暂停") : Data.bReplay ? TEXT("回放") : TEXT("实战");
		return FText::FromString(FString::Printf(TEXT("%s    /    %s    ·    %s    ·    AI %s    ·    弹道 %d    ·    指令 %d    ·    %s"),
			*ActiveMap, Data.bReady ? Mode : TEXT("准备中"), Data.bRealm ? TEXT("DreamRealm") : TEXT("GamePreview"),
			Current.bAI ? TEXT("开") : TEXT("关"), Current.Projectiles, Data.Commands, *Data.Status));
	}

	FText SDskSandbox::Hint() const
	{
		if (Listening != INDEX_NONE)
		{
			return FText::FromString(FString(Bindings[Listening].Label) + TEXT("    ·    按下新键或点击画面绑定鼠标，移动仅支持键盘。重键互换，Esc 取消。"));
		}
		if (!State().Error.IsEmpty()) { return FText::FromString(State().Error); }
		if (State().SeekingMs != INDEX_NONE)
		{
			return FText::FromString(FString::Printf(TEXT("正在定位回放    %d / %d ms    ·    到达后暂停"), State().Frame.Ms, State().SeekingMs));
		}
		if (!Message.IsEmpty()) { return FText::FromString(Message); }
		if (!Session) { return INVTEXT("开始实战后，焦点在画面时可用键鼠操作。关闭标签会结束本局。"); }
		if (Revision != Document->Set().Fingerprint) { return INVTEXT("当前草稿已更改。点击「开始实战」加载新版本并清空记录。"); }
		if (State().bPaused) { return INVTEXT("已暂停    ·    单步推进 16 ms，继续播放或输入新指令接管，接管会替换后续记录。"); }
		return HasKeyboardFocus() ? INVTEXT("已接管键鼠    ·    点击左侧动作可直接施放。导出记录后再重置或更换场地。")
			: INVTEXT("点击战场恢复键鼠操作    ·    点击事件定位回放");
	}

	TSharedRef<SWidget> SDskSandbox::Monitor()
	{
		auto Units = SNew(SScrollBox);
		auto Log = SNew(SScrollBox).IsEnabled_Lambda([this] { return CanControl(); });
		Units->AddSlot().Padding(0, 0, 0, 5)[Studio::Label(TEXT("角色状态    /    生命值与动作"), FStyleColors::Foreground, 9, true)];
		Log->AddSlot().Padding(0, 0, 0, 5)[Studio::Label(TEXT("近期事件    /    点击定位"), FStyleColors::Foreground, 9, true)];
		for (int32 Index = 0; Index < 4; ++Index)
		{
			Units->AddSlot().Padding(0, 2)
			[SNew(STextBlock).Font(Studio::Font(10, true)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.ColorAndOpacity_Lambda([this, Index]
				{
					const auto& Current = State().Frame;
					if (Index == Current.Target) { return FStyleColors::AccentOrange; }
					return Current.Units.IsValidIndex(Index) && Current.Units[0].Team == Current.Units[Index].Team
						? FStyleColors::AccentBlue : FStyleColors::ForegroundHeader;
				})
				.Text_Lambda([this, Index]
				{
					const auto& Current = State().Frame;
					if (!Current.Units.IsValidIndex(Index)) { return FText::GetEmpty(); }
					const auto& Unit = Current.Units[Index];
					const TCHAR* Name = Index == 0 ? TEXT("玩家") : Unit.Team == Current.Units[0].Team ? TEXT("友方") :
						Current.Target == Unit.Id ? TEXT("目标") : TEXT("敌人");
					const FString Action = Unit.Action.IsNone() ? FString(TEXT("待机"))
						: FString::Printf(TEXT("%s   %d ms"), *Unit.Action.ToString(), Unit.ActionMs);
					return FText::FromString(FString::Printf(TEXT("%s %d      %d / %d      %s"), Name, Unit.Id, Unit.HP, Unit.MaxHP,
						Unit.HP > 0 ? *Action : TEXT("倒地")));
				})];
		}
		for (int32 Offset = 0; Offset < 32; ++Offset)
		{
			auto Caption = [this, Offset]
			{
				if (!Session || Session->Events().Num() <= Offset) { return FText::GetEmpty(); }
				const auto& Item = Session->Events().Last(Offset);
				return FText::FromString(FString::Printf(TEXT("%d ms     %s     %d → %d     %d     %s"), Item.Ms,
					*Item.Kind.ToString(), Item.Source, Item.Target, Item.Value, *Item.Detail));
			};
			Log->AddSlot()[SNew(SBox).Visibility_Lambda([this, Offset]
				{ return Session && Session->Events().Num() > Offset ? EVisibility::Visible : EVisibility::Collapsed; })
				[Studio::Click(SNew(STextBlock).Font(Studio::Font(9)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Text_Lambda(Caption).ToolTipText_Lambda(Caption), [this, Offset]
					{
						if (Session && Session->Events().Num() > Offset) { Seek(Session->Events().Last(Offset).Ms); }
					}, {}, FMargin(3, 2))]];
		}
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(.4f).Padding(0, 0, 4, 0)[Studio::Surface(FStyleColors::Panel, Units, FMargin(10, 7))]
			+ SHorizontalBox::Slot().FillWidth(.6f)[Studio::Surface(FStyleColors::Panel, Log, FMargin(10, 7))];
	}
}
