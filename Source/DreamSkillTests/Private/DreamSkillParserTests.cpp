// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillParser.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Parsing
{
	using namespace Lang;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillCameraArrows, "DreamSkill.Lang.Parse.CameraArrows",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FSkillCameraArrows::RunTest(const FString& Parameters)
	{
		FDocument Doc;
		TArray<FDiagnostic> Errors;
		const FString Prefix = TEXT("Skill S {\n Action A {\n  Timeline {\n   camera\n    1ms ");
		const FString Suffix = TEXT("\n  }\n }\n}");
		for (const auto* Verb : { TEXT("cut -> Wide hard"), TEXT("whip -> Close"), TEXT("blend -> Hero 0.2s"), TEXT("blend back 0.2s") })
		{
			if (!TestTrue(Verb, Parse(Prefix + Verb + Suffix, Doc, Errors))) { return false; }
			const auto& Timed = Doc.Nodes.Last();
			TestEqual(TEXT("Preserve raw arguments"), Timed.Name + TEXT(" ") + Doc.Slice(Timed.ValueSpan), FString(Verb));
		}
		TestFalse(TEXT("Missing shot"), Parse(Prefix + TEXT("cut ->") + Suffix, Doc, Errors));
		TestFalse(TEXT("No arrow in other tracks"), Parse(Prefix.Replace(TEXT("camera"), TEXT("hit")) + TEXT("detect -> Name") + Suffix, Doc, Errors));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillParseStructure, "DreamSkill.Lang.Parse.Structure",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillParseStructure::RunTest(const FString& Parameters)
	{
		const FString Source = TEXT("\uFEFF// preserve\r\nuse \"Sword.dskl\" as S\r\n")
			TEXT("Skill 练习 : Base.Sword\n{\n")
			TEXT("    Override Hit Cut = S.Blade(2)\n")
			TEXT("    Action Swing {\n")
			TEXT("        Timeline {\n")
			TEXT("            include S.Flash(FX)\n")
			TEXT("            hit\n")
			TEXT("                @Impact-2f..@Impact+50ms detect Cut // sweep\n")
			TEXT("                75% detect EndHit\n")
			TEXT("        }\n")
			TEXT("        Transitions {\n")
			TEXT("            Follow -> Slash on Input.Light within Chain when CanAct(Self) && !Locked priority High else Recover\n")
			TEXT("        }\n")
			TEXT("    }\n}\r\n");
		FDocument Doc;
		TArray<FDiagnostic> Errors;
		if (!Parse(Source, Doc, Errors, TEXT("Practice.dsk")))
		{
			AddError(Errors.IsEmpty() ? TEXT("Parse failed.") : Errors[0].Message);
			return false;
		}
		TestTrue(TEXT("Exact source and filename"), Doc.Source.Equals(Source, ESearchCase::CaseSensitive) && Doc.FilePath == TEXT("Practice.dsk"));
		if (!TestTrue(TEXT("Separate import and skill"), Doc.Imports.Num() == 1 && Doc.Root == 1 && Doc.Nodes.Num() == 11)) return false;
		const FNode& Import = Doc.Nodes[Doc.Imports[0]];
		TestTrue(TEXT("Preserve import spelling"), Import.Name == TEXT("S") && Import.ImportPath == TEXT("Sword.dskl")
			&& Doc.Slice(Import.ValueSpan) == TEXT("\"Sword.dskl\""));
		const FNode& Root = Doc.Nodes[Doc.Root];
		TestTrue(TEXT("Inheritance"), Root.Name == TEXT("练习") && Root.Base == TEXT("Base.Sword")
			&& Doc.Slice(Root.HeaderSpan) == TEXT("Skill 练习 : Base.Sword"));
		TestTrue(TEXT("Override"), Doc.Nodes[2].bOverride && Doc.Slice(Doc.Nodes[2].ValueSpan) == TEXT("S.Blade(2)"));
		TestTrue(TEXT("Include"), Doc.Nodes[5].Kind == ENodeKind::Include && Doc.Nodes[5].Name == TEXT("S.Flash"));
		const FNode& Track = Doc.Nodes[6];
		const FNode& Timed = Doc.Nodes[7];
		TestTrue(TEXT("Track ownership"), Track.Kind == ENodeKind::Track && Track.Name == TEXT("hit") && Track.Children.Num() == 2
			&& Timed.Parent == 6 && Timed.Depth == 4 && Timed.Name == TEXT("detect"));
		TestTrue(TEXT("Line, column and exact range"), Timed.StartTime.Line == 10 && Timed.StartTime.Column == 17
			&& Doc.Slice(Timed.StartTime) == TEXT("@Impact-2f") && Doc.Slice(Timed.EndTime) == TEXT("@Impact+50ms")
			&& Doc.Slice(Timed.ValueSpan) == TEXT("Cut") && Doc.Nodes[8].EndTime.Length == 0);
		const FNode& Edge = Doc.Nodes.Last();
		TestTrue(TEXT("Edge clauses"), Edge.Kind == ENodeKind::Transition && Edge.Name == TEXT("Follow")
			&& Edge.Destination == TEXT("Slash") && Edge.Trigger == TEXT("Input.Light") && Edge.Window == TEXT("Chain")
			&& Doc.Slice(Edge.GuardSpan) == TEXT("CanAct(Self) && !Locked")
			&& Edge.Priority == TEXT("High") && Edge.Fallback == TEXT("Recover"));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillParseDocuments, "DreamSkill.Lang.Parse.Documents",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillParseDocuments::RunTest(const FString& Parameters)
	{
		FDocument Doc;
		TArray<FDiagnostic> Errors;
		TestTrue(TEXT("Template tracks and typed parameters"), Parse(
			TEXT("Library L {\nConst Time Buffer = 120ms\nTemplate Tracks Trail(FX system)\n{\n")
			TEXT("    vfx\n        @Start spawn system at Weapon\n}\nTemplate Action Idle(Time t) { Duration = t }\n}"),
			Doc, Errors, TEXT("L.dskl")) && Doc.Nodes.Num() == 7 && Doc.Nodes[2].Type == TEXT("Tracks") && Doc.Nodes[4].Kind == ENodeKind::Timed);
		TestTrue(TEXT("Skill slots and nested calls"), Parse(
			TEXT("SkillSet Team {\nSkills { Slot = Sword }\nChannels { Body = Slot(FullBody, Mask = All) }\n}"),
			Doc, Errors, TEXT("Team.dsks")) && Doc.Nodes.Num() == 5 && Doc.Nodes[0].Kind == ENodeKind::SkillSet);
		TestTrue(TEXT("Typed parameters, handlers and formulas"), Parse(
			TEXT("Skill Attack {\nParams { Float D = Clamp(1 + Caster.Damage / 2, 0, 10) }\n")
			TEXT("Action A {\nOnHit Cut once PerTarget { Apply(FX, Hit.Point) }\nOnHit Cut once PerAction { Shake(Camera) }\n}\n}"),
			Doc, Errors) && Doc.Nodes.Num() == 8 && Doc.Nodes[2].Kind == ENodeKind::Parameter && Doc.Nodes.Last().Kind == ENodeKind::Call);
		TestTrue(TEXT("Safe in-place reparse"), Parse(Doc.Source, Doc, Errors, Doc.FilePath) && Doc.Nodes.Num() == 8);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillParseErrors, "DreamSkill.Lang.Parse.Errors",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillParseErrors::RunTest(const FString& Parameters)
	{
		FDocument Doc;
		TArray<FDiagnostic> Errors;
		for (const TCHAR* Bad : {
			TEXT("Skill A {} Skill B {}"), TEXT("Skill A { Entry = }"), TEXT("Skill A { Entry = A Cost = 1 }"),
			TEXT("Skill A {\nX = 1\nX = 2\n}"), TEXT("Skill A { Value = F(X = 1, X = 2) }"),
			TEXT("Skill A { X = [One, Two) }"), TEXT("Skill A { Action B {"), TEXT("Skill A { X = 4 * }"),
			TEXT("Skill A { Action B { Transitions { Go -> End } } }"),
			TEXT("Skill A { Action B { Timeline {\n  audio\n  1s sound FX\n} } }"),
			TEXT("Skill A { Action B { Timeline {\n  audio\n} } }"),
			TEXT("Skill A { Action B { Timeline {\n anim\n   0s.. play FX\n} } }"),
			TEXT("use \"X.dskl\" as\nSkill A {}"), TEXT("Library L { Template Bad T() {} }")})
		{
			TestTrue(Bad, !Parse(Bad, Doc, Errors) && !Errors.IsEmpty() && Errors[0].Span.Line > 0 && Errors[0].Span.Column > 0);
		}
		TestTrue(TEXT("Extension mismatch"), !Parse(TEXT("Skill A {}"), Doc, Errors, TEXT("A.dsks")) && Errors[0].Code == TEXT("DSK2008"));
		TestTrue(TEXT("Missing expression points to its closing brace"), !Parse(TEXT("Skill A {\r\n    X = }\r\n"), Doc, Errors)
			&& Errors.Num() == 1 && Errors[0].Span.Line == 2 && Errors[0].Span.Column == 9);
		FSpan Span;
		TestTrue(TEXT("Whole marker"), ParseTime(TEXT(" @Impact-2f "), Span, Errors) && Span.Offset == 1 && Span.Length == 10);
		for (const TCHAR* Bad : {TEXT("10"), TEXT("@Impact+5%"), TEXT("1s..2s"), TEXT("20cm"), TEXT("2s // comment"), TEXT("2s\n")})
		{
			TestTrue(Bad, !ParseTime(Bad, Span, Errors) && !Errors.IsEmpty() && Span.Length == 0);
		}
		return !HasAnyErrors();
	}
}
#endif
