// Copyright DreamMoon. All Rights Reserved.

#include "SDskBatch.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "Interfaces/IPluginManager.h"
#include "Layout/Children.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::DreamSkill::Editor
{
	class FBatchUICapture final : public IAutomationLatentCommand
	{
	public:
		explicit FBatchUICapture(FAutomationTestBase* InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			if (!Panel)
			{
				const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
				FString Error;
				if (!Plugin || !Doc->Open(Plugin->GetBaseDir() / TEXT("Examples/Sandbox/Sandbox.dsks"), Error) || !Doc->Valid())
				{
					return Finish(TEXT("Cannot load Sandbox."));
				}
				const FString File = TEXT("GuardStrike.dsk");
				if (!Doc->ApplyDraft(File, Doc->Draft(File).Replace(TEXT("detect Edge"),
					TEXT("detect Edge\n            combo\n                50ms..150ms window Link\n")
					TEXT("            cancel\n                150ms..250ms window Roll")), Error)) { return Finish(Error); }
				Before = Doc->Set().Fingerprint;
				Panel = SNew(SDskBatch).OnChanged_Lambda([this](FName State) { Changed = State; });
				Panel->Refresh(Doc, TEXT("Strike.Swing"));
				Window = SNew(SWindow).Title(INVTEXT("DreamSkill · 批量编辑")).ClientSize(FVector2D(850, 450))[Panel.ToSharedRef()];
				FSlateApplication::Get().AddWindow(Window.ToSharedRef());
				return false;
			}
			if (Frame == GFrameCounter) { return false; }
			Frame = GFrameCounter;
			if (++Wait < 5) { return false; }
			Wait = 0;
			switch (Step++)
			{
			case 0:
				if (!Click(TEXT("Batch.Clip.2")) || !Click(TEXT("Batch.Clip.1")) || !Click(TEXT("Batch.Copy"))
					|| !Click(TEXT("Batch.Target.Bolt.Shoot")) || !Click(TEXT("Batch.Target.Strike.Swing"))
					|| !Edit(TEXT("Batch.Time"), TEXT("300")) || !Click(TEXT("Batch.Paste"))
					|| Doc->Set().Fingerprint != Before || Ready()) { return Finish(TEXT("Unsafe partial paste.")); }
				break;
			case 1:
				Capture(TEXT("Rejected"));
				if (!Edit(TEXT("Batch.Time"), TEXT("10")) || !Click(TEXT("Batch.Paste")) || !Ready()
					|| Doc->Set().Fingerprint != Before) { return Finish(TEXT("Expected successful preflight.")); }
				break;
			case 2:
				Capture(TEXT("Review"));
				if (!Click(TEXT("Batch.Apply")) || Changed != TEXT("Bolt.Shoot") || !Doc->FindAction(Changed)
					|| !Doc->FindAction(Changed)->FindWindow(TEXT("Link")) || !Doc->FindAction(TEXT("Strike.Swing"))->FindWindow(TEXT("Roll2"))
					|| !Doc->MatchesDisk(TEXT("GuardStrike.dsk")) || !Doc->MatchesDisk(TEXT("ArcBolt.dsk"))) { return Finish(TEXT("Batch apply failed.")); }
				break;
			case 3:
				Capture(TEXT("Applied"));
				if (!Doc->Undo() || Doc->Set().Fingerprint != Before || !Doc->Undo(true)) { return Finish(TEXT("Expected one undo/redo.")); }
				Panel->Refresh(Doc, Changed);
				if (!Edit(TEXT("Batch.Name"), TEXT("Strike")) || !Click(TEXT("Batch.Slot")) || Ready()
					|| !Edit(TEXT("Batch.Name"), TEXT("Cast")) || !Click(TEXT("Batch.Action")) || !Ready()
					|| !Click(TEXT("Batch.Apply")) || Changed != TEXT("Bolt.Cast") || !Doc->FindAction(Changed)) { return Finish(TEXT("Rename failed.")); }
				break;
			case 4:
				Capture(TEXT("Renamed"));
				if (!Doc->Undo() || !Doc->Undo() || Doc->Set().Fingerprint != Before) { return Finish(TEXT("History mismatch.")); }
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

		bool Ready() const
		{
			auto Button = Find(Panel.ToSharedRef(), TEXT("Batch.Apply"));
			return Button && Button->IsEnabled();
		}

		bool Click(FName Tag)
		{
			auto Button = StaticCastSharedPtr<SButton>(Find(Panel.ToSharedRef(), Tag));
			if (!Button || !Button->IsEnabled()) { Test->AddError(TEXT("Missing or disabled button ") + Tag.ToString()); return false; }
			Button->SimulateClick();
			return true;
		}

		bool Edit(FName Tag, FString Text)
		{
			auto Field = StaticCastSharedPtr<SEditableTextBox>(Find(Panel.ToSharedRef(), Tag));
			if (!Field) { return false; }
			Field->SetText(FText::FromString(Text));
			return true;
		}

		void Capture(const TCHAR* Phase)
		{
			TArray<FColor> Pixels;
			FIntVector Size;
			if (!FSlateApplication::Get().TakeScreenshot(Panel.ToSharedRef(), Pixels, Size) || Pixels.IsEmpty())
			{
				Test->AddError(TEXT("Cannot capture batch editor. Use rendering RHI."));
				return;
			}
			for (auto& Pixel : Pixels) { Pixel.A = 255; }
			TArray64<uint8> Bytes;
			FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Bytes);
			const FString Path = FPaths::ProjectSavedDir() / FString::Printf(TEXT("DreamSkillBatchUI-%s-%s.png"), *Run, Phase);
			Test->TestTrue(TEXT("Saved native panel screenshot"), !Bytes.IsEmpty() && FFileHelper::SaveArrayToFile(Bytes, *Path));
			Test->AddInfo(Path);
		}

		bool Finish(FString Error = {})
		{
			if (!Error.IsEmpty())
			{
				if (Panel)
				{
					const auto Status = StaticCastSharedPtr<STextBlock>(Find(Panel.ToSharedRef(), TEXT("Batch.Status")));
					if (Status) { Error += TEXT(" ") + Status->GetText().ToString(); }
				}
				Test->AddError(Error);
			}
			if (Window) { Window->RequestDestroyWindow(); }
			return true;
		}

		FAutomationTestBase* Test;
		TSharedRef<FWorkspace> Doc = MakeShared<FWorkspace>();
		TSharedPtr<SDskBatch> Panel;
		TSharedPtr<SWindow> Window;
		FString Run = FGuid::NewGuid().ToString(), Before;
		FName Changed;
		uint64 Frame = 0;
		int32 Wait = 0, Step = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskBatchUI, "DreamSkillBatchUI.Workspace",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	bool FDskBatchUI::RunTest(const FString&)
	{
		ADD_LATENT_AUTOMATION_COMMAND(FBatchUICapture(this));
		return true;
	}
}
#endif
