// Copyright DreamMoon. All Rights Reserved.

#include "DskVariant.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskPreviewProfile.h"
#include "DskVariantNumbers.h"
#include "SDskReplay.h"
#include "SDskVariantPanel.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"

namespace UE::DreamSkill::Editor::Tests
{
	struct FVariantFixture
	{
		FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp") /
			(TEXT("DreamSkillVariant_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		TSharedRef<FWorkspace> Doc = MakeShared<FWorkspace>();
		Variants::FCatalog Catalog;
		Variants::FRequest Request;
		Variants::FPlan Plan;
		FString Path, Error;
		bool bOwned = false;

		~FVariantFixture()
		{
			if (!bOwned) { return; }
			auto& Disk = IFileManager::Get();
			for (const auto* File : { TEXT("Training.dsks"), TEXT("Training.preview.json"), TEXT("Move.dtr"),
				TEXT("Shared.dskl"), TEXT("Basic.dsk"), TEXT("Shot.dsk"), TEXT("Defense.dsk"), TEXT("Cold.dsk"),
				TEXT("Winter.dsks"), TEXT("Winter.preview.json"), TEXT("Sharp.dsk"), TEXT("Ice.dsks"),
				TEXT("Ice.preview.json"), TEXT("Kit.loadouts.json") })
			{
				Disk.Delete(*(Root / File));
			}
			Disk.DeleteDirectory(*Root, false, false);
		}

		bool Write(const TCHAR* File, const FString& Content) const
		{
			return FFileHelper::SaveStringToFile(Content, *(Root / File), FFileHelper::EEncodingOptions::ForceUTF8);
		}

		bool Start(FAutomationTestBase& Test)
		{
			bOwned = !FPaths::DirectoryExists(Root) && IFileManager::Get().MakeDirectory(*Root, true);
			if (!bOwned ||
				!Write(TEXT("Training.dsks"), TEXT("SkillSet Training {\r\n  Backend = GAS\r\n  Tree = \"Move.dtr\"\r\n")
					TEXT("  Skills { Fire = Shot\r\n    Evade = Defense }\r\n  Inputs { IA_Fire = Input.Fire }\r\n}\r\n")) ||
				!Write(TEXT("Training.preview.json"), TEXT(R"({"Version":1,"Mesh":"/Game/Hero.Hero","Resources":{}})")) ||
				!Write(TEXT("Shared.dskl"), TEXT("Library Shared { Template Action Stop(Time length) { Duration = length } }")) ||
				!Write(TEXT("Move.dtr"), TEXT("StateTree(Name=\"Skills/ST_Move\", Schema=SkillComponent)\n{\n")
					TEXT("    SkillRoutes { Start from Idle -> Fire.Cast on Input.Fire }\n}\n")) ||
				!Write(TEXT("Defense.dsk"), TEXT("Skill Defense { Ability = GA_DreamSkill\n Entry = Roll\n Action Roll { Duration = 400ms }\n}")) ||
				!Write(TEXT("Basic.dsk"), TEXT("use \"Shared.dskl\" as S\r\nSkill Basic {\r\n  Ability = GA_DreamSkill\r\n  Entry = Cast\r\n")
					TEXT("  Name = \"Base\" // keep me\r\n  Hit Edge { Shape = Sphere\r\n    Origin = Self\r\n    Radius = 20cm\r\n")
					TEXT("    Filter = Enemy\r\n    Policy = OncePerTarget\r\n    Effect = Strike\r\n    Power = 12 }\r\n")
					TEXT("  Action Cast = S.Stop(180ms)\r\n}\r\n")) ||
				!Write(TEXT("Shot.dsk"), TEXT("Skill Shot : Basic { Override Name = \"射击\" }\n")) ||
				!Doc->Open(Root / TEXT("Training.dsks"), Error) || !Doc->Valid() ||
				!Catalog.Inspect(*Doc, TEXT("Fire.Cast"), Error))
			{
				for (const auto& Issue : Doc->Diagnostics()) { Test.AddError(Issue.File + TEXT("  ") + Issue.Diagnostic.Message); }
				Test.AddError(TEXT("Could not open variant fixture. ") + Error);
				return false;
			}
			Request.SkillId = TEXT("Cold");
			Request.SetId = TEXT("Winter");
			return true;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariantRoundTrip, "DreamSkill.Editor.Variant.RoundTrip",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FVariantRoundTrip::RunTest(const FString&)
	{
		FVariantFixture F;
		if (!F.Start(*this)) { return false; }
		const auto* Action = F.Catalog.Members.FindByPredicate([](const auto& Item) { return Item.Name == TEXT("Cast"); });
		const auto* Hit = F.Catalog.Members.FindByPredicate([](const auto& Item) { return Item.Name == TEXT("Edge"); });
		if (!TestTrue(TEXT("Template source and declaration retained"), Action && Hit && Action->Source.Contains(TEXT("Basic.dsk:"))
			&& Action->Source.Contains(TEXT("Shared.dskl:")) && Action->Value.Contains(TEXT("180ms")))) { return false; }
		F.Request.Replacements.Add(TEXT("Cast"), Action->Value.Replace(TEXT("180ms"), TEXT("500ms")));
		F.Request.Replacements.Add(TEXT("Edge"), Hit->Value.Replace(TEXT("20cm"), TEXT("45cm")));
		if (!F.Plan.Prepare(*F.Doc, F.Catalog, F.Request, F.Error)) { AddError(F.Error); return false; }
		TestTrue(TEXT("Review identifies original declaration and displayed timing change"),
			F.Plan.Review().Contains(TEXT("Basic.dsk:")) && F.Plan.Review().Contains(TEXT("180ms")) && F.Plan.Review().Contains(TEXT("500ms")));
		TestTrue(TEXT("Preview is a minimal child and has no disk effects"), F.Plan.SkillSource().Contains(TEXT("Skill Cold : Shot")) &&
			F.Plan.SkillSource().Contains(TEXT("Override Action Cast")) && F.Plan.SkillSource().Contains(TEXT("Override Hit Edge")) &&
			!F.Plan.SkillSource().Contains(TEXT("Override Name")) && !FPaths::FileExists(F.Root / TEXT("Cold.dsk")) &&
			F.Plan.PreviewSource().Contains(TEXT("Training.preview.json")) && !F.Doc->Dirty());
		if (!F.Plan.Install(*F.Doc, F.Path, F.Error)) { AddError(F.Error); return false; }
		for (const FString& Name : F.Doc->Files()) { TestTrue(TEXT("Original BOM, comments and CRLF untouched"), F.Doc->MatchesDisk(Name)); }
		FWorkspace Child;
		if (!TestTrue(TEXT("Ordinary .dsks source reloads"), Child.Open(F.Path, F.Error) && Child.Valid())) { return false; }
		if (!TestTrue(TEXT("Both expected actions are present"), Child.FindAction(TEXT("Fire.Cast")) &&
			Child.FindAction(TEXT("Evade.Roll")) && F.Doc->FindAction(TEXT("Fire.Cast")))) { return false; }
		const auto& Main = Child.Set().Slots.FindChecked(TEXT("Fire"));
		TestTrue(TEXT("Multi-level inheritance with multiple replacements and an unchanged sibling"), Main.SkillId == TEXT("Cold") &&
			Main.DisplayName.ToString() == TEXT("射击") && Main.Hits.Num() == 1 && Main.Hits[0].RadiusCm == 45.f &&
			Child.FindAction(TEXT("Fire.Cast"))->DurationMs == 500 && Child.FindAction(TEXT("Evade.Roll"))->DurationMs == 400 &&
			F.Doc->FindAction(TEXT("Fire.Cast"))->DurationMs == 180);
		TArray<FDreamSkillSimFrame> Frames;
		TestTrue(TEXT("Inherited input and route run against new slot"), RunInputs(Child, TEXT("0 IA_Fire\n200"), Frames, F.Error)
			&& Frames.Num() == 2 && Frames.Last().State == TEXT("Fire.Cast"));
		FDskPreviewProfile Profile;
		FString Revision;
		TestTrue(TEXT("Optional parent profile resolves"), FDskPreviewProfile::Read(F.Path, Profile, Revision, F.Error)
			&& Profile.Mesh.ToString() == TEXT("/Game/Hero.Hero"));
		F.Request.Replacements.Reset();
		F.Request.SetId = TEXT("Ice");
		F.Request.SkillId = TEXT("Sharp");
		F.Request.bInheritPreview = false;
		if (!F.Catalog.Inspect(Child, TEXT("Fire.Cast"), F.Error) || !F.Plan.Prepare(Child, F.Catalog, F.Request, F.Error) ||
			!F.Plan.Install(Child, F.Path, F.Error)) { AddError(F.Error); return false; }
		TestTrue(TEXT("Unmodified child still inherits and can opt out of preview"), F.Plan.SkillSource().Contains(TEXT("Skill Sharp : Cold")) &&
			!F.Plan.SkillSource().Contains(TEXT("Override")) && !FPaths::FileExists(F.Root / TEXT("Ice.preview.json")));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariantGuards, "DreamSkill.Editor.Variant.Guards",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FVariantGuards::RunTest(const FString&)
	{
		FVariantFixture F;
		if (!F.Start(*this)) { return false; }
		auto Preview = [&F] { return F.Plan.Prepare(*F.Doc, F.Catalog, F.Request, F.Error); };
		for (const auto* Id : { TEXT("../Cold"), TEXT("Cold.dsk"), TEXT("cOn"), TEXT("basic"), TEXT("Winter"), TEXT("None") })
		{
			F.Request.SkillId = Id;
			TestTrue(TEXT("Bad or already owned ID"), !Preview() && !F.Plan.Ready() && !F.Error.IsEmpty());
		}
		F.Request.SkillId = TEXT("Cold");
		for (const auto* Value : { TEXT("Hit Cast {}"), TEXT("Action Unknown { Duration = 50ms }"),
			TEXT("Action Cast { Duration = 10ms }\nOverride Name = \"Extra\""), TEXT("Action Cast { Duration = 10cm }") })
		{
			F.Request.Replacements.Add(TEXT("Cast"), Value);
			TestTrue(TEXT("Wrong kind, name, extra member or invalid timing rejected"), !Preview() && !F.Plan.Ready() && !F.Error.IsEmpty());
		}
		F.Request.Replacements.Reset();
		if (!Preview()) { AddError(F.Error); return false; }
		F.Doc->Edit(F.Doc->Text() + TEXT("\n"));
		TestFalse(TEXT("Dirty workspace cannot install"), F.Plan.Install(*F.Doc, F.Path, F.Error));
		if (!F.Doc->Undo() || !Preview()) { AddError(F.Error); return false; }
		if (!F.Write(TEXT("Training.preview.json"), TEXT(R"({"Version":1,"Mesh":"/Game/Other.Other","Resources":{}})"))) { return false; }
		TestFalse(TEXT("Late preview changes reject the transaction"), F.Plan.Install(*F.Doc, F.Path, F.Error));
		if (!Preview() || !F.Write(TEXT("Winter.dsks"), TEXT("another author"))) { AddError(F.Error); return false; }
		FString Other;
		TestTrue(TEXT("A file that appears after preview is not overwritten"), !F.Plan.Install(*F.Doc, F.Path, F.Error) &&
			FFileHelper::LoadFileToString(Other, *(F.Root / TEXT("Winter.dsks"))) && Other == TEXT("another author") &&
			!FPaths::FileExists(F.Root / TEXT("Cold.dsk")));
		F.Request.SetId = TEXT("Ice");
		if (!F.Write(TEXT("Kit.loadouts.json"), TEXT(R"({"Loadouts":{"Ice":{}}})"))) { return false; }
		TestFalse(TEXT("Manifest owns ungenerated loadout names"), Preview());
		F.Request.SetId = TEXT("Spare");
		if (!Preview() || !F.Write(TEXT("Basic.dsk"), TEXT("changed externally"))) { AddError(F.Error); return false; }
		TestTrue(TEXT("External base changes block stale output"), !F.Plan.Install(*F.Doc, F.Path, F.Error) &&
			!FPaths::FileExists(F.Root / TEXT("Cold.dsk")));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariantNumericTest, "DreamSkill.Editor.Variant.Numbers",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FVariantNumericTest::RunTest(const FString&)
	{
		Variants::FMember Member;
		Member.Name = TEXT("Cast");
		Member.Kind = Lang::ENodeKind::Action;
		for (const TCHAR* Unit : { TEXT("ms"), TEXT("s") })
		{
			FString Block = FString::Printf(TEXT("Action Cast {\n Duration = 1%s // 1%s\n Markers { Peak = 1%s }\n}"), Unit, Unit, Unit);
			const auto Fields = Variants::Numbers(Member, Block);
			if (!TestTrue(TEXT("Only the direct literal qualifies"), Fields.Num() == 1 && Fields[0].Name == TEXT("Duration")
				&& Fields[0].Digits == TEXT("1") && Fields[0].Unit == Unit)) { return false; }
			FString Error;
			const auto Original = Block;
			TestTrue(TEXT("Unit changes and expressions require source mode"),
				!Variants::SetDigits(Member, Block, Fields[0], TEXT("4cm"), Error) &&
				!Variants::SetDigits(Member, Block, Fields[0], TEXT("1 + 1"), Error) && Block == Original);
			TestTrue(TEXT("Editing preserves units, markers and comments"),
				Variants::SetDigits(Member, Block, Fields[0], TEXT("2.5"), Error) &&
				Block == Original.Replace(TEXT("Duration = 1"), TEXT("Duration = 2.5")));
			TestFalse(TEXT("Stale control cannot overwrite a newer value"),
				Variants::SetDigits(Member, Block, Fields[0], TEXT("3"), Error));
		}
		Member.Name = TEXT("Edge");
		Member.Kind = Lang::ENodeKind::Hit;
		FString Hit = TEXT("Hit Edge { Radius = 14cm\n Power = Caster.Attack * 14\n}");
		const auto Fields = Variants::Numbers(Member, Hit);
		if (!TestTrue(TEXT("Hide expression fields"), Fields.Num() == 1 && Fields[0].Name == TEXT("Radius"))) { return false; }
		FString Error;
		Hit = Hit.Replace(TEXT("14cm"), TEXT("Caster.Range"));
		TestTrue(TEXT("No stale numeric overwrite of formula"), !Variants::SetDigits(Member, Hit, Fields[0], TEXT("45"), Error)
			&& Hit.Contains(TEXT("Caster.Range")) && Hit.Contains(TEXT("Caster.Attack * 14")));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariantPanelTest, "DreamSkill.Editor.Variant.Panel",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FVariantPanelTest::RunTest(const FString&)
	{
		FVariantFixture F;
		if (!F.Start(*this)) { return false; }
		bool bCanCreate = true, bOpened = false;
		const auto Panel = SNew(SDskVariantPanel).Workspace(F.Doc).Selection(FName(TEXT("Fire.Cast")))
			.CanCreate_Lambda([&] { return bCanCreate; })
			.OnCreated_Lambda([&](const FString& Path, FName State)
			{
				bOpened = Path == F.Root / TEXT("Winter.dsks") && State == TEXT("Fire.Cast");
			});
		Panel->ReadSelection();
		if (!TestTrue(TEXT("Selected action focused"), Panel->Current != INDEX_NONE &&
			Panel->Base.Members[Panel->Current].Name == TEXT("Cast") && !Panel->HasPending())) { return false; }
		Panel->SkillId->SetText(INVTEXT("Cold"));
		Panel->SetId->SetText(INVTEXT("Winter"));
		Panel->ToggleMember(Panel->Current, true);
		Panel->Editor->SetText(INVTEXT("Action Cast { Duration = 500ms }"));
		Panel->Preview();
		if (!TestTrue(TEXT("Prepare writes nothing"), Panel->Plan.Ready() && Panel->Plan.SkillSource().Contains(TEXT("500ms"))
			&& Panel->HasPending() && !FPaths::FileExists(F.Root / TEXT("Cold.dsk"))))
		{
			AddError(Panel->Message);
			return false;
		}
		bCanCreate = false;
		Panel->Create();
		TestFalse(TEXT("Other pending panels prevent creation"), bOpened);
		bCanCreate = true;
		Panel->Create();
		TestTrue(TEXT("Callback receives new set and action, no pending draft"), bOpened && !Panel->HasPending());
		return !HasAnyErrors();
	}
}
#endif
