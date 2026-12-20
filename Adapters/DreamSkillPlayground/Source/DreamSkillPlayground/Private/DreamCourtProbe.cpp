// Copyright DreamMoon. All Rights Reserved.

#include "DreamCourt.h"
#include "DreamCourtAnim.h"
#include "DreamSkillComponent.h"
#include "DreamSkillPresentationComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "InputCoreTypes.h"
#include "UnrealClient.h"
#include "InputKeyEventArgs.h"

void ADreamCourtMode::Screenshot(const FString& Label)
{
#if !UE_BUILD_SHIPPING
	FString Root;
	if (FParse::Value(FCommandLine::Get(),TEXT("DreamCourtShots="),Root) && !Root.IsEmpty())
	{
		const FString File = Root / (Label+TEXT(".png"));
		if (!FPaths::FileExists(File)) { FScreenshotRequest::RequestScreenshot(File,false,false); }
	}
#endif
}

void ADreamCourtMode::Probe(float Seconds)
{
#if !UE_BUILD_SHIPPING
	BeatTime+=Seconds;
	auto Next = [this]() { BeatTime=0; ++Beat; };
	auto At = [this](float T) { return BeatTime >= T; };
	auto Close = [this]()
	{
		ResetDuel();
		bAI=false;
		Hero->SetActorLocation(FVector(125,0,96));
	};
	auto Press = [this](FKey K) { Key(K,true); };
	auto Fail = [this](const TCHAR* Message)
	{
		UE_LOG(LogTemp,Error,TEXT("DSKCOURT FAIL %s step=%d actor=%s local=%.0f enemy=%s hp=%.1f dist=%.1f"),
			Message, Beat,*Hero->Move.ToString(),Hero->Local,*Boss->Move.ToString(),Boss->State.Health,Hero->GetDistanceTo(Boss));
		bProbe=false;
		FPlatformMisc::RequestExitWithStatus(false,42);
	};
	if (At(8)) { Fail(TEXT("timeout")); return; }
	switch (Beat)
	{
	case 0:
		bAI=false;
		if (At(.6f)) { Screenshot(TEXT("01-Arena")); Axis.Y=1; CheckPosition=Hero->GetActorLocation(); Next(); }
		break;
	case 1:
		if (At(.53f))
		{
			if (Hero->GetActorLocation().X<CheckPosition.X+90) { Fail(TEXT("walk")); return; }
			Axis.Y=0;
			PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::E,IE_Pressed,1.f)); Next();
		}
		break;
	case 2:
		if (At(.84f))
		{
			PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::E,IE_Released,0.f));
			if (!Events.Contains("Input") || !Events.Contains("Rush") || Hero->GetDistanceTo(Boss)>195) { Fail(TEXT("root motion")); return; }
			Close(); Next();
		}
		break;
	case 3:
		if (At(.15f)) { Press(EKeys::LeftMouseButton); Next(); }
		break;
	case 4:
		if (Hero->Move=="Light" && Hero->Local>=168 && !Events.Contains(FName(*(TEXT("Sent")+Hero->Action->Id.ToString()))))
		{
			Record(FName(*(TEXT("Sent")+Hero->Action->Id.ToString())));
			if (Hero->Action->Id!="Cut5") { Press(EKeys::LeftMouseButton); }
			if (Hero->Action->Id=="Cut3") { Screenshot(TEXT("02-Chain")); }
		}
		if (At(2.8f) && Hero->Move.IsNone())
		{
			if (!Events.Contains("Cut5") || Hits<5) { Fail(TEXT("buffered chain")); return; }
			Close(); Press(EKeys::RightMouseButton); Next();
		}
		break;
	case 5:
		if (At(.95f)) { Key(EKeys::RightMouseButton,false); Next(); }
		break;
	case 6:
		if (At(1.1f))
		{
			if (Boss->State.Health>560) { Fail(TEXT("charge")); return; }
			Close(); Press(EKeys::SpaceBar); Next();
		}
		break;
	case 7:
		if (At(.25f)) { Press(EKeys::LeftMouseButton); Next(); }
		break;
	case 8:
		if (At(.78f))
		{
			if (!Events.Contains("Air") || Boss->State.Health>=640) { Fail(TEXT("plunge")); return; }
			Close(); bAI=true; Think=0; Next();
		}
		break;
	case 9:
		if (Boss->Local>535) { Press(EKeys::F); Next(); }
		break;
	case 10:
		if (Events.Contains("Parry")) { Press(EKeys::LeftMouseButton); Next(); }
		break;
	case 11:
		if (At(.95f))
		{
			if (Boss->State.Health>=640 || Hero->State.Health<Hero->MaxHP) { Fail(TEXT("riposte")); return; }
			Close(); bAI=true; Think=0; Next();
		}
		break;
	case 12:
		if (Boss->Local>606) { Press(EKeys::LeftShift); Next(); }
		break;
	case 13:
		if (At(.66f))
		{
			if (!Events.Contains("Perfect") || Hero->State.Health<Hero->MaxHP) { Fail(TEXT("dodge")); return; }
			Close(); Press(EKeys::Tab); Next();
		}
		break;
	case 14:
		if (At(.31f))
		{
			const auto* Graph = Cast<UDreamCourtAnim>(Hero->GetMesh()->GetAnimInstance());
			if (!Hero->bLance || !Graph || Graph->GripAlpha<=0) { Fail(TEXT("grip")); return; }
			Screenshot(TEXT("03-Lance")); Press(EKeys::Q); Next();
		}
		break;
	case 15:
		if (Boss->GetActorLocation().Z>171 && !Events.Contains("Apex")) { Record("Apex"); Screenshot(TEXT("04-Rise")); }
		Axis.Y = At(.95f) && Hero->GetDistanceTo(Boss)>155 ? 1 : 0;
		if (At(1.61f))
		{
			Axis.Y=0;
			if (!Events.Contains("Apex") || !Boss->ReadyToFinish()) { Fail(TEXT("launch")); return; }
			Press(EKeys::C); Next();
		}
		break;
	case 16:
		if (Hero->Move=="Execute" && Hero->Local>540 && !Events.Contains("PairView")) { Record("PairView"); Screenshot(TEXT("05-Execution")); }
		if (At(1.94f))
		{
			if (Boss->bCaught || Events.FindRef("ExecutionHit")!=1) { Fail(TEXT("release")); return; }
			Close(); Press(EKeys::R); Next();
		}
		break;
	case 17:
		if (Hero->Local>1050 && !Events.Contains("Picture")) { Record("Picture"); Screenshot(TEXT("06-Prism")); }
		if (At(3.7f))
		{
			if (Hero->Energy!=0 || Events.FindRef("NovaHit")!=1 || Hero->Show->IsViewing(PC) ||
				!Events.Contains("Prism")) { Fail(TEXT("stage")); return; }
			Close(); Press(EKeys::R); Next();
		}
		break;
	case 18:
		if (Hero->Local>1100) { Press(EKeys::X); Next(); }
		break;
	case 19:
		if (At(2.7f))
		{
			if (Hero->Energy!=0 || Events.FindRef("NovaHit")!=2 || !Events.Contains("Skip") || Hero->Show->IsViewing(PC)) { Fail(TEXT("skip")); return; }
			Close(); Boss->State.Health=145; bAI=true; Think=.1f; Turn=1; Next();
		}
		break;
	case 20:
		if (At(1.66f))
		{
			if (Boss->Phase!=2 || !Events.Contains("Quake") || Hero->State.Health>=Hero->MaxHP) { Fail(TEXT("phase change")); return; }
			bAI=false; Press(EKeys::C); Next();
		}
		break;
	case 21:
		if (At(2.f))
		{
			if (Boss->State.Health>0 || Boss->bCaught) { Fail(TEXT("finisher")); return; }
			Screenshot(TEXT("07-Clear")); Next();
		}
		break;
	case 22:
		if (At(.36f)) { Close(); Hero->State.Health=5; bAI=true; Think=0; Next(); }
		break;
	case 23:
		if (At(1.56f))
		{
			if (Hero->State.Health>0) { Fail(TEXT("death")); return; }
			Press(EKeys::Enter); Next();
		}
		break;
	case 24:
		if (At(.35f))
		{
			if (Hero->State.Health!=145 || Boss->State.Health!=640 || Hero->Skills->IsActiveSkill() || Hero->bCaught ||
				!Events.Contains("Released") || !Events.Contains("Montage")) { Fail(TEXT("reset")); return; }
			UE_LOG(LogTemp,Display,TEXT("DSKCOURT PASS cooked=%d frames=%d contacts=%d executions=%d nova=%d prismFrames=%d"),
				int32(FPlatformProperties::RequiresCookedData()),Frame,Events.FindRef("Hit"),Events.FindRef("ExecutionHit"),Events.FindRef("NovaHit"),Events.FindRef("Prism"));
			bProbe=false;
			FPlatformMisc::RequestExitWithStatus(false,0);
		}
		break;
	}
#endif
}
