// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillTrack.h"
#include "DreamSkillIdentifier.h"

namespace UE::DreamSkill::Track
{
	using T = EDreamSkillTrackFieldType;

	static bool NameOK(FName Name)
	{
		return !Name.IsNone() && Definition::IsIdentifier(Name.ToString());
	}

	static bool Finite(const FDreamSkillTrackValue& Value)
	{
		if (!FMath::IsFinite(Value.Number) || Value.Text.Len() > 4096 || Value.Text.Contains(TEXT("\n")) || Value.Text.Contains(TEXT("\r"))) { return false; }
		switch (Value.Type)
		{
		case T::Integer: return Value.Number >= MIN_int32 && Value.Number <= MAX_int32 && double(int32(Value.Number)) == Value.Number;
		case T::Name: return Value.Text.Len() < NAME_SIZE && Definition::IsIdentifier(Value.Text);
		case T::Bool:
		case T::Number:
		case T::Seconds:
		case T::Centimeters:
		case T::Text: return true;
		default: return false;
		}
	}
}

FString FDreamSkillTrackValue::ToSource() const
{
	using T = EDreamSkillTrackFieldType;
	if (Type == T::Bool) { return bBool ? TEXT("true") : TEXT("false"); }
	if (Type == T::Name) { return Text; }
	if (Type == T::Text)
	{
		return TEXT("\"") + Text.Replace(TEXT("\\"), TEXT("\\\\")).Replace(TEXT("\""), TEXT("\\\"")) + TEXT("\"");
	}
	FString Result = FString::Printf(TEXT("%.17g"), Number);
	int32 ExpAt = INDEX_NONE;
	if (Result.FindChar(TEXT('e'), ExpAt))
	{
		// The DSL deliberately has no exponent token. Keep round trips valid for small magnitudes.
		const int32 Power = FCString::Atoi(*Result.Mid(ExpAt + 1));
		FString Digits = Result.Left(ExpAt);
		const bool bNegative = Digits.RemoveFromStart(TEXT("-"));
		Digits.ReplaceInline(TEXT("."), TEXT(""));
		const int32 Point = 1 + Power;
		if (Point <= 0) { Result = TEXT("0.") + FString::ChrN(-Point, TEXT('0')) + Digits; }
		else if (Point >= Digits.Len()) { Result = Digits + FString::ChrN(Point - Digits.Len(), TEXT('0')); }
		else { Result = Digits.Left(Point) + TEXT(".") + Digits.Mid(Point); }
		if (bNegative) { Result = TEXT("-") + Result; }
	}
	if (Type == T::Centimeters) { Result += TEXT("cm"); }
	else if (Type == T::Seconds) { Result += TEXT("s"); }
	return Result;
}

bool FDreamSkillTrackField::Accepts(const FDreamSkillTrackValue& Value) const
{
	return Type == Value.Type && UE::DreamSkill::Track::Finite(Value) &&
		(!bRanged || (Value.Number >= Min && Value.Number <= Max));
}

bool FDreamSkillTrackField::Parse(const FString& Source, FDreamSkillTrackValue& Out, FString& Error) const
{
	using T = EDreamSkillTrackFieldType;
	FString Raw = Source.TrimStartAndEnd();
	Error = TEXT("Invalid value or unit for ") + Name.ToString();
	if (Raw.IsEmpty() || Raw.Len() > 8194) { return false; }
	FDreamSkillTrackValue Value;
	Value.Type = Type;
	if (Type == T::Bool)
	{
		if (Raw != TEXT("true") && Raw != TEXT("false")) { return false; }
		Value.bBool = Raw == TEXT("true");
	}
	else if (Type == T::Name) { Value.Text = Raw; }
	else if (Type == T::Text)
	{
		if (Raw.Len() < 2 || Raw[0] != '"' || Raw[Raw.Len()-1] != '"') { return false; }
		for (int32 I = 1; I < Raw.Len() - 1; ++I)
		{
			if (Raw[I] == '"') { return false; }
			if (Raw[I] == '\\')
			{
				if (++I >= Raw.Len() - 1 || (Raw[I] != '\\' && Raw[I] != '"')) { return false; }
			}
			Value.Text.AppendChar(Raw[I]);
		}
	}
	else
	{
		double Scale = 1.;
		if (Type == T::Centimeters && !Raw.RemoveFromEnd(TEXT("cm"), ESearchCase::CaseSensitive)) { return false; }
		if (Type == T::Seconds)
		{
			if (Raw.RemoveFromEnd(TEXT("ms"), ESearchCase::CaseSensitive)) { Scale = .001; }
			else if (!Raw.RemoveFromEnd(TEXT("s"), ESearchCase::CaseSensitive)) { return false; }
		}
		Raw.TrimEndInline();
		if (Raw.IsEmpty() || !Raw.IsNumeric()) { return false; }
		if (!LexTryParseString(Value.Number, *Raw)) { return false; }
		Value.Number *= Scale;
	}
	if (!Accepts(Value)) { Error = TEXT("Wrong type or out of range: ") + Name.ToString(); return false; }
	Out = MoveTemp(Value);
	Error.Reset();
	return true;
}

