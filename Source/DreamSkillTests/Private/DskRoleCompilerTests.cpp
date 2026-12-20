// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCompiler.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskPublish.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Tests::RoleCompiler
{
	using namespace Compiler;

	// No disk reads. Both scopes use the same expression syntax but preserve their own source sites.
	static bool Compile(const FString& Defaults, const FString& Local, FCompiledSet& Out, TArray<FIssue>& Issues)
	{
		const FString Set = TEXT("SkillSet RoleSet {\n    Skills { Sword = Strike }\n    Roles {\n        ") + Defaults + TEXT("\n    }\n}");
		const FString Skill = TEXT("Skill Strike {\n    Entry = Use\n    Action Use {\n        Duration = 1s\n        Roles {\n            ")
			+ Local + TEXT("\n        }\n    }\n}");
		return CompileDraft(FPaths::ProjectDir() / TEXT(".tmp/RoleCompiler/RoleSet.dsks"), [&](const FString& Path, FString& Text)
		{
			if (Path.EndsWith(TEXT("/RoleSet.dsks"))) { Text = Set; return true; }
			if (Path.EndsWith(TEXT("/Strike.dsk"))) { Text = Skill; return true; }
			return false;
		}, Out, Issues);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoleLegacy, "DreamSkill.Compiler.Roles.Legacy",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FRoleLegacy::RunTest(const FString& Parameters)
	{
		FCompiledSet Set;
		TArray<FIssue> Issues;
		if (!TestTrue(TEXT("Compile legacy bindings"), Compile(TEXT("Hero = Self\n        Blade = EquippedWeapon\n        Hand = Socket(Self, Hand_L)"),
			TEXT("Focus = TargetOrSelf"), Set, Issues))) { return false; }
		// Original IR/2 content fingerprint for this exact two-file LF fixture.
		TestEqual(TEXT("No revision churn"), Set.Fingerprint, FString(TEXT("2C3961B360BA3B5091111C4323C1588DD3C4694A")));
		const auto& Action = Set.Slots.FindChecked(TEXT("Sword")).Actions[0];
		TestTrue(TEXT("Legacy symbols still bind presentation"), Set.Roles.FindRef(TEXT("Hero")) == TEXT("Self")
			&& Set.Roles.FindRef(TEXT("Blade")) == TEXT("EquippedWeapon") && Set.Roles.FindRef(TEXT("Hand")) == TEXT("Socket(Self, Hand_L)")
			&& Action.Roles.FindRef(TEXT("Focus")) == TEXT("TargetOrSelf"));
		TestTrue(TEXT("No new provider obligation"), Set.RoleDeclarations.Num() == 3 && Action.RoleDeclarations.Num() == 1
			&& !Set.RoleDeclarations.FindChecked(TEXT("Hero")).bExplicit && !Set.RoleDeclarations.FindChecked(TEXT("Blade")).bExplicit
			&& !Set.RoleDeclarations.FindChecked(TEXT("Hand")).bExplicit && !Action.RoleDeclarations.FindChecked(TEXT("Focus")).bExplicit);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoleTimingCompatibility, "DreamSkill.Compiler.Roles.TimingCompatibility",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FRoleTimingCompatibility::RunTest(const FString& Parameters)
	{
		using E = EDreamSkillRoleTiming;
		static_assert(E::Cast == E::OnCast);
		const UEnum* Timing = StaticEnum<E>();
		// AngelScript binds raw names, including hidden entries, without consulting display metadata.
		for (int32 I = 0; I < Timing->NumEnums(); ++I)
		{
			TestFalse(TEXT("Cast is not exported"), Timing->GetNameStringByIndex(I).Equals(TEXT("Cast"), ESearchCase::IgnoreCase));
		}
		TestEqual(TEXT("Script name"), Timing->GetNameStringByValue(int64(E::OnCast)), FString(TEXT("OnCast")));
		TestEqual(TEXT("Old reflected name"), Timing->GetValueByNameString(TEXT("EDreamSkillRoleTiming::Cast")), int64(0));
		TestEqual(TEXT("Old short name"), Timing->GetValueByNameString(TEXT("Cast")), int64(0));
		FCompiledSet Set;
		TArray<FIssue> Issues;
		if (!TestTrue(TEXT("Existing timing syntax"), Compile(TEXT("Hero = Object(Self, Timing = Cast)"),
			TEXT("Focus = TargetOrSelf"), Set, Issues))) { return false; }
		TestTrue(TEXT("Original cast timing"), Set.RoleDeclarations.FindChecked(TEXT("Hero")).Timing == E::OnCast);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoleDeclarations, "DreamSkill.Compiler.Roles.Declarations",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FRoleDeclarations::RunTest(const FString& Parameters)
	{
		FCompiledSet Set;
		TArray<FIssue> Issues;
		if (!Compile(TEXT("Hero = Object(Self, Access = Write, Scope = Owner)\n")
			TEXT("        Hinge = Component(DoorHinge, Access = Write)\n")
			TEXT("        Icon = Asset(Portrait, Min = 0, Loss = Continue)\n")
			TEXT("        Grip = Socket(Self, Hand_R, Timing = Continuous)"),
			TEXT("Aim = Point(AimLocation, Timing = Release, Scope = Everyone)\n")
			TEXT("            Targets = Collection(Enemies, Min = 0, Max = 8, Timing = Hit, Loss = Release)\n")
			TEXT("            Ghost = Temporary(Clone, Access = Write)"), Set, Issues))
		{
			AddError(Issues.Num() ? Issues[0].Diagnostic.Message : TEXT("Expected declarations to compile."));
			return false;
		}
		const auto& Roles = Set.RoleDeclarations;
		const auto& Hero = Roles.FindChecked(TEXT("Hero"));
		const auto& Hinge = Roles.FindChecked(TEXT("Hinge"));
		const auto& Icon = Roles.FindChecked(TEXT("Icon"));
		const auto& Grip = Roles.FindChecked(TEXT("Grip"));
		TestTrue(TEXT("Object location and permissions"), Hero.bExplicit && Hero.Name == TEXT("Hero") && Hero.Source == TEXT("Self")
			&& Hero.Kind == EDreamSkillRoleKind::Object && Hero.Timing == EDreamSkillRoleTiming::Cast && Hero.Access == EDreamSkillRoleAccess::Write
			&& Hero.Scope == EDreamSkillRoleScope::Owner && Hero.SourceFile == TEXT("RoleSet.dsks") && Hero.SourceLine == 4 && Hero.SourceColumn == 9);
		TestTrue(TEXT("Component and optional asset"), Hinge.Kind == EDreamSkillRoleKind::Component && Hinge.Source == TEXT("DoorHinge")
			&& Icon.Kind == EDreamSkillRoleKind::Asset && Icon.MinCount == 0 && Icon.MaxCount == 1 && Icon.Loss == EDreamSkillRoleLoss::Continue);
		TestTrue(TEXT("Typed socket preserves the presentation lookup"), Grip.Kind == EDreamSkillRoleKind::Socket && Grip.bExplicit
			&& Grip.Timing == EDreamSkillRoleTiming::Continuous && Grip.Socket == TEXT("Hand_R") && Set.Roles.FindRef(TEXT("Grip")) == TEXT("Socket(Self, Hand_R)"));
		const auto& Local = Set.Slots.FindChecked(TEXT("Sword")).Actions[0].RoleDeclarations;
		const auto& Aim = Local.FindChecked(TEXT("Aim"));
		const auto& Targets = Local.FindChecked(TEXT("Targets"));
		TestTrue(TEXT("World point and action location"), Aim.Kind == EDreamSkillRoleKind::WorldPoint && Aim.Scope == EDreamSkillRoleScope::Everyone
			&& Aim.Timing == EDreamSkillRoleTiming::Release && Aim.SourceFile == TEXT("Strike.dsk") && Aim.SourceLine == 6 && Aim.SourceColumn == 13);
		TestTrue(TEXT("Query timing, bounds and loss"), Targets.Kind == EDreamSkillRoleKind::Collection && Targets.Timing == EDreamSkillRoleTiming::Hit
			&& Targets.MinCount == 0 && Targets.MaxCount == 8 && Targets.Loss == EDreamSkillRoleLoss::Release);
		TestTrue(TEXT("Temporary role"), Local.FindChecked(TEXT("Ghost")).Kind == EDreamSkillRoleKind::Temporary);

		UDreamSkillSet* Asset = nullptr;
		const FString Folder = TEXT("/Game/RoleCompiler_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		if (!TestTrue(TEXT("Transient publish"), PublishSet(Set, Folder, false, Asset, Issues) && Asset)) { return false; }
		const auto* Published = Asset->FindSkill(TEXT("Sword"));
		TestTrue(TEXT("Publish retains both scopes"), Asset->RoleDeclarations.FindRef(TEXT("Grip")).Socket == TEXT("Hand_R")
			&& Published && Published->Actions.Num() == 1 && Published->Actions[0].RoleDeclarations.FindRef(TEXT("Targets")).MaxCount == 8);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoleRejections, "DreamSkill.Compiler.Roles.Invalid",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FRoleRejections::RunTest(const FString& Parameters)
	{
		FCompiledSet Set;
		Set.SetId = TEXT("Previous");
		TArray<FIssue> Issues;
		TestTrue(TEXT("Parser diagnostics retain the role and offending option"), !Compile(TEXT("Hero = Self"),
			TEXT("Offender = Collection(Enemies, Max = 1, Max = 2)"), Set, Issues) && Set.SetId == TEXT("Previous")
			&& Issues.Num() == 1 && Issues[0].Diagnostic.Code == TEXT("DSK2004") && Issues[0].Diagnostic.Span.Line == 6
			&& Issues[0].Diagnostic.Span.Column > 13 && Issues[0].Diagnostic.Message.Contains(TEXT("Offender")));
		for (const TCHAR* Value : {
			TEXT("Object(None)"), TEXT("Object(Self, Max = 2)"), TEXT("Component(42)"), TEXT("Asset(Portrait, Access = Write)"),
			TEXT("Socket(Self)"), TEXT("Socket(Self, None)"), TEXT("Socket(Self, Hand_R, Access = Write)"),
			TEXT("Point(Aim, Access = Write)"), TEXT("Collection(Enemies, Min = 5, Max = 4)"), TEXT("Collection(Enemies, Max = 1025)"),
			TEXT("Collection(Enemies, Max = 1.5)"), TEXT("Collection(Enemies, Max = 2s)"), TEXT("Temporary(Clone)"),
			TEXT("Temporary(Clone, Access = Write, Timing = Hit)"), TEXT("Object(Self, Timing = Later)"), TEXT("Object(Self, Scope = Local)"),
			TEXT("Object(Self, Loss = Ignore)"), TEXT("Object(Self, Access = \"Read\")"), TEXT("Object(Self, Unexpected = Read)"),
			TEXT("Object(Self, Other)"), TEXT("Unknown(Self)") })
		{
			const FString Field = FString(TEXT("Offender = ")) + Value;
			for (bool bSet : { true, false })
			{
				const bool bBuilt = Compile(bSet ? Field : TEXT("Hero = Self"), bSet ? TEXT("Focus = TargetOrSelf") : Field, Set, Issues);
				const FString File = bSet ? TEXT("RoleSet.dsks") : TEXT("Strike.dsk");
				TestTrue(File + TEXT(" ") + Field, !bBuilt && Set.SetId == TEXT("Previous") && Issues.Num() == 1
					&& Issues[0].File.EndsWith(File) && Issues[0].Diagnostic.Code == TEXT("DSK2103")
					&& Issues[0].Diagnostic.Message.Contains(TEXT("Offender"))
					&& Issues[0].Diagnostic.Span.Line == (bSet ? 4 : 6) && Issues[0].Diagnostic.Span.Column == (bSet ? 9 : 13));
			}
		}
		return !HasAnyErrors();
	}
}
#endif
