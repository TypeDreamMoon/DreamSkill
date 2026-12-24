// Copyright DreamMoon. All Rights Reserved.

#include "SDskLoadoutPanel.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DskWorkspace.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Editor::Armory
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoadoutPanelWorkflow, "DreamSkill.Editor.Loadouts.ManifestWorkflow",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FLoadoutPanelWorkflow::RunTest(const FString&)
	{
		const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp")
			/ (TEXT("LoadoutWorkflow_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		auto& Storage = IFileManager::Get();
		if (FPaths::DirectoryExists(Folder) || !Storage.MakeDirectory(*Folder, true)) { return false; }
		const FString Base = Folder / TEXT("Pilot.dsks");
		const FString Manifest = Folder / TEXT("Pilot.loadouts.json");
		const FString Output = Folder / TEXT("PilotKit.dsks");
		const FString Late = Folder / TEXT("Slow.dsk");
		const FString Early = Folder / TEXT("Fast.dsk");
		const FString Unknown = Folder / TEXT("Foreign.loadouts.json");
		ON_SCOPE_EXIT
		{
			for (const FString& File : {Base, Manifest, Output, Late, Early, Unknown}) { Storage.Delete(*File); }
			Storage.DeleteDirectory(*Folder, false, false);
		};
		auto Write = [](const FString& File, const FString& Value)
		{
			return FFileHelper::SaveStringToFile(Value, *File, FFileHelper::EEncodingOptions::ForceUTF8);
		};
		auto Read = [](const FString& File)
		{
			FString Text;
			FFileHelper::LoadFileToString(Text, *File);
			return Text;
		};
		const auto Doc = MakeShared<FWorkspace>();
		FString Message;
		const FString Original = TEXT("Skill Slow : Fast {\n Override Action Cast { Duration = 500ms }\n}");
		if (!TestTrue(TEXT("Create independent source closure"), Write(Base, TEXT("SkillSet Pilot {\n Backend = GAS\n Skills { First = Fast }\n}")) &&
			Write(Early, TEXT("Skill Fast {\n Entry = Cast\n Ability = GA_DreamSkill\n Action Cast { Duration = 180ms }\n}")) &&
			Write(Late, Original) && Doc->Open(Base, Message) && Doc->Valid())) { return false; }

		FDraft D;
		if (!TestTrue(TEXT("Seed from unnamed character"), D.Start(*Doc, Message) && D.Entries.Num() == 2)) { return false; }
		const auto Weapon = D.Add(EGroup::Weapon, TEXT("Staff"));
		Weapon->Bindings.Add(FBinding{TEXT("Heavy"), TEXT("Slow")});
		D.Entries[1]->Weapons.Add(Weapon->Id);
		if (!D.Preview(*Doc, Message)) { AddError(Message); return false; }
		TestTrue(TEXT("Preview is read-only"), !FPaths::FileExists(Manifest) && !FPaths::FileExists(Output));
		TestTrue(TEXT("Unreviewed form changes rejected"), [&]
		{
			Weapon->Bindings[0].Skill = TEXT("Fast");
			return !D.Commit(*Doc, Message) && !FPaths::FileExists(Manifest);
		}());
		Weapon->Bindings[0].Skill = TEXT("Slow");
		if (!D.Preview(*Doc, Message) || !D.Commit(*Doc, Message)) { AddError(Message); return false; }
		const FString Generated = Read(Output);
		if (!TestTrue(TEXT("Generated child and readable manifest"), Generated.Contains(TEXT("Heavy = Slow")) && !D.bDirty
			&& D.Load(*Doc, Manifest, Message) && D.Preview(*Doc, Message)
			&& D.Plan.Outputs.Num() == 1 && D.Plan.Outputs[0].Status == Compiler::ELoadoutStatus::Current)) { return false; }

		const auto Panel = SNew(SDskLoadoutPanel).Workspace(Doc);
		TestTrue(TEXT("Form, selector and slot sources render"), Panel->OpenManifest(Manifest) && Panel->Review() && !Panel->Pending());
		Panel->SlatePrepass(1.f);
		Doc->Edit(Doc->Text() + TEXT("\n"));
		TestFalse(TEXT("Dirty workspaces cannot preview disk generation"), Panel->Review());
		if (!TestTrue(TEXT("Undo source edits"), Doc->Undo() && !Doc->Dirty())) { return false; }

		const FString Saved = Read(Manifest);
		Write(Manifest, Saved + TEXT("\r\n"));
		TestFalse(TEXT("Stale manifest cannot publish"), D.Commit(*Doc, Message));
		if (!D.Load(*Doc, Manifest, Message)) { AddError(Message); return false; }
		const auto Recipe = D.Entries.Last();
		Recipe->Bindings.Add(FBinding{TEXT("First"), TEXT("Slow")});
		D.Changed();
		if (!D.Preview(*Doc, Message)) { AddError(Message); return false; }
		TestTrue(TEXT("Show before and after values for each changed output"),
			D.Differences.FindRef(TEXT("PilotKit")).Contains(TEXT("-   First = Fast")) &&
			D.Differences.FindRef(TEXT("PilotKit")).Contains(TEXT("+   First = Slow")));
		Write(Late, Original + TEXT("\n"));
		TestFalse(TEXT("Stale skill invalidates generation"), D.Commit(*Doc, Message));
		TestTrue(TEXT("Rolling back preserves manifest and generated file"),
			Read(Manifest).Equals(Saved + TEXT("\r\n")) && Read(Output).Equals(Generated) && D.bDirty);
		Write(Late, Original);
		if (!D.Preview(*Doc, Message) || !D.Commit(*Doc, Message)) { AddError(Message); return false; }
		TArray<uint8> Bytes;
		TestTrue(TEXT("Preserve original BOM and generated override"), FFileHelper::LoadFileToArray(Bytes, *Manifest)
			&& Bytes.Num() > 3 && Bytes[0] == 0xef && Bytes[1] == 0xbb && Bytes[2] == 0xbf && Read(Output).Contains(TEXT("First = Slow")));

		for (const auto& Bad : {Saved.Replace(TEXT("\"Version\""), TEXT("\"Unknown\" : 1, \"Version\"")),
			Saved.Replace(TEXT("\"Version\""), TEXT("\"Version\" : 1, \"Version\""))})
		{
			Write(Unknown, Bad);
			TestTrue(TEXT("Ambiguous or new fields never round-trip lossy"),
				!D.Load(*Doc, Unknown, Message) && D.File.Equals(Manifest) && Read(Unknown).Equals(Bad));
		}
		return !HasAnyErrors();
	}
}
#endif
