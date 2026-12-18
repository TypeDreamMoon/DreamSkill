// Copyright DreamMoon. All Rights Reserved.

#include "MCP/DreamSkillMCP.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Editor::MCP
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskMCPProtocol, "DreamSkill.MCP.Protocol",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskMCPProtocol::RunTest(const FString& Parameters)
	{
		TestFalse(TEXT("Service is opt-in"), Enabled(TEXT("Project.uproject")));
		TestTrue(TEXT("Explicit editor request"), Enabled(TEXT("Project.uproject -DreamSkillMCP")));
		TestFalse(TEXT("Global disable wins"), Enabled(TEXT("-DreamSkillMCP -NoDreamMCP")));
		TestFalse(TEXT("Host is unsupported"), Enabled(TEXT("-DreamMCPHost -DreamSkillMCP")));
		TestFalse(TEXT("Automation never opens an endpoint"), Enabled(TEXT("-DreamSkillMCP -ExecCmds=Automation")));
		TestTrue(TEXT("Packaged manifest matches the read-only protocol"), ValidManifest());

		const FString Session = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString Auth = TEXT("X-Dream-Token: ") + Session + TEXT("\r\n");
		int32 Reads = 0;
		const auto Exchange = [&](const FString& Request, const FString& Headers, const FString& Body = FString())
		{
			const FTCHARToUTF8 Payload(*Body);
			const FString Message = FString::Printf(TEXT("%s HTTP/1.1\r\n%sContent-Length: %d\r\n\r\n%s"),
				*Request, *Headers, Payload.Length(), *Body);
			const FTCHARToUTF8 Bytes(*Message);
			TArray<uint8> Input, Output;
			Input.Append(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length());
			const bool bReady = Respond(Input, Session, [&](const FString&, FString&) { ++Reads; return false; }, Output);
			if (!TestTrue(TEXT("Complete reply"), bReady && !Output.IsEmpty())) { return FString(); }
			const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Output.GetData()), Output.Num());
			return FString(Text.Length(), Text.Get());
		};
		const FString Hello = TEXT("GET /dream/skill/hello");
		TestTrue(TEXT("No token"), Exchange(Hello, TEXT("")).StartsWith(TEXT("HTTP/1.1 401")));
		TestTrue(TEXT("Wrong token"), Exchange(Hello, TEXT("X-Dream-Token: wrong\r\n")).StartsWith(TEXT("HTTP/1.1 401")));
		TestTrue(TEXT("Origin blocked"), Exchange(Hello, Auth + TEXT("oRiGiN: null\r\n")).StartsWith(TEXT("HTTP/1.1 403")));
		const FString Answer = Exchange(Hello, Auth);
		TestTrue(TEXT("Protocol 1 hello never leaks the session"), Answer.StartsWith(TEXT("HTTP/1.1 200"))
			&& Answer.Contains(TEXT("\"protocol\":1")) && Answer.Contains(TEXT("\"simulate\"")) && !Answer.Contains(Session));
		TestTrue(TEXT("Disallow duplicate headers"), Exchange(Hello, Auth + Auth).StartsWith(TEXT("HTTP/1.1 400")));
		TestTrue(TEXT("No editor shutdown"), Exchange(TEXT("POST /dream/skill/shutdown"), Auth).StartsWith(TEXT("HTTP/1.1 409")));
		TestTrue(TEXT("Reject wrong verb"), Exchange(TEXT("GET /dream/skill/call"), Auth).StartsWith(TEXT("HTTP/1.1 405")));
		TestTrue(TEXT("Short call"), Exchange(TEXT("POST /dream/skill/call"), Auth,
			TEXT("{\"id\":\"请求\",\"action\":\"status\",\"args\":{}}")).Contains(TEXT("\"ok\":true")));
		TestEqual(TEXT("No source reads for protocol requests"), Reads, 0);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskMCPSources, "DreamSkill.MCP.Sources",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskMCPSources::RunTest(const FString& Parameters)
	{
		int32 Reads = 0;
		const auto Source = [&](const FString& Path, FString& Text)
		{
			++Reads;
			const FString Name = FPaths::GetCleanFilename(Path);
			if (Name == TEXT("Runner.dsks")) { Text = TEXT("SkillSet Runner {\nBackend = GAS\nSkills { Sword = Slash }\n}"); }
			else if (Name == TEXT("Slash.dsk")) { Text = TEXT("Skill Slash {\nEntry = A1\nAbility = GA_DreamSkill\nAction A1 { Duration = 850ms }\n}"); }
			else if (Name == TEXT("Bad.dsk")) { Text = TEXT("Skill Bad {"); }
			else if (Name == TEXT("Escape.dsks")) { Text = TEXT("use \"Plan/Secret.dskl\" as S\nSkillSet Escape {}"); }
			else { AddError(TEXT("Unexpected read request.")); return false; }
			return true;
		};
		const auto Check = [&](const FString& File, const FString& Rounds = FString())
		{
			auto Request = MakeShared<FJsonObject>();
			auto Args = MakeShared<FJsonObject>();
			Args->SetStringField(TEXT("file"), File);
			if (!Rounds.IsEmpty()) { Args->SetStringField(TEXT("rounds"), Rounds); }
			Request->SetStringField(TEXT("action"), Rounds.IsEmpty() ? TEXT("validate") : TEXT("simulate"));
			Request->SetObjectField(TEXT("args"), Args);
			return Call(Encode(Request), Source);
		};
		TestEqual(TEXT("Reject unknown action"), Call(TEXT("{\"action\":\"build\"}"), Source).Status, 404);
		TestEqual(TEXT("Reject extra arguments"), Call(TEXT("{\"action\":\"status\",\"args\":{\"exec\":\"test\"}}"), Source).Status, 400);
		TestEqual(TEXT("Reject malformed JSON"), Call(TEXT("["), Source).Status, 400);
		for (const TCHAR* Path : { TEXT("Plan/Secret.dsk"), TEXT("C:/Secret.dsk"), TEXT("DreamSource/Skill/../../Secret.dsk"),
			TEXT("DreamSource/Skill/..\\Secret.dsk"), TEXT("DreamSource/Skill/Plan/Secret.dsk"), TEXT("DreamSource/Skill/Other.txt"),
			TEXT("DreamSource/Skill/Secret.dsk:stream.dsk"), TEXT("DreamSource/Skill/CON.dsk"), TEXT("DreamSource/Skill/Sub//File.dsk") })
		{
			TestTrue(Path, Check(Path).Body->GetStringField(TEXT("reason")) == TEXT("invalid-path"));
		}
		const FString Set = TEXT("DreamSource/Skill/Runner.dsks");
		TestEqual(TEXT("No freeform scripts"), Check(Set, TEXT("0 Input.Light;quit")).Status, 400);
		TestEqual(TEXT("Decreasing timestamps"), Check(Set, TEXT("10\n5")).Status, 400);
		TestEqual(TEXT("Rejected before reading"), Reads, 0);
		TestFalse(TEXT("Blocked import"), Check(TEXT("DreamSource/Skill/Escape.dsks")).Body->GetBoolField(TEXT("ok")));
		TestEqual(TEXT("Never read the forbidden dependency"), Reads, 1);
		TestTrue(TEXT("Skill syntax"), Check(TEXT("DreamSource/Skill/Slash.dsk")).Body->GetBoolField(TEXT("ok")));
		const auto Bad = Check(TEXT("DreamSource/Skill/Bad.dsk"));
		TestTrue(TEXT("Located source error"), Bad.Body->GetStringField(TEXT("outcome")) == TEXT("source-error")
			&& !Bad.Body->GetArrayField(TEXT("diagnostics")).IsEmpty());
		const auto Valid = Check(Set);
		TestTrue(TEXT("Compile the graph in memory"), Valid.Body->GetBoolField(TEXT("ok"))
			&& Valid.Body->GetObjectField(TEXT("data"))->GetNumberField(TEXT("skills")) == 1);
		const auto Replay = Check(Set, TEXT("0 Input.Light\n500"));
		TestTrue(TEXT("Simulate two input rounds"), Replay.Body->GetBoolField(TEXT("ok"))
			&& Replay.Body->GetObjectField(TEXT("data"))->GetArrayField(TEXT("frames")).Num() == 2
			&& Replay.Body->GetArrayField(TEXT("writes")).IsEmpty());
		return !HasAnyErrors();
	}
}
#endif
