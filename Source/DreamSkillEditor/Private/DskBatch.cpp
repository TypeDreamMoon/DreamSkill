// Copyright DreamMoon. All Rights Reserved.

#include "DskBatch.h"

namespace UE::DreamSkill::Editor::Batch
{
	static bool Independent(const FWorkspace& Doc, FName State, FString& Error)
	{
		FString Slot, Action;
		if (!Doc.Valid() || !Doc.FindAction(State) || !State.ToString().Split(TEXT("."), &Slot, &Action))
		{
			Error = TEXT("动作已失效，请重新选择。");
			return false;
		}
		const auto& Skill = Doc.Set().Slots.FindChecked(FName(*Slot));
		for (const auto& Pair : Doc.Set().Slots)
		{
			if (Pair.Key != FName(*Slot) && Pair.Value.SkillId == Skill.SkillId)
			{
				Error = TEXT("多个槽位共用技能 ") + Skill.SkillId.ToString() + TEXT("，请先拆分定义。");
				return false;
			}
		}
		return true;
	}

	bool FClipboard::Copy(const FWorkspace& Doc, const FSelection& Selection, FString& Error)
	{
		const FName State = Selection.State;
		if (!Independent(Doc, State, Error) || !CopyClips(Doc, State, Selection.Clips, Clips, Error)) { return false; }
		Source = State;
		Session = Doc.SessionId();
		Version = Doc.Set().Fingerprint;
		CrossSkillLimit.Reset();
		for (const auto& Clip : Doc.FindAction(State)->Clips)
		{
			if (!Selection.Clips.Contains(Clip.StableId)) { continue; }
			// These tracks bind solely to the current set (channels and input groups) or define new windows.
			if (Clip.Track == TEXT("anim") || Clip.Track == TEXT("combo") || Clip.Track == TEXT("cancel")
				|| Clip.Track == TEXT("control")) { continue; }
			CrossSkillLimit = FString::Printf(TEXT("%s · %s 使用动作或技能局部绑定，无法安全跨技能复用。请在目标技能中核对声明后用源码添加。"),
				*Clip.Track.ToString(), *Clip.Arguments);
			break;
		}
		return true;
	}

	// A locally declared action can still be inherited by other equipped skills.
	// Check the assembled users of that declaration, not just its source file.
	static bool IsolatedClips(const FWorkspace& Before, const FWorkspace& After, TConstArrayView<FName> Targets, FString& Error)
	{
		for (FName State : Before.States())
		{
			if (Targets.Contains(State)) { continue; }
			const auto& Old = Before.FindAction(State)->Clips;
			const auto* Action = After.FindAction(State);
			bool bSame = Action && Old.Num() == Action->Clips.Num();
			for (int32 I = 0; bSame && I < Old.Num(); ++I)
			{
				const auto& New = Action->Clips[I];
				bSame = New.StableId == Old[I].StableId && New.StartMs == Old[I].StartMs && New.EndMs == Old[I].EndMs
					&& New.Arguments.Equals(Old[I].Arguments, ESearchCase::CaseSensitive);
			}
			if (!bSame)
			{
				Error = TEXT("此操作还会修改未选中的继承动作，请先拆分共享定义  ") + State.ToString();
				return false;
			}
		}
		return true;
	}

