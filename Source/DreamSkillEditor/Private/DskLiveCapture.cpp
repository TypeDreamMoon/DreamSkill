// Copyright DreamMoon. All Rights Reserved.

#include "DskLiveCapture.h"
#include "DreamSkillAnimator.h"
#include "DreamSkillPresentationComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonWriter.h"
#include "UObject/UObjectIterator.h"

namespace UE::DreamSkill::Editor
{
	namespace Live
	{
		static FString Describe(const FDreamSkillActionHandle& H)
		{
			return FString::Printf(TEXT("%s g%u %s"), *H.ActionId.ToString(), H.Generation, *H.ExecutionId.ToString());
		}

		static const TCHAR* Result(EDreamSkillResult R)
		{
			switch (R)
			{
			case EDreamSkillResult::CommittedRunning: return TEXT("CommittedRunning");
			case EDreamSkillResult::CommittedFinished: return TEXT("CommittedFinished");
			case EDreamSkillResult::RejectedAlive: return TEXT("RejectedAlive");
			case EDreamSkillResult::RejectedStopped: return TEXT("RejectedStopped");
			case EDreamSkillResult::Pending: return TEXT("Pending");
			default: return TEXT("Faulted");
			}
		}

		static FString Name(const UDreamSkillComponent& H)
		{
			return FString::Printf(TEXT("%s   %s   %s"), *H.GetWorld()->GetName(), *H.GetOwner()->GetName(), *H.GetName());
		}

		static FString State(const FDreamSkillSnapshot& S)
		{
			if (S.Handle.ExecutionId.IsValid()) { return S.Slot.ToString() + TEXT(".") + S.Handle.ActionId.ToString(); }
			return S.bRecovering ? TEXT("Recover") : TEXT("Idle");
		}
	}

	FString FLiveEvent::Line() const
	{
		return FString::Printf(TEXT("%lld ms   %s +%d   %s   %s"), GameMs, *Action, LocalMs, *Kind, *Detail);
	}

	bool FLiveCapture::Available(const UDreamSkillComponent* H)
	{
		if (!IsValid(H) || !H->IsRegistered() || !IsValid(H->DebugBackend())) { return false; }
		const UWorld* World = H->GetWorld();
		return IsValid(World) && World->WorldType == EWorldType::PIE && !World->bIsTearingDown
			&& World->GetNetMode() != NM_Client && IsValid(H->GetOwner())
			&& !H->GetOwner()->IsActorBeingDestroyed() && H->GetOwner()->HasAuthority();
	}

	TArray<TWeakObjectPtr<UDreamSkillComponent>> FLiveCapture::Choices()
	{
		TArray<TWeakObjectPtr<UDreamSkillComponent>> Found;
		for (TObjectIterator<UDreamSkillComponent> It; It; ++It)
		{
			if (Available(*It)) { Found.Add(*It); }
		}
		Found.Sort([](const auto& A, const auto& B) { return A->GetPathName() < B->GetPathName(); });
		return Found;
	}

	bool FLiveCapture::Attach(UDreamSkillComponent* H)
	{
		if (!Available(H)) { return false; }
		Detach();
		Clear();
		bFrozen = false;
		Host = H;
		Identity = Live::Name(*H);
		Revision = H->Fingerprint();
		H->OnDebugEvent.AddSP(this, &FLiveCapture::Probe);
		H->OnDecision.AddSP(this, &FLiveCapture::Decision);
		H->OnActionEntered.AddSP(this, &FLiveCapture::Start);
		H->OnFinished.AddSP(this, &FLiveCapture::Finish);
		H->OnMarker.AddSP(this, &FLiveCapture::Marker);
		Poll();
		return true;
	}

	void FLiveCapture::Observe(UDreamSkillRouter* NextRouter, UDreamSkillCombatComponent* NextDriver)
	{
		if (Router.Get() != NextRouter)
		{
			if (auto* Old = Router.Get())
			{
				Old->OnDebugInput.RemoveAll(this);
				Old->OnDebugRoute.RemoveAll(this);
				Old->OnDebugFilter.RemoveAll(this);
				Old->OnDebugStep.RemoveAll(this);
			}
			Router = NextRouter;
			if (NextRouter)
			{
				NextRouter->OnDebugInput.AddSP(this, &FLiveCapture::Input);
				NextRouter->OnDebugRoute.AddSP(this, &FLiveCapture::Route);
				NextRouter->OnDebugFilter.AddSP(this, &FLiveCapture::Filtered);
				NextRouter->OnDebugStep.AddSP(this, &FLiveCapture::Step);
			}
		}
		if (Driver.Get() != NextDriver)
		{
			if (auto* Old = Driver.Get())
			{
				Old->OnImpact.RemoveAll(this);
				Old->OnFault.RemoveAll(this);
			}
			Driver = NextDriver;
			if (NextDriver)
			{
				NextDriver->OnImpact.AddSP(this, &FLiveCapture::Impact);
				NextDriver->OnFault.AddSP(this, &FLiveCapture::Fault);
			}
		}
	}

