// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillScreenPass.h"
#include "GlobalShader.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RenderGraphBuilder.h"
#include "RHIStaticStates.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"

class FDreamSkillScreenPS final : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FDreamSkillScreenPS);
	SHADER_USE_PARAMETER_STRUCT(FDreamSkillScreenPS, FGlobalShader);

public:
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SkillScene)
		SHADER_PARAMETER_SAMPLER(SamplerState, SkillSampler)
		SHADER_PARAMETER(FVector2f, SkillInvExtent)
		SHADER_PARAMETER(FVector4f, SkillInputRect)
		SHADER_PARAMETER(FVector4f, SkillOutputRect)
		SHADER_PARAMETER(FVector4f, SkillRadial)
		SHADER_PARAMETER(FVector4f, SkillDistort)
		SHADER_PARAMETER(FVector4f, SkillKeep)
		SHADER_PARAMETER(FVector4f, SkillKeepTint)
		SHADER_PARAMETER(FVector4f, SkillImpactTint)
		SHADER_PARAMETER(float, SkillPhase)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
};

IMPLEMENT_GLOBAL_SHADER(FDreamSkillScreenPS, "/Plugin/DreamSkill/Private/DreamSkillScreenFX.usf", "MainPS", SF_Pixel);

FScreenPassTexture AddDreamSkillScreenPass(FRDGBuilder& GraphBuilder, const FSceneView& View,
	const FPostProcessMaterialInputs& Inputs, const FDreamSkillScreenPass& Sample)
{
	const FScreenPassTexture Input = FScreenPassTexture::CopyFromSlice(GraphBuilder,
		Inputs.GetInput(EPostProcessMaterialInput::SceneColor));
	FScreenPassRenderTarget Output = Inputs.OverrideOutput;
	if (!Output.IsValid())
	{
		Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Input, ERenderTargetLoadAction::ENoAction,
			TEXT("DreamSkill.Screen"));
	}

	auto Rect = [](const FIntRect& R) { return FVector4f(float(R.Min.X), float(R.Min.Y), float(R.Width()), float(R.Height())); };
	auto* Params = GraphBuilder.AllocParameters<FDreamSkillScreenPS::FParameters>();
	Params->SkillScene = Input.Texture;
	Params->SkillSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	Params->SkillInvExtent = FVector2f(1.f / Input.Texture->Desc.Extent.X, 1.f / Input.Texture->Desc.Extent.Y);
	Params->SkillInputRect = Rect(Input.ViewRect);
	Params->SkillOutputRect = Rect(Output.ViewRect);
	Params->SkillRadial = Sample.Radial;
	Params->SkillDistort = Sample.Distort;
	Params->SkillKeep = Sample.Keep;
	Params->SkillKeepTint = Sample.KeepTint;
	Params->SkillImpactTint = Sample.ImpactTint;
	Params->SkillPhase = Sample.Phase;
	Params->RenderTargets[0] = Output.GetRenderTargetBinding();

	TShaderMapRef<FDreamSkillScreenPS> Shader(GetGlobalShaderMap(View.GetFeatureLevel()));
	AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DreamSkill.Screen"), View,
		FScreenPassTextureViewport(Output), FScreenPassTextureViewport(Input), Shader, Params);
	return Output;
}
