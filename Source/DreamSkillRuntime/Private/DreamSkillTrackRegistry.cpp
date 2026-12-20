// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillTrackRegistry.h"
#include "DreamSkillTrackRun.h"
#include "DreamSkillComponent.h"
#include "GameFramework/Actor.h"

struct FDreamSkillTrackEntry
{
	FDreamSkillTrackSchema Schema;
	FDreamSkillTrackCallbacks Callbacks;
	FGuid Token;
	TArray<TWeakPtr<FDreamSkillTrackRun>> Users;
	int32 Depth = 0;
	bool bClosing = false;

	bool Available()
	{
		if (bClosing || Depth) { return false; }
		TGuardValue<int32> Guard(Depth, Depth + 1);
		return !Callbacks.IsAvailable || Callbacks.IsAvailable();
	}
};

namespace UE::DreamSkill::Tracks
{
	using FTrackKey = TPair<FName, int32>;
	static uint64 Number = 1;

	static TMap<FTrackKey, TSharedPtr<FDreamSkillTrackEntry>>& Entries()
	{
		static TMap<FTrackKey, TSharedPtr<FDreamSkillTrackEntry>> Map;
		return Map;
	}

	static TSharedPtr<FDreamSkillTrackEntry> Resolve(FName Type, int32 Version)
	{
		if (!IsInGameThread()) { return {}; }
		auto Entry = Entries().FindRef(FTrackKey(Type, Version));
		return Entry && Entry->Available() ? Entry : nullptr;
	}
}

FGuid FDreamSkillTrackRegistry::Register(const FDreamSkillTrackSchema& Schema, FDreamSkillTrackCallbacks Callbacks, FString& Error)
{
	using namespace UE::DreamSkill::Tracks;
	Error.Reset();
	if (!IsInGameThread() || !Callbacks.OnBegin || (Schema.bPreview && !Callbacks.OnPreview))
	{
		Error = TEXT("Expected game-thread registration with a begin handler and any advertised preview."); return {};
	}
	if (!Schema.Validate(Error)) { return {}; }
	const FTrackKey Key(Schema.Type, Schema.Version);
	if (Entries().Contains(Key)) { Error = TEXT("The track type and version are already registered."); return {}; }
	auto Entry = MakeShared<FDreamSkillTrackEntry>();
	Entry->Schema = Schema;
	Entry->Token = FGuid::NewGuid();
	Entry->Callbacks = MoveTemp(Callbacks);
	Entries().Add(Key, Entry);
	++Number;
	return Entry->Token;
}

bool FDreamSkillTrackRegistry::Unregister(FGuid Token)
{
	using namespace UE::DreamSkill::Tracks;
	if (!Token.IsValid() || !IsInGameThread()) { return false; }
	TSharedPtr<FDreamSkillTrackEntry> Entry;
	for (const auto& Pair : Entries()) { if (Pair.Value->Token == Token) { Entry = Pair.Value; break; } }
	if (!Entry || Entry->Depth || Entry->bClosing) { return false; }
	Entry->bClosing = true;
	++Number;
	// Withdraw discovery first. Keep callbacks alive just long enough to close entered intervals.
	auto Users = MoveTemp(Entry->Users);
	for (auto& User : Users) { if (const auto Live = User.Pin()) { Live->Revoked(Token); } }
	Entries().Remove(FTrackKey(Entry->Schema.Type, Entry->Schema.Version));
	Entry->Callbacks = {};
	return true;
}

bool FDreamSkillTrackRegistry::Find(FName Type, int32 Version, FDreamSkillTrackSchema& Out)
{
	const auto Entry = UE::DreamSkill::Tracks::Resolve(Type, Version);
	if (!Entry) { return false; }
	Out = Entry->Schema;
	return true;
}

TArray<FDreamSkillTrackSchema> FDreamSkillTrackRegistry::List()
{
	TArray<FDreamSkillTrackSchema> Result;
	if (!IsInGameThread()) { return Result; }
	TArray<TSharedPtr<FDreamSkillTrackEntry>> Snapshot;
	UE::DreamSkill::Tracks::Entries().GenerateValueArray(Snapshot);
	for (const auto& Entry : Snapshot) { if (Entry->Available()) { Result.Add(Entry->Schema); } }
	Result.Sort([](const auto& A, const auto& B) { return A.Type == B.Type ? A.Version < B.Version : A.Type.LexicalLess(B.Type); });
	return Result;
}

uint64 FDreamSkillTrackRegistry::Revision() { return IsInGameThread() ? UE::DreamSkill::Tracks::Number : 0; }

bool FDreamSkillTrackRegistry::Preview(const FDreamSkillTrack& Track, int32 TimeMs, FString& Result)
{
	Result.Reset();
	const auto Entry = UE::DreamSkill::Tracks::Resolve(Track.Type, Track.Version);
	if (!Entry || !Entry->Schema.bPreview || !Entry->Callbacks.OnPreview || TimeMs < Track.StartMs ||
		TimeMs >= Track.EndMs || !Entry->Schema.Matches(Track) || !Track.Validate(MAX_int32, Result)) { return false; }
	TGuardValue<int32> Guard(Entry->Depth, Entry->Depth + 1);
	Result = Entry->Callbacks.OnPreview(Track, TimeMs);
	return true;
}

