// Copyright DreamMoon. All Rights Reserved.

#include "DskWorkspace.h"
#include "DreamSkillAnimPlan.h"

namespace UE::DreamSkill::Editor
{
	static FString TimeAt(const FString& Original, int32 Ms, const FDreamSkillAction& Action, int32 Rate)
	{
		if (Original.StartsWith(TEXT("@")))
		{
			int32 Length = 1;
			while (Length < Original.Len() && Original[Length] != '+' && Original[Length] != '-') { ++Length; }
			const FString Anchor = Original.Left(Length).TrimEnd();
			const FName Name(*Anchor.Mid(1).TrimStart());
			const int32 Base = Name == TEXT("End") ? Action.DurationMs : Action.Markers.FindRef(Name);
			const int32 Offset = Ms - Base;
			const FString UnitSource = Length < Original.Len() ? Original.Mid(Length + 1) : FString();
			if (Offset == 0)
			{
				// A bare marker round-trips through a generated ms offset. Retain explicitly authored frames or seconds.
				if (UnitSource.IsEmpty() || UnitSource.EndsWith(TEXT("ms"))) { return Anchor; }
				return Anchor + Original.Mid(Length, 1) + TimeAt(UnitSource, 0, Action, Rate);
			}
			return Anchor + (Offset > 0 ? TEXT("+") : TEXT("-")) + TimeAt(UnitSource, FMath::Abs(Offset), Action, Rate);
		}
		if (Original.EndsWith(TEXT("%")) && Action.DurationMs > 0)
		{
			return FString::SanitizeFloat(100.0 * Ms / Action.DurationMs, 0) + TEXT("%");
		}
		if (Original.EndsWith(TEXT("f")) && Rate > 0)
		{
			return FString::SanitizeFloat(double(Ms) * Rate / 1000.0, 0) + TEXT("f");
		}
		if (Original.EndsWith(TEXT("s")) && !Original.EndsWith(TEXT("ms")))
		{
			return FString::SanitizeFloat(double(Ms) / 1000.0, 0) + TEXT("s");
		}
		return FString::FromInt(Ms) + TEXT("ms");
	}

	static const FDreamSkillClip* ClipById(const Compiler::FCompiledSet& Set, FGuid Id, const FDreamSkillAction*& Owner)
	{
		for (const auto& Pair : Set.Slots)
		{
			for (const auto& Action : Pair.Value.Actions)
			{
				for (const auto& Clip : Action.Clips)
				{
					if (Clip.StableId == Id) { Owner = &Action; return &Clip; }
				}
			}
		}
		return nullptr;
	}

