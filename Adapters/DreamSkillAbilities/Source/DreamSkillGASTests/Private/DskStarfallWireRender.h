// Copyright DreamMoon. All Rights Reserved.

#pragma once

#if DSK_WITH_REALM && DSK_WITH_STAGE
#include "DskSpaceRenderProbeScene.h"
#include "DreamSkillExecution.h"

class UDreamRealmSubsystem;
class UDreamRealmActorsSubsystem;
class UDreamRealmViewSubsystem;
class UDreamSkillPresentationComponent;
class UTextureRenderTarget2D;
class APawn;
class APlayerController;
class ULocalPlayer;
class UGameInstance;

/** One local observer. The only inputs from the server are the approved cast identity and sample times. */
struct FDskStarfallWireRender : TSharedFromThis<FDskStarfallWireRender>
{
	FDskStarfallWireRender();
	~FDskStarfallWireRender();
	bool Warm(APlayerController& PC, UDreamSkillPresentationComponent& Show, FString& Error);
	bool Ready(FString& Error);
	bool Inspect(const FDreamSkillActionHandle& Handle, int32 Ms, bool bSkipped, FString& Error);
	bool CanAdvance(FString& Error);
	void Close();

	UE::DreamSkill::Tests::RealmProbe::FScenery Scenery;
	TWeakObjectPtr<AActor> Base, Original, Arena, Proxy, Hero;
	TWeakObjectPtr<APlayerController> Viewer;
	TWeakObjectPtr<APawn> Pawn;
	TWeakObjectPtr<UGameInstance> Game;
	TWeakObjectPtr<ULocalPlayer> Player;
	TWeakObjectPtr<UWorld> Main;
	TWeakObjectPtr<UDreamSkillPresentationComponent> Playback;
	TWeakObjectPtr<UDreamRealmSubsystem> Realms;
	TWeakObjectPtr<UDreamRealmActorsSubsystem> Actors;
	TWeakObjectPtr<UDreamRealmViewSubsystem> Views;

private:
	bool Accept(UTextureRenderTarget2D& Texture, AActor& Actor);
	void Captured(int32 Width, int32 Height, const TArray<FColor>& Pixels);
	bool HostIntact() const;
	FDelegateHandle Listener;
	FString Folder, Failure;
	FGuid Execution;
	double Deadline = 0.;
	int32 Checks = 0, Shots = 0, CaptureAt = INDEX_NONE, Wait = 0;
	bool bAccepted = false, bCapturePending = false, bExpectRealm = false;
};
#endif
