// Copyright DreamMoon. All Rights Reserved.

#include "DskExpandContext.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Compiler::Expansion
{
	FContext::FContext(const TMap<FString, FDocument>& InDocuments, TArray<FIssue>& InIssues)
		: Documents(InDocuments), Issues(InIssues)
	{
		for (const auto& Pair : Documents) Paths.Add(&Pair.Value, Pair.Key);
	}

	bool FContext::Fail(FRef Where, const TCHAR* Code, const FString& Message, FSpan Span)
	{
		if (!Span.Length && Where) Span = Where.Node->HeaderSpan;
		Issues.Add(FIssue{Paths.FindRef(Where.Doc), FDiagnostic{Code, Message, Span}});
		return false;
	}

	bool FContext::Visit(FRef Root)
	{
		if (Imports.Contains(Root.Doc)) return true;
		if (Active.Contains(Root.Node) || Active.Num() >= 96)
		{
			return Fail(Root, TEXT("DSK1201"), TEXT("Cyclic or excessively deep library imports."));
		}
		Active.Add(Root.Node);
		ON_SCOPE_EXIT { Active.Remove(Root.Node); };

		TMap<FString, const FDocument*> Local;
		for (int32 Index : Root.Doc->Imports)
		{
			const FRef Use = Root.Child(Index);
			FString Relative = Use.Node->ImportPath;
			FPaths::NormalizeFilename(Relative);
			if (!FPaths::IsRelative(Relative) || Relative.Contains(TEXT(":")) || !FPaths::CollapseRelativeDirectories(Relative)
				|| Relative.StartsWith(TEXT("../")) || FPaths::GetExtension(Relative) != TEXT("dskl"))
			{
				return Fail(Use, TEXT("DSK1202"), TEXT("Expected a relative .dskl path inside the source folder."), Use.Node->ValueSpan);
			}
			const FString Path = FPaths::GetPath(Paths.FindChecked(Root.Doc)) / Relative;
			const FDocument* Library = Documents.Find(Path);
			if (!Library || !Library->Nodes.IsValidIndex(Library->Root) || Library->Nodes[Library->Root].Kind != ENodeKind::Library)
			{
				return Fail(Use, TEXT("DSK1203"), FString::Printf(TEXT("Cannot resolve library '%s'."), *Relative), Use.Node->ValueSpan);
			}
			if (Local.Contains(Use.Node->Name)) return Fail(Use, TEXT("DSK1204"), TEXT("Duplicate library alias."));
			if (!Visit({Library, &Library->Nodes[Library->Root]})) return false;
			Local.Add(Use.Node->Name, Library);
		}
		if (Root.Node->Kind == ENodeKind::Library)
		{
			TSet<FString> Names;
			for (int32 Index : Root.Node->Children)
			{
				const FRef Decl = Root.Child(Index);
				const FString Key = Decl.Node->Name.ToLower();
				if (Names.Contains(Key)) return Fail(Decl, TEXT("DSK1204"), TEXT("Conflicting library declarations."), Decl.Node->NameSpan);
				Names.Add(Key);
			}
		}
		Imports.Add(Root.Doc, MoveTemp(Local));
		return true;
	}

	FRef FContext::Find(const FDocument& Doc, const FString& Name) const
	{
		const FDocument* Library = &Doc;
		FString Alias, Member;
		if (Name.Split(TEXT("."), &Alias, &Member))
		{
			Library = Imports.FindChecked(&Doc).FindRef(Alias);
		}
		else Member = Name;
		if (!Library || Library->Nodes[Library->Root].Kind != ENodeKind::Library) return {};
		for (int32 Index : Library->Nodes[Library->Root].Children)
		{
			const FNode& Node = Library->Nodes[Index];
			if (Node.Name.Equals(Member, ESearchCase::CaseSensitive)) return {Library, &Node};
		}
		return {};
	}

	bool FContext::Members(FRef Root, TArray<FRef>& Out)
	{
		if (!Visit(Root)) return false;
		if (Active.Contains(Root.Node) || Active.Num() >= 96)
		{
			return Fail(Root, TEXT("DSK1205"), TEXT("Cyclic or excessively deep inheritance."));
		}
		Active.Add(Root.Node);
		ON_SCOPE_EXIT { Active.Remove(Root.Node); };

		if (!Root.Node->Base.IsEmpty())
		{
			FRef Base;
			for (const auto& Pair : Documents)
			{
				const FDocument& Doc = Pair.Value;
				if (!Doc.Nodes.IsValidIndex(Doc.Root)) continue;
				const FNode& Header = Doc.Nodes[Doc.Root];
				if (Header.Kind != Root.Node->Kind || !Header.Name.Equals(Root.Node->Base, ESearchCase::CaseSensitive)) continue;
				if (Base) return Fail(Root, TEXT("DSK1206"), TEXT("The base name is ambiguous."));
				Base = {&Doc, &Header};
			}
			if (!Base) return Fail(Root, TEXT("DSK1206"), FString::Printf(TEXT("Unknown or incompatible base '%s'."), *Root.Node->Base));
			if (!Members(Base, Out)) return false;
		}

		// Retain the base declaration's position but replace its entire subtree in one step.
		TMap<FString, int32> Inherited;
		for (int32 I = 0; I < Out.Num(); ++I) Inherited.Add(Out[I].Node->Name.ToLower(), I);
		TSet<FString> Declared;
		for (int32 Child : Root.Node->Children)
		{
			const FRef Member = Root.Child(Child);
			const FString Key = Member.Node->Name.ToLower();
			if (Declared.Contains(Key)) return Fail(Member, TEXT("DSK1204"), TEXT("Member name collision."), Member.Node->NameSpan);
			Declared.Add(Key);
			if (const int32* Slot = Inherited.Find(Key))
			{
				const FNode& Old = *Out[*Slot].Node;
				if (!Member.Node->bOverride || Old.Kind != Member.Node->Kind || !Old.Name.Equals(Member.Node->Name, ESearchCase::CaseSensitive))
				{
					return Fail(Member, TEXT("DSK1207"), TEXT("An inherited member needs Override with the same name and declaration kind."));
				}
				Out[*Slot] = Member;
			}
			else
			{
				if (Member.Node->bOverride) return Fail(Member, TEXT("DSK1208"), TEXT("Override has no matching inherited member."));
				Out.Add(Member);
			}
		}
		return true;
	}
}
