// Copyright DreamMoon. All Rights Reserved.

#include "DreamCourt.h"
#include "DreamSkillComponent.h"
#include "DreamSkillDefinition.h"
#include "CourtAfterlight.h"
#include "CourtGPUProbe.h"
#include "DreamSkillPresentationComponent.h"
#include "DynamicRHI.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "InputCoreTypes.h"

void ADreamCourtMode::StartPlay()
{
	Super::StartPlay();
#if !UE_BUILD_SHIPPING
	bProbe = FParse::Param(FCommandLine::Get(),TEXT("DreamCourtProbe"));
	bCinema = bProbe && FParse::Param(FCommandLine::Get(),TEXT("DreamCourtCinema"));
#endif
	bool bStartWithLance = false;
#if WITH_EDITOR
	TakeScenePreview();
	if (PreviewSet)
	{
		bStartWithLance = PreviewSet->SetId == TEXT("CourtLance");
		bAI = bHints = false;
		PreviewDelay = .7f;
		UE_LOG(LogTemp, Display, TEXT("DSKPREVIEW draft=%s fingerprint=%s"), *PreviewSet->SetId.ToString(), *PreviewSet->Fingerprint);
	}
#endif
	PC = GetWorld()->GetFirstPlayerController();
	Hero = PC ? Cast<ADreamCourtFighter>(PC->GetPawn()) : nullptr;
	Boss = GetWorld()->SpawnActor<ADreamCourtFighter>(FVector(275,0,100),FRotator(0,180,0));
	if (Hero && Boss && PC)
	{
		Hero->Partner = Boss;
		Boss->Partner = Hero;
		PC->SetInputMode(FInputModeGameOnly());
		PC->bShowMouseCursor = false;
		bReady = Hero->EquipCourt(*this,false,bStartWithLance) && Boss->EquipCourt(*this,true,false);
	}
	if (!bReady)
	{
		UE_LOG(LogTemp,Error,TEXT("DSKCOURT unavailable pc=%d hero=%d boss=%d"),int32(PC!=nullptr),int32(Hero!=nullptr),int32(Boss!=nullptr));
		if (bProbe) { FPlatformMisc::RequestExitWithStatus(false, 41); }
		return;
	}
	ResetDuel();
	UE_LOG(LogTemp,Display,TEXT("DSKCOURT ready cooked=%d probe=%d"),int32(FPlatformProperties::RequiresCookedData()),int32(bProbe));
}

void ADreamCourtMode::ResetDuel()
{
	Hero->ResetRound(FVector(-320,0,96));
	Boss->ResetRound(FVector(275,0,96));
	Turn = Hits = 0;
	Chain = Shake = Respawn = Yaw = 0;
	Pitch = 14;
	Charge = -1;
	Think = 1.65f;
	Axis = FVector2D::ZeroVector;
	Signal(TEXT("GLASS COURT"));
}

void ADreamCourtMode::Signal(const FString& Text, float Strength)
{
	Caption = Text;
	CaptionTime = 1.1f;
	Shake = FMath::Max(Shake, Strength);
	if (Strength>0 && PC && !bProbe) { PC->PlayDynamicForceFeedback(Strength*.6f,.09f,true,true,true,true); }
}

void ADreamCourtMode::Record(FName Event)
{
	int32& Count = Events.FindOrAdd(Event);
	++Count;
	if (bProbe && (Count==1 || Event=="NovaHit"))
	{
		UE_LOG(LogTemp,Display,TEXT("DSKCOURT event=%s count=%d frame=%d hp=%.1f enemy=%.1f"), *Event.ToString(), Count, Frame, Hero->State.Health,Boss->State.Health);
	}
}

