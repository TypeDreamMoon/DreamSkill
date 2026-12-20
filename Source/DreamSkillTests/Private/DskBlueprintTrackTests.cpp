// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillBlueprintTrack.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillComponent.h"
#include "DreamSkillMinimalBackend.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_VariableSet.h"
#include "Kismet/KismetStringLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tests/AutomationCommon.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/Script.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

namespace UE::DreamSkill::Tests::BlueprintTracks
{
	using FProvider = UDreamSkillBlueprintTrack;
	using FLibrary = UDreamSkillBlueprintTrackLibrary;
	using FRegistry = FDreamSkillTrackRegistry;
	using FContext = FDreamSkillTrackContext;

	// The only writers of these variables are the three compiled event nodes.
	static bool BindEvent(UBlueprint* BP, FName EventName, FName Variable)
	{
		UEdGraph* Graph = FBlueprintEditorUtils::FindEventGraph(BP);
		FEdGraphPinType Type;
		Type.PinCategory = UEdGraphSchema_K2::PC_Struct;
		Type.PinSubCategoryObject = FContext::StaticStruct();
		if (!Graph || !FBlueprintEditorUtils::AddMemberVariable(BP, Variable, Type)) { return false; }

		FGraphNodeCreator<UK2Node_Event> EventCreator(*Graph);
		auto* Event = EventCreator.CreateNode(false);
		Event->EventReference.SetExternalMember(EventName, FProvider::StaticClass());
		Event->bOverrideFunction = true;
		EventCreator.Finalize();
		FGraphNodeCreator<UK2Node_VariableSet> SetCreator(*Graph);
		auto* Set = SetCreator.CreateNode(false);
		Set->VariableReference.SetSelfMember(Variable);
		SetCreator.Finalize();
		auto* Then = Event->FindPin(UEdGraphSchema_K2::PN_Then, EGPD_Output);
		auto* Context = Event->FindPin(TEXT("Context"), EGPD_Output);
		auto* Execute = Set->FindPin(UEdGraphSchema_K2::PN_Execute, EGPD_Input);
		auto* Value = Set->FindPin(Variable, EGPD_Input);
		return Then && Context && Execute && Value && Graph->GetSchema()->TryCreateConnection(Then, Execute)
			&& Graph->GetSchema()->TryCreateConnection(Context, Value);
	}

