// Copyright DreamMoon. All Rights Reserved.

#include "DskClipBatch.h"

#include "DreamSkillAnimPlan.h"
#include "DskWorkspace.h"

namespace UE::DreamSkill::Editor::Batch
{
	using namespace Lang;

	struct FLocal
	{
		FDocument Doc;
		FString File;
		const FDreamSkillAction* Action = nullptr;
		const FNode* Block = nullptr;
		const FNode* Timeline = nullptr;
		TMap<int32, const FDreamSkillClip*> Selected;

		bool Open(const FWorkspace& Workspace, FName State, FString& Error)
		{
			Error.Reset();
			Action = Workspace.FindAction(State);
			if (!Action || Action->bInstant)
			{
				Error = TEXT("请选择有效的非瞬时动作。");
				return false;
			}
			FString Slot, Id;
			State.ToString().Split(TEXT("."), &Slot, &Id);
			File = Workspace.Set().Slots.FindChecked(FName(*Slot)).SkillId.ToString() + TEXT(".dsk");
			TArray<FDiagnostic> Diagnostics;
			if (Parse(Workspace.Draft(File), Doc, Diagnostics, File))
			{
				Block = Doc.Nodes.FindByPredicate([&](const FNode& Node)
				{
					return Node.Parent == Doc.Root && Node.Kind == ENodeKind::Action && Node.Name == Id && !Node.Children.IsEmpty();
				});
			}
			if (!Block)
			{
				Error = TEXT("找不到本地动作块。请在源码中编辑继承或模板动作。");
				return false;
			}
			for (int32 Index : Block->Children)
			{
				if (Doc.Nodes[Index].Kind == ENodeKind::Timeline) { Timeline = &Doc.Nodes[Index]; }
			}
			return true;
		}

		bool Select(const FWorkspace& Workspace, FName State, TConstArrayView<FGuid> Ids, FString& Error)
		{
			if (!Open(Workspace, State, Error)) { return false; }
			TSet<FGuid> Wanted;
			for (const FGuid& Id : Ids) { Wanted.Add(Id); }
			if (Ids.IsEmpty() || Wanted.Num() != Ids.Num())
			{
				Error = TEXT("请至少选择一个片段，且不要重复选择。");
				return false;
			}

			TMap<int32, int32> Sites;
			if (Timeline)
			{
				for (int32 Track : Timeline->Children)
				{
					for (int32 Index : Doc.Nodes[Track].Children) { Sites.Add(Doc.Nodes[Index].Span.Offset, Index); }
				}
			}
			for (const auto& Clip : Action->Clips)
			{
				if (!Wanted.Contains(Clip.StableId)) { continue; }
				const auto* Source = Workspace.Set().ClipSources.Find(Clip.StableId);
				const int32* Site = Source ? Sites.Find(Source->Site.Offset) : nullptr;
				if (!Site || Source->File != File || !Source->DefinitionFile.IsEmpty())
				{
					Error = TEXT("只能操作本地片段。请取消选择共享模板或库定义的片段。");
					return false;
				}
				Selected.Add(*Site, &Clip);
			}
			if (Selected.Num() != Wanted.Num())
			{
				Error = TEXT("选择包含失效或其他动作的片段，请重新选择。");
				return false;
			}
			return true;
		}
	};

	static FString Indent(const FString& Text, int32 Offset)
	{
		int32 Start = Offset;
		while (Start > 0 && Text[Start - 1] != '\n' && Text[Start - 1] != '\r') { --Start; }
		int32 End = Start;
		while (End < Offset && (Text[End] == ' ' || Text[End] == '\t')) { ++End; }
		return Text.Mid(Start, End - Start);
	}

	// Remove a whole physical line only when nothing else (comment or closing brace) shares it.
	static void Erase(FString& Text, FSpan Span)
	{
		int32 Start = Span.Offset, End = Span.End();
		while (Start > 0 && (Text[Start - 1] == ' ' || Text[Start - 1] == '\t')) { --Start; }
		while (End < Text.Len() && (Text[End] == ' ' || Text[End] == '\t')) { ++End; }
		if ((Start == 0 || Text[Start - 1] == '\n' || Text[Start - 1] == '\r')
			&& End < Text.Len() && (Text[End] == '\r' || Text[End] == '\n'))
		{
			if (Text[End] == '\r') { ++End; }
			if (End < Text.Len() && Text[End] == '\n') { ++End; }
		}
		else { Start = Span.Offset; }
		Text.RemoveAt(Start, End - Start, EAllowShrinking::No);
	}

