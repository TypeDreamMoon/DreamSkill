// Copyright DreamMoon. All Rights Reserved.

#include "DskLoadouts.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Compiler::LoadoutTests
{
	struct FFixture
	{
		const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp/LoadoutSnapshot"));
		const FString Manifest = Folder / TEXT("Arsenal.loadouts.json");
		TMap<FString, FString> Files;
		TMap<FString, int32> Reads;
		TArray<FIssue> Issues;
		FLoadoutPlan Plan;

		FFixture()
		{
			Files.Add(Manifest, TEXT(R"DSK({
				"Version":1,
				"Characters":{"Pilot":{"Base":"PilotBase","Skills":{"Guard":"Block"}}},
				"Weapons":{"Caster":{"Skills":{"Shot":"Arrow"}},"Staff":{"Skills":{"Melee":"Sweep"}}},
				"Loadouts":{
					"Warm":{"Character":"Pilot","Weapons":["Staff","Caster"]},
					"Cold":{"Character":"Pilot","Weapons":["Caster","Staff"],"Overrides":{"Shot":"IceArrow"},"Tree":"Combat.dtr"}
				}
			})DSK"));
			Files.Add(Folder / TEXT("PilotBase.dsks"), TEXT(R"DSK(SkillSet PilotBase {
				Character = Pilot
				FrameRate = 60
				InputBuffer = 164ms
				Backend = GAS
				Skills { Dodge = Evade }
				Inputs { IA_Fire = Input.Fire }
				Animation { Channels { Body = Slot(DefaultSlot) } }
			})DSK"));
			Files.Add(Folder / TEXT("Combat.dtr"), TEXT(R"DSK(StateTree(Name="Skills/Combat", Schema=SkillComponent) {
				SkillRoutes {
					Start from Idle -> Shot.Cast on Input.Fire
				}
			})DSK"));
			for (const FString Id : {TEXT("Arrow"), TEXT("Sweep"), TEXT("Block"), TEXT("Evade")})
			{
				Files.Add(Folder / (Id + TEXT(".dsk")), TEXT("Skill ") + Id +
					TEXT(" {\n Entry = Cast\n Ability = GA_DreamSkill\n Action Cast { Duration = 180ms }\n}"));
			}
			Files.Add(Folder / TEXT("IceArrow.dsk"), TEXT("Skill IceArrow : Arrow {\n Override Action Cast { Duration = 500ms }\n}"));
		}

		bool Read(const FString& Path, FString& Source)
		{
			++Reads.FindOrAdd(Path);
			const FString* File = Files.Find(Path);
			if (!File) { return false; }
			Source = *File;
			return true;
		}

		bool Preview()
		{
			Reads.Reset();
			return PlanLoadoutsDraft(Manifest, [this](const FString& Path, FString& Text) { return Read(Path, Text); }, Plan, Issues);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskLoadoutProduction, "DreamSkill.Compiler.Loadouts.Production",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskLoadoutProduction::RunTest(const FString&)
	{
		FFixture F;
		if (!F.Preview())
		{
			for (const auto& Issue : F.Issues) { AddError(Issue.File + TEXT(" ") + Issue.Diagnostic.Message); }
			return false;
		}
		if (!TestEqual(TEXT("Two loadouts"), F.Plan.Outputs.Num(), 2)) { return false; }
		const auto& Cold = F.Plan.Outputs[0];
		const auto& Warm = F.Plan.Outputs[1];
		TestTrue(TEXT("Stable order and no writes"), Cold.Id == TEXT("Cold") && Warm.Id == TEXT("Warm") &&
			Cold.Status == ELoadoutStatus::New && !F.Files.Contains(Cold.Path));
		TestTrue(TEXT("Winning layer per slot"), Cold.SlotOrigins.FindRef(TEXT("Dodge")) == TEXT("Base.PilotBase") &&
			Cold.SlotOrigins.FindRef(TEXT("Guard")) == TEXT("Character.Pilot") &&
			Cold.SlotOrigins.FindRef(TEXT("Melee")) == TEXT("Weapon.Staff") &&
			Cold.SlotOrigins.FindRef(TEXT("Shot")) == TEXT("Override.Cold"));
		TestTrue(TEXT("A shared dependency is read only once per preview"), F.Reads.FindRef(F.Folder / TEXT("Arrow.dsk")) == 1);
		for (const auto& Item : F.Plan.Outputs) { F.Files.Add(Item.Path, Item.Source); }
		F.Files.Remove(F.Manifest);
		for (const auto& Item : F.Plan.Outputs)
		{
			FCompiledSet Set;
			const bool bCold = Item.Id == TEXT("Cold");
			if (!TestTrue(TEXT("No manifest needed by the old set compiler"), CompileDraft(Item.Path,
				[&](const FString& Path, FString& Text) { return F.Read(Path, Text); }, Set, F.Issues))) { return false; }
			TestTrue(TEXT("Shared character bindings"), Set.Character == TEXT("Pilot") && Set.Backend == TEXT("GAS") &&
				Set.InputBufferMs == 164 && Set.Inputs.FindRef(TEXT("IA_Fire")) == TEXT("Input.Fire") &&
				Set.Channels.FindRef(TEXT("Body")) == TEXT("DefaultSlot") && Set.Slots.Num() == 4);
			TestTrue(TEXT("Variant changes attack but not dodge"), Set.Slots.FindChecked(TEXT("Shot")).Actions[0].DurationMs == (bCold ? 500 : 180)
				&& Set.Slots.FindChecked(TEXT("Dodge")).Actions[0].DurationMs == 180);
			TestTrue(TEXT("Optional tree and exact fingerprint"), Set.Tree.IsNone() == !bCold && Set.Fingerprint == Item.Fingerprint);
		}
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskLoadoutReject, "DreamSkill.Compiler.Loadouts.Reject",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskLoadoutReject::RunTest(const FString&)
	{
		auto Reject = [this](const TCHAR* Find, const TCHAR* Replace, const TCHAR* Code)
		{
			FFixture F;
			F.Files.FindChecked(F.Manifest).ReplaceInline(Find, Replace, ESearchCase::CaseSensitive);
			TestTrue(FString::Printf(TEXT("Reject %s (%s)"), Replace, Code), !F.Preview() && F.Plan.Revision.IsEmpty() &&
				F.Issues.ContainsByPredicate([Code](const FIssue& Item) { return Item.Diagnostic.Code == Code; }));
		};
		Reject(TEXT("\"Version\":1"), TEXT("\"Version\":1,\"version\":1"), TEXT("DSK8101"));
		Reject(TEXT("\"Version\":1"), TEXT("\"Version\":\"1\""), TEXT("DSK8102"));
		Reject(TEXT("\"Version\":1"), TEXT("\"VERSION\":1"), TEXT("DSK8102"));
		Reject(TEXT("\"Cold\""), TEXT("\"warm\""), TEXT("DSK8101"));
		Reject(TEXT("\"Cold\""), TEXT("\"CON\""), TEXT("DSK8103"));
		Reject(TEXT("\"Cold\""), TEXT("\"PilotBase\""), TEXT("DSK8106"));
		Reject(TEXT("\"Character\":\"Pilot\""), TEXT("\"Character\":\"pilot\""), TEXT("DSK8104"));
		Reject(TEXT("\"Tree\":\"Combat.dtr\""), TEXT("\"Tree\":\"../Combat.dtr\""), TEXT("DSK8103"));
		Reject(TEXT("\"Caster\",\"Staff\""), TEXT("\"Caster\",\"Caster\""), TEXT("DSK8104"));
		Reject(TEXT("\"Melee\":\"Sweep\""), TEXT("\"Shot\":\"Sweep\""), TEXT("DSK8106"));
		Reject(TEXT("\"Guard\":\"Block\""), TEXT("\"Dodge\":\"Block\""), TEXT("DSK8106"));
		Reject(TEXT("\"Shot\":\"IceArrow\""), TEXT("\"shoot\":\"IceArrow\""), TEXT("DSK8107"));
		Reject(TEXT("\"Shot\":\"IceArrow\""), TEXT("\"shot\":\"IceArrow\""), TEXT("DSK8107"));
		Reject(TEXT("\"Shot\":\"IceArrow\""), TEXT("\"Shot\":\"../IceArrow\""), TEXT("DSK8103"));
		Reject(TEXT("\"Shot\":\"IceArrow\""), TEXT("\"Shot\":\"Missing\""), TEXT("DSK8104"));
		Reject(TEXT("\"Weapons\":{"), TEXT("\"Weapons\":{\"Other\":{\"Skills\":{\"Tap\":\"Unresolved\"}},"), TEXT("DSK8104"));
		Reject(TEXT("Combat.dtr"), TEXT("Missing.dtr"), TEXT("DSK8109"));

		FFixture F;
		F.Files.Add(F.Folder / TEXT("Warm.dsks"), TEXT("SkillSet Warm : PilotBase {}"));
		TestTrue(TEXT("Never replace a hand-written set"), !F.Preview() && F.Issues.Last().Diagnostic.Code == TEXT("DSK8108"));
		F.Files.Remove(F.Folder / TEXT("Warm.dsks"));
		auto& Base = F.Files.FindChecked(F.Folder / TEXT("PilotBase.dsks"));
		Base.ReplaceInline(TEXT("Character = Pilot"), TEXT("Character = Other"));
		TestTrue(TEXT("Reject mismatched character"), !F.Preview() && F.Issues.Last().Diagnostic.Code == TEXT("DSK8105"));
		Base.ReplaceInline(TEXT("Character = Other"), TEXT(""));
		TestTrue(TEXT("Supply a character for a generic base"), F.Preview() && F.Plan.Outputs[0].Source.Contains(TEXT("Character = Pilot")));
		return !HasAnyErrors();
	}
}
#endif
