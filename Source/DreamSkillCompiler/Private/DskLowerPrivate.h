// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskLower.h"

namespace UE::DreamSkill::Compiler::Lowering
{
	using namespace Lang;

	// Read significant tokens within one expression. Spans still refer to the expanded document.
	struct FValue
	{
		TArray<const FToken*, TInlineAllocator<8>> Parts;
		FValue(const FDocument& Doc, FSpan Span);
		int32 Num() const { return Parts.Num(); }
		const FToken& operator[](int32 Index) const { return *Parts[Index]; }
		bool Name(FName& Out, bool bQualified = false) const;
		bool Number(float& Out, const TCHAR* Unit) const;
		bool Time(int32& Out, int32 FrameRate, int32 Index = 0) const;
	};

	struct FReader
	{
		const FDocument& Doc;
		int32 FrameRate;
		TArray<FIssue>& Issues;

		bool Invalid(const FNode& Node, const FString& What) const;
		bool Hit(const FNode& Node, FDreamSkillHitDefinition& Out) const;
		bool Projectile(const FNode& Node, FDreamSkillProjectile& Out) const;
		bool Cost(const FNode& Group, TMap<FName, float>& Out) const;
		bool Group(const FNode& Node, FDreamSkillDefinition& Out) const;
		bool Action(int32 Index, FDreamSkillAction& Out) const;
		bool Interaction(const FNode& ActionNode, const FNode& GroupNode, FDreamSkillAction& Out) const;
		bool CheckReferences(const FDreamSkillDefinition& Skill) const;
		bool Read(FDreamSkillDefinition& Out) const;
	};

	/** Both scopes share the same role syntax and legacy symbol projection. */
	bool ReadRole(const FDocument& Doc, const FNode& Field, TMap<FName, FName>& Symbols,
		TMap<FName, FDreamSkillRoleDeclaration>& Declarations, TArray<FIssue>& Issues);
}
