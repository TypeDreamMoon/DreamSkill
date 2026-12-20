// Copyright DreamMoon. All Rights Reserved.

#include "DskAssembly.h"
#include "DskLowerPrivate.h"

namespace UE::DreamSkill::Compiler::Assembly
{
	using namespace Lang;

	static bool Symbol(const FString& Value)
	{
		if (Value.IsEmpty() || Value.Len() >= NAME_SIZE || Value.Equals(TEXT("None"), ESearchCase::IgnoreCase)) { return false; }
		TArray<FToken> Tokens;
		TArray<FDiagnostic> Errors;
		return Tokenize(Value, Tokens, Errors) && Tokens.Num() == 2 && Tokens[0].Is(ETokenKind::Identifier);
	}

	static bool InputName(const FString& Value)
	{
		if (!Value.StartsWith(TEXT("Input."), ESearchCase::CaseSensitive) || Value.Len() >= NAME_SIZE) { return false; }
		TArray<FString> Parts;
		Value.ParseIntoArray(Parts, TEXT("."), false);
		for (const FString& Part : Parts) { if (!Symbol(Part)) { return false; } }
		return true;
	}

	static bool Channel(const FString& Value, FName& Slot, FName& Group)
	{
		TArray<FToken> Tokens;
		TArray<FDiagnostic> Errors;
		if (!Tokenize(Value, Tokens, Errors)) { return false; }
		Tokens.RemoveAll([](const FToken& Token) { return Token.IsTrivia() || Token.Is(ETokenKind::EndOfFile); });
		if (Tokens.Num() < 4 || !Tokens[0].IsIdentifier(TEXT("Slot")) || Tokens[1].Text != TEXT("(")
			|| !Symbol(Tokens[2].Text) || Tokens.Last().Text != TEXT(")") || (Tokens.Num() - 4) % 4 != 0) { return false; }
		TSet<FString> Seen;
		for (int32 I = 3; I < Tokens.Num() - 1; I += 4)
		{
			const FString& Key = Tokens[I + 1].Text;
			const FString& Setting = Tokens[I + 3].Text;
			if (Tokens[I].Text != TEXT(",") || Tokens[I + 2].Text != TEXT("=") || Seen.Contains(Key)) { return false; }
			Seen.Add(Key);
			if (Key == TEXT("Group") || Key == TEXT("Mask"))
			{
				if (!Symbol(Setting)) { return false; }
				if (Key == TEXT("Group")) { Group = FName(*Setting); }
			}
			else if ((Key != TEXT("Additive") && Key != TEXT("Exclusive")) ||
				(Setting != TEXT("true") && Setting != TEXT("false"))) { return false; }
		}
		Slot = FName(*Tokens[2].Text);
		return true;
	}

