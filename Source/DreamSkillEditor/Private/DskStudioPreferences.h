// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "Framework/Commands/InputChord.h"

class FConfigFile;

namespace UE::DreamSkill::Editor
{
	enum class EStudioLayout : uint8 { Authoring, Presentation, Script };
	enum class EStudioCommand : uint8 { Open, Save, SaveAll, Validate, Play, Back, Forward, Count };

	struct FStudioPreferences
	{
		FStudioPreferences();
		static const TCHAR* Title(EStudioCommand Command);
		static FInputChord Default(EStudioCommand Command);
		const FInputChord& Chord(EStudioCommand Command) const { return Keys[int32(Command)]; }
		EStudioCommand Find(const FInputChord& Input) const;
		bool Bind(EStudioCommand Command, const FInputChord& Input, FString& Error);
		void ResetKeys();
		void Load(const FConfigFile& Config);
		void Save(FConfigFile& Config) const;

		EStudioLayout Layout = EStudioLayout::Authoring;
		float Speed = 1.f;
		bool bLoop = false;
		bool bSnap = true;
		bool bMagnet = true;

		// Offscreen and automation workspaces keep their native layout snapshots entirely local.
		TMap<FName, FString> SessionLayouts;
	private:
		FInputChord Keys[int32(EStudioCommand::Count)];
	};
}
