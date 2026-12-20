// Copyright DreamMoon. All Rights Reserved.

#include "DskStudioPreferences.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "SDskWorkspace.h"
#include "SDskTimeline.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Interfaces/IPluginManager.h"
#include "Layout/Children.h"
#include "Layout/WidgetPath.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SInputKeySelector.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/SWindow.h"

namespace UE::DreamSkill::Editor
{
	class FLayoutUICapture final : public IAutomationLatentCommand
	{
	public:
		explicit FLayoutUICapture(FAutomationTestBase* InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			using Pane = SDskWorkspace::EPane;
			if (!Workspace)
			{
				const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
				Workspace = SNew(SDskWorkspace);
				if (!Plugin || Workspace->bPersistPanes || !Workspace->Open(Plugin->GetBaseDir() / TEXT("Examples/Training/Training.dsks"))
					|| !Workspace->Document->Valid()) { return Finish(TEXT("Cannot open isolated Training workspace.")); }
				Workspace->Select(TEXT("Step.Lean"), 150);
				Window = SNew(SWindow).Title(INVTEXT("DreamSkill")).ClientSize(FVector2D(1240, 800))
					.SupportsMaximize(false).SupportsMinimize(false)[Workspace.ToSharedRef()];
				FSlateApplication::Get().AddWindow(Window.ToSharedRef());
				return false;
			}
			if (LastFrame == GFrameCounter) { return false; }
			LastFrame = GFrameCounter;
			if (++Wait < 5) { return false; }
			Wait = 0;
			switch (Step++)
			{
			case 0:
			{
				if (!Foreground("DreamSkill.Timeline")) { return Finish(TEXT("Missing authoring timeline.")); }
				Capture(Workspace.ToSharedRef(), TEXT("Authoring"));
				Workspace->FocusPane(Pane::Batch);
				Test->TestTrue(TEXT("Batch panel comes to front"), Foreground("DreamSkill.Batch"));
				const auto Tab = Live("DreamSkill.Batch");
				if (!Tab) { return Finish(TEXT("Batch panel not registered.")); }
				Tab->RequestCloseTab();
				Test->TestFalse(TEXT("Batch closed in authoring only"), Live("DreamSkill.Batch").IsValid());
				Workspace->FocusPane(Pane::Timeline);
				Workspace->SwitchLayout(EStudioLayout::Presentation);
				break;
			}
			case 1:
				Test->TestTrue(TEXT("Presentation uses camera, preview and effects panels"),
					Foreground("DreamSkill.Rig") && Foreground("DreamSkill.Preview") && Foreground("DreamSkill.Effects"));
				Capture(Workspace.ToSharedRef(), TEXT("Presentation"));
				Workspace->SwitchLayout(EStudioLayout::Script);
				break;
			case 2:
			{
				Test->TestTrue(TEXT("Script uses source and diagnostics"), Foreground("DreamSkill.Source") &&
					Foreground("DreamSkill.Diagnostics") && Foreground("DreamSkill.Replay"));
				Capture(Workspace.ToSharedRef(), TEXT("Script"));
				FSlateApplication::Get().SetKeyboardFocus(Workspace->Source);
				if (!Workspace->Source->HasFocusedDescendants() && !Workspace->Source->HasKeyboardFocus())
				{
					return Finish(TEXT("Source did not receive keyboard focus."));
				}
				Workspace->Source->SetText(FText::FromString(Workspace->Document->Text() + TEXT("\n// retained layout draft")));
				Test->TestTrue(TEXT("Leave text navigation, whitespace and undo to the editor"),
					!Press(EKeys::SpaceBar) && !Press(EKeys::Right) && !Press(EKeys::Z, false, true));
				Workspace->Seek(150);
				Workspace->SwitchLayout(EStudioLayout::Authoring);
				break;
			}
			case 3:
				Test->TestTrue(TEXT("Native per-layout round trip retains a closed panel"),
					Workspace->Preferences.SessionLayouts.Num() == 3 && !Live("DreamSkill.Batch") && Foreground("DreamSkill.Timeline"));
				Workspace->RestorePanes(true);
				Test->TestTrue(TEXT("Restore reopens batch and preserves draft and playhead"),
					Live("DreamSkill.Batch").IsValid() && Workspace->Document->Dirty() &&
					Workspace->Document->Text().Contains(TEXT("retained layout draft")) && Workspace->PositionMs == 150);
				Settings = SNew(SWindow).Title(INVTEXT("快捷键与偏好")).ClientSize(FVector2D(340, 460))[Workspace->PreferencesPane()];
				FSlateApplication::Get().AddWindow(Settings.ToSharedRef());
				break;
			case 4:
				if (!ChangePlay(Settings.ToSharedRef())) { return Finish(TEXT("Could not remap play via the key selector.")); }
				break;
			case 5:
				Capture(Settings->GetContent(), TEXT("Preferences"));
				Settings->RequestDestroyWindow();
				Settings.Reset();
				Window->BringToFront();
				break;
			case 6:
			{
				FSlateApplication::Get().SetKeyboardFocus(Workspace->Timeline);
				if (!Workspace->Timeline->HasKeyboardFocus()) { return Finish(TEXT("Timeline did not receive keyboard focus.")); }
				Test->TestTrue(TEXT("Old play key cannot reach the standalone timeline handler"), Press(EKeys::SpaceBar) && !Workspace->bPlaying);
				Test->TestTrue(TEXT("Remapped key starts playback once"), Press(EKeys::P) && Workspace->bPlaying &&
					Press(EKeys::P, true) && Workspace->bPlaying && Press(EKeys::P) && !Workspace->bPlaying);
				Test->TestTrue(TEXT("Frame stepping still works"), Press(EKeys::Right) && Workspace->PositionMs > 150);
				const auto Host = Workspace->PaneContent[int32(Pane::Timeline)];
				FWidgetPath DockedPath;
				FKeyEvent Play(EKeys::P, FModifierKeysState(), 0u, false, 0, 0);
				if (!FSlateApplication::Get().GeneratePathToWidgetUnchecked(Workspace->Timeline.ToSharedRef(), DockedPath))
				{
					return Finish(TEXT("Missing docked timeline path."));
				}
				Play.SetEventPath(DockedPath);
				Test->TestTrue(TEXT("Docked panel does not handle a workspace key twice"),
					!Host->OnPreviewKeyDown(Host->GetCachedGeometry(), Play).IsEventHandled() && !Workspace->bPlaying);
				const FWidgetPath OutsideWorkspace;
				Play.SetEventPath(OutsideWorkspace);
				Test->TestTrue(TEXT("Panel handles the remapped key when the workspace is absent from the path"),
					Host->OnPreviewKeyDown(Host->GetCachedGeometry(), Play).IsEventHandled() && Workspace->bPlaying);
				Workspace->bPlaying = false;
				Workspace->FocusPane(Pane::Source);
				break;
			}
			case 7:
			{
				FSlateApplication::Get().SetKeyboardFocus(Workspace->Source);
				Test->TestTrue(TEXT("Typing a remapped letter leaves playback alone"),
					Workspace->Source->HasKeyboardFocus() && !Press(EKeys::P) && !Workspace->bPlaying);
				const auto Other = SNew(SDskWorkspace);
				Test->TestFalse(TEXT("Other workspaces never inherit test preferences"),
					Other->Preferences.Find(EKeys::P) == EStudioCommand::Play);
				return Finish();
			}
			}
			return false;
		}

