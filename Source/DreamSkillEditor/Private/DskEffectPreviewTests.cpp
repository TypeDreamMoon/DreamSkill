// Copyright DreamMoon. All Rights Reserved.

#include "DskEffectPreview.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillDefinition.h"
#include "AssetCompilingManager.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstanceController.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace UE::DreamSkill::Editor
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskEffectPreviewTest, "DreamSkill.Editor.Workspace.EffectPreview",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskEffectPreviewTest::RunTest(const FString& Parameters)
	{
		const FString Root = TEXT("/Game/Characters/");
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;
		if (!FPackageName::MountPointExists(Root) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters")))
		{
			const FString Content = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/"));
			if (!TestTrue(TEXT("Template characters installed"), FPaths::DirectoryExists(Content))) { return false; }
			Mount = FPackageName::RegisterMountPoint(Root, Content);
			if (!TestTrue(TEXT("Temporary mount"), Mount.IsValid())) { return false; }
		}
		ON_SCOPE_EXIT { if (Mount) { FPackageName::UnRegisterMountPoint(Mount); } };

		auto* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
		auto* Burst = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Niagara/DefaultAssets/Templates/Systems/RadialBurst.RadialBurst"));
		if (!TestTrue(TEXT("Manny and Niagara radial burst available"), Mesh && Burst)) { return false; }
		UObject* Assets[] = { Mesh, Burst };
		FAssetCompilingManager::Get().FinishCompilationForObjects(Assets);
		const bool bDirty = Burst->GetPackage()->IsDirty();

		FPreviewScene Scene(FPreviewScene::ConstructionValues().SetCreatePhysicsScene(false).SetTransactional(false));
		auto* Body = NewObject<UPoseableMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		Body->SetSkinnedAssetAndUpdate(Mesh);
		Scene.AddComponent(Body, FTransform::Identity);
		Body->RefreshBoneTransforms();
		FDskEffectPreview Effects;
		FDreamSkillAction Action;
		Action.DurationMs = 1200;
		Action.Roles.Add(TEXT("Grip"), TEXT("Socket(Self,hand_r)"));
		auto Add = [&](FName Track, FName Verb, const TCHAR* Args, int32 Start, int32 End = INDEX_NONE)
		{
			auto& Clip = Action.Clips.AddDefaulted_GetRef();
			Clip.Track = Track;
			Clip.Verb = Verb;
			Clip.Arguments = Args;
			Clip.StartMs = Start;
			Clip.EndMs = End;
		};
		Add(TEXT("vfx"), TEXT("spawn"), TEXT("NS_FrostGather at Grip"), 120, 400);
		Add(TEXT("vfx"), TEXT("spawn"), TEXT("NS_FrostGather at Hero"), 300);
		Add(TEXT("vfx"), TEXT("stop"), TEXT(""), 500);
		Add(TEXT("projectile"), TEXT("spawn"), TEXT("NS_FrostGather at Weapon"), 10);
		Add(TEXT("vfx"), TEXT("spawn"), TEXT("NS_Missing at Hand_L"), 10);
		const FName Key = FDskEffectPreview::Resource(Action.Clips[0]);
		TestEqual(TEXT("Authored resource key"), Key, FName(TEXT("NS_FrostGather")));
		TestTrue(TEXT("Projectile is not a presentation cue"), FDskEffectPreview::Resource(Action.Clips[3]).IsNone());
		Effects.Bind(Key, Burst);

		auto Sample = [&](int32 AtMs)
		{
			Effects.Sample(Scene, Body, TEXT("Frost.Slash"), &Action, AtMs);
			for (int32 I = 0; I < 32 && Effects.Tick(); ++I) {}
		};
		Sample(119);
		TestEqual(TEXT("No early spawn"), Effects.NumActive(), 0);
		Sample(270);
		if (!TestTrue(TEXT("Only bound VFX spawned"), Effects.NumActive() == 1 && Effects.Instances.Contains(0))) { return false; }
		auto* FX = Effects.Instances[0].Component.Get();
		TestTrue(TEXT("Transient, actorless and confined to preview"), FX->IsRegistered() && FX->HasAnyFlags(RF_Transient)
			&& !FX->GetOwner() && FX->GetWorld() == Scene.GetWorld() && FX->GetWorld()->WorldType == EWorldType::EditorPreview);
		TestTrue(TEXT("Solo system on the right hand"), FX->GetAsset() == Burst && FX->GetForceSolo()
			&& FX->GetAttachParent() == Body && FX->GetAttachSocketName() == TEXT("hand_r")
			&& FX->GetComponentTransform().Equals(Body->GetSocketTransform(TEXT("hand_r"))));
		TestEqual(TEXT("Action time minus spawn time"), FX->GetDesiredAge(), 0.15f, 0.0001f);
		const bool bRender = FApp::CanEverRender() && FX->IsWorldReadyToRun();
		if (bRender)
		{
			const auto Controller = FX->GetSystemInstanceController();
			if (!TestTrue(TEXT("Live simulation controller"), Controller && Controller->IsValid())) { return false; }
			TestEqual(TEXT("Live simulation age"), Controller->GetAge(), 0.15f, 0.001f);
			const auto* Solo = Controller->GetSoloSystemInstance();
			if (!TestNotNull(TEXT("Independent system simulation"), Solo)) { return false; }
			int32 Particles = 0;
			for (const auto& Emitter : Solo->GetEmitters()) { Particles += Emitter->GetNumParticles(); }
			TestTrue(TEXT("RadialBurst emitted particles"), Particles > 0);
			AddInfo(FString::Printf(TEXT("RadialBurst at 150 ms: %d live particles"), Particles));
		}
		else { AddInfo(TEXT("No rendering backend. Checked component scheduling only, live Niagara particle assertions skipped.")); }
		const FVector Hand = FX->GetComponentLocation() + FVector(10, 0, 15);
		Body->SetBoneLocationByName(TEXT("hand_r"), Hand, EBoneSpaces::WorldSpace);
		Body->RefreshBoneTransforms();
		Sample(270);
		TestTrue(TEXT("Paused sample reuses instance"), Effects.Instances[0].Component.Get() == FX && !Effects.Tick());
		TestTrue(TEXT("Socket follows edited pose even while paused"), FX->GetComponentLocation().Equals(Hand, 0.01));
		Sample(170);
		TestEqual(TEXT("Backwards in the same burst"), FX->GetDesiredAge(), 0.05f, 0.0001f);
		if (bRender)
		{
			const auto Controller = FX->GetSystemInstanceController();
			TestTrue(TEXT("Simulation rewound"), Controller && Controller->IsValid() && FMath::IsNearlyEqual(Controller->GetAge(), 0.05f, 0.001f));
		}
		Sample(300);
		TestEqual(TEXT("Same resource, two distinct spawns"), Effects.NumActive(), 2);
		Sample(400);
		TestTrue(TEXT("Exclusive range end releases only the first"), Effects.NumActive() == 1 && !FX->IsRegistered());
		Sample(500);
		TestEqual(TEXT("Stop releases everything"), Effects.NumActive(), 0);
		Sample(120);
		TestEqual(TEXT("Seek before stop restores inclusive start"), Effects.NumActive(), 1);
		Sample(0);
		TestEqual(TEXT("Rewind before spawn"), Effects.NumActive(), 0);
		Sample(300);
		FDreamSkillAction Empty;
		Effects.Sample(Scene, Body, TEXT("Frost.Return"), &Empty, 300);
		TestTrue(TEXT("Action change keeps only bindings"), Effects.NumActive() == 0 && Effects.Find(Key) == Burst);
		Action.Clips.SetNum(1);
		Action.Clips[0].EndMs = INDEX_NONE;
		Sample(MAX_int32);
		TestEqual(TEXT("No unbounded catch-up"), Effects.NumActive(), 0);
		Effects.Bind(Key, nullptr);
		Sample(200);
		TestTrue(TEXT("Unbound resource no longer spawns"), Effects.NumActive() == 0 && !Effects.Find(Key));
		Effects.Bind(Key, Burst);
		Sample(200);
		Effects.ClearBindings();
		TestTrue(TEXT("No preview components or bindings left"), Body->GetAttachChildren().IsEmpty() && !Effects.Find(Key));
		TestEqual(TEXT("Niagara asset unchanged"), Burst->GetPackage()->IsDirty(), bDirty);
		return !HasAnyErrors();
	}
}
#endif
