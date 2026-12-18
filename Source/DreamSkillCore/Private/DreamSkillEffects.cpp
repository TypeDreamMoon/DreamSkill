// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillEffects.h"
#include "DreamSkillDefinition.h"
#include "DreamSkillIdentifier.h"

float FDreamSkillEffect::Weight(int32 TimeMs) const
{
	if (TimeMs < StartMs || TimeMs >= EndMs) { return 0.f; }
	const float In = FadeInMs > 0 ? float(int64(TimeMs) - StartMs) / FadeInMs : 1.f;
	const float Out = FadeOutMs > 0 ? float(int64(EndMs) - TimeMs) / FadeOutMs : 1.f;
	return FMath::Min3(1.f, In, Out);
}

bool FDreamSkillEffect::Validate(const FDreamSkillAction& Action, FString& Error, FName* OutField) const
{
	using UE::DreamSkill::Definition::IsIdentifier;
	using EKind = EDreamSkillEffectKind;
	using ELayer = EDreamSkillEffectLayer;
	Error.Reset();
	if (OutField) { *OutField = NAME_None; }
	auto Reject = [&](FName Field, const TCHAR* Reason)
	{
		if (OutField) { *OutField = Field; }
		Error = TEXT("Effects.") + Id.ToString() + TEXT(".") + Field.ToString() + TEXT(": ") + Reason;
		return false;
	};
	if (!IsIdentifier(Id.ToString())) { return Reject(TEXT("Id"), TEXT("Expected a named effect.")); }
	if (!Action.View.bEnabled || Action.bInstant || Action.Pair.bEnabled) { return Reject(TEXT("View"), TEXT("Expected a timed viewer action.")); }
	if (Kind > EKind::Music) { return Reject(TEXT("Kind"), TEXT("Unknown effect kind.")); }
	if (Layer > ELayer::Both) { return Reject(TEXT("Layer"), TEXT("Unknown effect layer.")); }
	if (Layer == ELayer::Realm && !Action.Space.bEnabled) { return Reject(TEXT("Layer"), TEXT("Realm requires Space.")); }
	if (Kind == EKind::Material && Layer != ELayer::Realm) { return Reject(TEXT("Layer"), TEXT("Material requires a Realm proxy.")); }
	const bool bNeedsAsset = Kind == EKind::Niagara || Kind == EKind::Sound || Kind == EKind::Music;
	if ((bNeedsAsset || !Asset.IsNone()) && !IsIdentifier(Asset.ToString())) { return Reject(TEXT("Asset"), TEXT("Expected an asset binding name.")); }
	const bool bNeedsRole = Kind == EKind::Niagara || Kind == EKind::Material || Kind == EKind::Light;
	if ((bNeedsRole || !Role.IsNone()) && !IsIdentifier(Role.ToString())) { return Reject(TEXT("Role"), TEXT("Expected an actor role name.")); }
	if ((Layer == ELayer::Realm || (Layer == ELayer::Both && bNeedsRole && Action.Space.bEnabled)) && !Role.IsNone() && Role != TEXT("Self") && Role != Action.Space.Role)
	{
		return Reject(TEXT("Role"), TEXT("Realm can bind only Self or Space.Role."));
	}
	if (!Socket.IsNone() && !IsIdentifier(Socket.ToString())) { return Reject(TEXT("Socket"), TEXT("Expected a socket name.")); }
	if ((Kind == EKind::Material || !Parameter.IsNone()) && !IsIdentifier(Parameter.ToString()))
	{
		return Reject(TEXT("Parameter"), TEXT("Expected a parameter name."));
	}
	if (Kind == EKind::Screen && !Parameter.IsNone() && Parameter != TEXT("Impact") && Parameter != TEXT("Radial")
		&& Parameter != TEXT("Distort") && Parameter != TEXT("KeepColor"))
	{
		return Reject(TEXT("Parameter"), TEXT("Expected Impact, Radial, Distort or KeepColor."));
	}
	if (Kind == EKind::Light && !Parameter.IsNone() && Parameter != TEXT("Point") && Parameter != TEXT("Spot") && Parameter != TEXT("Rim") && Parameter != TEXT("Environment"))
	{
		return Reject(TEXT("Parameter"), TEXT("Expected Point, Spot, Rim or Environment."));
	}
	// The viewer clips realm visibility at handoff. Preserve authored times for envelope sampling.
	if (Kind == EKind::Light && Parameter == TEXT("Environment") && Layer != ELayer::Realm)
	{
		return Reject(TEXT("Layer"), TEXT("Environment grading requires a private Realm camera."));
	}
	if (StartMs < 0 || StartMs >= Action.View.RecoverMs) { return Reject(TEXT("Start"), TEXT("Expected 0 <= Start < View.Recover.")); }
	if (EndMs <= StartMs || EndMs > Action.View.RecoverMs) { return Reject(TEXT("End"), TEXT("Expected Start < End <= View.Recover.")); }
	if (FadeInMs < 0 || FadeInMs > EndMs - StartMs) { return Reject(TEXT("FadeIn"), TEXT("Fade must fit within the effect.")); }
	if (FadeOutMs < 0 || FadeOutMs > EndMs - StartMs - FadeInMs) { return Reject(TEXT("FadeOut"), TEXT("Both fades must fit within the effect.")); }
	const float MaxStrength = Kind == EKind::Light ? 1000000.f : 100.f;
	if (!FMath::IsFinite(Strength) || Strength < 0.f || Strength > MaxStrength)
	{
		return Reject(TEXT("Strength"), Kind == EKind::Light ? TEXT("Expected 0..1000000.") : TEXT("Expected 0..100."));
	}
	if (!FMath::IsFinite(Radius) || Radius <= 0.f || Radius > 1000000.f) { return Reject(TEXT("Radius"), TEXT("Expected (0, 1000000] cm.")); }
	if (!FMath::IsFinite(Rate) || Rate <= 0.f || Rate > 16.f) { return Reject(TEXT("Rate"), TEXT("Expected a playback rate in (0, 16].")); }
	if (Offset.ContainsNaN() || Offset.GetAbsMax() > 1000000.) { return Reject(TEXT("Offset"), TEXT("Expected coordinates within +/-1000000 cm.")); }
	for (float Channel : { Color.R, Color.G, Color.B, Color.A })
	{
		if (!FMath::IsFinite(Channel) || Channel < 0.f || Channel > 16.f) { return Reject(TEXT("Color"), TEXT("Expected linear color channels in [0, 16].")); }
	}
	return true;
}
