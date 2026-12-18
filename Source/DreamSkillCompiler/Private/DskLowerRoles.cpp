// Copyright DreamMoon. All Rights Reserved.

#include "DskLowerPrivate.h"
#include "DreamSkillRoles.h"
#include <initializer_list>

namespace UE::DreamSkill::Compiler::Lowering
{
	namespace RoleSyntax
	{
		using EKind = EDreamSkillRoleKind;
		using ETiming = EDreamSkillRoleTiming;
		using ELoss = EDreamSkillRoleLoss;
		using EAccess = EDreamSkillRoleAccess;
		using EScope = EDreamSkillRoleScope;

		template<typename T>
		struct TKeyword { const TCHAR* Word; T Value; };

		template<typename T>
		static bool Choice(const FToken& Token, T& Out, std::initializer_list<TKeyword<T>> Options)
		{
			for (const auto& Option : Options)
			{
				if (Token.IsIdentifier(Option.Word)) { Out = Option.Value; return true; }
			}
			return false;
		}

		static bool Option(const FToken& Key, const FToken& Value, FDreamSkillRoleDeclaration& Role)
		{
			if (Key.IsIdentifier(TEXT("Min")) || Key.IsIdentifier(TEXT("Max")))
			{
				if (!Value.Is(ETokenKind::Number) || !Value.Unit.IsEmpty() || !FMath::IsFinite(Value.Number)
					|| Value.Number < 0.0 || Value.Number > MAX_int32 || Value.Number != FMath::FloorToDouble(Value.Number)) { return false; }
				(Key.IsIdentifier(TEXT("Min")) ? Role.MinCount : Role.MaxCount) = int32(Value.Number);
				return true;
			}
			if (Key.IsIdentifier(TEXT("Timing")))
			{
				return Choice(Value, Role.Timing, { {TEXT("Cast"), ETiming::Cast}, {TEXT("Release"), ETiming::Release},
					{TEXT("Hit"), ETiming::Hit}, {TEXT("Continuous"), ETiming::Continuous} });
			}
			if (Key.IsIdentifier(TEXT("Loss")))
			{
				return Choice(Value, Role.Loss, { {TEXT("Abort"), ELoss::Abort}, {TEXT("Release"), ELoss::Release}, {TEXT("Continue"), ELoss::Continue} });
			}
			if (Key.IsIdentifier(TEXT("Access")))
			{
				return Choice(Value, Role.Access, { {TEXT("Read"), EAccess::Read}, {TEXT("Write"), EAccess::Write} });
			}
			if (Key.IsIdentifier(TEXT("Scope")))
			{
				return Choice(Value, Role.Scope, { {TEXT("Authority"), EScope::Authority}, {TEXT("Owner"), EScope::Owner}, {TEXT("Everyone"), EScope::Everyone} });
			}
			return false;
		}

		static bool Symbol(const FToken& Token, const TCHAR* Text)
		{
			return Token.Is(ETokenKind::Symbol) && Token.Text == Text;
		}

