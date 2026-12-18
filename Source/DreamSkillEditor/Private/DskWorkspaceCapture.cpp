// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "SDskPreview.h"
#include "SDskEffects.h"
#include "AssetCompilingManager.h"
#include "SDskReplay.h"
#include "SDskTimeline.h"
#include "SDskGraph.h"
#include "SDskRoles.h"
#include "SDskPair.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Widgets/SWindow.h"

namespace UE::DreamSkill::Editor
{
	class FWorkspaceCapture final : public IAutomationLatentCommand
	{
	public:
		explicit FWorkspaceCapture(FAutomationTestBase* In) : Test(In) {}
		virtual bool Update() override
		{
			if (!Panel)
			{
				bLayered = FParse::Param(FCommandLine::Get(), TEXT("DreamSkillLayered"));
				bWelcome = FParse::Param(FCommandLine::Get(), TEXT("DreamSkillWelcome"));
				bDuel = FParse::Param(FCommandLine::Get(), TEXT("DreamSkillDuel"));
				bAuthor = FParse::Param(FCommandLine::Get(), TEXT("DreamSkillCombo"));
				bRoles = FParse::Param(FCommandLine::Get(), TEXT("DreamSkillRoles"));
				bPaired = FParse::Param(FCommandLine::Get(), TEXT("DreamSkillPaired"));
				bEffects = FParse::Param(FCommandLine::Get(), TEXT("DreamSkillEffects"));
				bSpace = !bEffects && FParse::Param(FCommandLine::Get(), TEXT("DreamSkillSpace"));
				bStarfall = bEffects || bSpace || FParse::Param(FCommandLine::Get(), TEXT("DreamSkillStarfall"));
				bRig = FParse::Param(FCommandLine::Get(), TEXT("DreamSkillCameraRig"));
				if (bRig)
				{
					Panel = SNew(SDskWorkspace);
					if (!Test->TestTrue(TEXT("Open camera rig and template actor"), Panel->OpenCameraRig()))
					{
						Test->AddError(Panel->Status);
						return true;
					}
					TArray<UObject*> Assets;
					for (const auto& Pair : Panel->Preview->Resources) { Assets.Add(Pair.Value.Get()); }
					FAssetCompilingManager::Get().FinishCompilationForObjects(Assets);
					if (FParse::Param(FCommandLine::Get(), TEXT("DreamSkillRigFrames")))
					{
						FrameFolder = FPaths::ProjectSavedDir() / (TEXT("DreamSkillRig-") + FGuid::NewGuid().ToString());
						if (!IFileManager::Get().MakeDirectory(*FrameFolder, true)) { Test->AddError(TEXT("Cannot create rig capture folder.")); return true; }
						Test->AddInfo(TEXT("Rig frames 50 fps: ") + FrameFolder);
						Panel->Seek(0);
					}
				}
				else if (bStarfall)
				{
					Panel = SNew(SDskWorkspace);
					if (!Test->TestTrue(TEXT("Open Starfall with a real preview camera"), Panel->OpenStarfall()))
					{
						Test->AddError(Panel->Status);
						for (const auto& Issue : Panel->Document->Diagnostics()) { Test->AddError(Issue.Diagnostic.Message); }
						return true;
					}
					Panel->Preview->SetViewPolicy((bSpace || bEffects) ? EDreamSkillViewPolicy::Full : EDreamSkillViewPolicy::World);
					TArray<UObject*> Assets;
					for (const auto& Pair : Panel->Preview->Resources) { Assets.Add(Pair.Value.Get()); }
					FAssetCompilingManager::Get().FinishCompilationForObjects(Assets);
					Panel->Seek(1200);
					if (bEffects)
					{
						Panel->FocusPane(SDskWorkspace::EPane::Effects);
						Panel->Effects->Filter(true);
						Panel->Effects->Selection = TEXT("Focus");
					}
				}
				else if (bPaired)
				{
					Panel = SNew(SDskWorkspace);
					if (!Test->TestTrue(TEXT("Open actual paired mannequin scene"), Panel->OpenPaired()))
					{
						Test->AddError(Panel->Status + TEXT(" ") + Panel->Paired->Issue);
						for (const auto& Issue : Panel->Document->Diagnostics()) { Test->AddError(Issue.Diagnostic.Message); }
						return true;
					}
				}
				else if (bRoles)
				{
					Panel = SNew(SDskWorkspace);
					if (!Test->TestTrue(TEXT("Open Minimal role declarations"), Panel->OpenMinimal()))
					{
						for (const auto& Issue : Panel->Document->Diagnostics()) { Test->AddError(Issue.Diagnostic.Message); }
						return true;
					}
				}
				else if (bAuthor)
				{
					Panel = SNew(SDskWorkspace);
					Panel->OpenExample();
					if (!Panel->Document->Valid()) { Test->AddError(TEXT("Missing Training source.")); return true; }
					const auto Graph = Panel->Graph;
					Panel->FocusPane(SDskWorkspace::EPane::Graph);
					Graph->NewAction();
					Graph->NameField->SetText(INVTEXT("Strike"));
					Graph->TimeField->SetText(INVTEXT("300"));
					Graph->Apply();
					if (!Panel->Document->FindAction(TEXT("Step.Strike"))) { Test->AddError(Graph->Failure); return true; }
					Graph->EditEdge({}, TEXT("Step.Lean"), TEXT("Step.Strike"));
					Graph->NameField->SetText(INVTEXT("Counter"));
					Graph->Window->SetText(INVTEXT("Link"));
					Graph->Trigger->SetText(INVTEXT("IA_Step"));
					Graph->Priority->SetText(INVTEXT("High"));
					Graph->Guard->SetText(INVTEXT("HasTag(Self, State.Ready)"));
					Graph->Apply();
					if (!Panel->Document->Dirty(TEXT("Footwork.dtr"))) { Test->AddError(Graph->Failure); return true; }
					Panel->Replay->Script->SetText(INVTEXT("0 IA_Step\n220 IA_Step Tag=State.Ready\n520"));
					Panel->Replay->Run(false);
					Panel->Replay->Jump(1);
					Test->TestTrue(TEXT("Graph edits drive the live input panel"), Panel->Selected == TEXT("Step.Strike")
						&& Panel->Document->Dirty(TEXT("Footwork.dsk")) && Graph->Attempt.IsValid());
					Graph->Mode(false);
				}
				else if (bDuel)
				{
					Panel = SNew(SDskWorkspace);
					Panel->OpenDuel();
					const auto& Arena = *Panel->Preview->Arena;
					if (!Test->TestTrue(TEXT("Two opponents in the preview scene"), Arena.HasBodies() && Arena.States.Num() == 2))
					{
						Test->AddError(Panel->Status + TEXT(" ") + Arena.Diagnostic);
						return true;
					}
					const auto Near = Arena.Location(0);
					Test->AddInfo(FString::Printf(TEXT("Targets at t=505, near=(%.1f,%.1f) %s, far %s, reaction asset %s"),
						Near.X, Near.Y, *Arena.States[0].Label, *Arena.States[1].Label, Arena.DefaultFlinch() ? TEXT("yes") : TEXT("no")));
					Test->TestTrue(TEXT("Near hit, far miss"), Arena.States[0].Count == 1 && Arena.States[0].bReacting &&
						Arena.States[1].Count == 0 && Arena.Diagnostic.IsEmpty());
					Panel->Seek(419);
					Test->TestEqual(TEXT("Before contact"), Arena.Hits(), 0);
					Panel->Seek(505);
					Test->TestEqual(TEXT("Replay from history"), Arena.Hits(), 1);
				}
				else if (bWelcome)
				{
					Panel = SNew(SDskWorkspace);
				}
				else if (bLayered)
				{
					Panel = SNew(SDskWorkspace);
					if (!Panel->OpenLayered())
					{
						Test->AddError(TEXT("Layered example could not open: ") + Panel->Status);
						for (const auto& Issue : Panel->Document->Diagnostics()) { Test->AddError(Issue.Diagnostic.Message); }
						return true;
					}
					TArray<UObject*> Assets;
					for (const auto& Pair : Panel->Preview->Resources) { Assets.Add(Pair.Value.Get()); }
					FAssetCompilingManager::Get().FinishCompilationForObjects(Assets);
					Test->TestTrue(TEXT("Three real sequences and a system"), Assets.Num() == 4);
					Panel->Seek(40);
					Test->TestTrue(TEXT("Base pose before arms"), Panel->Preview->LayerCount == 1 && Panel->Preview->ActiveEffects() == 0);
					Panel->Seek(420);
					Test->TestTrue(TEXT("Three active layers with a hand hit and Niagara"), Panel->Preview->LayerCount == 3
						&& Panel->Preview->ActiveEffects() == 1 && Panel->Preview->PoseError.IsEmpty()
						&& Panel->Preview->Shapes->Selection() && Panel->Preview->Shapes->Selection()->Hit.Socket == TEXT("hand_r"));
					Panel->Seek(100);
					Test->TestEqual(TEXT("No FX after reverse seek before spawn"), Panel->Preview->ActiveEffects(), 0);
					Panel->Seek(420);
				}
				else
				{
					FString Path;
					if (!FParse::Value(FCommandLine::Get(), TEXT("DreamSkillSample="), Path)) { return true; }
					Panel = SNew(SDskWorkspace);
					if (!Panel->Open(Path) || !Panel->Document->Valid()) { Test->AddError(TEXT("Cannot load set.")); return true; }
					Panel->Replay->Run(false);
					if (!Panel->Replay->Frames.Num()) { Test->AddError(TEXT("Cannot simulate set.")); return true; }
					Panel->Replay->Jump(FMath::Max(0, Panel->Replay->Frames.Num() - 2));
					if (!Panel->Preview->LoadMannequin()) { Test->AddError(TEXT("Preview binding unavailable.")); return true; }
				}
				if (bStarfall && !bSpace && !bEffects && FParse::Param(FCommandLine::Get(), TEXT("DreamSkillStarfallFrames")))
				{
					FrameFolder = FPaths::ProjectSavedDir() / (TEXT("DreamSkillStarfall-") + FGuid::NewGuid().ToString());
					if (!IFileManager::Get().MakeDirectory(*FrameFolder, true)) { Test->AddError(TEXT("Cannot create capture directory.")); return true; }
					Test->AddInfo(TEXT("Starfall frames 50 fps: ") + FrameFolder);
					Panel->Seek(0);
				}
				if (!bStarfall && bPaired && FParse::Param(FCommandLine::Get(), TEXT("DreamSkillPairFrames")))
				{
					FrameFolder = FPaths::ProjectSavedDir() / (TEXT("DreamSkillPair-") + FGuid::NewGuid().ToString());
					if (!IFileManager::Get().MakeDirectory(*FrameFolder, true)) { Test->AddError(TEXT("Cannot create capture directory.")); return true; }
					Test->AddInfo(TEXT("Pair frames 50 fps: ") + FrameFolder);
					Panel->Paired->bGuides = false;
					Panel->Seek(0);
				}
				Window = SNew(SWindow).Title(INVTEXT("DreamSkill Workspace")).ClientSize((bWelcome || FParse::Param(FCommandLine::Get(), TEXT("DreamSkillCompact"))) ? FVector2D(1004, 570) : FVector2D(1600, 960))
					.SizingRule(ESizingRule::FixedSize).SupportsMaximize(false).SupportsMinimize(false)[Panel.ToSharedRef()];
				FSlateApplication::Get().AddWindow(Window.ToSharedRef());
				Started = FPlatformTime::Seconds();
				return false;
			}
			if (Settle > 0) { --Settle; return false; }
			if ((FrameFolder.IsEmpty() || SampleIndex == 0) && FPlatformTime::Seconds() - Started < (Pass == 0 ? 4.0 : 0.75)) { return false; }
			if (bRig)
			{
				FMinimalViewInfo Lens;
				int32 SampleMs = INDEX_NONE;
				const auto* Action = Panel->Document->FindAction(Panel->Selected);
				const auto& Preview = *Panel->Preview;
				const bool bInset = !bRigFollow && Action && Panel->PositionMs < Action->View.RecoverMs;
				if (!Test->TestTrue(TEXT("Separate live render, matching lens sample and source"),
					Action && Preview.RigFrame(Lens, SampleMs) && SampleMs == Panel->PositionMs &&
					Preview.RigPointCount() == Action->CameraRig.Keys.Num() &&
					(!bInset || (Preview.RigVisible() && Preview.RigDrawn())) &&
					!Panel->Document->Dirty() && Lens.PostProcessSettings.bOverride_DepthOfFieldFocalDistance))
				{
					Test->AddError(FString::Printf(TEXT("At %d, got %d, %d points, inset visible=%d rendered=%d"),
						Panel->PositionMs, SampleMs, Preview.RigPointCount(), Preview.RigVisible(), Preview.RigDrawn()));
					Window->RequestDestroyWindow();
					return true;
				}
				if (FrameFolder.IsEmpty() || SampleIndex % 10 == 0)
				{
					Test->AddInfo(FString::Printf(TEXT("Rig %s ms=%d pip=%d follow=%d xyz=%.2f,%.2f,%.2f roll=%.2f fov=%.2f focus=%.2f fstop=%.2f"),
						*Panel->Selected.ToString(), SampleMs, Preview.RigDrawn(), bRigFollow, Lens.Location.X, Lens.Location.Y, Lens.Location.Z,
						Lens.Rotation.Roll, Lens.FOV, Lens.PostProcessSettings.DepthOfFieldFocalDistance, Lens.PostProcessSettings.DepthOfFieldFstop));
				}
			}
			else if (bEffects)
			{
				const auto& Tracks = *Panel->Effects;
				const auto* Event = Tracks.Picked();
				Test->TestTrue(TEXT("Visible offline event lanes share the action time and keep the source clean"),
					Tracks.GetCachedGeometry().GetLocalSize().X > 0 && Tracks.Time == Panel->PositionMs
					&& Tracks.Time == EffectSteps[Pass].Time && Event && !Tracks.Suppression(*Event)
					&& Tracks.Muted() == (Pass == 1) && !Panel->Document->Dirty() && Panel->Preview->LayerCount == 1);
				Test->AddInfo(FString::Printf(TEXT("Offline Effects %d, muted=%d, rows=%d, %s"),
					Pass, Tracks.Muted(), Tracks.Rows.Num(), *Tracks.Summary()));
			}
			else if (bSpace)
			{
				const auto& Preview = *Panel->Preview;
				const auto State = Preview.SpaceSample(Panel->PositionMs);
				const auto& Step = SpaceSteps[Pass];
				const auto& Spec = Preview.Action.Space;
				Test->TestTrue(TEXT("Offline Space track and camera at requested action time"),
					Spec.bEnabled && Panel->Timeline->Space.bEnabled && !Panel->Document->Dirty()
					&& Panel->PositionMs == Step.Time && Preview.ViewPolicy() == Step.Mode && Preview.LayerCount == 1
					&& Preview.PoseError.IsEmpty() && Preview.ViewerCamera() == Preview.ViewerSample().bActive);
				Test->TestTrue(TEXT("Expected entry, return and fallback state"), State.bInside == Step.bInside
					&& State.bSkipped == Step.bSkip && State.bFallback == !Step.bReady);
				if (State.bInside)
				{
					Test->TestTrue(TEXT("Declared budget only"), State.Size == (Step.Mode == EDreamSkillViewPolicy::LowBudget ? Spec.BudgetSize : Spec.Size));
				}
				if (Pass == 0) { WorldFov = Preview.ViewAngle(); }
				if (Pass == 1) { Test->TestEqual(TEXT("Same offline camera with smaller request"), Preview.ViewAngle(), WorldFov); }
				Test->AddInfo(FString::Printf(TEXT("Space offline timing only   %s   %d ms   %.1f deg   %s"),
					Step.Label, Step.Time, Preview.ViewAngle(), *Preview.SpaceStatus()));
			}
			else if (bStarfall)
			{
				const auto& Preview = *Panel->Preview;
				const auto& Sample = Preview.ViewerSample();
				Test->TestTrue(TEXT("Real tracked sequence in Starfall preview"), Preview.LayerCount == 1 && Preview.PoseError.IsEmpty()
					&& Panel->ViewMode == SDskWorkspace::EView::Preview && !Panel->Document->Dirty());
				Test->TestTrue(TEXT("Viewer camera lifecycle"), Preview.ViewerCamera() == Sample.bActive);
				if (Pass == 0) { WorldFov = Preview.ViewAngle(); WorldEV = Preview.ViewEV(); }
				if (!FrameFolder.IsEmpty())
				{
					if (Pass == 0) { ViewFovs.Add(Preview.ViewAngle()); }
					else if (ViewFovs.IsValidIndex(SampleIndex))
					{
						Test->TestTrue(TEXT("Viewer policy preserves shot and applies sampled exposure"),
							FMath::IsNearlyEqual(Preview.ViewAngle(), ViewFovs[SampleIndex]) &&
							FMath::IsNearlyEqual(Preview.ViewEV(), WorldEV - Sample.Exposure));
					}
				}
				else if (Pass == 1)
				{
					Test->TestTrue(TEXT("Same frame and camera, local exposure changes"), Panel->PositionMs == 1200
						&& Preview.ViewAngle() == WorldFov && FMath::IsNearlyEqual(Preview.ViewEV(), WorldEV + 1.5f));
				}
				if (Pass >= 3) { Test->TestEqual(TEXT("Local exposure restored"), Preview.ViewEV(), WorldEV); }
				if (FrameFolder.IsEmpty() || Panel->PositionMs % 200 == 0)
				{
					Test->AddInfo(FString::Printf(TEXT("Starfall %d  t=%d  FOV=%.1f  EV100=%.2f  exposure=%.2f  HUD hidden=%d move=%d look=%d"),
					Pass, Panel->PositionMs, Preview.ViewAngle(), Preview.ViewEV(), Sample.Exposure, Sample.bHideHUD, Sample.bBlockMove, Sample.bBlockLook));
				}
			}
			else if (bPaired)
			{
				const auto& View = *Panel->Paired;
				Test->TestTrue(TEXT("Two live preview skeletons at the selected pair marker"),
					Panel->ViewMode == SDskWorkspace::EView::Pair && View.HasBodies() && View.GetCachedGeometry().GetLocalSize().X > 0
					&& Panel->Timeline->PairSpec.bEnabled && View.PositionMs == Panel->PositionMs && !Panel->Document->Dirty());
				if (FrameFolder.IsEmpty() || Panel->PositionMs == View.Current.Markers.FindRef(TEXT("Commit")))
				{
					Test->AddInfo(FString::Printf(TEXT("Paired preview %s at %d ms   %s   %s"), *Panel->Selected.ToString(),
					Panel->PositionMs, *View.Measurement(), *View.Issue));
				}
			}
			else if (bRoles)
			{
				const auto& Inspector = *Panel->Roles;
				Test->TestTrue(TEXT("Visible role tab has three declarations and no simulated clock"),
					Panel->ViewMode == SDskWorkspace::EView::Roles && Inspector.GetCachedGeometry().GetLocalSize().X > 0
					&& Inspector.Local.Num() == 3 && Inspector.Hosts.IsEmpty() && Inspector.Clock(0, TEXT("Action")) == TEXT("—"));
			}
			if (bWelcome)
			{
				const auto Logo = Panel->WelcomeMark.Pin();
				const FVector2f Size = Logo ? FVector2f(Logo->GetCachedGeometry().GetLocalSize()) : FVector2f::ZeroVector;
				Test->TestTrue(TEXT("Welcome mark remains square beside wide actions"), Size.X > 0 && FMath::IsNearlyEqual(Size.X, Size.Y, 0.1f));
				Test->AddInfo(FString::Printf(TEXT("Welcome logo %.1f x %.1f Slate units"), Size.X, Size.Y));
			}
			TArray<FColor> Pixels;
			FIntVector Size;
			if (!FSlateApplication::Get().TakeScreenshot(Panel.ToSharedRef(), Pixels, Size) || Pixels.IsEmpty())
			{
				Test->AddError(TEXT("Capture requires a rendering RHI."));
			}
			else
			{
				for (auto& Pixel : Pixels) { Pixel.A = 255; }
				TArray64<uint8> Bytes;
				FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Bytes);
				const FString File = FrameFolder.IsEmpty()
					? FPaths::ProjectSavedDir() / TEXT("DreamSkillWorkspace-") + FGuid::NewGuid().ToString() + TEXT(".png")
					: FrameFolder / FString::Printf(TEXT("%d-%04d.png"), Pass, SampleIndex);
				Test->TestTrue(TEXT("Write isolated workspace sample"), FFileHelper::SaveArrayToFile(Bytes, *File));
				if (FrameFolder.IsEmpty()) { Test->AddInfo(FString::Printf(TEXT("View %d  %s"), Pass, *File)); }
			}
			if (bRig)
			{
				if (!FrameFolder.IsEmpty())
				{
					if (++SampleIndex * 20 >= 3400)
					{
						if (++Pass >= 2) { Window->RequestDestroyWindow(); return true; }
						SampleIndex = 0;
						bRigFollow = true;
						Panel->Preview->FollowCamera(true);
						Started = FPlatformTime::Seconds();
					}
					Panel->Seek(SampleIndex * 20);
				}
				else
				{
					struct FCapture { const TCHAR* Name; int32 Time; bool bFollow; };
					const FCapture Steps[] = {
						{TEXT("Orbit.Cast"),1250,false}, {TEXT("Orbit.Cast"),650,false},
						{TEXT("Orbit.Cast"),1900,false}, {TEXT("Orbit.Cast"),2600,true},
						{TEXT("Dolly.Cast"),1000,false}, {TEXT("Dolly.Cast"),2000,true}
					};
					if (++Pass >= int32(UE_ARRAY_COUNT(Steps))) { Window->RequestDestroyWindow(); return true; }
					const auto& Step = Steps[Pass];
					if (Panel->Selected != FName(Step.Name)) { Panel->Visit(FName(Step.Name)); }
					const auto* Action = Panel->Document->FindAction(Panel->Selected);
					if (!Action) { Test->AddError(TEXT("Missing camera sample")); Window->RequestDestroyWindow(); return true; }
					const auto* Key = Action->CameraRig.Keys.FindByPredicate([&](const auto& Item) { return Item.TimeMs == Step.Time; });
					if (Key) { Panel->JumpToRigKey(Key->Id, Step.Time); }
					else { Panel->Seek(Step.Time); }
					bRigFollow = Step.bFollow;
					Panel->Preview->FollowCamera(bRigFollow);
					Started = FPlatformTime::Seconds();
				}
				Settle = 2;
				return false;
			}
			if (bSpace)
			{
				if (++Pass >= int32(UE_ARRAY_COUNT(SpaceSteps))) { Window->RequestDestroyWindow(); return true; }
				const auto& Step = SpaceSteps[Pass];
				Panel->Preview->SetViewPolicy(Step.Mode);
				Panel->Preview->SetSpaceReady(Step.bReady);
				Panel->Seek(Step.Time);
				if (Step.bSkip) { Panel->Preview->SkipLocalView(true); }
				Settle = 2;
				Started = FPlatformTime::Seconds();
				return false;
			}
			if (bEffects)
			{
				if (++Pass >= int32(UE_ARRAY_COUNT(EffectSteps))) { Window->RequestDestroyWindow(); return true; }
				Panel->Preview->SetViewPolicy(Pass == 1 ? EDreamSkillViewPolicy::LowBudget : EDreamSkillViewPolicy::Full);
				Panel->Effects->Mute(Pass == 1);
				Panel->Seek(EffectSteps[Pass].Time);
				Panel->Effects->Selection = EffectSteps[Pass].Id;
				Settle = 2;
				Started = FPlatformTime::Seconds();
				return false;
			}
			if (bStarfall)
			{
				using EPolicy = EDreamSkillViewPolicy;
				if (!FrameFolder.IsEmpty())
				{
					if (++SampleIndex * 20 >= 3600)
					{
						if (++Pass >= 2) { Window->RequestDestroyWindow(); return true; }
						Panel->Preview->SetViewPolicy(EPolicy::Override);
						SampleIndex = 0;
						Started = FPlatformTime::Seconds();
					}
					Panel->Seek(SampleIndex * 20);
					Settle = 2;
					return false;
				}
				struct FStep { EPolicy Mode; int32 At; };
				const FStep Steps[] = {
					{ EPolicy::World, 1200 }, { EPolicy::Override, 1200 }, { EPolicy::Override, 2600 },
					{ EPolicy::Override, 2800 }, { EPolicy::Short, 1200 }, { EPolicy::Off, 1200 },
					{ EPolicy::Override, 3400 }, { EPolicy::Short, 200 }
				};
				if (++Pass >= int32(UE_ARRAY_COUNT(Steps))) { Window->RequestDestroyWindow(); return true; }
				Panel->Preview->SetViewPolicy(Steps[Pass].Mode);
				Panel->Seek(Steps[Pass].At);
				Settle = 2;
				Started = FPlatformTime::Seconds();
				return false;
			}
			if (bPaired)
			{
				if (!FrameFolder.IsEmpty() && (++SampleIndex * 20 < Panel->Paired->Current.DurationMs))
				{
					Panel->Seek(SampleIndex * 20);
					Settle = 2;
					return false;
				}
				SampleIndex = 0;
				if (Pass >= 2) { Window->RequestDestroyWindow(); return true; }
				++Pass;
				const FName State = Pass == 1 ? TEXT("Chase.PairUp") : TEXT("Rescue.PairUp");
				const auto* Action = Panel->Document->FindAction(State);
				if (!Action) { Test->AddError(TEXT("Missing pair action ") + State.ToString()); Window->RequestDestroyWindow(); return true; }
				Panel->Select(State, FrameFolder.IsEmpty() ? Action->Markers.FindRef(TEXT("Commit")) : 0);
				Started = FPlatformTime::Seconds();
				return false;
			}
			if (bRoles) { Window->RequestDestroyWindow(); return true; }
			if (bAuthor && Pass < 3)
			{
				++Pass;
				if (Pass == 1)
				{
					Panel->Select(TEXT("Step.Lean"), 220, Panel->Graph->Attempt);
					Panel->InspectSkill(true);
				}
				else if (Pass == 2)
				{
					Panel->Reveal(TEXT("Footwork.dtr"));
					Test->TestTrue(TEXT("Generated route kept in memory"), Panel->Document->Text().Contains(TEXT("Counter from Step.Lean -> Step.Strike"))
						&& Panel->Document->MatchesDisk(TEXT("Footwork.dtr")) && Panel->Document->MatchesDisk(TEXT("Footwork.dsk")));
				}
				else
				{
					Panel->Replay->Script->SetText(INVTEXT("0 IA_Step\n220 IA_Step"));
					Panel->Replay->Run(false);
					Test->TestEqual(TEXT("Untagged input retains the original path"), Panel->Selected, FName(TEXT("Step.Pivot")));
					Panel->FocusPane(SDskWorkspace::EPane::Graph);
					Panel->Graph->Mode(true);
				}
				Started = FPlatformTime::Seconds();
				return false;
			}
			if (bDuel && Pass >= 4 && Pass < 7 && FParse::Param(FCommandLine::Get(), TEXT("DreamSkillTracks")))
			{
				auto& Lane = *Panel->Timeline;
				const auto Geo = Lane.GetCachedGeometry();
				const TSet<FKey> Held{EKeys::LeftMouseButton};
				auto Mouse = [&](float X, int32 Row)
				{
					const auto Point = Geo.LocalToAbsolute(FVector2f(X, Lane.Top() + (Row + .45f) * Lane.RowHeight));
					return FPointerEvent(0, Point, Point, Held, EKeys::LeftMouseButton, 0, FModifierKeysState());
				};
				++Pass;
				if (Pass == 5)
				{
					const int32 Hit = Lane.Lanes.IndexOfByPredicate([](const auto& Item) { return Item.Track == TEXT("hit"); });
					if (Hit >= 0)
					{
						Lane.OnMouseButtonDown(Geo, Mouse(Lane.Grip + 10, Hit));
						Lane.OnMouseMove(Geo, Mouse(40, 0));
					}
					Test->TestTrue(TEXT("Drag hit group to front"), Hit >= 0 && Lane.InsertLine == 0);
				}
				else if (Pass == 6)
				{
					Lane.OnMouseButtonUp(Geo, Mouse(40, 0));
					Test->TestTrue(TEXT("Reordering is visual only"), Lane.Lanes.Num() && Lane.Lanes[0].Track == TEXT("hit")
						&& !Panel->Document->Dirty());
					const int32 Right = Lane.Rows.IndexOfByPredicate([](const auto& Row) { return Row.Channel == TEXT("RightArm"); });
					if (Lane.Rows.IsValidIndex(Right))
					{
						Lane.SetSelection({ Lane.Rows[Right].StableId });
						Panel->TimelineCommand(EClipCommand::Remove);
					}
					const int32 A = Lane.Lanes.IndexOfByPredicate([](const auto& Row) { return Row.Channel == TEXT("LeftArm"); });
					const int32 B = Lane.Lanes.IndexOfByPredicate([](const auto& Row) { return Row.Channel == TEXT("RightArm"); });
					if (A >= 0 && B >= 0)
					{
						Lane.OnMouseButtonDown(Geo, Mouse(Lane.X(Geo, 50), A));
						Lane.OnMouseMove(Geo, Mouse(Lane.X(Geo, 100), B));
					}
					Test->TestTrue(TEXT("Empty right channel highlighted"), B >= 0 && Lane.TargetLane == B);
				}
				else
				{
					const int32 To = Lane.TargetLane;
					if (To >= 0) { Lane.OnMouseButtonUp(Geo, Mouse(Lane.X(Geo, 100), To)); }
					Test->TestTrue(TEXT("Cross-track move preserves authored time"), Panel->Document->Text().Contains(TEXT("50ms play MM_Attack_02 on RightArm sync Normalized")));
					Panel->Seek(420);
					Panel->FocusPane(SDskWorkspace::EPane::Bindings);
				}
				Started = FPlatformTime::Seconds();
				return false;
			}
			if (bDuel && Pass < 4)
			{
				auto& Arena = *Panel->Preview->Arena;
				++Pass;
				if (Pass == 1)
				{
					Arena.bCapsules = true;
					Panel->Seek(420);
				}
				else if (Pass == 2)
				{
					Arena.bCapsules = false;
					Arena.bMirror = true;
					Arena.DelayMs = 200;
					Panel->Preview->UpdatePartners(1, true);
					Panel->Seek(665);
					Test->TestTrue(TEXT("Mirrored cast returns one contact after its offset"),
						Arena.Received.Count == 1 && FMath::IsNearlyEqual(Arena.Received.FirstMs, 620., 0.1) && Arena.Diagnostic.IsEmpty());
					Test->AddInfo(FString::Printf(TEXT("Exchange t=665, hits %d, received %d, %s"), Arena.Hits(), Arena.Received.Count, *Arena.Diagnostic));
				}
				else if (Pass == 3)
				{
					Arena.bMirror = false;
					Panel->Preview->UpdatePartners(3, true);
					Panel->Seek(420);
					Test->TestTrue(TEXT("Three independent partners"), Arena.States.Num() == 3 && Arena.Hits() == 1);
				}
				else
				{
					Arena.Partners[0].Offset.X += 200.;
					Panel->Preview->UpdatePartners(1);
					Test->TestEqual(TEXT("Changing distance invalidates the previous contact"), Arena.Hits(), 0);
					Panel->Preview->UpdatePartners(0);
					Test->TestTrue(TEXT("Return to single character"), !Arena.Target() && !Arena.HasBodies() && Arena.States.IsEmpty());
					Panel->InspectSkill(true);
				}
				Started = FPlatformTime::Seconds();
				return false;
			}
			if (!bWelcome && bLayered && Pass == 0)
			{
				++Pass;
				Panel->FocusPane(SDskWorkspace::EPane::Bindings);
				Started = FPlatformTime::Seconds();
				return false;
			}
			if (bLayered && FParse::Param(FCommandLine::Get(), TEXT("DreamSkillViews")) && Pass < 4)
			{
				++Pass;
				if (Pass == 2)
				{
					const float OriginalFov = Panel->Preview->ViewAngle();
					Panel->Preview->FollowCamera(true);
					Panel->Seek(319);
					Test->TestEqual(TEXT("First camera"), Panel->Preview->ViewAngle(), 55.f, 0.01f);
					Panel->Seek(320);
					Test->TestEqual(TEXT("Second camera at cut"), Panel->Preview->ViewAngle(), 44.f, 0.01f);
					Panel->Seek(1150);
					Test->TestTrue(TEXT("Return to game camera without extending the cast"), Panel->PositionMs == 1150
						&& FMath::IsNearlyEqual(Panel->Preview->ViewAngle(), OriginalFov, 0.01f));
					Panel->Seek(420);
					Panel->Timeline->SetSelection({});
					Panel->Clip.Invalidate();
					Panel->BuildDetails();
					Panel->FocusPane(SDskWorkspace::EPane::Details);
					Panel->Status = TEXT("StrikeCamera.dstage   /   Strike    ·    420 ms");
				}
				if (Pass == 3)
				{
					Panel->Timeline->FoldAll();
					TArray<FGuid> Batch;
					for (const auto& Clip : Panel->Preview->Action.Clips)
					{
						if (Clip.Track == TEXT("vfx") || Clip.Track == TEXT("hit")) { Batch.Add(Clip.StableId); }
					}
					Panel->Timeline->SetSelection(Batch);
					if (Batch.Num() > 1) { Panel->Pick(Batch.Last()); }
					Panel->TimelineCommand(EClipCommand::Copy);
				}
				if (Pass == 4)
				{
					Panel->Preview->FollowCamera(false);
					Test->TestEqual(TEXT("Free view restored"), Panel->Preview->ViewAngle(), 48.f, 0.01f);
					Panel->ShiftClips(Panel->Timeline->GetSelection(), 50);
					Test->TestTrue(TEXT("Working copy only"), Panel->Document->Dirty(TEXT("CrossStrike.dsk")));
					Panel->Seek(470);
				}
				Started = FPlatformTime::Seconds();
				return false;
			}
			if (!bWelcome && !bAuthor && !bDuel && !bLayered && FParse::Param(FCommandLine::Get(), TEXT("DreamSkillViews")) && Pass < 3)
			{
				++Pass;
				Started = FPlatformTime::Seconds();
				if (Pass == 1) { Panel->FocusPane(SDskWorkspace::EPane::Graph); }
				else if (Pass == 2)
				{
					Panel->FocusPane(SDskWorkspace::EPane::Preview);
					const auto* Action = Panel->Document->FindAction(Panel->Selected);
					if (Action)
					{
						for (const auto& Clip : Action->Clips)
						{
							if (Clip.EndMs > 0) { Panel->Pick(Clip.StableId); break; }
						}
					}
				}
				else { Panel->Reveal(Panel->Document->Current(), Panel->Caret); }
				return false;
			}
			if (!bLayered && !bWelcome && FParse::Param(FCommandLine::Get(), TEXT("DreamSkillAuthor")) && Pass >= 3 && Pass < 6)
			{
				++Pass;
				if (Pass == 4)
				{
					Panel->FocusPane(SDskWorkspace::EPane::Graph);
					Panel->InspectSkill(true);
				}
				if (Pass == 5)
				{
					if (Panel->Graph->Attempt.IsValid()) { Panel->Graph->EditEdge(Panel->Graph->Attempt); }
					else { Panel->Graph->NewAction(); }
				}
				if (Pass == 6)
				{
					Panel->Graph->CloseForm();
					Panel->Graph->NewAction();
				}
				Started = FPlatformTime::Seconds();
				return false;
			}
			Window->RequestDestroyWindow();
			return true;
		}

