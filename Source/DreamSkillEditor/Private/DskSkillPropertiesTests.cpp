// Copyright DreamMoon. All Rights Reserved.

#include "DskSkillProperties.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskWorkspace.h"
#include "SDskSkillProperties.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillPropertyRoundTrip, "DreamSkill.Editor.Workspace.SkillProperties",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FSkillPropertyRoundTrip::RunTest(const FString& Parameters)
	{
		auto& Disk = IFileManager::Get();
		const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp")
			/ (TEXT("DreamSkillProperties_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		if (!TestTrue(TEXT("Isolated fixture"), !FPaths::DirectoryExists(Folder) && Disk.MakeDirectory(*Folder, true))) { return false; }
		const FString Set = Folder / TEXT("Demo.dsks");
		const FString File = Folder / TEXT("Strike.dsk");
		const FString Library = Folder / TEXT("Common.dskl");
		ON_SCOPE_EXIT
		{
			for (const auto& Path : { File, Library, Set }) { Disk.Delete(*Path); }
			Disk.DeleteDirectory(*Folder, false, false);
		};
		auto Write = [](const FString& Path, const FString& Value)
		{
			return FFileHelper::SaveStringToFile(Value, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		};
		const FString Original = TEXT("use \"Common.dskl\" as C\r\nSkill Strike {\r\n")
			TEXT("    Name  =  \"原名\" // 标题\r\n    Entry = Slash\r\n    Cost { Mana = 12 }\r\n")
			TEXT("    Hit Cut {\r\n        Shape = Sphere\r\n        Origin = Self\r\n        Radius = 15cm // 半径\r\n    }\r\n")
			TEXT("    Hit Shared = C.Blade(2)\r\n    Projectile Shot {\r\n        Actor = BP_Arrow\r\n")
			TEXT("        Speed = 900cm/s\r\n        Lifetime = 1s\r\n    }\r\n")
			TEXT("    Action Slash {\r\n        Duration = 1s\r\n        Markers { Impact = 100ms }\r\n")
			TEXT("        Timeline {\r\n            hit\r\n                @Impact detect Cut\r\n        }\r\n")
			TEXT("        Transitions { Done -> End on Completed }\r\n    }\r\n}");
		auto Document = MakeShared<FWorkspace>();
		FString Error;
		if (!TestTrue(TEXT("Open source"), Write(Set, TEXT("SkillSet Demo {\n Backend = GAS\n Skills { Sword = Strike }\n}"))
			&& Write(Library, TEXT("Library Common {\n Template Hit Blade(Float scale) {\n Shape = Sphere\n Origin = Self\n Radius = 10cm\n Power = Caster.Attack * scale\n }\n}"))
			&& Write(File, Original) && Document->Open(Set, Error))) { return false; }
		for (const auto& Issue : Document->Diagnostics()) { AddError(Issue.Diagnostic.Message); }
		if (!Document->Valid()) { return false; }

		int32 Applied = 0;
		const FName State(TEXT("Sword.Slash"));
		const auto Panel = SNew(SDskSkillProperties).Document(Document).State(State).OnApplied_Lambda([&Applied] { ++Applied; });
		const auto& Sheet = Panel->Sheet;
		auto Edit = [&](const TCHAR* Section, const TCHAR* Key, const TCHAR* Value)
		{
			for (const auto& Group : Sheet.Groups())
			{
				if (Group.Title != Section) { continue; }
				for (int32 Index : Group.Fields)
				{
					if (Sheet.Field(Index).Key != Key) { continue; }
					Panel->EditValue(Index, FText::FromString(Value));
					return;
				}
			}
			AddError(FString::Printf(TEXT("Absent field %s / %s"), Section, Key));
		};
		TestTrue(TEXT("Shared template has no editable spans"), Sheet.Groups().ContainsByPredicate([](const auto& Group)
		{
			return Group.Title.Contains(TEXT("Shared")) && !Group.ReadOnly.IsEmpty() && Group.Fields.IsEmpty();
		}));
		Edit(TEXT("技能 · Strike"), TEXT("Name"), TEXT("新\"名\\称"));
		Edit(TEXT("技能 · Strike"), TEXT("Entry"), TEXT("Missing"));
		Panel->Apply();
		TestTrue(TEXT("Failed compile retains edits and original title"), !Panel->Error.IsEmpty() && Panel->HasPending()
			&& !Applied && Document->Current() == TEXT("Demo.dsks") && Document->Draft(Sheet.File()).Equals(Original)
			&& Document->Set().Slots.FindChecked(TEXT("Sword")).DisplayName.ToString() == TEXT("原名") && !Document->Undo());
		Edit(TEXT("技能 · Strike"), TEXT("Entry"), TEXT("Slash"));
		Edit(TEXT("技能 · Strike"), TEXT("Ability"), TEXT("GA_Strike"));
		Edit(TEXT("技能 · Strike"), TEXT("Tags"), TEXT("[Skill.Test]"));
		Edit(TEXT("技能 · Strike"), TEXT("Cooldown"), TEXT("2s"));
		Edit(TEXT("技能消耗"), TEXT("Mana"), TEXT("7"));
		Edit(TEXT("技能消耗"), TEXT("+"), TEXT("Stamina = 4"));
		Edit(TEXT("施放条件"), TEXT("MaxDistance"), TEXT("300cm"));
		Edit(TEXT("参数"), TEXT("+"), TEXT("Float Scale = 1.2"));
		Edit(TEXT("动作 · Slash"), TEXT("Duration"), TEXT("1200ms"));
		Edit(TEXT("动作标记"), TEXT("Impact"), TEXT("200ms"));
		Edit(TEXT("命中 · Cut"), TEXT("Radius"), TEXT("23cm"));
		Edit(TEXT("投射物 · Shot"), TEXT("Speed"), TEXT("1500cm/s"));
		Edit(TEXT("动作消耗"), TEXT("+"), TEXT("Ammo = 2\nMana = 3"));
		Panel->Apply();
		TestTrue(TEXT("Reject a second declaration even if valid"), !Applied && Panel->HasPending() && !Document->Dirty());
		Edit(TEXT("动作消耗"), TEXT("+"), TEXT("Ammo = 2"));
		Panel->Apply();
		if (!TestTrue(TEXT("Single atomic update"), Applied == 1 && !Panel->HasPending()))
		{
			AddError(Panel->Error);
			return false;
		}
		const auto& Skill = Document->Set().Slots.FindChecked(TEXT("Sword"));
		const auto* Action = Document->FindAction(State);
		TestTrue(TEXT("Decoded name and optional fields"), Skill.DisplayName.ToString().Equals(TEXT("新\"名\\称"))
			&& Skill.Ability == TEXT("GA_Strike") && Skill.TagNames.Contains(TEXT("Skill.Test")) && Skill.CooldownMs == 2000
			&& Skill.Cost.FindRef(TEXT("Mana")) == 7.f && Skill.Cost.FindRef(TEXT("Stamina")) == 4.f
			&& Skill.Requirements.FindRef(TEXT("MaxDistance")) == TEXT("300cm") && Skill.Parameters.Contains(TEXT("Scale")));
		TestTrue(TEXT("Recompiled timing and declarations"), Action && Action->DurationMs == 1200 && Action->Clips.Num() == 1
			&& Action->Clips[0].StartMs == 200 && Action->Cost.FindRef(TEXT("Ammo")) == 2.f
			&& Skill.FindHit(TEXT("Cut")) && Skill.FindHit(TEXT("Cut"))->RadiusCm == 23.f
			&& Skill.Projectiles.Num() == 1 && Skill.Projectiles[0].SpeedCmPerSecond == 1500.f);
		const FString Updated = Document->Text();
		TestTrue(TEXT("Preserve formatting, comments and template"), Updated.Contains(TEXT("Name  =  \"新\\\"名\\\\称\" // 标题\r\n"))
			&& Updated.Contains(TEXT("23cm // 半径\r\n")) && Updated.Contains(TEXT("Hit Shared = C.Blade(2)\r\n"))
			&& !Updated.Replace(TEXT("\r\n"), TEXT("")).Contains(TEXT("\n")) && !Document->Dirty(TEXT("Common.dskl")));
		Edit(TEXT("技能 · Strike"), TEXT("Name"), TEXT("过期输入"));
		Panel->Apply();
		TestTrue(TEXT("Stale snapshot rejected"), Applied == 1 && !Panel->Error.IsEmpty() && Document->Text().Equals(Updated));
		TestTrue(TEXT("Undo restores every byte, redo restores the group"), Document->Undo() && Document->Text().Equals(Original)
			&& !Document->Dirty() && !Document->Undo() && Document->Undo(true) && Document->Text().Equals(Updated));
		const auto Fresh = SNew(SDskSkillProperties).Document(Document).State(State);
		if (!TestTrue(TEXT("Reopen validated skill"), Fresh->Sheet.Groups().Num() && Fresh->Sheet.Groups()[0].Fields.Num())) { return false; }
		for (const auto& Section : Fresh->Sheet.Groups())
		{
			for (const int32 Field : Section.Fields)
			{
				const auto& Prop = Fresh->Sheet.Field(Field);
				if (Prop.Key == TEXT("Cooldown") || Prop.Key == TEXT("Stamina"))
				{
					TestTrue(TEXT("Optional declaration removable"), Prop.bCanRemove);
					Fresh->Removed.Add(Field);
				}
			}
		}
		TestTrue(TEXT("Mark two removals without editing source"), Fresh->HasPending() && Fresh->Removed.Num() == 2 && Document->Text() == Updated);
		Fresh->Apply();
		TestTrue(TEXT("Removed optional fields only"), !Fresh->HasPending() && !Document->Text().Contains(TEXT("Cooldown ="))
			&& !Document->Text().Contains(TEXT("Stamina =")) && Document->Text().Contains(TEXT("Mana")) && Document->Valid());
		TestTrue(TEXT("One undo restores removed fields"), Document->Undo() && Document->Text() == Updated);
		Fresh->EditValue(Fresh->Sheet.Groups()[0].Fields[0], INVTEXT("外部修改冲突"));
		if (!TestTrue(TEXT("External change on isolated fixture"), Write(File, Original + TEXT("\r\n// external")))) { return false; }
		Fresh->Apply();
		TestTrue(TEXT("External edits preserved"), Fresh->HasPending() && !Fresh->Error.IsEmpty() && Document->Text().Equals(Updated));
		return !HasAnyErrors();
	}
}
#endif