	// Return the actual seek position. Two different queries rule out a constant preview.
	static bool BindPreview(UBlueprint* BP)
	{
		auto* Graph = FBlueprintEditorUtils::CreateNewGraph(BP, GET_FUNCTION_NAME_CHECKED(FProvider, OnTrackPreview),
			UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
		if (!Graph) { return false; }
		FBlueprintEditorUtils::AddFunctionGraph(BP, Graph, false, FProvider::StaticClass());
		TArray<UK2Node_FunctionEntry*> Entries;
		TArray<UK2Node_FunctionResult*> Results;
		Graph->GetNodesOfClass(Entries);
		Graph->GetNodesOfClass(Results);
		if (Entries.Num() != 1 || Results.Num() != 1) { return false; }
		FGraphNodeCreator<UK2Node_CallFunction> Creator(*Graph);
		auto* Convert = Creator.CreateNode(false);
		Convert->SetFromFunction(UKismetStringLibrary::StaticClass()->FindFunctionByName(
			GET_FUNCTION_NAME_CHECKED(UKismetStringLibrary, Conv_IntToString)));
		Creator.Finalize();
		auto* Time = Entries[0]->FindPin(TEXT("TimeMs"), EGPD_Output);
		auto* Input = Convert->FindPin(TEXT("InInt"), EGPD_Input);
		auto* String = Convert->FindPin(UEdGraphSchema_K2::PN_ReturnValue, EGPD_Output);
		auto* Result = Results[0]->FindPin(UEdGraphSchema_K2::PN_ReturnValue, EGPD_Input);
		return Time && Input && String && Result && Graph->GetSchema()->TryCreateConnection(Time, Input)
			&& Graph->GetSchema()->TryCreateConnection(String, Result);
	}

	static FContext* ReadEvent(FProvider* Provider, FName Name)
	{
		auto* Field = FindFProperty<FStructProperty>(Provider->GetClass(), Name);
		return Field && Field->Struct == FContext::StaticStruct() ? Field->ContainerPtrToValuePtr<FContext>(Provider) : nullptr;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintTrack, "DreamSkill.Track.Blueprint",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FBlueprintTrack::RunTest(const FString& Parameters)
	{
		const FString Name = TEXT("BP_Track_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		auto* Package = CreatePackage(*(TEXT("/Temp/DreamSkillTests/") + Name));
		if (!TestNotNull(TEXT("Transient package"), Package)) { return false; }
		Package->SetFlags(RF_Transient);
		TStrongObjectPtr<UBlueprint> BP(FKismetEditorUtilities::CreateBlueprint(FProvider::StaticClass(), Package,
			FName(*Name), BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()));
		if (!TestNotNull(TEXT("Track Blueprint"), BP.Get())) { return false; }
		BP->SetFlags(RF_Transient);
		FGuid Token;
		ON_SCOPE_EXIT
		{
			if (Token.IsValid()) { FLibrary::UnregisterTrack(Token); }
			BP->ClearFlags(RF_Standalone);
			Package->SetDirtyFlag(false);
		};
		FDreamSkillTrackSchema Schema;
		Schema.Type = TEXT("BlueprintPulse");
		Schema.Label = TEXT("Blueprint Pulse");
		Schema.bPreview = true;
		auto& Field = Schema.Fields.AddDefaulted_GetRef();
		Field.Name = TEXT("Amplitude");
		Field.Type = EDreamSkillTrackFieldType::Number;
		Field.bRequired = true;
		FProvider* Provider = nullptr;
		FString Error;
		Token = FLibrary::RegisterTrack(BP->GeneratedClass.Get(), Schema, Provider, Error);
		if (!TestTrue(TEXT("No event implementation"), !Token.IsValid() && !Provider && Error.Contains(TEXT("OnTrackBegin")))) { return false; }
		if (!TestTrue(TEXT("Begin graph"), BindEvent(BP.Get(), GET_FUNCTION_NAME_CHECKED(FProvider, OnTrackBegin), TEXT("Began")))
			|| !TestTrue(TEXT("Sample graph"), BindEvent(BP.Get(), GET_FUNCTION_NAME_CHECKED(FProvider, OnTrackSample), TEXT("Sampled")))
			|| !TestTrue(TEXT("End graph"), BindEvent(BP.Get(), GET_FUNCTION_NAME_CHECKED(FProvider, OnTrackEnd), TEXT("Ended")))) { return false; }
		constexpr auto Options = EBlueprintCompileOptions::SkipSave | EBlueprintCompileOptions::SkipGarbageCollection;
		FKismetEditorUtilities::CompileBlueprint(BP.Get(), Options);
		Token = FLibrary::RegisterTrack(BP->GeneratedClass.Get(), Schema, Provider, Error);
		if (!TestTrue(TEXT("Preview must be explicitly implemented"), !Token.IsValid() && !Provider && Error.Contains(TEXT("OnTrackPreview")))
			|| !TestTrue(TEXT("Preview function graph"), BindPreview(BP.Get()))) { return false; }
		FKismetEditorUtilities::CompileBlueprint(BP.Get(), Options);
		if (!TestTrue(TEXT("Compiled Blueprint"), BP->Status == BS_UpToDate && BP->GeneratedClass)) { return false; }
		Token = FLibrary::RegisterTrack(BP->GeneratedClass.Get(), Schema, Provider, Error);
		if (!TestTrue(TEXT("Registered Blueprint: ") + Error, Token.IsValid() && Provider)) { return false; }
		TWeakObjectPtr<FProvider> Weak(Provider);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		if (!TestTrue(TEXT("Only the registry pins the provider"), Weak.IsValid() && Weak->GetOuter() == GetTransientPackage())) { return false; }
		auto* Began = ReadEvent(Provider, TEXT("Began"));
		auto* Sampled = ReadEvent(Provider, TEXT("Sampled"));
		auto* Ended = ReadEvent(Provider, TEXT("Ended"));
		if (!TestTrue(TEXT("Three event results"), Began && Sampled && Ended)) { return false; }

		FDreamSkillTrackSchema Published;
		if (!TestTrue(TEXT("Discovered as Blueprint"), FRegistry::Find(Schema.Type, Schema.Version, Published)
			&& Published.bBlueprint && !Schema.bBlueprint)) { return false; }
		FDreamSkillTrack Track;
		Track.Id = TEXT("Pulse");
		Track.Type = Schema.Type;
		Track.EndMs = 200;
		FName BadField;
		const TMap<FName, FString> Args{{Field.Name, TEXT("2.5")}};
		if (!Published.Compile(Track, Args, Error, BadField)) { AddError(Error); return false; }
		FString Preview;
		TestTrue(TEXT("Scrub backwards through Blueprint"), FRegistry::Preview(Track, 150, Preview) && Preview == TEXT("150")
			&& FRegistry::Preview(Track, 25, Preview) && Preview == TEXT("25"));
		TestTrue(TEXT("No runtime event during preview"), !Began->ExecutionId.IsValid() && !Sampled->ExecutionId.IsValid() && !Ended->ExecutionId.IsValid());

		FTestWorldWrapper World;
		if (!TestTrue(TEXT("Game world"), World.CreateTestWorld(EWorldType::Game))) { return false; }
		auto* Owner = World.GetTestWorld()->SpawnActor<AActor>();
		if (!TestNotNull(TEXT("Track owner"), Owner)) { return false; }
		auto* Host = NewObject<UDreamSkillComponent>(Owner);
		Host->RegisterComponent();
		Host->bAutoAdvance = false;
		ON_SCOPE_EXIT { Host->Unequip(); };
		auto* Set = NewObject<UDreamSkillSet>();
		Set->SetId = TEXT("BlueprintTracks");
		auto* Asset = NewObject<UDreamSkillAsset>(Set);
		Set->Skills.Add(TEXT("Use"), Asset);
		Asset->Definition.SkillId = TEXT("PulseSkill");
		Asset->Definition.Entry = TEXT("Show");
		auto& Action = Asset->Definition.Actions.AddDefaulted_GetRef();
		Action.Id = Asset->Definition.Entry;
		Action.DurationMs = 300;
		Action.Tracks.Add(Track);
		if (!Host->Equip(Set, NewObject<UDreamSkillMinimalBackend>(Host), Error)) { AddError(Error); return false; }
		FEditorScriptExecutionGuard Guard;
		if (!TestTrue(TEXT("Start track"), Host->Request(TEXT("Use")).Committed())) { return false; }
		const auto Handle = Host->Current();
		TestTrue(TEXT("Begin receives the owner and action identity"), Began->Owner == Owner && Began->Slot == TEXT("Use")
			&& Began->Action == Action.Id && Began->ExecutionId == Handle.ExecutionId && Began->Generation == int32(Handle.Generation)
			&& Began->Track.Id == Track.Id && Began->TimeMs == 0);
		TestTrue(TEXT("Sample dispatched"), Host->AdvanceTo(Handle, 75) && Sampled->TimeMs == 75
			&& Sampled->ExecutionId == Handle.ExecutionId && !Ended->ExecutionId.IsValid());
		FDreamSkillTrackValue Value;
		TestTrue(TEXT("Parameter survives graph dispatch"), FLibrary::ReadTrackParameter(Sampled->Track, Field.Name, Value)
			&& Value.Type == Field.Type && Value.Number == 2.5);
		TestTrue(TEXT("Missing parameter clears the output"), !FLibrary::ReadTrackParameter(Sampled->Track, TEXT("Missing"), Value)
			&& Value.Number == 0.);
		TestTrue(TEXT("End on the interval boundary"), Host->AdvanceTo(Handle, Track.EndMs)
			&& Ended->ExecutionId == Handle.ExecutionId && Ended->TimeMs == Track.EndMs && !Ended->bCancelled);
		if (!TestTrue(TEXT("Restart action"), Host->Stop(Handle, false) && Host->Request(TEXT("Use")).Committed())) { return false; }
		const auto Next = Host->Current();
		TestTrue(TEXT("Cancellation delivered to the new execution"), Next.ExecutionId != Handle.ExecutionId
			&& Began->ExecutionId == Next.ExecutionId && Host->Stop(Next, true)
			&& Ended->ExecutionId == Next.ExecutionId && Ended->bCancelled);
		if (!TestTrue(TEXT("Unregister"), FLibrary::UnregisterTrack(Token))) { return false; }
		TestFalse(TEXT("Cannot remove twice"), FLibrary::UnregisterTrack(Token));
		Token.Invalidate();
		TestFalse(TEXT("Provider no longer discoverable"), FRegistry::Find(Schema.Type, Schema.Version, Published));
		TestFalse(TEXT("No preview after unload"), FRegistry::Preview(Track, 50, Preview));
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		TestFalse(TEXT("Unregister releases the provider"), Weak.IsValid());
		return !HasAnyErrors();
	}
}
#endif