	private:
		TSharedPtr<SDockTab> Live(FName Id) const { return Workspace->PaneManager->FindExistingLiveTab(FTabId(Id)); }

		bool Foreground(FName Id) const
		{
			const auto Tab = Live(Id);
			return Tab && Tab->IsForeground();
		}

		bool Press(FKey Key, bool Repeat = false, bool Ctrl = false)
		{
			const FModifierKeysState Modifiers(false, false, Ctrl, false, false, false, false, false, false);
			return Workspace->OnPreviewKeyDown(Workspace->GetCachedGeometry(), FKeyEvent(Key, Modifiers, 0u, Repeat, 0, 0)).IsEventHandled();
		}

		bool ChangePlay(TSharedRef<SWidget> Root)
		{
			FChildren* Children = Root->GetChildren();
			if (Root->GetType() == TEXT("SStudioKeySelector"))
			{
				const auto Picker = StaticCastSharedRef<SInputKeySelector>(Root);
				if (Picker->GetSelectedKey().Key != EKeys::SpaceBar || !Children || Children->Num() != 1 ||
					Children->GetChildAt(0)->GetType() != TEXT("SButton")) { return false; }
				StaticCastSharedRef<SButton>(Children->GetChildAt(0))->SimulateClick();
				Picker->OnKeyUp(Picker->GetCachedGeometry(), FKeyEvent(EKeys::P, FModifierKeysState(), 0u, false, 0, 0));
				return Workspace->Preferences.Find(EKeys::P) == EStudioCommand::Play;
			}
			for (int32 I = 0; Children && I < Children->Num(); ++I)
			{
				if (ChangePlay(Children->GetChildAt(I))) { return true; }
			}
			return false;
		}

		void Capture(TSharedRef<SWidget> Widget, const TCHAR* Stage)
		{
			TArray<FColor> Pixels;
			FIntVector Size;
			if (!FSlateApplication::Get().TakeScreenshot(Widget, Pixels, Size) || Pixels.IsEmpty())
			{
				Test->AddError(TEXT("Cannot capture workspace. A rendering RHI is required."));
				return;
			}
			for (auto& Pixel : Pixels) { Pixel.A = 255; }
			TArray64<uint8> Data;
			FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Data);
			const auto Path = FPaths::ProjectSavedDir() / FString::Printf(TEXT("DreamSkillLayoutUI-%s-%s.png"), *Run, Stage);
			Test->TestTrue(TEXT("Saved layout screenshot"), !Data.IsEmpty() && FFileHelper::SaveArrayToFile(Data, *Path));
			Test->AddInfo(Path);
		}

		bool Finish(FString Error = {})
		{
			if (!Error.IsEmpty()) { Test->AddError(MoveTemp(Error)); }
			if (Settings) { Settings->RequestDestroyWindow(); }
			Workspace->ClosePanes();
			if (Window) { Window->RequestDestroyWindow(); }
			return true;
		}

		FAutomationTestBase* Test;
		TSharedPtr<SDskWorkspace> Workspace;
		TSharedPtr<SWindow> Window, Settings;
		FString Run = FGuid::NewGuid().ToString();
		uint64 LastFrame = 0;
		int32 Wait = 0, Step = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskLayoutUI, "DreamSkillLayoutUI.Workspace",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	bool FDskLayoutUI::RunTest(const FString&)
	{
		ADD_LATENT_AUTOMATION_COMMAND(FLayoutUICapture(this));
		return true;
	}
}
#endif
