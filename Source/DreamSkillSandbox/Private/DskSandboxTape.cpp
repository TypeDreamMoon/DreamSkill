// Copyright DreamMoon. All Rights Reserved.

#include "DskSandboxTape.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace UE::DreamSkill::Sandbox
{
	void FTape::Branch(int32 Ms)
	{
		Commands.SetNum(Next);
		History.SetNum(Ms / 16);
	}

	static void Field(uint32& Code, FName Name)
	{
		Code = FCrc::StrCrc32(*Name.ToString(), Code);
	}

	bool FTape::Verify(const FFrame& Frame, const TArray<FEvent>& Events, bool bReplay, FString& Error)
	{
		// Compare stable properties only. World addresses, action GUIDs and actor labels change on replay.
		const int32 Index = Frame.Ms / 16 - 1;
		if (Index < 0 || (bReplay ? !History.IsValidIndex(Index) : Index != History.Num()))
		{
			Error = TEXT("沙盒时间步不连续"); return false;
		}
		uint32 Code = 0;
		auto Number = [&Code](int32 Value) { Code = FCrc::MemCrc32(&Value, sizeof(Value), Code); };
		Number(Frame.Ms);
		Number(Frame.Target);
		Number(Frame.Projectiles);
		Number(Frame.bAI);
		Number(Frame.bSkipped);
		Field(Code, Frame.Slot);
		for (const auto& Unit : Frame.Units)
		{
			Number(Unit.Id); Number(Unit.Team); Number(Unit.HP); Number(Unit.ActionMs);
			Field(Code, Unit.Action);
			Number(FMath::RoundToInt(Unit.Position.X * 10));
			Number(FMath::RoundToInt(Unit.Position.Y * 10));
			Number(FMath::RoundToInt(Unit.Position.Z * 10));
		}
		for (int32 I = Index ? History[Index-1].Count : 0; I < Events.Num(); ++I)
		{
			const auto& E = Events[I];
			Number(E.Ms); Field(Code, E.Kind); Number(E.Source); Number(E.Target); Number(E.Value);
			Code = FCrc::StrCrc32(*E.Detail, Code);
		}
		if (!bReplay) { History.Add(FCheck{Code, Events.Num()}); return true; }
		if (History[Index].Signature == Code && History[Index].Count == Events.Num()) { return true; }
		Error = FString::Printf(TEXT("回放在 %d ms 首次分歧，已暂停"), Frame.Ms);
		return false;
	}

	static FString CommandName(ECommand Value)
	{
		switch (Value)
		{
		case ECommand::Move: return TEXT("Move");
		case ECommand::Strike: return TEXT("Strike");
		case ECommand::Bolt: return TEXT("Bolt");
		case ECommand::Execute: return TEXT("Execute");
		case ECommand::Ultimate: return TEXT("Ultimate");
		case ECommand::Draft: return TEXT("Draft");
		case ECommand::Cancel: return TEXT("Cancel");
		case ECommand::Skip: return TEXT("Skip");
		case ECommand::ToggleAI: return TEXT("ToggleAI");
		case ECommand::Target: return TEXT("Target");
		default: return TEXT("Unknown");
		}
	}

	bool FTape::Write(const FConfig& Config, const FState& State, const TArray<FEvent>& Events, const FString& Fingerprint, FString& Out) const
	{
		Out.Reset();
		const auto Root = MakeShared<FJsonObject>();
		Root->SetNumberField(TEXT("version"), 1);
		Root->SetNumberField(TEXT("stepMs"), 16);
		Root->SetNumberField(TEXT("cursorMs"), State.Frame.Ms);
		Root->SetNumberField(TEXT("lengthMs"), State.LengthMs);
		Root->SetStringField(TEXT("error"), State.Error);
		Root->SetStringField(TEXT("draft"), Fingerprint);
		Root->SetStringField(TEXT("slot"), Config.DraftSlot.ToString());
		Root->SetStringField(TEXT("backend"), State.bRealm ? TEXT("DreamRealm") : TEXT("GamePreview"));
		Root->SetStringField(TEXT("map"), Config.Map == EMap::Level ? Config.Level.ToString() :
			FString(Config.Map == EMap::Court ? TEXT("Court") : TEXT("Barricade")));
		Root->SetNumberField(TEXT("enemies"), Config.Enemies);
		Root->SetNumberField(TEXT("distance"), Config.Distance);
		Root->SetNumberField(TEXT("heroHP"), Config.HeroHP);
		Root->SetNumberField(TEXT("enemyHP"), Config.EnemyHP);
		Root->SetBoolField(TEXT("firstFriendly"), Config.bFriendly);
		Root->SetBoolField(TEXT("ai"), Config.bAI);
		TArray<TSharedPtr<FJsonValue>> Inputs, Records, Checks;
		for (const auto& Row : Commands)
		{
			const auto Item = MakeShared<FJsonObject>();
			Item->SetNumberField(TEXT("atMs"), Row.At);
			Item->SetStringField(TEXT("command"), CommandName(Row.Input.Command));
			Item->SetStringField(TEXT("slot"), Row.Input.Slot.ToString());
			Item->SetNumberField(TEXT("x"), Row.Input.Axis.X);
			Item->SetNumberField(TEXT("y"), Row.Input.Axis.Y);
			Inputs.Add(MakeShared<FJsonValueObject>(Item));
		}
		for (const auto& E : Events)
		{
			const auto Item = MakeShared<FJsonObject>();
			Item->SetNumberField(TEXT("atMs"), E.Ms);
			Item->SetStringField(TEXT("kind"), E.Kind.ToString());
			Item->SetNumberField(TEXT("source"), E.Source);
			Item->SetNumberField(TEXT("target"), E.Target);
			Item->SetNumberField(TEXT("value"), E.Value);
			Item->SetStringField(TEXT("detail"), E.Detail);
			Records.Add(MakeShared<FJsonValueObject>(Item));
		}
		for (const auto& Check : History) { Checks.Add(MakeShared<FJsonValueNumber>(double(Check.Signature))); }
		Root->SetArrayField(TEXT("commands"), Inputs);
		Root->SetArrayField(TEXT("eventsThroughCursor"), Records);
		Root->SetArrayField(TEXT("frameChecks"), Checks);
		FString Text;
		if (!FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text))) { return false; }
		const FString Dir = FPaths::ProjectSavedDir() / TEXT("DreamSkill/Sandbox");
		if (!IFileManager::Get().MakeDirectory(*Dir, true)) { return false; }
		const FString File = Dir / (FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".json"));
		if (!FFileHelper::SaveStringToFile(Text, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
			&IFileManager::Get(), FILEWRITE_NoReplaceExisting)) { return false; }
		Out = FPaths::ConvertRelativePathToFull(File);
		return true;
	}
}
