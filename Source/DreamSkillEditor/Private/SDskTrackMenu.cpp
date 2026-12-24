// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DskInsertClip.h"
#include "DskIcons.h"
#include "SDskTimeline.h"
#include "SDskPreview.h"
#include "Animation/AnimSequence.h"
#include "ContentBrowserModule.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IContentBrowserSingleton.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"

namespace UE::DreamSkill::Editor
{
	TSharedRef<SWidget> SDskWorkspace::InsertMenu(int32 Time)
	{
		FMenuBuilder Menu(true, nullptr);
		const auto* Action = Document->FindAction(Selected);
		if (!Action || Action->DurationMs <= 0) { return Menu.MakeWidget(); }
		Time = FMath::Clamp(Time, 0, Action->DurationMs - 1);
		if (Timeline->GetSelection().Num() || Clipboard.Num())
		{
			Menu.BeginSection(NAME_None, INVTEXT("片段编辑"));
			auto Entry = [this, &Menu](const TCHAR* Title, EClipCommand Command)
			{
				Menu.AddMenuEntry(FText::FromString(Title), {}, {}, FUIAction(FExecuteAction::CreateSPLambda(
					SharedThis(this), [this, Command] { TimelineCommand(Command); })));
			};
			if (Timeline->GetSelection().Num())
			{
				Entry(TEXT("复制    Ctrl+C"), EClipCommand::Copy);
				Entry(TEXT("在选区后重复    Ctrl+D"), EClipCommand::Duplicate);
				Entry(TEXT("删除    Delete"), EClipCommand::Remove);
			}
			if (Clipboard.Num()) { Entry(TEXT("粘贴到播放头    Ctrl+V"), EClipCommand::Paste); }
			Menu.EndSection();
		}
		Menu.AddMenuEntry(INVTEXT("还原轨道顺序"), INVTEXT("只恢复当前动作的轨道显示顺序，不修改文件。"), Icons::Get("Timeline"),
			FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this] { Timeline->ResetLaneOrder(); })));
		Menu.BeginSection(NAME_None, FText::FromString(FString::Printf(TEXT("添加轨道片段    /    %d ms"), Time)));
		auto Add = [this, Time, &Menu](const TCHAR* Label, EInsertClip Kind, FString Resource = {})
		{
			const FName Glyph = Kind == EInsertClip::Cut || Kind == EInsertClip::Push ? "Preview" : Kind == EInsertClip::Animation ? "Animation" : Kind == EInsertClip::Niagara ? "Effects" :
				Kind == EInsertClip::Sound ? "Sound" : Kind == EInsertClip::Combo ? "Combo" : Kind == EInsertClip::Cancel ? "Cancel" : "Hit";
			Menu.AddMenuEntry(FText::FromString(Label), {}, Icons::Get(Glyph), FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this),
				[this, Time, Kind, Resource]
				{
					if (Kind == EInsertClip::Sound || Kind == EInsertClip::Niagara || Kind == EInsertClip::Animation)
					{
						ChooseAsset(Kind, Time, NAME_None);
					}
					else { AddClip(Time, Kind, Resource); }
				})));
		};
		Add(TEXT("动画序列…"), EInsertClip::Animation);
		if (Document->Set().Channels.Num())
		{
			Menu.AddSubMenu(INVTEXT("指定动画通道"), INVTEXT("使用指定层，不能覆盖占用中的通道"),
				FNewMenuDelegate::CreateSPLambda(SharedThis(this), [this, Time](FMenuBuilder& Sub)
				{
					for (const auto& Pair : Document->Set().Channels)
					{
						Sub.AddMenuEntry(FText::FromName(Pair.Key), FText::FromName(Pair.Value), {},
							FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this, Time, Channel = Pair.Key]
							{
								ChooseAsset(EInsertClip::Animation, Time, Channel);
							})));
					}
				}));
		}
		Add(TEXT("Niagara 特效…"), EInsertClip::Niagara);
		Add(TEXT("声音…"), EInsertClip::Sound);
		Menu.AddMenuEntry(INVTEXT("注册轨道…"), INVTEXT("选择 C++ 或蓝图注册的类型与版本，在此处创建轨道。"), Icons::Get("Timeline"),
			FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this, Time]
			{
				bPlaying = false;
				Seek(Time);
				FocusPane(EPane::Registered);
			})));
		const auto Shots = Preview->Shots().ShotNames();
		if (Shots.Num())
		{
			Menu.AddMenuSeparator();
			for (FName Shot : Shots)
			{
				Add(*(TEXT("镜头切换    /    ") + Shot.ToString()), EInsertClip::Cut, Shot.ToString());
			}
			Add(TEXT("镜头推进    /    30 cm"), EInsertClip::Push);
		}
		Menu.AddMenuSeparator();
		Add(TEXT("连招窗口"), EInsertClip::Combo);
		Add(TEXT("取消窗口"), EInsertClip::Cancel);
		FString Slot, Id;
		Selected.ToString().Split(TEXT("."), &Slot, &Id);
		if (const auto* Skill = Document->Set().Slots.Find(FName(*Slot)))
		{
			for (const auto& Hit : Skill->Hits)
			{
				Add(*(TEXT("命中判定    /    ") + Hit.Id.ToString()), EInsertClip::Hit, Hit.Id.ToString());
			}
		}
		Menu.EndSection();
		return Menu.MakeWidget();
	}

	void SDskWorkspace::ChooseAsset(EInsertClip Kind, int32 Time, FName Channel)
	{
		FOpenAssetDialogConfig Options;
		Options.DialogTitleOverride = FText::FromString(FString::Printf(TEXT("选择资源    /    %d ms"), Time));
		Options.DefaultPath = TEXT("/Game");
		UClass* Class = Kind == EInsertClip::Animation ? UAnimSequence::StaticClass() :
			Kind == EInsertClip::Niagara ? UNiagaraSystem::StaticClass() : USoundBase::StaticClass();
		Options.AssetClassNames.Add(Class->GetClassPathName());
		auto& Browser = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get();
		const auto Chosen = Browser.CreateModalOpenAssetDialog(Options);
		if (Chosen.Num() == 1) { DropAsset(Chosen[0], Time, Channel); }
	}

	void SDskWorkspace::DropAsset(const FAssetData& Data, int32 Time, FName Channel)
	{
		bPlaying = false;
		if (!Data.IsValid() || !(Data.IsInstanceOf(UAnimSequence::StaticClass()) || Data.IsInstanceOf(UNiagaraSystem::StaticClass())
			|| Data.IsInstanceOf(USoundBase::StaticClass())))
		{
			Status = TEXT("仅支持动画序列、Niagara 系统和声音资产。");
			return;
		}
		UObject* Asset = Data.GetAsset();
		if (!Asset) { Status = TEXT("资产未能加载。"); return; }
		if (!Preview->CanBind(Asset, Status)) { return; }
		auto Kind = Asset->IsA<UNiagaraSystem>() ? EInsertClip::Niagara : EInsertClip::Sound;
		if (const auto* Sequence = Cast<UAnimSequence>(Asset))
		{
			Kind = EInsertClip::Animation;
			if (Sequence->IsValidAdditive()) { Status = TEXT("请在资源面板为已声明的 additive 层绑定叠加动画。"); return; }
		}
		AddClip(Time, Kind, Data.AssetName.ToString(), Channel, Asset);
	}

	void SDskWorkspace::AddClip(int32 Time, EInsertClip Kind, FString Resource, FName Channel, UObject* Asset)
	{
		bPlaying = false;
		static const FName Tracks[] = { TEXT("anim"), TEXT("vfx"), TEXT("audio"), TEXT("combo"), TEXT("cancel"), TEXT("hit"), TEXT("camera"), TEXT("camera") };
		static_assert(UE_ARRAY_COUNT(Tracks) == int32(EInsertClip::Push) + 1);
		if (int32(Kind) >= UE_ARRAY_COUNT(Tracks) || !Timeline->AllowsTrack(Tracks[int32(Kind)]))
		{
			Status = TEXT("请先显示并解锁目标轨道组。");
			return;
		}
		FGuid NewId;
		FString Error;
		if (!InsertClip(*Document, Selected, Time, Kind, Resource, Channel, NewId, Error)) { Status = Error; return; }
		Refresh();
		Pick(NewId);
		if (Asset && !Preview->BindAsset(NewId, Asset, Error))
		{
			Status = TEXT("已写入草稿，预览未绑定。") + Error;
			return;
		}
		Status = FString::Printf(TEXT("已添加片段    ·    %d ms    ·    Ctrl+S 保存当前文件，Ctrl+Z 撤销"), Time);
	}
}
