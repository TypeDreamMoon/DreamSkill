// Copyright DreamMoon. All Rights Reserved.

#include "DskTemplateLibrary.h"

#include "DreamSkillCompiler.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::Templates::Tests
{
	struct FFixture
	{
		const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp")
			/ (TEXT("DreamSkillTemplates_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		const bool bOwned = !FPaths::DirectoryExists(Root) && IFileManager::Get().MakeDirectory(*Root, true);
		TArray<FString> Files, Folders;
		TArray<FTemplate> Items;
		TArray<FString> Errors;

		~FFixture()
		{
			if (!bOwned) { return; }
			IFileManager& Disk = IFileManager::Get();
			for (const auto& File : Files) { Disk.Delete(*File); }
			for (const auto& Folder : Folders) { Disk.DeleteDirectory(*Folder, false, false); }
			Disk.DeleteDirectory(*Root, false, false);
		}

		bool Write(const FString& File, const FString& Text)
		{
			const FString Path = Root / File;
			const FString Folder = FPaths::GetPath(Path);
			if (!bOwned || !IFileManager::Get().MakeDirectory(*Folder, true)) { return false; }
			Folders.AddUnique(Folder);
			Files.AddUnique(Path);
			return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		}

		void Remember(const FPreview& Result)
		{
			const FString Folder = FPaths::GetPath(Result.SetPath);
			Folders.AddUnique(Folder);
			for (const auto& Pair : Result.Sources) { Files.AddUnique(Folder / Pair.Key); }
		}

		const FTemplate* Find(const FString& Id) const
		{
			return Items.FindByPredicate([&](const FTemplate& Item) { return Item.Id == Id; });
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTemplateLibraryBuiltins, "DreamSkill.Templates.Library.CompileAndReopen",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTemplateLibraryBuiltins::RunTest(const FString& Parameters)
	{
		FFixture Fixture;
		Discover(Fixture.Items, Fixture.Errors, Fixture.Root);
		if (!TestTrue(TEXT("Clean built-in catalog"), Fixture.bOwned && Fixture.Errors.IsEmpty())) { return false; }
		for (const TCHAR* Id : { TEXT("Melee"), TEXT("Door"), TEXT("Projectile"), TEXT("Shield"), TEXT("Combo"), TEXT("Motion") })
		{
			const FTemplate* Item = Fixture.Find(Id);
			if (!TestTrue(Id, Item && !Item->bProject && Item->Missing.IsEmpty())) { return false; }
			const FOptions Options{Fixture.Root, Item->SetId, Item->SkillId};
			FPreview Draft, Written;
			FString Error;
			if (!Preview(*Item, Options, Draft, Error)) { AddError(Item->Id + TEXT("  ") + Error); return false; }
			TestFalse(TEXT("Preview does not create the set directory"), FPaths::DirectoryExists(FPaths::GetPath(Draft.SetPath)));
			if (!Create(*Item, Options, Written, Error, &Draft)) { AddError(Item->Id + TEXT("  ") + Error); return false; }
			Fixture.Remember(Written);
			Compiler::FCompiledSet Set;
			TArray<Compiler::FIssue> Issues;
			if (!TestTrue(TEXT("Recompile the exact dependency closure"), Compiler::CompileSet(Written.SetPath, Set, Issues)
				&& Set.Dependencies.Num() == Draft.Sources.Num() && Set.SetId == FName(*Options.SetId)
				&& Set.Backend != TEXT("GAS") && Written.State == Draft.State)) { return false; }
			const auto& Action = Written.Action;
			if (Item->Id == TEXT("Melee"))
			{
				const auto* Skill = Set.Slots.Find(TEXT("Strike"));
				const auto* Hit = Skill ? Skill->FindHit(TEXT("Edge")) : nullptr;
				TestTrue(TEXT("Search across fields and languages"), Item->Matches(TEXT("GUARD 命中")) && !Item->Matches(TEXT("近战 不存在")));
				TestTrue(TEXT("Training host geometry and timing"), Set.Backend == TEXT("TrainingProject")
					&& Written.State == TEXT("Strike.Swing") && Action.DurationMs == 480 && Action.HitEvents.Num() == 1
					&& Action.HitEvents[0].StartMs == 160 && Action.HitEvents[0].EndMs == 240 && Hit
					&& Hit->Power == TEXT("20") && Hit->Origin == TEXT("Self") && Hit->RadiusCm == 180.f);
			}
			else if (Item->Id == TEXT("Door"))
			{
				TestTrue(TEXT("Minimal execute contract"), Set.Backend == TEXT("Minimal") && Written.State == TEXT("Unlock.Open")
					&& Action.DurationMs == 250 && Action.Handlers.Num() == 1 && Action.Handlers[0].Event == TEXT("Execute")
					&& Action.Handlers[0].Calls.Num() == 1 && Action.Handlers[0].Calls[0] == TEXT("Emit(Door.Unlocked)"));
			}
			else if (Item->Id == TEXT("Combo"))
			{
				TestTrue(TEXT("Route tree included"), Draft.Sources.Contains(TEXT("Footwork.dtr")) && !Set.Routes.IsEmpty());
			}
			else if (Item->Id == TEXT("Motion"))
			{
				TestTrue(TEXT("Preview includes the resolved animation layer"), Written.Plan.Layers.Num() == 1
					&& Written.Plan.Layers[0].Source == TEXT("AS_Salute") && Written.Bindings.Contains(TEXT("AS_Salute")));
			}
		}
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTemplateLibraryCustom, "DreamSkill.Templates.Library.ProjectAndConflicts",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTemplateLibraryCustom::RunTest(const FString& Parameters)
	{
		FFixture Fixture;
		const FString Manifest = TEXT(R"JSON({"Version":1,"Id":"CustomDoor","SetId":"Home","SkillId":"Door","Title":"项目开门","Category":"测试","Description":"样例","Tags":["入口"],"Requires":["DreamSkill"]})JSON");
		const FString Set = TEXT("SkillSet Home {\n    Backend = Minimal\n    Skills { Door = Door }\n}\n");
		const FString Skill = TEXT("Skill Door {\n    Name = \"Door\"\n    Entry = Open\n    Action Open {\n")
			TEXT("        Duration = 250ms\n        Execute { Emit(Door.Unlocked) }\n")
			TEXT("        Transitions { Finish -> End on Completed }\n    }\n}\n// Door\n");
		if (!TestTrue(TEXT("Install local templates under a temporary root"),
			Fixture.Write(TEXT("A/Template.json"), Manifest) && Fixture.Write(TEXT("A/Home.dsks"), Set)
			&& Fixture.Write(TEXT("A/Door.dsk"), Skill) && Fixture.Write(TEXT("A/Unused.dsk"), TEXT("not a skill"))
			&& Fixture.Write(TEXT("B/Template.json"), Manifest.Replace(TEXT("CustomDoor"), TEXT("melee")))
			&& Fixture.Write(TEXT("C/Template.json"), Manifest.Replace(TEXT("CustomDoor"), TEXT("MissingPlugin"))
				.Replace(TEXT("DreamSkill"), TEXT("UninstalledDreamSkillFixture")))
			&& Fixture.Write(TEXT("D/Template.json"), Manifest.Replace(TEXT("Home"), TEXT("../Home"))))) { return false; }
		Discover(Fixture.Items, Fixture.Errors, Fixture.Root);
		const FTemplate* Item = Fixture.Find(TEXT("CustomDoor"));
		const FTemplate* Missing = Fixture.Find(TEXT("MissingPlugin"));
		const FTemplate* Melee = Fixture.Find(TEXT("Melee"));
		if (!TestTrue(TEXT("Project search, built-in ID protected, unsafe declaration excluded"),
			Item && Item->bProject && Item->Matches(TEXT("入口 测试")) && Item->Missing.IsEmpty()
			&& Missing && Missing->Missing.Num() == 1 && Melee && !Melee->bProject && Fixture.Errors.Num() == 2)) { return false; }

		const FOptions Options{Fixture.Root, TEXT("MyHouse"), TEXT("OpenGate")};
		FPreview Draft, Written;
		FString Error;
		TestTrue(TEXT("Disabled plugin prevents creation"), !Create(*Missing, Options, Written, Error)
			&& Error.Contains(TEXT("UninstalledDreamSkillFixture")));
		if (!Preview(*Item, Options, Draft, Error)) { AddError(Error); return false; }
		const auto* Renamed = Draft.Sources.Find(TEXT("OpenGate.dsk"));
		TestTrue(TEXT("Rename only declarations and equipped value"), Draft.State == TEXT("Door.Open") && Draft.Sources.Num() == 2
			&& Renamed && Renamed->Contains(TEXT("Skill OpenGate")) && Renamed->Contains(TEXT("\"Door\""))
			&& Renamed->Contains(TEXT("// Door")) && Renamed->Contains(TEXT("Emit(Door.Unlocked)")));
		if (!Fixture.Write(TEXT("A/Door.dsk"), Skill.Replace(TEXT("250ms"), TEXT("300ms")))) { return false; }
		TestTrue(TEXT("Changes after review require a new preview"), !Create(*Item, Options, Written, Error, &Draft)
			&& !FPaths::DirectoryExists(Fixture.Root / Options.SetId));
		if (!Create(*Item, Options, Written, Error)) { AddError(Error); return false; }
		Fixture.Remember(Written);
		FString Actual;
		TestTrue(TEXT("Never overwrite an existing set"), Fixture.Write(TEXT("MyHouse/OpenGate.dsk"), TEXT("user content"))
			&& !Create(*Item, Options, Draft, Error) && FFileHelper::LoadFileToString(Actual, *(Fixture.Root / TEXT("MyHouse/OpenGate.dsk")))
			&& Actual == TEXT("user content"));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTemplateLibrarySafety, "DreamSkill.Templates.Library.RejectUnsafeInput",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTemplateLibrarySafety::RunTest(const FString& Parameters)
	{
		FFixture Fixture;
		const FString Manifest = TEXT(R"JSON({"Version":1,"Id":"Rejected","SetId":"Home","SkillId":"Door","Title":"测试","Category":"测试","Description":"测试","Tags":[],"Requires":[]})JSON");
		if (!Fixture.Write(TEXT("Bad/Template.json"), Manifest)
			|| !Fixture.Write(TEXT("Bad/Home.dsks"), TEXT("SkillSet Home {\n    Skills { Unlock = Door }\n}\n"))
			|| !Fixture.Write(TEXT("Bad/Door.dsk"), TEXT("Skill Door {\n    Entry = Missing\n}\n"))) { return false; }
		Discover(Fixture.Items, Fixture.Errors, Fixture.Root);
		const FTemplate* Item = Fixture.Find(TEXT("Door"));
		const FTemplate* Invalid = Fixture.Find(TEXT("Rejected"));
		if (!TestTrue(TEXT("Fixtures found"), Item && Invalid)) { return false; }
		FPreview Draft;
		FString Error;
		const FOptions Options{Fixture.Root, TEXT("SafeSet"), TEXT("SafeSkill")};
		for (const TCHAR* Name : { TEXT("../Escape"), TEXT("A\\B"), TEXT("CON"), TEXT("None"), TEXT("two words"), TEXT("X\n}") })
		{
			TestTrue(TEXT("Reject unsafe set and skill names"), !Preview(*Item, {Fixture.Root, Name, Options.SkillId}, Draft, Error)
				&& !Preview(*Item, {Fixture.Root, Options.SetId, Name}, Draft, Error));
		}
		TestTrue(TEXT("Reject conflicting names and parent traversal"), !Preview(*Item, {Fixture.Root, TEXT("Gate"), TEXT("gate")}, Draft, Error)
			&& !Preview(*Item, {Fixture.Root / TEXT("../Other"), Options.SetId, Options.SkillId}, Draft, Error));
		TestTrue(TEXT("Compile errors leave the destination absent"), !Create(*Invalid, Options, Draft, Error) && !Error.IsEmpty()
			&& !FPaths::DirectoryExists(Fixture.Root / Options.SetId));
		TestTrue(TEXT("External libraries never escape the template root"), Fixture.Write(TEXT("Bad/Door.dsk"),
			TEXT("use \"../Other.dskl\" as Lib\nSkill Door {\n    Entry = Open\n    Action Open { Instant = true }\n}\n"))
			&& !Create(*Invalid, Options, Draft, Error) && Error.Contains(TEXT("DSK1102")) && !FPaths::DirectoryExists(Fixture.Root / Options.SetId));
		return !HasAnyErrors();
	}
}
#endif
