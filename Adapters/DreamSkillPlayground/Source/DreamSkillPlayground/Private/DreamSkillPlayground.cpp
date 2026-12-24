// Copyright DreamMoon. All Rights Reserved.

#include "Modules/ModuleManager.h"

#if WITH_EDITOR
#include "CourtFinish.h"
#include "CourtRegalia.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DreamCourt.h"
#include "DreamSkillDefinition.h"
#include "DreamSkillRealm.h"
#include "DreamSkillScenePreview.h"
#include "Editor.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Features/IModularFeatures.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "UObject/StrongObjectPtr.h"

class FDreamCourtPreviewModule final : public IModuleInterface, public UE::DreamSkill::Editor::IScenePreview
{
public:
	void StartupModule() override
	{
		IModularFeatures::Get().RegisterModularFeature(FeatureName(), this);
		FEditorDelegates::CancelPIE.AddRaw(this, &FDreamCourtPreviewModule::Clear);
		FEditorDelegates::EndPIE.AddRaw(this, &FDreamCourtPreviewModule::End);
	}

	void ShutdownModule() override
	{
		FEditorDelegates::EndPIE.RemoveAll(this);
		FEditorDelegates::CancelPIE.RemoveAll(this);
		IModularFeatures::Get().UnregisterModularFeature(FeatureName(), this);
		Clear();
	}

	bool Supports(FName SetId, FName State) const override
	{
		return (SetId == TEXT("CourtBlade") || SetId == TEXT("CourtLance")) && State == TEXT("Ultimate.Cast");
	}

	bool SupportsOutfit(FName SetId) const override
	{
		return SetId == TEXT("CourtBlade") || SetId == TEXT("CourtLance") || SetId == TEXT("CourtRegent");
	}

	FName Opponent(FName SetId) const override
	{
		return SetId == TEXT("CourtRegent") ? NAME_None : FName(TEXT("CourtRegent"));
	}

	void BuildOutfit(FName SetId, USkinnedMeshComponent& Body, UStaticMeshComponent* Grip,
		TArray<USceneComponent*>& Parts) override
	{
		// Fit only the matching template. A user-supplied weapon or body keeps its own appearance.
		if (!Body.IsA<UPoseableMeshComponent>() || !Body.GetSkinnedAsset() || !Body.GetWorld() ||
			Body.GetWorld()->WorldType != EWorldType::EditorPreview || Body.GetOwner()) { return; }
		const bool bLance = SetId == TEXT("CourtLance");
		const TCHAR* MeshPath = bLance ? TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple.SKM_Quinn_Simple")
			: TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple");
		if (Body.GetSkinnedAsset()->GetPathName() != MeshPath) { return; }
		UE::GlassCourt::FCourtFinish Finish{
			LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial")),
			LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")),
			SetId == TEXT("CourtRegent"), bLance
		};
		UE::GlassCourt::BuildArmor(Finish, Body, &Parts);
		const TCHAR* Shape = bLance ? TEXT("/Engine/BasicShapes/Cylinder.Cylinder") : TEXT("/Engine/BasicShapes/Cube.Cube");
		if (Grip && !Grip->GetOwner() && Grip->GetWorld() == Body.GetWorld() && Grip->GetStaticMesh() &&
			Grip->GetStaticMesh()->GetPathName() == Shape)
		{
			UE::GlassCourt::BuildWeapon(Finish, *Grip, &Parts);
		}
	}

	void SampleOutfit(USkinnedMeshComponent& Body, int32 AtMs, bool bFinisher) override
	{
		UE::GlassCourt::UpdateDress(Body, float(AtMs), bFinisher);
	}