	static bool Retime(FWorkspace& Workspace, TConstArrayView<FGuid> Ids, int32 DeltaMs,
		TOptional<FIntPoint> Absolute, FString& Error)
	{
		Error.Reset();
		auto Fail = [&](const TCHAR* Message) { Error = Message; return false; };
		const auto& Set = Workspace.Set();
		const FDreamSkillAction* Action = nullptr;
		if (Ids.IsEmpty() || !ClipById(Set, Ids[0], Action)) { return Fail(TEXT("请选择当前动作中的有效片段。")); }

		TMap<FGuid, FIntPoint> Targets;
		for (const FGuid& Id : Ids)
		{
			if (!Id.IsValid() || Targets.Contains(Id)) { return Fail(TEXT("片段标识无效或重复。")); }
			Targets.Add(Id, FIntPoint::ZeroValue);
		}
		FString File;
		TMap<int32, const FDreamSkillClip*> Sites;
		bool bChanged = false, bMoveAnimation = false;
		for (const auto& Clip : Action->Clips)
		{
			auto* Target = Targets.Find(Clip.StableId);
			if (!Target) { continue; }
			const auto* Mapping = Set.ClipSources.Find(Clip.StableId);
			if (!Mapping || Mapping->File.IsEmpty() || (!File.IsEmpty() && File != Mapping->File) || Sites.Contains(Mapping->Site.Offset))
			{
				return Fail(TEXT("所选片段必须位于同一可编辑源文件且来源明确。"));
			}
			if (!Mapping->DefinitionFile.IsEmpty()) { return Fail(TEXT("所选片段包含共享模板，请在源码中编辑定义。")); }
			const bool bPoint = Clip.EndMs == INDEX_NONE;
			const int64 Start = Absolute ? Absolute->X : int64(Clip.StartMs) + DeltaMs;
			const int64 End = Absolute ? Absolute->Y : bPoint ? INDEX_NONE : int64(Clip.EndMs) + DeltaMs;
			if (Start < 0 || Start > Action->DurationMs || (bPoint ? End != INDEX_NONE : End <= Start || End > Action->DurationMs))
			{
				return Fail(TEXT("请将每个片段的起止时间保持在动作范围内。"));
			}
			*Target = FIntPoint(int32(Start), int32(End));
			bChanged |= Start != Clip.StartMs || End != Clip.EndMs;
			bMoveAnimation |= !Absolute && Clip.Track == TEXT("anim");
			File = Mapping->File;
			Sites.Add(Mapping->Site.Offset, &Clip);
		}
		if (Sites.Num() != Ids.Num()) { return Fail(TEXT("请选择同一动作中仍然有效的片段。")); }
		if (!bChanged) { return true; }

		Lang::FDocument Doc;
		TArray<Lang::FDiagnostic> Errors;
		if (!Lang::Parse(Workspace.Draft(File), Doc, Errors, File)) { return Fail(TEXT("无法解析片段源码。")); }
		int32 Rate = Set.FrameRate;
		for (const auto& Node : Doc.Nodes)
		{
			if (Node.Kind == Lang::ENodeKind::Field && Node.Name == TEXT("FrameRate") && Node.Parent != INDEX_NONE
				&& Doc.Nodes[Node.Parent].Kind == Lang::ENodeKind::Action && FName(*Doc.Nodes[Node.Parent].Name) == Action->Id)
			{
				const int32 Local = FCString::Atoi(*Doc.Slice(Node.ValueSpan));
				if (Local > 0) { Rate = Local; }
				break;
			}
		}
		// The source parser emits nodes in order. Copy untouched ranges once, independent of selection order.
		FString Draft;
		int32 Cursor = 0;
		auto Change = [&](Lang::FSpan Span, int32 Value)
		{
			Draft.AppendChars(*Doc.Source + Cursor, Span.Offset - Cursor);
			Draft += TimeAt(Doc.Slice(Span), Value, *Action, Rate);
			Cursor = Span.End();
		};
		for (const auto& Node : Doc.Nodes)
		{
			if (Node.Kind != Lang::ENodeKind::Timed) { continue; }
			const auto* Clip = Sites.FindRef(Node.Span.Offset);
			if (!Clip) { continue; }
			const FIntPoint Target = Targets.FindChecked(Clip->StableId);
			if ((Node.EndTime.Length != 0) != (Target.Y != INDEX_NONE)) { return Fail(TEXT("片段时间表达式与编译结果不一致。")); }
			if (Clip->StartMs != Target.X) { Change(Node.StartTime, Target.X); }
			if (Clip->EndMs != Target.Y) { Change(Node.EndTime, Target.Y); }
			Sites.Remove(Node.Span.Offset);
		}
		if (!Sites.IsEmpty()) { return Fail(TEXT("无法定位全部片段的时间表达式。")); }
		Draft += *Doc.Source + Cursor;

		// Check stable IDs and exact millisecond targets in the isolated candidate, before recording history.
		return Workspace.ApplyDraft(File, MoveTemp(Draft), Error, [&](const FWorkspace& Candidate)
		{
			const FDreamSkillAction* Updated = nullptr;
			if (!ClipById(Candidate.Set(), Ids[0], Updated)) { return Fail(TEXT("校验后未找到所选片段。")); }
			int32 Matched = 0;
			for (const auto& Clip : Updated->Clips)
			{
				const FIntPoint* Target = Targets.Find(Clip.StableId);
				if (Target && Clip.StartMs == Target->X && Clip.EndMs == Target->Y) { ++Matched; }
			}
			if (Matched != Targets.Num()) { return Fail(TEXT("时间无法精确换算，请在源码中调整。")); }
			if (bMoveAnimation)
			{
				auto* Bindings = NewObject<UDreamSkillSet>();
				Bindings->Channels = Candidate.Set().Channels;
				Bindings->ChannelSettings = Candidate.Set().ChannelSettings;
				Bindings->AnimSet = Candidate.Set().AnimSet;
				FDreamSkillAnimPlanData Plan;
				if (!FDreamSkillAnimPlan::Build(*Bindings, *Updated, Plan, Error)) { return false; }
			}
			return true;
		});
	}

	bool FWorkspace::MoveClip(const FGuid& Id, int32 StartMs, int32 EndMs, FString& Error)
	{
		return Retime(*this, { &Id, 1 }, 0, FIntPoint(StartMs, EndMs), Error);
	}

	bool FWorkspace::MoveClips(TConstArrayView<FGuid> Ids, int32 DeltaMs, FString& Error)
	{
		return Retime(*this, Ids, DeltaMs, {}, Error);
	}
}
