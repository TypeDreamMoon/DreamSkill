// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"

#if WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
#include "SDskPreview.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/GenericCommands.h"
#include "Framework/Commands/UICommandList.h"
#include "IDetailsView.h"
#include "IStructureDetailsView.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SWindow.h"

namespace UE::DreamSkill::Editor::Tests
{
	class FCourtFrame final : public IAutomationLatentCommand
	{
	public:
		FCourtFrame(FAutomationTestBase* InTest, TSharedRef<SDskWorkspace> Panel)
			: Test(InTest), Start(GFrameCounter)
		{
			Window = SNew(SWindow).Title(INVTEXT("DreamSkill  ·  Glass Court")).ClientSize(FVector2D(1640, 940))[Panel];
			FSlateApplication::Get().AddWindow(Window.ToSharedRef());
		}

		virtual bool Update() override
		{
			if (GFrameCounter < Start + 18) { return false; }
			TArray<FColor> Pixels;
			FIntVector Size;
			if (FSlateApplication::Get().TakeScreenshot(Window.ToSharedRef(), Pixels, Size) && !Pixels.IsEmpty())
			{
				for (auto& Pixel : Pixels) { Pixel.A = 255; }
				TArray64<uint8> Data;
				FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Data);
				const FString Path = FPaths::ProjectSavedDir() / (TEXT("DreamSkill-CourtUI-") + FGuid::NewGuid().ToString() + TEXT(".png"));
				Test->TestTrue(TEXT("Store rendered workspace"), !Data.IsEmpty() && FFileHelper::SaveArrayToFile(Data, *Path));
				Test->AddInfo(Path);
			}
			else { Test->AddError(TEXT("Cannot capture the Glass Court workspace")); }
			Window->RequestDestroyWindow();
			return true;
		}
	private:
		FAutomationTestBase* Test;
		uint64 Start;
		TSharedPtr<SWindow> Window;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCourtWorkspace, "DreamSkill.Editor.Workspace.CourtSourceAndPanels",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

	bool FCourtWorkspace::RunTest(const FString&)
	{
		const auto Panel = SNew(SDskWorkspace);
		using EPane = SDskWorkspace::EPane;
		bool bCapture = false;
		ON_SCOPE_EXIT { if (!bCapture) { Panel->ClosePanes(); } };
		if (!TestTrue(TEXT("Open Lyra at charge"), Panel->OpenCourt(false) && Panel->Selected == TEXT("Ultimate.Cast")
			&& Panel->PositionMs == 1450 && Panel->Preview->PreviewBody() && Panel->Preview->PreviewWeapon())) { return false; }
		auto& Doc = *Panel->Document;
		const auto Asset = TStrongObjectPtr<UDreamSkillSet>(NewObject<UDreamSkillSet>());
		Asset->SetId = Doc.Set().SetId;
		Asset->SourceFile = Doc.Set().SourceFile;
		Asset->Fingerprint = Doc.Set().Fingerprint;
		const auto Before = Doc.SessionId();
		Doc.Edit(Doc.Text() + TEXT("\n"));
		Panel->OpenCompiledSet(*Asset);
		TestTrue(TEXT("Opening the same asset preserves draft"), Doc.SessionId() == Before && Doc.Dirty());
		TestTrue(TEXT("Native undo returns to clean source"), Panel->Commands->TryExecuteAction(FGenericCommands::Get().Undo.ToSharedRef())
			&& !Doc.Dirty());
		if (!TestTrue(TEXT("Switch to Sol"), Panel->OpenCourt(true) && Doc.Set().SetId == TEXT("CourtLance"))) { return false; }
		Panel->FocusPane(EPane::Compiled);
		TestTrue(TEXT("Read-only native inspection"), Panel->CompiledDetails.IsValid() &&
			!Panel->CompiledDetails->GetDetailsView()->IsPropertyEditingEnabled());
		Panel->FocusPane(EPane::LiveDebugger);
		TestTrue(TEXT("PIE inspector docked"), Panel->PaneManager->FindExistingLiveTab(FTabId("DreamSkill.LiveDebugger")).IsValid());
		Panel->OpenCompiledSet(*Asset);
		TestEqual(TEXT("Project source resolves to correct loadout"), Doc.Set().SetId, FName(TEXT("CourtBlade")));
		Panel->OpenBookmark({ Doc.Root() / Doc.EntryFile(), TEXT("Ultimate.Cast"), 99999 });
		TestEqual(TEXT("Bookmarks clamp to edited durations"), Panel->PositionMs, 3300);
		TestTrue(TEXT("Navigation never alters source"), !Doc.Dirty() && !Panel->bPersistPanes);
		if (FParse::Param(FCommandLine::Get(), TEXT("DreamSkillCourtCapture")) && Panel->OpenCourt(false))
		{
			bCapture = true;
			ADD_LATENT_AUTOMATION_COMMAND(FCourtFrame(this, Panel));
		}
		return !HasAnyErrors();
	}
}
#endif