	bool FInput::ReadSet(const FDocument& Doc, FCompiledSet& Out, TArray<FIssue>& Issues)
	{
		const FNode& Header = Doc.Nodes[Doc.Root];
		Out.SetId = FName(*Header.Name);
		auto Bad = [&](const FNode& Node)
		{
			return Fail(Issues, Doc, Node, TEXT("DSK1105"), TEXT("Unknown or malformed set member: ") + Node.Name);
		};
		TMap<FName, const FNode*> GroupSites;
		auto Fields = [&](const FNode& Group) -> bool
		{
			for (int32 Index : Group.Children)
			{
				const auto& Field = Doc.Nodes[Index];
				if (Group.Name == TEXT("Roles"))
				{
					if (!Lowering::ReadRole(Doc, Field, Out.Roles, Out.RoleDeclarations, Issues)) { return false; }
					continue;
				}
				const FString Value = Doc.Slice(Field.ValueSpan);
				if (Field.Kind != ENodeKind::Field || !Symbol(Field.Name) || Value.IsEmpty()) { return Bad(Field); }
				const FName Id(*Field.Name);
				if (Group.Name == TEXT("Skills"))
				{
					if (!Symbol(Value) || Bindings.Contains(Id)) { return Bad(Field); }
					Bindings.Add(Id, Value);
				}
				else if (Group.Name == TEXT("Channels"))
				{
					FName Slot;
					if (!Channel(Value, Slot, Groups.FindOrAdd(Id)) || Out.Channels.Contains(Id)) { return Bad(Field); }
					Out.Channels.Add(Id, Slot);
					Out.ChannelSettings.Add(Id, Value);
				}
				else if (Group.Name == TEXT("InputGroups"))
				{
					if (!Value.StartsWith(TEXT("[")) || !Value.EndsWith(TEXT("]")) || Out.InputGroups.Contains(Id)) { return Bad(Field); }
					Out.InputGroups.Add(Id, Value);
					GroupSites.Add(Id, &Field);
				}
				else
				{
					if (Out.Inputs.Contains(Id) || !InputName(Value)) { return Bad(Field); }
					Out.Inputs.Add(Id, FName(*Value));
				}
			}
			return true;
		};

		for (int32 I : Header.Children)
		{
			const FNode& Node = Doc.Nodes[I];
			const FString& Key = Node.Name;
			const FString Value = Doc.Slice(Node.ValueSpan);
			if (Node.Kind == ENodeKind::Field)
			{
				if (Key == TEXT("Tree") && Value.Len() > 2 && Value.StartsWith(TEXT("\"")) && Value.EndsWith(TEXT("\"")))
				{
					TreeFile = Value.Mid(1, Value.Len() - 2);
				}
				else if (Key == TEXT("Character") && Symbol(Value)) { Out.Character = FName(*Value); }
				else if (Key == TEXT("Backend") && Symbol(Value))
				{
					Out.Backend = FName(*Value);
					if (!UDreamSkillSet::IsBackendName(Out.Backend)) { return Bad(Node); }
				}
				else if (Key == TEXT("FrameRate") || Key == TEXT("InputBuffer"))
				{
					TArray<FToken> Tokens;
					TArray<FDiagnostic> Errors;
					if (!Tokenize(Value, Tokens, Errors) || Tokens.Num() != 2 || !Tokens[0].Is(ETokenKind::Number)) { return Bad(Node); }
					const auto& T = Tokens[0];
					if (!FMath::IsFinite(T.Number) || T.Number < 0 || T.Number > MAX_int32) { return Bad(Node); }
					if (Key == TEXT("FrameRate"))
					{
						if (!T.Unit.IsEmpty() || T.Number < 1 || T.Number != FMath::FloorToDouble(T.Number)) { return Bad(Node); }
						Out.FrameRate = int32(T.Number);
					}
					else
					{
						if (T.Unit != TEXT("s") && T.Unit != TEXT("ms")) { return Bad(Node); }
						const double Ms = T.Number * (T.Unit == TEXT("s") ? 1000.0 : 1.0);
						if (Ms > MAX_int32) { return Bad(Node); }
						Out.InputBufferMs = FMath::RoundToInt(Ms);
					}
				}
				else { return Bad(Node); }
			}
			else if (Node.Kind == ENodeKind::Group && Key == TEXT("Animation"))
			{
				for (const int32 J : Node.Children)
				{
					const FNode& Member = Doc.Nodes[J];
					if (Member.Kind == ENodeKind::Group && Member.Name == TEXT("Channels"))
					{
						if (!Fields(Member)) { return false; }
						continue;
					}
					const FString Anim = Doc.Slice(Member.ValueSpan);
					if (Member.Kind != ENodeKind::Field || !Symbol(Anim)) { return Bad(Member); }
					if (Member.Name == TEXT("Blueprint")) { Out.AnimBlueprint = FName(*Anim); }
					else if (Member.Name == TEXT("AnimSet")) { Out.AnimSet = FName(*Anim); }
					else { return Bad(Member); }
				}
			}
			else if (Node.Kind == ENodeKind::Group && (Key == TEXT("Skills") || Key == TEXT("Inputs") || Key == TEXT("Roles") || Key == TEXT("InputGroups")))
			{
				if (!Fields(Node)) { return false; }
			}
			else { return Bad(Node); }
		}
		if (Bindings.IsEmpty()) { return Fail(Issues, Doc, Header, TEXT("DSK1106"), TEXT("A skill set needs equipped skills.")); }
		// Groups can precede Inputs, so resolve their members after the entire set is read.
		for (const auto& Pair : GroupSites)
		{
			const FString& List = Out.InputGroups.FindChecked(Pair.Key);
			TArray<FString> Commands;
			List.Mid(1, List.Len() - 2).ParseIntoArray(Commands, TEXT(","), false);
			TSet<FName> Seen;
			if (Commands.IsEmpty()) { return Bad(*Pair.Value); }
			for (FString& Command : Commands)
			{
				Command.TrimStartAndEndInline();
				if (!InputName(Command) || !Out.Inputs.FindKey(FName(*Command)) || Seen.Contains(FName(*Command)))
				{
					return Fail(Issues, Doc, *Pair.Value, TEXT("DSK2101"), TEXT("Unknown or repeated input group member: ") + Command);
				}
				Seen.Add(FName(*Command));
			}
		}
		for (const FName Id : { Out.Character, Out.AnimBlueprint, Out.AnimSet })
		{
			if (!Id.IsNone()) { Out.DeferredBindings.AddUnique(Id.ToString()); }
		}
		for (const auto& Pair : Out.Inputs) { Out.DeferredBindings.AddUnique(Pair.Key.ToString()); }
		return true;
	}
}
