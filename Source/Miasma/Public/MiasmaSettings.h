// MiasmaSettings.h

#pragma once

#include "CoreMinimal.h"
#include "MiasmaSettings.generated.h"

namespace Miasma
{
	/** The sim works in metres; UE works in centimetres. */
	static constexpr float MetresToCm = 100.0f;

	/** Flow magnitude that maps to 1.0 in the artist-facing settings.
	 *  The second passive-effect emitter uses 1/2.5 of it. */
	static constexpr float ReferenceQuadMag = 2500.f;

	/** SmearDarkenLength is authored in pixels at this width. */
	static constexpr float SmearReferenceWidth = 2560.0f;

	/** EvaporateSpeed is a per-frame fraction at this rate. Not a setting. */
	static constexpr float ReferenceFrameRate = 60.0f;

	static constexpr int32 ParticleRTWidth = 512;
	static constexpr int32 ParticleRTRows  = 4;
}

UENUM(BlueprintType)
enum class EMiasmaDarknessSource : uint8
{
	Scene           UMETA(DisplayName = "Scene Darkness",
						  ToolTip = "Miasma appears wherever the scene is dark."),
	SceneAndStencil UMETA(DisplayName = "Scene Darkness + Stencil",
						  ToolTip = "Scene darkness, plus pixels with the Darkness Stencil Value always count as dark."),
	StencilOnly     UMETA(DisplayName = "Stencil Only",
						  ToolTip = "Only pixels with the Darkness Stencil Value count as dark."),
};

USTRUCT(BlueprintType)
struct MIASMA_API FMiasmaSettings
{
	GENERATED_BODY()

	// ---- Darkness -----------------------------------------------------------

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_DarknessLumaCutoff : 1;

