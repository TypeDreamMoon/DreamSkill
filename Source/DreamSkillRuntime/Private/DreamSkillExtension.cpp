// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillExtension.h"
#include "Internationalization/TextChar.h"

namespace UE::DreamSkill::Extensions
{
	using EDomain = EDreamSkillExtensionDomain;
	using EUnit = EDreamSkillUnit;

	static bool ValidSpec(const FDreamSkillExtensionSpec& Spec)
	{
		constexpr auto All = EDomain::Runtime | EDomain::Simulation | EDomain::Prediction;
		if (Spec.Name.IsNone() || Spec.Version <= 0 || !EnumHasAnyFlags(Spec.Domains, All)
			|| EnumHasAnyFlags(Spec.Domains, ~All) || Spec.Output > EUnit::Name
			|| Spec.Inputs.ContainsByPredicate([](EUnit Unit) { return Unit > EUnit::Name; }))
		{
			return false;
		}
		// Expressions resolve these names before dispatching project functions.
		static const FName Builtins[] = {TEXT("true"), TEXT("false"), TEXT("Clamp"), TEXT("Min"),
			TEXT("Max"), TEXT("Table"), TEXT("Curve")};
		for (FName Builtin : Builtins) { if (Spec.Name == Builtin) { return false; } }
		const FString Name = Spec.Name.ToString();
		bool bFirst = true;
		for (int32 I = 0; I < Name.Len(); )
		{
			int32 Width = 1;
			const UTF32CHAR Ch = FTextChar::GetCodepoint(*Name + I, &Width);
			I += Width;
			if (!bFirst && Ch == TEXT('.')) { bFirst = true; continue; }
			if (Ch != TEXT('_') && !(Ch >= 0x3400 && Ch <= 0x4DBF) && !(Ch >= 0x4E00 && Ch <= 0x9FFF)
				&& !FTextChar::IsAlpha(Ch) && (bFirst || !FTextChar::IsDigit(Ch))) { return false; }
			bFirst = false;
		}
		return !bFirst;
	}

	static bool Matches(const FDreamSkillValue& Value, EUnit Unit)
	{
		if (Value.Unit != Unit || !FMath::IsFinite(Value.Number)) { return false; }
		if (Unit == EUnit::Name) { return !Value.Name.IsNone(); }
		return Unit != EUnit::Bool || Value.Number == 0.0 || Value.Number == 1.0;
	}
}

struct FDreamSkillExtensionRegistry::FEntry
{
	FGuid Token = FGuid::NewGuid();
	FDreamSkillExtensionSpec Spec;
	FFunction Function;
};

FGuid FDreamSkillExtensionRegistry::Register(const FDreamSkillExtensionSpec& Spec, FFunction Function, FString& Error)
{
	using namespace UE::DreamSkill::Extensions;
	if (!IsInGameThread() || !Function || !ValidSpec(Spec))
	{
		Error = TEXT("Expected a valid skill extension signature and game-thread function.");
		return {};
	}
	const TPair<FName, int32> Key(Spec.Name, Spec.Version);
	if (Entries.Contains(Key))
	{
		Error = FString::Printf(TEXT("Duplicate skill extension %s@%d."), *Spec.Name.ToString(), Spec.Version);
		return {};
	}
	auto Entry = MakeShared<FEntry>();
	Entry->Spec = Spec;
	Entry->Function = MoveTemp(Function);
	Entries.Add(Key, Entry);
	Error.Reset();
	return Entry->Token;
}

FGuid FDreamSkillExtensionRegistry::RegisterBlueprint(const FDreamSkillExtensionSpec& Spec,
	UDreamSkillNumberProvider* Provider, FString& Error)
{
	if (!IsInGameThread() || !IsValid(Provider) || Provider->IsTemplate()
		|| !Provider->GetClass()->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(UDreamSkillNumberProvider, EvaluateNumbers)))
	{
		Error = TEXT("Expected a live Blueprint instance implementing EvaluateNumbers.");
		return {};
	}
	return Register(Spec, [Weak = TWeakObjectPtr<UDreamSkillNumberProvider>(Provider)]
		(TConstArrayView<FDreamSkillValue> Args, FDreamSkillValue& Out, FString& Reason)
	{
		auto* Live = Weak.Get();
		if (!Live)
		{
			Reason = TEXT("Blueprint number provider expired.");
			return false;
		}
		return Live->EvaluateNumbers(TArray<FDreamSkillValue>(Args), Out);
	}, Error);
}

