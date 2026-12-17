// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillAnimPlan.h"

#include "Internationalization/TextChar.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::AnimPlan
{
	// Runtime assets retain a compact argument string. Read the same token boundaries
	// as the source compiler without depending on its uncooked-only language module.
	struct FReader
	{
		const FString& Text;
		int32 Pos = 0;

		bool End()
		{
			while (Pos < Text.Len() && (Text[Pos] == TEXT(' ') || Text[Pos] == TEXT('\t'))) ++Pos;
			return Pos == Text.Len();
		}

		bool Accept(TCHAR Ch)
		{
			if (End() || Text[Pos] != Ch) return false;
			++Pos;
			return true;
		}

		bool Identifier(FString& Value)
		{
			if (End()) return false;
			const int32 Start = Pos;
			while (Pos < Text.Len())
			{
				int32 Width = 1;
				const UTF32CHAR Ch = FTextChar::GetCodepoint(*Text + Pos, &Width);
				if (Ch != TEXT('_') && !(Ch >= 0x3400 && Ch <= 0x4DBF) && !(Ch >= 0x4E00 && Ch <= 0x9FFF)
					&& !FTextChar::IsAlpha(Ch) && (Pos == Start || !FTextChar::IsDigit(Ch))) break;
				Pos += Width;
			}
			if (Pos == Start || Pos - Start >= NAME_SIZE) return false;
			Value = Text.Mid(Start, Pos - Start);
			return !Value.Equals(TEXT("None"), ESearchCase::IgnoreCase);
		}

		bool Name(FName& Value)
		{
			FString Word;
			if (!Identifier(Word)) return false;
			Value = FName(*Word);
			return !Value.IsNone();
		}

		bool Boolean(bool& Value)
		{
			FString Word;
			if (!Identifier(Word)) return false;
			if (Word.Equals(TEXT("true"), ESearchCase::CaseSensitive)) Value = true;
			else if (Word.Equals(TEXT("false"), ESearchCase::CaseSensitive)) Value = false;
			else return false;
			return true;
		}

		bool Dam(FString& Path)
		{
			if (!Accept(TEXT('"'))) return false;
			Path.Reset();
			while (Pos < Text.Len())
			{
				TCHAR Ch = Text[Pos++];
				if (Ch == TEXT('"'))
				{
					return !FPaths::GetBaseFilename(Path).TrimStartAndEnd().IsEmpty() && Path.EndsWith(TEXT(".dam"))
						&& Path.Len() < NAME_SIZE && Accept(TEXT(')'));
				}
				if (Ch == TEXT('\\'))
				{
					if (Pos == Text.Len() || (Text[Pos] != TEXT('\\') && Text[Pos] != TEXT('"'))) return false;
					Ch = Text[Pos++];
				}
				if (Ch < TEXT(' ')) return false;
				Path.AppendChar(Ch);
			}
			return false;
		}

		bool Play(FDreamSkillAnimLayer& Layer)
		{
			if (!Identifier(Layer.Source)) return false;
			if (Layer.Source.Equals(TEXT("Montage"), ESearchCase::CaseSensitive) && Accept(TEXT('(')))
			{
				if (!Dam(Layer.Source)) return false;
			}
			else
			{
				while (Accept(TEXT('.')))
				{
					FString Part;
					if (!Identifier(Part)) return false;
					Layer.Source += TEXT(".") + Part;
					if (Layer.Source.Len() >= NAME_SIZE) return false;
				}
				if (Layer.Source.Equals(TEXT("AnimSet"), ESearchCase::CaseSensitive)) return false;
			}

			FString Word;
			if (!Identifier(Word)) return false;
			if (Word.Equals(TEXT("section"), ESearchCase::CaseSensitive))
			{
				if (!Name(Layer.Section) || !Identifier(Word)) return false;
			}
			if (!Word.Equals(TEXT("on"), ESearchCase::CaseSensitive) || !Name(Layer.Channel)) return false;

			bool bHasClock = false;
			while (!End())
			{
				if (!Identifier(Word)) return false;
				if (Word.Equals(TEXT("master"), ESearchCase::CaseSensitive) && !bHasClock)
				{
					Layer.Sync = EDreamSkillSync::Master;
					bHasClock = true;
				}
				else if (Word.Equals(TEXT("sync"), ESearchCase::CaseSensitive) && !bHasClock)
				{
					if (!Identifier(Word)) return false;
					if (Word.Equals(TEXT("Normalized"), ESearchCase::CaseSensitive)) Layer.Sync = EDreamSkillSync::Normalized;
					else if (!Word.Equals(TEXT("Independent"), ESearchCase::CaseSensitive)) return false;
					bHasClock = true;
				}
				else if (Word.Equals(TEXT("loop"), ESearchCase::CaseSensitive) && !Layer.bLoop) Layer.bLoop = true;
				else if (Word.Equals(TEXT("additive"), ESearchCase::CaseSensitive) && !Layer.bAdditive) Layer.bAdditive = true;
				else return false;
			}
			return true;
		}

		bool Settings(FDreamSkillAnimLayer& Layer)
		{
			FString Word;
			FName DeclaredSlot;
			if (!Identifier(Word) || !Word.Equals(TEXT("Slot"), ESearchCase::CaseSensitive) || !Accept(TEXT('('))
				|| !Name(DeclaredSlot) || DeclaredSlot != Layer.Slot) return false;
			TSet<FString> Seen;
			while (Accept(TEXT(',')))
			{
				if (!Identifier(Word) || Seen.Contains(Word) || !Accept(TEXT('='))) return false;
				Seen.Add(Word);
				if (Word.Equals(TEXT("Group"), ESearchCase::CaseSensitive))
				{
					if (!Name(Layer.Group)) return false;
				}
				else if (Word.Equals(TEXT("Mask"), ESearchCase::CaseSensitive))
				{
					if (!Name(Layer.Mask)) return false;
				}
				else if (Word.Equals(TEXT("Exclusive"), ESearchCase::CaseSensitive))
				{
					if (!Boolean(Layer.bExclusive)) return false;
				}
				else if (Word.Equals(TEXT("Additive"), ESearchCase::CaseSensitive))
				{
					bool bAdditive = false;
					if (!Boolean(bAdditive) || (!bAdditive && Layer.bAdditive)) return false;
					Layer.bAdditive = bAdditive;
				}
				else return false;
			}
			return Accept(TEXT(')')) && End();
		}
	};

	static bool Conflicts(const FDreamSkillAnimLayer& A, const FDreamSkillAnimLayer& B)
	{
		if (A.EndMs <= B.StartMs || B.EndMs <= A.StartMs) return false;
		return A.Channel == B.Channel || A.Slot == B.Slot || (!A.Group.IsNone() && A.Group == B.Group)
			|| A.bExclusive || B.bExclusive;
	}
}

