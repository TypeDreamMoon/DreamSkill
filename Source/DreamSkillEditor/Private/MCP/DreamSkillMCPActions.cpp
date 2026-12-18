// Copyright DreamMoon. All Rights Reserved.

#include "MCP/DreamSkillMCP.h"

#include "DreamSkillCompiler.h"
#include "DreamSkillSimulation.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Editor::MCP
{
	static constexpr const TCHAR* SourceRoot = TEXT("DreamSource/Skill/");

	static FString ProjectPrefix()
	{
		FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
		FPaths::NormalizeDirectoryName(Path);
		return Path + TEXT("/");
	}

	static bool Allowed(const FString& Relative, bool bDependency)
	{
		if (Relative.Len() > 320 || !Relative.StartsWith(SourceRoot, ESearchCase::CaseSensitive)) { return false; }
		TArray<FString> Parts;
		Relative.ParseIntoArray(Parts, TEXT("/"), false);
		const FString Ext = FPaths::GetExtension(Relative);
		if (Ext != TEXT("dsk") && Ext != TEXT("dsks") && Ext != TEXT("dskl")
			&& !(bDependency && (Ext == TEXT("dtr") || Ext == TEXT("dstage") || Ext == TEXT("stage")))) { return false; }
		Parts.Last().LeftChopInline(Ext.Len() + 1);
		for (const auto& Part : Parts)
		{
			if (Part.IsEmpty() || Part.Equals(TEXT("Plan"), ESearchCase::IgnoreCase)) { return false; }
			const FString Upper = Part.ToUpper();
			if (Upper == TEXT("CON") || Upper == TEXT("PRN") || Upper == TEXT("AUX") || Upper == TEXT("NUL")
				|| (Upper.Len() == 4 && (Upper.StartsWith(TEXT("COM")) || Upper.StartsWith(TEXT("LPT")))
					&& FChar::IsDigit(Upper[3]))) { return false; }
			for (TCHAR C : Part)
			{
				if (!FChar::IsAlnum(C) && C != '_' && C != '-' && !(C >= 0x3400 && C <= 0x9fff)) { return false; }
			}
		}
		return true;
	}

	bool ReadSource(const FString& Path, FString& Text)
	{
		IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
		const FString Project = ProjectPrefix();
		FString Relative = Path;
		if (!Relative.RemoveFromStart(Project, ESearchCase::CaseSensitive) || !Allowed(Relative, true)) { return false; }
		FString Current = Project;
		TArray<FString> Parts;
		Relative.ParseIntoArray(Parts, TEXT("/"));
		for (const FString& Part : Parts)
		{
			Current /= Part;
			if (Files.IsSymlink(*Current) != ESymlinkResult::NonSymlink) { return false; }
		}
		const int64 Size = Files.FileSize(*Current);
		return Size >= 0 && Size <= 512 * 1024 && FFileHelper::LoadFileToString(Text, *Current);
	}

	static FReply Result(const TCHAR* Summary, const TCHAR* Outcome = TEXT("ok"), const TCHAR* Reason = nullptr, int32 Status = 200)
	{
		FObject Body = MakeShared<FJsonObject>();
		Body->SetBoolField(TEXT("ok"), FCString::Strcmp(Outcome, TEXT("ok")) == 0);
		Body->SetStringField(TEXT("outcome"), Outcome);
		Body->SetStringField(TEXT("summary"), Summary);
		if (Reason) { Body->SetStringField(TEXT("reason"), Reason); }
		else { Body->SetField(TEXT("reason"), MakeShared<FJsonValueNull>()); }
		Body->SetObjectField(TEXT("data"), MakeShared<FJsonObject>());
		for (const TCHAR* Field : { TEXT("writes"), TEXT("diagnostics"), TEXT("artifacts"), TEXT("next") })
		{
			Body->SetArrayField(Field, TArray<TSharedPtr<FJsonValue>>{});
		}
		return {Status, Body};
	}

	FReply Refuse(int32 Status, const TCHAR* Reason, const TCHAR* Summary)
	{
		return Result(Summary, TEXT("refused"), Reason, Status);
	}

	static FReply Errors(const TArray<Compiler::FIssue>& Issues, const FString& File)
	{
		auto Reply = Result(TEXT("Skill validation failed."), TEXT("source-error"));
		TArray<TSharedPtr<FJsonValue>> Diagnostics;
		const FString Project = ProjectPrefix();
		for (const auto& Issue : Issues)
		{
			if (Diagnostics.Num() >= 64) { break; }
			const auto& D = Issue.Diagnostic;
			auto Object = MakeShared<FJsonObject>();
			FString Relative = Issue.File;
			if (FPaths::IsRelative(Relative)) { Relative = FPaths::GetPath(File) / Relative; }
			else { Relative.RemoveFromStart(Project); }
			Object->SetStringField(TEXT("file"), Allowed(Relative, true) ? Relative : File);
			Object->SetStringField(TEXT("code"), D.Code);
			Object->SetStringField(TEXT("severity"), TEXT("error"));
			Object->SetStringField(TEXT("message"), D.Message.Replace(*Project, TEXT("")).Left(512));
			Object->SetNumberField(TEXT("line"), FMath::Max(1, D.Span.Line));
			Object->SetNumberField(TEXT("column"), FMath::Max(1, D.Span.Column));
			Diagnostics.Add(MakeShared<FJsonValueObject>(Object));
		}
		Reply.Body->SetArrayField(TEXT("diagnostics"), Diagnostics);
		return Reply;
	}

	static bool ParseRounds(const FString& Rounds, TArray<FDreamSkillSimStep>& Steps)
	{
		TArray<FString> Lines;
		Rounds.ParseIntoArrayLines(Lines);
		if (Lines.IsEmpty() || Lines.Num() > 64) { return false; }
		for (const FString& Line : Lines)
		{
			TArray<FString> Words;
			Line.ParseIntoArrayWS(Words);
			int64 Now = 0;
			if (Words.IsEmpty() || Words.Num() > 2 || Words[0].Len() > 8 || !LexTryParseString(Now, *Words[0])
				|| Now < 0 || FString::Printf(TEXT("%lld"), Now) != Words[0]
				|| (!Steps.IsEmpty() && Now < Steps.Last().Now)) { return false; }
			auto& Step = Steps.AddDefaulted_GetRef();
			Step.Now = Now;
			if (Words.Num() == 2)
			{
				if (Words[1].Len() > 96) { return false; }
				for (TCHAR C : Words[1]) { if (!FChar::IsAlnum(C) && C != '_' && C != '.') { return false; } }
				Step.Commands.Add(FName(*Words[1]));
			}
		}
		return true;
	}

	static FReply Simulate(const Compiler::FCompiledSet& Draft, const TArray<FDreamSkillSimStep>& Steps)
	{
		// Only the data needed by the deterministic router. Never publish, load assets or control a world.
		auto* Set = NewObject<UDreamSkillSet>(GetTransientPackage(), NAME_None, RF_Transient);
		Set->SetId = Draft.SetId;
		Set->Version = 1;
		Set->FrameRate = Draft.FrameRate;
		Set->InputBufferMs = Draft.InputBufferMs;
		Set->Inputs = Draft.Inputs;
		Set->InputGroups = Draft.InputGroups;
		Set->Routes = Draft.Routes;
		for (const auto& Pair : Draft.Slots)
		{
			auto* Skill = NewObject<UDreamSkillAsset>(Set, NAME_None, RF_Transient);
			Skill->Definition = Pair.Value;
			Skill->Definition.Version = Set->Version;
			Set->Skills.Add(Pair.Key, Skill);
		}
		FString Error;
		TArray<FDreamSkillSimFrame> Frames;
		if (!FDreamSkillSimulation::Replay(*Set, Steps, Frames, Error))
		{
			return Result(*Error.Left(512), TEXT("source-error"), TEXT("simulation-failed"));
		}
		auto Reply = Result(TEXT("Replayed input routing with default context and empty balances."));
		TArray<TSharedPtr<FJsonValue>> Trace;
		for (const auto& Frame : Frames)
		{
			auto Row = MakeShared<FJsonObject>();
			Row->SetNumberField(TEXT("ms"), Frame.Now);
			Row->SetStringField(TEXT("state"), Frame.State.ToString());
			Row->SetStringField(TEXT("edge"), Frame.Edge.ToString());
			Row->SetStringField(TEXT("reason"), Frame.Reason.ToString());
			Row->SetNumberField(TEXT("commits"), Frame.Commits);
			Trace.Add(MakeShared<FJsonValueObject>(Row));
		}
		Reply.Body->GetObjectField(TEXT("data"))->SetArrayField(TEXT("frames"), Trace);
		return Reply;
	}

	FReply Call(const FString& Body, FRead Read)
	{
		const auto Request = Decode(Body);
		if (!Request) { return Refuse(400, TEXT("bad-request"), TEXT("Expected a JSON object.")); }
		const auto Bad = [] { return Refuse(400, TEXT("bad-args"), TEXT("Check the action's argument schema.")); };
		FString Action;
		Request->TryGetStringField(TEXT("action"), Action);
		const TSharedPtr<FJsonObject>* Supplied = nullptr;
		if (Request->HasField(TEXT("args")) && !Request->TryGetObjectField(TEXT("args"), Supplied)) { return Bad(); }
		const auto Args = Supplied ? *Supplied : MakeShared<FJsonObject>().ToSharedPtr();
		if (Action == TEXT("status"))
		{
			if (Args->Values.Num()) { return Bad(); }
			auto Reply = Result(TEXT("DreamSkill editor source checks are read-only."));
			Reply.Body->GetObjectField(TEXT("data"))->SetStringField(TEXT("sourceRoot"), SourceRoot);
			return Reply;
		}
		const bool bSimulate = Action == TEXT("simulate");
		if (!bSimulate && Action != TEXT("validate")) { return Refuse(404, TEXT("unknown-action"), TEXT("Action unavailable.")); }
		FString File, Rounds;
		TArray<FDreamSkillSimStep> Steps;
		if (Args->Values.Num() != (bSimulate ? 2 : 1) || !Args->HasTypedField<EJson::String>(TEXT("file"))
			|| !Args->TryGetStringField(TEXT("file"), File)
			|| (bSimulate && (!File.EndsWith(TEXT(".dsks")) || !Args->HasTypedField<EJson::String>(TEXT("rounds"))
				|| !Args->TryGetStringField(TEXT("rounds"), Rounds)
				|| !ParseRounds(Rounds, Steps)))) { return Bad(); }
		if (!Allowed(File, false)) { return Refuse(200, TEXT("invalid-path"), TEXT("Use DreamSource/Skill/ project paths.")); }

		const FString Project = ProjectPrefix();
		const FString Path = Project / File;
		int32 Remaining = 2 * 1024 * 1024, Files = 128;
		const auto Load = [&](const FString& Absolute, FString& Text)
		{
			FString Relative = Absolute;
			return Relative.RemoveFromStart(Project, ESearchCase::CaseSensitive) && Allowed(Relative, true)
				&& --Files >= 0 && Read(Absolute, Text) && (Remaining -= Text.Len()) >= 0;
		};
		TArray<Compiler::FIssue> Issues;
		if (File.EndsWith(TEXT(".dsks")))
		{
			Compiler::FCompiledSet Draft;
			if (!Compiler::CompileDraft(Path, Load, Draft, Issues)) { return Errors(Issues, File); }
			if (bSimulate) { return Simulate(Draft, Steps); }
			auto Reply = Result(TEXT("Skill set validated in memory."));
			auto Data = Reply.Body->GetObjectField(TEXT("data"));
			Data->SetStringField(TEXT("set"), Draft.SetId.ToString());
			Data->SetNumberField(TEXT("skills"), Draft.Slots.Num());
			Data->SetNumberField(TEXT("routes"), Draft.Routes.Num());
			return Reply;
		}
		FString Text;
		if (!Load(Path, Text)) { return Refuse(200, TEXT("unavailable"), TEXT("Source unavailable or exceeds limits.")); }
		Lang::FDocument Doc;
		TArray<Lang::FDiagnostic> Diagnostics;
		if (!Lang::Parse(Text, Doc, Diagnostics, Path))
		{
			for (auto& D : Diagnostics) { Issues.Add({Path, MoveTemp(D)}); }
			return Errors(Issues, File);
		}
		return Result(TEXT("Skill source parsed successfully."));
	}
}
