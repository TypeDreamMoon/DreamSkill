// Copyright DreamMoon. All Rights Reserved.

#include "SDskDiagnostics.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "SDskWorkspace.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Interfaces/IPluginManager.h"
#include "Layout/Children.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SWindow.h"

namespace UE::DreamSkill::Editor
{
	class FDiagnosticsUICapture final : public IAutomationLatentCommand
	{
	public:
		explicit FDiagnosticsUICapture(FAutomationTestBase* InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			if (!Workspace)
			{
				const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
				Workspace = SNew(SDskWorkspace);
				if (!Plugin || !Workspace->Open(Plugin->GetBaseDir() / TEXT("Examples/Training/Training.dsks"))
					|| !Workspace->Document->Valid() || !Workspace->Document->Select(File)) { return Finish(TEXT("Training unavailable")); }
				Panel = Workspace->Diagnostics;
				Original = Workspace->Document->Text();
				Workspace->Document->Edit(Original.Replace(TEXT("Skill Footwork"), TEXT("Skill WrongName")));
				Broken = Workspace->Document->Text();
				Workspace->Refresh();
				Workspace->FocusPane(SDskWorkspace::EPane::Diagnostics);
				Window = SNew(SWindow).Title(INVTEXT("DreamSkill Workspace")).ClientSize(FVector2D(1440, 900))
					.SupportsMaximize(false).SupportsMinimize(false)[Workspace.ToSharedRef()];
				FSlateApplication::Get().AddWindow(Window.ToSharedRef());
				return false;
			}
			if (LastFrame == GFrameCounter) { return false; }
			LastFrame = GFrameCounter;
			if (++Wait < 5) { return false; }
			Wait = 0;
			auto& Doc = *Workspace->Document;
			switch (Step++)
			{
			case 0:
				if (Doc.Valid() || !Click(TEXT("Diagnostics.Source")) || Workspace->ViewMode != SDskWorkspace::EView::Source
					|| Doc.Current() != File || Workspace->Caret != 1) { return Finish(TEXT("Unable to navigate to declaration")); }
				break;
			case 1:
				Capture(TEXT("Declaration"));
				if (!Click(TEXT("Diagnostics.Repair")) || !Doc.Valid() || Doc.Text() != Original || !Doc.MatchesDisk(File))
				{
					return Finish(TEXT("Declaration repair did not restore the working copy"));
				}
				Workspace->TemplateReferences.Add(TEXT("__Mesh"), FSoftObjectPath(TEXT("/Game/DSKMissing/Absent.Absent")));
				Panel->Refresh();
				break;
			case 2:
				Capture(TEXT("Dependencies"));
				if (!Panel->Rows.ContainsByPredicate([](const Audit::FRow& Row)
				{
					return Row.Group == Audit::EGroup::Preview && Row.Level == Audit::ELevel::Warning && Row.Title.Contains(TEXT("Absent"));
				}) || !Click(FName(*FString::Printf(TEXT("Diagnostics.Filter.%d"), int32(Audit::EGroup::Project)))))
				{
					return Finish(TEXT("Missing preview or project filter"));
				}
				break;
			case 3:
				Capture(TEXT("Bindings"));
				if (Panel->Current != Audit::EGroup::Project || !Click(TEXT("Diagnostics.Source"))
					|| Workspace->ViewMode != SDskWorkspace::EView::Source || Doc.Current() != File || Workspace->Caret != 4)
				{
					return Finish(TEXT("Filtered link did not navigate to GA_DreamSkill"));
				}
				Workspace->TemplateReferences.Reset();
				if (!Click(TEXT("Diagnostics.Filter.0"))) { return Finish(TEXT("Missing all filter")); }
				Undo();
				if (Doc.Valid() || Doc.Text() != Broken) { return Finish(TEXT("Ctrl+Z did not undo just the repair")); }
				break;
			case 4:
				if (!Find(Panel.ToSharedRef(), TEXT("Diagnostics.Repair"))) { return Finish(TEXT("Diagnostic did not refresh on undo")); }
				Undo();
				if (!Doc.Valid() || Doc.Dirty() || Doc.Text() != Original || !Doc.MatchesDisk(File)) { return Finish(TEXT("Source did not round trip")); }
				return Finish();
			}
			return false;
		}

	private:
		static TSharedPtr<SWidget> Find(TSharedRef<SWidget> Root, FName Tag)
		{
			if (Root->GetTag() == Tag) { return Root; }
			auto* Children = Root->GetChildren();
			for (int32 I = 0; Children && I < Children->Num(); ++I)
			{
				if (auto Result = Find(Children->GetChildAt(I), Tag)) { return Result; }
			}
			return {};
		}

		bool Click(FName Tag)
		{
			const auto Widget = Find(Panel.ToSharedRef(), Tag);
			if (!Widget) { Test->AddError(TEXT("Missing control ") + Tag.ToString()); return false; }
			StaticCastSharedPtr<SButton>(Widget)->SimulateClick();
			return true;
		}

		void Undo()
		{
			FSlateApplication::Get().SetKeyboardFocus(Find(Panel.ToSharedRef(), TEXT("Diagnostics.Filter.0")));
			const FModifierKeysState Ctrl(false, false, true, false, false, false, false, false, false);
			Workspace->OnPreviewKeyDown(Workspace->GetCachedGeometry(), FKeyEvent(EKeys::Z, Ctrl, 0u, false, 0, 0));
		}

		void Capture(const TCHAR* Stage)
		{
			TArray<FColor> Pixels;
			FIntVector Size = FIntVector::ZeroValue;
			const auto Extent = Panel->GetCachedGeometry().GetLocalSize();
			if (Extent.X < 600 || Extent.Y < 120 || !FSlateApplication::Get().TakeScreenshot(Workspace.ToSharedRef(), Pixels, Size) || Pixels.IsEmpty())
			{
				Test->AddError(TEXT("A visible diagnostics panel and rendering RHI are required"));
				return;
			}
			for (auto& Pixel : Pixels) { Pixel.A = 255; }
			TArray64<uint8> Bytes;
			FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Bytes);
			const auto Path = FPaths::ProjectSavedDir() / FString::Printf(TEXT("DreamSkillDiagnosticsUI-%s-%s.png"), *Run, Stage);
			Test->TestTrue(TEXT("Saved workspace screenshot"), !Bytes.IsEmpty() && FFileHelper::SaveArrayToFile(Bytes, *Path));
			Test->AddInfo(Path);
		}

		bool Finish(FString Message = {})
		{
			if (!Message.IsEmpty()) { Test->AddError(MoveTemp(Message)); }
			if (Workspace) { Workspace->ClosePanes(); }
			if (Window) { Window->RequestDestroyWindow(); }
			return true;
		}

		FAutomationTestBase* Test;
		TSharedPtr<SWindow> Window;
		TSharedPtr<SDskWorkspace> Workspace;
		TSharedPtr<SDskDiagnostics> Panel;
		FString Run = FGuid::NewGuid().ToString(), File = TEXT("Footwork.dsk"), Original, Broken;
		uint64 LastFrame = 0;
		int32 Wait = 0, Step = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskDiagnosticsUI, "DreamSkillDiagnosticsUI.Workspace",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	bool FDskDiagnosticsUI::RunTest(const FString&)
	{
		ADD_LATENT_AUTOMATION_COMMAND(FDiagnosticsUICapture(this));
		return true;
	}
}
#endif
