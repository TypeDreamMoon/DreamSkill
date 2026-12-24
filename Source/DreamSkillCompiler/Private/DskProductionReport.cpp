// Copyright DreamMoon. All Rights Reserved.

#include "DskProductionAudit.h"
#include "Serialization/JsonWriter.h"

namespace UE::DreamSkill::Compiler
{
	FString FProductionAudit::Report(const FSourceCollection& Snapshot, const FString& Query, const FString& ImpactFile, bool bStrict) const
	{
		FString Text;
		auto Writer = TJsonWriterFactory<>::Create(&Text);
		auto Strings = [&](const TCHAR* Key, const TArray<FString>& Items)
		{
			Writer->WriteArrayStart(Key);
			for (const auto& Item : Items) { Writer->WriteValue(Item); }
			Writer->WriteArrayEnd();
		};
		auto Site = [&](const TCHAR* Key, const FReferenceSite& Value)
		{
			if (Value.File.IsEmpty()) { Writer->WriteNull(Key); return; }
			Writer->WriteObjectStart(Key);
			Writer->WriteValue(TEXT("file"), Value.File);
			Writer->WriteValue(TEXT("line"), Value.Line);
			Writer->WriteValue(TEXT("column"), Value.Column);
			Writer->WriteValue(TEXT("length"), Value.Length);
			Writer->WriteObjectEnd();
		};
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("schema"), TEXT("DreamSkill.Audit.1"));
		Writer->WriteValue(TEXT("passed"), Passed() && (!bStrict || Problems.IsEmpty()));
		Writer->WriteValue(TEXT("strict"), bStrict);
		Writer->WriteValue(TEXT("cancelled"), bCancelled);
		Writer->WriteValue(TEXT("previewAssetsChecked"), bAssetsChecked);
		Writer->WriteValue(TEXT("fileCount"), Snapshot.Files.Num());
		Writer->WriteValue(TEXT("errorCount"), Errors());
		Writer->WriteValue(TEXT("warningCount"), Problems.Num() - Errors());
		Writer->WriteValue(TEXT("referenceCount"), Index.References.Num());
		TArray<FString> DraftFiles = Snapshot.Drafts.Array();
		DraftFiles.Sort();
		Strings(TEXT("unsaved"), DraftFiles);
		Strings(TEXT("manifests"), Manifests);
		Strings(TEXT("profiles"), Profiles);
		Strings(TEXT("caseFiles"), CaseFiles);
		Writer->WriteValue(TEXT("passedCases"), PassedCases);
		if (!ImpactFile.IsEmpty())
		{
			Writer->WriteValue(TEXT("changed"), ImpactFile);
			Strings(TEXT("affectedSets"), AffectedSets(ImpactFile));
		}
		Writer->WriteArrayStart(TEXT("sets"));
		for (const auto& Entry : Entries)
		{
			Writer->WriteObjectStart();
			Writer->WriteValue(TEXT("file"), Entry.File);
			Writer->WriteValue(TEXT("id"), Entry.Set);
			Writer->WriteValue(TEXT("compiled"), Entry.bValid);
			Writer->WriteValue(TEXT("fingerprint"), Entry.Fingerprint);
			Writer->WriteValue(TEXT("character"), Entry.Character);
			Writer->WriteValue(TEXT("backend"), Entry.Backend);
			Writer->WriteValue(TEXT("slots"), Entry.Slots);
			Writer->WriteValue(TEXT("actions"), Entry.Actions);
			Writer->WriteValue(TEXT("routes"), Entry.Routes);
			Writer->WriteValue(TEXT("passedCases"), Entry.PassedCases);
			Strings(TEXT("sources"), Entry.Sources);
			Strings(TEXT("runtimeBindings"), Entry.Bindings);
			Writer->WriteObjectEnd();
		}
		Writer->WriteArrayEnd();
		Writer->WriteArrayStart(TEXT("issues"));
		for (const auto& Problem : Problems)
		{
			Writer->WriteObjectStart();
			Writer->WriteValue(TEXT("severity"), Problem.bWarning ? TEXT("warning") : TEXT("error"));
			Writer->WriteValue(TEXT("code"), Problem.Code);
			Writer->WriteValue(TEXT("entry"), Problem.Entry);
			Writer->WriteValue(TEXT("file"), Problem.File);
			Writer->WriteValue(TEXT("line"), Problem.Line);
			Writer->WriteValue(TEXT("column"), Problem.Column);
			Writer->WriteValue(TEXT("message"), Problem.Message);
			Writer->WriteObjectEnd();
		}
		Writer->WriteArrayEnd();
		if (!Query.IsEmpty())
		{
			Writer->WriteValue(TEXT("query"), Query);
			Writer->WriteArrayStart(TEXT("references"));
			for (const auto& Match : Index.Find(Query == TEXT("*") ? FString() : Query))
			{
				Writer->WriteObjectStart();
				Writer->WriteValue(TEXT("symbol"), Match.Symbol);
				Writer->WriteValue(TEXT("kind"), Match.Kind);
				Writer->WriteValue(TEXT("set"), Match.Set);
				Writer->WriteValue(TEXT("declaration"), Match.bDefinition);
				Site(TEXT("definition"), Match.Definition);
				Site(TEXT("use"), Match.Use);
				Writer->WriteObjectEnd();
			}
			Writer->WriteArrayEnd();
		}
		Writer->WriteObjectEnd();
		Writer->Close();
		return Text;
	}
}
