// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillSource.h"

namespace UE::DreamSkill::Lang
{
	enum class ENodeKind : uint8
	{
		Import, Skill, SkillSet, Library, Template, Constant, Action, Hit, Projectile,
		Group, Field, Parameter, Handler, Timeline, Track, Include, Timed, Transition, Call
	};

	/** One declaration or statement. Child indices stay valid when the array grows.
	 * Span includes the block, HeaderSpan stops before its opening brace. Neither
	 * includes trailing comments. A missing optional span has length zero. */
	struct DREAMSKILLLANG_API FNode
	{
		ENodeKind Kind = ENodeKind::Field;
		int32 Parent = INDEX_NONE;
		int32 Depth = 0;
		TArray<int32> Children;
		FSpan Span, HeaderSpan, NameSpan, ValueSpan;
		FString Keyword, Name;
		bool bOverride = false;
		/** Original use site and optional template definition, filled by the expansion pass. */
		FString OriginFile, DefinitionFile;
		FSpan OriginSpan, DefinitionSpan;

		/** Base definition for inheritance. Type is used for templates, constants and parameters. */
		FString Base, Type;
		/** Decoded import path. ValueSpan includes the original quotes. */
		FString ImportPath;
		/** For Timed nodes Name is the verb, ValueSpan its arguments. EndTime is absent for an event. */
		FSpan StartTime, EndTime;
		/** Transition clauses in authored order. The guard remains an unevaluated expression. */
		FString Destination, Trigger, Window, Priority, Fallback;
		FSpan GuardSpan;
	};

	/** Source and tokens include the BOM if present, all comments, whitespace and original line endings.
	 * Imports are siblings of Root, and both use depth zero. Nodes follow source order. */
	struct DREAMSKILLLANG_API FDocument
	{
		FString FilePath, Source;
		TArray<FToken> Tokens;
		int32 Root = INDEX_NONE;
		TArray<int32> Imports;
		TArray<FNode> Nodes;

		FString Slice(FSpan Span) const { return Source.Mid(Span.Offset, Span.Length); }
	};

	/** Replaces outputs. A supplied .dsk, .dsks or .dskl path must agree with the header.
	 * On error the original source and tokens remain available, but the tree may be partial. */
	DREAMSKILLLANG_API bool Parse(const FString& Source, FDocument& Out, TArray<FDiagnostic>& OutDiagnostics,
		const FString& FilePath = {});

	/** A single time or marker expression, without a range, comments or line breaks. */
	DREAMSKILLLANG_API bool ParseTime(const FString& Text, FSpan& Out, TArray<FDiagnostic>& OutDiagnostics);
}