	bool FPlan::Prepare(const FWorkspace& Doc, EOperation Op, const FSelection& Selection, const FClipboard& Clipboard, FString& Report)
	{
		*this = {};
		Report.Reset();
		const FName Source = Selection.State;
		if (!Independent(Doc, Source, Report)) { return false; }
		auto Fail = [&](const TCHAR* Reason) { Report = Reason; return false; };
		FWorkspace Trial = Doc.Snapshot();
		State = Source;
		FString Title;
		if (Op == EOperation::Paste)
		{
			if (!Clipboard.Clips.Num() || Clipboard.Session != Doc.SessionId()) { return Fail(TEXT("请先在当前技能集中复制片段。")); }
			if (!Clipboard.CrossSkillLimit.IsEmpty() && Clipboard.Version != Doc.Set().Fingerprint)
			{
				return Fail(TEXT("含局部绑定的副本来自旧草稿，请核对声明并重新复制。"));
			}
			if (Selection.Targets.IsEmpty()) { return Fail(TEXT("请勾选至少一个粘贴目标。")); }
			TSet<FName> Seen;
			TArray<FString> Labels;
			FString Origin, Action;
			Clipboard.Source.ToString().Split(TEXT("."), &Origin, &Action);
			for (FName Target : Selection.Targets)
			{
				if (Seen.Contains(Target)) { return Fail(TEXT("目标动作重复，请重新选择。")); }
				Seen.Add(Target);
				if (!Independent(Trial, Target, Report)) { return false; }
				if (!Clipboard.CrossSkillLimit.IsEmpty() && !Target.ToString().StartsWith(Origin + TEXT(".")))
				{
					Report = Target.ToString() + TEXT("  ·  ") + Clipboard.CrossSkillLimit;
					return false;
				}
				TArray<FGuid> Added;
				if (!PasteClips(Trial, Target, Selection.Milliseconds, Clipboard.Clips, Added, Report))
				{
					Report = Target.ToString() + TEXT("  ·  ") + Report;
					return false;
				}
				Labels.Add(Target.ToString());
			}
			if (!IsolatedClips(Doc, Trial, Selection.Targets, Report)) { return false; }
			State = Selection.Targets[0];
			Title = FString::Printf(TEXT("粘贴 %d 个片段至 %s  ·  起点 %d ms，用新编号区分重名窗口"),
				Clipboard.Clips.Num(), *FString::Join(Labels, TEXT("、")), Selection.Milliseconds);
		}
		else if (Op == EOperation::Shift || Op == EOperation::Delete)
		{
			FClipClipboard Local;
			if (!CopyClips(Trial, Source, Selection.Clips, Local, Report)) { return false; }
			if (Op == EOperation::Shift)
			{
				if (!Trial.MoveClips(Selection.Clips, Selection.Milliseconds, Report)) { return false; }
				Title = FString::Printf(TEXT("平移 %d 个片段  ·  %+d ms"), Selection.Clips.Num(), Selection.Milliseconds);
			}
			else
			{
				if (!DeleteClips(Trial, Source, Selection.Clips, Report)) { return false; }
				Title = FString::Printf(TEXT("删除 %d 个片段"), Selection.Clips.Num());
			}
			if (!IsolatedClips(Doc, Trial, {&Source, 1}, Report)) { return false; }
		}
		else
		{
			if (!Rename(Trial, Source, Selection.Name, Op == EOperation::RenameSlot, State, Report)) { return false; }
			Title = Source.ToString() + TEXT("  →  ") + State.ToString() + TEXT("  ·  仅更新当前技能集内的引用");
		}

		TArray<FString> Files;
		for (const FString& File : Doc.Set().Dependencies)
		{
			if (!Trial.Draft(File).Equals(Doc.Draft(File), ESearchCase::CaseSensitive)) { Files.Add(File); }
		}
		if (Files.IsEmpty()) { return Fail(TEXT("没有需要应用的改动。")); }
		for (const FString& File : Files)
		{
			if (!Doc.MatchesDisk(File)) { Report = TEXT("文件已被外部修改，请重新核对  ") + File; return false; }
		}
		Session = Doc.SessionId();
		Version = Doc.Set().Fingerprint;
		Expected = Trial.Set().Fingerprint;
		Focus = Trial.Current();
		for (const FString& File : Files) { Values.Add(File, Trial.Draft(File)); }
		Report = Title + TEXT("\n将修改  ") + FString::Join(Files, TEXT("、")) + TEXT("  ·  仅改草稿，可一次撤销");
		return true;
	}

	bool FPlan::Apply(FWorkspace& Doc, FString& Report)
	{
		if (!Ready() || Session != Doc.SessionId() || !Doc.Valid() || Doc.Set().Fingerprint != Version)
		{
			Report = TEXT("草稿或选择已变化，请重新预检。");
			return false;
		}
		for (const auto& Item : Values)
		{
			if (!Doc.MatchesDisk(Item.Key)) { Report = TEXT("文件已被外部修改，未应用  ") + Item.Key; return false; }
		}
		if (!Doc.ApplyDrafts(Values, Focus, Report, [&](const FWorkspace& Candidate)
		{
			if (Candidate.Set().Fingerprint == Expected) { return true; }
			Report = TEXT("校验结果与预检不符，请重新预检。");
			return false;
		})) { return false; }
		Report = FString::Printf(TEXT("已更新 %d 个草稿。Ctrl+Z 整批撤销，Ctrl+Shift+S 全部保存。"), Values.Num());
		Values.Reset();
		return true;
	}
}