bool FDreamSkillTrackSchema::Validate(FString& Error) const
{
	using namespace UE::DreamSkill::Track;
	Error.Reset();
	if (!NameOK(Type) || Version < 1 || Fields.Num() > 64)
	{
		Error = TEXT("Expected a named track, a positive version and at most 64 fields."); return false;
	}
	TSet<FName> Seen{TEXT("Type"), TEXT("Version"), TEXT("Start"), TEXT("End")};
	for (const auto& Field : Fields)
	{
		if (!NameOK(Field.Name) || Seen.Contains(Field.Name) || Field.Type > T::Seconds ||
			(Field.bRanged && (Field.Type == T::Bool || Field.Type == T::Text || Field.Type == T::Name ||
				!FMath::IsFinite(Field.Min) || !FMath::IsFinite(Field.Max) || Field.Min > Field.Max)))
		{
			Error = TEXT("Invalid, reserved or duplicate field: ") + Field.Name.ToString(); return false;
		}
		Seen.Add(Field.Name);
		FDreamSkillTrackValue Default;
		if (!Field.DefaultValue.IsEmpty() && !Field.Parse(Field.DefaultValue, Default, Error)) { return false; }
	}
	return true;
}

bool FDreamSkillTrackSchema::Compile(FDreamSkillTrack& Track, const TMap<FName, FString>& Raw, FString& Error, FName& InvalidField) const
{
	InvalidField = NAME_None;
	if (!Validate(Error)) { return false; }
	if (Type != Track.Type || Version != Track.Version) { Error = TEXT("Track schema mismatch."); return false; }
	TMap<FName, FDreamSkillTrackValue> Parsed;
	for (const auto& Pair : Raw)
	{
		if (!Fields.ContainsByPredicate([&](const auto& F) { return F.Name == Pair.Key; }))
		{
			InvalidField = Pair.Key;
			Error = TEXT("Unknown field: ") + Pair.Key.ToString(); return false;
		}
	}
	for (const auto& Field : Fields)
	{
		const FString* Input = Raw.Find(Field.Name);
		if (!Input && Field.bRequired)
		{
			InvalidField = Field.Name;
			Error = TEXT("Missing parameter: ") + Field.Name.ToString(); return false;
		}
		if (!Input && Field.DefaultValue.IsEmpty()) { continue; }
		if (!Field.Parse(Input ? *Input : Field.DefaultValue, Parsed.Add(Field.Name), Error))
		{
			InvalidField = Field.Name; return false;
		}
	}
	Track.Params = MoveTemp(Parsed);
	Track.bOptional = bOptional;
	return true;
}

bool FDreamSkillTrackSchema::Matches(const FDreamSkillTrack& Track) const
{
	if (Type != Track.Type || Version != Track.Version || bOptional != Track.bOptional) { return false; }
	int32 Matched = 0;
	for (const auto& Field : Fields)
	{
		if (const auto* Value = Track.Params.Find(Field.Name))
		{
			if (!Field.Accepts(*Value)) { return false; }
			++Matched;
		}
		else if (Field.bRequired || !Field.DefaultValue.IsEmpty()) { return false; }
	}
	return Matched == Track.Params.Num();
}

bool FDreamSkillTrack::Validate(int32 DurationMs, FString& Error) const
{
	using namespace UE::DreamSkill::Track;
	Error = TEXT("Tracks.") + Id.ToString() + TEXT(": ");
	if (!NameOK(Id) || !NameOK(Type) || Version < 1) { Error += TEXT("Invalid type, ID or version."); return false; }
	if (StartMs < 0 || StartMs >= EndMs || EndMs > DurationMs) { Error += TEXT("Expected 0 <= Start < End <= Duration."); return false; }
	if (Params.Num() > 64) { Error += TEXT("Too many parameters."); return false; }
	for (const auto& Pair : Params)
	{
		if (!NameOK(Pair.Key) || !Finite(Pair.Value)) { Error += TEXT("Invalid parameter ") + Pair.Key.ToString(); return false; }
	}
	Error.Reset();
	return true;
}
