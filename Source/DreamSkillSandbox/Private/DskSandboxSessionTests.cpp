// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillSandbox.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "DskSandboxTape.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/Character.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace UE::DreamSkill::Sandbox::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTapeTest, "DreamSkill.Sandbox.Recorder.Divergence",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FTapeTest::RunTest(const FString&)
	{
		FTape Tape;
		FString Error;
		FFrame State;
		State.Ms = 16;
		State.Units.AddDefaulted();
		State.Units[0].HP = 100;
		TestTrue(TEXT("Record"), Tape.Verify(State, {}, false, Error));
		TestTrue(TEXT("Identical state"), Tape.Verify(State, {}, true, Error));
		State.Units[0].HP = 99;
		TestTrue(TEXT("Mismatch includes first timestamp"), !Tape.Verify(State, {}, true, Error) && Error.Contains(TEXT("16 ms")));
		State.Units[0].HP = 100;
		TestFalse(TEXT("Even a side effect without HP changes must match"), Tape.Verify(State, {FEvent{}}, true, Error));
		return !HasAnyErrors();
	}

	class FSessionCheck final : public IAutomationLatentCommand
	{
		FAutomationTestBase* Test;
		FSession Session;
		FString Case;
		int32 Stage = 0;
		double PeakGap = 0.;
		int32 Wait = 0;
		double Deadline = 0.;
		uint64 Last = MAX_uint64;
		TWeakObjectPtr<ACharacter> First;
		TWeakObjectPtr<UWorld> Prior;
		FString Folder;
		bool End(const FString& Reason = {})
		{
			if (!Reason.IsEmpty()) { Test->AddError(Case + TEXT("  ") + Reason); }
			for (const auto& E : Session.Events())
			{
				Test->AddInfo(FString::Printf(TEXT("Event %d %s %d -> %d (%d) %s"), E.Ms, *E.Kind.ToString(), E.Source, E.Target, E.Value, *E.Detail));
			}
			const auto Body = Session.State().Frame.Units.Num() ? Session.State().Frame.Units[0].Body : TWeakObjectPtr<ACharacter>();
			Session.Stop();
			Session.Stop();
			Test->TestTrue(TEXT("Released actor, capture and scene"), !Session.World() && !Session.Output() && !Body.IsValid());
			return true;
		}

		bool Has(FName K) const
		{
			return Session.Events().ContainsByPredicate([K](const FEvent& Event) { return Event.Kind == K; });
		}

		void Send(ECommand Command, double X = 0., double Y = 0.)
		{
			FInput Key;
			Key.Command = Command;
			Key.Axis = FVector2D(X, Y);
			Session.Input(Key);
		}

		bool Still(const TCHAR* Label)
		{
			if (Folder.IsEmpty()) { return true; }
			auto* Target = Session.Output();
			TArray<FColor> Pixels;
			if (!Target || !Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels) || Pixels.Num() != Target->SizeX * Target->SizeY) { return false; }
			int32 Light = 0, Dark = 0;
			for (auto& Pixel : Pixels)
			{
				Pixel.A = 255;
				Light += int32(Pixel.R + Pixel.G + Pixel.B > 150);
				Dark += int32(Pixel.R + Pixel.G + Pixel.B < 460);
			}
			TArray64<uint8> PNG;
			FImageUtils::PNGCompressImageArray(Target->SizeX, Target->SizeY, Pixels, PNG);
			Test->AddInfo(FString::Printf(TEXT("Capture %s %dms bright=%d dark=%d %s"), Label, Session.State().Frame.Ms, Light, Dark, *Session.State().Status));
			return Light > 500 && Dark > 500 && !PNG.IsEmpty() && FFileHelper::SaveArrayToFile(PNG, *(Folder / (FString(Label) + TEXT(".png"))));
		}

	public:
		FSessionCheck(FAutomationTestBase* Owner, const FString& InCase) : Test(Owner), Case(InCase) {}
		virtual bool Update() override
		{
			if (Last == GFrameCounter) { return false; }
			Last = GFrameCounter;
			if (!Stage)
			{
				FConfig Config;
				if (Case == TEXT("Reel")) { Config.EnemyHP = 100; }
				if (Case == TEXT("Barrier")) { Config.Map = EMap::Barricade; Config.Distance = 900; }
				if (Case == TEXT("Level"))
				{
					Config.Map = EMap::Level;
					Config.Level = FSoftObjectPath(TEXT("/Engine/Maps/Templates/Template_Default.Template_Default"));
				}
				if (Case == TEXT("Interrupted"))
				{
					Config.HeroHP = 10;
					Config.bAI = true;
				}
				if (FParse::Param(FCommandLine::Get(), TEXT("DreamSkillSandboxShots")) && FApp::CanEverRender())
				{
					Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("DreamSkill/Sandbox") /
						(FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("-") + Case));
					if (!IFileManager::Get().MakeDirectory(*Folder, true)) { return End(TEXT("No screenshot folder")); }
					Test->AddInfo(TEXT("Images ") + Folder);
				}
				Deadline = FPlatformTime::Seconds() + 120.;
				if (Case == TEXT("Reset"))
				{
					if (!Session.Start(Config)) { return End(Session.State().Error); }
					Session.Stop(); // Cancel before the first acquisition can publish.
				}
				if (!Session.Start(Config)) { return End(Session.State().Error); }
				Stage = 1;
				return false;
			}
			if (FPlatformTime::Seconds() > Deadline) { return End(TEXT("Timeout")); }
			const auto& State = Session.State();
			const auto& Frame = State.Frame;
			Session.Tick(State.bReplay && !State.bPaused ? .016 : 0.);
			if (!State.Error.IsEmpty()) { return End(State.Error); }
			if (!State.bReady || State.SeekingMs != INDEX_NONE) { return false; }
			if (Frame.Units.Num() != 2 || !Frame.Units[0].Body.IsValid() || !Session.World() ||
				Session.World()->GetNumPlayerControllers() || Session.World()->GetGameInstance() ||
				Session.World()->GetNetDriver() || Session.World()->ShouldTick() ||
				State.bRealm != bool(DSK_WITH_REALM)) { return End(TEXT("Scene identity")); }
			const auto& Target = Frame.Units[1];
			if (Stage == 1)
			{
				if (++Wait < 9) { return false; }
				if (Frame.Ms || State.Steps || !State.bPaused || !Still(TEXT("Start"))) { return End(TEXT("Paused boot")); }
				Prior = Session.World();
				First = Frame.Units[0].Body;
				Test->AddInfo(FString::Printf(TEXT("Isolated backend=%s, bodies=%d"), State.bRealm ? TEXT("DreamRealm") : TEXT("GamePreview"), Frame.Units.Num()));
				Stage = 2;
				if (Case == TEXT("Reset")) { Session.Reset(); return false; }
				if (Case == TEXT("Level"))
				{
					Test->TestTrue(TEXT("Level duplicated for training"), Session.World()->GetOutermost()->GetName().StartsWith(TEXT("/Temp/Realm_")));
				}
				if (Case == TEXT("Reel"))
				{
					if (Folder.IsEmpty() || !Session.Output()) { return End(TEXT("Use -DreamSkillSandboxShots and rendering")); }
					Session.Pause(false);
					return false;
				}
				Send(Case == TEXT("Barrier") ? ECommand::Bolt :
					Case == TEXT("Pair") ? ECommand::Execute :
					Case == TEXT("Ultimate") || Case == TEXT("Interrupted") ? ECommand::Ultimate : ECommand::Strike);
			}
			if (Case == TEXT("Reset"))
			{
				return End(!First.IsValid() && Prior.Get() != Session.World() && Frame.Ms == 0 && !State.Commands ?
					FString() : TEXT("Old world survived reset"));
			}
			if (Stage == 3)
			{
				if (!State.bPaused) { return false; }
				if (State.Steps != 100 || Frame.Ms != 1600 || Target.HP != 65 || First.IsValid() ||
					Session.World() == Prior.Get()) { return End(TEXT("Replay final state")); }
				Session.Seek(145);
				Stage = 4;
				return false;
			}
			if (Stage == 4)
			{
				if (Frame.Ms != 144 || Target.HP != 100 || !State.bPaused) { return End(TEXT("Seek before impact")); }
				Send(ECommand::Cancel);
				// Tick has already consumed this host frame to reach the seek destination.
				Stage = 5;
				return false;
			}
			if (Stage == 5)
			{
				Session.SingleStep();
				return End(!State.bReplay && Frame.Ms == 160 && State.LengthMs == 160 && Target.HP == 100 && Has(TEXT("Interrupt")) &&
					!Has(TEXT("Launch")) ? FString() : TEXT("Branch retained future input or damage"));
			}

			if (Case == TEXT("Reel"))
			{
				// Record a complete player-driven sequence at a fixed ratio to action time.
				// One screenshot per two commands to the external clock, not per host render.
				const int32 Ms = Frame.Ms;
				if (Ms % 32 == 0 && !Still(*FString::Printf(TEXT("F%04d"), Ms / 32))) { return End(TEXT("Lost picture")); }
				if (Ms == 160) { Send(ECommand::Strike); }
				if (Ms == 800) { Send(ECommand::Bolt); }
				if (Ms == 1504)
				{
					if (Target.HP != 65) { return End(TEXT("Opening hits")); }
					Send(ECommand::Ultimate);
				}
				if (Ms == 2704 && FParse::Param(FCommandLine::Get(), TEXT("DeterministicAudio")))
				{
					if (!State.Status.Contains(TEXT("Audio=2"))) { return End(TEXT("Missing opening music or charge")); }
					Session.Pause(true);
					Session.Pause(false);
				}
				if (Ms == 5344)
				{
					if (Target.HP != 25) { return End(TEXT("Returning hit")); }
					Send(ECommand::Execute);
				}
				if (Ms >= 7552)
				{
					FString Filename;
					if (Target.HP || !Has(TEXT("Death")) || !Frame.Slot.IsNone() || !Session.SaveTrace(Filename))
					{
						return End(TEXT("Missing final execution, release or trace"));
					}
					Test->AddInfo(TEXT("Reel trace ") + Filename);
					return End();
				}
				Session.Tick(.016);
				return false;
			}
			const int32 Before = Frame.Ms;
			if (Case == TEXT("Barrier"))
			{
				if (Before == 512) { Send(ECommand::Move, 1., 0.); }
				if (Before == 1120) { Send(ECommand::Move); }
			}
			if (Case == TEXT("Replay") && Before == 640) { Send(ECommand::Bolt); }
			Session.SingleStep();
			Session.SingleStep(); // Same host frame must not tick a second time.
			if (Frame.Ms != Before + 16) { return End(TEXT("Step drift")); }
			if (Case == TEXT("Replay") && Frame.Ms == 1600)
			{
				if (Target.HP != 65 || !Has(TEXT("Hit")) || !Has(TEXT("Launch"))) { return End(TEXT("Record damage")); }
				FString Path, Json;
				TSharedPtr<FJsonObject> Data;
				if (!Session.SaveTrace(Path) || !FFileHelper::LoadFileToString(Json, *Path) ||
					!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Data) || !Data.IsValid() ||
					Data->GetArrayField(TEXT("commands")).Num() != 2 || Data->GetArrayField(TEXT("frameChecks")).Num() != 100)
				{
					return End(TEXT("Recorded inputs or checks missing"));
				}
				Test->AddInfo(TEXT("Trace ") + Path);
				Session.Replay();
				Stage = 3;
				return false;
			}
			if (Case == TEXT("Level") && Frame.Ms == 480) { return End(Target.HP == 80 ? FString() : TEXT("External level strike")); }
			if (Case == TEXT("Barrier") && Frame.Ms == 256 && (!Frame.Projectiles || !Still(TEXT("Projectile")))) { return End(TEXT("Initial flight")); }
			if (Case == TEXT("Barrier") && Frame.Ms == 1280)
			{
				const double X = Frame.Units[0].Position.X;
				Test->AddInfo(FString::Printf(TEXT("Blocked movement X %.2f; HP %d"), X, Target.HP));
				return End(Has(TEXT("Blocked")) && Target.HP == 100 && X > 240 && X <= 248.1 && Still(TEXT("Blocked")) ?
					FString() : TEXT("Wall failed to block movement or flight"));
			}
			if (Case == TEXT("Pair"))
			{
				if (Session.Output() && Frame.Ms >= 450 && Frame.Ms <= 800)
				{
					const FVector Hand = Frame.Units[0].Body->GetMesh()->GetSocketLocation(TEXT("hand_r"));
					const FVector Chest = Frame.Units[1].Body->GetMesh()->GetSocketLocation(TEXT("spine_03"));
					PeakGap = FMath::Max(PeakGap, FVector::Distance(Hand, Chest));
					if (Frame.Ms == 800)
					{
						Test->AddInfo(FString::Printf(TEXT("Live hand-to-chest gap %.4f cm max"), PeakGap));
						Test->TestTrue(TEXT("Authored palm contact follows the moving actors"), PeakGap < 5.);
					}
				}
				if (Frame.Ms == 448 && !Still(TEXT("Approach"))) { return End(TEXT("Missing pair pose")); }
				if (Frame.Ms == 784 && (Target.HP != 100 || !Still(TEXT("Contact")))) { return End(TEXT("Early execution")); }
				if (Frame.Ms == 800 && (Target.HP != 0 || !Has(TEXT("Death")))) { return End(TEXT("Commit")); }
				if (Frame.Ms == 1824) { return End(Frame.Slot.IsNone() && Still(TEXT("Release")) ? FString() : TEXT("Pair lock")); }
			}
			if (Case == TEXT("Interrupted") && Frame.Ms == 1600)
			{
				return End(Has(TEXT("Death")) && Has(TEXT("Interrupt")) && Frame.Units[0].HP == 0 && Target.HP == 100 &&
					Frame.Slot.IsNone() && Still(TEXT("Interrupted")) ? FString() : TEXT("Death did not end cast"));
			}
			if (Case == TEXT("Ultimate"))
			{
				if (Frame.Ms == 1200 && (!Still(TEXT("Charge")) || (State.bRealm && Session.Output() &&
					!State.Status.Contains(TEXT("星海"))))) { return End(TEXT("Stage did not take over")); }
				if (Frame.Ms == 2608 && !Still(TEXT("Ultimate"))) { return End(TEXT("Release frame")); }
				if (Frame.Ms == 2752 && (State.Status.Contains(TEXT("星海")) || Target.HP != 100 || !Still(TEXT("Return")))) { return End(TEXT("Return mismatch")); }
				if (Frame.Ms == 2800 && (Target.HP != 60 || !Still(TEXT("Impact")))) { return End(TEXT("Impact mismatch")); }
				if (Frame.Ms == 3600) { return End(Frame.Slot.IsNone() && Target.HP == 60 ? FString() : TEXT("Ultimate did not finish")); }
			}
			return false;
		}
	};

	IMPLEMENT_COMPLEX_AUTOMATION_TEST(FTrainingTest, "DreamSkillSandbox.Session",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	void FTrainingTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("DreamSkillSandboxReel")))
		{
			Names.Add(TEXT("Reel"));
			Commands.Add(TEXT("Reel"));
		}
		for (const TCHAR* Name : { TEXT("Replay"), TEXT("Reset"), TEXT("Barrier"), TEXT("Pair")
#if DSK_WITH_REALM
			, TEXT("Level")
#endif
#if DSK_WITH_STAGE
			, TEXT("Interrupted"), TEXT("Ultimate")
#endif
		})
		{
			Names.Add(Name);
			Commands.Add(Name);
		}
	}

	bool FTrainingTest::RunTest(const FString& Case)
	{
		ADD_LATENT_AUTOMATION_COMMAND(FSessionCheck(this, Case));
		return true;
	}
}
#endif
