// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillSandboxTypes.h"

namespace UE::DreamSkill::Sandbox
{
	/** One transient training session. Call Tick once per host frame, including while paused.
	 * Input is applied at the next 16 ms boundary. Seek rebuilds the world from recorded commands.
	 * The caller owns neither World() nor Output(). Do not keep them across resets.
	 */
	class DREAMSKILLSANDBOX_API FSession
	{
	public:
		explicit FSession(UGameInstance* Host = nullptr);
		~FSession();
		FSession(const FSession&) = delete;
		FSession& operator=(const FSession&) = delete;

		bool Start(const FConfig& Config, UDreamSkillSet* Draft = nullptr);
		void Stop();
		void Tick(double DeltaSeconds);
		void Input(const FInput& Command);
		void Pause(bool bPause);
		void SingleStep();
		void Reset();
		void Replay();
		void Seek(int32 Ms);
		bool SaveTrace(FString& Filename) const;

		const FState& State() const;
		const TArray<FEvent>& Events() const;
		UTextureRenderTarget2D* Output() const;
		UWorld* World() const;

	private:
		struct FImpl;
		TSharedPtr<FImpl> Impl;
	};
}
