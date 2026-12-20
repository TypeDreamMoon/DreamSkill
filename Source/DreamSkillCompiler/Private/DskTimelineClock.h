// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskTimeline.h"

namespace UE::DreamSkill::Compiler::Timeline
{
	using namespace Lang;

	/** Significant tokens of one expression or argument list. */
	struct FWords
	{
		TArray<const FToken*, TInlineAllocator<12>> Tokens;
		FWords(const FDocument& Doc, FSpan Span);
		int32 Num() const { return Tokens.Num(); }
		const FToken& operator[](int32 I) const { return *Tokens[I]; }
		bool Word(int32 I, const TCHAR* Text) const { return Tokens.IsValidIndex(I) && Tokens[I]->IsIdentifier(Text); }
		bool Id(int32 I) const { return Tokens.IsValidIndex(I) && Tokens[I]->Is(ETokenKind::Identifier); }
		bool Symbol(int32 I, const TCHAR* Text) const
		{
			return Tokens.IsValidIndex(I) && Tokens[I]->Is(ETokenKind::Symbol) && Tokens[I]->Text == Text;
		}
	};

	struct FMarker
	{
		const FNode* Site = nullptr;
		FString Base;
		double Ms = 0.0;
		bool bResolving = false;
	};

	struct FClock
	{
		const FDocument& Doc;
		TArray<FIssue>& Issues;
		int32 Rate;
		double Duration = 0.0;
		TMap<FString, FMarker> Markers;
		const FNode* Tracks = nullptr;

		FClock(const FDocument& InDoc, TArray<FIssue>& InIssues, int32 InRate) : Doc(InDoc), Issues(InIssues), Rate(InRate) {}
		bool Initialize(const FNode& Action, FDreamSkillAction& Result);
		bool Endpoint(const FNode& Node, FSpan Span, int32& OutMs) const;
		bool Interval(const FToken& Value, double& Ms, bool bAllowPercent = false) const;

	private:
		bool ReadView(const FNode& Group, FDreamSkillAction& Result) const;
		bool ReadSpace(const FNode& Group, FDreamSkillAction& Result) const;
		bool ReadEffects(const FNode& Group, FDreamSkillAction& Result) const;
		bool ReadTracks(const FNode& Group, FDreamSkillAction& Result) const;
		bool ReadRig(const FNode& Group, FDreamSkillAction& Result) const;
		bool Read(const FNode& Node, FSpan Span, FMarker& Value) const;
		bool Resolve(FMarker& Marker);
	};
}
