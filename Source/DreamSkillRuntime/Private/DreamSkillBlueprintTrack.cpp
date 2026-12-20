// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillBlueprintTrack.h"
#include "UObject/Package.h"
#include "UObject/Script.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

FGuid UDreamSkillBlueprintTrackLibrary::RegisterTrack(TSubclassOf<UDreamSkillBlueprintTrack> ProviderClass,
	const FDreamSkillTrackSchema& Schema, UDreamSkillBlueprintTrack*& Provider, FString& Error)
{
	Provider = nullptr;
	using FProvider = UDreamSkillBlueprintTrack;
	if (!IsInGameThread() || !IsValid(ProviderClass.Get())
		|| ProviderClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)
		|| !ProviderClass->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(FProvider, OnTrackBegin)))
	{
		Error = TEXT("Expected a concrete Blueprint track implementing OnTrackBegin on the game thread.");
		return {};
	}
	if (Schema.bPreview && !ProviderClass->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(FProvider, OnTrackPreview)))
	{
		Error = TEXT("A preview-enabled Blueprint track must implement OnTrackPreview.");
		return {};
	}

	const TStrongObjectPtr<FProvider> Runtime(NewObject<FProvider>(GetTransientPackage(), ProviderClass.Get(), NAME_None, RF_Transient));
	FDreamSkillTrackCallbacks Callbacks;
	Callbacks.IsAvailable = [Runtime]()
	{
		return IsValid(Runtime.Get()) && !Runtime->GetClass()->HasAnyClassFlags(CLASS_NewerVersionExists);
	};
	Callbacks.OnBegin = [Runtime](const FDreamSkillTrackContext& Context) { Runtime->OnTrackBegin(Context); };
	if (ProviderClass->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(FProvider, OnTrackSample)))
	{
		Callbacks.OnSample = [Runtime](const FDreamSkillTrackContext& Context) { Runtime->OnTrackSample(Context); };
	}
	if (ProviderClass->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(FProvider, OnTrackEnd)))
	{
		Callbacks.OnEnd = [Runtime](const FDreamSkillTrackContext& Context) { Runtime->OnTrackEnd(Context); };
	}
	if (Schema.bPreview)
	{
		const TStrongObjectPtr<FProvider> Preview(NewObject<FProvider>(GetTransientPackage(), ProviderClass.Get(), NAME_None, RF_Transient));
		Callbacks.OnPreview = [Preview](const FDreamSkillTrack& Track, int32 TimeMs)
		{
			FEditorScriptExecutionGuard Guard;
			return Preview->OnTrackPreview(Track, TimeMs);
		};
	}
	FDreamSkillTrackSchema Published = Schema;
	Published.bBlueprint = true;
	const FGuid Token = FDreamSkillTrackRegistry::Register(Published, MoveTemp(Callbacks), Error);
	if (Token.IsValid()) { Provider = Runtime.Get(); }
	return Token;
}

bool UDreamSkillBlueprintTrackLibrary::UnregisterTrack(FGuid Token)
{
	return FDreamSkillTrackRegistry::Unregister(Token);
}

bool UDreamSkillBlueprintTrackLibrary::ReadTrackParameter(const FDreamSkillTrack& Track, FName Name, FDreamSkillTrackValue& Value)
{
	const auto* Found = Track.Params.Find(Name);
	Value = Found ? *Found : FDreamSkillTrackValue{};
	return Found != nullptr;
}