	/** Scene brightness at which a pixel stops counting as dark. Darkness ramps linearly from
	 *  black (fully dark) to this luminance (fully lit). Raise it to let the Miasma appear in
	 *  brighter areas.
	 *  Default: 0.333. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness",
	          meta = (EditCondition = "bOverride_DarknessLumaCutoff",
	                  ClampMin = "0.01", UIMin = "0.05", UIMax = "1.0"))
	float DarknessLumaCutoff = 0.333f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_NearFadeStart : 1;

	/** Distance from the camera below which there is no Miasma at all.
	 *  Default: 200 cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness",
	          meta = (EditCondition = "bOverride_NearFadeStart",
	                  ClampMin = "0.0", UIMin = "0.0", UIMax = "1000.0", Units = "Centimeters"))
	float NearFadeStart = 200.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_NearFadeEnd : 1;

	/** Distance from the camera at which the Miasma reaches full strength. Keep it above
	 *  Near Fade Start. Default: 600 cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness",
	          meta = (EditCondition = "bOverride_NearFadeEnd",
	                  ClampMin = "0.0", UIMin = "0.0", UIMax = "2000.0", Units = "Centimeters"))
	float NearFadeEnd = 600.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness|Advanced",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_VignetteScale : 1;

	/** How quickly the Miasma grows toward the screen edges. Higher = more Miasma away from
	 *  the centre. Default: 1.25. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness|Advanced",
	          meta = (EditCondition = "bOverride_VignetteScale",
	                  ClampMin = "0.0", UIMin = "0.0", UIMax = "3.0"))
	float VignetteScale = 1.25f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness|Advanced",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_VignetteBias : 1;

	/** Miasma strength at the very centre of the screen, before the vignette scale is added.
	 *  Default: 0.2. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness|Advanced",
	          meta = (EditCondition = "bOverride_VignetteBias",
	                  ClampMin = "-1.0", UIMin = "-1.0", UIMax = "1.0"))
	float VignetteBias = 0.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness|Advanced",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_VignetteSqueeze : 1;

	/** Vertical squash of the vignette ellipse. -0.6 compresses the vertical axis to 40%,
	 *  giving a wide horizontal ellipse. 0 = circular. Default: -0.6. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness|Advanced",
	          meta = (EditCondition = "bOverride_VignetteSqueeze",
	                  ClampMin = "-1.0", UIMin = "-1.0", UIMax = "1.0"))
	float VignetteSqueeze = -0.6f;


	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness",
			  meta = (InlineEditConditionToggle))
	uint8 bOverride_DarknessSource : 1;

	/** What counts as dark for spawning and the mask. Stencil modes need Project Settings >
	 *  Rendering > Custom Depth-Stencil Pass = Enabled with Stencil. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness",
			  meta = (EditCondition = "bOverride_DarknessSource"))
	EMiasmaDarknessSource DarknessSource = EMiasmaDarknessSource::Scene;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness",
			  meta = (InlineEditConditionToggle))
	uint8 bOverride_DarknessStencilValue : 1;

	/** Custom Stencil value that counts as dark in the stencil modes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness",
			  meta = (EditCondition = "bOverride_DarknessStencilValue", ClampMin = "1", ClampMax = "255"))
	int32 DarknessStencilValue = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness",
			  meta = (InlineEditConditionToggle))
	uint8 bOverride_bStencilIgnoresFades : 1;

	/** On: stencilled pixels are always fully dark. Off: they still get the screen
	 *  vignette and near fade like the rest of the world. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Darkness",
			  meta = (DisplayName = "Stencil Ignores Vignette And Near Fade",
					  EditCondition = "bOverride_bStencilIgnoresFades"))
	bool bStencilIgnoresFades = true;

	// ---- Miasma -------------------------------------------------------------

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Miasma",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_MiasmaPersistence : 1;

	/** How long the Miasma lingers, as the fraction kept each frame at 60 fps. Higher = the
	 *  Miasma trails further behind motion. Default: 0.93. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Miasma",
	          meta = (EditCondition = "bOverride_MiasmaPersistence",
	                  ClampMin = "0.0", UIMin = "0.0", UIMax = "1.0"))
	float MiasmaPersistence = 0.93f;      

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Miasma",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_MiasmaFlowIntensity : 1;

	/** How strongly the Miasma pushes the image around. Default: 0.1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Miasma",
	          meta = (EditCondition = "bOverride_MiasmaFlowIntensity",
	                  ClampMin = "0.0", UIMax = "1.0"))
	float MiasmaFlowIntensity = 0.1f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Miasma",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_MiasmaSoftness : 1;

	/** Spread of the Miasma-to-flow taps. 0 = hard, 1 = very soft. Default: 0.7. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Miasma",
	          meta = (EditCondition = "bOverride_MiasmaSoftness",
	                  ClampMin = "0.0", UIMax = "1.0"))
	float MiasmaSoftness = 0.7f;

	// ---- Echo ---------------------------------------------------------------

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Echo",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_EchoStrength : 1;

	/** How strongly dark scene detail is redrawn into the Miasma. Default: 0.2. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Echo",
	          meta = (EditCondition = "bOverride_EchoStrength",
	                  ClampMin = "0.0", UIMin = "0.0", UIMax = "1.0"))
	float EchoStrength = 0.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Echo",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_EchoThreshold : 1;

	/** Mask level below which nothing is redrawn into the Miasma. Higher = only the darkest
	 *  detail echoes. Default: 0.45. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Echo",
	          meta = (EditCondition = "bOverride_EchoThreshold",
	                  ClampMin = "0.0", UIMin = "0.0", UIMax = "1.0"))
	float EchoThreshold = 0.45f;

	// ---- Spawning -----------------------------------------------------------

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spawning",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_SpawnDarknessThreshold : 1;
	
	/** In which parts of the scene the particles are allowed to spawn in. 0 = only the very darkest areas,
 *  1 = everywhere. Default: 0.35. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spawning",
	          meta = (DisplayName = "Spawn Coverage", EditCondition = "bOverride_SpawnDarknessThreshold",
	                  ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float SpawnDarknessThreshold = 0.35f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spawning",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_ParticleLifetime : 1;

	/** How long each Miasma particle lives. Longer = trails linger. Default: 3 s. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spawning",
	          meta = (EditCondition = "bOverride_ParticleLifetime",
	                  ClampMin = "0.05", UIMin = "0.5", UIMax = "10.0", Units = "Seconds"))
	float ParticleLifetime = 3.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spawning",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_Turbulence : 1;

	/** Strength of the noise that drifts Miasma particles around. 0 = straight lines.
	 *  Default: 5. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spawning",
	          meta = (EditCondition = "bOverride_Turbulence",
	                  ClampMin = "0.0", UIMin = "0.0", UIMax = "20.0"))
	float Turbulence = 5.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spawning",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_ParticleSizeStart : 1;

	/** Particle size at birth, in Miasma-buffer pixels (the buffer is 320x180). Size moves
	 *  toward Size End over the lifetime, fastest near the end. Default: 3. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spawning",
	          meta = (EditCondition = "bOverride_ParticleSizeStart",
	                  ClampMin = "0.0", UIMin = "0.5", UIMax = "10.0"))
	float ParticleSizeStart = 3.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spawning",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_ParticleSizeEnd : 1;

	/** Particle size at death, in Miasma-buffer pixels. Default: 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spawning",
	          meta = (EditCondition = "bOverride_ParticleSizeEnd",
	                  ClampMin = "0.0", UIMin = "0.5", UIMax = "10.0"))
	float ParticleSizeEnd = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spawning",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_Wind : 1;

	/** Constant drift applied to every Miasma particle, in world axes.
	 *  Default: (100, 0, 50) cm/s. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spawning",
	          meta = (EditCondition = "bOverride_Wind",
	                  UIMin = "-500.0", UIMax = "500.0", Units = "CentimetersPerSecond"))
	FVector Wind = FVector(100.0, 0.0, 50.0);

	// ---- Light Response -----------------------------------------------------

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Light Response",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_LightRepulsion : 1;

	/** How strongly lit areas push the Miasma back. 0 = light has no effect.
	 *  Default: 1.4. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Light Response",
	          meta = (EditCondition = "bOverride_LightRepulsion",
	                  ClampMin = "0.0", UIMin = "0.0", UIMax = "4.0"))
	float LightRepulsion = 1.4f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Light Response",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_DirtAmount : 1;

	/** Strength of the dirt-mask breakup where light meets the Miasma. 0 = clean edges.
	 *  Default: 2.5. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Light Response",
	          meta = (EditCondition = "bOverride_DirtAmount",
	                  ClampMin = "0.0", UIMin = "0.0", UIMax = "5.0"))
	float DirtAmount = 2.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Light Response",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_FeedbackFade : 1;

	/** How quickly the foreground feedback fades, per second. Default: 1.4. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Light Response",
	          meta = (EditCondition = "bOverride_FeedbackFade",
	                  ClampMin = "0.0", UIMin = "0.0", UIMax = "5.0"))
	float FeedbackFade = 1.4f;

	// ---- Smear --------------------------------------------------------------

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Smear",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_SmearLength : 1;

	/** Tap count. 2 matches the reference; above 2 enables the backward march and costs more.
	 *  Default: 2. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Smear",
	          meta = (EditCondition = "bOverride_SmearLength",
	                  ClampMin = "1", UIMax = "16"))
	int32 SmearLength = 2;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Smear",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_SmearDispersion : 1;

	/** Colour separation across the smear, as a multiplier. 0 = none. Default: 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Smear",
	          meta = (EditCondition = "bOverride_SmearDispersion",
	                  ClampMin = "0.0", UIMax = "1.0"))
	float SmearDispersion = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Smear",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_SmearDarken : 1;

	/** How much fast-moving smears darken, as a blend. 0 = off, 1 = full. Default: 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Smear",
	          meta = (EditCondition = "bOverride_SmearDarken",
	                  ClampMin = "0.0", ClampMax = "1.0"))
	float SmearDarken = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Smear",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_SmearDarkenLength : 1;

	/** Smear length at which colour halves, as a fraction of screen width, so it looks the
	 *  same at any resolution. Default: 0.1 (256 px at 2560 wide). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Smear",
	          meta = (EditCondition = "bOverride_SmearDarkenLength",
	                  ClampMin = "0.001", UIMax = "1.0"))
	float SmearDarkenLength = 0.1f;      // 256 / 2560

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Smear",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_SmearDarkenTint : 1;

	/** Colour fast-moving smears darken toward. Black reproduces the reference look. Works as
	 *  a linear colour filter: brighter values darken less. Default: black. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Smear",
	          meta = (EditCondition = "bOverride_SmearDarkenTint", HideAlphaChannel))
	FLinearColor SmearDarkenTint = FLinearColor::Black;

	// ---- Flow ---------------------------------------------------------------

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flow",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_UVFlowRate : 1;

	/** Rate the flow field advects, relative to world time. Default: 0.8. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flow",
	          meta = (EditCondition = "bOverride_UVFlowRate",
	                  ClampMin = "0.0", UIMax = "4.0"))
	float UVFlowRate = 0.8f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flow",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_ParticleIntensity : 1;

	/** Global trim on every emitter's flow contribution. 1 = as authored. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flow",
	          meta = (EditCondition = "bOverride_ParticleIntensity",
	                  ClampMin = "0.0", UIMax = "4.0"))
	float ParticleIntensity = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flow",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_ParticleFadeDistanceScale : 1;

	/** Global multiplier on every emitter's soft-occlusion fade distance. Higher = particles
	 *  fade out more gradually behind geometry. 1 = as authored. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flow",
	          meta = (EditCondition = "bOverride_ParticleFadeDistanceScale",
	                  ClampMin = "0.01", UIMax = "10.0"))
	float ParticleFadeDistanceScale = 1.0f;

	// ---- Advanced -----------------------------------------------------------

	UPROPERTY(EditAnywhere, AdvancedDisplay, BlueprintReadWrite, Category = "Advanced",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_FlowDepthGate : 1;

	/** Depth gate offset. At -2 the gate is open everywhere (default). */
	UPROPERTY(EditAnywhere, AdvancedDisplay, BlueprintReadWrite, Category = "Advanced",
	          meta = (EditCondition = "bOverride_FlowDepthGate"))
	float FlowDepthGate = -2.0f;

