// Copyright DreamMoon. All Rights Reserved.

#include "DskReferenceIndex.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Compiler::ReferenceTests
{
	static bool Has(const TArray<FSourceReference>& Rows, const TCHAR* Kind, const TCHAR* Symbol, const TCHAR* Use,
		const TCHAR* Definition, const TCHAR* Set = TEXT(""))
	{
		return Rows.ContainsByPredicate([&](const FSourceReference& R)
		{
			return !R.bDefinition && R.Kind == Kind && R.Symbol == Symbol && R.Use.File == Use
				&& R.Definition.File == Definition && R.Set == Set && R.Use.Column >= 1 && R.Use.Line >= 1;
		});
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReferenceClosure, "DreamSkill.Compiler.References.DraftClosure",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FReferenceClosure::RunTest(const FString&)
	{
		const FString Root = FPaths::ProjectSavedDir() / TEXT("InMemory");
		TMap<FString, FString> Files;
		Files.Add(TEXT("A/Core.dsks"), TEXT(R"DSK(SkillSet Core {
    Skills { Attack = Base }
    Tree = "Play.dtr"
    Inputs { IA_Start = Input.Fire }
    Animation { Channels { Body = Slot(DefaultSlot) } }
})DSK"));
		Files.Add(TEXT("A/Ice.dsks"), TEXT("SkillSet Ice : Core { Override Skills { Attack = Frost } }"));
		Files.Add(TEXT("A/Play.dtr"), TEXT(R"DSK(StateTree(Name="Test", Schema=SkillComponent) {
    SkillRoutes {
        Begin from Idle -> Attack.Cast on Input.Fire
        Override Attack.Cast.Exit -> Attack.Ender on Input.Fire.Released within Link
    }
})DSK"));
		Files.Add(TEXT("A/Base.dsk"), TEXT(R"DSK(Skill Base {
    Entry = Cast
    Hit Strike { Radius = 20cm }
    Action Cast {
        Duration = 240ms
        Stage = "Focus.dstage"
        Roles { Hero = Self }
        Markers { HitAt = 140ms }
        Timeline {
            hit
                @HitAt detect Strike
            anim
                0ms play AnimSet.Light on Body
            combo
                50ms..160ms window Link
        }
        Transitions { Exit -> End on Completed }
    }
    Action Ender { Duration = 100ms }
})DSK"));
		Files.Add(TEXT("A/Focus.dstage"), TEXT("stage Focus\n  duration 0.24s\n  shots\n    Head local (0,0,0) rot (0,0,0) of Hero fov 45\n  camera\n    0s cut -> Head hard\n  audio\n    0s sound /Game/Cast.Cast at Hero // no phantom references"));
		Files.Add(TEXT("A/Frost.dsk"), TEXT("\uFEFFuse \"Lib.dskl\" as L\r\nSkill Frost : Base {\r\n")
			TEXT("    Override Hit Strike = L.Hammer(L.Amount)\r\n    // L.Amount Attack.Cast\n}"));
		Files.Add(TEXT("A/Lib.dskl"), TEXT("Library Lib {\n    Const Float Amount = 1.0\n    Const Float value = 9.0\n    Template Hit Hammer(Float value) { Power = value }\n}"));
		Files.Add(TEXT("B/Base.dsk"), TEXT("Skill Base { Action Cast { Duration = 90ms } }"));
		Files.Add(TEXT("B/Core.dsks"), TEXT("SkillSet Core { Skills { Attack = Base } }"));
		Files.Add(TEXT("../Base.dsk"), TEXT("Skill Base {}"));
		FReferenceIndex Index;
		Index.Build(Root, Files);
		const auto& Rows = Index.References;
		TestTrue(TEXT("Both entries use base, never neighbouring folder"), Index.AffectedSets(TEXT("A/Base.dsk")) ==
			TArray<FString>{TEXT("A/Core.dsks"), TEXT("A/Ice.dsks")});
		TestTrue(TEXT("Only variant imports library"), Index.AffectedSets(FPaths::ConvertRelativePathToFull(Root / TEXT("A/Lib.dskl"))) ==
			TArray<FString>{TEXT("A/Ice.dsks")});
		TestTrue(TEXT("Archive sibling isolated"), Index.AffectedSets(TEXT("B/Base.dsk")) == TArray<FString>{TEXT("B/Core.dsks")});
		TestTrue(TEXT("Reject foreign relative path"), Index.Find({}, TEXT("../Base.dsk")).IsEmpty());
		TestTrue(TEXT("Alias-qualified callee"), Has(Rows, TEXT("Template"), TEXT("L.Hammer"), TEXT("A/Frost.dsk"), TEXT("A/Lib.dskl")));
		TestTrue(TEXT("Alias-qualified argument"), Has(Rows, TEXT("Constant"), TEXT("L.Amount"), TEXT("A/Frost.dsk"), TEXT("A/Lib.dskl")));
		TestTrue(TEXT("Template argument shadows the library constant"), Has(Rows, TEXT("Argument"), TEXT("value"), TEXT("A/Lib.dskl"), TEXT("A/Lib.dskl"))
			&& !Has(Rows, TEXT("Constant"), TEXT("value"), TEXT("A/Lib.dskl"), TEXT("A/Lib.dskl")));
		TestTrue(TEXT("Comments are not references"), Index.Find({}, TEXT("A/Frost.dsk"), 4).IsEmpty());
		TestTrue(TEXT("Derived hit replaces only one binding"), Has(Rows, TEXT("Hit"), TEXT("Strike"), TEXT("A/Base.dsk"), TEXT("A/Frost.dsk"), TEXT("A/Ice.dsks"))
			&& Has(Rows, TEXT("Hit"), TEXT("Strike"), TEXT("A/Base.dsk"), TEXT("A/Base.dsk"), TEXT("A/Core.dsks")));
		TestTrue(TEXT("Channel from parent"), Has(Rows, TEXT("Channel"), TEXT("Body"), TEXT("A/Base.dsk"), TEXT("A/Core.dsks"), TEXT("A/Ice.dsks")));
		TestTrue(TEXT("Qualified route action"), Has(Rows, TEXT("Action"), TEXT("Attack.Cast"), TEXT("A/Play.dtr"), TEXT("A/Base.dsk"), TEXT("A/Ice.dsks")));
		TestTrue(TEXT("Release resolves to input declaration"), Has(Rows, TEXT("Input"), TEXT("Input.Fire.Released"), TEXT("A/Play.dtr"), TEXT("A/Core.dsks"), TEXT("A/Ice.dsks")));
		TestTrue(TEXT("Window on overridden route"), Has(Rows, TEXT("Window"), TEXT("Attack.Cast.Link"), TEXT("A/Play.dtr"), TEXT("A/Base.dsk"), TEXT("A/Ice.dsks")));
		TestTrue(TEXT("Stage dependencies propagate to both sets"), Index.AffectedSets(TEXT("A/Focus.dstage")).Num() == 2);
#if DSK_WITH_STAGE
		TestTrue(TEXT("Camera cut to shot"), Has(Rows, TEXT("Shot"), TEXT("Head"), TEXT("A/Focus.dstage"), TEXT("A/Focus.dstage")));
		TestTrue(TEXT("External stage asset path"), Has(Rows, TEXT("Asset"), TEXT("/Game/Cast.Cast"), TEXT("A/Focus.dstage"), TEXT("")));
		TestTrue(TEXT("Shot to actor"), Has(Rows, TEXT("Role"), TEXT("Hero"), TEXT("A/Focus.dstage"), TEXT("A/Base.dsk"), TEXT("A/Core.dsks")));
#endif
		TestTrue(TEXT("Library definition finds the import alias"), Has(Index.Find(TEXT("Lib.Amount"), TEXT("A/Lib.dskl")),
			TEXT("Constant"), TEXT("L.Amount"), TEXT("A/Frost.dsk"), TEXT("A/Lib.dskl")));
		const auto Qualified = Index.Find(TEXT("Base.Cast"), TEXT("A/Base.dsk"));
		TestTrue(TEXT("Qualified skill finds routes under a different slot name"), Has(Qualified, TEXT("Action"), TEXT("Attack.Cast"),
			TEXT("A/Play.dtr"), TEXT("A/Base.dsk"), TEXT("A/Core.dsks")));
		TestFalse(TEXT("Qualified scope never includes another folder"), Qualified.ContainsByPredicate([](const auto& Row)
		{
			return Row.Use.File.StartsWith(TEXT("B/"));
		}));
		const auto Follow = Index.Find({}, TEXT("A/Play.dtr"), 3, 36);
		TestTrue(TEXT("Cursor on action brings back its declaration and entry use"), Follow.ContainsByPredicate([](const auto& Row)
		{
			return Row.bDefinition && Row.Symbol == TEXT("Base.Cast") && Row.Definition.Line == 4 && Row.Definition.Column == 12;
		}) && Has(Follow, TEXT("Action"), TEXT("Attack.Cast"), TEXT("A/Base.dsk"), TEXT("A/Base.dsk"), TEXT("A/Core.dsks")));
		Files[TEXT("A/Ice.dsks")] = TEXT("SkillSet Ice : Core { Override Skills { Attack = Missing } }");
		Index.Build(Root, Files);
		TestTrue(TEXT("Rebuild discards previous closure"), Index.AffectedSets(TEXT("A/Frost.dsk")).IsEmpty() &&
			Index.AffectedSets(TEXT("A/Lib.dskl")).IsEmpty() && Index.AffectedSets(TEXT("A/Focus.dstage")).Num() == 1);
		TestTrue(TEXT("Unresolved leaf can be repaired"), Index.AffectedSets(TEXT("A/Missing.dsk")) == TArray<FString>{TEXT("A/Ice.dsks")});
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReferenceCases, "DreamSkill.Compiler.References.RouteCases",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FReferenceCases::RunTest(const FString&)
	{
		TMap<FString, FString> Files;
		Files.Add(TEXT("Pack/Hero.dsks"), TEXT(R"DSK(SkillSet Hero {
    Skills { Fire = Shot }
    Tree = "Open.dtr"
    Inputs { IA_Fire = Input.Use }
})DSK"));
		Files.Add(TEXT("Pack/Heavy.dsks"), TEXT(R"DSK(SkillSet Heavy : Hero {
    Override Skills { Fire = Charged }
    Override Tree = "HeavyTree.dtr"
    Override Inputs { IA_Fire = Input.Use }
})DSK"));
		Files.Add(TEXT("Pack/Shot.dsk"), TEXT(R"DSK(Skill Shot {
    Entry = Cast
    Action Cast {
        Duration = 120ms
        Transitions { Finish -> End on Completed }
    }
    Action Other {
        Duration = 140ms
        Transitions { Finish -> End on Completed }
    }
})DSK"));
		Files.Add(TEXT("Pack/Charged.dsk"), TEXT(R"DSK(Skill Charged : Shot {
    Override Action Cast {
        Duration = 150ms
        Transitions { Finish -> End on Completed }
    }
})DSK"));
		Files.Add(TEXT("Pack/Open.dtr"), TEXT(R"DSK(StateTree(Name="A", Schema=SkillComponent) {
    SkillRoutes { Begin from Idle -> Fire.Cast on Input.Use }
})DSK"));
		Files.Add(TEXT("Pack/HeavyTree.dtr"), TEXT(R"DSK(StateTree(Name="B", Schema=SkillComponent) {
    SkillRoutes {
        Begin from Idle -> Fire.Cast on Input.Use
        Override Fire.Cast.Finish -> End on Completed
    }
})DSK"));
		Files.Add(TEXT("Elsewhere/Missing.dsks"), TEXT("SkillSet Missing {}"));
		const FString File = TEXT("Pack/Timing.cases.json");
		Files.Add(File, TEXT(R"DSK({
    "Sets": ["Hero", "Heavy", "Missing"],
    "Version": 1,
    "Cases": [{"Name":"A \"quoted\" path","Steps":[
        {"Ms":0,"Commands":["IA_Fire"],"State":"Fire.Cast","Edge":"Begin"},
        {"Edge":"Finish","State":"Idle","Ms":200}
    ]},{"Name":"Second","Steps":[
        {"Edge":"Begin","State":"Fire.Cast","Ms":0,"Commands":["Input.Use"]},
        {"Ms":50,"State":"Fire.Cast","Edge":"None","Commands":["IA_Fire.Released"]}
    ]}]
})DSK"));
		FReferenceIndex Index;
		const FString Root = FPaths::ProjectSavedDir();
		Index.Build(Root, Files);
		const auto& Rows = Index.References;
		TestTrue(TEXT("Suites resolve only loaded sibling targets"), Index.AffectedSets(File) ==
			TArray<FString>{TEXT("Pack/Heavy.dsks"), TEXT("Pack/Hero.dsks")});
		TestTrue(TEXT("Entry points back to the set"), Has(Rows, TEXT("CaseSet"), TEXT("Hero"), *File, TEXT("Pack/Hero.dsks"), TEXT("Pack/Hero.dsks")));
		TestTrue(TEXT("Per-set physical and logical commands"),
			Has(Rows, TEXT("CaseCommand"), TEXT("IA_Fire"), *File, TEXT("Pack/Hero.dsks"), TEXT("Pack/Hero.dsks"))
			&& Has(Rows, TEXT("CaseCommand"), TEXT("Input.Use"), *File, TEXT("Pack/Heavy.dsks"), TEXT("Pack/Heavy.dsks"))
			&& Has(Rows, TEXT("CaseCommand"), TEXT("IA_Fire.Released"), *File, TEXT("Pack/Heavy.dsks"), TEXT("Pack/Heavy.dsks")));
		TestTrue(TEXT("Inherited state uses the active member"),
			Has(Rows, TEXT("CaseState"), TEXT("Fire.Cast"), *File, TEXT("Pack/Shot.dsk"), TEXT("Pack/Hero.dsks"))
			&& Has(Rows, TEXT("CaseState"), TEXT("Fire.Cast"), *File, TEXT("Pack/Charged.dsk"), TEXT("Pack/Heavy.dsks")));
		TestTrue(TEXT("Override replaces the edge at this entry only"),
			Has(Rows, TEXT("CaseEdge"), TEXT("Finish"), *File, TEXT("Pack/HeavyTree.dtr"), TEXT("Pack/Heavy.dsks"))
			&& Rows.ContainsByPredicate([&](const auto& R)
			{
				return R.Kind == TEXT("CaseEdge") && R.Use.File == File && R.Use.Line == 6 && R.Use.Column == 18 &&
					R.Definition.File == TEXT("Pack/Shot.dsk") && R.Definition.Line == 5;
			}));
		TestTrue(TEXT("Each scenario starts in Idle even when fields are reordered"),
			Rows.FilterByPredicate([&](const auto& R) { return R.Kind == TEXT("CaseEdge") && R.Symbol == TEXT("Begin"); }).Num() == 4);
		TestFalse(TEXT("None and host states have no source site"), Rows.ContainsByPredicate([&](const auto& R)
		{
			return R.Use.File == File && (R.Symbol == TEXT("None") || R.Symbol == TEXT("Idle") || R.Symbol == TEXT("Missing"));
		}));
		Files[TEXT("Pack/Hero.dsks")].ReplaceInline(TEXT("IA_Fire = Input.Use"), TEXT("IA_Fire = Input.Use\n IA_Other = Input.Use"));
		Index.Build(Root, Files);
		TestFalse(TEXT("Do not guess the logical command owner when aliases share a trigger"),
			Has(Index.References, TEXT("CaseCommand"), TEXT("Input.Use"), *File, TEXT("Pack/Hero.dsks"), TEXT("Pack/Hero.dsks")));
		Files[File].ReplaceInline(TEXT("\"Version\": 1"), TEXT("\"Version\": 99"));
		Index.Build(Root, Files);
		TestTrue(TEXT("No references or impacts from a rejected schema"), Index.Find({}, File).IsEmpty() && Index.AffectedSets(File).IsEmpty());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReferenceRecipes, "DreamSkill.Compiler.References.LoadoutsAndPreviews",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FReferenceRecipes::RunTest(const FString&)
	{
		TMap<FString, FString> Files;
		Files.Add(TEXT("Scout.dsks"), TEXT("SkillSet Scout { Skills { Shot = Arrow } }"));
		Files.Add(TEXT("Arrow.dsk"), TEXT("Skill Arrow {\n Action Cast {\n Timeline {\n anim\n   0ms play AnimSet.Fire on Body\n }\n }\n}"));
		Files.Add(TEXT("Scout.loadouts.json"), TEXT(R"DSK({
    "Version": 1,
    "Characters":{"Scout":{"Base":"Scout"}},
    "Weapons":{"Bow":{"Skills":{"Shot":"Arrow"}}},
    "Loadouts":{"ScoutBow":{"Character":"Scout","Weapons":["Bow"]}}
})DSK"));
		Files.Add(TEXT("Scout.preview.json"), TEXT(R"DSK({"Version":2,"Base":"Body.preview.json"})DSK"));
		Files.Add(TEXT("Body.preview.json"), TEXT(R"DSK({"Version":1,"Resources":{"AnimSet.Fire":"/Game/Anim.Anim"}})DSK"));
		FReferenceIndex Index;
		Index.Build(FPaths::ProjectSavedDir(), Files);
		TestTrue(TEXT("Planned output bound before publishing"), Index.AffectedSets(TEXT("Scout.loadouts.json")) ==
			TArray<FString>{TEXT("ScoutBow.dsks")});
		TestTrue(TEXT("Manifest slot resolves to sibling skill"), Has(Index.References, TEXT("Skill"), TEXT("Arrow"),
			TEXT("Scout.loadouts.json"), TEXT("Arrow.dsk")));
		TestTrue(TEXT("Weapon choice points back to kit"), Has(Index.References, TEXT("Weapon"), TEXT("Bow"),
			TEXT("Scout.loadouts.json"), TEXT("Scout.loadouts.json"), TEXT("ScoutBow.dsks")));
		TestTrue(TEXT("Profile dependency flows through base"), Index.AffectedSets(TEXT("Body.preview.json")) ==
			TArray<FString>{TEXT("Scout.dsks")});
		TestTrue(TEXT("Resource resolves to inherited binding"), Has(Index.References, TEXT("Binding"), TEXT("AnimSet.Fire"),
			TEXT("Arrow.dsk"), TEXT("Body.preview.json"), TEXT("Scout.dsks")));
		Files[TEXT("Scout.preview.json")] = TEXT(R"DSK({"Version":2,"Base":"Body.preview.json","Resources":{"AnimSet.Fire":null}})DSK");
		Index.Build(FPaths::ProjectSavedDir(), Files);
		TestTrue(TEXT("Explicit removal blocks inherited value"), Has(Index.References, TEXT("Binding"), TEXT("AnimSet.Fire"),
			TEXT("Arrow.dsk"), TEXT(""), TEXT("Scout.dsks")));
		return !HasAnyErrors();
	}
}
#endif
