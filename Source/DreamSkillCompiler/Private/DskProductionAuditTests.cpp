// Copyright DreamMoon. All Rights Reserved.

#include "DskProductionAudit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskProductionCommand.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace UE::DreamSkill::Compiler::ProductionTests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSnapshotTest, "DreamSkill.Compiler.Production.Snapshot",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSnapshotTest::RunTest(const FString&)
	{
		const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp") / FGuid::NewGuid().ToString());
		auto& FS = IFileManager::Get();
		if (FS.DirectoryExists(*Folder) || !FS.MakeDirectory(*Folder, true)) { return false; }
		TArray<FString> Created;
		ON_SCOPE_EXIT
		{
			for (const auto& File : Created) { FS.Delete(*File); }
			FS.DeleteDirectory(*(Folder / TEXT("Kits")), false, false);
			FS.DeleteDirectory(*Folder, false, false);
		};
		auto Put = [&](const TCHAR* Name, const TCHAR* Source)
		{
			const FString File = Folder / Name;
			if (!FFileHelper::SaveStringToFile(Source, *File, FFileHelper::EEncodingOptions::ForceUTF8, &FS, FILEWRITE_NoReplaceExisting)) { return false; }
			Created.Add(File);
			return true;
		};
		const FString Entry = TEXT("Kits/Pilot.dsks");
		const FString Skill = TEXT("Kits/Guard.dsk");
		if (!FS.MakeDirectory(*(Folder / TEXT("Kits"))) ||
			!Put(*Entry, TEXT("SkillSet Pilot { Skills { Slot = Guard } }")) ||
			!Put(*Skill, TEXT("Skill Guard {\r\n Entry = Rest\r\n Ability = GA_DreamSkill\r\n Action Rest { Duration = 150ms }\r\n}")) ||
			!Put(TEXT("Kits/Other.json"), TEXT("not a skill")) ||
			!Put(TEXT("Kits/Guard.txt"), TEXT("scratch"))) { return false; }

		FSourceCollection Disk;
		FProductionAudit Audit;
		TestTrue(TEXT("Directory snapshot"), Disk.Scan(Folder));
		TestEqual(TEXT("Unrelated documents excluded"), Disk.Files.Num(), 2);
		TestTrue(TEXT("BOM excluded, CRLF retained"), Disk.Files.FindRef(Skill).StartsWith(TEXT("Skill Guard {\r\n")));
		FString Text;
		TestFalse(TEXT("No absolute root escape"), Disk.Read(Folder / TEXT("../Guard.dsk"), Text));
		TestTrue(TEXT("Exact relative path"), Disk.Read(Folder / Skill, Text));
		Audit.Run(Disk);
		if (!TestTrue(TEXT("Linked set"), Audit.Passed() && Audit.Entries.Num() == 1)) { return false; }
		const FString Before = Audit.Entries[0].Fingerprint;
		TestTrue(TEXT("Affected set from nested source"), Audit.AffectedSets(Skill).Contains(Entry));
		TestTrue(TEXT("Nested source in report"), Audit.Entries[0].Sources.Contains(Skill));
		// A missing dependency should not lead to an implicit disk read after this point.
		Disk.Files.Remove(Skill);
		Audit.Run(Disk);
		TestFalse(TEXT("Disk cannot repair an incomplete snapshot"), Audit.Passed());

		FSourceCollection Mixed;
		TMap<FString, FString> Overlay;
		Overlay.Add(Folder / Skill, Text.Replace(TEXT("150ms"), TEXT("340ms")));
		TestTrue(TEXT("Overlay applies to the selected source only"), Mixed.Scan(Folder, Overlay));
		Audit.Run(Mixed);
		TestTrue(TEXT("Draft changes the compiled fingerprint"), Audit.Passed() && Audit.Entries[0].Fingerprint != Before);
		const auto Report = Audit.Report(Mixed, TEXT("*"), Skill);
		TSharedPtr<FJsonObject> Json;
		TestTrue(TEXT("Report is portable and includes draft status"),
			!Report.Contains(Folder) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Report), Json)
			&& Json->GetArrayField(TEXT("references")).Num() && Json->GetArrayField(TEXT("unsaved")).Num() == 1
			&& Json->GetArrayField(TEXT("affectedSets")).Num() == 1);
		TestEqual(TEXT("Stable output order"), Audit.Report(Mixed, TEXT("*"), Skill), Report);
		TestTrue(TEXT("Reading the snapshot did not save changes"), Disk.Scan(Folder) && Disk.Files.FindRef(Skill) == Text);

		if (!Put(TEXT("Kits/Forgotten.dskl"), TEXT("Library Forgotten {")) ||
			!Put(TEXT("Kits/Broken.dsks"), TEXT("SkillSet Broken { Skills { Slot = Missing } }"))) { return false; }
		TestTrue(TEXT("Reading does not parse"), Disk.Scan(Folder));
		Audit.Run(Disk);
		TestTrue(TEXT("One bad set does not suppress the rest"), !Audit.Passed() && Audit.Entries.Num() == 2
			&& Audit.Entries[1].bValid && Audit.Problems.ContainsByPredicate([](const auto& P) { return P.File == TEXT("Kits/Forgotten.dskl"); }));
		Audit.Run(Disk, false, [](const FString&) { return false; });
		TestTrue(TEXT("Cancelled checks cannot pass"), Audit.bCancelled && !Audit.Passed());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FContractsTest, "DreamSkill.Compiler.Production.Contracts",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FContractsTest::RunTest(const FString&)
	{
		FSourceCollection Sources;
		Sources.Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp/Review"));
		Sources.Files.Add(TEXT("Base.dsks"), TEXT("SkillSet Base { Skills { Move = Guard } }"));
		Sources.Files.Add(TEXT("Guard.dsk"), TEXT("Skill Guard {\n Entry = Rest\n Ability = GA_DreamSkill\n Action Rest { Duration = 55ms }\n}"));
		Sources.Files.Add(TEXT("Rig.preview.json"), TEXT(R"({"Version":1,"Mesh":"/Game/Hero.Hero","Resources":{}})"));
		Sources.Files.Add(TEXT("Base.preview.json"), TEXT(R"({"Version":2,"Base":"Rig.preview.json"})"));
		FProductionAudit Audit;
		Audit.Run(Sources);
		TestTrue(TEXT("Profile roots affect their entry without loading the mesh"), Audit.Passed() &&
			Audit.AffectedSets(TEXT("Rig.preview.json")).Contains(TEXT("Base.dsks")));
		Sources.Files.Add(TEXT("Rig.preview.json"), TEXT(R"({"Version":1,"Mesh":"/Engine/BasicShapes/Cube.Cube","Resources":{}})"));
		Audit.Run(Sources, true);
		TestTrue(TEXT("A present static mesh cannot serve as a preview character"), Audit.Problems.ContainsByPredicate(
			[](const auto& P) { return P.Code == TEXT("DSK8223"); }));
		Sources.Files.Add(TEXT("Base.preview.json"), TEXT(R"({"Version":2,"Base":"Missing.preview.json"})"));
		Audit.Run(Sources);
		TestTrue(TEXT("Missing preview parent reported"), !Audit.Passed() && Audit.Problems.ContainsByPredicate(
			[](const auto& P) { return P.Code == TEXT("DSK8213"); }));
		Sources.Files.Remove(TEXT("Base.preview.json"));
		Sources.Files.Add(TEXT("Gear.loadouts.json"), TEXT(R"({
			"Version":1,"Characters":{"Pilot":{"Base":"Base"}},"Weapons":{},
			"Loadouts":{"Trial":{"Character":"Pilot","Weapons":[]}}
		})"));
		Audit.Run(Sources);
		TestTrue(TEXT("Unmaterialized loadout fails the review"), Audit.Problems.ContainsByPredicate(
			[](const auto& P) { return P.Code == TEXT("DSK8217"); }));
		Sources.Files.Remove(TEXT("Gear.loadouts.json"));
		Sources.Files.Add(TEXT("Trial.dsks"), TEXT("// DreamSkill.Loadout/1 Gear.loadouts.json missing\nSkillSet Trial : Base {}"));
		Audit.Run(Sources);
		TestTrue(TEXT("Removed outputs remain visible"), Audit.Problems.ContainsByPredicate(
			[](const auto& P) { return P.Code == TEXT("DSK8220"); }));
		const TArray<FString> Legacy{TEXT("Check"), TEXT("Root=Skill")};
		TestFalse(TEXT("Legacy modes untouched"), Command::RunProduction(Legacy).IsSet());
		return !HasAnyErrors();
	}
}
#endif
