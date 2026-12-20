// Copyright DreamMoon. All Rights Reserved.

#include "SDskSandbox.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "SDskWorkspace.h"
#include "DreamSkillSandbox.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Character.h"
#include "HAL/PlatformTime.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SWindow.h"

namespace UE::DreamSkill::Editor
{
	class FSandboxUICapture final : public IAutomationLatentCommand
	{
	public:
		explicit FSandboxUICapture(FAutomationTestBase* InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			if (!Workspace)
			{
				Workspace = SNew(SDskWorkspace);
				Workspace->OpenExample();
				if (!Workspace->Document->Valid()) { return Finish(TEXT("Training example unavailable.")); }
				Workspace->Document->Edit(Workspace->Document->Text() + TEXT("\n// sandbox unsaved draft\n"));
				Workspace->FocusPane(SDskWorkspace::EPane::Sandbox);
				Tab = Workspace->PaneManager->FindExistingLiveTab(FTabId(TEXT("DreamSkill.Sandbox")));
				if (!Tab || !Tab->GetParentWindow()) { return Finish(TEXT("Native sandbox tab unavailable.")); }
				Battle = Workspace->Battle;
				Battle->Start();
				Started = FPlatformTime::Seconds();
				return false;
			}

			const auto& Data = Battle->State();
			if (!Battle->Session) { return Finish(Battle->Message.IsEmpty() ? FString(TEXT("Missing session.")) : Battle->Message); }
			if (!Data.Error.IsEmpty()) { return Finish(Data.Error); }
			if (FPlatformTime::Seconds() - Started > 120.)
			{
				return Finish(FString::Printf(TEXT("Sandbox UI timed out at phase %d, %d ms: %s"), Phase, Data.Frame.Ms, *Data.Status));
			}
			if (!Data.bReady || !Battle->Session->Output() || !Battle->Session->World()) { return false; }
			if (LastFrame == GFrameCounter) { return false; }
			LastFrame = GFrameCounter;
			const auto& Frame = Data.Frame;
			switch (Phase)
			{
			case 0:
				if (++Wait < 10) { return false; }
				if (!Test->TestTrue(TEXT("Running world, two characters and live output"),
					Battle->Session->World()->HasBegunPlay() && Frame.Units.Num() == 2 &&
					Frame.Units[0].Body.IsValid() && Frame.Units[1].Body.IsValid() &&
					Battle->Brush.GetResourceObject() == Battle->Session->Output() &&
					Battle->Revision == Workspace->Document->Set().Fingerprint))
				{
					return Finish(TEXT("Missing live arena."));
				}
				Capture(TEXT("Court"));
				At = Frame.Ms;
				FSlateApplication::Get().SetKeyboardFocus(Battle);
				if (!Battle->OnKeyDown(Battle->GetCachedGeometry(), FKeyEvent(EKeys::Four, FModifierKeysState(), 0u, false, 0, 0)).IsEventHandled())
				{
					return Finish(TEXT("Sandbox keyboard focus unavailable."));
				}
				break;
			case 1:
				if (Frame.Ms - At < 1200) { return false; }
				Test->TestEqual(TEXT("Number key starts Starfall"), Frame.Slot, FName(TEXT("Ultimate")));
				Capture(TEXT("Starfall"));
				break;
			case 2:
				if (Frame.Ms - At < 2880) { return false; }
				Capture(TEXT("Impact"));
				Battle->Reset();
				Wait = 0;
				break;
			case 3:
				if (++Wait < 10) { return false; }
				Battle->Listening = 4;
				Battle->Press(EKeys::J);
				Test->TestTrue(TEXT("Rebind strike without changing the mouse alias"),
					Battle->Bindings[4].Key == EKeys::J && Battle->Bindings.Last(1).Key == EKeys::LeftMouseButton);
				Battle->Press(EKeys::D);
				Battle->OnFocusLost(FFocusEvent());
				Test->TestTrue(TEXT("Focus loss clears held movement"), Battle->Held.IsEmpty());
				At = Frame.Ms;
				{
					const TSet<FKey> Buttons{EKeys::LeftMouseButton};
					const auto Geo = Battle->Screen->GetCachedGeometry();
					const auto Point = Geo.LocalToAbsolute(FVector2f(40, 40));
					Battle->Screen->OnMouseButtonDown(Geo, FPointerEvent(0, Point, Point, Buttons, EKeys::LeftMouseButton, 0, FModifierKeysState()));
				}
				break;
			case 4:
				if (Frame.Ms - At < 240) { return false; }
				Test->TestEqual(TEXT("Mouse strike after reset"), Frame.Slot, FName(TEXT("Strike")));
				Capture(TEXT("Strike"));
				Battle->Config.Map = Sandbox::EMap::Barricade;
				Battle->Config.Enemies = 3;
				Battle->Config.Distance = 520;
				Battle->Start();
				Wait = 0;
				break;
			case 5:
				if (++Wait < 10) { return false; }
				Test->TestTrue(TEXT("Switching maps starts another battle"), Frame.Units.Num() == 4 && !Data.bPaused);
				Battle->Press(EKeys::Two);
				At = Frame.Ms;
				break;
			case 6:
				if (Frame.Ms - At < 320) { return false; }
				Capture(TEXT("Barricade"));
				Battle->Seek(At + 160);
				Test->TestTrue(TEXT("Block input until the historical frame is ready"), !Battle->Press(EKeys::D) && Battle->Held.IsEmpty());
				break;
			case 7:
				if (Data.SeekingMs != INDEX_NONE) { return false; }
				Test->TestTrue(TEXT("Landing on history restores input at the paused frame"),
					Data.bPaused && Data.bReplay && Frame.Ms == At + 160 && Battle->CanControl());
				Test->TestTrue(TEXT("Test edits stayed in the working copy"),
					Workspace->Document->Dirty() && Workspace->Document->MatchesDisk(Workspace->Document->Current()));
				return Finish({});
			}
			++Phase;
			return false;
		}

