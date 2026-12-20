// Copyright DreamMoon. All Rights Reserved.

#include "SDskTemplateWizard.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Animation/AnimSequence.h"
#include "DskWorkspace.h"
#include "Engine/SkeletalMesh.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Layout/Children.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SDskPreview.h"
#include "Tests/AutomationCommon.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/SWindow.h"

namespace UE::DreamSkill::Editor
{
	class FDskWizardCapture final : public IAutomationLatentCommand
	{
	public:
		explicit FDskWizardCapture(FAutomationTestBase* InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			if (!Window) { return Start(); }
			if (LastFrame == GFrameCounter) { return false; }
			LastFrame = GFrameCounter;
			if (++Wait < 6) { return false; }
			Wait = 0;
			switch (Step++)
			{
			case 0:
				if (!Click(TEXT("Wizard.Item.Melee")) || !Wizard->Options.SkillId.Equals(TEXT("GuardStrike")))
				{
					return Finish(TEXT("Built-in combat template is missing."));
				}
				break;
			case 1:
				Capture(TEXT("Library"));
				if (!Edit(TEXT("Wizard.Search"), TEXT("ProjectLock")) || !Wizard->Items.IsValidIndex(Wizard->Selected)
					|| !Wizard->Items[Wizard->Selected].bProject || Wizard->Items[Wizard->Selected].Missing.IsEmpty()
					|| Find(Wizard.ToSharedRef(), TEXT("Wizard.Item.Melee")))
				{
					return Finish(TEXT("Search did not isolate the project's unavailable template."));
				}
				Wizard->Review();
				Test->TestFalse(TEXT("Missing dependency blocks preview"), Wizard->bReview);
				break;
			case 2:
				Capture(TEXT("Dependency"));
				if (!Edit(TEXT("Wizard.Search"), TEXT("动画 Salute")) || !Click(TEXT("Wizard.Item.Motion"))
					|| !Edit(TEXT("Wizard.Set"), TEXT("Salute")) || !Click(TEXT("Wizard.Review"))
					|| Wizard->bReview || Wizard->Error.IsEmpty()) { return Finish(TEXT("Duplicate identifier was not rejected.")); }
				break;
			case 3:
				Capture(TEXT("Validation"));
				if (!Edit(TEXT("Wizard.Set"), TEXT("Ceremony")) || !Edit(TEXT("Wizard.Skill"), TEXT("Greeting"))
					|| !Click(TEXT("Wizard.Review")) || !Wizard->bReview || !Wizard->Pose
					|| !Wizard->Draft.Sources.Contains(TEXT("Greeting.dsk"))
					|| Wizard->Draft.State != TEXT("Greet.Perform")) { return Finish(TEXT("Review did not load the renamed action.")); }
				Test->TestFalse(TEXT("Preflight has no disk effects"), FPaths::DirectoryExists(Root / TEXT("Ceremony")));
				break;
			case 4:
				Capture(TEXT("Review"));
				if (!Click(TEXT("Wizard.Back")) || Wizard->bReview || Wizard->Options.SetId != TEXT("Ceremony")
					|| !Click(TEXT("Wizard.Review")) || !Wizard->Pose || !Wizard->Pose->LoadMannequin())
				{
					return Finish(TEXT("Back/review failed or UE mannequin is unavailable."));
				}
				break;
			case 5:
				Capture(TEXT("Mannequin"));
				if (!Click(TEXT("Wizard.Create")) || Wizard->Error.IsEmpty() || Calls || FPaths::DirectoryExists(Root / TEXT("Ceremony")))
				{
					return Finish(TEXT("The workspace changed after review and the creation guard was ignored."));
				}
				Window->Resize(FVector2D(550, 490));
				break;
			case 6:
				Capture(TEXT("Narrow"));
				bAllow = true;
				if (!Click(TEXT("Wizard.Create")) || !Wizard->bCreated || Calls != 1 || State != TEXT("Greet.Perform")
					|| !FPaths::IsSamePath(Path, Root / TEXT("Ceremony/Ceremony.dsks"))
					|| !FPaths::FileExists(Root / TEXT("Ceremony/Greeting.dsk")))
				{
					return Finish(TEXT("Failed to deliver exactly one reviewed set to the host."));
				}
				Wizard->Create();
				Test->TestEqual(TEXT("Repeated confirmation is idempotent"), Calls, 1);
				return CheckBindings();
			}
			return false;
		}

