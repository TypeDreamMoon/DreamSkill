// Copyright DreamMoon. All Rights Reserved.

#include "DskExpand.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::ExpandCases
{
	using namespace Lang;
	using namespace Compiler;

	static const FString Folder = TEXT("C:/DreamSkillTests/Expand");
	static const FString Library = Folder / TEXT("Combat.dskl");
	static const FString Skill = Folder / TEXT("Sword.dsk");

	static bool AddSource(FAutomationTestBase& Test, TMap<FString, FDocument>& Docs, const FString& File, const FString& Text)
	{
		TArray<FDiagnostic> Errors;
		FDocument Doc;
		if (!Parse(Text, Doc, Errors, File))
		{
			for (const FDiagnostic& Error : Errors)
			{
				Test.AddError(FString::Printf(TEXT("%s(%d): %s"), *File, Error.Span.Line, *Error.Message));
			}
			return false;
		}
		Docs.Add(File, MoveTemp(Doc));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskExpandTemplates, "DreamSkill.Compiler.Expand.Templates",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskExpandTemplates::RunTest(const FString& Parameters)
	{
		TMap<FString, FDocument> Docs;
		if (!AddSource(*this, Docs, Library, TEXT(R"DSK(Library Combat {
    Const Time Buffer = 180ms
    Const Float Extra = 0.25
    Template Hit Blade(Float scale) {
        Power = Caster.scale * scale
        Hint = "scale"
    }
    Template Tracks Trail(FX system) {
        vfx
            @Impact-60ms spawn system at Weapon
        audio
            @Impact-30ms sound Swing at Hero
    }
    Template Action Settle(Time length) {
        Duration = length
    }
})DSK"))) return false;
		if (!AddSource(*this, Docs, Skill, TEXT(R"DSK(use "Combat.dskl" as C
Skill Sword {
    Cooldown = C.Buffer
    Hit Cut = C.Blade(scale = 1.25)
    Hit Heavy = C.Blade(2 + C.Extra)
    Action Attack {
        Markers { Impact = 200ms }
        Timeline {
            include C.Trail(NS_Sword)
            hit
                @Impact detect Cut
        }
    }
    Action Lower = C.Settle(C.Buffer)
})DSK"))) return false;
		FDocument Result;
		TArray<FIssue> Issues;
		if (!Expand(Docs, Skill, Result, Issues))
		{
			for (const FIssue& Issue : Issues) AddError(Issue.Diagnostic.Message);
			return false;
		}
		TestTrue(TEXT("No unresolved calls or imports"), Result.Imports.IsEmpty() && !Result.Source.Contains(TEXT("C.")));
		TestTrue(TEXT("Typed constants and action parameters"), Result.Source.Contains(TEXT("Cooldown = 180ms"))
			&& Result.Source.Contains(TEXT("Duration = 180ms")));
		TestTrue(TEXT("Only replace free parameters"), Result.Source.Contains(TEXT("Power = Caster.scale * 1.25"))
			&& Result.Source.Contains(TEXT("Hint = \"scale\"")));
		TestTrue(TEXT("Group a substituted sum inside multiplication"), Result.Source.Contains(TEXT("Power = Caster.scale * (2 + 0.25)")));
		TArray<FString> Tracks;
		const FNode* Spawn = nullptr;
		for (const FNode& Node : Result.Nodes)
		{
			if (Node.Kind == ENodeKind::Track) Tracks.Add(Node.Name);
			if (Node.Kind == ENodeKind::Timed && Node.Name == TEXT("spawn")) Spawn = &Node;
		}
		TestEqual(TEXT("Include insertion order"), FString::Join(Tracks, TEXT(",")), FString(TEXT("vfx,audio,hit")));
		if (!TestNotNull(TEXT("Expanded effect"), Spawn)) return false;
		TestTrue(TEXT("Caller's marker remains symbolic"), Result.Slice(Spawn->StartTime) == TEXT("@Impact-60ms")
			&& Result.Slice(Spawn->ValueSpan) == TEXT("NS_Sword at Weapon"));
		TestTrue(TEXT("Original include and definition preserved"), Spawn->OriginFile == Skill && Spawn->DefinitionFile == Library
			&& Docs.FindChecked(Skill).Slice(Spawn->OriginSpan) == TEXT("include C.Trail(NS_Sword)")
			&& Docs.FindChecked(Library).Slice(Spawn->DefinitionSpan) == TEXT("@Impact-60ms spawn system at Weapon"));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskExpandInheritance, "DreamSkill.Compiler.Expand.Inheritance",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskExpandInheritance::RunTest(const FString& Parameters)
	{
		const FString Base = Folder / TEXT("Base.dsk");
		TMap<FString, FDocument> Docs;
		if (!AddSource(*this, Docs, Base, TEXT("Skill Base {\nEntry = A\nTags = [Old, Common]\nAction A { Duration = 2s }\n}"))
			|| !AddSource(*this, Docs, Skill, TEXT("Skill Sword : Base {\nOverride Action A { Instant = true }\nOverride Tags = [New]\n}"))) return false;
		FDocument Out;
		TArray<FIssue> Issues;
		if (!TestTrue(TEXT("Replace whole inherited members"), Expand(Docs, Skill, Out, Issues))) return false;
		TestTrue(TEXT("Inherited reference resolves to the replaced action"), Out.Nodes.Num() == 5 && Out.Nodes[1].OriginFile == Base
			&& Out.Nodes[3].OriginFile == Skill && Out.Source.Contains(TEXT("Entry = A")) && Out.Source.Contains(TEXT("Instant = true")));
		TestTrue(TEXT("No implicit list append or block merge"), !Out.Source.Contains(TEXT("Old")) && !Out.Source.Contains(TEXT("Duration"))
			&& !Out.Source.Contains(TEXT("Override")) && Out.Nodes[Out.Root].Base.IsEmpty());
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskExpandErrors, "DreamSkill.Compiler.Expand.Errors",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskExpandErrors::RunTest(const FString& Parameters)
	{
		TMap<FString, FDocument> Docs;
		if (!AddSource(*this, Docs, Folder / TEXT("Base.dsk"), TEXT("Skill Base { Action A {} }"))
			|| !AddSource(*this, Docs, Library, TEXT("Library Combat {\nTemplate Hit H(Float scale) { Power = scale }\n")
				TEXT("Template Tracks Loop() {\ninclude Loop()\n}\n}"))) return false;
		auto Reject = [&](const FString& Source, const TCHAR* Code)
		{
			if (!AddSource(*this, Docs, Skill, Source)) return;
			FDocument Out;
			Out.Source = TEXT("unchanged");
			TArray<FIssue> Issues;
			TestTrue(Source, !Expand(Docs, Skill, Out, Issues) && Out.Source == TEXT("unchanged")
				&& !Issues.IsEmpty() && Issues[0].Diagnostic.Code == Code && !Issues[0].File.IsEmpty() && Issues[0].Diagnostic.Span.Length > 0);
		};
		Reject(TEXT("Skill Sword : Base { Action A {} }"), TEXT("DSK1207"));
		Reject(TEXT("Skill Sword : Base { Override Hit A {} }"), TEXT("DSK1207"));
		Reject(TEXT("Skill Sword : Base { Override Action B {} }"), TEXT("DSK1208"));
		Reject(TEXT("Skill Sword : Sword {}"), TEXT("DSK1205"));
		Reject(TEXT("use \"../Combat.dskl\" as C\nSkill Sword {}"), TEXT("DSK1202"));
		Reject(TEXT("use \"Missing.dskl\" as C\nSkill Sword {}"), TEXT("DSK1203"));
		const FString Prefix = TEXT("use \"Combat.dskl\" as C\nSkill Sword { ");
		Reject(Prefix + TEXT("Cooldown = C.NoSuchValue }"), TEXT("DSK1211"));
		Reject(Prefix + TEXT("Action A = C.H(1) }"), TEXT("DSK1212"));
		Reject(Prefix + TEXT("Hit A = C.H() }"), TEXT("DSK1213"));
		Reject(Prefix + TEXT("Hit A = C.H(1, 2) }"), TEXT("DSK1213"));
		Reject(Prefix + TEXT("Hit A = C.H(1s) }"), TEXT("DSK1214"));
		Reject(Prefix + TEXT("Action A { Timeline {\ninclude C.Loop()\n} } }"), TEXT("DSK1216"));
		if (!AddSource(*this, Docs, Library, TEXT("Library Combat {\nConst Float A = B\nConst Float B = A\n}"))) return false;
		Reject(Prefix + TEXT("}"), TEXT("DSK1209"));
		if (!AddSource(*this, Docs, Library, TEXT("use \"Combat.dskl\" as Again\nLibrary Combat {}"))) return false;
		Reject(Prefix + TEXT("}"), TEXT("DSK1201"));
		return !HasAnyErrors();
	}
}
#endif
