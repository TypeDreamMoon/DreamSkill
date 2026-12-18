// Copyright DreamMoon. All Rights Reserved.

#include "SDskPreview.h"
#include "DskEffectPreview.h"
#include "DskSlate.h"
#include "Animation/AnimSequence.h"
#include "DreamSkillMontageBuilder.h"
#include "NiagaraSystem.h"
#include "PropertyCustomizationHelpers.h"
#include "Sound/SoundBase.h"
#include "Widgets/Layout/SScrollBox.h"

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
		return Studio::Surface(FStyleColors::Panel, SAssignNew(BindingRows, SScrollBox), FMargin(10, 6));
	}

	void SDskPreview::RebuildBindings()
	{
		if (!BindingRows) { return; }
		BindingRows->ClearChildren();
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