	private:
		FAutomationTestBase* Test;
		TSharedPtr<SDskWorkspace> Panel;
		TSharedPtr<SWindow> Window;
		TArray<float> ViewFovs;
		FString FrameFolder;
		int32 SampleIndex = 0, Settle = 0;
		bool bRig = false, bRigFollow = false;
		bool bStarfall = false, bSpace = false, bEffects = false;
		struct FEffectStep { int32 Time; const TCHAR* Id; };
		static constexpr FEffectStep EffectSteps[] = {
			{1200, TEXT("Focus")}, {1200, TEXT("Focus")}, {2600, TEXT("Rush")}, {2800, TEXT("Strike")}
		};
		struct FSpaceStep
		{
			const TCHAR* Label;
			EDreamSkillViewPolicy Mode;
			int32 Time;
			bool bReady, bSkip, bInside;
		};
		static constexpr FSpaceStep SpaceSteps[] = {
			{TEXT("Full"), EDreamSkillViewPolicy::Full, 1200, true, false, true},
			{TEXT("LowBudget"), EDreamSkillViewPolicy::LowBudget, 1200, true, false, true},
			{TEXT("Short"), EDreamSkillViewPolicy::Short, 1200, true, false, false},
			{TEXT("Off"), EDreamSkillViewPolicy::Off, 1200, true, false, false},
			{TEXT("Skip"), EDreamSkillViewPolicy::Full, 1200, true, true, false},
			{TEXT("Fallback"), EDreamSkillViewPolicy::Full, 1200, false, false, false},
			{TEXT("Before entry"), EDreamSkillViewPolicy::Full, 349, true, false, false},
			{TEXT("Enter"), EDreamSkillViewPolicy::Full, 350, true, false, true},
			{TEXT("Return"), EDreamSkillViewPolicy::Full, 2750, true, false, false},
			{TEXT("Impact"), EDreamSkillViewPolicy::Full, 2800, true, false, false}
		};
		float WorldFov = 0.f, WorldEV = 0.f;
		bool bLayered = false, bWelcome = false, bDuel = false, bAuthor = false, bRoles = false, bPaired = false;
		int32 Pass = 0;
		double Started = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillWorkspaceShot, "DreamSkillCapture.Workspace",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSkillWorkspaceShot::RunTest(const FString& Parameters)
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("DreamSkillCapture")) || FParse::Param(FCommandLine::Get(), TEXT("DreamSkillRoles"))
			|| FParse::Param(FCommandLine::Get(), TEXT("DreamSkillPaired")) || FParse::Param(FCommandLine::Get(), TEXT("DreamSkillStarfall"))
			|| FParse::Param(FCommandLine::Get(), TEXT("DreamSkillCameraRig")) || FParse::Param(FCommandLine::Get(), TEXT("DreamSkillSpace"))
			|| FParse::Param(FCommandLine::Get(), TEXT("DreamSkillEffects")))
		{
			ADD_LATENT_AUTOMATION_COMMAND(FWorkspaceCapture(this));
		}
		return true;
	}
}
#endif