	private:
		void Capture(const TCHAR* Name)
		{
			TArray<FColor> Pixels;
			FIntVector Size;
			if (!FSlateApplication::Get().TakeScreenshot(Battle.ToSharedRef(), Pixels, Size) || Pixels.IsEmpty())
			{
				Test->AddError(TEXT("Sandbox capture requires a rendering RHI."));
				return;
			}
			Test->TestTrue(TEXT("Large live viewport within the sandbox tab"), Battle->Screen->GetCachedGeometry().GetLocalSize().X > 640 && Size.X >= 960);
			for (auto& Pixel : Pixels) { Pixel.A = 255; }
			TArray64<uint8> Bytes;
			FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Bytes);
			const auto File = FPaths::ProjectSavedDir() / FString::Printf(TEXT("DreamSkillSandboxUI-%s-%d-%s.png"), *Run, Phase, Name);
			Test->TestTrue(TEXT("Save isolated live arena sample"), !Bytes.IsEmpty() && FFileHelper::SaveArrayToFile(Bytes, *File));
			Test->AddInfo(FString::Printf(TEXT("Sandbox UI %dx%d, t=%d ms, %s"), Size.X, Size.Y, Battle->State().Frame.Ms, *File));
		}

		bool Finish(FString Error)
		{
			if (!Error.IsEmpty()) { Test->AddError(MoveTemp(Error)); }
			if (Tab)
			{
				Tab->RequestCloseTab();
				Test->TestTrue(TEXT("Closing the panel stops its ticker and world"), !Battle || !Battle->Session);
			}
			Workspace->ClosePanes();
			return true;
		}

		FAutomationTestBase* Test;
		TSharedPtr<SDskWorkspace> Workspace;
		TSharedPtr<SDskSandbox> Battle;
		TSharedPtr<SDockTab> Tab;
		FString Run = FGuid::NewGuid().ToString();
		uint64 LastFrame = 0;
		double Started = 0;
		int32 Phase = 0, Wait = 0, At = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskSandboxUI, "DreamSkillSandboxUI.Workspace",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	bool FDskSandboxUI::RunTest(const FString& Parameters)
	{
		ADD_LATENT_AUTOMATION_COMMAND(FSandboxUICapture(this));
		return true;
	}
}
#endif
