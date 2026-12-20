// Copyright DreamMoon. All Rights Reserved.

#include "SDskRegisteredTracks.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "DreamSkillTrackRegistry.h"
#include "DreamSkillComponent.h"
#include "DreamSkillBackendRegistry.h"
#include "DskPublish.h"
#include "Components/PointLightComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Tests/AutomationCommon.h"
#include "Misc/ScopeExit.h"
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
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/SWindow.h"

namespace UE::DreamSkill::Editor
{
	class FTracksUICapture final : public IAutomationLatentCommand
	{
	public:
		explicit FTracksUICapture(FAutomationTestBase* InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			if (!Workspace)
			{
				if (!Register(1)) { return Finish(); }
				const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
				Workspace = SNew(SDskWorkspace);
				if (!Plugin || !Workspace->Open(Plugin->GetBaseDir() / TEXT("Examples/Tracks/Tracks.dsks"))
					|| !Workspace->Document->Valid()) { return Finish(TEXT("Cannot open the registered tracks example.")); }
				Original = Workspace->Document->Draft(File);
				Workspace->Select(TEXT("Strike.Swing"), 300);
				Workspace->FocusPane(SDskWorkspace::EPane::Registered);
				Panel = Workspace->Registered;
				if (!Panel->bReady || !Panel->SelectedTrack() || Panel->SelectedTrack()->Id != TEXT("Flash"))
				{
					return Finish(TEXT("Missing editable sample track. ") + Panel->Message);
				}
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
			auto& Lane = *Panel->Lanes;
			switch (Step++)
			{
			case -2:
				if (!Edit(TEXT("Track.Field.Radius"), TEXT("160cm")) || !Edit(TEXT("Track.Field.Count"), TEXT("4")) ||
					!Click(TEXT("Track.Apply")) || Panel->Pending()) { return Finish(TEXT("Pulse edit failed. ") + Panel->Message); }
				Workspace->Seek(350);
				break;
			case -1:
			{
				Capture(TEXT("Pulse"));
				if (!Test->TestTrue(TEXT("Same installed provider previews edited values"),
					Panel->Sample.Contains(TEXT("160.0 cm")) && Doc.Dirty() && Doc.MatchesDisk(File)) ||
					!RunPulse()) { return Finish(TEXT("Pulse integration failed")); }
				const FModifierKeysState Ctrl(false, false, true, false, false, false, false, false, false);
				Workspace->OnPreviewKeyDown(Workspace->GetCachedGeometry(), FKeyEvent(EKeys::Z, Ctrl, 0u, false, 0, 0));
				if (Doc.Dirty() || Doc.Draft(File) != Original) { return Finish(TEXT("Pulse undo failed")); }
				Workspace->Seek(300);
				break;
			}
			case 0:
				if (!Click(TEXT("Track.Add.StudioPulse.2")) || !Edit(TEXT("Track.Id"), TEXT("Echo"))
					|| !Edit(TEXT("Track.Field.Start"), TEXT("25%")) || !Edit(TEXT("Track.Field.End"), TEXT("@End"))
					|| !Edit(TEXT("Track.Field.Radius"), TEXT("80cm")) || !Edit(TEXT("Track.Field.Count"), TEXT("3")))
				{
					return Finish(TEXT("Cannot use generated property sheet. ") + Panel->Message);
				}
				break;
			case 1:
				Capture(TEXT("Create"));
				if (!Click(TEXT("Track.Apply")) || Lane.Rows.Num() != 2 || !Panel->SelectedTrack()
					|| Panel->SelectedTrack()->Id != TEXT("Echo") || Workspace->PositionMs != 250)
				{
					return Finish(TEXT("Failed to insert track. ") + Panel->Message);
				}
				AfterInsert = Doc.Draft(File);
				Test->TestTrue(TEXT("Inserted version and marker into the current draft only"), Doc.Dirty()
					&& Doc.MatchesDisk(File) && AfterInsert.Contains(TEXT("Version = 2")) && AfterInsert.Contains(TEXT("End = @End")));
				Test->TestTrue(TEXT("OnPreview was called on the inserted track"), Calls->Preview > 0 && Panel->Sample.Contains(TEXT("v1 / 250")));
				break;
			case 2:
			{
				const auto Geo = Lane.GetCachedGeometry();
				if (Geo.GetLocalSize().X < 240.f) { return Finish(TEXT("Registered lane has no geometry.")); }
				const float X = Lane.Left + (Geo.GetLocalSize().X - Lane.Left - Lane.Right) * .5f;
				const auto Point = Geo.LocalToAbsolute(FVector2f(X, Lane.Ruler + Lane.RowHeight * 1.5f));
				const TSet<FKey> Down{EKeys::LeftMouseButton};
				const FPointerEvent Pointer(0, Point, Point, Down, EKeys::LeftMouseButton, 0, FModifierKeysState());
				Lane.OnMouseButtonDown(Geo, Pointer);
				Lane.OnMouseButtonUp(Geo, Pointer);
				Test->TestTrue(TEXT("Slate click seeks the action and resamples the selected provider"),
					Workspace->PositionMs == 500 && Panel->Sample.Contains(TEXT("v1 / 500")));
				if (!Edit(TEXT("Track.Field.Radius"), TEXT("300cm")) || !Click(TEXT("Track.Apply"))) { return Finish(); }
				Test->TestTrue(TEXT("Rejected out-of-range value preserves source and pending input"),
					Panel->Pending() && !Panel->Message.IsEmpty() && Doc.Draft(File) == AfterInsert);
				if (!Edit(TEXT("Track.Field.Radius"), TEXT("90cm")) || !Edit(TEXT("Track.Field.Count"), TEXT("5"))
					|| !Click(TEXT("Track.Apply")) || Panel->Pending()) { return Finish(TEXT("Edit failed. ") + Panel->Message); }
				Test->TestTrue(TEXT("Batch changes preserve exact timing expressions"), Doc.Draft(File).Contains(TEXT("Start = 25%"))
					&& Doc.Draft(File).Contains(TEXT("End = @End")) && Doc.Draft(File).Contains(TEXT("Radius = 90cm"))
					&& Doc.Draft(File).Contains(TEXT("Count = 5")));
				if (!Click(TEXT("Track.Source"))) { return Finish(); }
				TArray<FString> Lines;
				Doc.Text().ParseIntoArrayLines(Lines, false);
				Test->TestTrue(TEXT("Reveal local declaration"), Workspace->ViewMode == SDskWorkspace::EView::Source
					&& Doc.Current() == File && Lines.IsValidIndex(Workspace->Caret - 1) && Lines[Workspace->Caret - 1].Contains(TEXT("Echo {")));
				break;
			}
			case 3:
				Capture(TEXT("Edit"));
				Workspace->Seek(1000);
				Test->TestFalse(TEXT("Exclusive End"), Panel->Sample.Contains(TEXT("v1 /")));
				Workspace->Seek(600);
				if (!Edit(TEXT("Track.Field.Count"), TEXT("6"))) { return Finish(); }
				BeforeUnload = Calls->Preview;
				if (!FDreamSkillTrackRegistry::Unregister(Token)) { return Finish(TEXT("Cannot unregister provider.")); }
				Token.Invalidate();
				Workspace->Seek(610);
				break;
			case 4:
				Test->TestTrue(TEXT("Provider lifetime ended, no stale output or catalog entry"),
					!Lifetime.IsValid() && Calls->Preview == BeforeUnload && !Panel->Sample.Contains(TEXT("v1 /"))
					&& !Find(Panel.ToSharedRef(), TEXT("Track.Add.StudioPulse.2")));
				if (!Register(2)) { return Finish(); }
				break;
			case 5:
				if (!Click(TEXT("Track.Apply"))) { return Finish(); }
				Test->TestTrue(TEXT("A stale edit cannot target a replacement provider"),
					!Panel->Message.IsEmpty() && Panel->Pending() && Doc.Draft(File).Contains(TEXT("Count = 5")));
				Panel->LoadSelection();
				Workspace->Seek(620);
				Test->TestTrue(TEXT("Same type/version reappears and dispatches only the new provider"),
					Panel->bReady && Panel->Sample.Contains(TEXT("v2 / 620")) && Find(Panel.ToSharedRef(), TEXT("Track.Add.StudioPulse.2")).IsValid());
				break;
			case 6:
			{
				Capture(TEXT("Reload"));
				const FModifierKeysState Ctrl(false, false, true, false, false, false, false, false, false);
				const FKeyEvent Undo(EKeys::Z, Ctrl, 0u, false, 0, 0);
				Workspace->OnPreviewKeyDown(Workspace->GetCachedGeometry(), Undo);
				Test->TestTrue(TEXT("One undo restores both fields"), Doc.Draft(File).Equals(AfterInsert, ESearchCase::CaseSensitive));
				Workspace->OnPreviewKeyDown(Workspace->GetCachedGeometry(), Undo);
				Test->TestTrue(TEXT("Another undo restores the exact original and one lane"),
					!Doc.Dirty() && Lane.Rows.Num() == 1 && Doc.Draft(File).Equals(Original, ESearchCase::CaseSensitive));
				return Finish();
			}
			}
			return false;
		}

	private:
		bool RunPulse()
		{
			FTestWorldWrapper Fixture;
			if (!Fixture.CreateTestWorld(EWorldType::Game) || !Fixture.BeginPlayInTestWorld())
			{
				Fixture.ForwardErrorMessages(Test); return false;
			}
			auto* Actor = Fixture.GetTestWorld()->SpawnActor<AActor>();
			if (!Actor) { return false; }
			auto* Host = NewObject<UDreamSkillComponent>(Actor);
			Host->RegisterComponent();
			Host->bAutoAdvance = false;
			ON_SCOPE_EXIT { Host->Unequip(); };
			UDreamSkillSet* Set = nullptr;
			TArray<Compiler::FIssue> Issues;
			FString Error;
			if (!Compiler::PublishSet(Workspace->Document->Set(), TEXT("/Game/DreamSkillTrackCheck"), false, Set, Issues) ||
				!FDreamSkillBackendRegistry::Equip(*Host, Set, Error) || !Host->Request(TEXT("Strike")).Committed() ||
				Actor->FindComponentByClass<UPointLightComponent>()) { return false; }
			const auto Handle = Host->Current();
			if (!Host->AdvanceTo(Handle, 350)) { return false; }
			auto* Light = Actor->FindComponentByClass<UPointLightComponent>();
			if (!Light || !Light->IsRegistered() || Light->AttenuationRadius != 160.f ||
				!FMath::IsNearlyEqual(Light->Intensity, float(800. * FMath::Square(FMath::Sin(UE_DOUBLE_PI * 4. * 250. / 700.))), .01f)) { return false; }
			const float Intensity = Light->Intensity;
			if (!Host->AdvanceTo(Handle, 800) || Actor->FindComponentByClass<UPointLightComponent>() ||
				!Host->Stop(Handle, false)) { return false; }
			Test->AddInfo(FString::Printf(TEXT("Pulse edited=160cm count=4 time=350 intensity=%.3f released=800"), Intensity));
			return true;
		}

		struct FCalls { int32 Runtime = 0, Preview = 0; };
		bool Register(int32 Generation)
		{
			FDreamSkillTrackSchema Schema;
			Schema.Type = TEXT("StudioPulse");
			Schema.Version = 2;
			Schema.bPreview = true;
			Schema.Label = TEXT("脉冲标记");
			auto& Radius = Schema.Fields.AddDefaulted_GetRef();
			Radius.Name = TEXT("Radius");
			Radius.Label = TEXT("半径");
			Radius.Type = EDreamSkillTrackFieldType::Centimeters;
			Radius.bRequired = Radius.bRanged = true;
			Radius.Min = 1;
			Radius.Max = 100;
			auto& Count = Schema.Fields.AddDefaulted_GetRef();
			Count.Name = TEXT("Count");
			Count.Label = TEXT("次数");
			Count.Type = EDreamSkillTrackFieldType::Integer;
			Count.DefaultValue = TEXT("1");
			auto GenerationRef = MakeShared<int32>(Generation);
			Lifetime = GenerationRef;
			FDreamSkillTrackCallbacks Callbacks;
			Callbacks.OnBegin = Callbacks.OnSample = Callbacks.OnEnd = [State = Calls](const FDreamSkillTrackContext&) { ++State->Runtime; };
			Callbacks.OnPreview = [State = Calls, GenerationRef](const FDreamSkillTrack& Row, int32 Ms)
			{
				++State->Preview;
				return FString::Printf(TEXT("v%d / %d ms    ·    半径 %g cm    ·    %g 次"), *GenerationRef, Ms,
					Row.Params.FindRef(TEXT("Radius")).Number, Row.Params.FindRef(TEXT("Count")).Number);
			};
			FString Error;
			Token = FDreamSkillTrackRegistry::Register(Schema, MoveTemp(Callbacks), Error);
			if (!Token.IsValid()) { Test->AddError(Error); }
			return Token.IsValid();
		}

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
			if (!Widget) { Test->AddError(TEXT("Missing button ") + Tag.ToString()); return false; }
			StaticCastSharedPtr<SButton>(Widget)->SimulateClick();
			return true;
		}

