// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCompiler.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Assembly
{
	using namespace Compiler;

	static const FString SetText = TEXT(R"DSK(SkillSet Rin {
    Character = BP_Rin
    Backend = GAS
    FrameRate = 60
    InputBuffer = 0.18s
    Skills {
        Sword = Slash
        Reserve = Slash
    }
    InputGroups { Attack = [Input.Light] }
    Inputs { IA_Light = Input.Light }
    Animation {
        Channels { Body = Slot(FullBody, Group = Main) }
    }
})DSK");

	static const FString SkillText = TEXT(R"DSK(Skill Slash {
    Entry = A1
    Action A1 {
        Duration = 1s
        Timeline {
            anim
                0s play AS_Test on Body master
            combo
                24f..600ms window Chain
        }
        Transitions { Finish -> End on Completed }
    }
})DSK");

	struct FFixture
	{
		const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp")
			/ (TEXT("DreamSkillAssembly_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		const FString SetFile = Folder / TEXT("Rin.dsks");
		const FString SkillFile = Folder / TEXT("Slash.dsk");
		const FString DraftFile = Folder / TEXT("Draft.dsk");
		bool bOwned = false;

		static bool Write(const FString& File, const FString& Text)
		{
			return FFileHelper::SaveStringToFile(Text, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		}

		bool Open()
		{
			bOwned = !FPaths::DirectoryExists(Folder) && IFileManager::Get().MakeDirectory(*Folder, true);
			return bOwned && Write(SetFile, SetText) && Write(SkillFile, SkillText);
		}

		~FFixture()
		{
			if (!bOwned) { return; }
			IFileManager& Files = IFileManager::Get();
			Files.Delete(*DraftFile);
			Files.Delete(*SkillFile);
			Files.Delete(*SetFile);
			Files.DeleteDirectory(*Folder, false, false);
		}

		bool Build(FAutomationTestBase& Test, FCompiledSet& Out) const
		{
			TArray<FIssue> Issues;
			if (!CompileSet(SetFile, Out, Issues) || !Issues.IsEmpty())
			{
				for (const FIssue& Issue : Issues)
				{
					Test.AddError(Issue.File + TEXT(": ") + Issue.Diagnostic.Code + TEXT(" ") + Issue.Diagnostic.Message);
				}
				if (Issues.IsEmpty()) { Test.AddError(TEXT("CompileSet failed without a diagnostic.")); }
				return false;
			}
			return true;
		}
	};

	static const FDreamSkillAction* FindAction(const FCompiledSet& Set, FName Slot)
	{
		const auto* Skill = Set.Slots.Find(Slot);
		return Skill ? Skill->FindAction(TEXT("A1")) : nullptr;
	}

	static const FDreamSkillRoute* FindRoute(const FCompiledSet& Set, FName From)
	{
		return Set.Routes.FindByPredicate([From](const FDreamSkillRoute& Route)
		{
			return Route.From == From && Route.Edge.Id == TEXT("Finish");
		});
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskAssemblyIdentity, "DreamSkill.Compiler.Assembly.StableIds",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskAssemblyIdentity::RunTest(const FString& Parameters)
	{
		FFixture Files;
		FCompiledSet Original;
		if (!TestTrue(TEXT("Write isolated set"), Files.Open()) || !Files.Build(*this, Original)) { return false; }
		TestTrue(TEXT("Resolved set and channels"), Original.SetId == TEXT("Rin") && Original.FrameRate == 60 && Original.InputBufferMs == 180
			&& Original.Channels.FindRef(TEXT("Body")) == TEXT("FullBody") && Original.Inputs.FindRef(TEXT("IA_Light")) == TEXT("Input.Light"));
		TestTrue(TEXT("One dependency per file despite shared skill"), Original.SourceFile.EndsWith(TEXT("/Rin.dsks")) && FPaths::IsRelative(Original.SourceFile)
			&& Original.Dependencies.Num() == 2 && Original.Dependencies.Contains(TEXT("Rin.dsks")) && Original.Dependencies.Contains(TEXT("Slash.dsk")));
		TestTrue(TEXT("Character and input symbols await binding"), Original.DeferredBindings.Contains(TEXT("BP_Rin"))
			&& Original.DeferredBindings.Contains(TEXT("IA_Light")));
		const auto* A = FindAction(Original, TEXT("Sword"));
		const auto* B = FindAction(Original, TEXT("Reserve"));
		const auto* Edge = FindRoute(Original, TEXT("Sword.A1"));
		const auto* OtherEdge = FindRoute(Original, TEXT("Reserve.A1"));
		if (!TestTrue(TEXT("Both slot trees compiled"), A && B && Edge && OtherEdge && A->Clips.Num() == 2 && B->Clips.Num() == 2)) { return false; }
		TestTrue(TEXT("Slot scopes distinguish action, clip and route identities"), A->StableId.IsValid() && A->StableId != B->StableId
			&& A->Clips[1].StableId.IsValid() && A->Clips[1].StableId != B->Clips[1].StableId
			&& Edge->StableId.IsValid() && Edge->StableId != OtherEdge->StableId);
		TestTrue(TEXT("Frame resolved in set and source stored relatively"), A->Clips[1].StartMs == 400 && Edge->Edge.SourceFile == TEXT("Slash.dsk"));

		FFixture Copy;
		FCompiledSet Duplicate;
		if (!TestTrue(TEXT("Write independent copy with unrelated broken draft"), Copy.Open() && FFixture::Write(Copy.DraftFile, TEXT("Skill Draft {")))
			|| !Copy.Build(*this, Duplicate)) { return false; }
		TestTrue(TEXT("Fingerprint independent of source root and unused drafts"), !Original.Fingerprint.IsEmpty()
			&& Original.Fingerprint == Duplicate.Fingerprint && Original.Dependencies == Duplicate.Dependencies);

		TestNotEqual(TEXT("Separate sources have distinct publication owners"), Original.SourceFile, Duplicate.SourceFile);
		FCompiledSet Retimed;
		if (!TestTrue(TEXT("Retime the same window"), FFixture::Write(Files.SkillFile, SkillText.Replace(TEXT("24f"), TEXT("27f"))))
			|| !Files.Build(*this, Retimed)) { return false; }
		const auto* After = FindAction(Retimed, TEXT("Sword"));
		const auto* AfterEdge = FindRoute(Retimed, TEXT("Sword.A1"));
		if (!TestTrue(TEXT("Recompiled track and route"), After && AfterEdge && After->Clips.Num() == 2)) { return false; }
		TestTrue(TEXT("Retime changes content and fingerprint"), After->Clips[1].StartMs == 450 && After->FindWindow(TEXT("Chain"))
			&& After->FindWindow(TEXT("Chain"))->StartMs == 450 && Original.Fingerprint != Retimed.Fingerprint);
		TestTrue(TEXT("Retime retains stable IDs"), A->StableId == After->StableId && Edge->StableId == AfterEdge->StableId
			&& A->Clips[0].StableId == After->Clips[0].StableId && A->Clips[1].StableId == After->Clips[1].StableId);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskAssemblyProtection, "DreamSkill.Compiler.Assembly.RetainLastGood",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskAssemblyProtection::RunTest(const FString& Parameters)
	{
		FFixture Files;
		FCompiledSet Output;
		if (!TestTrue(TEXT("Write isolated set"), Files.Open()) || !Files.Build(*this, Output)) { return false; }
		const FString Fingerprint = Output.Fingerprint;
		const auto* Original = FindAction(Output, TEXT("Sword"));
		if (!TestTrue(TEXT("Valid original"), Original && Original->Clips.Num() == 2)) { return false; }
		const FGuid OriginalId = Original->StableId;
		const FString Arguments = Original->Clips[0].Arguments;
		TArray<FIssue> Issues;
		auto Reject = [&](const TCHAR* Code)
		{
			TestFalse(TEXT("Invalid set rejected"), CompileSet(Files.SetFile, Output, Issues));
			TestTrue(FString(TEXT("Reported ")) + Code, Issues.ContainsByPredicate([Code](const FIssue& Issue) { return Issue.Diagnostic.Code == Code; }));
			const auto* StillValid = FindAction(Output, TEXT("Sword"));
			TestTrue(TEXT("Last good output intact"), Output.Fingerprint == Fingerprint && Output.Slots.Num() == 2 && Output.Routes.Num() == 2
				&& StillValid && StillValid->StableId == OriginalId && StillValid->Clips.Num() == 2 && StillValid->Clips[0].Arguments == Arguments);
		};
		if (!TestTrue(TEXT("Break channel"), FFixture::Write(Files.SkillFile, SkillText.Replace(TEXT("on Body"), TEXT("on Missing"))))) { return false; }
		Reject(TEXT("DSK3102"));
		if (!TestTrue(TEXT("Unmapped input"), FFixture::Write(Files.SkillFile, SkillText.Replace(TEXT("on Completed"), TEXT("on Input.Unknown"))))) { return false; }
		Reject(TEXT("DSK2101"));
		if (!TestTrue(TEXT("Bad input group"), FFixture::Write(Files.SkillFile, SkillText)
			&& FFixture::Write(Files.SetFile, SetText.Replace(TEXT("[Input.Light]"), TEXT("[Input.Unknown]"))))) { return false; }
		Reject(TEXT("DSK2101"));
		if (!TestTrue(TEXT("Reference missing source"), FFixture::Write(Files.SkillFile, SkillText)
			&& FFixture::Write(Files.SetFile, SetText.Replace(TEXT("Sword = Slash"), TEXT("Sword = Missing"))))) { return false; }
		Reject(TEXT("DSK1103"));
		if (!TestTrue(TEXT("Mismatched document header"), FFixture::Write(Files.SetFile, SetText)
			&& FFixture::Write(Files.SkillFile, SkillText.Replace(TEXT("Skill Slash"), TEXT("Skill Wrong"))))) { return false; }
		Reject(TEXT("DSK1101"));
		if (!TestTrue(TEXT("Restore valid input"), FFixture::Write(Files.SkillFile, SkillText))) { return false; }
		TestTrue(TEXT("Recompile clears previous errors and reproduces original fingerprint"),
			CompileSet(Files.SetFile, Output, Issues) && Issues.IsEmpty() && Output.Fingerprint == Fingerprint);
		return true;
	}
}
#endif
