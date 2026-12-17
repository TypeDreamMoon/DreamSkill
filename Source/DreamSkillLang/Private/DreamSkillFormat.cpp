// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillFormat.h"

namespace UE::DreamSkill::Lang
{
	namespace
	{
		bool SameStructure(const FDocument& A, const FDocument& B)
		{
			if (A.Nodes.Num() != B.Nodes.Num()) { return false; }
			for (int32 I = 0; I < A.Nodes.Num(); ++I)
			{
				if (A.Nodes[I].Kind != B.Nodes[I].Kind || A.Nodes[I].Parent != B.Nodes[I].Parent) { return false; }
			}
			return true;
		}

		bool IsWholeTime(const FString& Text)
		{
			TArray<FDiagnostic> Diagnostics;
			FSpan Parsed;
			return ParseTime(Text, Parsed, Diagnostics) && Parsed.Offset == 0 && Parsed.Length == Text.Len();
		}

		bool HasTimeSpan(const FDocument& Document, FSpan Target)
		{
			const auto Matches = [Target](FSpan Span)
			{
				return Span.Length > 0 && Target.Offset == Span.Offset && Target.Length == Span.Length;
			};
			for (const FNode& Node : Document.Nodes)
			{
				if (Node.Kind == ENodeKind::Timed && (Matches(Node.StartTime) || Matches(Node.EndTime))) { return true; }
				if ((Node.Kind == ENodeKind::Field || Node.Kind == ENodeKind::Constant) && Matches(Node.ValueSpan)) { return true; }
			}
			return false;
		}

		bool ReplaceTime(FDocument& Document, FSpan Target, const FString& Text, TArray<FDiagnostic>& Diagnostics, FTimeEdit* OutEdit)
		{
			Diagnostics.Reset();
			if (!HasTimeSpan(Document, Target) || !IsWholeTime(Document.Slice(Target)))
			{
				Diagnostics.Add(FDiagnostic{ TEXT("DSK3001"), TEXT("Select a whole time expression in this document."), Target });
				return false;
			}
			if (!IsWholeTime(Text))
			{
				Diagnostics.Add(FDiagnostic{ TEXT("DSK3002"), TEXT("The replacement must be one time expression without surrounding whitespace."), Target });
				return false;
			}

			FDocument Updated;
			const FString Candidate = Document.Source.Left(Target.Offset) + Text + Document.Source.Mid(Target.End());
			if (!Parse(Candidate, Updated, Diagnostics, Document.FilePath)) { return false; }
			const FSpan Original = Target;
			Target.Length = Text.Len();
			if (!SameStructure(Document, Updated) || !HasTimeSpan(Updated, Target))
			{
				Diagnostics.Add(FDiagnostic{ TEXT("DSK3003"), TEXT("The edit would change the structure of the document."), Target });
				return false;
			}
			if (OutEdit)
			{
				*OutEdit = FTimeEdit{ Document.FilePath, Updated.Source, Target, Document.Slice(Original) };
			}
			Document = MoveTemp(Updated);
			return true;
		}
	}

	bool Format(const FString& Source, FString& OutText, TArray<FDiagnostic>& OutDiagnostics, const FString& FilePath)
	{
		FDocument Document;
		if (!Parse(Source, Document, OutDiagnostics, FilePath)) { return false; }

		// Tracks alone add a level without braces. Include comments between the heading and its last event.
		TSet<int32> TrackLines;
		for (const FNode& Node : Document.Nodes)
		{
			if (Node.Kind == ENodeKind::Track && !Node.Children.IsEmpty())
			{
				const int32 LastLine = Document.Nodes[Node.Children.Last()].Span.Line;
				for (int32 Line = Node.Span.Line + 1; Line <= LastLine; ++Line) { TrackLines.Add(Line); }
			}
		}

		FString Formatted;
		Formatted.Reserve(Source.Len());
		int32 Depth = 0, Indent = 0, First = INDEX_NONE, End = 0;
		for (const FToken& Token : Document.Tokens)
		{
			if (Token.Is(ETokenKind::Bom))
			{
				Formatted += Token.Text;
				continue;
			}
			if (Token.Is(ETokenKind::Newline) || Token.Is(ETokenKind::EndOfFile))
			{
				if (First != INDEX_NONE)
				{
					Formatted += FString::ChrN(Indent * 4, TEXT(' '));
					Formatted.AppendChars(*Source + First, End - First);
					First = INDEX_NONE;
				}
				Formatted += Token.Text;
				continue;
			}
			if (Token.Is(ETokenKind::Whitespace)) { continue; }
			if (Token.Is(ETokenKind::Symbol) && Token.Text == TEXT("}")) { --Depth; }
			if (First == INDEX_NONE)
			{
				First = Token.Span.Offset;
				Indent = Depth + (TrackLines.Contains(Token.Span.Line) ? 1 : 0);
			}
			End = Token.Span.End();
			if (Token.Is(ETokenKind::Symbol) && Token.Text == TEXT("{")) { ++Depth; }
		}

		FDocument Checked;
		if (!Parse(Formatted, Checked, OutDiagnostics, FilePath)) { return false; }
		if (!SameStructure(Document, Checked))
		{
			OutDiagnostics.Add(FDiagnostic{ TEXT("DSK3003"), TEXT("Indentation would change the document structure."), {} });
			return false;
		}
		OutText = MoveTemp(Formatted);
		return true;
	}

	bool RewriteTime(FDocument& Document, FSpan Target, const FString& Replacement,
		FTimeEdit& OutEdit, TArray<FDiagnostic>& OutDiagnostics)
	{
		return ReplaceTime(Document, Target, Replacement, OutDiagnostics, &OutEdit);
	}

	bool UndoTimeEdit(FDocument& Document, const FTimeEdit& Edit, TArray<FDiagnostic>& OutDiagnostics)
	{
		if (!Document.FilePath.Equals(Edit.FilePath, ESearchCase::CaseSensitive)
			|| !Document.Source.Equals(Edit.ExpectedSource, ESearchCase::CaseSensitive))
		{
			OutDiagnostics.Reset();
			OutDiagnostics.Add(FDiagnostic{ TEXT("DSK3004"), TEXT("The source has changed since this edit."), Edit.ReplacedSpan });
			return false;
		}
		return ReplaceTime(Document, Edit.ReplacedSpan, Edit.Original, OutDiagnostics, nullptr);
	}
}