	static bool CheckAnimation(const FWorkspace& Workspace, const FDreamSkillAction& Action, FString& Error)
	{
		auto* Bindings = NewObject<UDreamSkillSet>();
		Bindings->Channels = Workspace.Set().Channels;
		Bindings->ChannelSettings = Workspace.Set().ChannelSettings;
		Bindings->AnimSet = Workspace.Set().AnimSet;
		FDreamSkillAnimPlanData Plan;
		return FDreamSkillAnimPlan::Build(*Bindings, Action, Plan, Error);
	}
}

namespace UE::DreamSkill::Editor
{
	bool CopyClips(const FWorkspace& Workspace, FName State, TConstArrayView<FGuid> Ids, FClipClipboard& Out, FString& Error)
	{
		Batch::FLocal Local;
		if (!Local.Select(Workspace, State, Ids, Error)) { return false; }
		int32 Base = Local.Action->DurationMs;
		for (const auto& Pair : Local.Selected) { Base = FMath::Min(Base, Pair.Value->StartMs); }
		FClipClipboard Result;
		for (int32 Index = 0; Index < Local.Doc.Nodes.Num(); ++Index)
		{
			const auto* Clip = Local.Selected.FindRef(Index);
			if (!Clip) { continue; }
			const auto& Node = Local.Doc.Nodes[Index];
			Result.Items.Add({Local.Doc.Nodes[Node.Parent].Name, Node.Name, Clip->Arguments, Clip->StartMs - Base,
				Clip->EndMs == INDEX_NONE ? INDEX_NONE : Clip->EndMs - Base});
		}
		Out = MoveTemp(Result);
		return true;
	}

