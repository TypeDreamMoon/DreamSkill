// Copyright DreamMoon. All Rights Reserved.

#include "DreamCourt.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillCompiler.h"
#include "DreamSkillPresentationComponent.h"
#include "DreamSkillScenePreview.h"
#include "Editor.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Widgets/SWindow.h"

namespace UE::GlassCourt::Tests
{
	class FCheckPreview final : public IAutomationLatentCommand
	{
	public:
		FCheckPreview(FAutomationTestBase* InTest, ULevelEditorPlaySettings* InTicket, const FString& InFingerprint)
			: Test(InTest), Ticket(InTicket), EditorWorld(GEditor->GetEditorWorldContext().World()), Fingerprint(InFingerprint)
		{
			FParse::Value(FCommandLine::Get(), TEXT("DreamSkillGPUTier="), Tier);
			if (Tier.IsEmpty()) { Tier = TEXT("Full"); }
		}

		bool Update() override
		{
			const double Now = FPlatformTime::Seconds();
			if (bEnding)
			{
				if (GEditor->IsPlaySessionInProgress() && Now < Deadline) { return false; }
				Test->TestFalse(TEXT("Preview PIE stopped"), GEditor->IsPlaySessionInProgress());
				Test->TestTrue(TEXT("Original editor world retained"), EditorWorld.IsValid() && GEditor->GetEditorWorldContext().World() == EditorWorld.Get());
				return true;
			}
			const auto Session = GEditor->GetPlayInEditorSessionInfo();
			if (!Session.IsSet())
			{
				if (Now < Deadline && GEditor->IsPlaySessionRequestQueued()) { return false; }
				Test->AddError(TEXT("PIE did not start or was closed before the preview completed."));
				return true;
			}
			if (!Ticket.IsValid() || Session->OriginalRequestParams.EditorPlaySettings.Get() != Ticket.Get())
			{
				Test->AddError(TEXT("A different PIE session is running. Leaving it untouched."));
				return true;
			}
			if (Now >= Deadline) { Test->AddError(TEXT("Timed out waiting for Zenith.")); return Stop(); }
			UWorld* World = GEditor->PlayWorld;
			if (!World || !World->HasBegunPlay()) { return false; }
			auto* Arena = World->GetAuthGameMode<ADreamCourtMode>();
			if (!Arena || !Arena->bReady || !Arena->PreviewSet || Arena->PreviewSet != Arena->Hero->Set ||
				!Arena->PreviewSet->HasAnyFlags(RF_Transient) || Arena->PreviewSet->Fingerprint != Fingerprint)
			{
				Test->AddError(TEXT("The PIE world did not equip the transient draft."));
				return Stop();
			}
			const auto Space = Arena->Hero->Show->SpaceStatus(Arena->PC);
			const bool bField = Tier == TEXT("Field"), bLate = Tier == TEXT("Late");
			const bool bExpectedFallback = bField || bLate;
			if (Space.bFallback && !bExpectedFallback)
			{
				Test->AddError(TEXT("Unexpected Realm fallback: ") + Space.Reason);
				return Stop();
			}
			if (Arena->Hero->Move == TEXT("Ultimate"))
			{
				bCast = true;
				if (bExpectedFallback && !bCaptured && Space.bFallback && Arena->Hero->Local >= 1000.f)
				{
					bCaptured = true;
					Capture(World->GetGameViewport());
				}
				if (Space.bShown && Space.bTaken && Space.bRealmDirector && Space.Captures > 1 && Space.Bytes > 0)
				{
					bSawRealm = true;
					MaxLights = FMath::Max(MaxLights, Arena->Hero->Show->EffectStatus(Arena->PC).Lights);
					if (!bCaptured && Arena->Hero->Local >= 1000.f)
					{
						bCaptured = true;
						Capture(World->GetGameViewport());
					}
				}
				return false;
			}
			if (!bCast && Arena->PreviewDelay >= 0) { return false; }
			const auto Pool = Arena->StageBudget ? Arena->StageBudget->Snapshot() : FDreamSkillSpaceBudgetStats{};
			Test->TestTrue(TEXT("Released all output reservations"), Arena->StageBudget && !Pool.Active && !Pool.UsedBytes &&
				Space.bReleased && !Space.bShown && !Space.Bytes && !Space.ReservedBytes);
			if (bExpectedFallback)
			{
				Test->TestTrue(TEXT("The host remains visible without a late overlay"), !bSawRealm && bCaptured && Space.bFallback &&
					Space.bBudgetDenied == bField && Space.bTimedOut == bLate && !Space.Shows && !Space.Hides &&
					Pool.Denied == int32(bField) && Pool.TimedOut == int32(bLate));
			}
			else
			{
				Test->TestTrue(TEXT("Rendered an independent camera and read back the PIE window"), bSawRealm && bCaptured);
				Test->TestTrue(TEXT("One matched handoff, no live view or render target"),
					Space.Shows == 1 && Space.Hides == 1 && Space.bMatched && Space.ShowAtMs >= 560 && Space.ShowAtMs < 2610);
				if (Tier != TEXT("Auto")) { Test->TestTrue(TEXT("Requested output tier"), Space.bLowBudget == (Tier == TEXT("Low"))); }
				const int64 ExpectedBytes = Space.bLowBudget ? 1440000 : 5760000;
				Test->TestTrue(TEXT("One sized BGRA8 output per budget"), Space.PeakBytes == ExpectedBytes && Pool.PeakBytes == ExpectedBytes);
				if (FParse::Param(FCommandLine::Get(), TEXT("DreamSkillBudgetEffects")))
				{
					Test->TestTrue(TEXT("The actual light count follows the reduced effect policy"), MaxLights == (Space.bLowBudget ? 0 : 2));
				}
			}
			UE_LOG(LogTemp, Display, TEXT("DSKSPACE tier=%s reason=%s peak=%lld reduced=%d denied=%d late=%d reserved=%lld readyMs=%.3f showAtMs=%d lights=%d"),
				*Tier, *Space.BudgetReason.ToString(), Pool.PeakBytes, Pool.Reduced, Pool.Denied, Pool.TimedOut,
				Pool.UsedBytes, Space.ReadyMs, Space.ShowAtMs, MaxLights);
			Test->TestTrue(TEXT("Host resolves the hit once and regains control"),
				Arena->Events.FindRef(TEXT("NovaHit")) == 1 && !Arena->PC->IsMoveInputIgnored() &&
				!Arena->PC->IsLookInputIgnored() && Arena->PC->GetViewTarget() == Arena->Hero);
			UE_LOG(LogTemp, Display, TEXT("DSKPREVIEW shows=%d hides=%d captures=%d matched=%d bytes=%lld hits=%d"),
				Space.Shows, Space.Hides, Space.Captures, int32(Space.bMatched), Space.Bytes, Arena->Events.FindRef(TEXT("NovaHit")));
			return Stop();
		}