void ADreamCourtMode::Key(FKey Button, bool Down)
{
	if (!bReady) { return; }
	if (Button == EKeys::Enter && Down) { ResetDuel(); return; }
	if (Button == EKeys::H && Down) { bHints=!bHints; return; }
	if (Button == EKeys::I && Down) { bAI=!bAI; Signal(bAI?TEXT("Regent awake"):TEXT("Practice   /   AI paused")); return; }
	if (Down && (Button==EKeys::X || Button==EKeys::Gamepad_FaceButton_Top)) { Hero->SkipPerformance(); return; }
	if (Hero->State.Health<=0 || Boss->State.Health<=0) { return; }
	if (Button == EKeys::RightMouseButton || Button==EKeys::Gamepad_LeftTrigger)
	{
		if (Down && Hero->Move.IsNone() && Hero->State.Stun<=0) { Charge=0; }
		else if (!Down && Charge>=0)
		{
			Hero->PowerScale = .65f + FMath::Min(Charge,1.f)*.85f;
			Charge=-1;
			Hero->TryInput("Heavy");
		}
		return;
	}
	if (!Down) { return; }
	if (Button==EKeys::Tab || Button==EKeys::Gamepad_DPad_Left)
	{
		if (!Hero->Move.IsNone() || Hero->State.Stun>0 || Hero->State.Freeze>0 || Hero->GetCharacterMovement()->IsFalling()) { return; }
		if (!Hero->EquipCourt(*this,false,!Hero->bLance))
		{
			bReady=false;
			UE_LOG(LogTemp,Error,TEXT("DSKCOURT loadout unavailable"));
			return;
		}
		Hero->Buffer.Clear();
		Charge=-1;
		Record("Switch");
		Signal(Hero->bLance?TEXT("SOL   /   LANCE"):TEXT("LYRA   /   BLADE"));
		return;
	}
	if (Button==EKeys::MiddleMouseButton || Button==EKeys::Gamepad_RightThumbstick) { bLock=!bLock; return; }
	if (Button==EKeys::SpaceBar || Button==EKeys::Gamepad_FaceButton_Bottom)
	{
		if (Hero->Move.IsNone() && Hero->State.Stun<=0 && Hero->CanJump()) { Hero->Jump(); Record("Jump"); }
		return;
	}
	FName Intent;
	if (Button==EKeys::LeftMouseButton || Button==EKeys::Gamepad_FaceButton_Left) { Intent="Light"; }
	if (Button==EKeys::LeftShift || Button==EKeys::Gamepad_FaceButton_Right) { Intent="Dodge"; }
	if (Button==EKeys::F || Button==EKeys::Gamepad_LeftShoulder) { Intent="Guard"; }
	if (Button==EKeys::E || Button==EKeys::Gamepad_RightShoulder) { Intent="Rush"; }
	if (Button==EKeys::Q || Button==EKeys::Gamepad_RightTrigger) { Intent="Rise"; }
	if (Button==EKeys::C || Button==EKeys::Gamepad_DPad_Down) { Intent="Execute"; }
	if (Button==EKeys::R || Button==EKeys::Gamepad_DPad_Up) { Intent="Ultimate"; }
	if (!Intent.IsNone()) { Charge = -1; Hero->TryInput(Intent); }
}

void ADreamCourtController::PostProcessInput(const float DeltaTime, const bool bGamePaused)
{
	Super::PostProcessInput(DeltaTime,bGamePaused);
	auto* Arena = GetWorld()->GetAuthGameMode<ADreamCourtMode>();
	if (!Arena || !Arena->bReady || bGamePaused) { return; }
#if WITH_EDITOR
	if (Arena->PreviewSet)
	{
		if (WasInputKeyJustPressed(EKeys::Enter))
		{
			Arena->ResetDuel();
			Arena->PreviewDelay = .35f;
		}
		if (WasInputKeyJustPressed(EKeys::X)) { Arena->Hero->SkipPerformance(); }
		return;
	}
#endif
#if !UE_BUILD_SHIPPING
	if (Arena->bProbe)
	{
		// Feed the opening rush through the player controller, ignoring outside input during a probe.
		if (WasInputKeyJustPressed(EKeys::E)) { Arena->Record("Input"); Arena->Key(EKeys::E,true); }
		return;
	}
#endif
	Arena->Axis = FVector2D(int32(IsInputKeyDown(EKeys::D))-int32(IsInputKeyDown(EKeys::A))+GetInputAnalogKeyState(EKeys::Gamepad_LeftX),
		int32(IsInputKeyDown(EKeys::W))-int32(IsInputKeyDown(EKeys::S))+GetInputAnalogKeyState(EKeys::Gamepad_LeftY)).GetClampedToMaxSize(1);
	if (!Arena->bLock)
	{
		float DX=0,DY=0;
		GetInputMouseDelta(DX,DY);
		Arena->Yaw += DX*.23f+GetInputAnalogKeyState(EKeys::Gamepad_RightX)*160*DeltaTime;
		Arena->Pitch = FMath::Clamp(Arena->Pitch+DY*.18f-GetInputAnalogKeyState(EKeys::Gamepad_RightY)*90*DeltaTime,3.f,43.f);
	}
	for (const auto& Button : {EKeys::Enter,EKeys::H,EKeys::I,EKeys::Tab,EKeys::MiddleMouseButton,EKeys::SpaceBar,EKeys::LeftShift,
		EKeys::F,EKeys::E,EKeys::Q,EKeys::C,EKeys::R,EKeys::X,EKeys::LeftMouseButton,EKeys::RightMouseButton,
		EKeys::Gamepad_LeftTrigger,EKeys::Gamepad_FaceButton_Top,EKeys::Gamepad_RightThumbstick,EKeys::Gamepad_FaceButton_Bottom,
		EKeys::Gamepad_FaceButton_Left,EKeys::Gamepad_FaceButton_Right,EKeys::Gamepad_LeftShoulder,EKeys::Gamepad_RightShoulder,
		EKeys::Gamepad_RightTrigger,EKeys::Gamepad_DPad_Down,EKeys::Gamepad_DPad_Up,EKeys::Gamepad_DPad_Left})
	{
		if (WasInputKeyJustPressed(Button)) { Arena->Key(Button,true); }
		if (WasInputKeyJustReleased(Button)) { Arena->Key(Button,false); }
	}
}

