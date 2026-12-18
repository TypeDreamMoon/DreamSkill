// Copyright DreamMoon. All Rights Reserved.

#include "DskLivePreview.h"
#include "DreamSkillComponent.h"
#include "DskPublish.h"
#include "DskTreeCompiler.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "EngineUtils.h"
#include "StateTree.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Editor
{
	bool ApplyToPIE(const Compiler::FCompiledSet& Draft, FString& Message)
	{
		auto Reject = [&](FString Reason) { Message = MoveTemp(Reason); return false; };
		UWorld* World = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		if (!IsValid(World) || World->WorldType != EWorldType::PIE || World->GetNetMode() != NM_Standalone)
		{
			return Reject(TEXT("Start a standalone PIE session before applying an in-memory revision."));
		}
		UDreamSkillComponent* Target = nullptr;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (GEditor->GetSelectedActors()->Num() && !GEditor->GetSelectedActors()->IsSelected(*It)) { continue; }
			TInlineComponentArray<UDreamSkillComponent*> Hosts(*It);
			for (auto* Host : Hosts)
			{
				if (!IsValid(Host) || !Host->MatchesSource(Draft.SetId, Draft.SourceFile)) { continue; }
				if (Target) { return Reject(TEXT("Multiple matching hosts. Select one actor in the PIE world.")); }
				Target = Host;
			}
		}
		if (!Target) { return Reject(TEXT("No matching equipped actor in the PIE selection. Check the original set path.")); }
		if (Target->Fingerprint() == Draft.Fingerprint) { return Reject(TEXT("The running set already uses this source.")); }
		if (Target->Revision() == MAX_int32 || Target->HasQueuedRevision())
		{
			return Reject(TEXT("Finish the pending revision or re-equip before submitting another draft."));
		}
		UDreamSkillSet* Candidate = nullptr;
		TArray<Compiler::FIssue> Issues;
		auto Failed = [&]() { return Reject(Issues.IsEmpty() ? FString(TEXT("Preview build failed.")) : Issues[0].Diagnostic.Message); };
		if (!Compiler::PublishSet(Draft, TEXT("/Game/DreamSkillPreview"), false, Candidate, Issues)) { return Failed(); }
		TStrongObjectPtr<UDreamSkillSet> Keep(Candidate);
		Candidate->Version = Target->Revision() + 1;
		for (const auto& Pair : Candidate->Skills) { Pair.Value->Definition.Version = Candidate->Version; }
		UStateTree* Tree = nullptr;
		if (Target->IsRouted() && !Compiler::BuildSkillTree(*Candidate, TEXT("/Game/DreamSkillPreview"), false, Tree, Issues))
		{
			return Failed();
		}
		TStrongObjectPtr<UStateTree> KeepTree(Tree);
		if (!Target->QueueRevision(*Candidate, Tree, Message)) { return false; }
		Message = FString::Printf(TEXT("%s v%d for %s in PIE (%s). No files written."), *Draft.SetId.ToString(),
			Candidate->Version, *Target->GetOwner()->GetName(), Target->HasQueuedRevision() ? TEXT("queued for Idle") : TEXT("active"));
		return true;
	}
}
