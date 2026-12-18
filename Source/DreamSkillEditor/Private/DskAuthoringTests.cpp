// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "SDskPreview.h"
#include "SDskTimeline.h"
#include "DskInsertClip.h"
#include "Animation/AnimSequence.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Animation/Skeleton.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "NiagaraSystem.h"

namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAuthoringFlow, "DreamSkill.Editor.Workspace.AssetDrop",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAuthoringFlow::RunTest(const FString& Parameters)
	{
		const FString Root = TEXT("/Game/Characters/");
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;
		if (!FPackageName::MountPointExists(Root) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters")))
		{
			Mount = FPackageName::RegisterMountPoint(Root, FPaths::ConvertRelativePathToFull(
				FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/")));
		}
		ON_SCOPE_EXIT { if (Mount) { FPackageName::UnRegisterMountPoint(Mount); } };
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		const auto Panel = SNew(SDskWorkspace);
		if (!TestTrue(TEXT("Training set"), Plugin && Panel->Open(Plugin->GetBaseDir() / TEXT("Examples/Training/Training.dsks"))
			&& Panel->Document->Valid() && Panel->Selected == TEXT("Step.Lean"))) { return false; }
		auto* Anim = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle"));
		auto* Burst = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Niagara/DefaultAssets/Templates/Systems/RadialBurst.RadialBurst"));
		if (!TestTrue(TEXT("Drag sources"), Anim && Burst)) { return false; }
		const auto Before = Panel->Document->Set().Fingerprint;
		// Exercise the same Slate drag operation and hit coordinates used by the Content Browser.
		const FGeometry Geo = FGeometry::MakeRoot(FVector2f(788, 180), FSlateLayoutTransform());
		const auto Leaf = StaticCastSharedRef<SWidget>(Panel->Timeline.ToSharedRef());
		auto Drop = [&](UObject* Asset, float X)
		{
			const TSet<FKey> Buttons;
			const FVector2f Pos(X, 30);
			FPointerEvent Pointer(0, Pos, Pos, Buttons, EKeys::LeftMouseButton, 0, FModifierKeysState());
			const FDragDropEvent Event(Pointer, FAssetDragDropOp::New(FAssetData(Asset)));
			Leaf->OnDragOver(Geo, Event);
			return Leaf->OnDrop(Geo, Event).IsEventHandled();
		};
		TestTrue(TEXT("Drag sequence"), Drop(Anim, 166) && Panel->Document->Text().Contains(TEXT("0ms play MM_Idle")));
		TestTrue(TEXT("Drag Niagara to 150 ms"), Drop(Burst, 316) && Panel->PositionMs == 150
			&& Panel->Document->Text().Contains(TEXT("150ms spawn RadialBurst")));
		const auto After = Panel->Document->Set().Fingerprint;
		TestTrue(TEXT("Unsupported mesh doesn't edit"), Drop(Anim->GetSkeleton(), 316) && After == Panel->Document->Set().Fingerprint);
		TestTrue(TEXT("Each drop is one undo"), Panel->Document->Undo() && Panel->Document->Undo() &&
			Panel->Document->Set().Fingerprint == Before && !Panel->Document->Dirty());
		Panel->Refresh();
		TestTrue(TEXT("Track menu is available"), Panel->Timeline->OnMenu(130)->GetType() != NAME_None);
		Panel->AddClip(130, EInsertClip::Cancel, {});
		TestTrue(TEXT("Menu insertion selects the clip"), Panel->PositionMs == 130 && Panel->Clip.IsValid() &&
			Panel->Document->Text().Contains(TEXT("130ms..330ms window")));
		Panel->ClosePanes();
		return !HasAnyErrors();
	}
}
#endif
