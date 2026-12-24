// Copyright DreamMoon. All Rights Reserved.

#include "SDskPreview.h"
#include "DskEffectPreview.h"
#include "DskSlate.h"
#include "Animation/AnimSequence.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "DreamSkillMontageBuilder.h"
#include "NiagaraSystem.h"
#include "PropertyCustomizationHelpers.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SComboButton.h"
#include "Sound/SoundBase.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Input/SCheckBox.h"

namespace UE::DreamSkill::Editor
{
	FName SDskPreview::PrimaryKey() const
	{
		for (const auto& Layer : Plan.Layers)
		{
			if (Layer.Sync == EDreamSkillSync::Master) { return FName(*Layer.Source); }
		}
		return Plan.Layers.Num() ? FName(*Plan.Layers[0].Source) : Current;
	}

	FName SDskPreview::ResourceKey(const FDreamSkillClip& Clip) const
	{
		if (Clip.Track == TEXT("anim"))
		{
			for (const auto& Layer : Plan.Layers)
			{
				if (Layer.ClipId == Clip.StableId) { return FName(*Layer.Source); }
			}
		}
		if (Clip.Track == TEXT("audio") && Clip.Verb == TEXT("sound"))
		{
			TArray<FString> Words;
			Clip.Arguments.ParseIntoArrayWS(Words);
			if (Words.Num() && Words[0].Len() < NAME_SIZE) { return FName(*Words[0]); }
		}
		return FDskEffectPreview::Resource(Clip);
	}

	UObject* SDskPreview::Bound(FName Key) const
	{
		const auto* Found = Resources.Find(Key);
		return Found ? Found->Get() : nullptr;
	}

	void SDskPreview::SetResource(FName Key, UObject* Asset)
	{
		if (Asset) { Resources.Add(Key, TStrongObjectPtr<UObject>(Asset)); }
		else { Resources.Remove(Key); }
	}

	bool SDskPreview::BindAsset(FGuid Id, UObject* Asset, FString& Error)
	{
		Error.Reset();
		FName Key = PrimaryKey();
		UClass* Expected = UAnimSequenceBase::StaticClass();
		if (Id.IsValid())
		{
			const auto* Clip = Action.Clips.FindByPredicate([Id](const auto& Row) { return Row.StableId == Id; });
			if (!Clip) { Error = TEXT("当前动作的片段已改变，请重新选择。"); return false; }
			Key = ResourceKey(*Clip);
			if (Clip->Track == TEXT("vfx")) { Expected = UNiagaraSystem::StaticClass(); }
			if (Clip->Track == TEXT("audio")) { Expected = USoundBase::StaticClass(); }
		}
		if (Key.IsNone() || (Asset && !Asset->IsA(Expected)))
		{
			Error = TEXT("预览资源类型与轨道不匹配。");
			return false;
		}
		if (!CanBind(Asset, Error)) { return false; }
		if (auto* Montage = Cast<UAnimMontage>(Asset))
		{
			if (Plan.Layers.IsEmpty() && Montage->SlotAnimTracks.Num() != 1)
			{
				Error = TEXT("无动画通道的动作需要单轨蒙太奇。");
				return false;
			}
			for (const auto& Layer : Plan.Layers)
			{
				FDreamSkillBoundLayer Check;
				if (FName(*Layer.Source) == Key && !FDreamSkillMontageBuilder::Build(Layer, Montage, Montage->GetSkeleton(), Check, Error)) { return false; }
			}
		}
		else if (const auto* Sequence = Cast<UAnimSequence>(Asset))
		{
			for (const auto& Layer : Plan.Layers)
			{
				if (FName(*Layer.Source) == Key && !Layer.Section.IsNone())
				{
					Error = TEXT("片段指定了 Section，请绑定对应的蒙太奇。");
					return false;
				}
				if (FName(*Layer.Source) == Key && Layer.bAdditive != Sequence->IsValidAdditive())
				{
					Error = Layer.bAdditive ? TEXT("该层需要叠加动画序列。") : TEXT("该层需要普通动画序列。");
					return false;
				}
			}
		}
		SetResource(Key, Asset);
		Arena->Invalidate();
		Message = FText::GetEmpty();
		Sample(TimeMs);
		return true;
	}

	TSharedRef<SWidget> SDskPreview::BindingPanel()
	{
		SAssignNew(BindingRows, SScrollBox);
		RebuildBindings();
		return Studio::Surface(FStyleColors::Panel, BindingRows.ToSharedRef(), FMargin(10, 6));
	}