	private:
		bool Start()
		{
			const FString TemplatesRoot = Root / TEXT("Templates");
			const FString Manifest = TemplatesRoot / TEXT("ProjectLock/Template.json");
			if (FPaths::DirectoryExists(Root) || !IFileManager::Get().MakeDirectory(*FPaths::GetPath(Manifest), true)
				|| !FFileHelper::SaveStringToFile(TEXT(R"JSON({
					"Version":1,"Id":"ProjectLock","Title":"项目机关","Category":"交互","Description":"工程模板依赖检查",
					"Tags":["工程"],"Requires":["DskAbsentWizardPlugin"],"SetId":"LockSet","SkillId":"Unlock"
				})JSON"), *Manifest, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
			{
				return Finish(TEXT("Cannot prepare temporary project template."));
			}
			Wizard = SNew(SDskTemplateWizard).ParentFolder(Root).ProjectTemplates(TemplatesRoot)
				.CanCreate_Lambda([this](FString& Error)
				{
					if (!bAllow) { Error = TEXT("请先保存工作区中的改动。"); }
					return bAllow;
				})
				.OnCreated_Lambda([this](const FString& File, FName Action, const FDskTemplateAssets& Selection)
				{
					++Calls;
					Path = File;
					State = Action;
					Assets = Selection;
				});
			Window = SNew(SWindow).Title(INVTEXT("DreamSkill")).ClientSize(FVector2D(900, 665))[Wizard.ToSharedRef()];
			FSlateApplication::Get().AddWindow(Window.ToSharedRef());
			return false;
		}

		bool CheckBindings()
		{
			auto* Bound = Assets.Resources.Find(TEXT("AS_Salute"));
			FWorkspace Reopened;
			FString Error;
			if (!Assets.Mesh.Get() || !Bound || !Cast<UAnimSequence>(Bound->Get()) || !Reopened.Open(Path, Error)
				|| !Reopened.Valid() || !Reopened.FindAction(State))
			{
				return Finish(TEXT("Missing mesh, sequence or published action. ") + Error);
			}
			const auto View = SNew(SDskPreview);
			View->Configure(Reopened, State);
			FDskTemplateAssets Actual;
			if (!View->ApplyTemplateAssets(Assets, Error) || !View->CaptureTemplateAssets(Actual, Error)
				|| Actual.Mesh.Get() != Assets.Mesh.Get() || !Actual.Resources.Contains(TEXT("AS_Salute"))
				|| Actual.Resources.FindChecked(TEXT("AS_Salute")).Get() != Bound->Get())
			{
				return Finish(TEXT("Host could not rebind the selected assets. ") + Error);
			}
			Assets.State = TEXT("Other.Entry");
			Test->TestFalse(TEXT("Unrelated actions refuse these bindings"), View->ApplyTemplateAssets(Assets, Error));
			Assets.State = State;
			Assets.Resources.Add(TEXT("AS_Salute"), TStrongObjectPtr<UObject>(Assets.Mesh.Get()));
			Test->TestFalse(TEXT("A mesh cannot be installed on the animation track"), View->ApplyTemplateAssets(Assets, Error));
			return Finish();
		}

		static TSharedPtr<SWidget> Find(TSharedRef<SWidget> Parent, FName Tag)
		{
			if (Parent->GetTag() == Tag) { return Parent; }
			auto* Children = Parent->GetChildren();
			for (int32 I = 0; Children && I < Children->Num(); ++I)
			{
				if (auto Found = Find(Children->GetChildAt(I), Tag)) { return Found; }
			}
			return {};
		}

		bool Click(FName Tag)
		{
			const auto Button = Find(Wizard.ToSharedRef(), Tag);
			if (!Button) { return false; }
			StaticCastSharedPtr<SButton>(Button)->SimulateClick();
			return true;
		}

		bool Edit(FName Tag, const FString& Value)
		{
			const auto Input = Find(Wizard.ToSharedRef(), Tag);
			if (!Input) { return false; }
			StaticCastSharedPtr<SEditableTextBox>(Input)->SetText(FText::FromString(Value));
			return true;
		}

		void Capture(const TCHAR* Stage)
		{
			TArray<FColor> Pixels;
			FIntVector Size;
			if (!FSlateApplication::Get().TakeScreenshot(Wizard.ToSharedRef(), Pixels, Size) || Pixels.IsEmpty())
			{
				Test->AddError(TEXT("Wizard capture needs a rendering RHI."));
				return;
			}
			Test->TestTrue(TEXT("Non-empty rendered wizard"), Size.X > 350 && Size.Y > 240
				&& Pixels.ContainsByPredicate([&](const FColor& Pixel) { return Pixel != Pixels[0]; }));
			for (auto& Pixel : Pixels) { Pixel.A = 255; }
			TArray64<uint8> Bytes;
			FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Bytes);
			const auto File = Root / FString::Printf(TEXT("DreamSkillWizardUI-%s.png"), Stage);
			Test->TestTrue(TEXT("Saved wizard screenshot"), !Bytes.IsEmpty() && FFileHelper::SaveArrayToFile(Bytes, *File));
			Test->AddInfo(File);
		}

		bool Finish(FString Message = {})
		{
			if (!Message.IsEmpty()) { Test->AddError(Message + (Wizard ? TEXT("  ") + Wizard->Error : FString())); }
			if (Window) { Window->RequestDestroyWindow(); }
			return true;
		}

		const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
		FAutomationTestBase* Test;
		TSharedPtr<SWindow> Window;
		TSharedPtr<SDskTemplateWizard> Wizard;
		uint64 LastFrame = 0;
		int32 Step = 0, Wait = 0, Calls = 0;
		bool bAllow = false;
		FString Path;
		FName State;
		FDskTemplateAssets Assets;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskWizardUI, "DreamSkillWizardUI.Workspace",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	bool FDskWizardUI::RunTest(const FString&)
	{
		ADD_LATENT_AUTOMATION_COMMAND(FDskWizardCapture(this));
		return true;
	}
}
#endif
