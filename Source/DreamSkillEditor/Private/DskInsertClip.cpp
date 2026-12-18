// Copyright DreamMoon. All Rights Reserved.

#include "DskInsertClip.h"

#include "DreamSkillAnimPlan.h"
#include "DskWorkspace.h"

namespace UE::DreamSkill::Editor::Insertion
{
	using namespace Lang;

	static bool Symbol(const FString& Name)
	{
		TArray<FToken> Tokens;
		TArray<FDiagnostic> Diagnostics;
		return !Name.IsEmpty() && Name.Len() < NAME_SIZE && !Name.Equals(TEXT("None"), ESearchCase::IgnoreCase)
			&& Tokenize(Name, Tokens, Diagnostics) && Tokens.Num() == 2 && Tokens[0].Is(ETokenKind::Identifier);
	}

	static bool Animation(const Compiler::FCompiledSet& Set, const FDreamSkillAction& Action, int32 StartMs,
		const FString& Resource, FName Channel, FString& Statement, FString& Error)
	{
		TArray<FName> Channels;
		if (Channel.IsNone()) { Set.Channels.GetKeys(Channels); }
		else if (Set.Channels.Contains(Channel)) { Channels.Add(Channel); }
		if (Channels.IsEmpty())
		{
			Error = TEXT("请在技能集的 Animation.Channels 中配置可用的动画频道。");
			return false;
		}

		// Use the runtime's actual slot, group, exclusive layer and clock rules before editing.
		auto* Bindings = NewObject<UDreamSkillSet>();
		Bindings->Channels = Set.Channels;
		Bindings->ChannelSettings = Set.ChannelSettings;
		Bindings->AnimSet = Set.AnimSet;
		FDreamSkillAction Candidate = Action;
		const bool bMaster = StartMs == 0 && !Action.Clips.ContainsByPredicate(
			[](const FDreamSkillClip& Item) { return Item.Track == TEXT("anim"); });
		auto& Clip = Candidate.Clips.AddDefaulted_GetRef();
		Clip.Track = TEXT("anim");
		Clip.Verb = TEXT("play");
		Clip.StartMs = StartMs;
		for (FName Option : Channels)
		{
			Clip.Channel = Option;
			Clip.Arguments = Resource + TEXT(" on ") + Option.ToString() + (bMaster ? TEXT(" master") : TEXT(" sync Independent"));
			FDreamSkillAnimPlanData Plan;
			if (FDreamSkillAnimPlan::Build(*Bindings, Candidate, Plan, Error))
			{
				Statement = TEXT("play ") + Clip.Arguments;
				return true;
			}
		}
		return false;
	}

