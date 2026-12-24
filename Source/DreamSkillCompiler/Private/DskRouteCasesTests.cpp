// Copyright DreamMoon. All Rights Reserved.

#include "DskRouteCases.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Compiler::RouteCaseTests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSchema, "DreamSkill.Compiler.RouteCases.Schema",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSchema::RunTest(const FString&)
	{
		const FString File = TEXT("Examples/Duel.cases.json");
		const FString Valid = TEXT(R"DSK({"Version":1,"Sets":["Hero","Other"],
			"Cases":[{"Name":"Walk","Steps":[{"Ms":0,"State":"Idle","Commands":[],"Tags":[],"Grants":[]}]}]})DSK");
		TArray<FString> Names;
		TArray<FIssue> Issues;
		TestTrue(TEXT("Recognize multi-target cases with UTF-8 BOM"), ReadRouteCaseSets(File,
			FString(TEXT("\ufeff")) + Valid, Names, Issues) && Names.Num() == 2 && Names[1] == TEXT("Other") && Issues.IsEmpty());
		auto Reject = [&](const TCHAR* From, const TCHAR* To)
		{
			const int32 Previous = Issues.Num();
			TestTrue(FString::Printf(TEXT("Reject %s as %s"), From, To), !ReadRouteCaseSets(File,
				Valid.Replace(From, To, ESearchCase::CaseSensitive), Names, Issues) && Names.IsEmpty() &&
				Issues.Num() == Previous + 1 && Issues.Last().File == File && Issues.Last().Diagnostic.Code == TEXT("DSK8301"));
		};
		Reject(TEXT("\"Version\":1"), TEXT("\"Version\":1,\"Version\":1"));
		Reject(TEXT("\"Version\":1"), TEXT("\"Version\":1,\"Typo\":0"));
		Reject(TEXT("\"Version\":1"), TEXT("\"Version\":true"));
		Reject(TEXT("\"Version\":1"), TEXT("\"Version\":2"));
		Reject(TEXT("\"Sets\""), TEXT("\"sets\""));
		Reject(TEXT("\"Hero\",\"Other\""), TEXT(""));
		Reject(TEXT("\"Other\""), TEXT("\"hero\""));
		Reject(TEXT("\"Other\""), TEXT("\"../Hero\""));
		Reject(TEXT("\"Other\""), TEXT("null"));
		Reject(TEXT("\"Name\""), TEXT("\"Name\":\"Beta\",\"Name\""));
		Reject(TEXT("\"Walk\""), TEXT("\"  \""));
		Reject(TEXT("\"Steps\""), TEXT("\"extra\":1,\"Steps\""));
		Reject(TEXT("\"Ms\":0"), TEXT("\"Ms\":0,\"ms\":1"));
		Reject(TEXT("\"Ms\":0"), TEXT("\"Ms\":0,\"Edge\":true"));
		Reject(TEXT("\"Ms\":0"), TEXT("\"Ms\":0.5"));
		Reject(TEXT("\"Ms\":0"), TEXT("\"Ms\":-1"));
		Reject(TEXT("\"Ms\":0"), TEXT("\"Ms\":\"0\""));
		Reject(TEXT("\"Ms\":0"), TEXT("\"Ms\":2147483648"));
		Reject(TEXT("\"Ms\":0"), TEXT("\"Ms\":1,\"State\":\"Idle\"},{\"Ms\":0"));
		Reject(TEXT("\"Ms\":0"), TEXT("\"Unmodeled\":0"));
		Reject(TEXT("\"Idle\""), TEXT("\"Gun..Cast\""));
		Reject(TEXT("\"Commands\":[]"), TEXT("\"Commands\":[\"IA_Tap\",\"IA_Tap\"]"));
		Reject(TEXT("\"Tags\":[]"), TEXT("\"Tags\":[true]"));
		Reject(TEXT("\"Grants\":[]"), TEXT("\"Grants\":\"Strike\""));
		Reject(TEXT("\"Grants\":[]"), TEXT("\"Grants\":[\"Nested.Grant\"]"));
		Reject(TEXT("\"Grants\":[]"), TEXT("\"Grants\":[]} ]},{\"Name\":\"Walk\",\"Steps\":[{\"Ms\":0,\"State\":\"Idle\""));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReplay, "DreamSkill.Compiler.RouteCases.Replay",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FReplay::RunTest(const FString&)
	{
		const FString File = TEXT("Shared.cases.json");
		const FString Source = TEXT(R"DSK({
			"Version":1,
			"Sets":["Archer","ArcherAlt"],
			"Cases":[
				{"Name":"Fast","Steps":[
					{"Ms":0,"Commands":["IA_Fire"],"Tags":["Mode.Awake"],"State":"Bow.Aim","Edge":"Start"},
					{"Ms":10,"Commands":["IA_Fire.Released"],"Grants":["Ready"],"State":"Bow.Fire","Edge":"Release"},
					{"Ms":110,"State":"Idle"}
				]},
				{"Name":"No tag","Steps":[{"Ms":0,"Commands":["Input.Fire"],"State":"Idle","Edge":"None"}]},
				{"Name":"No grant","Steps":[
					{"Ms":0,"Commands":["IA_Fire"],"Tags":["Mode.Awake"],"State":"Bow.Aim"},
					{"Ms":10,"Commands":["Input.Fire.Released"],"State":"Bow.Aim","Edge":"None"}
				]}
			]
		})DSK");
		auto Read = [](const FString& Path, FString& Out)
		{
			if (Path.EndsWith(TEXT("Archer.dsks")))
			{
				Out = TEXT(R"DSK(SkillSet Archer {
					Tree = "Bow.dtr"
					Skills { Bow = Shot }
					Inputs { IA_Fire = Input.Fire }
				})DSK");
			}
			else if (Path.EndsWith(TEXT("Shot.dsk")))
			{
				Out = TEXT(R"DSK(Skill Shot {
					Entry = Aim
					Ability = GA_DreamSkill
					Action Aim { Duration = 500ms }
					Action Fire { Duration = 100ms }
				})DSK");
			}
			else if (Path.EndsWith(TEXT("Bow.dtr")))
			{
				Out = TEXT(R"DSK(StateTree(Name="Archer/Combat", Schema=SkillComponent) {
					SkillRoutes {
						Start from Idle -> Bow.Aim on Input.Fire when HasTag(Self, Mode.Awake)
						Release from Bow.Aim -> Bow.Fire on Input.Fire.Released when HasGrant(Ready)
					}
				})DSK");
			}
			else { return false; }
			return true;
		};

		TArray<FIssue> Issues;
		FCompiledSet Set;
		const FString Entry = FPaths::ProjectDir() / TEXT(".tmp/RouteCases/Archer.dsks");
		if (!CompileDraft(Entry, Read, Set, Issues))
		{
			for (const auto& Issue : Issues) { AddError(Issue.Diagnostic.Message); }
			return false;
		}
		int32 Passed = -1;
		if (!VerifyRouteCases(Set, File, Source, Issues, Passed))
		{
			for (const auto& Issue : Issues) { AddError(Issue.Diagnostic.Message); }
			return false;
		}
		TestEqual(TEXT("Fresh state per case with native tag and grant guards"), Passed, 3);
		TestTrue(TEXT("Mismatch identifies case, time, expected and actual. Later cases still run"),
			!VerifyRouteCases(Set, File, Source.Replace(TEXT("\"Bow.Fire\""), TEXT("\"Bow.Other\"")), Issues, Passed)
			&& Passed == 2 && Issues.Num() == 1 && Issues.Last().Diagnostic.Code == TEXT("DSK8305")
			&& Issues.Last().Diagnostic.Span.Line > 1 && Issues.Last().Diagnostic.Message.Contains(TEXT("Fast"))
			&& Issues.Last().Diagnostic.Message.Contains(TEXT("10 ms"))
			&& Issues.Last().Diagnostic.Message.Contains(TEXT("Bow.Other")) && Issues.Last().Diagnostic.Message.Contains(TEXT("Bow.Fire")));
		TestTrue(TEXT("No edge and omitted edge are distinct"), !VerifyRouteCases(Set, File,
			Source.Replace(TEXT("\"Release\""), TEXT("\"None\"")), Issues, Passed) && Passed == 2 &&
			Issues.Num() == 2 && Issues.Last().Diagnostic.Code == TEXT("DSK8305"));
		TestTrue(TEXT("Unknown commands never pass via an idle expectation"), !VerifyRouteCases(Set, File,
			Source.Replace(TEXT("\"Input.Fire\""), TEXT("\"IA_Missing\"")), Issues, Passed)
			&& Passed == 2 && Issues.Last().Diagnostic.Code == TEXT("DSK8303"));
		TestTrue(TEXT("Reject unrelated set"), !VerifyRouteCases(Set, File,
			Source.Replace(TEXT("\"Archer\""), TEXT("\"Hero\"")), Issues, Passed)
			&& Passed == 0 && Issues.Last().Diagnostic.Code == TEXT("DSK8302"));
		for (auto& Route : Set.Routes)
		{
			if (Route.Edge.Id == TEXT("Release")) { Route.Edge.Guard = TEXT("CustomRule()"); }
		}
		TestTrue(TEXT("Do not invent project guard results"), !VerifyRouteCases(Set, File, Source, Issues, Passed)
			&& Passed == 1 && Issues.Last().Diagnostic.Code == TEXT("DSK8304")
			&& Issues.Last().Diagnostic.Message.Contains(TEXT("Unsupported guard")));
		return !HasAnyErrors();
	}
}
#endif