	// ---- Ambient Toggle -----------------------------------------------------

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Miasma|Ambient",
	          meta = (InlineEditConditionToggle))
	uint8 bOverride_AmbientMiasma : 1;

	/**
	 * Does the ambient Miasma exist in this region?
	 *
	 * Does NOT gate the particle effect. Particle quads write to the shared flow buffer
	 * independently, so an emitter keeps its Miasma in a region where the world has none.
	 *
	 * Defaults to false so a project with no Miasma profile costs nothing. The
	 * project default profile must tick this for the ambient Miasma to appear at all.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Miasma|Ambient",
	          meta = (EditCondition = "bOverride_AmbientMiasma"))
	bool bAmbientMiasma = false;

	FMiasmaSettings()
	{
		// Every override bit starts clear. The profile blend relies on this.
		bOverride_DarknessLumaCutoff        = 0;
		bOverride_NearFadeStart             = 0;
		bOverride_NearFadeEnd               = 0;
		bOverride_VignetteScale             = 0;
		bOverride_VignetteBias              = 0;
		bOverride_VignetteSqueeze           = 0;
		bOverride_DarknessSource			= 0;
		bOverride_DarknessStencilValue		= 0;
		bOverride_bStencilIgnoresFades		= 0;

		bOverride_MiasmaPersistence         = 0;
		bOverride_MiasmaFlowIntensity       = 0;
		bOverride_MiasmaSoftness            = 0;

		bOverride_EchoStrength              = 0;
		bOverride_EchoThreshold             = 0;

		bOverride_SpawnDarknessThreshold    = 0;
		bOverride_ParticleLifetime          = 0;
		bOverride_Turbulence                = 0;
		bOverride_ParticleSizeStart         = 0;
		bOverride_ParticleSizeEnd           = 0;
		bOverride_Wind                      = 0;

		bOverride_LightRepulsion            = 0;
		bOverride_DirtAmount                = 0;
		bOverride_FeedbackFade              = 0;

		bOverride_SmearLength               = 0;
		bOverride_SmearDispersion           = 0;
		bOverride_SmearDarken               = 0;
		bOverride_SmearDarkenLength         = 0;
		bOverride_SmearDarkenTint           = 0;

		bOverride_UVFlowRate                = 0;
		bOverride_ParticleIntensity         = 0;
		bOverride_ParticleFadeDistanceScale = 0;
		bOverride_FlowDepthGate             = 0;
		bOverride_AmbientMiasma             = 0;
	}
};

/**
 * Renderer-side, fully resolved. Every field is in the unit the shader wants.
 */
