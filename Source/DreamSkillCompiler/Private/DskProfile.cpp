// Copyright DreamMoon. All Rights Reserved.

#include "DskProfile.h"
#include "Dom/JsonObject.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace UE::DreamSkill::Compiler
{
	namespace Profiles
	{
		static bool ValidLeaf(const FString& Name)
		{
			return Name.EndsWith(TEXT(".preview.json"), ESearchCase::CaseSensitive)
				&& !Name.StartsWith(TEXT(".")) && Name == FPaths::GetCleanFilename(Name)
				&& !Name.Contains(TEXT(":")) && !Name.Contains(TEXT("\\")) && Name == FPaths::MakeValidFileName(Name);
		}

		static bool ValidReference(const FString& Value)
		{
			return !Value.IsEmpty() && Value.Len() < NAME_SIZE && !Value.Contains(TEXT(":"))
				&& !Value.StartsWith(TEXT("/Script/")) && !Value.StartsWith(TEXT("/Temp/"))
				&& !Value.StartsWith(TEXT("/Memory/")) && FPackageName::IsValidObjectPath(Value);
		}

		// FJsonObject would retain only the last occurrence of duplicate keys. Resource IDs are FNames.
		static bool CheckKeys(const FString& Text, FString& Error)
		{
			const auto Reader = TJsonReaderFactory<>::Create(Text);
			TSet<FString> Keys[2];
			int32 Depth = 0;
			EJsonNotation Token;
			while (Reader->ReadNext(Token))
			{
				if (Token == EJsonNotation::ObjectEnd)
				{
					if (Depth <= 0) { return false; }
					--Depth;
					continue;
				}
				if (Token == EJsonNotation::ArrayStart || Token == EJsonNotation::Error) { return false; }
				if (Depth > 0)
				{
					const FString Key = Reader->GetIdentifier().ToLower();
					if (Key.IsEmpty() || Keys[Depth - 1].Contains(Key))
					{
						Error = TEXT("空字段或重复标识符  ") + Key;
						return false;
					}
					Keys[Depth - 1].Add(Key);
				}
				if (Token == EJsonNotation::ObjectStart)
				{
					if (Depth >= 2 || (Depth && Reader->GetIdentifier() != TEXT("Resources"))) { return false; }
					++Depth;
				}
			}
			return Depth == 0 && Reader->GetErrorMessage().IsEmpty();
		}

		static bool Apply(const FJsonObject& Obj, FResolvedProfile& Result, bool bDelta, FString& Error)
		{
			auto Bad = [&](const FString& Key)
			{
				Error = TEXT("预览字段或值无效  ") + Key;
				return false;
			};
			auto Asset = [bDelta](const FJsonValue& Json, FSoftObjectPath& Out)
			{
				if (bDelta && Json.Type == EJson::Null) { Out.Reset(); return true; }
				FString Value;
				if (Json.Type != EJson::String || !Json.TryGetString(Value) || !ValidReference(Value)) { return false; }
				Out = FSoftObjectPath(Value);
				return true;
			};
			for (const auto& Pair : Obj.Values)
			{
				const FString Key(*Pair.Key);
				if (!Pair.Value) { return Bad(Key); }
				const auto& Json = *Pair.Value;
				if (Key == TEXT("Version") || Key == TEXT("Base")) { continue; }
				if (Key == TEXT("Mesh") || Key == TEXT("Weapon") || Key == TEXT("Opponent") || Key == TEXT("Idle") || Key == TEXT("Flinch") || Key == TEXT("ReferencePose"))
				{
					auto& Target = Key == TEXT("Mesh") ? Result.Mesh : Key == TEXT("Weapon") ? Result.Weapon :
						Key == TEXT("Opponent") ? Result.Opponent : Key == TEXT("Idle") ? Result.Idle :
						Key == TEXT("Flinch") ? Result.Flinch : Result.ReferencePose;
					if (!Asset(Json, Target)) { return Bad(Key); }
				}
				else if (Key == TEXT("Socket"))
				{
					FString Name;
					if (Json.Type != EJson::String || !Json.TryGetString(Name) || Name.Len() >= NAME_SIZE) { return Bad(Key); }
					Result.Socket = FName(*Name);
				}
				else if (Key == TEXT("MeshToActor") || Key == TEXT("Grip"))
				{
					auto& Frame = Key == TEXT("Grip") ? Result.Grip : Result.MeshToActor;
					FString Name;
					if (Json.Type != EJson::String || !Json.TryGetString(Name) || !Frame.InitFromString(Name) || !Frame.IsValid()
						|| Frame.GetScale3D().GetMin() <= UE_SMALL_NUMBER || Frame.GetScale3D().GetMax() > 1000.
						|| Frame.GetTranslation().GetAbsMax() > 100000.) { return Bad(Key); }
				}
				else if (Key == TEXT("LockRootMotion"))
				{
					if (Json.Type != EJson::Boolean || !Json.TryGetBool(Result.bLockRootMotion)) { return Bad(Key); }
				}
				else if (Key == TEXT("Resources"))
				{
					const TSharedPtr<FJsonObject>* Assets = nullptr;
					// A full replacement can clear the entire old map and add a disjoint one.
					if (!Json.TryGetObject(Assets) || !Assets || !*Assets ||
						(*Assets)->Values.Num() > FResolvedProfile::MaxResources * (bDelta ? 2 : 1)) { return Bad(Key); }
					for (const auto& Item : (*Assets)->Values)
					{
						const FString Name(*Item.Key);
						FSoftObjectPath Path;
						if (!Item.Value || Name.IsEmpty() || Name.Len() >= NAME_SIZE || !Asset(*Item.Value, Path)) { return Bad(Name); }
						const FName Id(*Name);
						if (Id.IsNone()) { return Bad(Name); }
						if (!Path.IsNull()) { Result.Resources.Add(Id, Path); }
						else if (!Result.Resources.Remove(Id)) { return Bad(Name); }
					}
					if (Result.Resources.Num() > FResolvedProfile::MaxResources) { return Bad(Key); }
				}
				else { return Bad(Key); }
			}
			if (Result.Mesh.IsNull()) { return Bad(TEXT("Mesh")); }
			if (!Result.Weapon.IsNull() && Result.Socket.IsNone()) { return Bad(TEXT("Socket")); }
			if (!bDelta && !Obj.HasField(TEXT("Resources"))) { return Bad(TEXT("Resources")); }
			return true;
		}

		static bool Visit(const FString& File, TFunctionRef<bool(const FString&, FString&)> Read, FResolvedProfile& Result, FString& Error)
		{
			if (Result.Dependencies.Num() >= FResolvedProfile::MaxDepth ||
				Result.Dependencies.ContainsByPredicate([&](const FString& Ancestor) { return Ancestor.Equals(File, ESearchCase::IgnoreCase); }))
			{
				Error = TEXT("预览配置循环继承或超出 16 层  ") + File;
				return false;
			}
			Result.Dependencies.Add(File);
			FString Text;
			if (!Read(File, Text)) { Error = TEXT("无法读取预览配置  ") + File; return false; }
			TSharedPtr<FJsonObject> Obj;
			double Version = 0;
			if (Text.Len() > FResolvedProfile::MaxBytes || FTCHARToUTF8(*Text).Length() > FResolvedProfile::MaxBytes
				|| !CheckKeys(Text, Error) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Obj)
				|| !Obj || !Obj->HasTypedField<EJson::Number>(TEXT("Version")) || !Obj->TryGetNumberField(TEXT("Version"), Version)
				|| (Version != 1 && Version != 2) || (Version == 1 && Obj->HasField(TEXT("Base"))))
			{
				if (Error.IsEmpty()) { Error = TEXT("预览配置版本、大小或结构无效"); }
				Error += TEXT("  ") + File;
				return false;
			}
			if (Version == 2)
			{
				FString Parent;
				if (!Obj->HasTypedField<EJson::String>(TEXT("Base")) || !Obj->TryGetStringField(TEXT("Base"), Parent) || !ValidLeaf(Parent))
				{
					Error = TEXT("Base 应指向同目录的 .preview.json 文件  ") + File;
					return false;
				}
				if (!Visit(FPaths::GetPath(File) / Parent, Read, Result, Error)) { return false; }
			}
			if (!Apply(*Obj, Result, Version == 2, Error)) { Error += TEXT("  ") + File; return false; }
			return true;
		}
	}

	bool ResolveProfile(const FString& File, TFunctionRef<bool(const FString&, FString&)> Read, FResolvedProfile& Out, FString& Error)
	{
		Error.Reset();
		FResolvedProfile Next;
		TArray<FString> Parts;
		File.ParseIntoArray(Parts, TEXT("/"), false);
		if (!FPaths::IsRelative(File) || File.Contains(TEXT("\\")) || File.Contains(TEXT(":"))
			|| Parts.IsEmpty() || !Profiles::ValidLeaf(Parts.Last())
			|| Parts.ContainsByPredicate([](const FString& Part) { return Part.IsEmpty() || Part == TEXT(".") || Part == TEXT(".."); }))
		{
			Error = TEXT("预览配置需要相对路径  ") + File;
			return false;
		}
		if (!Profiles::Visit(File, Read, Next, Error)) { return false; }
		Out = MoveTemp(Next);
		return true;
	}
}
