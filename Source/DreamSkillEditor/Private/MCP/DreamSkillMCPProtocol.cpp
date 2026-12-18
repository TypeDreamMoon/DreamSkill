// Copyright DreamMoon. All Rights Reserved.

#include "MCP/DreamSkillMCP.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"

namespace UE::DreamSkill::Editor::MCP
{
	static const TCHAR* Actions[] = { TEXT("status"), TEXT("validate"), TEXT("simulate") };

	FString Encode(const FObject& Object)
	{
		FString Text;
		FJsonSerializer::Serialize(Object, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
		return Text;
	}

	TSharedPtr<FJsonObject> Decode(const FString& Text)
	{
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root)) { return nullptr; }
		return Root;
	}

	bool ValidManifest()
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		FString Text;
		if (!Plugin || !FFileHelper::LoadFileToString(Text, *(Plugin->GetBaseDir() / TEXT("Resources/DreamMCP.json")))) { return false; }
		const auto Manifest = Decode(Text);
		if (!Manifest || Manifest->GetNumberField(TEXT("protocol")) != 1 || Manifest->GetNumberField(TEXT("schema")) != 1
			|| Manifest->GetStringField(TEXT("route")) != TEXT("/dream/skill") || Manifest->GetStringField(TEXT("id")) != TEXT("skill")
			|| Manifest->GetStringField(TEXT("plugin")) != TEXT("DreamSkill")) { return false; }
		const auto& List = Manifest->GetArrayField(TEXT("actions"));
		if (List.Num() != UE_ARRAY_COUNT(Actions)) { return false; }
		for (int32 I = 0; I < List.Num(); ++I)
		{
			const auto Definition = List[I]->AsObject();
			if (!Definition || Definition->GetStringField(TEXT("name")) != Actions[I]
				|| Definition->GetBoolField(TEXT("writes")) || Definition->GetBoolField(TEXT("long"))) { return false; }
		}
		return true;
	}

	FObject Identity()
	{
		auto Object = MakeShared<FJsonObject>();
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		Object->SetStringField(TEXT("plugin"), Plugin ? Plugin->GetDescriptor().VersionName : FString());
		Object->SetStringField(TEXT("engine"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
		Object->SetStringField(TEXT("id"), TEXT("skill"));
		Object->SetNumberField(TEXT("protocol"), 1);
		Object->SetNumberField(TEXT("pid"), FPlatformProcess::GetCurrentProcessId());
		Object->SetStringField(TEXT("mode"), TEXT("editor"));
		Object->SetBoolField(TEXT("render"), false);
		Object->SetField(TEXT("ws"), MakeShared<FJsonValueNull>());
		return Object;
	}

	static FReply Dispatch(const FString& Verb, const FString& Route, const TMap<FString, FString>& Headers,
		const FString& Token, const FString& Body, FRead Read)
	{
		if (Headers.Contains(TEXT("origin"))) { return Refuse(403, TEXT("origin-not-allowed"), TEXT("Browser requests are disabled.")); }
		const FString Given = Headers.FindRef(TEXT("x-dream-token"));
		uint32 Diff = Token.IsEmpty() || Token.Len() != Given.Len();
		if (!Diff)
		{
			for (int32 I = 0; I < Token.Len(); ++I) { Diff |= Given[I] ^ Token[I]; }
		}
		if (Diff) { return Refuse(401, TEXT("bad-token"), TEXT("Missing or invalid session.")); }
		const bool bHello = Route == TEXT("/dream/skill/hello");
		const bool bStop = Route == TEXT("/dream/skill/shutdown");
		if (!bHello && !bStop && Route != TEXT("/dream/skill/call")) { return Refuse(404, TEXT("unknown-route"), TEXT("Unknown route.")); }
		if (Verb != (bHello ? TEXT("GET") : TEXT("POST"))) { return Refuse(405, TEXT("bad-method"), TEXT("Wrong HTTP method.")); }
		if (bStop) { return Refuse(409, TEXT("not-a-host"), TEXT("Cannot shut down an editor.")); }
		if (!bHello) { return Call(Body, Read); }
		auto Hello = Identity();
		Hello->SetBoolField(TEXT("busy"), false);
		TArray<TSharedPtr<FJsonValue>> Names;
		for (const TCHAR* Action : Actions) { Names.Add(MakeShared<FJsonValueString>(Action)); }
		Hello->SetArrayField(TEXT("actions"), Names);
		return {200, Hello};
	}

	static bool SendReply(const FReply& Reply, TArray<uint8>& Output)
	{
		const FString Body = Encode(Reply.Body);
		const FTCHARToUTF8 Bytes(*Body);
		const FString Header = FString::Printf(TEXT("HTTP/1.1 %d %s\r\nContent-Type: application/json; charset=utf-8\r\nContent-Length: %d\r\nConnection: close\r\nCache-Control: no-store\r\n\r\n"),
			Reply.Status, Reply.Status == 200 ? TEXT("OK") : TEXT("Error"), Bytes.Length());
		const FTCHARToUTF8 EncodedHeader(*Header);
		Output.Reset();
		Output.Append(reinterpret_cast<const uint8*>(EncodedHeader.Get()), EncodedHeader.Length());
		Output.Append(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length());
		return true;
	}

	bool Respond(const TArray<uint8>& Input, const FString& Token, FRead Read, TArray<uint8>& Output)
	{
		// Only a single length-delimited message per connection. Never accept ambiguous framing.
		const auto Invalid = [&] { return SendReply(Refuse(400, TEXT("bad-request"), TEXT("Invalid HTTP request.")), Output); };
		int32 Split = 0;
		while (Split + 4 <= Input.Num() && FMemory::Memcmp(Input.GetData() + Split, "\r\n\r\n", 4) != 0) { ++Split; }
		if (Split > 8192 || Input.Contains(0)) { return Invalid(); }
		if (Split + 4 > Input.Num()) { return false; }
		const FUTF8ToTCHAR Head(reinterpret_cast<const ANSICHAR*>(Input.GetData()), Split);
		TArray<FString> Lines, First;
		FString(Head.Length(), Head.Get()).ParseIntoArrayLines(Lines);
		if (Lines.IsEmpty() || Lines[0].ParseIntoArrayWS(First) != 3 || !First[2].StartsWith(TEXT("HTTP/1."))) { return Invalid(); }
		TMap<FString, FString> Headers;
		for (int32 I = 1; I < Lines.Num(); ++I)
		{
			FString Name, Value;
			if (!Lines[I].Split(TEXT(":"), &Name, &Value)) { return Invalid(); }
			Name.TrimStartAndEndInline();
			Name.ToLowerInline();
			if (Name.IsEmpty() || Name == TEXT("transfer-encoding") || Headers.Contains(Name)) { return Invalid(); }
			Headers.Add(Name, Value.TrimStartAndEnd());
		}
		int32 Length = 0;
		if (const FString* Size = Headers.Find(TEXT("content-length")))
		{
			if (Size->Len() > 5 || !LexTryParseString(Length, **Size) || Length < 0 || Length > 8192
				|| FString::FromInt(Length) != *Size) { return Invalid(); }
		}
		const int32 Start = Split + 4;
		if (Input.Num() < Start + Length) { return false; }
		if (Input.Num() > Start + Length) { return Invalid(); }
		FString Body;
		if (Length)
		{
			const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Input.GetData() + Start), Length);
			Body = FString(Text.Length(), Text.Get());
		}
		return SendReply(Dispatch(First[0], First[1], Headers, Token, Body, Read), Output);
	}
}