		bool Edit(FName Tag, FString Value)
		{
			const auto Widget = Find(Panel.ToSharedRef(), Tag);
			if (!Widget) { Test->AddError(TEXT("Missing input ") + Tag.ToString()); return false; }
			StaticCastSharedPtr<SEditableTextBox>(Widget)->SetText(FText::FromString(Value));
			return true;
		}

		void Capture(const TCHAR* Stage)
		{
			TArray<FColor> Pixels;
			FIntVector Size;
			if (!FSlateApplication::Get().TakeScreenshot(Workspace.ToSharedRef(), Pixels, Size) || Pixels.IsEmpty())
			{
				Test->AddError(TEXT("Cannot capture Slate workspace, rendering RHI required."));
				return;
			}
			Test->TestTrue(TEXT("Visible registered track pane"), Panel->GetCachedGeometry().GetLocalSize().X > 600);
			for (auto& Pixel : Pixels) { Pixel.A = 255; }
			TArray64<uint8> Bytes;
			FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Bytes);
			const auto Path = FPaths::ProjectSavedDir() / FString::Printf(TEXT("DreamSkillTracksUI-%s-%s.png"), *Run, Stage);
			Test->TestTrue(TEXT("Saved native workspace screenshot"), !Bytes.IsEmpty() && FFileHelper::SaveArrayToFile(Bytes, *Path));
			Test->AddInfo(Path);
		}