void ADreamCourtMode::Controls(float Seconds)
{
	if (bLock) { Yaw = (Boss->GetActorLocation()-Hero->GetActorLocation()).Rotation().Yaw; }
	if (Hero->State.Stun>0) { Charge=-1; }
	if (Charge>=0) { Charge=FMath::Min(1.f,Charge+Seconds); }
	if (Hero->State.Freeze>0 || Hero->State.Stun>0) { return; }
	if (!Hero->Move.IsNone())
	{
		// Short lock-on assist uses swept character movement. No teleport through scenery.
		if (bLock && Hero->Move=="Light" && Hero->Local<Hero->Marker("Impact") &&
			Hero->GetCharacterMovement()->IsMovingOnGround())
		{
			const float Gap=Hero->GetDistanceTo(Boss);
			if (Gap>163 && Gap<290) { Hero->AddMovementInput(Hero->GetActorForwardVector(),.68f); }
		}
		return;
	}
	const FVector Dir = FRotator(0,Yaw,0).RotateVector(FVector(Axis.Y,Axis.X,0));
	if (bLock) { Hero->Face(Boss); }
	else if (!Dir.IsNearlyZero()) { Hero->SetActorRotation(Dir.Rotation()); }
	Hero->AddMovementInput(Dir, Charge>=0?.26f:1.f);
}

void ADreamCourtMode::Spar(float Seconds)
{
	if (!bAI || !Boss->Move.IsNone() || Boss->bCaught || Boss->State.Stun>0 || Boss->State.Broken>0 ||
		Boss->State.Freeze>0 || Hero->Move=="Ultimate") { return; }
	Think -= Seconds;
	Boss->Face(Hero);
	const bool Heavy = Turn%3==2 || (Boss->Phase==2 && Turn%2==1);
	if (Boss->GetDistanceTo(Hero)>(Heavy?278.f:158.f))
	{
		Boss->AddMovementInput(Boss->GetActorForwardVector(),1,true);
		return;
	}
	if (Think<=0 && Boss->StartMove(Heavy?"Heavy":"Light"))
	{
		++Turn;
		Think = Boss->Phase==2 ? .3f : .9f;
		Record(Heavy?"Quake":"Claw");
	}
}

void ADreamCourtMode::Tick(float Delta)
{
	Super::Tick(Delta);
	if (!bReady || !IsValid(Hero) || !IsValid(Boss)) { return; }
#if !UE_BUILD_SHIPPING
	if (!Frame && bCinema && !FCourtGPUProbe::FieldReady(*this)) { return; }
#endif
	++Frame;
	if (bAdaptiveStage && StageBudget)
	{
		// Delta may be fixed, paused or dilated. Observe elapsed host time and the latest
		// available full-frame GPU time, never attributing the entire frame to the realm.
		const double Now = FPlatformTime::Seconds();
		if (BudgetLastFrame > 0.)
		{
			const double GPU = GDynamicRHI ? FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()) : 0.;
			StageBudget->Observe(GFrameCounter, (Now - BudgetLastFrame) * 1000., GPU);
		}
		BudgetLastFrame = Now;
	}
	Shake = FMath::Max(0.f, Shake-Delta*4.8f);
	CaptionTime = FMath::Max(0.f,CaptionTime-Delta);
	Chain = FMath::Max(0.f,Chain-Delta);
	if (Chain<=0) { Hits=0; }
#if WITH_EDITOR
	if (PreviewSet && PreviewDelay >= 0)
	{
		const float PreviousDelay = PreviewDelay;
		PreviewDelay -= Delta;
		if (PreviousDelay > .25f && PreviewDelay <= .25f && PreviewDelay > 0) { Hero->PlanPrism(); }
		if (PreviewDelay <= 0)
		{
			PreviewDelay = -1.f;
			if (!Hero->StartMove(TEXT("Ultimate")))
			{
				UE_LOG(LogTemp, Warning, TEXT("DSKPREVIEW Zenith rejected. Check requirements and the draft."));
			}
		}
	}
#endif
	if (bProbe)
	{
		if (bCinema) { ReviewCinema(Delta); } else { Probe(Delta); }
#if !UE_BUILD_SHIPPING
		const int32 Stride = bCinema ? 2 : 3;
		if (Frame%Stride==0 && FParse::Param(FCommandLine::Get(),TEXT("DreamCourtReel")))
		{
			Screenshot(FString::Printf(TEXT("Frame%04d"),Frame/Stride));
		}
#endif
	}
	const bool Over = Hero->State.Health<=0 || Boss->State.Health<=0;
	if (!Over) { Controls(Delta); Spar(Delta); }
	else if (Hero->State.Health<=0 && !bProbe && (Respawn+=Delta)>3) { ResetDuel(); }
	Hero->Step(Delta);
	Boss->Step(Delta);
	UE::GlassCourt::SampleAfterlight(*Hero,*Hero,int32(Hero->Local),false);
}
