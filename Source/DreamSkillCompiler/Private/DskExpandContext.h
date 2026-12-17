// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskExpand.h"

namespace UE::DreamSkill::Compiler::Expansion
{
	using namespace Lang;

	/** References are borrowed only while expanding one immutable source snapshot. */
	struct FRef
	{
		const FDocument* Doc = nullptr;
		const FNode* Node = nullptr;

		FRef Child(int32 Index) const { return {Doc, &Doc->Nodes[Index]}; }
		explicit operator bool() const { return Node != nullptr; }
	};

	struct FValue
	{
		FString Text;
		FString Type;
		bool bCompound = false;
	};
	using FBindings = TMap<FString, FValue>;

	struct FOrigin
	{
		FRef Site;
		FRef Definition;
	};

	struct FContext
	{
		const TMap<FString, FDocument>& Documents;
		TArray<FIssue>& Issues;
		TMap<const FDocument*, FString> Paths;
		TMap<const FDocument*, TMap<FString, const FDocument*>> Imports;
		TSet<const FNode*> Active;
		TMap<const FNode*, FValue> Constants;
		TArray<FOrigin> Origins;
		FString Text;

		FContext(const TMap<FString, FDocument>& InDocuments, TArray<FIssue>& InIssues);
		bool Fail(FRef Where, const TCHAR* Code, const FString& Message, FSpan Span = {});
		bool Visit(FRef Root);
		bool Members(FRef Root, TArray<FRef>& Out);
		FRef Find(const FDocument& Doc, const FString& Name) const;
		bool Constant(FRef Decl, FValue& Out);
		bool Rewrite(FRef Source, FSpan Range, const FBindings& Bindings, FValue& Out, FRef& Definition);
		bool Bind(FRef Call, const FString& Expected, const FBindings& Outer, FRef& Template, FBindings& Out);

		void Line(int32 Depth, const FString& Content, FRef Origin, FRef Definition = {});
		bool Emit(FRef Source, int32 Depth, const FBindings& Bindings, FRef Call = {});
		bool Build(FRef Root, FDocument& Out);
	};
}