	private:
		void Capture(UGameViewportClient* Client)
		{
			const auto Window = Client ? Client->GetWindow() : nullptr;
			TArray<FColor> Pixels;
			FIntVector Size = FIntVector::ZeroValue;
			if (!Window || !FSlateApplication::Get().TakeScreenshot(Window.ToSharedRef(), Pixels, Size) || Pixels.IsEmpty())
			{
				Test->AddError(TEXT("No rendered PIE window."));
				return;
			}
			for (auto& Pixel : Pixels) { Pixel.A = 255; }
			TArray64<uint8> Bytes;
			FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Bytes);
			const auto Path = FPaths::ProjectSavedDir() / FString::Printf(TEXT("DreamSkill-Prism-%s.png"), *FGuid::NewGuid().ToString());
			Test->TestTrue(TEXT("Saved PIE frame"), !Bytes.IsEmpty() && FFileHelper::SaveArrayToFile(Bytes, *Path));
			UE_LOG(LogTemp, Display, TEXT("DSKPREVIEW image=%s"), *Path);
		}

		bool Stop()
		{
			bEnding = true;
			Deadline = FPlatformTime::Seconds() + 30.;
			GEditor->RequestEndPlayMap();
			return false;
		}

		FAutomationTestBase* Test;
		TWeakObjectPtr<ULevelEditorPlaySettings> Ticket;
		TWeakObjectPtr<UWorld> EditorWorld;
		FString Fingerprint, Tier;
		int32 MaxLights = 0;
		double Deadline = FPlatformTime::Seconds() + 90.;
		bool bCast = false, bSawRealm = false, bCaptured = false, bEnding = false;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCourtScenePreviewTest, "DreamSkillPIE.ScenePreview",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FCourtScenePreviewTest::RunTest(const FString&)
	{
		using namespace UE::DreamSkill;
		if (!FParse::Param(FCommandLine::Get(), TEXT("DreamSkillRealmPIE")))
		{
			AddInfo(TEXT("Opt in with -DreamSkillRealmPIE -DreamSkillRealmSample=<CourtBlade.dsks or CourtLance.dsks>."));
			return true;
		}
		FString Source;
		if (!GEditor || GEditor->IsPlaySessionInProgress() || !FParse::Value(FCommandLine::Get(), TEXT("DreamSkillRealmSample="), Source))
		{
			AddError(TEXT("Need a dedicated idle editor and a Glass Court sample path."));
			return false;
		}
		Compiler::FCompiledSet Draft;
		TArray<Compiler::FIssue> Issues;
		const bool bBudgetEffects = FParse::Param(FCommandLine::Get(), TEXT("DreamSkillBudgetEffects"));
		// Exercise authored budget filtering without modifying the example or its generated assets.
		int32 Flags = 0;
		const auto Read = [&](const FString& Path, FString& Text)
		{
			if (!FFileHelper::LoadFileToString(Text, *Path)) { return false; }
			if (bBudgetEffects && FPaths::GetCleanFilename(Path) == TEXT("Zenith.dsk"))
			{
				Flags += Text.ReplaceInline(TEXT("Kind = Light"), TEXT("Kind = Light\n                Budget = false"), ESearchCase::CaseSensitive);
			}
			return true;
		};
		if (!Compiler::CompileDraft(Source, Read, Draft, Issues))
		{
			AddError(Issues.IsEmpty() ? FString(TEXT("Cannot compile the sample")) : Issues[0].Diagnostic.Message);
			return false;
		}
		if (bBudgetEffects && !TestEqual(TEXT("Both lights opt out of the reduced tier"), Flags, 2)) { return false; }
		TestFalse(TEXT("Other actions have no Prism host"), UE::DreamSkill::Editor::SupportsScenePreview(Draft.SetId, TEXT("Air.Cast")));
		FString Message;
		if (!UE::DreamSkill::Editor::LaunchScenePreview(Draft, TEXT("Ultimate.Cast"), Message))
		{
			AddError(Message);
			return false;
		}
		const auto Request = GEditor->GetPlaySessionRequest();
		if (!TestTrue(TEXT("PIE window queued"), Request.IsSet())) { return false; }
		TestFalse(TEXT("Second launch rejected while first is queued"), UE::DreamSkill::Editor::LaunchScenePreview(Draft, TEXT("Ultimate.Cast"), Message));
		ADD_LATENT_AUTOMATION_COMMAND(FCheckPreview(this, Request->EditorPlaySettings.Get(), Draft.Fingerprint));
		return true;
	}
}
#endif
