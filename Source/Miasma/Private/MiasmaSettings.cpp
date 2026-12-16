#include "MiasmaSettings.h"

FMiasmaRenderSettings ResolveMiasmaSettings(const FMiasmaSettings& In, float ViewWidthPixels)
{
	FMiasmaRenderSettings Out;

	// ---- Miasma ----
	Out.EvaporateSpeed          = 1.0f - FMath::Clamp(In.MiasmaPersistence, 0.0f, 1.0f);
	Out.MiasmaFlowIntensity     = In.MiasmaFlowIntensity;
	Out.BlurIntensity           = In.MiasmaSoftness;
	Out.MiasmaFlowDepthOffset   = In.FlowDepthGate;

	Out.DarknessSource       = (uint32)In.DarknessSource;
	Out.DarknessStencilValue = (uint32)FMath::Clamp(In.DarknessStencilValue, 1, 255);
	Out.bStencilIgnoresFades = In.bStencilIgnoresFades ? 1u : 0u;

	// ---- Smear ----
	Out.SmearMaxTaps            = (float)FMath::Max(1, In.SmearLength);
	Out.SmearDispersion         = In.SmearDispersion;
	Out.SmearDarken             = In.SmearDarken;

	// Resolution-independent: authored as a fraction, consumed as pixels.
	Out.SmearDarkenLengthPixels =
		FMath::Max(1.0f, In.SmearDarkenLength * FMath::Max(1.0f, ViewWidthPixels));

	// Linear colour filter
	Out.SmearDarkenTint         = FVector3f(In.SmearDarkenTint.R,
	                                        In.SmearDarkenTint.G,
	                                        In.SmearDarkenTint.B);

	// ---- Flow ----
	Out.UVFlowRate              = In.UVFlowRate;
	Out.QuadMagScale            = In.ParticleIntensity;

	// Artist authors a distance multiplier
	Out.QuadFadeScale           = 1.0f / FMath::Max(KINDA_SMALL_NUMBER,
	                                                In.ParticleFadeDistanceScale);

	// ---- Darkness (pass 01) ----
	// Shader computes saturate(1 - luma / LumaCutoff)
	Out.LumaCutoff              = FMath::Max(0.01f, In.DarknessLumaCutoff);

	// Authored in cm, the lightness shader works in metres.
	Out.NearFadeStartMetres     = FMath::Max(0.0f, In.NearFadeStart) / Miasma::MetresToCm;
	Out.NearFadeEndMetres       = FMath::Max(0.0f, In.NearFadeEnd)   / Miasma::MetresToCm;

	Out.VignetteScale           = In.VignetteScale;
	Out.VignetteBias            = In.VignetteBias;
	Out.VignetteSqueeze         = In.VignetteSqueeze;

	// ---- Echo (redraw + visual echo) ----
	Out.EchoIntensity           = In.EchoStrength;
	Out.EchoSubtraction         = In.EchoThreshold;

	// ---- Spawning (pass 06) ----
	Out.SpawnDarkThreshold      = FMath::Clamp(In.SpawnDarknessThreshold, 0.0f, 1.0f);
	Out.ParticleLifetime        = FMath::Max(0.05f, In.ParticleLifetime);
	Out.NoiseMultiplier         = FMath::Max(0.0f, In.Turbulence);
	Out.SizeStart               = FMath::Max(0.0f, In.ParticleSizeStart);
	Out.SizeEnd                 = FMath::Max(0.0f, In.ParticleSizeEnd);

	// Authored in cm/s. The sim works in m/s and scales it by
	// MetresToCm itself, so convert back here and leave the pass untouched.
	Out.Wind                    = FVector3f(In.Wind / Miasma::MetresToCm);

	// ---- Light response (foreground feedback) ----
	Out.LightInfluence          = FMath::Max(0.0f, In.LightRepulsion);
	Out.DirtAmount              = FMath::Max(0.0f, In.DirtAmount);
	Out.FeedbackFadeSpeed       = FMath::Max(0.0f, In.FeedbackFade);

	return Out;
}