// Copyright DreamMoon. All Rights Reserved.

#include "DskVariantNumbers.h"

namespace UE::DreamSkill::Editor::Variants
{
	static bool ReadNumber(const FString& Source, FString& Digits, FString& Unit)
	{
		TArray<Lang::FToken> Tokens;
		TArray<Lang::FDiagnostic> Issues;
		if (Source.IsEmpty() || !Lang::Tokenize(Source, Tokens, Issues) || Tokens.Num() != 2 ||
			!Tokens[0].Is(Lang::ETokenKind::Number) || !FMath::IsFinite(Tokens[0].Number) ||
			Tokens[0].Span.Length != Source.Len()) { return false; }
		Unit = Tokens[0].Unit;
		Digits = Source.LeftChop(Unit.Len());
		return true;
	}

	TArray<FLiteral> Numbers(const FMember& Member, const FString& Text)
	{
		const FString Prefix = TEXT("Skill Preview {\n");
		Lang::FDocument Doc;
		TArray<Lang::FDiagnostic> Issues;
		if (!Lang::Parse(Prefix + Text + TEXT("\n}"), Doc, Issues)) { return {}; }
		const auto& Body = Doc.Nodes[Doc.Root].Children;
		if (Body.Num() != 1) { return {}; }
		const auto& Block = Doc.Nodes[Body[0]];
		if (Block.Kind != Member.Kind || !Block.Name.Equals(Member.Name, ESearchCase::CaseSensitive)) { return {}; }

		TArray<FLiteral> Result;
		auto Collect = [&](const Lang::FNode& Node)
		{
			FLiteral Value;
			if (Node.Kind != Lang::ENodeKind::Field ||
				!ReadNumber(Doc.Slice(Node.ValueSpan), Value.Digits, Value.Unit)) { return; }
			Value.Name = Node.Name;
			Value.Span = Node.ValueSpan;
			Value.Span.Offset -= Prefix.Len();
			--Value.Span.Line;
			Result.Add(MoveTemp(Value));
		};
		Collect(Block);
		for (const int32 Child : Block.Children) { Collect(Doc.Nodes[Child]); }
		return Result;
	}

	bool SetDigits(const FMember& Member, FString& Text, const FLiteral& Before, FString Input, FString& Error)
	{
		Error.Reset();
		FString Next, Unit;
		if (!ReadNumber(Input.TrimStartAndEnd(), Next, Unit) ||
			(!Unit.IsEmpty() && !Unit.Equals(Before.Unit, ESearchCase::CaseSensitive)))
		{
			Error = TEXT("数值栏仅接受数字和原单位。公式或单位调整请在下方编辑。");
			return false;
		}

		// A field edit can race a source paste or a member switch. Never replace by an old text offset.
		for (const FLiteral& Value : Numbers(Member, Text))
		{
			if (!Value.Name.Equals(Before.Name, ESearchCase::CaseSensitive) ||
				!Value.Unit.Equals(Before.Unit, ESearchCase::CaseSensitive) || Value.Digits != Before.Digits) { continue; }
			Text = Text.Left(Value.Span.Offset) + Next + Text.Mid(Value.Span.Offset + Value.Digits.Len());
			return true;
		}
		Error = TEXT("字段已改变，请重新输入。");
		return false;
	}
}
