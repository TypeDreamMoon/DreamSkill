// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace UE::DreamSkill::Editor::MCP
{
	void Startup();
	void Shutdown();

	using FObject = TSharedRef<FJsonObject>;
	using FRead = TFunctionRef<bool(const FString&, FString&)>;
	struct FReply
	{
		int32 Status;
		FObject Body;
	};

	bool Enabled(const TCHAR* Options);
	bool ValidManifest();
	bool ReadSource(const FString& Path, FString& Text);
	FObject Identity();
	FString Encode(const FObject& Object);
	TSharedPtr<FJsonObject> Decode(const FString& Text);

	/** One bounded HTTP request. False means the socket needs more bytes. */
	bool Respond(const TArray<uint8>& Input, const FString& Token, FRead Read, TArray<uint8>& Output);
	FReply Call(const FString& Body, FRead Read);
	FReply Refuse(int32 Status, const TCHAR* Reason, const TCHAR* Summary);
}