	FLiveCapture::~FLiveCapture() { Detach(); }

	void FLiveCapture::Detach()
	{
		Observe(nullptr, nullptr);
		if (auto* H = Host.Get())
		{
			H->OnDebugEvent.RemoveAll(this);
			H->OnDecision.RemoveAll(this);
			H->OnActionEntered.RemoveAll(this);
			H->OnFinished.RemoveAll(this);
			H->OnMarker.RemoveAll(this);
		}
		Host.Reset();
	}

	void FLiveCapture::Clear()
	{
		Events.Reset();
		Rounds.Reset();
		Grants.Reset();
		Queued.Reset();
		Summary.Reset();
		Dropped = 0;
		bApproximate = false;
		++Changed;
	}

	void FLiveCapture::Freeze(bool bInFrozen)
	{
		if (bFrozen == bInFrozen) { return; }
		bFrozen = bInFrozen;
		if (!bFrozen)
		{
			Queued.Reset();
			Grants.Reset();
			bApproximate = true;
			Add(TEXT("恢复"), TEXT("捕获有间隔"));
			Poll();
		}
	}

	void FLiveCapture::Add(FString Kind, FString Detail, bool bWarning)
	{
		if (bFrozen || !Connected()) { return; }
		const auto S = Host->Snapshot();
		if (Events.Num() >= 512)
		{
			Events.RemoveAt(0, 32, EAllowShrinking::No);
			Dropped += 32;
		}
		Detail.LeftInline(4096);
		Events.Add(MakeShared<FLiveEvent>(FLiveEvent{ FMath::RoundToInt64(Host->GetWorld()->GetTimeSeconds() * 1000.0),
			S.LocalMs, Live::State(S), MoveTemp(Kind), MoveTemp(Detail), bWarning }));
		++Changed;
	}

	void FLiveCapture::Probe(FName Kind, FName Name, FName Reason)
	{
		if (bFrozen) { return; }
		if (Kind == TEXT("Grant") && Grants.Len() < 2048) { Grants += TEXT(" Grant=") + Name.ToString(); }
		Add(Kind.ToString(), Name.ToString() + (Reason.IsNone() ? FString() : TEXT(" · ") + Reason.ToString()),
			!Reason.IsNone() && Reason != TEXT("Buffered"));
	}

	void FLiveCapture::Decision(FGuid Id, FDreamSkillActionHandle Handle, FDreamSkillReply Reply)
	{
		Add(TEXT("决策"), FString::Printf(TEXT("%s %s %s request=%s"), Live::Result(Reply.Result),
			*Reply.Reason.ToString(), *Live::Describe(Handle), *Id.ToString()), !Reply.Committed());
	}

	void FLiveCapture::Start(FDreamSkillActionHandle H) { Add(TEXT("进入"), Live::Describe(H)); }
	void FLiveCapture::Finish(FDreamSkillActionHandle H) { Add(TEXT("结束"), Live::Describe(H)); }
	void FLiveCapture::Marker(FDreamSkillActionHandle H, FName Name, int32 Ms)
	{
		Add(TEXT("标记"), FString::Printf(TEXT("%s @%d %s"), *Name.ToString(), Ms, *Live::Describe(H)));
	}

	void FLiveCapture::Impact(const FDreamSkillImpact& Hit)
	{
		Add(TEXT("命中"), FString::Printf(TEXT("%s.%s → %s  %s power=%g @%.2f ms %s %s"), *Hit.Skill.ToString(),
			*Hit.Hit.ToString(), *GetNameSafe(Hit.Target.Get()), *Hit.Effect.ToString(), Hit.Power, Hit.AtMs,
			*Hit.Point.ToString(), *Live::Describe(Hit.Handle)));
	}