bool FDreamSkillExtensionRegistry::Unregister(FGuid Token)
{
	if (!IsInGameThread() || !Token.IsValid()) { return false; }
	for (auto It = Entries.CreateIterator(); It; ++It)
	{
		if (It.Value()->Token == Token)
		{
			It.Value()->Token.Invalidate();
			It.RemoveCurrent();
			return true;
		}
	}
	return false;
}

const FDreamSkillExtensionSpec* FDreamSkillExtensionRegistry::Find(FName Name, int32 Version) const
{
	if (!IsInGameThread()) { return nullptr; }
	const auto* Entry = Entries.Find(TPair<FName, int32>(Name, Version));
	return Entry ? &(*Entry)->Spec : nullptr;
}

FDreamSkillExtensionRegistry::FCall FDreamSkillExtensionRegistry::Bind(EDreamSkillExtensionDomain Domain,
	TMap<FName, int32> Versions) const
{
	using namespace UE::DreamSkill::Extensions;
	if (!IsInGameThread()) { return {}; }
	TMap<FName, TWeakPtr<FEntry>> Snapshot;
	for (const auto& Pair : Entries)
	{
		const FDreamSkillExtensionSpec& Spec = Pair.Value->Spec;
		const int32* Selected = Versions.Find(Spec.Name);
		if (Spec.Version == (Selected ? *Selected : 1)) { Snapshot.Add(Spec.Name, Pair.Value); }
	}
	return [Domain, Versions = MoveTemp(Versions), Snapshot = MoveTemp(Snapshot)]
		(FName Name, TConstArrayView<FDreamSkillValue> Args, FDreamSkillValue& Out, FString& Error)
	{
		if (!IsInGameThread() || (Domain != EDomain::Runtime && Domain != EDomain::Simulation && Domain != EDomain::Prediction))
		{
			Error = TEXT("Select one skill extension domain on the game thread.");
			return false;
		}
		const auto Entry = Snapshot.FindRef(Name).Pin();
		const int32* Version = Versions.Find(Name);
		const auto Fail = [&](const FString& Reason)
		{
			Error = FString::Printf(TEXT("%s@%d: %s"), *Name.ToString(), Version ? *Version : 1, *Reason);
			return false;
		};
		if (!Entry || !Entry->Token.IsValid()) { return Fail(TEXT("Missing or unregistered skill extension.")); }
		const auto& Spec = Entry->Spec;
		if (!EnumHasAnyFlags(Spec.Domains, Domain))
		{
			return Fail(Domain == EDomain::Simulation ? TEXT("No simulation model.") : TEXT("Unavailable in this domain."));
		}
		if (Args.Num() != Spec.Inputs.Num()) { return Fail(TEXT("Wrong argument count.")); }
		for (int32 Index = 0; Index < Args.Num(); ++Index)
		{
			if (!Matches(Args[Index], Spec.Inputs[Index]))
			{
				return Fail(FString::Printf(TEXT("Invalid argument %d or unit."), Index + 1));
			}
		}
		FDreamSkillValue Result;
		FString Reason;
		if (!Entry->Function(Args, Result, Reason)) { return Fail(Reason.IsEmpty() ? TEXT("Provider declined.") : Reason); }
		if (!Entry->Token.IsValid()) { return Fail(TEXT("Extension unregistered during evaluation.")); }
		if (!Matches(Result, Spec.Output)) { return Fail(TEXT("Invalid return value or unit.")); }
		Out = Result;
		Error.Reset();
		return true;
	};
}
