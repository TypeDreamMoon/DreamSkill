// Copyright DreamMoon. All Rights Reserved.

#include "DskRouteCases.h"
#include "DskPublish.h"
#include "DreamSkillSimulation.h"
#include "Serialization/JsonReader.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Compiler::RouteCases
{
	struct FExpectation
	{
		FString State, Edge;
		Lang::FSpan Site;
	};

	struct FScenario
	{
		FString Name;
		Lang::FSpan Site;
		TArray<FDreamSkillSimStep> Steps;
		TArray<FExpectation> Checks;
	};

	// Parse directly from tokens so repeated keys, source positions and strict value
	// types survive validation. Never hand an unchecked name or time to the runtime.
	struct FReader
	{
		TSharedPtr<TJsonReader<>> Json;
		EJsonNotation Token = EJsonNotation::Error;
		int32 TotalSteps = 0;
		TArray<FString> SetIds;
		TArray<FScenario> Cases;
		const FString& File;
		TArray<FIssue>& Issues;

		FReader(const FString& InFile, TArray<FIssue>& InIssues) : File(InFile), Issues(InIssues) {}

		Lang::FSpan Location() const
		{
			return Json ? Lang::FSpan{0, 0, FMath::Max(1, int32(Json->GetLineNumber())), FMath::Max(1, int32(Json->GetCharacterNumber()))}
				: Lang::FSpan{};
		}

		bool Fail(FString Reason)
		{
			Issues.Add(FIssue{File, {TEXT("DSK8301"), MoveTemp(Reason), Location()}});
			return false;
		}

		bool Next()
		{
			if (!Json->ReadNext(Token) || Token == EJsonNotation::Error)
			{
				return Fail(TEXT("Malformed route case JSON. ") + Json->GetErrorMessage());
			}
			return true;
		}

		bool Field(TSet<FString>& Seen)
		{
			const auto& Key = Json->GetIdentifier();
			if (Key.IsEmpty() || Seen.Contains(Key)) { return Fail(TEXT("Missing or duplicate key: ") + Key); }
			Seen.Add(Key);
			return true;
		}

		bool Id(FString& Out, bool bQualified, bool bAllowNone = false)
		{
			if (Token != EJsonNotation::String) { return Fail(TEXT("Expected a string identifier.")); }
			Out = Json->GetValueAsString();
			if (Out.IsEmpty() || Out.Len() >= NAME_SIZE || (Out == TEXT("None") && !(bAllowNone && Out.Equals(TEXT("None")))))
			{
				return Fail(TEXT("Expected a nonempty, nonreserved identifier."));
			}
			TArray<Lang::FToken> Parts;
			TArray<Lang::FDiagnostic> Errors;
			if (!Lang::Tokenize(Out, Parts, Errors) || Parts.Num() % 2 || (!bQualified && Parts.Num() != 2))
			{
				return Fail(TEXT("Invalid identifier: ") + Out);
			}
			for (int32 I = 0; I < Parts.Num() - 1; ++I)
			{
				if (I % 2 ? !Parts[I].Is(Lang::ETokenKind::Symbol) || Parts[I].Text != TEXT(".")
					: !Parts[I].Is(Lang::ETokenKind::Identifier))
				{
					return Fail(TEXT("Invalid identifier: ") + Out);
				}
			}
			return true;
		}

		bool Inputs(const FString& Key, FDreamSkillSimStep& Step)
		{
			if (Token != EJsonNotation::ArrayStart) { return Fail(Key + TEXT(" must be an array.")); }
			TSet<FName> Seen;
			while (Next())
			{
				if (Token == EJsonNotation::ArrayEnd) { return true; }
				FString Text;
				if (!Id(Text, !Key.Equals(TEXT("Grants")))) { return false; }
				const FName Value(*Text);
				if (Seen.Num() >= 32 || Seen.Contains(Value))
				{
					return Fail(Key + TEXT(" allows at most 32 distinct entries. Check ") + Text);
				}
				Seen.Add(Value);
				if (Key.Equals(TEXT("Commands"))) { Step.Commands.Add(Value); }
				else if (Key.Equals(TEXT("Tags"))) { Step.Context.Tags.Add(Value); }
				else { Step.Grants.Add(Value); }
			}
			return false;
		}

		bool Round(FScenario& Scenario)
		{
			if (++TotalSteps > 4096 || Scenario.Steps.Num() >= 512)
			{
				return Fail(TEXT("Limit of 512 rounds per case or 4096 per file exceeded."));
			}
			if (Token != EJsonNotation::ObjectStart) { return Fail(TEXT("Expected a round object.")); }
			const int64 Previous = Scenario.Steps.IsEmpty() ? 0 : Scenario.Steps.Last().Now;
			auto& Step = Scenario.Steps.AddDefaulted_GetRef();
			auto& Expected = Scenario.Checks.AddDefaulted_GetRef();
			Expected.Site = Location();
			TSet<FString> Seen;
			while (Next())
			{
				if (Token == EJsonNotation::ObjectEnd)
				{
					if (Expected.State.IsEmpty() || !Seen.Contains(TEXT("Ms"))) { return Fail(TEXT("Each step needs Ms and State.")); }
					return true;
				}
				if (!Field(Seen)) { return false; }
				const FString Key = Json->GetIdentifier();
				if (Key.Equals(TEXT("Ms")))
				{
					if (Token != EJsonNotation::Number) { return Fail(TEXT("Ms must be a number.")); }
					const double Time = Json->GetValueAsNumber();
					if (!FMath::IsFinite(Time) || Time < Previous || Time > MAX_int32 || FMath::FloorToDouble(Time) != Time)
					{
						return Fail(TEXT("Ms must be monotonic whole milliseconds in [0,2147483647]."));
					}
					Step.Now = int64(Time);
				}
				else if (Key.Equals(TEXT("State"))) { if (!Id(Expected.State, true)) { return false; } }
				else if (Key.Equals(TEXT("Edge"))) { if (!Id(Expected.Edge, true, true)) { return false; } }
				else if (Key.Equals(TEXT("Commands")) || Key.Equals(TEXT("Tags")) || Key.Equals(TEXT("Grants")))
				{
					if (!Inputs(Key, Step)) { return false; }
				}
				else { return Fail(TEXT("Unknown step field: ") + Key); }
			}
			return false;
		}

		bool Steps(FScenario& Scenario)
		{
			if (Token != EJsonNotation::ArrayStart) { return Fail(TEXT("Expected a Steps array.")); }
			while (Next())
			{
				if (Token == EJsonNotation::ArrayEnd) { return true; }
				if (!Round(Scenario)) { return false; }
			}
			return false;
		}

		bool Case(FScenario& Scenario)
		{
			if (Token != EJsonNotation::ObjectStart) { return Fail(TEXT("Expected a case object.")); }
			Scenario.Site = Location();
			TSet<FString> Seen;
			while (Next())
			{
				if (Token == EJsonNotation::ObjectEnd)
				{
					if (Scenario.Name.IsEmpty() || Scenario.Steps.IsEmpty()) { return Fail(TEXT("Case needs Name and at least one step.")); }
					return true;
				}
				if (!Field(Seen)) { return false; }
				const auto& Key = Json->GetIdentifier();
				if (Key.Equals(TEXT("Name")))
				{
					if (Token != EJsonNotation::String) { return Fail(TEXT("Case Name must be a string.")); }
					Scenario.Name = Json->GetValueAsString();
					if (Scenario.Name.Len() > 128 || Scenario.Name.TrimStartAndEnd().IsEmpty() || Scenario.Name.Contains(TEXT("\n")) ||
						Scenario.Name.Contains(TEXT("\r"))) { return Fail(TEXT("Case Name must be one line with 1 to 128 characters.")); }
				}
				else if (Key.Equals(TEXT("Steps"))) { if (!Steps(Scenario)) { return false; } }
				else { return Fail(TEXT("Unknown case field: ") + Key); }
			}
			return false;
		}

		bool Array(bool bSets)
		{
			if (Token != EJsonNotation::ArrayStart) { return Fail(TEXT("Expected a Sets or Cases array.")); }
			TSet<FString> Names;
			while (Next())
			{
				if (Token == EJsonNotation::ArrayEnd) { return true; }
				FString Name;
				if (bSets)
				{
					if (SetIds.Num() >= 64) { return Fail(TEXT("At most 64 set IDs per suite.")); }
					if (!Id(Name, false)) { return false; }
					SetIds.Add(Name);
				}
				else
				{
					if (Cases.Num() >= 128) { return Fail(TEXT("At most 128 cases per suite.")); }
					if (!Case(Cases.AddDefaulted_GetRef())) { return false; }
					Name = Cases.Last().Name;
				}
				if (Names.Contains(Name)) { return Fail(TEXT("Repeated set ID or case name: ") + Name); }
				Names.Add(Name);
			}
			return false;
		}

		bool Parse(const FString& Source)
		{
			if (Source.IsEmpty() || Source.Len() > 1024 * 1024) { return Fail(TEXT("Expected a route case document of at most 1 Mi characters.")); }
			Json = TJsonReaderFactory<>::Create(Source[0] == 0xfeff ? Source.Mid(1) : Source);
			if (!Next()) { return false; }
			if (Token != EJsonNotation::ObjectStart) { return Fail(TEXT("Expected a route case document.")); }
			TSet<FString> Seen;
			while (Next())
			{
				if (Token == EJsonNotation::ObjectEnd)
				{
					if (Json->ReadNext(Token)) { return Fail(TEXT("Unexpected trailing data.")); }
					if (!Seen.Contains(TEXT("Version")) || SetIds.IsEmpty() || Cases.IsEmpty())
					{
						return Fail(TEXT("Expected Version 1, nonempty Sets and nonempty Cases."));
					}
					if (TotalSteps * SetIds.Num() > 65536) { return Fail(TEXT("Set count times total rounds exceeds 65536.")); }
					return true;
				}
				if (!Field(Seen)) { return false; }
				const auto& Key = Json->GetIdentifier();
				if (Key.Equals(TEXT("Version")))
				{
					if (Token != EJsonNotation::Number || Json->GetValueAsNumber() != 1) { return Fail(TEXT("Expected numeric Version 1.")); }
				}
				else if (Key.Equals(TEXT("Sets")) || Key.Equals(TEXT("Cases")))
				{
					if (!Array(Key.Equals(TEXT("Sets")))) { return false; }
				}
				else { return Fail(TEXT("Unknown route case field: ") + Key); }
			}
			return false;
		}
	};

	static bool Check(const FScenario& Scenario, const UDreamSkillSet& Set, const TSet<FName>& Commands,
		const FString& File, TArray<FIssue>& Issues)
	{
		const FString Prefix = Set.SetId.ToString() + TEXT(" / ") + Scenario.Name + TEXT(": ");
		for (int32 I = 0; I < Scenario.Steps.Num(); ++I)
		{
			const auto& Step = Scenario.Steps[I];
			for (FName Command : Step.Commands)
			{
				if (!Commands.Contains(Command))
				{
					Issues.Add(FIssue{File, {TEXT("DSK8303"), Prefix + FString::Printf(TEXT("%lld ms unknown command %s"),
						Step.Now, *Command.ToString()), Scenario.Checks[I].Site}});
					return false;
				}
			}
		}
		TArray<FDreamSkillSimFrame> Frames;
		FString Error;
		if (!FDreamSkillSimulation::Replay(Set, Scenario.Steps, Frames, Error))
		{
			Issues.Add(FIssue{File, {TEXT("DSK8304"), Prefix + Error, Scenario.Site}});
			return false;
		}
		for (int32 I = 0; I < Frames.Num(); ++I)
		{
			const auto& Expected = Scenario.Checks[I];
			const auto& Frame = Frames[I];
			const FString State = Frame.State.ToString(), Edge = Frame.Edge.ToString();
			if (State.Equals(Expected.State) && (Expected.Edge.IsEmpty() || Edge.Equals(Expected.Edge))) { continue; }
			Issues.Add(FIssue{ File, {TEXT("DSK8305"), Prefix + FString::Printf(
				TEXT("%lld ms expected state %s, edge %s. Actual state %s, edge %s, reason %s."), Frame.Now, *Expected.State,
				Expected.Edge.IsEmpty() ? TEXT("<any>") : *Expected.Edge, *State, *Edge, *Frame.Reason.ToString()), Expected.Site} });
			return false;
		}
		return true;
	}
}