	void FLiveCapture::Fault(FDreamSkillActionHandle H, FName Reason)
	{
		Add(TEXT("战斗故障"), Reason.ToString() + TEXT(" ") + Live::Describe(H), true);
	}

	void FLiveCapture::Route(const FDreamSkillRouteTrace& R)
	{
		Add(TEXT("路由"), FString::Printf(TEXT("#%llu %s @%lld → %lld  %s → %s  %s %s  %s %s  leaf=%s candidates=%d consumed=%d fallback=%d %s:%d"),
			R.CommandId, *R.Trigger.ToString(), R.InputAt, R.Now, *R.From.ToString(), *R.To.ToString(),
			*R.Edge.ToString(), *R.Window.ToString(), Live::Result(R.Result), *R.Reason.ToString(),
			*R.Leaf.ToString(), R.Candidates, int32(R.bConsumed), int32(R.bFallback), *R.SourceFile, R.SourceLine), !R.Reason.IsNone());
	}

	void FLiveCapture::Filtered(const FString& Detail) { Add(TEXT("候选未通过"), Detail, true); }

	void FLiveCapture::Input(FName Trigger, int64 At, uint64 Id)
	{
		if (bFrozen) { return; }
		Add(Id ? TEXT("输入") : TEXT("输入拒绝"), FString::Printf(TEXT("#%llu %s @%lld"), Id, *Trigger.ToString(), At), !Id);
		if (Id && Queued.Num() < 256) { Queued.Emplace(At, Trigger); }
		else if (Id) { bApproximate = true; }
	}

	void FLiveCapture::Step(int64 Now, const FDreamSkillContext& Context)
	{
		if (bFrozen) { return; }
		if (Rounds.Num() >= 1024)
		{
			Rounds.RemoveAt(0, 128, EAllowShrinking::No);
			bApproximate = true;
		}
		FString Line = FString::Printf(TEXT("%lld"), Now);
		for (const auto& Entry : Queued)
		{
			Line += TEXT(" ") + Entry.Value.ToString();
			bApproximate |= Entry.Key != Now;
		}
		Queued.Reset();
		Line += Grants;
		Grants.Reset();
		if (Context.DistanceCm >= 0) { Line += TEXT(" Distance=") + FString::SanitizeFloat(Context.DistanceCm); }
		for (FName Tag : Context.Tags) { Line += TEXT(" Tag=") + Tag.ToString(); }
		Rounds.Add(MoveTemp(Line));
	}

	FString FLiveCapture::Replay() const { return FString::Join(Rounds, TEXT("\n")); }