		// The language parser already checked balanced calls and named argument uniqueness.
		// A provider is a symbol, never an expression to execute while compiling.
		static bool Parse(const FValue& V, FDreamSkillRoleDeclaration& Role, FString& Error)
		{
			if (V.Name(Role.Source, true)) { return true; }
			if (V.Num() < 4 || !Symbol(V[1], TEXT("(")) || !Symbol(V[V.Num() - 1], TEXT(")"))
				|| !Choice(V[0], Role.Kind, { {TEXT("Object"), EKind::Object}, {TEXT("Component"), EKind::Component},
					{TEXT("Asset"), EKind::Asset}, {TEXT("Socket"), EKind::Socket}, {TEXT("Point"), EKind::WorldPoint},
					{TEXT("Collection"), EKind::Collection}, {TEXT("Temporary"), EKind::Temporary} }))
			{
				Error = TEXT("Expected a provider name or Object, Component, Asset, Socket, Point, Collection or Temporary.");
				return false;
			}
			int32 I = 2;
			const int32 End = V.Num() - 1;
			FString Source;
			while (I < End && V[I].Is(ETokenKind::Identifier))
			{
				Source += V[I++].Text;
				if (I == End || !Symbol(V[I], TEXT("."))) { break; }
				Source += V[I++].Text;
			}
			if (Source.IsEmpty() || Source.Len() >= NAME_SIZE || Source.EndsWith(TEXT(".")))
			{
				Error = TEXT("Expected a provider symbol as the first argument.");
				return false;
			}
			Role.Source = FName(*Source);
			if (Role.Kind == EKind::Socket)
			{
				if (I + 1 >= End || !Symbol(V[I], TEXT(",")) || !V[I + 1].Is(ETokenKind::Identifier) || V[I + 1].Text.Len() >= NAME_SIZE)
				{
					Error = TEXT("Socket requires a source and a socket name.");
					return false;
				}
				Role.Socket = FName(*V[I + 1].Text);
				I += 2;
			}
			// A two-argument Socket predates typed declarations and keeps its old resolver.
			Role.bExplicit = Role.Kind != EKind::Socket || I < End;
			for (; I < End; I += 4)
			{
				if (I + 3 >= End || !Symbol(V[I], TEXT(",")) || !Symbol(V[I + 2], TEXT("=")))
				{
					Error = TEXT("Expected named role options after the provider arguments.");
					return false;
				}
				if (!Option(V[I + 1], V[I + 3], Role))
				{
					Error = FString::Printf(TEXT("Invalid option '%s = %s'."), *V[I + 1].Text, *V[I + 3].Text);
					return false;
				}
			}
			return true;
		}
	}

	bool ReadRole(const FDocument& Doc, const FNode& Field, TMap<FName, FName>& Symbols,
		TMap<FName, FDreamSkillRoleDeclaration>& Declarations, TArray<FIssue>& Issues)
	{
		auto Reject = [&](const FString& Reason)
		{
			return Fail(Issues, Doc, Field, TEXT("DSK2103"), FString::Printf(TEXT("Role '%s': %s"), *Field.Name, *Reason));
		};
		if (Field.Kind != ENodeKind::Field || Field.Name.Len() >= NAME_SIZE) { return Reject(TEXT("Expected a named role assignment.")); }
		FDreamSkillRoleDeclaration Role;
		Role.Name = FName(*Field.Name);
		if (Symbols.Contains(Role.Name)) { return Reject(TEXT("Duplicate role.")); }
		const bool bMapped = !Field.OriginFile.IsEmpty();
		const FSpan& Site = bMapped ? Field.OriginSpan : Field.Span;
		Role.SourceFile = bMapped ? Field.OriginFile : Doc.FilePath;
		Role.SourceLine = Site.Line;
		Role.SourceColumn = Site.Column;
		FString Error;
		if (!RoleSyntax::Parse(FValue(Doc, Field.ValueSpan), Role, Error)) { return Reject(Error); }
		if (!Role.Validate(Error)) { return Fail(Issues, Doc, Field, TEXT("DSK2103"), MoveTemp(Error)); }

		// Existing presentation code accepts a name or a two-argument Socket expression.
		FName Legacy = Role.Source;
		if (Role.Kind == EDreamSkillRoleKind::Socket)
		{
			const FString Binding = Role.bExplicit
				? FString::Printf(TEXT("Socket(%s, %s)"), *Role.Source.ToString(), *Role.Socket.ToString()) : Doc.Slice(Field.ValueSpan);
			if (Binding.Len() >= NAME_SIZE) { return Reject(TEXT("Socket binding is too long.")); }
			Legacy = FName(*Binding);
		}
		Symbols.Add(Role.Name, Legacy);
		Declarations.Add(Role.Name, Role);
		return true;
	}
}
