// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillScenePreview.h"
#include "DskPublish.h"
#include "Editor.h"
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

	static IScenePreview* FindSceneHost(FName SetId, FName State)
	{
		IScenePreview* Host = nullptr;
		for (auto* Candidate : IModularFeatures::Get().GetModularFeatureImplementations<IScenePreview>(IScenePreview::FeatureName()))
		{
			if (!Candidate->Supports(SetId, State)) { continue; }
			if (Host) { return nullptr; } // Never guess which project owns a preview.
			Host = Candidate;
		}
		return Host;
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
