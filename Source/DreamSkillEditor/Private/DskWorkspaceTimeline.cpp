// Copyright DreamMoon. All Rights Reserved.

#include "DskWorkspace.h"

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
			return Offset == 0 ? Anchor : Anchor + FString::Printf(TEXT("%+dms"), Offset);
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

	bool FWorkspace::MoveClip(const FGuid& Id, int32 StartMs, int32 EndMs, FString& Error)
	{
		Error.Reset();
		const FGuid Stable = Id;
		const FDreamSkillAction* Action = nullptr;
		const auto* Clip = ClipById(Result, Stable, Action);
		const auto* Mapping = Result.ClipSources.Find(Stable);
		if (!Clip || !Mapping || !Buffers.Contains(Mapping->File) || StartMs < 0 || StartMs > Action->DurationMs
			|| (Clip->EndMs == INDEX_NONE ? EndMs != INDEX_NONE : EndMs <= StartMs || EndMs > Action->DurationMs))
		{
			Error = TEXT("Select a current clip and keep both ends in the action.");
			return false;
		}
		if (!Mapping->DefinitionFile.IsEmpty())
		{
			Error = TEXT("Shared template. Edit its definition in source to change all uses.");
			return false;
		}
		if (Clip->StartMs == StartMs && Clip->EndMs == EndMs) { return true; }
		const FString File = Mapping->File;
		Lang::FDocument Doc;
		TArray<Lang::FDiagnostic> Errors;
		const auto* Node = Lang::Parse(Buffers.FindChecked(File).Draft, Doc, Errors, File) ?
			Doc.Nodes.FindByPredicate([&](const Lang::FNode& Item)
			{
				return Item.Kind == Lang::ENodeKind::Timed && Item.Span.Offset == Mapping->Site.Offset;
			}) : nullptr;
		if (!Node || (Node->EndTime.Length != 0) != (EndMs != INDEX_NONE))
		{
			Error = TEXT("Cannot locate an editable time expression.");
			return false;
		}
		FString Draft = Doc.Source;
		auto Change = [&](Lang::FSpan Span, int32 Value)
		{
			Draft = Draft.Left(Span.Offset) + TimeAt(Doc.Slice(Span), Value, *Action, Result.FrameRate) + Draft.Mid(Span.End());
		};
		if (Clip->EndMs != EndMs) { Change(Node->EndTime, EndMs); }
		if (Clip->StartMs != StartMs) { Change(Node->StartTime, StartMs); }

		// The source spans and clip addresses are invalidated by a new compile.
		Buffers.FindChecked(File).Draft = MoveTemp(Draft);
		const auto* Updated = Validate() ? ClipById(Result, Stable, Action) : nullptr;
		if (!Updated || Updated->StartMs != StartMs || Updated->EndMs != EndMs)
		{
			Error = Issues.IsEmpty() ? TEXT("Time cannot round-trip. Edit the expression in source.") : Issues[0].Diagnostic.Message;
			Buffers.FindChecked(File).Draft = MoveTemp(Doc.Source);
			Validate();
			return false;
		}
		Select(File);
		Record(File, MoveTemp(Doc.Source), false);
		return true;
	}
}
