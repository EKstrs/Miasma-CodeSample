
#include "MiasmaProfile.h"
#include "MiasmaProjectSettings.h"
#include "SceneView.h"

namespace
{
    FMiasmaSettings GProjectDefaults;
    bool              bGProjectDefaultsValid = false;
}


namespace
{
    TWeakObjectPtr<const UMiasmaProfile> GTextureProfile;
    float  GTextureWeight = 0.0f;
    uint64 GTextureFrame  = 0;
}

const UMiasmaProfile* Miasma::GetActiveTextureProfile()
{
    return GTextureProfile.Get();
}

void Miasma::RefreshProjectDefaults()
{
    GProjectDefaults = FMiasmaSettings();               // Built-in defaults.
    if (const UMiasmaProjectSettings* PS = GetDefault<UMiasmaProjectSettings>())
    {
        if (const UMiasmaProfile* P = PS->DefaultProfile.LoadSynchronous())
        {
            GProjectDefaults = P->Settings;
        }
    }
    bGProjectDefaultsValid = true;
}

const FMiasmaSettings& Miasma::GetProjectDefaults()
{
    if (!bGProjectDefaultsValid) { RefreshProjectDefaults(); }
    return GProjectDefaults;
}

void FMiasmaBlendedSettings::SetBaseValues()
{
    Values        = Miasma::GetProjectDefaults();
    AmbientWeight = Values.bAmbientMiasma ? 1.0f : 0.0f;
}
void UMiasmaProfile::OverrideBlendableSettings(FSceneView& View, float Weight) const
{
    Weight *= FMath::Clamp(BlendWeight, 0.0f, 1.0f);
    if (Weight <= 0.0f)
    {
        return;
    }

    FMiasmaBlendedSettings& Dest =
        View.FinalPostProcessSettings.BlendableManager
            .GetSingleFinalData<FMiasmaBlendedSettings>();

    // Plain lerp, no special cases the base is the project default.
    // Volumes blend low priority first, so a local volume lerps over the global one.
#define MIASMA_BLEND(Field)                                                            \
    if (Settings.bOverride_##Field)                                                \
    {                                                                              \
        Dest.Values.Field = FMath::Lerp(Dest.Values.Field, Settings.Field, Weight); \
    }

    MIASMA_BLEND(MiasmaPersistence);
    MIASMA_BLEND(MiasmaFlowIntensity);
    MIASMA_BLEND(MiasmaSoftness);
    MIASMA_BLEND(SmearDispersion);
    MIASMA_BLEND(SmearDarken);
    MIASMA_BLEND(SmearDarkenLength);
    MIASMA_BLEND(UVFlowRate);
    MIASMA_BLEND(ParticleIntensity);
    MIASMA_BLEND(ParticleFadeDistanceScale);
    MIASMA_BLEND(FlowDepthGate);
    MIASMA_BLEND(DarknessLumaCutoff);
    MIASMA_BLEND(NearFadeStart);
    MIASMA_BLEND(NearFadeEnd);
    MIASMA_BLEND(VignetteScale);
    MIASMA_BLEND(VignetteBias);
    MIASMA_BLEND(VignetteSqueeze);
    MIASMA_BLEND(EchoStrength);
    MIASMA_BLEND(EchoThreshold);
    MIASMA_BLEND(SpawnDarknessThreshold);
    MIASMA_BLEND(ParticleLifetime);
    MIASMA_BLEND(Turbulence);
    MIASMA_BLEND(ParticleSizeStart);
    MIASMA_BLEND(ParticleSizeEnd);
    MIASMA_BLEND(Wind);
    MIASMA_BLEND(LightRepulsion);
    MIASMA_BLEND(DirtAmount);
    MIASMA_BLEND(FeedbackFade);
    MIASMA_BLEND(SmearDarkenTint);

#undef MIASMA_BLEND

    // Integer: snap rather than lerp.
    if (Settings.bOverride_SmearLength)
    {
        Dest.Values.SmearLength = FMath::RoundToInt(
            FMath::Lerp((float)Dest.Values.SmearLength,
                        (float)Settings.SmearLength, Weight));
    }

    if (Weight >= 0.5f)
    {
        if (Settings.bOverride_DarknessSource)       { Dest.Values.DarknessSource       = Settings.DarknessSource; }
        if (Settings.bOverride_DarknessStencilValue) { Dest.Values.DarknessStencilValue = Settings.DarknessStencilValue; }
        if (Settings.bOverride_bStencilIgnoresFades) { Dest.Values.bStencilIgnoresFades = Settings.bStencilIgnoresFades; }
    }

    if (Settings.bOverride_AmbientMiasma)
    {
        Dest.AmbientWeight = FMath::Lerp(Dest.AmbientWeight,
                                         Settings.bAmbientMiasma ? 1.0f : 0.0f, Weight);
        Dest.Values.bAmbientMiasma = Settings.bAmbientMiasma;  
    }

    if (GTextureFrame != GFrameCounter)
    {
        GTextureFrame   = GFrameCounter;
        GTextureProfile = nullptr;
        GTextureWeight  = 0.0f;
    }
    if (Weight > GTextureWeight)
    {
        GTextureWeight  = Weight;
        GTextureProfile = this;
    }
}