	bool PasteClips(FWorkspace& Workspace, FName State, int32 AtMs, const FClipClipboard& Clipboard, TArray<FGuid>& OutIds, FString& Error)
	{
		OutIds.Reset();
		Batch::FLocal Local;
		if (!Local.Open(Workspace, State, Error)) { return false; }
		if (!Clipboard.Num()) { Error = TEXT("请先复制片段。"); return false; }
		const int32 Duration = Local.Action->DurationMs;
		if (AtMs < 0 || AtMs >= Duration) { Error = TEXT("粘贴起点必须在动作结束前。"); return false; }
		TSet<FName> Names;
		for (const auto& Window : Local.Action->Windows) { Names.Add(Window.Id); }
		for (const auto& Item : Clipboard.Items)
		{
			if (Item.StartMs > Duration - AtMs || Item.EndMs > Duration - AtMs)
			{
				Error = TEXT("粘贴后有片段超出动作时长，请将播放头移到更早的位置。");
				return false;
			}
			if (Item.Verb == TEXT("window")) { Names.Add(FName(*Item.Arguments)); }
		}

		// Append in source order, after all includes. Existing same-track ordinal IDs stay intact.
		auto& Text = Local.Doc.Source;
		const FString NL = Text.Contains(TEXT("\r\n")) ? TEXT("\r\n") : Text.Contains(TEXT("\r")) ? TEXT("\r") : TEXT("\n");
		const FString Base = Batch::Indent(Text, Local.Block->Span.Offset);
		const FString Step = Base.IsEmpty() ? TEXT("    ") : Base;
		const FString Inner = Local.Timeline ? Batch::Indent(Text, Local.Timeline->Span.Offset) : Base + Step;
		int32 Target = (Local.Timeline ? Local.Timeline : Local.Block)->Span.End() - 1;
		const FString Existing = Batch::Indent(Text, Target);
		const int32 Start = Target - Existing.Len();
		FString Insert, Suffix, Track, Padding;
		if (Start == 0 || Text[Start - 1] == '\r' || Text[Start - 1] == '\n') { Target = Start; }
		else { Insert = NL; Suffix = Existing; }
		if (!Local.Timeline) { Insert += Inner + TEXT("Timeline {") + NL; }
		else if (!Local.Timeline->Children.IsEmpty())
		{
			const auto& Last = Local.Doc.Nodes[Local.Timeline->Children.Last()];
			if (Last.Kind == Lang::ENodeKind::Track)
			{
				Track = Last.Name;
				Padding = Batch::Indent(Text, Local.Doc.Nodes[Last.Children.Last()].Span.Offset);
			}
		}

		TArray<int32> Offsets;
		bool bAnimation = false;
		for (const auto& Item : Clipboard.Items)
		{
			if (Track != Item.Track)
			{
				Track = Item.Track;
				Insert += Inner + Step + Track + NL;
				Padding = Inner + Step + Step;
			}
			bAnimation |= Track == TEXT("anim");
			FString Args = Item.Arguments;
			if (Item.Verb == TEXT("window") && Local.Action->FindWindow(FName(*Args)))
			{
				int32 Number = 2;
				do
				{
					Args = Item.Arguments + FString::FromInt(Number++);
					if (Args.Len() >= NAME_SIZE) { Error = TEXT("窗口名称过长，无法为副本追加编号。"); return false; }
				} while (Names.Contains(FName(*Args)));
				Names.Add(FName(*Args));
			}
			auto Time = [&](int32 Relative)
			{
				return Relative == Duration - AtMs ? FString(TEXT("@End")) : FString::FromInt(AtMs + Relative) + TEXT("ms");
			};
			Insert += Padding;
			Offsets.Add(Target + Insert.Len());
			Insert += Time(Item.StartMs);
			if (Item.EndMs != INDEX_NONE) { Insert += TEXT("..") + Time(Item.EndMs); }
			Insert += TEXT(" ") + Item.Verb;
			if (!Args.IsEmpty()) { Insert += TEXT(" ") + Args; }
			Insert += NL;
		}
		if (!Local.Timeline) { Insert += Inner + TEXT("}") + NL; }
		Text.InsertAt(Target, Insert + Suffix);
		const int32 Count = Local.Action->Clips.Num();
		return Workspace.ApplyDraft(Local.File, MoveTemp(Text), Error, [&](const FWorkspace& Candidate)
		{
			const auto* Updated = Candidate.FindAction(State);
			if (!Updated || Updated->Clips.Num() != Count + Clipboard.Num())
			{
				Error = TEXT("粘贴后片段数量不匹配，已保留原稿。");
				return false;
			}
			if (bAnimation && !Batch::CheckAnimation(Candidate, *Updated, Error)) { return false; }
			TArray<FGuid> Added;
			for (int32 I = 0; I < Clipboard.Num(); ++I)
			{
				const auto& Clip = Updated->Clips[Count + I];
				const auto* Source = Candidate.Set().ClipSources.Find(Clip.StableId);
				const auto& Item = Clipboard.Items[I];
				if (!Source || Source->File != Local.File || Source->Site.Offset != Offsets[I] || !Source->DefinitionFile.IsEmpty()
					|| !Clip.StableId.IsValid() || Clip.StartMs != AtMs + Item.StartMs
					|| Clip.EndMs != (Item.EndMs == INDEX_NONE ? INDEX_NONE : AtMs + Item.EndMs))
				{
					Error = TEXT("无法核对粘贴片段的来源或时间，已保留原稿。");
					return false;
				}
				Added.Add(Clip.StableId);
			}
			OutIds = MoveTemp(Added);
			return true;
		});
	}

	bool DeleteClips(FWorkspace& Workspace, FName State, TConstArrayView<FGuid> Ids, FString& Error)
	{
		Batch::FLocal Local;
		if (!Local.Select(Workspace, State, Ids, Error)) { return false; }
		auto& Text = Local.Doc.Source;
		// Reverse document order preserves every remaining span, including inline closing braces.
		for (int32 I = Local.Timeline->Children.Num() - 1; I >= 0; --I)
		{
			const auto& Track = Local.Doc.Nodes[Local.Timeline->Children[I]];
			if (Track.Kind != Lang::ENodeKind::Track) { continue; }
			int32 Remaining = Track.Children.Num();
			for (int32 J = Track.Children.Num() - 1; J >= 0; --J)
			{
				const int32 Index = Track.Children[J];
				if (!Local.Selected.Contains(Index)) { continue; }
				Batch::Erase(Text, Local.Doc.Nodes[Index].Span);
				--Remaining;
			}
			if (!Remaining) { Batch::Erase(Text, Track.HeaderSpan); }
		}
		const int32 Expected = Local.Action->Clips.Num() - Local.Selected.Num();
		return Workspace.ApplyDraft(Local.File, MoveTemp(Text), Error, [&](const FWorkspace& Candidate)
		{
			const auto* Updated = Candidate.FindAction(State);
			if (Updated && Updated->Clips.Num() == Expected) { return true; }
			Error = TEXT("无法确认全部片段已删除，已保留原稿。");
			return false;
		});
	}
}