	static bool Describe(const Compiler::FCompiledSet& Set, const FDreamSkillDefinition& Skill, const FDreamSkillAction& Action,
		int32 StartMs, EInsertClip Kind, FString Resource, FName Channel, FString& Track, FString& Line, FString& Error)
	{
		const bool bWindow = Kind == EInsertClip::Combo || Kind == EInsertClip::Cancel;
		if (bWindow && Resource.IsEmpty())
		{
			const FString Base = Kind == EInsertClip::Combo ? TEXT("Chain") : TEXT("Evade");
			Resource = Base;
			for (int32 N = 2; Action.FindWindow(FName(*Resource)); ++N) { Resource = Base + FString::FromInt(N); }
		}
		if (Kind == EInsertClip::Hit && Resource.IsEmpty() && !Skill.Hits.IsEmpty()) { Resource = Skill.Hits[0].Id.ToString(); }
		if (Kind == EInsertClip::Push)
		{
			Track = TEXT("camera");
			const int32 Duration = FMath::Min(250, Action.DurationMs - StartMs);
			Line = FString::Printf(TEXT("%dms push 30cm over %ss"), StartMs, *FString::SanitizeFloat(Duration * 0.001));
			return true;
		}
		const bool bAnimSet = Kind == EInsertClip::Animation && Resource.StartsWith(TEXT("AnimSet."), ESearchCase::CaseSensitive);
		if (Resource.Len() >= NAME_SIZE || !Symbol(bAnimSet ? Resource.Mid(8) : Resource))
		{
			Error = Kind == EInsertClip::Hit ? TEXT("请先在技能中定义并选择有效的 Hit。") : TEXT("请输入合法的资源或窗口名称，不包含路径、空格或换行。");
			return false;
		}

		FString Statement;
		switch (Kind)
		{
		case EInsertClip::Cut:
			Track = TEXT("camera");
			Statement = TEXT("cut -> ") + Resource + TEXT(" hard");
			break;
		case EInsertClip::Animation:
			Track = TEXT("anim");
			if (!Animation(Set, Action, StartMs, Resource, Channel, Statement, Error)) { return false; }
			break;
		case EInsertClip::Niagara:
		case EInsertClip::Sound:
			Track = Kind == EInsertClip::Niagara ? TEXT("vfx") : TEXT("audio");
			Statement = (Kind == EInsertClip::Niagara ? TEXT("spawn ") : TEXT("sound ")) + Resource;
			if (Set.Roles.Contains(TEXT("Hero")) || Action.Roles.Contains(TEXT("Hero"))) { Statement += TEXT(" at Hero"); }
			break;
		case EInsertClip::Combo:
		case EInsertClip::Cancel:
			if (Action.FindWindow(FName(*Resource))) { Error = TEXT("动作中已有同名窗口 ") + Resource; return false; }
			Track = Kind == EInsertClip::Combo ? TEXT("combo") : TEXT("cancel");
			Statement = TEXT("window ") + Resource;
			break;
		case EInsertClip::Hit:
			if (!Skill.FindHit(FName(*Resource))) { Error = TEXT("当前技能没有定义 Hit ") + Resource; return false; }
			Track = TEXT("hit");
			Statement = TEXT("detect ") + Resource;
			break;
		default:
			Error = TEXT("不支持的片段类型。");
			return false;
		}
		Line = FString::FromInt(StartMs) + TEXT("ms");
		if (bWindow || Kind == EInsertClip::Hit)
		{
			const int32 Length = bWindow ? 200 : 100;
			Line += Action.DurationMs - StartMs <= Length ? TEXT("..@End") : FString::Printf(TEXT("..%dms"), StartMs + Length);
		}
		Line += TEXT(" ") + Statement;
		return true;
	}

	static FString Indent(const FString& Text, int32 Offset)
	{
		int32 Start = Offset;
		while (Start > 0 && Text[Start - 1] != '\r' && Text[Start - 1] != '\n') { --Start; }
		int32 End = Start;
		while (End < Offset && (Text[End] == ' ' || Text[End] == '\t')) { ++End; }
		return Text.Mid(Start, End - Start);
	}