		bool Finish(FString Error = {})
		{
			if (!Error.IsEmpty()) { Test->AddError(MoveTemp(Error)); }
			if (Workspace) { Workspace->ClosePanes(); }
			if (Window) { Window->RequestDestroyWindow(); }
			if (Token.IsValid()) { FDreamSkillTrackRegistry::Unregister(Token); Token.Invalidate(); }
			Test->TestEqual(TEXT("No runtime callback during editor use"), Calls->Runtime, 0);
			return true;
		}

		FAutomationTestBase* Test;
		TSharedPtr<SWindow> Window;
		TSharedPtr<SDskWorkspace> Workspace;
		TSharedPtr<SDskRegisteredTracks> Panel;
		TSharedRef<FCalls> Calls = MakeShared<FCalls>();
		TWeakPtr<int32> Lifetime;
		FGuid Token;
		FString Run = FGuid::NewGuid().ToString(), File = TEXT("PulseStrike.dsk"), Original, AfterInsert;
		uint64 LastFrame = 0;
		int32 Wait = 0, Step = -2, BeforeUnload = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskTracksUI, "DreamSkillTracksUI.Workspace",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	bool FDskTracksUI::RunTest(const FString&)
	{
		ADD_LATENT_AUTOMATION_COMMAND(FTracksUICapture(this));
		return true;
	}
}
#endif
