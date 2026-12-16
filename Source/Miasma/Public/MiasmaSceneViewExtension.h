#pragma once
#include "CoreMinimal.h"
#include "MiasmaEmitterPreset.h"  
#include "SceneViewExtension.h"
#include "ScreenPass.h"
#include "Engine/TextureRenderTarget2D.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "MiasmaSettings.h"
#include "UObject/StrongObjectPtr.h"


class UTexture2D;
class FRHIGPUTextureReadback;


class FMiasmaSceneViewExtension : public FSceneViewExtensionBase
{
public:
	FMiasmaSceneViewExtension(const FAutoRegister& AutoRegister);

	virtual void SetupViewFamily(FSceneViewFamily& InViewFamily) override {}
	virtual void SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView) override;
	virtual void BeginRenderViewFamily(FSceneViewFamily& InViewFamily) override; 

	virtual void SubscribeToPostProcessingPass(
		EPostProcessingPass Pass,
		const FSceneView& InView,
		FPostProcessingPassDelegateArray& InOutPassCallbacks,
		bool bIsPassEnabled) override;

private:
	FScreenPassTexture PostProcessCallback_RenderThread(
		FRDGBuilder& GraphBuilder,
		const FSceneView& View,
		const FPostProcessMaterialInputs& Inputs);

	FScreenPassTexture DebugCallback_RenderThread(
	   FRDGBuilder& GraphBuilder, const FSceneView& View,
	   const FPostProcessMaterialInputs& Inputs);


	FRDGTextureRef PendingDebugTexture = nullptr;
	int32          PendingDebugMode    = 0;

	void EnsureTexturesLoaded();

	// Authored assets — game thread owns these, render thread reads GetResource().
	TStrongObjectPtr<UTexture2D> CubicNoiseTexture;
	TStrongObjectPtr<UTexture2D> DirtMaskTexture;
	TStrongObjectPtr<UTexture2D> DisplacementNoiseTexture;
	TStrongObjectPtr<UTexture2D> BlueNoiseTexture;

	TStrongObjectPtr<UTexture2D> SmokeAtlasTexture;

	TStrongObjectPtr<UTextureRenderTarget2D> BurnFlowRT;
	

	// Frame-to-frame history. Written by QueueTextureExtraction at the end of the callback.
	TRefCountPtr<IPooledRenderTarget> BlurTargetRT;
	TRefCountPtr<IPooledRenderTarget> PrevLinearDepthRT;

	TRefCountPtr<IPooledRenderTarget> ParticlePosRT;
	TRefCountPtr<IPooledRenderTarget> ParticleVelRT;
	TRefCountPtr<IPooledRenderTarget> VeilRT;
	TRefCountPtr<IPooledRenderTarget> DepthFrontRT;


	FMiasmaSettings ProjectDefaults_RT;

	void ReleaseAmbientHistory_RenderThread();


	TUniquePtr<FRHIGPUTextureReadback> FlowReadback;
	FIntPoint    FlowReadbackSize   = FIntPoint::ZeroValue;
	EPixelFormat FlowReadbackFormat = PF_Unknown;
};