	void FLiveCapture::Poll()
	{
		if (!Connected()) { Detach(); return; }
		auto* H = Host.Get();
		Observe(Cast<UDreamSkillRouter>(H->DebugRouter()), Cast<UDreamSkillCombatComponent>(H->Combat()));
		if (bFrozen) { return; }

		const auto S = H->Snapshot();
		FString Value = FString::Printf(TEXT("%s v%d · %s · %s  %d ms · g%u  %s%s"),
			*H->DebugSet().ToString(), H->Revision(), *H->DebugBackend()->Kind().ToString(), *Live::State(S), S.LocalMs, S.Handle.Generation,
			S.PendingId.IsValid() ? TEXT("等待决策 ") : TEXT(""), H->HasQueuedRevision() ? TEXT("待换版") : TEXT(""));
		Value += TEXT("\n开放窗口  ");
		Value += S.OpenWindows.IsEmpty() ? TEXT("—") : FString::JoinBy(S.OpenWindows, TEXT("  "), [](FName N) { return N.ToString(); });
		if (const auto* R = Router.Get())
		{
			Value += FString::Printf(TEXT("\n路由 %s · StateTree %s / %s · 输入缓存 %d"),
				*R->State().ToString(), *R->Observed().ToString(), *R->Leaf().ToString(), R->DebugBuffer().Num());
			for (const auto& C : R->DebugBuffer())
			{
				Value += FString::Printf(TEXT("  #%llu %s@%lld"), C.Id, *C.Trigger.ToString(), C.At);
			}
			if (!R->LastError().IsEmpty()) { Value += TEXT("  ") + R->LastError(); }
		}
		else { Value += TEXT("\n未接入原生路由，显示宿主和项目事件"); }
		TMap<FName, float> Balances;
		TArray<FName> Tags;
		H->DebugBackend()->DebugValues(Balances, Tags);
		if (H->ReadDebugResources) { H->ReadDebugResources(Balances); }
		if (!Balances.IsEmpty())
		{
			Value += TEXT("\n资源");
			for (const auto& Pair : Balances) { Value += FString::Printf(TEXT("  %s %g"), *Pair.Key.ToString(), Pair.Value); }
		}
		if (!Tags.IsEmpty()) { Value += TEXT("\nTags  ") + FString::JoinBy(Tags, TEXT("  "), [](FName N) { return N.ToString(); }); }
		if (const auto* Animator = Cast<UDreamSkillAnimator>(H->DebugAnimation()))
		{
			for (const auto& Layer : Animator->Samples())
			{
				Value += FString::Printf(TEXT("\nMontage %s  %.1f ms · phase %.3f · weight %.2f"),
					*Layer.Channel.ToString(), Layer.Position * 1000., Layer.Phase, Layer.Weight);
			}
			if (!Animator->LastError().IsEmpty()) { Value += TEXT("\n动画  ") + Animator->LastError(); }
		}
		if (const auto* Show = Cast<UDreamSkillPresentationComponent>(H->DebugPresentation()))
		{
			Value += FString::Printf(TEXT("\n演出 %s · 导演 %s · 缺失 %d"), Show->IsRestoring() ? TEXT("回场") :
				(Show->IsPlaying() ? TEXT("播放中") : TEXT("空闲")), *GetNameSafe(Show->Director()), Show->MissingAssets());
		}
		if (const auto* Combat = Driver.Get())
		{
			const auto& Stats = Combat->Stats();
			Value += FString::Printf(TEXT("\n判定采样 %d · 确认 %d · 拒绝 %d · 弹体 %d  %s"),
				Stats.Samples, Stats.Confirmed, Stats.Denied, Stats.Spawned, *Combat->LastError());
		}
		if (H->Fingerprint() != Revision)
		{
			Revision = H->Fingerprint();
			Add(TEXT("版本变化"), Revision);
			bApproximate = true;
		}
		Value.LeftInline(4096);
		if (Value != Summary)
		{
			Summary = MoveTemp(Value);
			Add(TEXT("采样"), Summary);
		}
	}

	FString FLiveCapture::Json() const
	{
		FString Out;
		auto Writer = TJsonWriterFactory<>::Create(&Out);
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("schema"), TEXT("DreamSkill.PIE.1"));
		Writer->WriteValue(TEXT("host"), Identity);
		Writer->WriteValue(TEXT("latestFingerprint"), Revision);
		Writer->WriteValue(TEXT("snapshot"), Summary);
		Writer->WriteValue(TEXT("droppedEvents"), Dropped);
		Writer->WriteValue(TEXT("replayScope"), TEXT("Router steps only. No world, effects, backend, tags outside context or custom guards."));
		Writer->WriteValue(TEXT("inputGapsOrRetiming"), bApproximate);
		Writer->WriteValue(TEXT("inputScript"), Replay());
		Writer->WriteArrayStart(TEXT("events"));
		for (const auto& Item : Events)
		{
			const auto& Event = *Item;
			Writer->WriteObjectStart();
			Writer->WriteValue(TEXT("gameMs"), Event.GameMs);
			Writer->WriteValue(TEXT("localMs"), Event.LocalMs);
			Writer->WriteValue(TEXT("action"), Event.Action);
			Writer->WriteValue(TEXT("kind"), Event.Kind);
			Writer->WriteValue(TEXT("detail"), Event.Detail);
			Writer->WriteValue(TEXT("warning"), Event.bWarning);
			Writer->WriteObjectEnd();
		}
		Writer->WriteArrayEnd();
		Writer->WriteObjectEnd();
		Writer->Close();
		return Out;
	}

	bool FLiveCapture::Export(FString& Path) const
	{
		Path.Reset();
		if (Events.IsEmpty()) { return false; }
		const FString Folder = FPaths::ProjectSavedDir() / TEXT("DreamSkill/Captures");
		if (!IFileManager::Get().MakeDirectory(*Folder, true)) { return false; }
		Path = FPaths::ConvertRelativePathToFull(Folder / (FGuid::NewGuid().ToString() + TEXT(".json")));
		return FFileHelper::SaveStringToFile(Json(), *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
			&IFileManager::Get(), FILEWRITE_NoReplaceExisting);
	}
}
