// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "SDskTimeline.h"

namespace UE::DreamSkill::Editor
{
	void SDskWorkspace::SelectBatch(TArray<FGuid> Ids)
	{
		Refresh();
		if (Ids.IsEmpty()) { return; }
		const FGuid First = Ids[0];
		Timeline->SetSelection(MoveTemp(Ids));
		Pick(First);
	}

	void SDskWorkspace::ShiftClips(TArray<FGuid> Ids, int32 Delta)
	{
		bPlaying = false;
		FString Error;
		if (!Document->MoveClips(Ids, Delta, Error)) { Status = Error; return; }
		const int32 Count = Ids.Num();
		SelectBatch(MoveTemp(Ids));
		Status = FString::Printf(TEXT("已移动 %d 个片段    ·    %+d ms    ·    Ctrl+Z 撤销"), Count, Delta);
	}

	void SDskWorkspace::TimelineCommand(EClipCommand Command)
	{
		switch (Command)
		{
		case EClipCommand::Undo:
		case EClipCommand::Redo: if (Document->Undo(Command == EClipCommand::Redo)) { Refresh(); } return;
		case EClipCommand::Save: Save(); return;
		case EClipCommand::Play: TogglePlay(); return;
		case EClipCommand::Forward: StepFrame(1); return;
		case EClipCommand::Back: StepFrame(-1); return;
		default: break;
		}
		bPlaying = false;
		const auto* Action = Document->FindAction(Selected);
		if (!Action) { Status = TEXT("请先选择一个动作。"); return; }
		const auto Ids = Timeline->GetSelection();
		if (Command != EClipCommand::Paste && Ids.ContainsByPredicate([this](FGuid Id) { return !Timeline->AllowsClip(Id); }))
		{
			Status = TEXT("请先显示并解锁选中片段所在的轨道组。");
			return;
		}
		if (Ids.IsEmpty() && Command != EClipCommand::Paste) { Status = TEXT("请点击片段、Ctrl 多选或拖动空白区域框选。"); return; }
		FString Error;
		if (Command == EClipCommand::Remove)
		{
			if (!DeleteClips(*Document, Selected, Ids, Error)) { Status = Error; return; }
			Refresh();
			Status = FString::Printf(TEXT("已删除 %d 个片段    ·    Ctrl+Z 撤销"), Ids.Num());
			return;
		}
		if (Command == EClipCommand::Copy)
		{
			Status = CopyClips(*Document, Selected, Ids, Clipboard, Error)
				? FString::Printf(TEXT("已复制 %d 个片段，定位播放头后按 Ctrl+V。"), Clipboard.Num()) : Error;
			return;
		}
		FClipClipboard Snapshot;
		int32 Start = PositionMs;
		const bool Duplicate = Command == EClipCommand::Duplicate;
		if (Duplicate)
		{
			if (!CopyClips(*Document, Selected, Ids, Snapshot, Error)) { Status = Error; return; }
			Start = 0;
			const int32 Step = FMath::Max(1, FMath::RoundToInt(1000.f / FMath::Max(1, Document->Set().FrameRate)));
			for (const auto& Row : Action->Clips)
			{
				if (Ids.Contains(Row.StableId))
				{
					const int32 Next = Row.EndMs >= 0 ? Row.EndMs : int32(FMath::Min<int64>(MAX_int32, int64(Row.StartMs) + Step));
					Start = FMath::Max(Start, Next);
				}
			}
		}
		TArray<FGuid> NewIds;
		const auto& ClipsToPaste = Duplicate ? Snapshot : Clipboard;
		if (!ClipsToPaste.AllTracksMatch([this](FName Track) { return Timeline->AllowsTrack(Track); }))
		{
			Status = TEXT("目标轨道已锁定或隐藏，未粘贴任何片段。");
			return;
		}
		if (!PasteClips(*Document, Selected, Start, ClipsToPaste, NewIds, Error)) { Status = Error; return; }
		const int32 Count = NewIds.Num();
		SelectBatch(MoveTemp(NewIds));
		Status = FString::Printf(TEXT("已在 %d ms 粘贴 %d 个片段    ·    Ctrl+Z 撤销"), Start, Count);
	}
}
