// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillRoutes.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Routes
{
	using namespace Lang;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamSkillHeroRoutesTest, "DreamSkill.Lang.Routes.Hero",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDreamSkillHeroRoutesTest::RunTest(const FString& Parameters)
	{
		const FString Text = TEXT("\uFEFF// HeroCombat\r\nStateTree(Name=\"Combat/ST_Hero\", Schema=SkillComponent)\r\n")
			TEXT("{\r\n    SkillRoutes {\r\n")
			TEXT("        Death from Alive.* -> Dead on Combat.Death priority Critical\r\n")
			TEXT("        Stagger from Active.* -> Hit on Combat.Stagger priority High\r\n")
			TEXT("        Override Sword.A2.Next -> Sword.A3 on Input.Light within Chain priority Medium // note\r\n")
			TEXT("        Escape from Sword.A1 -> Dodge.Step on Input.Dodge within Evade priority High\r\n")
			TEXT("        Escape from Sword.A2 -> Dodge.Step on Input.Dodge within Evade priority High\r\n")
			TEXT("    }\r\n}");
		FRouteDocument Doc;
		TArray<FDiagnostic> Errors;
		if (!TestTrue(TEXT("parse hero"), ParseRoutes(Text, Doc, Errors))
			|| !TestEqual(TEXT("same short ID in different actions"), Doc.Routes.Num(), 5)) return false;
		TestTrue(TEXT("no diagnostics"), Errors.IsEmpty());
		TestEqualSensitive(TEXT("tree name"), Doc.Name, FString(TEXT("Combat/ST_Hero")));
		TestTrue(TEXT("state groups"), Doc.Routes[0].From == TEXT("Alive.*") && Doc.Routes[1].From == TEXT("Active.*"));
		const FRoute& Edge = Doc.Routes[2];
		TestTrue(TEXT("override key"), Edge.bOverride && Edge.From == TEXT("Sword.A2") && Edge.Id == TEXT("Next"));
		TestTrue(TEXT("override body"), Edge.Destination == TEXT("Sword.A3") && Edge.Trigger == TEXT("Input.Light")
			&& Edge.Window == TEXT("Chain") && Edge.Priority == TEXT("Medium"));
		TestTrue(TEXT("source location"), Edge.Span.Line == 7 && Edge.Span.Column == 9);
		TestEqualSensitive(TEXT("exclude indentation and trailing comment"), Text.Mid(Edge.Span.Offset, Edge.Span.Length),
			FString(TEXT("Override Sword.A2.Next -> Sword.A3 on Input.Light within Chain priority Medium")));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamSkillBossRoutesTest, "DreamSkill.Lang.Routes.Guards",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDreamSkillBossRoutesTest::RunTest(const FString& Parameters)
	{
		const FString Text = TEXT("StateTree(Name=\"Combat/ST_Guardian\", Schema=SkillComponent)\n{\n    SkillRoutes {\n")
			TEXT("        Death from Alive.* -> Dead on Combat.Death priority Critical\n")
			TEXT("        PhaseChange from Idle -> Phase.Roar on AI.PhaseTwo when !HasTag(Self, State.PhaseTwo)\n    }\n}");
		FRouteDocument Doc;
		TArray<FDiagnostic> Errors;
		if (!TestTrue(TEXT("parse boss"), ParseRoutes(Text, Doc, Errors))
			|| !TestEqual(TEXT("boss edges"), Doc.Routes.Num(), 2)) return false;
		TestEqualSensitive(TEXT("unevaluated guard"), Doc.Routes[1].Guard, FString(TEXT("!HasTag(Self, State.PhaseTwo)")));
		TestTrue(TEXT("host state and slot destination"), Doc.Routes[1].From == TEXT("Idle") && Doc.Routes[1].Destination == TEXT("Phase.Roar"));
		TestTrue(TEXT("omitted options"), !Doc.Routes[1].bOverride && Doc.Routes[1].Priority.IsEmpty() && Doc.Routes[1].Window.IsEmpty());

		const FString Other = TEXT("StateTree(Schema=SkillComponent, Name=\"T\") { SkillRoutes { ")
			TEXT("放箭 from Bow.Hold -> Bow.Release on Input.Bow.Released within Ready ")
			TEXT("when Value > 0 && Allowed(\"else\") priority High else Bow.Lower } }");
		if (!TestTrue(TEXT("parse all options"), ParseRoutes(Other, Doc, Errors))
			|| !TestEqual(TEXT("replace previous document"), Doc.Routes.Num(), 1)) return false;
		const FRoute& Edge = Doc.Routes[0];
		TestTrue(TEXT("multi-part trigger"), Edge.Id == TEXT("放箭") && Edge.Trigger == TEXT("Input.Bow.Released"));
		TestEqualSensitive(TEXT("preserve expression spelling"), Edge.Guard, FString(TEXT("Value > 0 && Allowed(\"else\")")));
		TestTrue(TEXT("guard boundary"), Edge.Priority == TEXT("High") && Edge.Fallback == TEXT("Bow.Lower"));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamSkillRouteErrorsTest, "DreamSkill.Lang.Routes.Diagnostics",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDreamSkillRouteErrorsTest::RunTest(const FString& Parameters)
	{
		FRouteDocument Doc;
		TArray<FDiagnostic> Errors;
		const FString Header = TEXT("StateTree(Name=\"T\", Schema=SkillComponent) {\n  SkillRoutes {\n");
		const FString Footer = TEXT("\n  }\n}");
		const FString Duplicate = Header + TEXT("    Override Sword.A2.Next -> Sword.A3 on Input.Light\n")
			TEXT("    Override sword.a2.NEXT -> Idle on Completed") + Footer;
		TestFalse(TEXT("duplicate override"), ParseRoutes(Duplicate, Doc, Errors));
		if (!TestEqual(TEXT("one collision"), Errors.Num(), 1)) return false;
		TestTrue(TEXT("second declaration"), Errors[0].Code == TEXT("DSK1101") && Errors[0].Span.Line == 4 && Errors[0].Span.Column == 5);
		TestTrue(TEXT("first declaration"), Errors[0].Message.Contains(TEXT("3:5")));
		TestTrue(TEXT("failure leaves no usable routes"), Doc.Name.IsEmpty() && Doc.Routes.IsEmpty());

		TestFalse(TEXT("ordinary tree rejected"), ParseRoutes(TEXT("StateTree(Name=\"T\", Schema=Component) { State Root {} }"), Doc, Errors));
		TestTrue(TEXT("points at wrong schema"), Errors.Num() == 1 && Errors[0].Code == TEXT("DSK2050") && Errors[0].Span.Column == 28);
		for (const TCHAR* Body : {
			TEXT("X from Idle -> Idle on Completed\nX from Idle -> Dead on Combat.Death"),
			TEXT("Override Sword.Next -> End on Completed"),
			TEXT("X from Sword.* -> Idle on Completed"),
			TEXT("X from Idle -> Active.* on Completed"),
			TEXT("X from Idle -> Idle on Completed priority Unknown"),
			TEXT("X from Idle -> Idle on Completed when HasTag(Self, )"),
			TEXT("X from Idle -> Idle on Completed when Ready = true"),
			TEXT("X from Idle -> Idle on Completed Y from Idle -> Dead on Completed"),
			TEXT("X from Idle -> Idle on Completed else"),
			TEXT("X from Idle -> Idle on Completed within Chain within Other")})
		{
			TestFalse(Body, ParseRoutes(Header + Body + Footer, Doc, Errors));
			TestTrue(TEXT("diagnostic with location"), !Errors.IsEmpty() && Errors[0].Span.Line >= 3 && Errors[0].Span.Column > 0);
		}
		return true;
	}
}
#endif
