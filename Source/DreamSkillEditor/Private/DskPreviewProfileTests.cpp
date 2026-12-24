// Copyright DreamMoon. All Rights Reserved.

#include "DskPreviewProfile.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "DskSkillTransfer.h"
#include "DskWorkspace.h"
#include "Interfaces/IPluginManager.h"

namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPreviewProfileFile, "DreamSkill.Editor.PreviewProfile.File",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FPreviewProfileFile::RunTest(const FString&)
	{
		const FString Root = FPaths::ProjectDir() / TEXT(".tmp") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString Entry = Root / TEXT("Trial.dsks");
		const FString File = FDskPreviewProfile::Path(Entry);
		auto& FS = IFileManager::Get();
		if (!FS.MakeDirectory(*Root, true)) { return false; }
		ON_SCOPE_EXIT { FS.Delete(*File, false); FS.Delete(*Entry, false); FS.DeleteDirectory(*Root); };
		FString Error, Revision, Old;
		FDskPreviewProfile Data, Copy;
		if (!FFileHelper::SaveStringToFile(TEXT("test"), *Entry) ||
			!TestTrue(TEXT("Optional before first save"), FDskPreviewProfile::Read(Entry, Data, Revision, Error) && Revision.IsEmpty())) { return false; }
		Data.Mesh = FSoftObjectPath(TEXT("/Game/Hero.Hero"));
		Data.Opponent = FSoftObjectPath(TEXT("/Game/Enemy.Enemy"));
		Data.MeshToActor = FTransform(FRotator(0, -90, 0), FVector(0, 0, -90));
		Data.Weapon = FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube"));
		Data.Grip = FTransform(FRotator(0, 0, -90), FVector(0, 44, 0), FVector(.009, .009, 1.12));
		Data.Resources.Add(TEXT("Blade"), FSoftObjectPath(TEXT("/Game/Attack.Attack")));
		if (!TestTrue(TEXT("Save and restore"), Data.Write(Entry, Revision, Error) && FDskPreviewProfile::Read(Entry, Copy, Old, Error)))
		{
			AddError(Error); return false;
		}
		TestTrue(TEXT("References and transforms retained"), Old == Revision && Data.Grip.Equals(Copy.Grip, 1.e-5)
			&& Data.MeshToActor.Equals(Copy.MeshToActor) && Data.Opponent == Copy.Opponent && Data.Weapon == Copy.Weapon
			&& Data.Resources.OrderIndependentCompareEqual(Copy.Resources));
		Data.Socket = TEXT("hand_l");
		TestTrue(TEXT("Explicit update succeeds"), Data.Write(Entry, Revision, Error));
		TestFalse(TEXT("External change not overwritten"), Copy.Write(Entry, Old, Error));
		Data.Resources.Add(TEXT("Invalid"), FSoftObjectPath(TEXT("/Script/Engine.Actor")));
		TestFalse(TEXT("No script classes"), Data.Write(Entry, Revision, Error));
		TestTrue(TEXT("Failed writes preserve disk state"), FDskPreviewProfile::Read(Entry, Copy, Old, Error)
			&& Copy.Socket == TEXT("hand_l") && Old == Revision);
		return true;
	}
}
#endif
