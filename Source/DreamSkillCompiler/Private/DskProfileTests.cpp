// Copyright DreamMoon. All Rights Reserved.

#include "DskProfile.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace UE::DreamSkill::Compiler::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProfileInheritance, "DreamSkill.Compiler.Profiles.Inheritance",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FProfileInheritance::RunTest(const FString&)
	{
		const FString Leaf = TEXT("Units/Cold.preview.json");
		const FString Actor = TEXT("Units/Unit.preview.json");
		const FString Kit = TEXT("Units/Rifle.preview.json");
		const FString Base = TEXT(R"({"Version":1,"Mesh":"/Game/Hero.Hero","LockRootMotion":true,"Resources":{"Shot":"/Game/S.S","Idle":"/Game/I.I"}})");
		TMap<FString, FString> Docs;
		Docs.Add(Actor, Base);
		Docs.Add(Kit, TEXT(R"({"Version":2,"Base":"Unit.preview.json","Weapon":"/Game/Rifle.Rifle","Socket":"Left","Resources":{"Shot":"/Game/R.R"}})"));
		Docs.Add(Leaf, TEXT(R"({"Version":2,"Base":"Rifle.preview.json","Socket":"Right","Resources":{"Idle":null,"Ice":"/Game/Z.Z"}})"));
		auto Read = [&Docs](const FString& Key, FString& Text)
		{
			if (const auto* Source = Docs.Find(Key)) { Text = *Source; return true; }
			return false;
		};
		FResolvedProfile Profile;
		FString Error;
		if (!ResolveProfile(Leaf, Read, Profile, Error)) { AddError(Error); return false; }
		TestTrue(TEXT("Leaf overrides preserve unrelated values and depth order"),
			Profile.Dependencies == TArray<FString>{Leaf, Kit, Actor} && Profile.Mesh.ToString() == TEXT("/Game/Hero.Hero") &&
			Profile.bLockRootMotion && Profile.Weapon.ToString() == TEXT("/Game/Rifle.Rifle") && Profile.Socket == TEXT("Right") &&
			Profile.Resources.Num() == 2 && !Profile.Resources.Contains(TEXT("Idle")) &&
			Profile.Resources.FindRef(TEXT("Shot")).ToString() == TEXT("/Game/R.R") &&
			Profile.Resources.FindRef(TEXT("Ice")).ToString() == TEXT("/Game/Z.Z"));
		auto Reject = [&](const TCHAR* Bad)
		{
			Docs.Add(Leaf, Bad);
			TestTrue(Bad, !ResolveProfile(Leaf, Read, Profile, Error) && !Error.IsEmpty() && Profile.Socket == TEXT("Right"));
		};
		Reject(TEXT(R"({"Version":2,"Base":"Cold.preview.json"})"));
		Reject(TEXT(R"({"Version":2,"Base":"../Unit.preview.json"})"));
		Reject(TEXT(R"({"Version":2,"Base":"Child/Unit.preview.json"})"));
		Reject(TEXT(R"({"Version":2,"Base":"Unit.preview.json","Base":"Rifle.preview.json"})"));
		Reject(TEXT(R"({"Version":2,"Base":"Unit.preview.json","Resources":{"Shot":"/Game/S.S","SHOT":"/Game/R.R"}})"));
		Reject(TEXT(R"({"Version":2,"Base":"Unit.preview.json","Resources":{"Missing":null}})"));
		Reject(TEXT(R"({"Version":2,"Base":"Unit.preview.json","LockRootMotion":"true"})"));
		Reject(TEXT(R"({"Version":2,"Base":"Unit.preview.json","Wepon":"/Game/S.S"})"));
		Reject(TEXT(R"({"Version":2,"Base":"Unit.preview.json","Mesh":null})"));
		Reject(TEXT(R"({"Version":2,"Base":"Unit.preview.json","Grip":"0,0,0|0,0,0|-1,1,1"})"));
		Reject(TEXT(R"({"Version":2,"Base":"Unit.preview.json","Resources":{"Shot":"/Script/Engine.Actor"}})"));
		Reject(TEXT(R"({"Version":2,"Base":"Missing.preview.json"})"));
		Reject(TEXT(R"({"Version":2,"Base":"Rifle.preview.json","Socket":"None"})"));

		Docs.Add(TEXT("0.preview.json"), Base);
		for (int32 I = 1; I <= FResolvedProfile::MaxDepth; ++I)
		{
			const FString File = FString::FromInt(I) + TEXT(".preview.json");
			Docs.Add(File, FString::Printf(TEXT(R"({"Version":2,"Base":"%d.preview.json"})"), I - 1));
			TestEqual(TEXT("Depth limit includes leaf and standalone root"),
				ResolveProfile(File, Read, Profile, Error), I < FResolvedProfile::MaxDepth);
		}
		return !HasAnyErrors();
	}
}
#endif
