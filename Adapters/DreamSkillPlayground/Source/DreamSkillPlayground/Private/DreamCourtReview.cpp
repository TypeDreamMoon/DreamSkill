// Copyright DreamMoon. All Rights Reserved.

#include "DreamCourt.h"
#include "CourtGPUProbe.h"
#include "DreamSkillComponent.h"
#include "DreamSkillPresentationComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "InputCoreTypes.h"

void ADreamCourtMode::ReviewCinema(float Seconds)
{
#if !UE_BUILD_SHIPPING
	BeatTime += Seconds;
	auto Next = [this]() { ++Beat; BeatTime = 0; };
	auto Fail = [this](const TCHAR* Why)
	{
		UE_LOG(LogTemp,Error,TEXT("DSKCOURT FAIL cinematic %s beat=%d actor=%s time=%.1f enemyHp=%.1f"),
			Why,Beat,*Hero->Move.ToString(),Hero->Local,Boss->State.Health);
		FCourtGPUProbe::Finish(*this, Why);
		bProbe=false;
		FPlatformMisc::RequestExitWithStatus(false,43);
	};
	const bool Lance = Hero->bLance;
	const FString Prefix = Lance ? TEXT("Sol") : TEXT("Lyra");
	const auto Space = Hero->Show->SpaceStatus(PC);
	if (!FCourtGPUProbe::Tick(*this, Space)) { return; }
	const auto Restored = [&]()
	{
		return !Hero->Show->IsViewing(PC) && !PC->IsMoveInputIgnored() && !PC->IsLookInputIgnored() &&
			PC->GetViewTarget()==Hero && !Boss->bCaught && !Hero->bScoring &&
			!Space.bShown && !Space.Bytes && PC->GetHUD() && PC->GetHUD()->bShowHUD;
	};
	auto Shot = [&](int32 At, const TCHAR* Name) -> bool
	{
		const FString KeyName=Prefix+Name;
		if (Hero->Local<At || Events.Contains(FName(*KeyName))) { return false; }
		Record(FName(*KeyName));
		Screenshot(KeyName);
		return true;
	};
	if (BeatTime>6) { Fail(TEXT("timeout")); return; }
	if (Hero->Move=="Ultimate" && Beat<8)
	{
		if (Hero->bSkip || (Space.bFallback && (!GPUProbe || !GPUProbe->ExpectedFallback(Space))))
		{
			UE_LOG(LogTemp, Error, TEXT("DSKCOURT missed captures=%d rejected=%d ready=%d timeout=%d reserved=%lld"),
				Space.Captures, Space.Rejected, int32(Space.bReady), int32(Space.bTimedOut), Space.ReservedBytes);
			Fail(TEXT("unplanned fallback"));
			return;
		}
		Shot(290,TEXT("Draw"));
		Shot(766,TEXT("Rise"));
		Shot(1080,TEXT("Eclipse"));
		Shot(1580,TEXT("Visor"));
		Shot(1950,TEXT("Focus"));
		Shot(2210,TEXT("Lift"));
		Shot(2460,TEXT("Arc"));
		Shot(2710,TEXT("Burst"));
	}
	if (Hero->Move=="Execute" && Beat<8)
	{
		Shot(290,TEXT("Approach"));
		if (Shot(650,TEXT("Clash")))
		{
			const auto A = Hero->GetMesh()->GetSocketLocation("hand_r");
			const auto B = Boss->GetMesh()->GetSocketLocation("hand_r");
			const auto Tip = A+Hero->Weapon->GetUpVector()*(Lance?154.:105.);
			const auto End = B+Boss->Weapon->GetUpVector()*105.;
			FVector CA,CB;
			FMath::SegmentDistToSegmentSafe(A,Tip,B,End,CA,CB);
			const float Gap=FVector::Dist(CA,CB);
			UE_LOG(LogTemp,Display,TEXT("DSKCOURT clash=%s gapCm=%.3f spacing=%.2f view=%d caught=%d"),
				*Prefix, Gap, Hero->GetDistanceTo(Boss),int32(Hero->Show->IsViewing(PC)),int32(Boss->bCaught));
			if (!FMath::IsFinite(Gap) || Gap>3 || !Boss->bCaught || !Hero->Show->IsViewing(PC) || !FMath::IsNearlyEqual(Hero->GetDistanceTo(Boss),122.f,2.f))
			{ Fail(TEXT("blade contact")); return; }
		}
		if (Shot(895,TEXT("Verdict")))
		{
			const FVector Hand = Hero->GetMesh()->GetSocketLocation("hand_r");
			const FVector Chest = Boss->GetMesh()->GetSocketLocation("spine_05");
			const double Dist=FMath::PointDistToSegment(Chest,Hand,Hand+Hero->Weapon->GetUpVector()*(Lance?154.:105.));
			const FVector Origin = Hero->GetActorLocation()-FVector(0,0,92);
			const FTransform Basis(Hero->GetActorQuat(),Origin);
			UE_LOG(LogTemp,Display,TEXT("DSKCOURT impact=%s chestCm=%.2f chest=%s hand=%s axis=%s"),*Prefix,Dist,
				*Basis.InverseTransformPosition(Chest).ToString(), *Basis.InverseTransformPosition(Hand).ToString(),
				*Basis.InverseTransformVector(Hero->Weapon->GetUpVector()).ToString());
			if (!FMath::IsFinite(Dist) || Dist>12.) { Fail(TEXT("strike missed body")); return; }
		}
		Shot(1090,TEXT("Recover"));
	}
	switch (Beat)
	{
	case 0:
	case 4:
		if (BeatTime<=Seconds)
		{
			ResetDuel();
			bAI=false;
			bHints=false;
			CaptionTime=0;
			if (Beat==4) { Key(EKeys::Tab,true); Boss->State.Health=302; }
			Boss->State.Poise=45;
		}
		// Leave the input and authored cut unchanged. Start preparing during the
		// scripted lead-in rather than submitting the first view on the cast frame.
		if (BeatTime >= .25f && BeatTime - Seconds < .25f && BeatTime <= .58f) { Hero->PlanPrism(); }
		if (BeatTime>.58f) { Key(EKeys::R,true); Next(); }
		break;
	case 1:
	case 5:
		if (Hero->Move.IsNone() && BeatTime>.5f)
		{
			const int32 Count = Lance?2:1;
			UE_LOG(LogTemp,Display,TEXT("DSKCOURT return=%s shows=%d hides=%d matched=%d cm=%.3f bones=%.3f grip=%.3f bytes=%lld"),
				*Prefix,Space.Shows,Space.Hides,int32(Space.bMatched),Space.ReturnErrorCm,Space.BoneErrorCm,Space.WeaponErrorCm,Space.Bytes);
			const bool bExpected = GPUProbe ? GPUProbe->VerifyReturn(Lance, Space)
				: (Space.Shows == 1 && Space.Hides == 1 && Space.bMatched);
			if (!Restored() || !bExpected ||
				Events.FindRef("NovaHit")!=Count || Hero->Energy!=0 || Boss->State.Health!=(Lance?157.f:495.f))
			{ Fail(TEXT("return")); return; }
			Next();
		}
		break;
	case 2:
	case 6:
		Axis.Y = Hero->GetDistanceTo(Boss)>170 ? 1 : 0;
		if (Axis.Y==0 && Boss->ReadyToFinish()) { Key(EKeys::C,true); Next(); }
		break;
	case 3:
	case 7:
		if (BeatTime>2.03f)
		{
			if (Events.FindRef("ExecutionHit")!=(Lance?2:1) || !Restored() ||
				Boss->State.Health!=(Lance?0.f:305.f)) { Fail(TEXT("verdict")); return; }
			if (Beat==3) { Next(); }
			else if (FParse::Param(FCommandLine::Get(),TEXT("DreamCourtStress"))) { Next(); }
			else { Beat=16; BeatTime=0; }
		}
		break;
	case 8:
		ResetDuel(); bAI=false; Key(EKeys::R,true); Next();
		break;
	case 9:
		if (Hero->Local>=1110 && Space.bShown) { Key(EKeys::Enter,true); Next(); }
		break;
	case 10:
		if (BeatTime>.18f)
		{
			if (!Restored() || Hero->Energy!=100 || Events.FindRef("NovaHit")!=2) { Fail(TEXT("reset in realm")); return; }
			Hero->SetActorLocation(FVector(125,0,96));
			Boss->State.Broken=2.7f;
			Key(EKeys::C,true); Next();
		}
		break;
	case 11:
		if (Hero->Local>=645) { Key(EKeys::Enter,true); Next(); }
		break;
	case 12:
		if (BeatTime>.18f)
		{
			if (!Restored() || Events.FindRef("ExecutionHit")!=2) { Fail(TEXT("reset at bind")); return; }
			Hero->SetActorLocation(FVector(125,0,96)); Boss->State.Broken=2.7f; Key(EKeys::C,true); Next();
		}
		break;
	case 13:
		if (Hero->Local>=516)
		{
			Key(EKeys::X,true);
			if (!Hero->bSkip || !Boss->bCaught || Hero->Show->IsViewing(PC)) { Fail(TEXT("skip lock")); return; }
			Next();
		}
		break;
	case 14:
		if (BeatTime>1.3f)
		{
			if (!Restored() || Events.FindRef("ExecutionHit")!=3 || Boss->State.Health!=450) { Fail(TEXT("skip hit")); return; }
			UE_LOG(LogTemp,Display,TEXT("DSKCOURT resetRealm=1 resetClash=1 skipPair=1"));
			Beat=16; BeatTime=0;
		}
		break;
	case 16:
		if (BeatTime>.13f)
		{
			if (!FCourtGPUProbe::Finish(*this)) { return; }
			UE_LOG(LogTemp,Display,TEXT("DSKCOURT PASS cinema cooked=%d frames=%d nova=%d executions=%d"),
				int32(FPlatformProperties::RequiresCookedData()),Frame,Events.FindRef("NovaHit"),Events.FindRef("ExecutionHit"));
			bProbe=false;
			FPlatformMisc::RequestExitWithStatus(false,0);
		}
		break;
	}
#endif
}
