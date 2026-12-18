// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillRealm.h"

#if !DSK_WITH_REALM
struct FDreamSkillRealm::FState {};

FDreamSkillRealm::~FDreamSkillRealm() = default;
bool FDreamSkillRealm::Available() { return false; }
bool FDreamSkillRealm::Prepare(UObject*, ULocalPlayer*, USkeletalMeshComponent*, UStaticMeshComponent*,
	TSoftObjectPtr<UWorld>, const FTransform&, FIntPoint, FString& Error)
{
	State = MakeShared<FState>();
	Error = LastError();
	return false;
}
bool FDreamSkillRealm::WorldReady() const { return false; }
bool FDreamSkillRealm::Failed() const { return State.IsValid(); }
FString FDreamSkillRealm::LastError() const { return State ? FString(TEXT("DreamRealm is not installed.")) : FString(); }
UWorld* FDreamSkillRealm::World() const { return nullptr; }
AActor* FDreamSkillRealm::Proxy() const { return nullptr; }
bool FDreamSkillRealm::Follow() { return false; }
bool FDreamSkillRealm::TakeOver() { return false; }
bool FDreamSkillRealm::SetStagePose(const FTransform&, TConstArrayView<FTransform>) { return false; }
bool FDreamSkillRealm::MatchCamera(const FMinimalViewInfo&, FMinimalViewInfo&) const { return false; }
bool FDreamSkillRealm::Advance(int32) { return false; }
bool FDreamSkillRealm::Capture(const FMinimalViewInfo&) { return false; }
UTextureRenderTarget2D* FDreamSkillRealm::Candidate(uint64& Serial) const { Serial = 0; return nullptr; }
bool FDreamSkillRealm::Confirm(uint64) { return false; }
UTextureRenderTarget2D* FDreamSkillRealm::Output() const { return nullptr; }
bool FDreamSkillRealm::Ready() const { return false; }
bool FDreamSkillRealm::Show() { return false; }
bool FDreamSkillRealm::IsShown() const { return false; }
void FDreamSkillRealm::Hide() {}
void FDreamSkillRealm::Release() {}
FDreamSkillRealmSnapshot FDreamSkillRealm::Snapshot() const { return {}; }
#endif
