// Copyright DreamMoon. All Rights Reserved.

#include "DskAssembly.h"
#include "Misc/Paths.h"

#if DSK_WITH_STAGE
#include "DreamStageAsset.h"
#include "DreamStageCompiler.h"
#endif

namespace UE::DreamSkill::Compiler::Assembly
{
	using namespace Lang;

	static FString Seconds(int32 Ms)
	{
		return FString::Printf(TEXT("%d.%03ds"), Ms / 1000, Ms % 1000);
	}

	bool BindAction(FInput& Input, const FDocument& Doc, FName Slot, FDreamSkillAction& Action,
		FCompiledSet& Set, TArray<FIssue>& Issues)
	{
		const auto* Source = Doc.Nodes.FindByPredicate([&](const FNode& N)
		{
			return N.Kind == ENodeKind::Action && Action.Id == FName(*N.Name);
		});
		if (!Source) { Source = &Doc.Nodes[Doc.Root]; }
		TArray<const FNode*> Events;
		for (const int32 Child : Source->Children)
		{
			if (Doc.Nodes[Child].Kind == ENodeKind::Group && Doc.Nodes[Child].Name == TEXT("CameraRig"))
			{
				Input.IndexRig(Doc, Doc.Nodes[Child], Slot, Action.Id, Set);
			}
			if (Doc.Nodes[Child].Kind != ENodeKind::Timeline) { continue; }
			for (const int32 Track : Doc.Nodes[Child].Children)
			{
				for (const int32 Entry : Doc.Nodes[Track].Children) { Events.Add(&Doc.Nodes[Entry]); }
			}
		}
		FString Path = Doc.FilePath, Stage;
		if (!Action.Stage.IsEmpty())
		{
			const FString Ext = FPaths::GetExtension(Action.Stage).ToLower();
			if ((Ext != TEXT("dstage") && Ext != TEXT("stage")) || !Input.Read(Action.Stage, Ext, Path, Issues))
			{
				return Fail(Issues, Doc, *Source, TEXT("DSK3201"), TEXT("Expected a readable .dstage or .stage file."));
			}
			Stage = Input.Texts.FindChecked(Path);
			Stage.ReplaceInline(TEXT("\r\n"), TEXT("\n"));
			Stage.ReplaceInline(TEXT("\r"), TEXT("\n"));
			Stage += TEXT("\n");
		}
		else
		{
			Stage = TEXT("stage ") + Slot.ToString() + TEXT("_") + Action.Id.ToString() + TEXT("\n  duration ") + Seconds(Action.DurationMs) + TEXT("\n");
		}
		int32 Line = 1;
		for (const TCHAR Ch : Stage) { Line += Ch == '\n'; }
		TMap<int32, const FNode*> Locations;
		for (int32 I = 0; I < Action.Clips.Num(); ++I)
		{
			const auto& Clip = Action.Clips[I];
			const auto* Site = Events.IsValidIndex(I) ? Events[I] : Source;
			auto& Mapping = Set.ClipSources.Add(Clip.StableId);
			Mapping.File = Input.Relative(Site->OriginFile.IsEmpty() ? Doc.FilePath : Site->OriginFile);
			Mapping.Site = Site->OriginFile.IsEmpty() ? Site->Span : Site->OriginSpan;
			Mapping.DefinitionFile = Input.Relative(Site->DefinitionFile);
			Mapping.Definition = Site->DefinitionSpan;
			Mapping.Start = Doc.Slice(Site->StartTime);
			Mapping.End = Doc.Slice(Site->EndTime);
			if (Clip.Track == TEXT("anim"))
			{
				const FName* Target = Set.Channels.Find(Clip.Channel);
				if (!Target || (Clip.Arguments.StartsWith(TEXT("AnimSet.")) && Set.AnimSet.IsNone()))
				{
					return Fail(Issues, Doc, *Site, TEXT("DSK3102"), TEXT("Unbound animation channel or AnimSet: ") + Clip.Channel.ToString());
				}
				const FName Group = Input.Groups.FindRef(Clip.Channel);
				for (int32 J = 0; J < I; ++J)
				{
					const auto& Other = Action.Clips[J];
					if (Other.Track != TEXT("anim")) { continue; }
					const bool bConflict = Set.Channels.FindRef(Other.Channel) == *Target ||
						(!Group.IsNone() && Group == Input.Groups.FindRef(Other.Channel));
					if (bConflict && Clip.StartMs < (Other.EndMs < 0 ? Action.DurationMs : Other.EndMs)
						&& Other.StartMs < (Clip.EndMs < 0 ? Action.DurationMs : Clip.EndMs))
					{
						return Fail(Issues, Doc, *Site, TEXT("DSK3102"), TEXT("Simultaneous animation layers share a slot or group."));
					}
				}
				TArray<FString> Parts;
				Clip.Arguments.ParseIntoArrayWS(Parts);
				if (!Parts.IsEmpty()) { Set.DeferredBindings.AddUnique(Parts[0]); }
			}
			if (Clip.Verb == TEXT("block") && Clip.Arguments.StartsWith(TEXT("Input.")) &&
				!Set.InputGroups.Contains(FName(*Clip.Arguments.Mid(6))) && !Set.Inputs.FindKey(FName(*Clip.Arguments)))
			{
				return Fail(Issues, Doc, *Site, TEXT("DSK3103"), TEXT("Unknown input or input group: ") + Clip.Arguments);
			}
			if (!Clip.bPresentation) { continue; }
			Locations.Add(Line++, Site);
			Locations.Add(Line++, Site);
			Stage += TEXT("  ") + Clip.Track.ToString() + TEXT("\n    ") + Seconds(Clip.StartMs);
			if (Clip.EndMs != INDEX_NONE) { Stage += TEXT("..") + Seconds(Clip.EndMs); }
			Stage += TEXT(" ") + Clip.Verb.ToString() + TEXT(" ") + Clip.Arguments + TEXT("\n");
		}
		if (Action.Stage.IsEmpty() && Locations.IsEmpty()) { return true; }
#if DSK_WITH_STAGE
		::DreamStage::FStageBuild Build;
		::DreamStage::Syntax::FDnaDiagnosticSink Sink;
		if (!::DreamStage::CompileText({Path, Stage}, Build, Sink))
		{
			for (const auto& D : Sink.GetDiagnostics())
			{
				if (const auto* Site = Locations.FindRef(D.Span.Line))
				{
					Fail(Issues, Doc, *Site, *D.Code, D.Message.ToString());
				}
				else
				{
					Issues.Add(FIssue{Path, {D.Code, D.Message.ToString(), {0, 0, D.Span.Line, D.Span.Column}}});
				}
			}
			return false;
		}
		if (Build.Performance.bLineRelative || !FMath::IsNearlyEqual(Build.Performance.Duration * 1000.f, float(Action.DurationMs), 0.5f))
		{
			return Fail(Issues, Doc, *Source, TEXT("DSK3202"), TEXT("Presentation duration must match the action clock."));
		}
		if (Action.View.bEnabled)
		{
			// The viewer consumes sampled camera poses only. Do not silently run an
			// external director's world, HUD, sound or restoration commands.
			auto Reject = [&](int32 At, const TCHAR* Message, const TCHAR* Code = TEXT("DSK4103"))
			{
				if (const auto* Site = Locations.FindRef(At)) { return Fail(Issues, Doc, *Site, Code, Message); }
				Issues.Add(FIssue{ Path, { Code, Message, { 0, 0, FMath::Max(1, At), 1 } } });
				return false;
			};
			const auto& Data = Build.Performance;
			if (!Data.GameplayTag.IsNone() || Build.Business.Num()) { return Reject(Data.SourceLine, TEXT("View does not accept gameplay bindings.")); }
			if (Data.Marks.Num()) { return Reject(Data.Marks[0].SourceLine, TEXT("View does not accept blocking marks.")); }
			if (Data.Restore.Num()) { return Reject(Data.Restore[0].SourceLine, TEXT("View must blend back within the camera track before Recover.")); }
			for (const auto& Entry : Data.Entries)
			{
				if (Entry.Track != EDnaStageTrack::Camera || Entry.Verb == EDnaStageVerb::Shake)
				{
					return Reject(Entry.SourceLine, TEXT("View only accepts camera poses and blends."));
				}
				if (FMath::Max(Entry.End, Entry.Start + Entry.Over) * 1000.f > Action.View.RecoverMs + 0.5f)
				{
					return Reject(Entry.SourceLine, TEXT("Camera movement must finish by View.Recover."));
				}
			}
			if (Action.Space.bEnabled)
			{
				// A valid stage can contain no camera at all, or only a game-view blend.
				// Require an explicit shot at the handoff, before allocating a scene.
				bool bHasShot = false;
				for (const auto& Entry : Data.Entries)
				{
					if (Entry.Start * 1000.f > Action.Space.EnterMs + 0.5f) { break; }
					if (Entry.Verb == EDnaStageVerb::BlendBack) { bHasShot = false; }
					else if (Entry.Verb == EDnaStageVerb::Cut || Entry.Verb == EDnaStageVerb::BlendTo || Entry.Verb == EDnaStageVerb::Whip)
					{
						bHasShot = Data.FindShot(Entry.Target) != nullptr;
					}
				}
				if (!bHasShot) { return Reject(Data.SourceLine, TEXT("Space requires a camera shot at Enter."), TEXT("DSK4105")); }
				// The real-world director owns a camera from the first sample, before the realm is visible.
				const auto& Opening = Data.Entries[0];
				if (Opening.Start != 0.f || Opening.Verb != EDnaStageVerb::Cut)
				{
					return Reject(Opening.SourceLine, TEXT("Space requires an opening camera cut at 0s."), TEXT("DSK4105"));
				}
			}
		}
		const FString Key = Slot.ToString() + TEXT(".") + Action.Id.ToString();
		Set.Stages.Add(FName(*Key), MakeShared<FDnaStageData>(MoveTemp(Build.Performance)));
		return true;
#else
		return Fail(Issues, Doc, *Source, TEXT("DSK3203"), TEXT("Install DreamStage to compile presentation tracks."));
#endif
	}
}

namespace UE::DreamSkill::Compiler
{
	bool AttachStages(const FCompiledSet& Set, UDreamSkillSet& Asset, TArray<FIssue>& Issues)
	{
		decltype(Asset.Stages) Stages;
		for (const auto& Pair : Set.Stages)
		{
#if DSK_WITH_STAGE
			if (Pair.Value.IsValid())
			{
				auto* Stage = NewObject<UDreamStageAsset>(&Asset);
				Stage->SetStage(*Pair.Value);
				Stages.Add(Pair.Key, Stage);
				continue;
			}
#endif
			Issues.Add(FIssue{Set.SourceFile, {TEXT("DSK3203"), TEXT("Cannot attach stage: ") + Pair.Key.ToString(), {}}});
			return false;
		}
		Asset.Stages = MoveTemp(Stages);
		return true;
	}
}