struct FMiasmaRenderSettings
{
	float AmbientIntensity          = 0.0f;
	float EvaporateSpeed            = 0.07f;
	float MiasmaFlowIntensity       = 0.1f;
	float BlurIntensity             = 0.7f;
	float MiasmaFlowDepthOffset     = -2.0f;

	float SmearMaxTaps              = 2.0f;
	float SmearDispersion           = 1.0f;
	float SmearDarken               = 1.0f;
	float SmearDarkenLengthPixels   = 256.0f;   // resolved against actual ViewSize.X
	FVector3f SmearDarkenTint       = FVector3f::ZeroVector;   // pass 14

	float UVFlowRate                = 0.8f;
	float QuadMagScale              = 1.0f;
	float QuadFadeScale             = 1.0f;

	uint32 DarknessSource        = 0;
	uint32 DarknessStencilValue  = 1;
	uint32 bStencilIgnoresFades  = 1;

	// Pass 01 - lightness mask
	float LumaCutoff                = 0.333f;
	float NearFadeStartMetres       = 2.0f;     // the shader works in metres
	float NearFadeEndMetres         = 6.0f;
	float VignetteScale             = 1.25f;
	float VignetteBias              = 0.2f;
	float VignetteSqueeze           = -0.6f;

	// Redraw + visual echo
	float EchoIntensity             = 0.2f;
	float EchoSubtraction           = 0.45f;

	// Pass 06 - particle sim
	float SpawnDarkThreshold        = 0.35f;
	float ParticleLifetime          = 3.0f;
	float NoiseMultiplier           = 5.0f;
	float SizeStart                 = 3.0f;
	float SizeEnd                   = 1.0f;
	FVector3f Wind                  = FVector3f(1.0f, 0.0f, 0.5f);   // m/s; the pass scales by MetresToCm

	// Foreground feedback
	float LightInfluence            = 1.4f;
	float DirtAmount                = 2.5f;
	float FeedbackFadeSpeed         = 1.4f;
};

/** Artist units in, renderer units out. The only place conversions live. */
MIASMA_API FMiasmaRenderSettings ResolveMiasmaSettings(
	const FMiasmaSettings& In, float ViewWidthPixels);