// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCommandlet.h"

#include "DreamSkillFormat.h"
#include "DreamSkillRoutes.h"
#include "DskSetCommand.h"
#include "DskProductionCommand.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, DreamSkillCompiler)
DEFINE_LOG_CATEGORY_STATIC(LogDreamSkillCheck, Log, All);

int32 UDreamSkillCommandlet::Main(const FString& Params)
{
	using namespace UE::DreamSkill::Lang;
	TArray<FString> Tokens, Switches;
	ParseCommandLine(*Params, Tokens, Switches);
	if (const auto Result = UE::DreamSkill::Compiler::Command::RunProduction(Switches)) { return Result.GetValue(); }
	UE::DreamSkill::Compiler::Command::FOptions Options;
	if (!Options.Read(Switches))
	{
		UE_LOG(LogDreamSkillCheck, Error, TEXT("Choose one mode: -Check -File=<source> | -Check -Root=<directory> [-Routes] | -Check -Set=<file.dsks> | -Build -Set=<file.dsks> -Out=/Game/Folder [-NoSave] | -Inspect=/Game/Folder/SetId | -BuildTree=/Game/Folder/SetId -Out=/Game/Trees [-NoSave]"));
		return 2;
	}
	if (!Options.Set.IsEmpty() || !Options.Inspect.IsEmpty() || !Options.BuildTree.IsEmpty())
	{
		return UE::DreamSkill::Compiler::Command::RunSet(Options);
	}

	const FString& File = Options.File;
	FString& Root = Options.Root;
	const bool bIncludeRoutes = Options.bRoutes;
	TArray<FString> Files;
	if (!File.IsEmpty())
	{
		Files.Add(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), File));
	}
	else
	{
		Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Root);
		for (const TCHAR* Pattern : { TEXT("*.dsk"), TEXT("*.dsks"), TEXT("*.dskl"), TEXT("*.dtr") })
		{
			if (bIncludeRoutes || FCString::Strcmp(Pattern, TEXT("*.dtr")) != 0)
			{
				IFileManager::Get().FindFilesRecursive(Files, *Root, Pattern, true, false, false);
			}
		}
		Files.Sort();
	}
	if (Files.IsEmpty())
	{
		UE_LOG(LogDreamSkillCheck, Error, TEXT("No skill sources under %s"), *Root);
		return 2;
	}
	int32 Failed = 0;
	for (const FString& Path : Files)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			UE_LOG(LogDreamSkillCheck, Error, TEXT("Cannot read %s"), *Path);
			++Failed;
			continue;
		}
		TArray<FDiagnostic> Diagnostics;
		const FString Extension = FPaths::GetExtension(Path).ToLower();
		if (Extension == TEXT("dtr"))
		{
			FRouteDocument Routes;
			if (ParseRoutes(Text, Routes, Diagnostics))
			{
				UE_LOG(LogDreamSkillCheck, Display, TEXT("%s: %d routes"), *Path, Routes.Routes.Num());
				continue;
			}
		}
		else if (Extension == TEXT("dsk") || Extension == TEXT("dsks") || Extension == TEXT("dskl"))
		{
			FDocument Doc;
			if (Parse(Text, Doc, Diagnostics, Path))
			{
				int32 Actions = 0, Edges = 0;
				for (const FNode& Node : Doc.Nodes)
				{
					Actions += Node.Kind == ENodeKind::Action;
					Edges += Node.Kind == ENodeKind::Transition;
				}
				UE_LOG(LogDreamSkillCheck, Display, TEXT("%s: %d nodes, %d actions, %d transitions"), *Path, Doc.Nodes.Num(), Actions, Edges);
				continue;
			}
		}
		else
		{
			UE_LOG(LogDreamSkillCheck, Error, TEXT("Expected a .dsk, .dsks, .dskl or SkillRoutes .dtr file: %s"), *Path);
		}
		++Failed;
		for (const FDiagnostic& Issue : Diagnostics)
		{
			UE_LOG(LogDreamSkillCheck, Error, TEXT("%s(%d,%d): %s %s"), *Path, Issue.Span.Line, Issue.Span.Column, *Issue.Code, *Issue.Message);
		}
	}
	UE_LOG(LogDreamSkillCheck, Display, TEXT("Syntax check: %d file(s), %d failed."), Files.Num(), Failed);
	return Failed == 0 ? 0 : 1;
}