bool FDreamSkillAnimPlan::Build(const UDreamSkillSet& Set, const FDreamSkillAction& Action,
	FDreamSkillAnimPlanData& Out, FString& Error)
{
	using namespace UE::DreamSkill::AnimPlan;
	Error.Reset();
	if (Action.bInstant ? Action.DurationMs != 0 : Action.DurationMs <= 0)
	{
		Error = FString::Printf(TEXT("Invalid animation duration for action '%s'."), *Action.Id.ToString());
		return false;
	}

	FDreamSkillAnimPlanData Plan;
	Plan.DurationMs = Action.DurationMs;
	bool bHasMaster = false;
	TSet<FGuid> Ids;
	for (int32 Index = 0; Index < Action.Clips.Num(); ++Index)
	{
		const auto& Clip = Action.Clips[Index];
		if (Clip.Track != TEXT("anim")) continue;
		auto Reject = [&](const FString& Reason)
		{
			Error = FString::Printf(TEXT("Action '%s', animation clip %d on '%s': %s"),
				*Action.Id.ToString(), Index, *Clip.Channel.ToString(), *Reason);
			return false;
		};
		if (Clip.Verb != TEXT("play") || Clip.bPresentation) return Reject(TEXT("Expected an animation play instruction."));
		FDreamSkillAnimLayer Layer;
		Layer.ClipId = Clip.StableId;
		Layer.StartMs = Clip.StartMs;
		Layer.EndMs = Clip.EndMs == INDEX_NONE ? Plan.DurationMs : Clip.EndMs;
		if (Layer.StartMs < 0 || Layer.EndMs <= Layer.StartMs || Layer.EndMs > Plan.DurationMs)
		{
			return Reject(TEXT("The half-open interval must be nonempty and inside the action."));
		}
		if (Layer.ClipId.IsValid())
		{
			if (Ids.Contains(Layer.ClipId)) return Reject(TEXT("Duplicate animation clip ID."));
			Ids.Add(Layer.ClipId);
		}
		if (!FReader{Clip.Arguments}.Play(Layer))
		{
			return Reject(TEXT("Invalid source, section or playback options in: ") + Clip.Arguments);
		}
		if (Layer.Channel != Clip.Channel) return Reject(TEXT("The authored channel differs from the compiled channel."));
		if (Layer.Source.StartsWith(TEXT("AnimSet.")) && (Set.AnimSet.IsNone() ||
			!Layer.Source.StartsWith(TEXT("AnimSet."), ESearchCase::CaseSensitive) || Layer.Source.Mid(8).Contains(TEXT("."))))
		{
			return Reject(TEXT("Expected AnimSet.Slot with one slot name and a set binding."));
		}
		Layer.Slot = Set.Channels.FindRef(Layer.Channel);
		if (Layer.Slot.IsNone()) return Reject(TEXT("No slot is bound to this logical channel."));
		if (const FString* Settings = Set.ChannelSettings.Find(Layer.Channel))
		{
			if (!FReader{*Settings}.Settings(Layer))
			{
				return Reject(TEXT("Malformed or incompatible channel settings: ") + *Settings);
			}
		}

		if (Layer.Sync == EDreamSkillSync::Master)
		{
			if (bHasMaster) return Reject(TEXT("Only one master may drive the action clock."));
			if (Layer.StartMs != 0 || Layer.EndMs != Plan.DurationMs) return Reject(TEXT("The master must cover the entire action."));
			bHasMaster = true;
		}
		for (const auto& Earlier : Plan.Layers)
		{
			if (Conflicts(Earlier, Layer))
			{
				return Reject(FString::Printf(TEXT("Overlaps '%s' on the same channel, slot or group, or an exclusive layer."),
					*Earlier.Channel.ToString()));
			}
		}
		Plan.Layers.Add(MoveTemp(Layer));
	}
	Plan.Layers.StableSort([](const FDreamSkillAnimLayer& A, const FDreamSkillAnimLayer& B)
	{
		return A.StartMs < B.StartMs;
	});
	Out = MoveTemp(Plan);
	return true;
}
