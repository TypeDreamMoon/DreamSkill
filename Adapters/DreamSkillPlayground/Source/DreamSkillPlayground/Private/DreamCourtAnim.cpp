// Copyright DreamMoon. All Rights Reserved.

#include "DreamCourtAnim.h"
#include "CourtChoreography.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"

FAnimInstanceProxy* UDreamCourtAnim::CreateAnimInstanceProxy()
{
	return UE::GlassCourt::CreatePoseProxy(this);
}

void UDreamCourtAnim::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);
	const auto* Pawn = Cast<ACharacter>(TryGetPawnOwner());
	if (!Pawn) { return; }
	const FVector Velocity = Pawn->GetVelocity();
	const float Speed = Velocity.Size2D();
	if (Speed>5)
	{
		const FVector Dir = Pawn->GetActorQuat().UnrotateVector(Velocity.GetSafeNormal2D());
		BackMix = FMath::FInterpTo(BackMix, Dir.X<0 ? 1.f : 0.f, DeltaSeconds, 20.f);
		RightMix = FMath::FInterpTo(RightMix, Dir.Y>0 ? 1.f : 0.f, DeltaSeconds, 20.f);
		const float Lateral = float(FMath::Abs(Dir.Y)/(FMath::Abs(Dir.X)+FMath::Abs(Dir.Y)));
		SideMix = FMath::FInterpTo(SideMix, Lateral, DeltaSeconds, 16.f);
	}
	StrideRate = FMath::Clamp(Speed / 380.f, .65f, 1.65f);
	RunAlpha = FMath::FInterpTo(RunAlpha, FMath::Clamp(Speed / 165.f, 0.f, 1.f), DeltaSeconds, 14.f);
	AirAlpha = FMath::FInterpTo(AirAlpha, Pawn->GetCharacterMovement()->IsFalling() ? 1.f : 0.f, DeltaSeconds, 18.f);
	JumpTime = FMath::Clamp(.43f - float(Velocity.Z) * .00045f, .08f, .78f);
}
