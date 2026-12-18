// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "SDskPreview.h"
#include "SDskReplay.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Widgets/SWindow.h"

namespace UE::DreamSkill::Editor
{
	class FWorkspaceCapture final : public IAutomationLatentCommand
	{
	public:
		explicit FWorkspaceCapture(FAutomationTestBase* In) : Test(In) {}
		virtual bool Update() override
		{
			if (!Panel)
			{
				FString Path;
				if (!FParse::Value(FCommandLine::Get(), TEXT("DreamSkillSample="), Path)) { return true; }
				Panel = SNew(SDskWorkspace);
				if (!Panel->Open(Path) || !Panel->Document->Valid()) { Test->AddError(TEXT("Cannot load set.")); return true; }
				Panel->Replay->Run(false);
				if (!Panel->Replay->Frames.Num()) { Test->AddError(TEXT("Cannot simulate set.")); return true; }
				Panel->Replay->Jump(FMath::Max(0, Panel->Replay->Frames.Num() - 2));
				if (!FPackageName::MountPointExists(TEXT("/Game/Characters/")) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters")))
				{
					Mount = FPackageName::RegisterMountPoint(TEXT("/Game/Characters/"), FPaths::ConvertRelativePathToFull(
						FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/")));
				}
				auto* Body = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
				auto* Pose = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_Attack_01.MM_Attack_01"));
				if (!Body || !Pose || !Panel->Preview->BindPreview(Body, Pose)) { Test->AddError(TEXT("Preview binding unavailable.")); return true; }
				Window = SNew(SWindow).Title(INVTEXT("DreamSkill Workspace")).ClientSize(FVector2D(1600, 960))
					.SizingRule(ESizingRule::FixedSize).SupportsMaximize(false).SupportsMinimize(false)[Panel.ToSharedRef()];
				FSlateApplication::Get().AddWindow(Window.ToSharedRef());
				Started = FPlatformTime::Seconds();
				return false;
			}
			if (FPlatformTime::Seconds() - Started < 4.0) { return false; }
			TArray<FColor> Pixels;
			FIntVector Size;
			if (!FSlateApplication::Get().TakeScreenshot(Panel.ToSharedRef(), Pixels, Size) || Pixels.IsEmpty())
			{
				Test->AddError(TEXT("Capture requires a rendering RHI."));
			}
			else
			{
				for (auto& Pixel : Pixels) { Pixel.A = 255; }
				TArray64<uint8> Bytes;
				FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Bytes);
				const FString File = FPaths::ProjectSavedDir() / TEXT("DreamSkillWorkspace-") + FGuid::NewGuid().ToString() + TEXT(".png");
				Test->TestTrue(TEXT("Write isolated workspace sample"), FFileHelper::SaveArrayToFile(Bytes, *File));
				Test->AddInfo(File);
			}
			Window->RequestDestroyWindow();
			return true;
		}

		virtual ~FWorkspaceCapture()
		{
			if (Mount) { FPackageName::UnRegisterMountPoint(Mount); }
		}
	private:
		FAutomationTestBase* Test;
		TSharedPtr<SDskWorkspace> Panel;
		TSharedPtr<SWindow> Window;
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;
		double Started = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillWorkspaceShot, "DreamSkillCapture.Workspace",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSkillWorkspaceShot::RunTest(const FString& Parameters)
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("DreamSkillCapture")))
		{
			ADD_LATENT_AUTOMATION_COMMAND(FWorkspaceCapture(this));
		}
		return true;
	}
}
#endif