	TSharedRef<SWidget> SDskPreview::SharedProfileMenu()
	{
		FMenuBuilder Menu(true, nullptr);
		const FString Here = FPaths::GetCleanFilename(FDskPreviewProfile::Path(ProfileEntry));
		TArray<FString> Names;
		IFileManager::Get().FindFiles(Names, *(FPaths::GetPath(ProfileEntry) / TEXT("*.preview.json")), true, false);
		Names.RemoveAll([&Here](const FString& Name) { return Name.Equals(Here, ESearchCase::IgnoreCase); });
		Names.Sort();
		if (!Profile.BaseFile().IsEmpty())
		{
			Menu.AddMenuEntry(INVTEXT("取消继承，保留当前结果"), INVTEXT("下次保存会将完整的预览绑定写入当前技能集"), {},
				FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this]
				{
					Profile.Detach();
					ProfileStatus = INVTEXT("已取消继承。保存后生效。");
				})));
		}
		for (bool bKeep : {false, true})
		{
			if (Names.IsEmpty() || (bKeep && !PreviewBody())) { break; }
			Menu.BeginSection(bKeep ? TEXT("Keep") : TEXT("Use"), bKeep
				? INVTEXT("以当前结果覆盖差异") : INVTEXT("载入并替换临时预览"));
			for (const auto& Name : Names)
			{
				Menu.AddMenuEntry(FText::FromString(Name), bKeep
					? INVTEXT("保留当前预览。保存时只写与所选配置不同的字段。")
					: INVTEXT("使用所选配置的全部绑定，清除临时修改。保存前不会改写磁盘。"), {},
					FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this, Name, bKeep]
					{
						FString Error;
						if (!InheritProfile(Name, bKeep, Error)) { ProfileStatus = FText::FromString(Error); }
					})));
			}
			Menu.EndSection();
		}
		if (Names.IsEmpty())
		{
			Menu.AddWidget(Studio::Label(TEXT("同目录暂无其他配置，可先另存一份。")), FText::GetEmpty());
		}
		return Menu.MakeWidget();
	}

	TSharedRef<SWidget> SDskPreview::SharedProfileControls()
	{
		const auto CommonName = SNew(SEditableTextBox).HintText(INVTEXT("公共配置名称"));
		const auto Create = Studio::Tool("Icons.Plus", TEXT("另存公共配置"), [this, CommonName]
		{
			FString Error;
			if (!CreateSharedProfile(CommonName->GetText().ToString().TrimStartAndEnd(), Error)) { ProfileStatus = FText::FromString(Error); }
		}, TEXT("将当前预览另存为同目录的独立 .preview.json，已有文件不会被覆盖。"));
		Create->SetEnabled(TAttribute<bool>::CreateLambda([this] { return PreviewBody() && !ProfileEntry.IsEmpty(); }));

		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(2, 2)
			[
				SNew(SComboButton).OnGetMenuContent(this, &SDskPreview::SharedProfileMenu)
				.ButtonContent()
				[
					SNew(STextBlock).Font(Studio::Font(10)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Text_Lambda([this] { return Profile.BaseFile().IsEmpty() ? INVTEXT("公共配置    ·    独立")
						: FText::FromString(TEXT("继承自    ") + Profile.BaseFile()); })
					.ToolTipText_Lambda([this] { return Profile.BaseFile().IsEmpty() ? INVTEXT("选择同目录预览配置")
						: FText::FromString(FString::Join(Profile.Dependencies, TEXT("  ←  "))); })
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(2, 2)
			[SNew(SHorizontalBox) + SHorizontalBox::Slot().FillWidth(1)[CommonName] + SHorizontalBox::Slot().AutoWidth()[Create]];
	}

	TSharedRef<SWidget> SDskPreview::ProfileControls()
	{
		auto Save = Studio::Tool("Icons.Save", TEXT("保存预览配置"), [this]
		{
			FString Error;
			if (!SaveProfile(Error)) { ProfileStatus = FText::FromString(Error); }
		}, TEXT("保存网格、武器挂点、当前对手和整个技能集的资源映射到同目录 .preview.json。不会写入技能源码。"));
		Save->SetEnabled(TAttribute<bool>::CreateLambda([this] { return PreviewBody() && !ProfileEntry.IsEmpty(); }));
		auto Reload = Studio::Tool("Icons.Refresh", TEXT("重新载入"), [this]
		{
			FString Error;
			if (!RestoreProfile(Error)) { ProfileStatus = FText::FromString(Error); }
		}, TEXT("丢弃临时预览绑定，重新读取本技能集保存的预览配置"));

		auto TransformRows = [this](bool bActor)
		{
			auto Panel = SNew(SVerticalBox);
			for (int32 Row = 0; Row < 3; ++Row)
			{
				auto Fields = SNew(SHorizontalBox);
				const TCHAR* Label = Row == 0 ? TEXT("位置 cm") : Row == 1 ? TEXT("旋转 °") : TEXT("缩放");
				Fields->AddSlot().AutoWidth().Padding(2, 0, 6, 0).VAlign(VAlign_Center)
				[Studio::Label(Label, FStyleColors::Foreground, 9)];
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					const TCHAR* AxisName = Axis == 0 ? TEXT("X") : Axis == 1 ? TEXT("Y") : TEXT("Z");
					Fields->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(2, 0)
					[Studio::Label(AxisName, FStyleColors::Foreground, 8)];
					Fields->AddSlot().FillWidth(1)
					[
						SNew(SSpinBox<double>).MinValue(Row == 2 ? .001 : -100000.).MaxValue(Row == 2 ? 1000. : 100000.)
						.Delta(Row == 2 ? .001 : .1).MaxFractionalDigits(4)
						.Value_Lambda([this, bActor, Row, Axis]
						{
							const auto& Frame = bActor ? Profile.MeshToActor : Profile.Grip;
							return Row == 0 ? Frame.GetTranslation()[Axis] : Row == 1 ? Frame.Rotator().Euler()[Axis] : Frame.GetScale3D()[Axis];
						})
						.OnValueChanged_Lambda([this, bActor, Row, Axis](double Value)
						{
							auto& Frame = bActor ? Profile.MeshToActor : Profile.Grip;
							FVector Vec = Row == 0 ? Frame.GetTranslation() : Row == 1 ? Frame.Rotator().Euler() : Frame.GetScale3D();
							Vec[Axis] = Value;
							if (Row == 0) { Frame.SetTranslation(Vec); }
							else if (Row == 1) { Frame.SetRotation(FRotator::MakeFromEuler(Vec).Quaternion()); }
							else { Frame.SetScale3D(Vec); }
							if (bActor) { StageCamera.SetMeshToActor(Frame); }
							Sample(TimeMs);
						})
					];
				}
				Panel->AddSlot().AutoHeight().Padding(0, 2)[Fields];
			}
			return Panel;
		};
		auto Body = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(2, 3)[Studio::Label(TEXT("缺少动作时的参考姿势    ·    仅显示首帧"), FStyleColors::Foreground)]
			+ SVerticalBox::Slot().AutoHeight().Padding(2, 3)
			[
				SNew(SObjectPropertyEntryBox).AllowedClass(UAnimSequence::StaticClass()).DisplayThumbnail(false)
				.ObjectPath_Lambda([this] { return ReferencePose ? ReferencePose->GetPathName() : FString(); })
				.IsEnabled_Lambda([this] { return PreviewBody() != nullptr; })
				.OnObjectChanged_Lambda([this](const FAssetData& Asset)
				{
					auto* Stand = Cast<UAnimSequence>(Asset.GetAsset());
					FString Error;
					if (Stand && (!CanBind(Stand, Error) || Stand->IsValidAdditive()))
					{
						ProfileStatus = INVTEXT("请选择角色同骨架的非叠加动画作为参考姿势。");
						return;
					}
					ReferencePose.Reset(Stand);
					Sample(TimeMs);
				})
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(2, 3)[Studio::Label(TEXT("武器静态网格与挂点"), FStyleColors::Foreground)]
			+ SVerticalBox::Slot().AutoHeight().Padding(2, 3)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(2)
				[
					SNew(SObjectPropertyEntryBox).AllowedClass(UStaticMesh::StaticClass()).DisplayThumbnail(false)
					.ObjectPath_Lambda([this] { return PreviewWeapon() ? PreviewWeapon()->GetStaticMesh()->GetPathName() : FString(); })
					.IsEnabled_Lambda([this] { return PreviewBody() != nullptr; })
					.OnObjectChanged_Lambda([this](const FAssetData& Asset) { SetWeapon(Cast<UStaticMesh>(Asset.GetAsset())); })
				]
				+ SHorizontalBox::Slot().FillWidth(1).Padding(4, 0)
				[
					SNew(SEditableTextBox).Text_Lambda([this] { return FText::FromName(Profile.Socket); })
					.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type How)
					{
						if (How == ETextCommit::OnCleared) { return; }
						const FString Name = Text.ToString().TrimStartAndEnd();
						if (Name.IsEmpty() || Name.Len() >= NAME_SIZE || (PreviewBody() && !PreviewBody()->DoesSocketExist(FName(*Name))))
						{
							ProfileStatus = INVTEXT("请检查所选网格的挂点名称。"); return;
						}
						Profile.Socket = FName(*Name);
						Sample(TimeMs);
					})
				]
			]
			+ SVerticalBox::Slot().AutoHeight()[TransformRows(false)]
			+ SVerticalBox::Slot().AutoHeight().Padding(2, 6, 2, 2)[Studio::Label(TEXT("骨骼网格相对角色的变换"), FStyleColors::Foreground)]
			+ SVerticalBox::Slot().AutoHeight()[TransformRows(true)]
			+ SVerticalBox::Slot().AutoHeight().Padding(2, 4)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this] { return Profile.bLockRootMotion ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState Value)
				{
					Profile.bLockRootMotion = Value == ECheckBoxState::Checked;
					Arena->Invalidate();
					Sample(TimeMs);
				})
				[Studio::Label(TEXT("根运动序列锁定首帧根骨骼"), FStyleColors::Foreground)]
			];

		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[SNew(SHorizontalBox) + SHorizontalBox::Slot().AutoWidth()[Save] + SHorizontalBox::Slot().AutoWidth()[Reload]]
			+ SVerticalBox::Slot().AutoHeight()[SharedProfileControls()]
			+ SVerticalBox::Slot().AutoHeight().Padding(2, 4)
			[SNew(STextBlock).AutoWrapText(true).Font(Studio::Font(9)).Text_Lambda([this] { return ProfileStatus; })]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SExpandableArea).InitiallyCollapsed(true).AllowAnimatedTransition(false)
				.HeaderContent()[Studio::Label(TEXT("武器与角色基准"), FStyleColors::ForegroundHeader, 9, true)]
				.BodyContent()[Body]
			];
	}

	void SDskPreview::RebuildBindings()
	{
		if (!BindingRows) { return; }
		BindingRows->ClearChildren();
		if (!ProfileEntry.IsEmpty()) { BindingRows->AddSlot().Padding(2, 4)[ProfileControls()]; }
		BindingRows->AddSlot().Padding(2, 4)[Studio::Label(Current.ToString(), FStyleColors::ForegroundHeader, 12, true)];
		for (const auto& Clip : Action.Clips)
		{
			const FName Key = ResourceKey(Clip);
			if (Key.IsNone()) { continue; }
			const bool bAnim = Clip.Track == TEXT("anim");
			const bool bSound = Clip.Track == TEXT("audio");
			UClass* Type = bAnim ? UAnimSequenceBase::StaticClass() : bSound ? USoundBase::StaticClass() : UNiagaraSystem::StaticClass();
			const FString Channel = bAnim ? Clip.Channel.ToString() : (bSound ? TEXT("声音") : TEXT("Niagara"));
			BindingRows->AddSlot().Padding(0, 2)
			[
				Studio::Surface(FStyleColors::Header, SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1)[Studio::Label(Channel + TEXT("   /   ") + Key.ToString(), Studio::Tint(Clip.Track), 9, true)]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SBox).Visibility_Lambda([this] { return Profile.BaseFile().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
						[
							Studio::Tool("Icons.Refresh", TEXT("还原"), [this, Key, Id = Clip.StableId]
							{
								FString Error;
								if (!ResetResource(Key, Id, Error)) { ProfileStatus = FText::FromString(Error); }
								else { ProfileStatus = FText::FromString(TEXT("已还原公共绑定  ") + Key.ToString()); }
							}, TEXT("恢复公共配置中的同名资源。公共配置未定义此项时移除本地绑定。"))
						]
					]
					+ SHorizontalBox::Slot().AutoWidth()[Studio::Label(FString::Printf(TEXT("%d ms"), Clip.StartMs), FStyleColors::Foreground, 9)]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SObjectPropertyEntryBox).AllowedClass(Type).DisplayThumbnail(false)
					.OnShouldFilterAsset_Lambda([bAnim](const FAssetData& Asset)
					{
						return bAnim && !Asset.IsInstanceOf(UAnimSequence::StaticClass()) && !Asset.IsInstanceOf(UAnimMontage::StaticClass());
					})
					.ObjectPath_Lambda([this, Key] { return Bound(Key) ? Bound(Key)->GetPathName() : FString(); })
					.OnObjectChanged_Lambda([this, Id = Clip.StableId](const FAssetData& Data)
					{
						FString Error;
						if (!BindAsset(Id, Data.GetAsset(), Error)) { Message = FText::FromString(Error); }
					})
				], FMargin(9, 7), true)
			];
		}
		BindingRows->AddSlot().Padding(2, 8)
		[
			SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Foreground).AutoWrapText(true)
				.Text(INVTEXT("同名资源共享绑定，仅用于当前技能集的预览。音频轨记录资源与时刻，拖动时保持静音。"))
		];
	}
}
