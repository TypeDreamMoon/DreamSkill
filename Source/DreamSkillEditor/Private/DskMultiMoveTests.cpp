// Copyright DreamMoon. All Rights Reserved.

#include "DskWorkspace.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::Tests::MultiMove
{
	struct FFixture
	{
		const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp")
			/ (TEXT("DreamSkillMultiMove_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		bool bOwned = false;
		FWorkspace Doc;
		FString Error, Original;
		TArray<FGuid> Cast, Other;

		bool Open(FAutomationTestBase& Test)
		{
			bOwned = !FPaths::DirectoryExists(Folder) && IFileManager::Get().MakeDirectory(*Folder, true);
			const FString Root = Folder / TEXT("Arena.dsks");
			const FString Skill = TEXT(R"DSK(use "Shared.dskl" as C
Skill Attack {
    Entry = Cast
    Hit Probe {
        Shape = Sphere
        Origin = Self
        Radius = 15cm
    }
    Action Cast {
        Duration = 1s
        Markers { Open = 100ms }
        Timeline {
            combo
                @Open..50% window Link // keep
            hit
                @Open+2f detect Probe
            cancel
                8f..@End-0.2s window Dodge
            anim
                0ms..100ms play AS_A on Body
                200ms..300ms play AS_B on Body
            include C.SharedWindow()
        }
        FrameRate = 20
        Transitions { Finish -> End on Completed }
    }
    Action Other {
        Duration = 1s
        Timeline {
            anim
                0ms play AS_Main on Body master
            combo
                100ms..200ms window Chain
        }
        Transitions { Finish -> End on Completed }
    }
}
)DSK");
			Original = Skill.Replace(TEXT("\r\n"), TEXT("\n")).Replace(TEXT("\n"), TEXT("\r\n"));
			if (!bOwned || !FFileHelper::SaveStringToFile(TEXT("SkillSet Arena {\n    Skills { Main = Attack }\n")
				TEXT("    Animation { Channels { Body = Slot(FullBody) } }\n}"), *Root)
				|| !FFileHelper::SaveStringToFile(Original, *(Folder / TEXT("Attack.dsk")), FFileHelper::EEncodingOptions::ForceUTF8)
				|| !FFileHelper::SaveStringToFile(TEXT("Library Shared {\n    Template Tracks SharedWindow() {\n")
					TEXT("        cancel\n            700ms..900ms window Shared\n    }\n}"), *(Folder / TEXT("Shared.dskl")))
				|| !Doc.Open(Root, Error) || !Doc.Valid())
			{
				Test.AddError(Doc.Diagnostics().IsEmpty() ? TEXT("Cannot open fixture. ") + Error : Doc.Diagnostics()[0].Diagnostic.Message);
				return false;
			}
			const auto* First = Doc.FindAction(TEXT("Main.Cast"));
			const auto* Second = Doc.FindAction(TEXT("Main.Other"));
			if (!Test.TestTrue(TEXT("Load local and shared clips"), First && First->Clips.Num() == 6 && Second && Second->Clips.Num() == 2)) { return false; }
			for (const auto& Clip : First->Clips) { Cast.Add(Clip.StableId); }
			for (const auto& Clip : Second->Clips) { Other.Add(Clip.StableId); }
			return true;
		}

		~FFixture()
		{
			if (!bOwned) { return; }
			auto& Files = IFileManager::Get();
			for (const auto* Name : { TEXT("Arena.dsks"), TEXT("Attack.dsk"), TEXT("Shared.dskl") }) { Files.Delete(*(Folder / Name)); }
			Files.DeleteDirectory(*Folder, false, false);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTranslate, "DreamSkill.Editor.Workspace.MultiMove.RoundTrip",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTranslate::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		const TArray<FGuid> Ids = { F.Cast[2], F.Cast[0], F.Cast[1] };
		auto& Doc = F.Doc;
		if (!Doc.MoveClips(Ids, 100, F.Error)) { AddError(F.Error); return false; }
		const FString Expected = F.Original.Replace(TEXT("@Open..50%"), TEXT("@Open+100ms..60%"))
			.Replace(TEXT("@Open+2f"), TEXT("@Open+4f")).Replace(TEXT("8f..@End-0.2s"), TEXT("10f..@End-0.1s"));
		TestTrue(TEXT("Only the selected expressions change, including local fps, point and anchor offset units"),
			Doc.Current() == TEXT("Attack.dsk") && Doc.Text().Equals(Expected, ESearchCase::CaseSensitive) && Doc.Dirty() && Doc.MatchesDisk(Doc.Current()));
		const auto* Action = Doc.FindAction(TEXT("Main.Cast"));
		TestTrue(TEXT("Compiled hit remains a point and retains its stable ID"), Action && Action->Clips.Num() == 6 &&
			Action->Clips[1].StableId == F.Cast[1] && Action->Clips[1].StartMs == 300 && Action->Clips[1].EndMs == INDEX_NONE);
		TestTrue(TEXT("Zero delta adds no history"), Doc.MoveClips(Ids, 0, F.Error) && Doc.Undo() && !Doc.Dirty() &&
			Doc.Text().Equals(F.Original, ESearchCase::CaseSensitive) && !Doc.Undo());
		TestTrue(TEXT("Redo as one gesture, then move backward"), Doc.Undo(true) && Doc.Text().Equals(Expected, ESearchCase::CaseSensitive) &&
			Doc.MoveClips(Ids, -100, F.Error) && Doc.Text().Equals(F.Original, ESearchCase::CaseSensitive));
		TestTrue(TEXT("Absolute edit still resizes one window"), Doc.MoveClip(F.Cast[0], 150, 650, F.Error) &&
			Doc.Text().Contains(TEXT("@Open+50ms..65% window Link // keep\r\n")));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReject, "DreamSkill.Editor.Workspace.MultiMove.AtomicFailure",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FReject::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!F.Open(*this)) { return false; }
		auto& Doc = F.Doc;
		const auto& Id = F.Cast;
		const TArray<FGuid> Both = { Id[3], Id[4] };
		// The first range would collide if moved in isolation. Validate only the final pair.
		if (!TestTrue(TEXT("Atomic translation through occupied time"), Doc.MoveClips(Both, 200, F.Error) && Doc.Undo()
			&& Doc.Select(TEXT("Arena.dsks")))) { AddError(F.Error); return false; }
		const FString Before = Doc.Set().Fingerprint;
		auto Reject = [&](const TArray<FGuid>& Selection, int32 Delta)
		{
			return !Doc.MoveClips(Selection, Delta, F.Error) && !F.Error.IsEmpty() && Doc.Valid() && !Doc.Dirty() &&
				Doc.Current() == TEXT("Arena.dsks") && Doc.Set().Fingerprint == Before && Doc.Diagnostics().IsEmpty();
		};
		TestTrue(TEXT("Empty, duplicate, stale or mixed action"), Reject({}, 10) && Reject({Id[0], Id[0]}, 10) &&
			Reject({Id[0], FGuid::NewGuid()}, 10) && Reject({Id[0], F.Other[1]}, 10));
		TestTrue(TEXT("Shared template, underflow, range overflow and large deltas"), Reject({Id[0], Id[5]}, 10) &&
			Reject({Id[1], Id[0]}, -101) && Reject({Id[0], Id[2]}, 201) && Reject(Both, MAX_int32) && Reject(Both, MIN_int32));
		TestTrue(TEXT("Compiler overlap and runtime master clock failure are inert"),
			Reject({Id[0], Id[3]}, 150) && Reject(F.Other, 10));
		TestTrue(TEXT("Redo survives every rejection"), Doc.Undo(true) && Doc.Text().Contains(TEXT("400ms..500ms play AS_B")));
		return !HasAnyErrors();
	}
}
#endif
