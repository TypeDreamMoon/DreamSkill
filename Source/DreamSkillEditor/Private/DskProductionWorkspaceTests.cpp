// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "SDskContentAudit.h"
#include "SDskLoadoutPanel.h"
#include "SDskVariantPanel.h"
#include "DskVariantNumbers.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "SDskPreview.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/SWindow.h"

namespace UE::DreamSkill::Editor::Tests
{
	class FReviewFrames final : public IAutomationLatentCommand
	{
	public:
		using FAdvance = TFunction<FString(int32)>;
		FReviewFrames(FAutomationTestBase* InTest, TSharedRef<SDskWorkspace> Panel, FAdvance InAdvance)
			: Test(InTest), Advance(MoveTemp(InAdvance)), Run(FGuid::NewGuid().ToString())
		{
			Window = SNew(SWindow).Title(INVTEXT("DreamSkill")).ClientSize(FVector2D(1810, 1030))[Panel];
			FSlateApplication::Get().AddWindow(Window.ToSharedRef());
			Start = GFrameCounter;
			Caption = Advance(0);
		}
		virtual bool Update() override
		{
			if (GFrameCounter - Start < 14) { return false; }
			TArray<FColor> Pixels;
			FIntVector Size;
			if (FSlateApplication::Get().TakeScreenshot(Window.ToSharedRef(), Pixels, Size) && !Pixels.IsEmpty())
			{
				for (auto& P : Pixels) { P.A = 255; }
				TArray64<uint8> Png;
				FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Png);
				const FString Path = FPaths::ProjectSavedDir() / TEXT("Skill-") + Run + TEXT("-") + Caption + TEXT(".png");
				Test->TestTrue(TEXT("Captured review panel"), !Png.IsEmpty() && FFileHelper::SaveArrayToFile(Png, *Path));
				Test->AddInfo(Path);
			}
			else { Test->AddError(TEXT("Cannot capture the production workspace.")); }
			Start = GFrameCounter;
			Caption = Advance(++Index);
			if (!Caption.IsEmpty()) { return false; }
			Window->RequestDestroyWindow();
			return true;
		}
	private:
		FAutomationTestBase* Test;
		FAdvance Advance;
		FString Run, Caption;
		TSharedPtr<SWindow> Window;
		uint64 Start = 0;
		int32 Index = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProductionWorkspace, "DreamSkill.Editor.Workspace.Production",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