FName FDreamSkillTrackRun::Prepare(UDreamSkillComponent& Component, const FDreamSkillRequest& Request)
{
	Host = &Component;
	Handle = Request.Handle;
	for (const auto& Track : Request.Action()->Tracks)
	{
		auto Entry = UE::DreamSkill::Tracks::Resolve(Track.Type, Track.Version);
		if (!Entry || !Entry->Schema.Matches(Track))
		{
			if (!Track.bOptional) { return Entry ? TEXT("IncompatibleTrack") : TEXT("MissingTrack"); }
			continue;
		}
		auto& Bound = Clips.AddDefaulted_GetRef();
		Bound.Provider = Entry;
		Bound.Token = Entry->Token;
		Bound.Context.Owner = Component.GetOwner();
		Bound.Context.ExecutionId = Handle.ExecutionId;
		Bound.Context.Generation = int32(Handle.Generation);
		Bound.Context.Slot = Request.Slot;
		Bound.Context.Action = Handle.ActionId;
		Bound.Context.Track = Track;
		Entry->Users.RemoveAllSwap([](const auto& User) { return !User.IsValid(); });
		Entry->Users.AddUnique(AsShared());
	}
	return NAME_None;
}

bool FDreamSkillTrackRun::Valid() const
{
	if (bInvalid || bStopped) { return false; }
	for (const auto& Bound : Clips)
	{
		if (Bound.bEnded || Bound.Context.Track.bOptional) { continue; }
		const auto Entry = Bound.Provider.Pin();
		if (!Entry || !Entry->Available()) { return false; }
	}
	return true;
}

void FDreamSkillTrackRun::End(FBound& Bound, int32 Ms, bool bCancelled)
{
	if (Bound.bEnded) { return; }
	Bound.bEnded = true;
	if (!Bound.bBegan) { return; }
	auto Entry = Bound.Provider.Pin();
	if (!Entry || !Entry->Callbacks.OnEnd) { return; }
	TGuardValue<int32> Guard(Entry->Depth, Entry->Depth + 1);
	Bound.Context.TimeMs = Ms;
	Bound.Context.bCancelled = bCancelled;
	Entry->Callbacks.OnEnd(Bound.Context);
}

void FDreamSkillTrackRun::Revoked(FGuid Token)
{
	if (bStopped) { return; }
	for (auto& Bound : Clips)
	{
		if (Bound.Token != Token || Bound.bEnded) { continue; }
		if (!Bound.Context.Track.bOptional) { bInvalid = true; }
		End(Bound, Last, true);
	}
	if (bInvalid)
	{
		auto* Component = Host.Get();
		if (!Component || Component->bBusy) { return; }
		if (Component->Pending && Component->Pending->Tracks.Get() == this)
		{
			UDreamSkillComponent::FScope Guard(*Component);
			Component->AbortPending();
		}
		else if (Component->Current() == Handle) { Component->Stop(Handle, true); }
	}
}

bool FDreamSkillTrackRun::Advance(int32 Ms)
{
	if (Ms < Last || !Valid()) { return false; }
	if (Ms == Last) { return true; }
	// A large step may cross multiple complete intervals. Exit before entering at a shared boundary.
	struct FEdge { int32 At, Index; bool bEnter; };
	TArray<FEdge, TInlineAllocator<8>> Crossings;
	for (int32 I = 0; I < Clips.Num(); ++I)
	{
		const auto& Bound = Clips[I];
		if (Bound.bEnded) { continue; }
		const auto& Track = Bound.Context.Track;
		if (!Bound.bBegan && Track.StartMs <= Ms) { Crossings.Add({Track.StartMs, I, true}); }
		if (Track.EndMs <= Ms) { Crossings.Add({Track.EndMs, I, false}); }
	}
	Crossings.Sort([](const FEdge& A, const FEdge& B)
	{
		if (A.At != B.At) { return A.At < B.At; }
		return A.bEnter != B.bEnter ? !A.bEnter : A.Index < B.Index;
	});
	auto Alive = [this]()
	{
		auto* Owner = Host.Get();
		return Owner && !bStopped && !bInvalid && !Owner->bResetRequested && !Owner->DeferredEnd.IsSet() && !Owner->bPairAbort;
	};
	for (const auto& Edge : Crossings)
	{
		auto& Bound = Clips[Edge.Index];
		if (Bound.bEnded) { continue; }
		Last = Edge.At;
		if (!Edge.bEnter) { End(Bound, Edge.At, false); }
		else if (auto Entry = Bound.Provider.Pin(); Entry && Entry->Available())
		{
			Bound.Context.TimeMs = Edge.At;
			Bound.bBegan = true;
			TGuardValue<int32> Guard(Entry->Depth, Entry->Depth + 1);
			Entry->Callbacks.OnBegin(Bound.Context);
		}
		else if (Bound.Context.Track.bOptional) { Bound.bEnded = true; }
		else { return false; }
		if (!Alive()) { return false; }
	}
	Last = Ms;
	for (auto& Bound : Clips)
	{
		if (!Bound.bBegan || Bound.bEnded) { continue; }
		auto Entry = Bound.Provider.Pin();
		if (!Entry || !Entry->Available())
		{
			if (!Bound.Context.Track.bOptional) { return false; }
			End(Bound, Ms, true);
			continue;
		}
		Bound.Context.TimeMs = Ms;
		TGuardValue<int32> Guard(Entry->Depth, Entry->Depth + 1);
		if (Entry->Callbacks.OnSample) { Entry->Callbacks.OnSample(Bound.Context); }
		if (!Alive()) { return false; }
	}
	return true;
}

void FDreamSkillTrackRun::Finish(bool bCancelled)
{
	if (bStopped) { return; }
	bStopped = true;
	for (auto& Bound : Clips) { End(Bound, Last, bCancelled); }
}
