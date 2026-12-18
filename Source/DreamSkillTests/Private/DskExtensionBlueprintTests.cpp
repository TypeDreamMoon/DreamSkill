// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillExtension.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_GetArrayItem.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/Script.h"

namespace UE::DreamSkill::Tests::Extensions
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskExtensionBlueprint, "DreamSkill.Extension.Blueprint",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDskExtensionBlueprint::RunTest(const FString& Parameters)
	{
		const FString Name = TEXT("BP_SkillProvider_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UPackage* Package = CreatePackage(*(TEXT("/Temp/DreamSkillTests/") + Name));
		if (!TestNotNull(TEXT("Temporary package"), Package)) { return false; }
		Package->SetFlags(RF_Transient);
		UClass* Base = UDreamSkillNumberProvider::StaticClass();
		UBlueprint* BP = FKismetEditorUtilities::CreateBlueprint(Base, Package, FName(*Name), BPTYPE_Normal,
			UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
		if (!TestNotNull(TEXT("Provider Blueprint"), BP)) { return false; }
		BP->SetFlags(RF_Transient);
		ON_SCOPE_EXIT
		{
			BP->ClearFlags(RF_Standalone);
			Package->SetDirtyFlag(false);
		};

		// Implement the declared event as Value = Arguments[1], success = true.
		const FName Event = GET_FUNCTION_NAME_CHECKED(UDreamSkillNumberProvider, EvaluateNumbers);
		UEdGraph* Graph = FBlueprintEditorUtils::CreateNewGraph(BP, Event, UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
		if (!TestNotNull(TEXT("Override graph"), Graph)) { return false; }
		FBlueprintEditorUtils::AddFunctionGraph(BP, Graph, false, Base);
		TArray<UK2Node_FunctionEntry*> Entries;
		TArray<UK2Node_FunctionResult*> Results;
		Graph->GetNodesOfClass(Entries);
		Graph->GetNodesOfClass(Results);
		if (!TestTrue(TEXT("Override terminators"), Entries.Num() == 1 && Results.Num() == 1)) { return false; }
		UEdGraphPin* Arguments = Entries[0]->FindPin(TEXT("Arguments"), EGPD_Output);
		UEdGraphPin* Value = Results[0]->FindPin(TEXT("Value"), EGPD_Input);
		UEdGraphPin* Success = Results[0]->FindPin(UEdGraphSchema_K2::PN_ReturnValue, EGPD_Input);
		if (!TestTrue(TEXT("Typed Blueprint signature"), Arguments && Value && Success)) { return false; }
		FGraphNodeCreator<UK2Node_GetArrayItem> Creator(*Graph);
		UK2Node_GetArrayItem* Get = Creator.CreateNode(false);
		Creator.Finalize();
		const UEdGraphSchema* Schema = Graph->GetSchema();
		if (!TestTrue(TEXT("Connect argument array"), Schema->TryCreateConnection(Arguments, Get->GetTargetArrayPin()))
			|| !TestTrue(TEXT("Return selected argument"), Schema->TryCreateConnection(Get->GetResultPin(), Value))) { return false; }
		Schema->TrySetDefaultValue(*Get->GetIndexPin(), TEXT("1"));
		Schema->TrySetDefaultValue(*Success, TEXT("true"));
		FKismetEditorUtilities::CompileBlueprint(BP, EBlueprintCompileOptions::SkipSave | EBlueprintCompileOptions::SkipGarbageCollection);
		if (!TestTrue(TEXT("Compiled provider class"), BP->Status == BS_UpToDate && BP->GeneratedClass
			&& !BP->GeneratedClass->HasAnyClassFlags(CLASS_Abstract))) { return false; }

		auto* Provider = NewObject<UDreamSkillNumberProvider>(GetTransientPackage(), BP->GeneratedClass);
		FDreamSkillExtensionRegistry Registry;
		const FDreamSkillExtensionSpec Spec{TEXT("Combat.Second"), 1,
			{EDreamSkillUnit::Scalar, EDreamSkillUnit::Time}, EDreamSkillUnit::Time};
		FString Error;
		const FGuid Token = Registry.RegisterBlueprint(Spec, Provider, Error);
		if (!TestTrue(TEXT("Register Blueprint provider: ") + Error, Token.IsValid())) { return false; }
		FDreamSkillExpressionContext Context;
		Context.Call = Registry.Bind(EDreamSkillExtensionDomain::Runtime);
		FDreamSkillValue Out;
		FEditorScriptExecutionGuard Script;
		TestTrue(TEXT("Blueprint receives canonical seconds"),
			FDreamSkillExpression::Evaluate(TEXT("Combat.Second(8, 250ms)"), Context, Out, Error)
			&& Out.Number == 0.25 && Out.Unit == EDreamSkillUnit::Time);
		TestTrue(TEXT("The same graph responds to a new value"),
			FDreamSkillExpression::Evaluate(TEXT("Combat.Second(8, 2s) + 1s"), Context, Out, Error)
			&& Out.Number == 3.0 && Out.Unit == EDreamSkillUnit::Time);
		Provider->MarkAsGarbage();
		TestFalse(TEXT("Expired provider"), FDreamSkillExpression::Evaluate(TEXT("Combat.Second(8, 2s)"), Context, Out, Error));
		TestTrue(TEXT("Explicit expiration and last good value"), Error.Contains(TEXT("expired")) && Out.Number == 3.0);
		TestTrue(TEXT("Can still revoke an expired binding"), Registry.Unregister(Token));
		return !HasAnyErrors();
	}
}
#endif
