// Copyright DreamMoon. All Rights Reserved.

#include "DskRouteLink.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::RouteLink
{
	using Compiler::FIssue;

	struct FFixture
	{
		Lang::FDocument Set;
		TMap<FName, FDreamSkillDefinition> Slots;
		TArray<FDreamSkillRoute> Output;
		TArray<FIssue> Issues;

		FFixture()
		{
			Set.FilePath = TEXT("Hero.dsks");
			FDreamSkillDefinition& Sword = Slots.Add(TEXT("Sword"));
			Sword.SkillId = TEXT("SwordCombo");
			Sword.Entry = TEXT("A1");
			FDreamSkillAction& First = Sword.Actions.AddDefaulted_GetRef();
			First.Id = Sword.Entry;
			First.DurationMs = 850;
			auto AddWindow = [&First](FName Id, int32 Start, int32 End)
			{
				FDreamSkillWindow& Window = First.Windows.AddDefaulted_GetRef();
				Window.Id = Id;
				Window.StartMs = Start;
				Window.EndMs = End;
			};
			AddWindow(TEXT("Chain"), 420, 620);
			AddWindow(TEXT("Later"), 620, 800);
			AddWindow(TEXT("Overlap"), 619, 800);
			FDreamSkillTransition& Next = First.Transitions.AddDefaulted_GetRef();
			Next.Id = TEXT("Next");
			Next.Trigger = TEXT("Input.Light");
			Next.Target = TEXT("A2");
			Next.Fallback = TEXT("A1");
			Next.Window = TEXT("Chain");
			Next.SourceFile = TEXT("SwordCombo.dsk");
			Next.SourceLine = 33;
			FDreamSkillAction& Second = Sword.Actions.AddDefaulted_GetRef();
			Second.Id = TEXT("A2");
			Second.DurationMs = 900;
			FDreamSkillTransition& Finish = Second.Transitions.AddDefaulted_GetRef();
			Finish.Id = TEXT("Finish");
			Finish.Trigger = TEXT("Completed");
			Finish.Target = TEXT("End");
			Finish.SourceFile = TEXT("Combat.dskl");
			Finish.SourceLine = 30;

			FDreamSkillDefinition& Frost = Slots.Add(TEXT("Frost"));
			Frost.SkillId = TEXT("FrostSlash");
			Frost.Entry = TEXT("Slash");
			FDreamSkillAction& Slash = Frost.Actions.AddDefaulted_GetRef();
			Slash.Id = Frost.Entry;
			Slash.DurationMs = 1000;
			FDreamSkillDefinition& Armor = Slots.Add(TEXT("Armor"));
			Armor.SkillId = TEXT("IceArmor");
			Armor.Entry = TEXT("Protect");
			Armor.bPassive = true;
			FDreamSkillAction& Protect = Armor.Actions.AddDefaulted_GetRef();
			Protect.Id = Armor.Entry;
			Protect.bInstant = true;
		}

		bool Link(FAutomationTestBase& Test, const FString& Body)
		{
			Lang::FRouteDocument External;
			TArray<Lang::FDiagnostic> Errors;
			const FString Text = TEXT("StateTree(Name=\"Test\", Schema=SkillComponent) {\n  SkillRoutes {\n    ") + Body + TEXT("\n  }\n}");
			if (!Lang::ParseRoutes(Text, External, Errors))
			{
				Test.AddError(TEXT("Invalid route fixture: ") + Body);
				return false;
			}
			Issues.Reset();
			return Compiler::LinkRoutes(Set, TEXT("Hero.dtr"), External, Slots, Output, Issues);
		}

		const FDreamSkillRoute* Find(FName From, FName Id) const
		{
			return Output.FindByPredicate([=](const FDreamSkillRoute& Item) { return Item.From == From && Item.Edge.Id == Id; });
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillMergedRoutes, "DreamSkill.Compiler.Routes.Merge",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillMergedRoutes::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!TestTrue(TEXT("standalone internal routes"), F.Link(*this, FString()))) return false;
		const FDreamSkillRoute* Local = F.Find(TEXT("Sword.A1"), TEXT("Next"));
		TestTrue(TEXT("resolve target and fallback in source slot"), Local && Local->Edge.Target == TEXT("Sword.A2")
			&& Local->Edge.Fallback == TEXT("Sword.A1") && !Local->bOverride);
		if (!TestTrue(TEXT("merge"), F.Link(*this,
			TEXT("Override Sword.A1.Next -> Frost.Slash on Input.Light within Chain when Ready priority Medium\n")
			TEXT("Death from Alive.* -> Dead on Combat.Death priority Critical\n")
			TEXT("Stagger from Active.* -> Hit on Combat.Stagger priority High\n")
			TEXT("Start from Idle -> Sword.A1 on Input.Light\n")
			TEXT("Branch from Sword.A1 -> Frost.Slash on Input.Heavy within Chain else Recover")))) return false;
		TestEqual(TEXT("two internal, six alive, three active, two additions"), F.Output.Num(), 13);
		const FDreamSkillRoute* Replacement = F.Find(TEXT("Sword.A1"), TEXT("Next"));
		TestTrue(TEXT("override replaces complete row"), Replacement && Replacement->bOverride && Replacement->Edge.Target == TEXT("Frost.Slash")
			&& Replacement->Edge.Priority == EDreamSkillPriority::Medium && Replacement->Edge.Guard == TEXT("Ready")
			&& Replacement->Edge.Fallback.IsNone() && Replacement->Edge.SourceFile == TEXT("Hero.dtr") && Replacement->Edge.SourceLine == 3);
		const FDreamSkillRoute* Finish = F.Find(TEXT("Sword.A2"), TEXT("Finish"));
		TestTrue(TEXT("template origin retained"), Finish && Finish->Edge.Target == TEXT("End")
			&& Finish->Edge.SourceFile == TEXT("Combat.dskl") && Finish->Edge.SourceLine == 30);
		TestTrue(TEXT("host states and foreground actions"), F.Find(TEXT("Recover"), TEXT("Death")) && F.Find(TEXT("Frost.Slash"), TEXT("Stagger")));
		TestTrue(TEXT("excluded states"), !F.Find(TEXT("Dead"), TEXT("Death")) && !F.Find(TEXT("Hit"), TEXT("Stagger"))
			&& !F.Find(TEXT("Armor.Protect"), TEXT("Death")) && !F.Find(TEXT("Armor.Protect"), TEXT("Stagger")));
		TestTrue(TEXT("source definitions remain relative"), F.Slots.FindChecked(TEXT("Sword")).Actions[0].Transitions[0].Target == TEXT("A2"));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillRouteReferences, "DreamSkill.Compiler.Routes.References",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillRouteReferences::RunTest(const FString& Parameters)
	{
		FFixture F;
		if (!TestTrue(TEXT("initial link"), F.Link(*this, FString()))) return false;
		for (const TCHAR* Body : {
			TEXT("Bad from Unknown -> Idle on Completed"),
			TEXT("Bad from Sword.A3 -> End on Completed"),
			TEXT("Bad from Idle -> Missing.Action on Input.Light"),
			TEXT("Bad from Idle -> Sword.A3 on Input.Light"),
			TEXT("Bad from Idle -> Sword.A1 on Input.Light within Chain"),
			TEXT("Bad from Sword.A2 -> Sword.A1 on Input.Light within Chain"),
			TEXT("Bad from Sword.A1 -> End on Input.Heavy else Frost.Unknown")})
		{
			TestFalse(Body, F.Link(*this, Body));
			TestTrue(TEXT("diagnose external use"), F.Issues.Num() == 1 && F.Issues[0].File == TEXT("Hero.dtr")
				&& F.Issues[0].Diagnostic.Code == TEXT("DSK2101") && F.Issues[0].Diagnostic.Span.Line == 3 && F.Issues[0].Diagnostic.Span.Column == 5);
			TestEqual(TEXT("last good output untouched"), F.Output.Num(), 2);
		}
		F.Slots.FindChecked(TEXT("Sword")).Actions[0].Transitions[0].Target = TEXT("Frost.Missing");
		TestFalse(TEXT("broken internal cross-skill target"), F.Link(*this, FString()));
		TestTrue(TEXT("diagnose internal use"), F.Issues.Num() == 1 && F.Issues[0].File == TEXT("SwordCombo.dsk")
			&& F.Issues[0].Diagnostic.Span.Line == 33 && F.Issues[0].Diagnostic.Message.Contains(TEXT("Frost.Missing")));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillRouteConflicts, "DreamSkill.Compiler.Routes.Conflicts",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FSkillRouteConflicts::RunTest(const FString& Parameters)
	{
		FFixture F;
		for (const TCHAR* Body : {
			TEXT("Next from Sword.A1 -> End on Input.Heavy"),
			TEXT("Override Sword.A1.Unknown -> End on Input.Light"),
			TEXT("Other from Sword.A1 -> End on Input.Light within Overlap"),
			TEXT("Other from Active.* -> End on Input.Light")})
		{
			TestFalse(Body, F.Link(*this, Body));
			TestTrue(TEXT("override or conflict diagnostic"), F.Issues.Num() == 1 && F.Issues[0].Diagnostic.Code == TEXT("DSK2102"));
		}
		TestTrue(TEXT("name both declarations"), F.Issues.Num() == 1 && F.Issues[0].Diagnostic.Message.Contains(TEXT("SwordCombo.dsk(33,1)")));
		TestTrue(TEXT("adjacent half-open windows"), F.Link(*this, TEXT("Other from Sword.A1 -> End on Input.Light within Later")));
		TestTrue(TEXT("priority distinguishes overlapping windows"), F.Link(*this, TEXT("Other from Sword.A1 -> End on Input.Light within Chain priority High")));
		FDreamSkillTransition& Next = F.Slots.FindChecked(TEXT("Sword")).Actions[0].Transitions[0];
		Next.Guard = TEXT("HasTag(Self, Ready)");
		TestTrue(TEXT("opposite predicates"), F.Link(*this, TEXT("Other from Sword.A1 -> End on Input.Light when !HasTag(Self, Ready)")));
		Next.Guard = TEXT("A || B");
		TestFalse(TEXT("negating one operand is insufficient"), F.Link(*this, TEXT("Other from Sword.A1 -> End on Input.Light when !A || B")));
		TestTrue(TEXT("negating the whole group"), F.Link(*this, TEXT("Other from Sword.A1 -> End on Input.Light when !(A || B)")));
		return true;
	}
}
#endif