	bool FProductionWorkspace::RunTest(const FString&)
	{
		const auto Panel = SNew(SDskWorkspace);
		using EPane = SDskWorkspace::EPane;
		using EMode = SDskContentAudit::EMode;
		const auto& Review = Panel->AuditPanel;
		auto& Doc = *Panel->Document;
		bool bCapture = false;
		ON_SCOPE_EXIT { if (!bCapture) { Panel->ClosePanes(); } };
		if (!TestTrue(TEXT("Bundled production loadouts open and preflight"), Panel->OpenProductionExample())) { return false; }
		TestTrue(TEXT("No generated files or edits on open"), !Panel->ProductionPending() && !Doc.Dirty());
		TestTrue(TEXT("Armory dock created"), Panel->PaneManager->FindExistingLiveTab(FTabId("DreamSkill.Loadouts")).IsValid());
		Panel->FocusPane(EPane::Variant);
		TestTrue(TEXT("Variant dock created"), Panel->PaneManager->FindExistingLiveTab(FTabId("DreamSkill.Variant")).IsValid());
		Panel->ReviewSources(false);
		TestTrue(TEXT("Three entry points and both test cases on both weapons"), Review->Audit.Passed() &&
			Review->Audit.Entries.Num() == 3 && Review->Audit.PassedCases == 4);
		Review->Impact(TEXT("ScoutTiming.dskl"));
		TestEqual(TEXT("Shared changes reach both variants"), Review->Rows.Num(), 2);
		Panel->Reveal(TEXT("Thrust.dsk"), 3, 8);
		Panel->ReviewSources(true);
		TestTrue(TEXT("Caret lookup follows the skill declaration"), Review->Location.File == TEXT("Thrust.dsk")
			&& Review->Rows.Num() > 1);
		Review->Switch(EMode::References);
		Review->Search->SetText(INVTEXT("ScoutTiming"));
		TestTrue(TEXT("Shared library is reachable"), Review->Rows.Num() > 0);
		const auto Before = Doc.SessionId();
		Review->Navigate({TEXT("ScoutTiming.dskl"), 3, 4, 1}, TEXT("ScoutQuick.dsks"));
		TestTrue(TEXT("Source jump keeps working copy"), Doc.Current() == TEXT("ScoutTiming.dskl") && Panel->Caret == 3 && Doc.SessionId() == Before);
		const auto Source = Doc.Text();
		Doc.Edit(Source + TEXT("\n// draft"));
		Review->InspectCurrent(false);
		TestTrue(TEXT("Review uses drafts without saving"), Review->Snapshot.Drafts.Contains(TEXT("ScoutTiming.dskl"))
			&& Review->Audit.Passed() && Doc.Dirty() && Doc.MatchesDisk(Doc.Current()));
		Doc.Undo();
		Review->Navigate({TEXT("ScoutLong.dsks"), 1, 1, 1}, TEXT("ScoutLong.dsks"));
		TestTrue(TEXT("Cross-set jump to the other entry"), Doc.EntryFile() == TEXT("ScoutLong.dsks") && !Doc.Dirty());

		if (FParse::Param(FCommandLine::Get(), TEXT("DreamSkillProductionCapture")))
		{
			FString Path, Manifest, Action, Query;
			FParse::Value(FCommandLine::Get(), TEXT("DreamSkillProductionEntry="), Path);
			FParse::Value(FCommandLine::Get(), TEXT("DreamSkillProductionManifest="), Manifest);
			FParse::Value(FCommandLine::Get(), TEXT("DreamSkillProductionAction="), Action);
			FParse::Value(FCommandLine::Get(), TEXT("DreamSkillProductionQuery="), Query);
			if (Path.IsEmpty()) { if (!Panel->OpenProductionExample()) { return false; } }
			else
			{
				if (!Panel->Open(Path) || !Doc.Valid() || !Panel->LoadoutPanel->OpenManifest(Manifest)
					|| !Panel->LoadoutPanel->Review() || !Doc.FindAction(FName(*Action)))
				{
					AddError(TEXT("Cannot open the supplied production capture inputs."));
					return false;
				}
				Panel->Select(FName(*Action), 0);
			}
			Panel->ReviewSources(false);
			if (!TestTrue(TEXT("Captured source snapshot passed"), Review->Audit.Passed())) { return false; }
			if (FParse::Param(FCommandLine::Get(), TEXT("DreamSkillRequireMesh")) && !TestNotNull(TEXT("Profile has a body"), Panel->Preview->PreviewBody())) { return false; }
			if (FParse::Param(FCommandLine::Get(), TEXT("DreamSkillRequireReferencePose")) &&
				!TestTrue(TEXT("Unbound attack uses the character reference without adding an action binding"),
					Panel->Preview->ShowingReferencePose() && !Panel->Preview->PreviewProfile().ReferencePose.IsNull()))
			{
				return false;
			}
			const auto ChangePane = [this, Panel, Query](int32 Index) -> FString
			{
				switch (Index)
				{
				case 0: Panel->FocusPane(EPane::Timeline); Panel->FocusPane(EPane::Loadouts); return TEXT("Loadouts");
				case 1:
				{
					Panel->FocusPane(EPane::Variant);
					const auto& Variant = Panel->Variants;
					Variant->ReadSelection();
					if (!Variant->Base.Members.IsValidIndex(Variant->Current))
					{
						AddError(TEXT("No editable member in the selected production sample."));
						return TEXT("Variant");
					}
					Variant->ToggleMember(Variant->Current, true);
					const auto& Member = Variant->Base.Members[Variant->Current];
					FString Value = Member.Value;
					for (const auto& Number : Variants::Numbers(Member, Value))
					{
						if (Number.Name != TEXT("Duration") || Number.Unit != TEXT("ms")) { continue; }
						FString Error;
						if (Variants::SetDigits(Member, Value, Number, FString::FromInt(FCString::Atoi(*Number.Digits) + 30), Error))
						{
							Variant->Editor->SetText(FText::FromString(Value));
						}
						else { AddError(Error); }
						break;
					}
					Variant->Preview();
					TestTrue(TEXT("Reviewed change remains a draft"), Variant->Plan.Ready() && Variant->HasPending()
						&& !Panel->Document->Dirty() && !Variant->Plan.Review().IsEmpty());
					return TEXT("Variant");
				}
				case 2:
					Panel->Variants->ResetDraft();
					Panel->FocusPane(EPane::Preview);
					Panel->FocusPane(EPane::Audit);
					Panel->AuditPanel->Switch(EMode::References);
					Panel->AuditPanel->Search->SetText(FText::FromString(Query.IsEmpty() ? TEXT("Thrust") : Query));
					return TEXT("References");
				case 3: Panel->AuditPanel->Switch(EMode::Sets); return TEXT("Audit");
				default: Panel->ClosePanes(); return {};
				}
			};
			bCapture = true;
			ADD_LATENT_AUTOMATION_COMMAND(FReviewFrames(this, Panel, ChangePane));
		}
		return !HasAnyErrors();
	}
}
#endif