	bool Launch(UDreamSkillSet& Draft, FName State, FString& Message) override
	{
		const auto* Skill = Draft.FindSkill(TEXT("Ultimate"));
		const auto* Cast = Skill ? Skill->FindAction(TEXT("Cast")) : nullptr;
		if (!Supports(Draft.SetId, State) || !Cast || Skill->Entry != TEXT("Cast") || Draft.Backend != TEXT("GlassCourt")
			|| !Cast->Space.bEnabled || Cast->Space.Scene != TEXT("Prism") || Cast->Space.Role != TEXT("Hero")
			|| !Cast->View.bEnabled || Draft.Stages.IsEmpty())
		{
			Message = TEXT("Glass Court 预览需要 Ultimate.Cast、Hero 和 Prism 演出空间。");
			return false;
		}
		if (!GEditor || GEditor->PlayWorld || GEditor->IsPlaySessionInProgress() || !GEditor->UserEditedPlayWorldURL.IsEmpty()
			|| FParse::Param(FCommandLine::Get(), TEXT("DreamCourtProbe")))
		{
			Message = TEXT("请在空闲编辑器中预览，勿使用自定义 PIE URL 或对战探针。");
			return false;
		}
		if (!FDreamSkillRealm::Available())
		{
			Message = TEXT("请启用 DreamRealm 的运行、角色与渲染模块并使用可渲染的编辑器。");
			return false;
		}
		const TCHAR* Body = Draft.SetId == TEXT("CourtLance") ? TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple")
			: TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple");
		for (const TCHAR* Path : { TEXT("/Game/GlassCourt/AB_GlassCourt"), TEXT("/Game/GlassCourt/CourtRegent"),
			TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"), Body })
		{
			if (!FPackageName::DoesPackageExist(Path))
			{
				Message = FString::Printf(TEXT("Glass Court 缺少资源 %s，请检查示例安装。"), Path);
				return false;
			}
		}

		// RequestPlaySession duplicates settings and holds that unique instance throughout PIE.
		// Use it as the ticket so a cancelled launch can never feed a subsequent manual play.
		auto* Settings = NewObject<ULevelEditorPlaySettings>();
		Settings->SetPlayNetMode(PIE_Standalone);
		Settings->SetPlayNumberOfClients(1);
		Settings->SetRunUnderOneProcess(true);
		Settings->bLaunchSeparateServer = false;
		// Respect the user's normal PIE window placement and dimensions. UE persists the last
		// window geometry on exit even when play settings came from a temporary instance.
		FRequestPlaySessionParams Params;
		Params.EditorPlaySettings = Settings;
		Params.GameModeOverride = ADreamCourtMode::StaticClass();
		Params.GlobalMapOverride = TEXT("/Engine/Maps/Entry.Entry");
		Params.bAllowOnlineSubsystem = false;
		GEditor->RequestPlaySession(Params);
		const auto Request = GEditor->GetPlaySessionRequest();
		if (!Request.IsSet()) { Message = TEXT("编辑器未接受 PIE 请求。"); return false; }
		Ticket = Request->EditorPlaySettings.Get();
		Pending.Reset(&Draft);
		Message = TEXT("正在打开独立演出 PIE。回车重播，X 跳过，Esc 退出。");
		return true;
	}

	void Take(ADreamCourtMode& Mode)
	{
		if (!Pending.IsValid() || !Ticket.IsValid() || !GEditor || Mode.GetWorld()->WorldType != EWorldType::PIE) { return; }
		const auto Session = GEditor->GetPlayInEditorSessionInfo();
		if (!Session.IsSet() || Session->OriginalRequestParams.EditorPlaySettings.Get() != Ticket.Get()) { return; }
		Mode.PreviewSet = Pending.Get();
		Clear();
	}

private:
	void Clear() { Pending.Reset(); Ticket.Reset(); }
	void End(bool) { Clear(); }
	TStrongObjectPtr<UDreamSkillSet> Pending;
	TWeakObjectPtr<ULevelEditorPlaySettings> Ticket;
};

void ADreamCourtMode::TakeScenePreview()
{
	FModuleManager::GetModuleChecked<FDreamCourtPreviewModule>(TEXT("DreamSkillPlayground")).Take(*this);
}

IMPLEMENT_MODULE(FDreamCourtPreviewModule, DreamSkillPlayground)
#else
IMPLEMENT_MODULE(FDefaultModuleImpl, DreamSkillPlayground)
#endif