	static int32 Append(FDocument& Doc, const FNode& Action, const FString& Track, const FString& Line)
	{
		auto& Text = Doc.Source;
		const FString NL = Text.Contains(TEXT("\r\n")) ? TEXT("\r\n") : Text.Contains(TEXT("\r")) ? TEXT("\r") : TEXT("\n");
		const FString Base = Indent(Text, Action.Span.Offset);
		const FString Step = Base.IsEmpty() ? TEXT("    ") : Base;
		const FNode* Timeline = nullptr;
		int32 Target = Action.Span.End() - 1;
		for (int32 Index : Action.Children)
		{
			const FNode& Member = Doc.Nodes[Index];
			if (Member.Kind == ENodeKind::Timeline) { Timeline = &Member; break; }
			if (Member.Kind == ENodeKind::Group && Member.Name == TEXT("Transitions")) { Target = Member.Span.Offset; }
		}

		FString Header, Footer, Padding;
		if (!Timeline)
		{
			Header = Base + Step + TEXT("Timeline {") + NL + Base + Step + Step + Track + NL;
			Padding = Base + Step + Step + Step;
			Footer = Base + Step + TEXT("}") + NL;
		}
		else
		{
			Target = Timeline->Span.End() - 1;
			// Append after the last same-verb occurrence so old stable IDs never shift.
			// A later include may expand to this track, so keep additions after it.
			for (int32 I = Timeline->Children.Num() - 1; I >= 0; --I)
			{
				const FNode& Node = Doc.Nodes[Timeline->Children[I]];
				if (Node.Kind == ENodeKind::Include) { break; }
				if (Node.Name != Track) { continue; }
				Padding = Indent(Text, Doc.Nodes[Node.Children.Last()].Span.Offset);
				if (Timeline->Children.IsValidIndex(I + 1)) { Target = Doc.Nodes[Timeline->Children[I + 1]].Span.Offset; }
				break;
			}
			if (Padding.IsEmpty())
			{
				const FString TrackIndent = Indent(Text, Timeline->Span.Offset) + Step;
				Header = TrackIndent + Track + NL;
				Padding = TrackIndent + Step;
			}
		}

		const FString Existing = Indent(Text, Target);
		const int32 Start = Target - Existing.Len();
		if (Start == 0 || Text[Start - 1] == '\r' || Text[Start - 1] == '\n') { Target = Start; }
		else { Header = NL + Header; Footer += Existing; } // Inline closing brace.
		Text.InsertAt(Target, Header + Padding + Line + NL + Footer);
		return Target + Header.Len() + Padding.Len();
	}
}

namespace UE::DreamSkill::Editor
{
	bool InsertClip(FWorkspace& Workspace, FName State, int32 StartMs, EInsertClip Kind,
		const FString& Resource, FName Channel, FGuid& OutId, FString& Error)
	{
		Error.Reset();
		OutId.Invalidate();
		const auto* Action = Workspace.FindAction(State);
		if (!Action || Action->bInstant || StartMs < 0 || StartMs >= Action->DurationMs)
		{
			Error = TEXT("请选择有时长的有效动作，并将插入时间放在动作结束之前。");
			return false;
		}
		FString Slot, Id;
		State.ToString().Split(TEXT("."), &Slot, &Id);
		const auto& Skill = Workspace.Set().Slots.FindChecked(FName(*Slot));
		FString Track, Line;
		if (!Insertion::Describe(Workspace.Set(), Skill, *Action, StartMs, Kind, Resource, Channel, Track, Line, Error)) { return false; }

		const FString File = Skill.SkillId.ToString() + TEXT(".dsk");
		Lang::FDocument Doc;
		TArray<Lang::FDiagnostic> Diagnostics;
		const auto* Local = Lang::Parse(Workspace.Draft(File), Doc, Diagnostics, File)
			? Doc.Nodes.FindByPredicate([&](const Lang::FNode& Node)
			{
				return Node.Parent == Doc.Root && Node.Kind == Lang::ENodeKind::Action && Node.Name == Id && !Node.Children.IsEmpty();
			}) : nullptr;
		if (!Local)
		{
			Error = TEXT("无法定位本地动作块。继承或模板动作请在源码中编辑。");
			return false;
		}

		const int32 Offset = Insertion::Append(Doc, *Local, Track, Line);
		return Workspace.ApplyDraft(File, MoveTemp(Doc.Source), Error, [&](const FWorkspace& Candidate)
		{
			if (const auto* Updated = Candidate.FindAction(State))
			{
				for (const auto& Clip : Updated->Clips)
				{
					const auto* Source = Candidate.Set().ClipSources.Find(Clip.StableId);
					if (Source && Source->File == File && Source->Site.Offset == Offset && Source->DefinitionFile.IsEmpty()
						&& Clip.StartMs == StartMs && Clip.Track == FName(*Track) && Clip.StableId.IsValid())
					{
						OutId = Clip.StableId;
						return true;
					}
				}
			}
			Error = TEXT("编译结果无法定位新片段，已保留原稿。");
			return false;
		});
	}
}