namespace UE::DreamSkill::Compiler
{
	bool ReadRouteCaseSets(const FString& File, const FString& Source, TArray<FString>& Sets, TArray<FIssue>& Issues)
	{
		Sets.Reset();
		RouteCases::FReader Reader(File, Issues);
		if (!Reader.Parse(Source)) { return false; }
		Sets = MoveTemp(Reader.SetIds);
		return true;
	}

	bool VerifyRouteCases(const FCompiledSet& Set, const FString& File, const FString& Source,
		TArray<FIssue>& Issues, int32& Passed)
	{
		Passed = 0;
		RouteCases::FReader Reader(File, Issues);
		if (!Reader.Parse(Source)) { return false; }
		if (!Reader.SetIds.ContainsByPredicate([&](const FString& Id) { return Id.Equals(Set.SetId.ToString()); }))
		{
			Issues.Add(FIssue{ File, {TEXT("DSK8302"), TEXT("This suite does not target ") + Set.SetId.ToString(), {}} });
			return false;
		}
		UDreamSkillSet* Preview = nullptr;
		TArray<FIssue> Failures;
		// A unique folder avoids loading or inspecting a generated package with the same ID.
		const FString Folder = TEXT("/Game/DreamSkillRouteCases/Preview_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		if (!PublishSet(Set, Folder, false, Preview, Failures))
		{
			for (const auto& Failure : Failures)
			{
				Issues.Add(FIssue{File, {TEXT("DSK8302"), Set.SetId.ToString() + TEXT(": ") + Failure.Diagnostic.Message, {}}});
			}
			if (Failures.IsEmpty()) { Issues.Add(FIssue{File, {TEXT("DSK8302"), TEXT("Cannot preview ") + Set.SetId.ToString(), {}}}); }
			return false;
		}
		TStrongObjectPtr<UDreamSkillSet> Keep(Preview);
		TSet<FName> Commands;
		for (const auto& Binding : Set.Inputs)
		{
			Commands.Add(Binding.Key);
			Commands.Add(Binding.Value);
			const FString Released = Binding.Value.ToString() + TEXT(".Released");
			if (Released.Len() >= NAME_SIZE) { continue; }
			Commands.Add(FName(*Released));
			const FString Alias = Binding.Key.ToString() + TEXT(".Released");
			if (Alias.Len() < NAME_SIZE) { Commands.Add(FName(*Alias)); }
		}
		for (const auto& Route : Set.Routes)
		{
			if (Route.Edge.Trigger != TEXT("Completed")) { Commands.Add(Route.Edge.Trigger); }
		}
		for (const auto& Scenario : Reader.Cases)
		{
			if (RouteCases::Check(Scenario, *Preview, Commands, File, Issues)) { ++Passed; }
		}
		return Passed == Reader.Cases.Num();
	}
}
