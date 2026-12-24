// Copyright DreamMoon. All Rights Reserved.

#include "DreamCourt.h"
#include "DreamSkillComponent.h"
#include "DreamSkillPresentationComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

void ADreamCourtHUD::DrawHUD()
{
	Super::DrawHUD();
	auto* A = GetWorld()->GetAuthGameMode<ADreamCourtMode>();
	if (!Canvas || !A) { return; }
	const float W = Canvas->SizeX, H = Canvas->SizeY;
	const float S = FMath::Min(W/1440.f,H/810.f);
	const FLinearColor Pale(.9f,.94f,.99f), Ink(.006f,.011f,.022f,.82f), Aqua(.18f,.95f,.98f),
		Gold(1,.68f,.25f), Red(1,.22f,.12f), Muted(.58f,.71f,.8f);
	auto Text = [&](FString Value, float X, float Y, FLinearColor Color, float Size=1.f, bool Center=false)
	{
		auto* Font = GEngine->GetMediumFont();
		float Width=0,Height=0;
		GetTextSize(Value,Width,Height,Font,S*Size);
		DrawText(Value,Color,X-(Center?Width*.5f:0),Y,Font,S*Size);
	};
	auto Bar = [&](float X,float Y,float Width,float Height,float Fill,FLinearColor Tint)
	{
		DrawRect(Ink,X,Y,Width,Height);
		DrawRect(Tint,X,Y,Width*FMath::Clamp(Fill,0.f,1.f),Height);
	};
	if (!A->bReady) { Text(TEXT("Missing Glass Court assets. Check the project log."),W*.5f,H*.5f,Red,1.5f,true); return; }
	auto& Hero = *A->Hero;
	auto& Boss = *A->Boss;
	if (Hero.Show->IsViewing(A->PC) && (Hero.Move=="Ultimate" || Hero.Move=="Execute") && !Hero.bSkip) { return; }
#if WITH_EDITOR
	if (A->PreviewSet)
	{
		const auto Space = Hero.Show->SpaceStatus(A->PC);
		const bool bPending = A->PreviewDelay >= 0;
		const TCHAR* Result = bPending ? TEXT("PREPARING") : Hero.bSkip ? TEXT("SKIPPED") :
			Space.bFallback ? TEXT("BATTLEFIELD FALLBACK") : Space.Shows > 0 ? TEXT("REALM") : TEXT("NO REALM FRAME");
		DrawRect(Ink, 0, H - 68*S, W, 68*S);
		Text(FString::Printf(TEXT("ZENITH   /   %s    %s     ENTER  REPLAY     X  SKIP     ESC  STOP PIE"),
			Hero.bLance ? TEXT("SOL") : TEXT("LYRA"), Result), W*.5f, H - 47*S,
			!bPending && !Space.Shows ? Gold : Aqua, 1.15f, true);
		return;
	}
#endif
	if (Hero.HitFlash>0) { DrawRect(FLinearColor(1,.045f,.01f,Hero.HitFlash*.37f),0,0,W,H); }
	const float X = 46*S, Y = H-127*S;
	Text(TEXT("GLASS  /  COURT"),X,31*S,Aqua,1.25f);
	Text(A->bAI ? TEXT("01    THE INNER RING") : TEXT("00    PRACTICE"), X,57*S,Muted,.93f);
	DrawRect(Ink,W*.5f-274*S,21*S,548*S,67*S);
	Text(Boss.Phase==1?TEXT("THE  REGENT     /     I"):TEXT("THE  REGENT     /     II"),W*.5f,29*S,Pale,1.48f,true);
	Bar(W*.5f-265*S,64*S,530*S,8*S,Boss.State.Health/Boss.MaxHP,Red);
	Bar(W*.5f-265*S,77*S,530*S,4*S,Boss.State.Poise/Boss.State.MaxPoise,Gold);
	if (Boss.State.Broken>0) { Text(TEXT("GUARD BROKEN"), W*.5f,91*S,Gold,1.1f,true); }
	if (A->bLock && Boss.State.Health>0)
	{
		const FVector At = Project(Boss.GetActorLocation()+FVector(0,0,120));
		if (At.Z>0)
		{
			for(int32 I=0;I<4;++I)
			{
				const float T=PI*.5f*I;
				DrawLine(At.X+FMath::Cos(T)*7*S,At.Y+FMath::Sin(T)*7*S,
					At.X-FMath::Sin(T)*7*S,At.Y+FMath::Cos(T)*7*S,Gold,1.7f*S);
			}
			if (Boss.Action && Boss.Local<Boss.Marker("Impact"))
			{
				Bar(At.X-58*S,At.Y-16*S,116*S,6*S,Boss.Local/Boss.Marker("Impact"),Red);
				Text(Boss.Move=="Heavy"?TEXT("QUAKE"):TEXT("CLAW"),At.X,At.Y-43*S,Red,1.08f,true);
			}
		}
	}
	// Project from the live victim, so the impact burst also follows the execution camera.
	auto Burst = [this,S](ADreamCourtFighter& Victim,FLinearColor Tint)
	{
		if (Victim.HitFlash<=0) { return; }
		const FVector P = Project(Victim.GetActorLocation()+FVector(0,0,23));
		if (P.Z<=0) { return; }
		const float Time=1-Victim.HitFlash/.23f;
		Tint.A=1-Time;
		for (int32 I=0; I<18; ++I)
		{
			const float T = I*2.4f;
			const float Radius = S*(12+Time*(60+I*4));
			const float Length = S*(1-Time)*(I%3==0 ? 62 : 24);
			const float XDir=FMath::Cos(T), YDir=FMath::Sin(T);
			DrawLine(P.X+Radius*XDir,P.Y+Radius*YDir,P.X+(Radius+Length)*XDir,P.Y+(Radius+Length)*YDir,Tint,S*(I%4==0?3:1.5f));
		}
	};
	Burst(Boss,Hero.bLance?Gold:Aqua);
	Burst(Hero,Red);
	if (A->Hits>1) { Text(FString::Printf(TEXT("%02d   CHAIN"),A->Hits),X,H*.45f,Gold,2); }
	if (A->CaptionTime>0) { Text(A->Caption,W*.5f,H*.74f,Pale,1.32f,true); }
	if (Boss.ReadyToFinish()) { Text(TEXT("[ C ]   EXECUTE"),W*.5f,H*.65f,Gold,1.5f,true); }
	if (A->Charge>=0) { Bar(W*.5f-86*S,H*.70f,172*S,6*S,A->Charge,Gold); }
	DrawRect(Ink, X-13*S,Y-10*S,344*S,98*S);
	Text(Hero.bLance?TEXT("SOL   /   LANCE"):TEXT("LYRA   /   BLADE"),X,Y,Pale,1.35f);
	Text(FString::Printf(TEXT("%03d HP"),FMath::CeilToInt(Hero.State.Health)),X+244*S,Y+3*S,Pale,1.f);
	Bar(X,Y+32*S,315*S,10*S,Hero.State.Health/Hero.MaxHP,Aqua);
	Bar(X,Y+49*S,315*S,5*S,Hero.Energy*.01f,Gold);
	Text(FString::Printf(TEXT("FOCUS   %03d    /    %s"),int32(Hero.Energy),*Hero.Move.ToString().ToUpper()),X,Y+63*S,Muted,.95f);
	int32 Index=0;
	auto Button = [&](FName Id,const TCHAR* Key,const TCHAR* Title)
	{
		float L = W-(438-100*Index++)*S;
		const float Wait=Hero.Cooldown(Id);
		const bool Ready=Wait<=0 && (Id!="Ultimate" || Hero.Energy>=100);
		const auto C = !Ready?Muted:Id=="Ultimate"?Gold:Aqua;
		DrawRect(Ink,L,Y,91*S,77*S);
		DrawRect(C,L,Y+73*S,91*S,3*S);
		Text(Wait>0?FString::Printf(TEXT("%.1f"),Wait):FString(Key),L+45*S,Y+8*S,C,1.55f,true);
		Text(Title,L+45*S,Y+43*S,Pale,.98f,true);
	};
	Button("Guard",TEXT("F"),TEXT("PARRY"));
	Button("Rush",TEXT("E"),Hero.bLance?TEXT("PIERCE"):TEXT("RUSH"));
	Button("Rise",TEXT("Q"),TEXT("RISE"));
	Button("Ultimate",TEXT("R"),TEXT("ZENITH"));
	if (A->bHints)
	{
		const TCHAR* Rows[]={TEXT("WASD     Move"),TEXT("LMB        Chain / Counter"),TEXT("RMB       Hold / Release"),TEXT("SHIFT     Dodge"),TEXT("SPACE    Jump + LMB"),TEXT("MMB       Lock / Orbit"),TEXT("TAB        Switch weapon"),TEXT("X            Skip cinematic"),TEXT("I             Toggle AI"),TEXT("ENTER    Retry")};
		DrawRect(Ink,W-252*S,92*S,220*S,256*S);
		int32 I=0;
		for (const auto* Row : Rows) { Text(Row,W-237*S,(106+23*I++)*S,Muted,.98f); }
	}
	Text(TEXT("H   /   CONTROLS"),W-186*S,40*S,Pale,1.04f);
	if (Boss.State.Health<=0 || Hero.State.Health<=0)
	{
		DrawRect(Ink,0,H*.38f,W,146*S);
		Text(Boss.State.Health<=0?TEXT("COURT CLEARED"):TEXT("FALLEN"),W*.5f,H*.38f+18*S,Gold,2.5f,true);
		Text(FString::Printf(TEXT("BEST CHAIN   %d       /       ENTER   RETRY"),A->Best),W*.5f,H*.38f+90*S,Pale,1.15f,true);
	}
}
