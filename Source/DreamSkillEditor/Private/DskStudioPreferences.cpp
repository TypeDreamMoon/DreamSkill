// Copyright DreamMoon. All Rights Reserved.

#include "DskStudioPreferences.h"
#include "InputCoreTypes.h"
#include "Misc/ConfigCacheIni.h"

namespace UE::DreamSkill::Editor
{
	namespace StudioKeys
	{
		constexpr const TCHAR* Section = TEXT("DreamSkill.Workspace");
		struct FBinding
		{
			const TCHAR* Name;
			const TCHAR* Title;
			FInputChord Chord;
		};

		const FBinding& Spec(EStudioCommand Command)
		{
			static const FBinding Bindings[] = {
				{ TEXT("Open"), TEXT("打开技能集"), FInputChord(EModifierKey::Control, EKeys::O) },
				{ TEXT("Save"), TEXT("保存当前文件"), FInputChord(EModifierKey::Control, EKeys::S) },
				{ TEXT("SaveAll"), TEXT("全部保存"), FInputChord(EKeys::S, true, true, false, false) },
				{ TEXT("Validate"), TEXT("校验技能集"), FInputChord(EModifierKey::Control, EKeys::Enter) },
				{ TEXT("Play"), TEXT("播放或暂停"), EKeys::SpaceBar },
				{ TEXT("Back"), TEXT("上一帧"), EKeys::Left },
				{ TEXT("Forward"), TEXT("下一帧"), EKeys::Right }
			};
			static_assert(UE_ARRAY_COUNT(Bindings) == int32(EStudioCommand::Count));
			return Bindings[int32(Command)];
		}

		bool Allowed(EStudioCommand Command, const FInputChord& Input)
		{
			const FKey Key = Input.Key;
			if (!Input.IsValidChord() || Input.bAlt || Input.bCmd) { return false; }
			if (Input.bCtrl && (Key == EKeys::A || Key == EKeys::C || Key == EKeys::V || Key == EKeys::X ||
				Key == EKeys::Z || Key == EKeys::Y || Key == EKeys::D || Key == EKeys::F || Key == EKeys::W)) { return false; }
			const FString Name = Key.ToString();
			const bool Letter = Name.Len() == 1 && Name[0] >= 'A' && Name[0] <= 'Z';
			if (Input.bCtrl) { return Letter || Key == EKeys::Enter; }
			return Command >= EStudioCommand::Play && !Input.bShift &&
				(Letter || Key == EKeys::SpaceBar || Key == EKeys::Left || Key == EKeys::Right);
		}
	}

	FStudioPreferences::FStudioPreferences() { ResetKeys(); }

	const TCHAR* FStudioPreferences::Title(EStudioCommand Command) { return StudioKeys::Spec(Command).Title; }

	FInputChord FStudioPreferences::Default(EStudioCommand Command) { return StudioKeys::Spec(Command).Chord; }

	void FStudioPreferences::ResetKeys()
	{
		for (int32 I = 0; I < int32(EStudioCommand::Count); ++I) { Keys[I] = Default(EStudioCommand(I)); }
	}

	EStudioCommand FStudioPreferences::Find(const FInputChord& Input) const
	{
		for (int32 I = 0; I < int32(EStudioCommand::Count); ++I)
		{
			if (Keys[I] == Input) { return EStudioCommand(I); }
		}
		return EStudioCommand::Count;
	}

	bool FStudioPreferences::Bind(EStudioCommand Command, const FInputChord& Input, FString& Error)
	{
		if (Command >= EStudioCommand::Count || !StudioKeys::Allowed(Command, Input))
		{
			Error = TEXT("该组合为保留键或不支持，原快捷键已保留。");
			return false;
		}
		const EStudioCommand Existing = Find(Input);
		if (Existing != EStudioCommand::Count && Existing != Command)
		{
			Error = FString::Printf(TEXT("与「%s」冲突，原快捷键已保留。"), Title(Existing));
			return false;
		}
		Keys[int32(Command)] = Input;
		Error.Reset();
		return true;
	}

	void FStudioPreferences::Save(FConfigFile& Config) const
	{
		using namespace StudioKeys;
		Config.SetString(Section, TEXT("Layout"), Layout == EStudioLayout::Presentation ? TEXT("Presentation") :
			Layout == EStudioLayout::Script ? TEXT("Script") : TEXT("Authoring"));
		Config.SetFloat(Section, TEXT("Speed"), Speed);
		Config.SetBool(Section, TEXT("Loop"), bLoop);
		Config.SetBool(Section, TEXT("FrameSnap"), bSnap);
		Config.SetBool(Section, TEXT("Magnet"), bMagnet);
		for (int32 I = 0; I < int32(EStudioCommand::Count); ++I)
		{
			FString Value = Keys[I].bCtrl ? TEXT("Ctrl+") : TEXT("");
			if (Keys[I].bShift) { Value += TEXT("Shift+"); }
			Config.SetString(Section, Spec(EStudioCommand(I)).Name, *(Value + Keys[I].Key.ToString()));
		}
	}

	void FStudioPreferences::Load(const FConfigFile& Config)
	{
		using namespace StudioKeys;
		*this = FStudioPreferences();
		FString Mode;
		Config.GetString(Section, TEXT("Layout"), Mode);
		if (Mode == TEXT("Presentation")) { Layout = EStudioLayout::Presentation; }
		if (Mode == TEXT("Script")) { Layout = EStudioLayout::Script; }
		Config.GetFloat(Section, TEXT("Speed"), Speed);
		if (Speed != .25f && Speed != .5f && Speed != 1.f && Speed != 2.f) { Speed = 1.f; }
		Config.GetBool(Section, TEXT("Loop"), bLoop);
		Config.GetBool(Section, TEXT("FrameSnap"), bSnap);
		Config.GetBool(Section, TEXT("Magnet"), bMagnet);

		// Check the complete map so a valid key swap survives a round trip.
		for (int32 I = 0; I < int32(EStudioCommand::Count); ++I)
		{
			FString Value;
			if (Config.GetString(Section, Spec(EStudioCommand(I)).Name, Value))
			{
				const bool Ctrl = Value.RemoveFromStart(TEXT("Ctrl+"));
				const bool Shift = Value.RemoveFromStart(TEXT("Shift+"));
				if (Value.Len() > 16) { ResetKeys(); return; }
				Keys[I] = FInputChord(FKey(FName(*Value, FNAME_Find)), Shift, Ctrl, false, false);
			}
			if (!Allowed(EStudioCommand(I), Keys[I]) || Find(Keys[I]) != EStudioCommand(I)) { ResetKeys(); return; }
		}
	}
}
