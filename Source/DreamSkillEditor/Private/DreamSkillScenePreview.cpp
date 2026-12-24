// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillScenePreview.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DskPublish.h"
#include "Editor.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Features/IModularFeatures.h"
#include "Misc/App.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Editor
{
	static bool SceneHostIdle()
	{
		// UE ends local standalone processes when a new PIE request starts.
		return GEditor && !GEditor->PlayWorld && !GEditor->IsPlaySessionInProgress() &&
			!GEditor->IsPlayingOnLocalPCSession() && !GEditor->IsPlayingViaLauncher();
	}

	static IScenePreview* FindSceneHost(FName SetId, FName State, bool bOutfit = false)
	{
		if (SetId.IsNone()) { return nullptr; }
		IScenePreview* Host = nullptr;
		for (auto* Candidate : IModularFeatures::Get().GetModularFeatureImplementations<IScenePreview>(IScenePreview::FeatureName()))
		{
			if (!(bOutfit ? Candidate->SupportsOutfit(SetId) : Candidate->Supports(SetId, State))) { continue; }
			if (Host) { return nullptr; } // Never guess which project owns a preview.
			Host = Candidate;
		}
		return Host;
	}

	FName OutfitOpponent(FName SetId)
	{
		auto* Host = FindSceneHost(SetId, NAME_None, true);
		return Host ? Host->Opponent(SetId) : NAME_None;
	}

	FSceneOutfit::~FSceneOutfit()
	{
		Reset();
	}

	void FSceneOutfit::Reset()
	{
		if (!IsGarbageCollecting() && IsInGameThread())
		{
			for (const auto& Weak : Children)
			{
				if (auto* Part = Weak.Get()) { Part->DestroyComponent(); }
			}
			if (auto* Grip = Prop.Get(); Grip && bReplaced)
			{
				Grip->SetRenderInMainPass(bMainPass);
				Grip->SetRenderInDepthPass(bDepthPass);
			}
		}
		Children.Reset();
		bReplaced = false;
		Set = NAME_None;
		Model.Reset();
		Prop.Reset();
		Skin.Reset();
		Weapon.Reset();
	}

	void FSceneOutfit::Sample(FName SetId, USkinnedMeshComponent* Body, UStaticMeshComponent* Grip, int32 AtMs, bool bFinisher)
	{
		auto* Host = FindSceneHost(SetId, NAME_None, true);
		UWorld* World = IsValid(Body) ? Body->GetWorld() : nullptr;
		if (!Host || !World || World->WorldType != EWorldType::EditorPreview || Body->GetOwner() ||
			!Body->IsRegistered() || !Body->IsVisible() || !Body->GetSkinnedAsset())
		{
			if (!Set.IsNone()) { Reset(); }
			return;
		}
		if (!IsValid(Grip) || !Grip->IsRegistered() || !Grip->IsVisible() || !Grip->GetStaticMesh() ||
			Grip->GetWorld() != World || Grip->GetOwner()) { Grip = nullptr; }
		if (Set != SetId || Model.Get() != Body || Prop.Get() != Grip || Skin.Get() != Body->GetSkinnedAsset() ||
			Weapon.Get() != (Grip ? Grip->GetStaticMesh() : nullptr) ||
			Children.ContainsByPredicate([](const auto& Child){ return !Child.IsValid() || !Child->IsRegistered(); }))
		{
			Reset();
			Set = SetId;
			Model = Body;
			Prop = Grip;
			Skin = Body->GetSkinnedAsset();
			Weapon = Grip ? Grip->GetStaticMesh() : nullptr;
			TArray<USceneComponent*> Created;
			Host->BuildOutfit(SetId, *Body, Grip, Created);
			for (auto* Part : Created)
			{
				if (!IsValid(Part) || !Part->HasAnyFlags(RF_Transient) || Part->GetOwner() || Part->GetWorld() != World ||
					!(Part->GetAttachParent() == Body || (Grip && Part->GetAttachParent() == Grip))) { continue; }
				Children.Add(Part);
				if (Grip && !bReplaced && Part->GetAttachParent() == Grip)
				{
					bReplaced = true;
					bMainPass = Grip->bRenderInMainPass;
					bDepthPass = Grip->bRenderInDepthPass;
					Grip->SetRenderInMainPass(false);
					Grip->SetRenderInDepthPass(false);
				}
			}
		}
		if (Children.IsEmpty()) { return; }
		// Scrubbing can update a bone without a component tick or a change to the component transform.
		for (const auto& Child : Children) { Child->UpdateComponentToWorld(); }
		Host->SampleOutfit(*Body, AtMs, bFinisher);
	}

	bool SupportsScenePreview(FName SetId, FName State)
	{
		return FindSceneHost(SetId, State) != nullptr;
	}

	bool LaunchScenePreview(const Compiler::FCompiledSet& Draft, FName State, FString& Message)
	{
		if (!SceneHostIdle())
		{
			Message = TEXT("请先结束当前或正在启动的 PIE、独立游戏或设备运行会话，再预览独立演出。");
			return false;
		}
		if (!FApp::CanEverRender())
		{
			Message = TEXT("独立演出需要可渲染的编辑器。");
			return false;
		}
		if (!SupportsScenePreview(Draft.SetId, State))
		{
			Message = TEXT("当前动作需要唯一的独立演出预览提供者。请检查项目插件和角色配置。");
			return false;
		}
		UDreamSkillSet* Asset = nullptr;
		TArray<Compiler::FIssue> Issues;
		if (!Compiler::PublishSet(Draft, TEXT("/Game/DreamSkillPreview"), false, Asset, Issues))
		{
			Message = Issues.IsEmpty() ? FString(TEXT("生成临时演出失败。")) : Issues[0].Diagnostic.Message;
			return false;
		}
		TStrongObjectPtr<UDreamSkillSet> Keep(Asset);
		auto* Host = FindSceneHost(Draft.SetId, State);
		if (!Host || !SceneHostIdle())
		{
			Message = TEXT("预览环境已改变，请重试。");
			return false;
		}
		return Host->Launch(*Asset, State, Message);
	}
}
