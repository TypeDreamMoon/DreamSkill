// Copyright DreamMoon. All Rights Reserved.

#include "DskLaneEdit.h"
#include "DreamSkillAnimPlan.h"
#include "DskWorkspace.h"

namespace UE::DreamSkill::Editor
{
	namespace Lanes
	{
		static const FDreamSkillAnimLayer* Layer(const FWorkspace& Workspace, FName State, FGuid Id,
			FDreamSkillAnimPlanData& Plan, FString& Error)
		{
			const auto* Action = Workspace.FindAction(State);
			if (Action)
			{
				auto* Bindings = NewObject<UDreamSkillSet>();
				Bindings->Channels = Workspace.Set().Channels;
				Bindings->ChannelSettings = Workspace.Set().ChannelSettings;
				Bindings->AnimSet = Workspace.Set().AnimSet;
				if (!FDreamSkillAnimPlan::Build(*Bindings, *Action, Plan, Error)) { return nullptr; }
				if (const auto* Found = Plan.Layers.FindByPredicate([Id](const auto& Item) { return Item.ClipId == Id; })) { return Found; }
			}
			Error = TEXT("请选择当前动作中的动画片段。");
			return nullptr;
		}
	}

	bool ChangeAnimationChannel(FWorkspace& Workspace, FName State, FGuid Id, FName Target, FString& Error)
	{
		Error.Reset();
		const auto& Set = Workspace.Set();
		const auto* Site = Set.ClipSources.Find(Id);
		if (!Site || !Site->DefinitionFile.IsEmpty() || !Set.Channels.Contains(Target))
		{
			Error = TEXT("请将本地动画片段拖到已声明的动画通道。共享模板只读。");
			return false;
		}
		FDreamSkillAnimPlanData Before;
		const auto* Original = Lanes::Layer(Workspace, State, Id, Before, Error);
		if (!Original) { return false; }
		if (Original->Channel == Target) { return true; }

		Lang::FDocument Doc;
		TArray<Lang::FDiagnostic> Issues;
		FString Slot, Action;
		State.ToString().Split(TEXT("."), &Slot, &Action);
		const auto* Skill = Set.Slots.Find(FName(*Slot));
		if (!Skill || !Lang::Parse(Workspace.Draft(Site->File), Doc, Issues, Site->File)
			|| FName(*Doc.Nodes[Doc.Root].Name) != Skill->SkillId)
		{
			Error = TEXT("动画来自继承或共享定义，请在原始文件中编辑。");
			return false;
		}
		// Only accept the parser's timed statement. A montage path, section name or a
		// comment can contain 'on' too. Never replace a substring in the whole line.
		const auto* Node = Doc.Nodes.FindByPredicate([&](const auto& N)
		{
			return N.Kind == Lang::ENodeKind::Timed && N.Name == TEXT("play") && N.Span.Offset == Site->Site.Offset
				&& Doc.Nodes[N.Parent].Name == TEXT("anim");
		});
		const Lang::FToken* Channel = nullptr;
		if (Node)
		{
			bool bOn = false;
			for (const auto& Token : Doc.Tokens)
			{
				if (Token.Span.Offset >= Node->ValueSpan.End()) { break; }
				if (Token.Span.Offset < Node->ValueSpan.Offset || Token.IsTrivia()) { continue; }
				if (bOn && Token.Is(Lang::ETokenKind::Identifier) && Token.Text.Equals(Original->Channel.ToString(), ESearchCase::IgnoreCase))
				{
					if (Channel) { Error = TEXT("动画通道来源不唯一，请检查源码。"); return false; }
					Channel = &Token;
				}
				bOn = Token.IsIdentifier(TEXT("on"));
			}
		}
		if (!Channel) { Error = TEXT("无法定位原始动画通道，请检查源码。"); return false; }
		const auto Range = Channel->Span;
		FString Edited = Doc.Source.Left(Range.Offset) + Target.ToString() + Doc.Source.Mid(Range.End());
		return Workspace.ApplyDraft(Site->File, MoveTemp(Edited), Error, [&](const FWorkspace& Candidate)
		{
			FDreamSkillAnimPlanData After;
			const auto* Moved = Lanes::Layer(Candidate, State, Id, After, Error);
			if (!Moved) { return false; }
			if (Moved->Channel != Target || Moved->StartMs != Original->StartMs || Moved->EndMs != Original->EndMs
				|| Moved->Source != Original->Source || Moved->Section != Original->Section || Moved->Sync != Original->Sync
				|| Moved->bLoop != Original->bLoop || Moved->bAdditive != Original->bAdditive)
			{
				Error = TEXT("目标通道与片段的资源、时间或叠加模式不兼容。");
				return false;
			}
			return true;
		});
	}
}
