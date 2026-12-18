// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillMaterialFX.h"
#include "Components/PoseableMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

FDreamSkillMaterialFX::~FDreamSkillMaterialFX() { Stop(); }

void FDreamSkillMaterialFX::Stop()
{
	if (auto* Mesh = Target.Get())
	{
		for (const FSlot& Slot : Slots)
		{
			if (Slot.Owned.IsValid() && Mesh->GetMaterial(Slot.Index) == Slot.Owned.Get())
			{
				Mesh->SetMaterial(Slot.Index, Slot.Original.Get());
			}
		}
	}
	Target.Reset();
	Replacement.Reset();
	Slots.Reset();
	Keys.Reset();
}

void FDreamSkillMaterialFX::Apply(UPoseableMeshComponent* Mesh, const TArray<FDreamSkillEffect>& Clips, int32 Ms,
	const TMap<FName, TObjectPtr<UObject>>& Assets)
{
	if (!IsValid(Mesh) || Clips.IsEmpty()) { Stop(); return; }

	UMaterialInterface* Base = nullptr;
	TArray<const FDreamSkillEffect*, TInlineAllocator<4>> Active;
	for (const auto& Clip : Clips)
	{
		if (Clip.Kind != EDreamSkillEffectKind::Material || Ms < Clip.StartMs || Ms >= Clip.EndMs) { continue; }
		// At most one replacement material per proxy. Other clips may animate that same material.
		if (!Clip.Asset.IsNone())
		{
			auto* Candidate = Cast<UMaterialInterface>(Assets.FindRef(Clip.Asset).Get());
			if (!IsValid(Candidate) || (Base && Base != Candidate)) { continue; }
			Base = Candidate;
		}
		Active.Add(&Clip);
	}
	if (Active.IsEmpty()) { Stop(); return; }
	bool bChanged = Mesh != Target.Get() || Base != Replacement.Get() || Keys.Num() != Active.Num();
	for (int32 I = 0; !bChanged && I < Active.Num(); ++I) { bChanged = Keys[I] != Active[I]->Id; }
	// Restore previous parameter values when any overlapping envelope finishes.
	if (bChanged)
	{
		Stop();
		Target = Mesh;
		Replacement = Base;
		for (const auto* Clip : Active) { Keys.Add(Clip->Id); }
		for (int32 I = 0; I < Mesh->GetNumMaterials(); ++I)
		{
			auto* Previous = Mesh->GetMaterial(I);
			auto* Parent = Base ? Base : Previous;
			if (!IsValid(Parent)) { continue; }
			auto* Existing = Cast<UMaterialInstanceDynamic>(Parent);
			if (Existing) { Parent = Existing->Parent.Get(); }
			if (!IsValid(Parent)) { continue; }
			auto* Local = UMaterialInstanceDynamic::Create(Parent, Mesh);
			if (!Local) { continue; }
			if (Existing) { Local->CopyInterpParameters(Existing); }
			auto& Slot = Slots.AddDefaulted_GetRef();
			Slot.Index = I;
			Slot.Original.Reset(Previous);
			Slot.Owned = Local;
			Mesh->SetMaterial(I, Local);
		}
	}
	for (const FSlot& Slot : Slots)
	{
		auto* Local = Slot.Owned.Get();
		if (!Local || Mesh->GetMaterial(Slot.Index) != Local) { continue; }
		for (const auto* Clip : Active)
		{
			const float Amplitude = Clip->Strength * Clip->Weight(Ms);
			float Scalar;
			FLinearColor Tint;
			if (Local->GetScalarParameterValue(FMaterialParameterInfo(Clip->Parameter), Scalar))
			{
				Local->SetScalarParameterValue(Clip->Parameter, Amplitude);
			}
			else if (Local->GetVectorParameterValue(FMaterialParameterInfo(Clip->Parameter), Tint))
			{
				Local->SetVectorParameterValue(Clip->Parameter, Clip->Color * Amplitude);
			}
		}
	}
}
