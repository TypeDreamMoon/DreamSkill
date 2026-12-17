// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillFormat.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Lang::FormatTests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillFormatLayoutTest, "DreamSkill.Lang.Format.Layout",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSkillFormatLayoutTest::RunTest(const FString& Parameters)
	{
		const FString Source = TEXT("\uFEFF\t// 保留 { 注释  \r\n")
			TEXT(" Skill Sword \t\r\n{\r\nName = \"// }\"   // A1\n  \t\r\n")
			TEXT(" Action A1 {\r Duration = 1.200s   \r\nTimeline {\r\n")
			TEXT("  hit\r\n// @Impact-2f\r\n    @Impact-2f..65% detect Cut  \r\n")
			TEXT(" \t}  \n } \t\r\n}  ");
		const FString Expected = TEXT("\uFEFF// 保留 { 注释  \r\n")
			TEXT("Skill Sword\r\n{\r\n    Name = \"// }\"   // A1\n\r\n")
			TEXT("    Action A1 {\r        Duration = 1.200s\r\n        Timeline {\r\n")
			TEXT("            hit\r\n                // @Impact-2f\r\n                @Impact-2f..65% detect Cut\r\n")
			TEXT("        }\n    }\r\n}");
		TArray<FDiagnostic> Diagnostics;
		FString Text;
		if (!TestTrue(TEXT("Format valid source"), Format(Source, Text, Diagnostics, TEXT("Sword.dsk")))) { return false; }
		TestTrue(TEXT("Exact spelling, comments, line breaks and indentation"), Text.Equals(Expected, ESearchCase::CaseSensitive));
		TestTrue(TEXT("In-place formatting is idempotent"), Format(Text, Text, Diagnostics)
			&& Text.Equals(Expected, ESearchCase::CaseSensitive));

		const FString Library = TEXT("Library Combat {\nTemplate Tracks Trail(FX system)\n{\nvfx\n @Impact-60ms spawn system at Weapon\n}\n}\n");
		TestTrue(TEXT("Template tracks also indent"), Format(Library, Text, Diagnostics, TEXT("Combat.dskl"))
			&& Text.Contains(TEXT("\n        vfx\n            @Impact-60ms spawn system at Weapon\n")));
		const FString Set = TEXT("SkillSet Rin {\n\tSkills { Sword = SwordCombo }  \r\n}\r\n");
		TestTrue(TEXT("Keep compact blocks"), Format(Set, Text, Diagnostics, TEXT("Rin.dsks"))
			&& Text == TEXT("SkillSet Rin {\n    Skills { Sword = SwordCombo }\r\n}\r\n"));

		const FString Previous = Text;
		TestFalse(TEXT("Refuse a missing brace"), Format(TEXT("Skill Broken { // }"), Text, Diagnostics));
		TestTrue(TEXT("No partial output on failure"), !Diagnostics.IsEmpty() && Text == Previous);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillFormatTimeTest, "DreamSkill.Lang.Format.TimeEdit",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSkillFormatTimeTest::RunTest(const FString& Parameters)
	{
		const FString Prefix = TEXT("\uFEFFSkill Sword {\r\n  Name = \"@Impact-2f\"\r\n")
			TEXT("  Action A1 {\r\n    Markers { Impact = 16f }\r\n    Timeline {\r\n")
			TEXT("      hit\r\n        @Impact-2f..65% detect Cut  // @Impact-2f\r\n        ");
		const FString Suffix = TEXT("..80% detect Cut\r\n    }\r\n  }\r\n}\r\n");
		const FString Source = Prefix + TEXT("@Impact-2f") + Suffix;
		FDocument Document;
		TArray<FDiagnostic> Diagnostics;
		if (!TestTrue(TEXT("Parse fixture"), Parse(Source, Document, Diagnostics, TEXT("Sword.dsk")))) { return false; }
		int32 LastEvent = INDEX_NONE, Marker = INDEX_NONE;
		for (int32 Index = 0; Index < Document.Nodes.Num(); ++Index)
		{
			const FNode& Node = Document.Nodes[Index];
			if (Node.Kind == ENodeKind::Timed) { LastEvent = Index; }
			if (Node.Kind == ENodeKind::Field && Node.Name == TEXT("Impact")) { Marker = Index; }
		}
		if (!TestTrue(TEXT("Find marker and event"), LastEvent != INDEX_NONE && Marker != INDEX_NONE)) { return false; }

		const FSpan Start = Document.Nodes[LastEvent].StartTime;
		FTimeEdit Edit;
		FSpan Partial = Start;
		--Partial.Length;
		TestFalse(TEXT("No substring edits"), RewriteTime(Document, Partial, TEXT("2f"), Edit, Diagnostics));
		for (const TCHAR* Bad : { TEXT("1"), TEXT("2s..4s"), TEXT("10ms // x"), TEXT(" 1s"), TEXT("50ms\n") })
		{
			TestFalse(TEXT("Only single time expressions"), RewriteTime(Document, Start, Bad, Edit, Diagnostics));
			TestTrue(TEXT("Refused edits leave source intact"), !Diagnostics.IsEmpty() && Document.Source == Source);
		}
		if (!TestTrue(TEXT("Rewrite the selected marker offset"), RewriteTime(Document, Start, TEXT("@Impact-120ms"), Edit, Diagnostics))) { return false; }
		TestTrue(TEXT("Other occurrences untouched"), Document.Source.Equals(Prefix + TEXT("@Impact-120ms") + Suffix, ESearchCase::CaseSensitive));
		TestTrue(TEXT("Reparse updates the range endpoint"), Document.Slice(Document.Nodes[LastEvent].EndTime) == TEXT("80%")
			&& Document.Nodes[LastEvent].EndTime.Offset == Prefix.Len() + FString(TEXT("@Impact-120ms..")).Len());
		FTimeEdit Later;
		TestTrue(TEXT("Edit marker definition"), RewriteTime(Document, Document.Nodes[Marker].ValueSpan, TEXT("320ms"), Later, Diagnostics));
		const FString Changed = Document.Source;
		TestFalse(TEXT("Reject stale undo"), UndoTimeEdit(Document, Edit, Diagnostics));
		TestTrue(TEXT("Keep the newer edit"), Document.Source == Changed && Document.Slice(Document.Nodes[Marker].ValueSpan) == TEXT("320ms"));
		TestTrue(TEXT("Restore marker definition"), UndoTimeEdit(Document, Later, Diagnostics));
		TestTrue(TEXT("Restore original event"), UndoTimeEdit(Document, Edit, Diagnostics));
		TestTrue(TEXT("Undo is exact"), Document.Source.Equals(Source, ESearchCase::CaseSensitive)
			&& Document.Slice(Document.Nodes[LastEvent].StartTime) == TEXT("@Impact-2f"));
		TestTrue(TEXT("Replace an end time by a frame"), RewriteTime(Document, Document.Nodes[LastEvent].EndTime, TEXT("40f"), Edit, Diagnostics)
			&& Document.Slice(Document.Nodes[LastEvent].EndTime) == TEXT("40f"));
		TestTrue(TEXT("Undo end time"), UndoTimeEdit(Document, Edit, Diagnostics) && Document.Source == Source);
		return !HasAnyErrors();
	}
}
#endif
