#include "MiasmaSceneViewExtension.h"

#include "PostProcess/PostProcessInputs.h"
#include "SceneTextureParameters.h"
#include "MiasmaProfile.h"
#include "MiasmaProjectSettings.h"
#include "Engine/TextureRenderTarget2D.h"
#include "MiasmaSettings.h"
#include "Engine/Texture2D.h"
#include "TextureResource.h"
#include "SystemTextures.h"
#include "ScenePrivate.h"
#include "ScreenPass.h"
#include "MiasmaFlowDataInterface.h"
#include "RenderGraphUtils.h"
#include "GlobalShader.h"
#include "IDetailTreeNode.h"
#include "ShaderParameterStruct.h"
#include "PixelShaderUtils.h"
#include "RHIGPUReadback.h"
#include "RenderGraphUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/DateTime.h"
#include "HAL/IConsoleManager.h"
#include <atomic>

static std::atomic<bool> GMiasmaDumpFlowRequested{false};

static FAutoConsoleCommand CmdMiasmaDumpFlow(
    TEXT("r.Miasma.DumpFlow"),
    TEXT("Saves the next frame's final flow field (UVFlow input) to Saved/Miasma/ as a DDS."),
    FConsoleCommandDelegate::CreateLambda([] { GMiasmaDumpFlowRequested = true; }));

static void WriteFlowDDS(const void* Src, int32 RowPitchPixels, FIntPoint Size, EPixelFormat Format)
{
    uint32 FourCC = 0;
    if      (Format == PF_G16R16F)  FourCC = 112;   // D3DFMT_G16R16F
    else if (Format == PF_G32R32F)  FourCC = 115;
    else if (Format == PF_FloatRGBA) FourCC = 113;
    else
    {
        UE_LOG(LogTemp, Error, TEXT("DumpFlow: unsupported format %s"), GPixelFormats[Format].Name);
        return;
    }
    const int32 Bpp = GPixelFormats[Format].BlockBytes;

    TArray<uint8> Out;
    Out.SetNumZeroed(128 + Size.X * Size.Y * Bpp);
    uint32* H = reinterpret_cast<uint32*>(Out.GetData());
    H[0]  = 0x20534444;                       // "DDS "
    H[1]  = 124;                              // header size
    H[2]  = 0x1 | 0x2 | 0x4 | 0x8 | 0x1000;   // CAPS | HEIGHT | WIDTH | PITCH | PIXELFORMAT
    H[3]  = Size.Y;
    H[4]  = Size.X;
    H[5]  = Size.X * Bpp;                     // row pitch
    H[19] = 32;                               // pixel format struct size
    H[20] = 0x4;                              // DDPF_FOURCC
    H[21] = FourCC;
    H[27] = 0x1000;                           // DDSCAPS_TEXTURE

    const uint8* S = static_cast<const uint8*>(Src);
    for (int32 y = 0; y < Size.Y; ++y)
    {
        FMemory::Memcpy(Out.GetData() + 128 + y * Size.X * Bpp,
                        S + y * RowPitchPixels * Bpp, Size.X * Bpp);
    }

    const FString Path = FPaths::ProjectSavedDir() / TEXT("Miasma") /
        FString::Printf(TEXT("FlowDump_%s.dds"), *FDateTime::Now().ToString());
    FFileHelper::SaveArrayToFile(Out, *Path);
    UE_LOG(LogTemp, Display, TEXT("DumpFlow: wrote %s (%dx%d %s)"),
           *Path, Size.X, Size.Y, GPixelFormats[Format].Name);
}

// --- next to the DumpFlow command ---
static std::atomic<bool> GMiasmaDumpParticlesRequested{false};

static FAutoConsoleCommand CmdMiasmaDumpParticles(
    TEXT("r.Miasma.DumpParticles"),
    TEXT("Saves every Miasma emitter's particle texture (and the flow field) of the next frame to Saved/Miasma/."),
    FConsoleCommandDelegate::CreateLambda([]
    {
        GMiasmaDumpParticlesRequested = true;
        GMiasmaDumpFlowRequested      = true;
    }));

struct FMiasmaParticleDump
{
    TUniquePtr<FRHIGPUTextureReadback> Readback;
    FIntPoint Size;
    int32     Index, DrawOrder, Mode;
    float     QuadMag, QuadMagScale;
    FVector3f ViewOrigin, ViewRight, ViewUp, ViewForward;
    float     ProjX, ProjY;
    FIntPoint ViewSize;
};
static TArray<FMiasmaParticleDump> GMiasmaParticleDumps;   // render thread only

static void WriteParticleDump(const FMiasmaParticleDump& D, const void* Src, int32 RowPitchPixels)
{
    TArray<uint8> Out;
    const int32 HeaderFloats = 32;
    Out.SetNumZeroed(HeaderFloats * 4 + D.Size.X * D.Size.Y * 16);
    float* H = reinterpret_cast<float*>(Out.GetData());
    int32* I = reinterpret_cast<int32*>(Out.GetData());
    I[0] = 0x3144504D;              // "MPD1"
    I[1] = D.Size.X;  I[2] = D.Size.Y;
    I[3] = D.Index;   I[4] = D.DrawOrder;  I[5] = D.Mode;
    H[6] = D.QuadMag; H[7] = D.QuadMagScale;
    H[8]  = D.ViewOrigin.X;  H[9]  = D.ViewOrigin.Y;  H[10] = D.ViewOrigin.Z;
    H[11] = D.ViewRight.X;   H[12] = D.ViewRight.Y;   H[13] = D.ViewRight.Z;
    H[14] = D.ViewUp.X;      H[15] = D.ViewUp.Y;      H[16] = D.ViewUp.Z;
    H[17] = D.ViewForward.X; H[18] = D.ViewForward.Y; H[19] = D.ViewForward.Z;
    H[20] = D.ProjX; H[21] = D.ProjY;
    I[22] = D.ViewSize.X; I[23] = D.ViewSize.Y;

    const uint8* S = static_cast<const uint8*>(Src);
    for (int32 y = 0; y < D.Size.Y; ++y)
    {
        FMemory::Memcpy(Out.GetData() + HeaderFloats * 4 + y * D.Size.X * 16,
                        S + y * RowPitchPixels * 16, D.Size.X * 16);
    }
    const FString Path = FPaths::ProjectSavedDir() / TEXT("Miasma") /
        FString::Printf(TEXT("Particles_%s_%d.bin"), *FDateTime::Now().ToString(), D.Index);
    FFileHelper::SaveArrayToFile(Out, *Path);
    UE_LOG(LogTemp, Display, TEXT("DumpParticles: wrote %s"), *Path);
}
static TAutoConsoleVariable<int32> CVarMiasmaEnable(
    TEXT("r.Miasma.Enable"), 1,
    TEXT("Enable the Miasma post-process."), ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarMiasmaDebugView(
    TEXT("r.Miasma.DebugView"), 0,
    TEXT("0  off\n"
         "1  lightness mask (pass 01)\n"
         "2  redraw RGB (pass 02)\n"
         "3  redraw alpha (pass 02)\n"
         "4  foreground offsets, signed (pass 03)\n"
         "5  foreground offsets, unsigned (pass 03)\n"
         "6  foreground direction vector (pass 03 diagnostic)\n"
         "7  flow field, signed (pass 04)\n"
         "8  flow field, unsigned (pass 04)\n"
         "9  visual echo, HDR unmapped (pass 05)\n"
         "10 veil velocity, signed (pass 06)\n"
         "11 veil density (pass 06)\n"
         "12 front depth, reprojected\n"
         "13 flow target\n"
         "14 smear target\n"
         "15 flow field, mode 5\n"
         "16 diffuse light on white albedo (pass 00)"),
    ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarMiasmaDebugScale(
    TEXT("r.Miasma.DebugScale"), 1.0f,
    TEXT("Multiplier applied before display. Use <1 to bring out-of-range values "
         "into the visible 0-1 window. 0.02 shows a 0-50 range."),
    ECVF_RenderThreadSafe);


static TAutoConsoleVariable<float> CVarMiasmaEvaporateSpeed(
    TEXT("r.Miasma.EvaporateSpeed"), 0.07f,
    TEXT("Per-frame veil decay."), ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarMiasmaBlurIntensity(
    TEXT("r.Miasma.BlurIntensity"), 0.7f,
    TEXT("Veil flow tap spread. Offset is 20 * x^2."),
    ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarMiasmaVeilFlowDepthOffset(
    TEXT("r.Miasma.VeilFlowDepthOffset"), -2.0f,
    TEXT("Depth gate offset. At -2 the gate saturate(linZ*0.5 - x) is 1 everywhere, "
         "so the gate is open (default)."),
    ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarMiasmaVeilFlowIntensity(
    TEXT("r.Miasma.VeilFlowIntensity"), 0.1f,
    TEXT("Veil flow strength."),
    ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarMiasmaSmearMaxTaps(
    TEXT("r.Miasma.SmearMaxTaps"), 2.0f,
    TEXT("Cap on the tap count. 2 = default; above 2 enables the backward march."),
    ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarMiasmaSmearDispersion(
    TEXT("r.Miasma.SmearDispersion"), 1.0f,
    TEXT("Scales how fast the RGB dispersion parameter sweeps."),
    ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarMiasmaSmearDarken(
    TEXT("r.Miasma.SmearDarken"), 1.0f,
    TEXT("0 = no flow-length darkening, 1 = fully applied (Default)."),
    ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarMiasmaSmearDarkenLength(
    TEXT("r.Miasma.SmearDarkenLength"), 256.0f,
    TEXT("Flow length in pixels at which colour halves, at 2560x1440"),
    ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarMiasmaUVFlowRate(
    TEXT("r.Miasma.UVFlowRate"), 0.8f,
    TEXT("Rate the flow field advects, relative to world time."),
    ECVF_RenderThreadSafe);


static TAutoConsoleVariable<int32> CVarMiasmaQuads(
    TEXT("r.Miasma.Quads"), 1,
    TEXT("Debug. Particle quads into the flow buffer. 1 on (default), 0 skips them."),
    ECVF_RenderThreadSafe);


static TAutoConsoleVariable<float> CVarMiasmaQuadMag(
    TEXT("r.Miasma.QuadMag"), 1.0f,
    TEXT("Per-quad flow magnitude. The buffer ACCUMULATES, so the value visible in "
         "DebugView 8 is this times the overlap count. Target 20-60 in the core."),
    ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarMiasmaQuadMax(
    TEXT("r.Miasma.QuadMax"), 512,
    TEXT("Quads drawn per frame. Must not exceed the particle RT width. Dead quads "
         "collapse to degenerate triangles in the VS."), ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarMiasmaQuadShape(
    TEXT("r.Miasma.QuadShape"), 1,
    TEXT("Debug. 1 samples the flipbook atlas (default). 0 uses a procedural soft disc."),
    ECVF_RenderThreadSafe);


static TAutoConsoleVariable<float> CVarMiasmaQuadFadeScale(
    TEXT("r.Miasma.QuadFadeScale"), 0.002f,
    TEXT("Soft-occlusion fade for the quad pass: saturate((sceneZ - viewZ) * FadeScale + 1)."
         "1/FadeScale is the distance in world units over which a particle behind geometry fades out."
         "0.02 = 50 units. Set 0 to disable the fade."),
    ECVF_RenderThreadSafe);


// DEBUG STUFF

static TAutoConsoleVariable<int32> CVarMiasmaTestFlow(
    TEXT("r.Miasma.TestFlow"), 0,
    TEXT("Synthetic flow injection at the pass 12 socket. 0 off, 1 uniform, 2 radial, 3 swirl."),
    ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarMiasmaTestFlowMag(
    TEXT("r.Miasma.TestFlowMag"), 20.0f,
    TEXT("Flow magnitude in buffer units. Typical range 10-60 at 2560x1440."),
    ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarMiasmaTestFlowRadius(
    TEXT("r.Miasma.TestFlowRadius"), 200.0f,
    TEXT("Blob radius in pixels. Ignored in uniform mode."),
    ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarMiasmaTestFlowX(
    TEXT("r.Miasma.TestFlowX"), 0.5f,
    TEXT("Blob centre, viewport U."), ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarMiasmaTestFlowY(
    TEXT("r.Miasma.TestFlowY"), 0.5f,
    TEXT("Blob centre, viewport V."), ECVF_RenderThreadSafe);





// ENEMY MODE CVAR

static TAutoConsoleVariable<int32> CVarMiasmaAmbient(
    TEXT("r.Miasma.Ambient"), 1,
    TEXT("Ambient veil chain, passes 01-11. 0 runs only the particle contribution "
         "through 12-14, which is the normal-enemy configuration."),
    ECVF_RenderThreadSafe);





static FMiasmaSettings MiasmaSettingsFromCVars()
{
    FMiasmaSettings S;
    S.MiasmaPersistence           = 1.0f - CVarMiasmaEvaporateSpeed.GetValueOnRenderThread();
    S.MiasmaSoftness              = CVarMiasmaBlurIntensity.GetValueOnRenderThread();
    S.MiasmaFlowIntensity         = CVarMiasmaVeilFlowIntensity.GetValueOnRenderThread();
    S.FlowDepthGate             = CVarMiasmaVeilFlowDepthOffset.GetValueOnRenderThread();
    S.SmearLength               = FMath::RoundToInt(CVarMiasmaSmearMaxTaps.GetValueOnRenderThread());
    S.SmearDispersion           = CVarMiasmaSmearDispersion.GetValueOnRenderThread();
    S.SmearDarken               = CVarMiasmaSmearDarken.GetValueOnRenderThread();
    S.SmearDarkenLength         = CVarMiasmaSmearDarkenLength.GetValueOnRenderThread()
                                / Miasma::SmearReferenceWidth;
    S.UVFlowRate                = CVarMiasmaUVFlowRate.GetValueOnRenderThread();
    S.ParticleIntensity         = CVarMiasmaQuadMag.GetValueOnRenderThread();
    S.ParticleFadeDistanceScale = 1.0f / FMath::Max(KINDA_SMALL_NUMBER,
                                      CVarMiasmaQuadFadeScale.GetValueOnRenderThread());
    return S;
}




/* SHADER PARAMETER STRUCTS
 *
 *
 *
 *
 *
 *
 *
 * 
 */

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaDebugBlitParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DebugTex)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearClampSampler)
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutColor)
    SHADER_PARAMETER(FIntPoint, OutRes)
    SHADER_PARAMETER(FIntPoint, ViewRectMin)
    SHADER_PARAMETER(FIntPoint, ViewRectSize)
    SHADER_PARAMETER(int32, DebugMode)
    SHADER_PARAMETER(float, DebugScale)
    SHADER_PARAMETER(FVector2f, SrcUVScale)
    SHADER_PARAMETER(FVector2f, SrcUVBias)
END_SHADER_PARAMETER_STRUCT()

class FMiasmaDebugBlitCS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaDebugBlitCS);
    using FParameters = FMiasmaDebugBlitParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaDebugBlitCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaDebugBlitCS,
    "/Miasma/MiasmaDebugBlit.usf", "MainCS", SF_Compute);


BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaDiffuseLightParameters, )
    SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
    SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneColorTex)
    SHADER_PARAMETER_SAMPLER(SamplerState, PointClampSampler)
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutDiffuseLight)
    SHADER_PARAMETER(FIntPoint, RenderRes)
    SHADER_PARAMETER(FVector2f, ColorUVScale)
    SHADER_PARAMETER(FVector2f, ColorUVBias)
    SHADER_PARAMETER(FVector2f, DepthUVScale)
    SHADER_PARAMETER(FVector2f, DepthUVBias)
    SHADER_PARAMETER(float, MinAlbedo)
    SHADER_PARAMETER(float, MaxValue)
SHADER_PARAMETER(uint32, Mode)
END_SHADER_PARAMETER_STRUCT()

class FMiasmaDiffuseLightCS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaDiffuseLightCS);
    using FParameters = FMiasmaDiffuseLightParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaDiffuseLightCS, FGlobalShader);

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Params)
    {
        return IsFeatureLevelSupported(Params.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaDiffuseLightCS,
    "/Miasma/MiasmaDiffuseLight.usf", "MainCS", SF_Compute);

static TAutoConsoleVariable<float> CVarMiasmaMinAlbedo(
    TEXT("r.Miasma.DiffuseLight.MinAlbedo"), 0.02f,
    TEXT("Albedo floor for the demodulation divide."), ECVF_RenderThreadSafe);
static TAutoConsoleVariable<float> CVarMiasmaDiffuseMax(
    TEXT("r.Miasma.DiffuseLight.Max"), 16.0f,
    TEXT("Clamp for demodulated lighting."), ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarMiasmaDiffuseMode(
    TEXT("r.Miasma.DiffuseLight.Mode"), 2,
    TEXT("0 pass-through scene colour (old), 1 per-channel / BaseColor, "
         "2 scene colour / (diffuse + specular reflectance)."), ECVF_RenderThreadSafe);



BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaLightBlurParameters, )
    SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, SceneDepthTex)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearClampSampler)
    SHADER_PARAMETER_SAMPLER(SamplerState, PointClampSampler)
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutTex)
    SHADER_PARAMETER(FIntPoint, RenderRes)
    SHADER_PARAMETER(FVector2f, StepPx)
    SHADER_PARAMETER(FVector2f, DepthUVScale)
    SHADER_PARAMETER(FVector2f, DepthUVBias)
    SHADER_PARAMETER(float, GaussSigma)
    SHADER_PARAMETER(float, DepthTolerance)
END_SHADER_PARAMETER_STRUCT()

class FMiasmaLightBlurCS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaLightBlurCS);
    using FParameters = FMiasmaLightBlurParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaLightBlurCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaLightBlurCS,
    "/Miasma/MiasmaLightBlur.usf", "MainCS", SF_Compute);

static TAutoConsoleVariable<int32> CVarMiasmaLightBlur(
    TEXT("r.Miasma.LightBlur"), 1,
    TEXT("Edge-aware blur of the diffuse-light buffer. 0 off."), ECVF_RenderThreadSafe);
static TAutoConsoleVariable<float> CVarMiasmaLightBlurSigma(
    TEXT("r.Miasma.LightBlur.Sigma"), 2.5f,
    TEXT("Gaussian sigma in taps (11 taps, -5..5)."), ECVF_RenderThreadSafe);
static TAutoConsoleVariable<float> CVarMiasmaLightBlurDepthTol(
    TEXT("r.Miasma.LightBlur.DepthTolerance"), 0.05f,
    TEXT("Relative depth difference at which a tap is rejected."), ECVF_RenderThreadSafe);


// Pass 01: lightness mask params.

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaLightnessParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture2)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, SceneDepthTex)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearClampSampler)
    SHADER_PARAMETER_SAMPLER(SamplerState, PointClampSampler)
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, OutLightness)
    SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
    SHADER_PARAMETER(FIntPoint, RenderRes)
    SHADER_PARAMETER(float, LumaCutoff)
    SHADER_PARAMETER(float, NearFadeStart)
    SHADER_PARAMETER(float, NearFadeEnd)
    SHADER_PARAMETER(float, LightnessBalance)
    SHADER_PARAMETER(float, LightnessMin)
    SHADER_PARAMETER(float, LightnessMax)
    SHADER_PARAMETER(float, VignetteScale)
    SHADER_PARAMETER(float, VignetteBias)
    SHADER_PARAMETER(float, VignetteSqueeze)
    SHADER_PARAMETER(FVector2f, ColorUVScale)
    SHADER_PARAMETER(FVector2f, ColorUVBias)
    SHADER_PARAMETER(FVector2f, DepthUVScale)
    SHADER_PARAMETER(FVector2f, DepthUVBias)
    SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<uint2>, CustomStencilTex)
    SHADER_PARAMETER(FIntPoint, StencilExtent)
    SHADER_PARAMETER(uint32, DarknessSource)
    SHADER_PARAMETER(uint32, StencilValue)
    SHADER_PARAMETER(uint32, StencilIgnoresFades)
END_SHADER_PARAMETER_STRUCT()

class FMiasmaLightnessCS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaLightnessCS);
    using FParameters = FMiasmaLightnessParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaLightnessCS, FGlobalShader);

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Params)
    {
        return IsFeatureLevelSupported(Params.Platform, ERHIFeatureLevel::SM5);
    }
    static void ModifyCompilationEnvironment(
        const FGlobalShaderPermutationParameters& Params, FShaderCompilerEnvironment& Env)
    {
        FGlobalShader::ModifyCompilationEnvironment(Params, Env);
        Env.SetDefine(TEXT("THREADGROUP_SIZE"), 8);
    }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaLightnessCS,
    "/Miasma/MiasmaLightness.usf", "MainCS", SF_Compute);



// Pass 02: redraw params.

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaRedrawParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, LightnessTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DisplacementNoise)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearClampSampler)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearWrapSampler)
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutRedraw)
    SHADER_PARAMETER(FIntPoint, RenderRes)
    SHADER_PARAMETER(FVector2f, ColorUVScale)
    SHADER_PARAMETER(FVector2f, ColorUVBias)
    SHADER_PARAMETER(float, Time)
    SHADER_PARAMETER(float, Intensity)
    SHADER_PARAMETER(float, UVScale)
    SHADER_PARAMETER(float, UVDistortionScale)
    SHADER_PARAMETER(float, Subtraction)
END_SHADER_PARAMETER_STRUCT()

class FMiasmaRedrawCS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaRedrawCS);
    using FParameters = FMiasmaRedrawParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaRedrawCS, FGlobalShader);

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Params)
    {
        return IsFeatureLevelSupported(Params.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaRedrawCS,
    "/Miasma/MiasmaRedraw.usf", "MainCS", SF_Compute);


// Pass 03: linear depth and foreground feedback params.

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaLinearDepthParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, SceneDepthTex)
    SHADER_PARAMETER_SAMPLER(SamplerState, PointClampSampler)
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, OutLinearDepth)
    SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
    SHADER_PARAMETER(FIntPoint, OutRes)
    SHADER_PARAMETER(FVector2f, DepthUVScale)
    SHADER_PARAMETER(FVector2f, DepthUVBias)
END_SHADER_PARAMETER_STRUCT()

class FMiasmaLinearDepthCS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaLinearDepthCS);
    using FParameters = FMiasmaLinearDepthParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaLinearDepthCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaLinearDepthCS,
    "/Miasma/MiasmaLinearDepth.usf", "MainCS", SF_Compute);


// Foreground params

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaForegroundParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, LightnessTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DirtMaskTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, CubicNoiseTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, SceneDepthTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, PrevLinearDepth)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float2>, PrevBlur)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearClampSampler)
    SHADER_PARAMETER_SAMPLER(SamplerState, PointClampSampler)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearWrapSampler)
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float2>, OutBlurTarget)
SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, DebugOut)
    SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
    SHADER_PARAMETER(FIntPoint, BlurRes)
    SHADER_PARAMETER(FVector2f, DepthUVScale)
    SHADER_PARAMETER(FVector2f, DepthUVBias)
    SHADER_PARAMETER(float, Time)
    SHADER_PARAMETER(float, DeltaTime)
    SHADER_PARAMETER(float, UVDistortionScale)
    SHADER_PARAMETER(float, DistortionAmount)
    SHADER_PARAMETER(float, BlurAmount)
    SHADER_PARAMETER(float, FeedbackFadeSpeed)
    SHADER_PARAMETER(float, DepthOffset)
    SHADER_PARAMETER(float, LightInfluence)
    SHADER_PARAMETER(float, DirtAmount)
END_SHADER_PARAMETER_STRUCT()

class FMiasmaForegroundCS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaForegroundCS);
    using FParameters = FMiasmaForegroundParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaForegroundCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaForegroundCS,
    "/Miasma/MiasmaForegroundFeedback.usf", "MainCS", SF_Compute);


// Pass 04: additive blit (foreground offsets into flow)

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaAdditiveBlitParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearClampSampler)
    SHADER_PARAMETER(FVector2f, InvTargetRes)
    SHADER_PARAMETER(float, Intensity)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

class FMiasmaAdditiveBlitPS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaAdditiveBlitPS);
    using FParameters = FMiasmaAdditiveBlitParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaAdditiveBlitPS, FGlobalShader);

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaAdditiveBlitPS,
    "/Miasma/MiasmaAdditiveBlit.usf", "MainPS", SF_Pixel);



BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaDepthCopyParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, SceneDepthTex)
    SHADER_PARAMETER_SAMPLER(SamplerState, PointClampSampler)
    SHADER_PARAMETER(FVector2f, InvViewSize)
    SHADER_PARAMETER(FVector2f, DepthUVScale)
    SHADER_PARAMETER(FVector2f, DepthUVBias)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

class FMiasmaDepthCopyPS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaDepthCopyPS);
    using FParameters = FMiasmaDepthCopyParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaDepthCopyPS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaDepthCopyPS, "/Miasma/MiasmaDepthCopy.usf", "MainPS", SF_Pixel);

// ENEMY EFFECT QUADS

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaQuadsParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, ParticleData)    // was: Quads SRV
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FlipbookTex)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearWrapSampler)
    SHADER_PARAMETER(FMatrix44f, TranslatedWorldToClip)
    SHADER_PARAMETER(FVector4f,  PreViewTranslation)   // xyz used
    SHADER_PARAMETER(FVector4f,  ViewRight)            // xyz used
    SHADER_PARAMETER(FVector4f,  ViewUp)
    SHADER_PARAMETER(FVector2f, TargetRes)                           // new: pixels
    SHADER_PARAMETER(FVector2f, InvTargetRes)
    SHADER_PARAMETER(float,     InvFrameCount)
    SHADER_PARAMETER(int32,     Shape)
    SHADER_PARAMETER(float,     RefDistance)
    SHADER_PARAMETER(float,     FadeScale)
    SHADER_PARAMETER(float,     QuadMag)
    SHADER_PARAMETER(float, StretchScale)
    SHADER_PARAMETER(float, DepthToWorldScale)
    SHADER_PARAMETER(FVector4f, ViewForward)
    SHADER_PARAMETER(float, NearFadeMin)
    SHADER_PARAMETER(float, NearFadeMax)
    SHADER_PARAMETER(float, ProjScaleY)
    SHADER_PARAMETER(float,     InvRowCount)     // 1 / atlas rows
    SHADER_PARAMETER(float,     FarFadeMin)
    SHADER_PARAMETER(float,     FarFadeMax)
    SHADER_PARAMETER(float,     MinPixelSize)
    SHADER_PARAMETER(float,     MaxPixelSize)
    SHADER_PARAMETER(int32, Mode)
    SHADER_PARAMETER(FVector2f, AxisGain)
    SHADER_PARAMETER(float, ProjScaleX)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, LinearDepthTex)
    SHADER_PARAMETER_SAMPLER(SamplerState, PointClampSampler)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

class FMiasmaQuadsVS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaQuadsVS);
    using FParameters = FMiasmaQuadsParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaQuadsVS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};

class FMiasmaQuadsPS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaQuadsPS);
    using FParameters = FMiasmaQuadsParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaQuadsPS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};

IMPLEMENT_GLOBAL_SHADER(FMiasmaQuadsVS, "/Miasma/MiasmaQuads.usf", "MainVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FMiasmaQuadsPS, "/Miasma/MiasmaQuads.usf", "MainPS", SF_Pixel);



// DEBUG ONLY — synthetic flow probe. Not part of the effect.
BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaTestFlowParameters, )
    SHADER_PARAMETER(FVector2f, TargetRes)
    SHADER_PARAMETER(FVector2f, Center)
    SHADER_PARAMETER(float,     Radius)
    SHADER_PARAMETER(float,     Magnitude)
    SHADER_PARAMETER(int32,     Mode)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

class FMiasmaTestFlowPS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaTestFlowPS);
    using FParameters = FMiasmaTestFlowParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaTestFlowPS, FGlobalShader);

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaTestFlowPS,
    "/Miasma/MiasmaTestFlow.usf", "MainPS", SF_Pixel);


// Pass 05: visual echo params.

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaVisualEchoParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, RedrawTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, LightnessTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneColorTex)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearClampSampler)
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutLinearColor)
    SHADER_PARAMETER(FIntPoint, RenderRes)
    SHADER_PARAMETER(FVector2f, ColorUVScale)
    SHADER_PARAMETER(FVector2f, ColorUVBias)
    SHADER_PARAMETER(float, Intensity)
    SHADER_PARAMETER(float, Subtraction)
    SHADER_PARAMETER(FIntPoint, SceneColorTexelOffset)
END_SHADER_PARAMETER_STRUCT()

class FMiasmaVisualEchoCS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaVisualEchoCS);
    using FParameters = FMiasmaVisualEchoParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaVisualEchoCS, FGlobalShader);

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaVisualEchoCS,
    "/Miasma/MiasmaVisualEcho.usf", "MainCS", SF_Compute);


// Pass 06: particle sim params.

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaSimParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, SceneDepthTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, LightnessTex)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearClampSampler)
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutVeil)
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutPos)
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutVel)
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, OutDepthFront)
    SHADER_PARAMETER(FMatrix44f, TranslatedWorldToClip)
    SHADER_PARAMETER(FMatrix44f, ClipToTranslatedWorld)
    SHADER_PARAMETER(FVector3f, PreViewTranslation)
    SHADER_PARAMETER(FIntPoint, Resolution)
    SHADER_PARAMETER(FIntPoint, BufferRes)
    SHADER_PARAMETER(FVector2f, DepthUVScale)
    SHADER_PARAMETER(FVector2f, DepthUVBias)
    SHADER_PARAMETER(FVector3f, Wind)
    SHADER_PARAMETER(float, WorldTime)
    SHADER_PARAMETER(float, DeltaTime)
    SHADER_PARAMETER(float, ParticleLifetime)
    SHADER_PARAMETER(float, NoiseMultiplier)
    SHADER_PARAMETER(float, SizeStart)
    SHADER_PARAMETER(float, SizeEnd)
    SHADER_PARAMETER(float, SpawnDarkThreshold)
    SHADER_PARAMETER(float, SpeedScale)
END_SHADER_PARAMETER_STRUCT()

class FMiasmaSimCS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaSimCS);
    using FParameters = FMiasmaSimParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaSimCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaSimCS, "/Miasma/MiasmaSim.usf", "MainCS", SF_Compute);


// Pass 07: reproject veil params.

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaReprojectParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, VeilTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, VeilDepth)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearBorderBlackSampler)
    SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
    SHADER_PARAMETER(FIntPoint, Resolution)
    SHADER_PARAMETER(FVector2f, InvTargetRes)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

class FMiasmaReprojectVeilPS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaReprojectVeilPS);
    using FParameters = FMiasmaReprojectParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaReprojectVeilPS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaReprojectVeilPS,
    "/Miasma/MiasmaReprojectVeil.usf", "MainPS", SF_Pixel);


// Pass 08: reproject depth params.

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaReprojectDepthParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, DepthSrc)
    SHADER_PARAMETER(FIntPoint, Resolution)
    SHADER_PARAMETER(FVector2f, InvTargetRes)
    SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

class FMiasmaReprojectDepthPS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaReprojectDepthPS);
    using FParameters = FMiasmaReprojectDepthParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaReprojectDepthPS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaReprojectDepthPS,
    "/Miasma/MiasmaReprojectDepth.usf", "MainPS", SF_Pixel);



// Pass 09: fade away params.

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaFadeAwayParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, VeilTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, SceneDepthTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, VeilDepth)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearWrapSampler)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearClampSampler)
    SHADER_PARAMETER(FIntPoint, Resolution)
    SHADER_PARAMETER(FVector2f, InvTargetRes)
    SHADER_PARAMETER(FVector2f, DepthUVScale)
    SHADER_PARAMETER(FVector2f, DepthUVBias)
    SHADER_PARAMETER(float, DeltaTime)
    SHADER_PARAMETER(float, EvaporateSpeed)
    SHADER_PARAMETER(float, ReferenceFrameRate)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

class FMiasmaFadeAwayPS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaFadeAwayPS);
    using FParameters = FMiasmaFadeAwayParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaFadeAwayPS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaFadeAwayPS,
    "/Miasma/MiasmaFadeAway.usf", "MainPS", SF_Pixel);



// Pass 10: fade away depth params

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaFadeAwayDepthParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, SceneDepthTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, VeilTex)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearClampSampler)
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, DepthFront)
    SHADER_PARAMETER(FIntPoint, Resolution)
    SHADER_PARAMETER(FVector2f, DepthUVScale)
    SHADER_PARAMETER(FVector2f, DepthUVBias)
    SHADER_PARAMETER(float, FarLimit)
    SHADER_PARAMETER(float, SlowStep)
    SHADER_PARAMETER(float, FastStep)
    SHADER_PARAMETER(float, ThinThreshold)
END_SHADER_PARAMETER_STRUCT()

class FMiasmaFadeAwayDepthCS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaFadeAwayDepthCS);
    using FParameters = FMiasmaFadeAwayDepthParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaFadeAwayDepthCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaFadeAwayDepthCS,
    "/Miasma/MiasmaFadeAwayDepth.usf", "MainCS", SF_Compute);



// Pass 11: veil into flow params.

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaVeilToFlowParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, VeilTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, SceneDepthTex)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearClampSampler)
    SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
    SHADER_PARAMETER(FVector2f, InvTargetRes)
    SHADER_PARAMETER(FVector2f, TargetRes)
    SHADER_PARAMETER(FVector2f, DepthUVScale)
    SHADER_PARAMETER(FVector2f, DepthUVBias)
    SHADER_PARAMETER(float, WorldTime)
    SHADER_PARAMETER(float, BlurIntensity)
    SHADER_PARAMETER(float, Intensity)
    SHADER_PARAMETER(float, DepthOffset)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

class FMiasmaVeilToFlowPS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaVeilToFlowPS);
    using FParameters = FMiasmaVeilToFlowParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaVeilToFlowPS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaVeilToFlowPS,
    "/Miasma/MiasmaVeilToFlow.usf", "MainPS", SF_Pixel);

// Pass 13: UV flow params.

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaUVFlowParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ColorTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float2>, FlowField)
    SHADER_PARAMETER_SAMPLER(SamplerState, LinearClampSampler)
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutFlowTarget)
    SHADER_PARAMETER(FIntPoint, Resolution)
    SHADER_PARAMETER(float, Time)
    SHADER_PARAMETER(float, Amplitude)
    SHADER_PARAMETER(float, Bias)
END_SHADER_PARAMETER_STRUCT()

class FMiasmaUVFlowCS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaUVFlowCS);
    using FParameters = FMiasmaUVFlowParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaUVFlowCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaUVFlowCS, "/Miasma/MiasmaUVFlow.usf", "MainCS", SF_Compute);





// Pass 14: advected vector blur params.

BEGIN_SHADER_PARAMETER_STRUCT(FMiasmaVectorBlurParameters, )
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D,         ColorTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float2>, FlowField)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D,         BlueNoiseTex)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D,         PassthroughTex)
    SHADER_PARAMETER_SAMPLER(SamplerState,          LinearClampSampler)
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutSmear)
    SHADER_PARAMETER(FIntPoint, Resolution)
    SHADER_PARAMETER(FVector2f, ColorInvExtent)
    SHADER_PARAMETER(FVector2f, ColorUVMax)
    SHADER_PARAMETER(uint32,    FrameIndex)
    SHADER_PARAMETER(float,     MaxTaps)
    SHADER_PARAMETER(float,     Dispersion)
    SHADER_PARAMETER(float,     DarkenAmount)
    SHADER_PARAMETER(float,     DarkenLength)
    SHADER_PARAMETER(FVector3f,     DarkenTint)
    SHADER_PARAMETER(float,     BlueNoiseValid)
END_SHADER_PARAMETER_STRUCT()

class FMiasmaVectorBlurCS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FMiasmaVectorBlurCS);
    using FParameters = FMiasmaVectorBlurParameters;
    SHADER_USE_PARAMETER_STRUCT(FMiasmaVectorBlurCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    { return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FMiasmaVectorBlurCS,
    "/Miasma/MiasmaVectorBlur.usf", "MainCS", SF_Compute);

//TEXTURE PATHS
static const TCHAR* GMiasmaCubicNoisePath = TEXT("/Game/Miasma/Textures/T_CubicNoiseV2.T_CubicNoise");
static const TCHAR* GMiasmaDirtMaskPath   = TEXT("/Game/Miasma/Textures/T_DirtMaskV2.T_DirtMask");
static const TCHAR* GMiasmaDisplacementPath = TEXT("/Game/Miasma/Textures/T_DisplacementNoiseV2.T_DisplacementNoise");
static const TCHAR* GMiasmaBlueNoisePath =TEXT("/Game/Miasma/Textures/T_BlueNoise.T_BlueNoise");
static const TCHAR* GMiasmaSmokeAtlasPath = TEXT("/Game/Miasma/Textures/T_SmokeAtlas.T_SmokeAtlas");

FSoftObjectPath CachedCubicNoisePath;
FSoftObjectPath CachedDirtMaskPath;
FSoftObjectPath CachedDisplacementPath;
FSoftObjectPath CachedBlueNoisePath;
FSoftObjectPath CachedSmokeAtlasPath;
//Helpers


static void ResolveVeilTexture(TStrongObjectPtr<UTexture2D>& Out,
                               FSoftObjectPath& CachedPath,
                               const TSoftObjectPtr<UTexture2D>& Setting,
                               const TCHAR* FallbackPath)
{
    const FSoftObjectPath Desired = Setting.IsNull()
        ? FSoftObjectPath(FallbackPath)
        : Setting.ToSoftObjectPath();

    if (Out.IsValid() && CachedPath == Desired)
    {
        return;                                  // unchanged, nothing to do
    }

    if (UTexture2D* T = Cast<UTexture2D>(Desired.TryLoad()))
    {
        Out.Reset(T);
        CachedPath = Desired;
    }
    else
    {
        UE_LOG(LogTemp, Warning,
            TEXT("Miasma: could not load texture '%s'. Falling back to a dummy."),
            *Desired.ToString());
        Out.Reset();
        CachedPath = FSoftObjectPath();
    }
}
void FMiasmaSceneViewExtension::EnsureTexturesLoaded()
{
    check(IsInGameThread());

    const UMiasmaProjectSettings* PS = GetDefault<UMiasmaProjectSettings>();
    if (!PS) { return; }

    const UMiasmaProfile* Prof = Miasma::GetActiveTextureProfile();

    // profile slot -> project settings slot -> hardcoded fallback
    auto Pick = [](const TSoftObjectPtr<UTexture2D>& A,
                   const TSoftObjectPtr<UTexture2D>& B) -> const TSoftObjectPtr<UTexture2D>&
    {
        static const TSoftObjectPtr<UTexture2D> Empty;
        return !A.IsNull() ? A : B;
    };

    ResolveVeilTexture(CubicNoiseTexture, CachedCubicNoisePath,
        Pick(Prof ? Prof->CubicNoise : TSoftObjectPtr<UTexture2D>(), PS->CubicNoise),
        GMiasmaCubicNoisePath);
    
    ResolveVeilTexture(DirtMaskTexture,          CachedDirtMaskPath,     Pick(Prof ? Prof->DirtMask : TSoftObjectPtr<UTexture2D>(), PS->DirtMask),
        GMiasmaDirtMaskPath);
    ResolveVeilTexture(DisplacementNoiseTexture, CachedDisplacementPath, Pick(Prof ? Prof->DisplacementNoise : TSoftObjectPtr<UTexture2D>(), PS->DisplacementNoise),
        GMiasmaDisplacementPath);
    ResolveVeilTexture(BlueNoiseTexture,         CachedBlueNoisePath,    Pick(Prof ? Prof->BlueNoise : TSoftObjectPtr<UTexture2D>(), PS->BlueNoise),
        GMiasmaBlueNoisePath);
    ResolveVeilTexture(SmokeAtlasTexture,        CachedSmokeAtlasPath,   Pick(Prof ? Prof->SmokeAtlas : TSoftObjectPtr<UTexture2D>(), PS->SmokeAtlas),
        GMiasmaSmokeAtlasPath);
    
}


static TAutoConsoleVariable<int32> CVarMiasmaDebugOverride(
    TEXT("r.Miasma.Debug.Override"), 0,
    TEXT("0 = authored settings only (shipping). 1 = apply the r.Miasma.* look CVars "
         "on top of whatever the profiles resolved to."),
    ECVF_RenderThreadSafe);

static FMiasmaSettings ApplyDebugOverrides(const FMiasmaSettings& In)
{
    if (CVarMiasmaDebugOverride.GetValueOnRenderThread() == 0)
    {
        return In;
    }
    return MiasmaSettingsFromCVars();
}
void FMiasmaSceneViewExtension::ReleaseAmbientHistory_RenderThread()
{
    VeilRT.SafeRelease();
    DepthFrontRT.SafeRelease();
    ParticlePosRT.SafeRelease();
    ParticleVelRT.SafeRelease();
    BlurTargetRT.SafeRelease();
    PrevLinearDepthRT.SafeRelease();
}

void FMiasmaSceneViewExtension::BeginRenderViewFamily(FSceneViewFamily& InViewFamily)
{
    EnsureTexturesLoaded();
    
    FMiasmaSettings Defaults;
    if (const UMiasmaProjectSettings* ProjectSettings = GetDefault<UMiasmaProjectSettings>())
    {
        if (const UMiasmaProfile* Profile = ProjectSettings->DefaultProfile.LoadSynchronous())
        {
            Defaults = Profile->Settings;
        }
    }

    ENQUEUE_RENDER_COMMAND(MiasmaPushDefaults)(
        [this, Defaults](FRHICommandListImmediate&)
        {
            ProjectDefaults_RT = Defaults;
        });
    
    Miasma::RefreshProjectDefaults();
}

FMiasmaSceneViewExtension::FMiasmaSceneViewExtension(const FAutoRegister& AutoRegister)
    : FSceneViewExtensionBase(AutoRegister)
{
}

void FMiasmaSceneViewExtension::SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView)
{
    // Find-or-create, so PostProcessCallback_RenderThread can read unconditionally
    // even in a level with no Miasma profile applied.
    InView.FinalPostProcessSettings.BlendableManager
          .GetSingleFinalData<FMiasmaBlendedSettings>();
    
}

void FMiasmaSceneViewExtension::SubscribeToPostProcessingPass(
    EPostProcessingPass Pass, const FSceneView& InView,
    FPostProcessingPassDelegateArray& InOutPassCallbacks, bool bIsPassEnabled)
{
    if (CVarMiasmaEnable.GetValueOnRenderThread() == 0) { return; }

    const FMiasmaBlendedSettings& Blended =
        InView.FinalPostProcessSettings.BlendableManager
              .GetSingleFinalDataConst<FMiasmaBlendedSettings>();

    //If no ambient effect is running, there are no components, or no instances we release nothing to run. 
    if (Blended.AmbientWeight <= KINDA_SMALL_NUMBER && !HasAnyMiasmaFlowInstances(InView.Family->Scene))
    {
        ReleaseAmbientHistory_RenderThread();
        return;
    }

    if (Pass == EPostProcessingPass::MotionBlur)
    {
        InOutPassCallbacks.Add(FPostProcessingPassDelegate::CreateRaw(
            this, &FMiasmaSceneViewExtension::PostProcessCallback_RenderThread));
    }
    // Debug views must land AFTER the tonemapper, or they get exposed and bloomed.
    else if (Pass == EPostProcessingPass::Tonemap
         && CVarMiasmaDebugView.GetValueOnAnyThread() != 0)
    {
        InOutPassCallbacks.Add(FPostProcessingPassDelegate::CreateRaw(
            this, &FMiasmaSceneViewExtension::DebugCallback_RenderThread));
    }
}
static FScreenPassTexture MiasmaDebugBlit(
    FRDGBuilder& GraphBuilder, const FGlobalShaderMap* ShaderMap,
    FRDGTextureRef Source, int32 DebugMode,
    const FScreenPassTexture& SceneColor, const FIntRect& ViewRect)
{
    FRDGTextureDesc Desc = SceneColor.Texture->Desc;
    Desc.Flags |= TexCreate_UAV;
    Desc.NumMips = 1;
    FRDGTextureRef Out = GraphBuilder.CreateTexture(Desc, TEXT("Miasma.Debug"));

    FMiasmaDebugBlitCS::FParameters* P =
        GraphBuilder.AllocParameters<FMiasmaDebugBlitCS::FParameters>();
    const FIntPoint SrcExtent = Source->Desc.Extent;
    const FIntRect  SrcRect   = (SrcExtent == SceneColor.Texture->Desc.Extent)
                              ? ViewRect
                              : FIntRect(FIntPoint::ZeroValue, SrcExtent);

    P->SrcUVScale = FVector2f((float)SrcRect.Width()  / SrcExtent.X,
                              (float)SrcRect.Height() / SrcExtent.Y);
    P->SrcUVBias  = FVector2f((float)SrcRect.Min.X / SrcExtent.X,
                              (float)SrcRect.Min.Y / SrcExtent.Y);
    P->DebugTex           = Source;
    P->LinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
    P->OutColor           = GraphBuilder.CreateUAV(Out);
    P->OutRes             = Desc.Extent;
    P->ViewRectMin        = ViewRect.Min;
    P->ViewRectSize       = ViewRect.Size();
    P->DebugMode          = DebugMode;
    P->DebugScale         = CVarMiasmaDebugScale.GetValueOnAnyThread();

    TShaderMapRef<FMiasmaDebugBlitCS> CS(ShaderMap);
    FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MiasmaDebugBlit"),
        ERDGPassFlags::Compute, CS, P,
        FComputeShaderUtils::GetGroupCount(Desc.Extent, FIntPoint(8, 8)));

    return FScreenPassTexture(Out, ViewRect);
}

static FRDGTextureRef MiasmaRegisterAuthored(
    FRDGBuilder& GraphBuilder, UTexture2D* Texture, const TCHAR* Name, FRDGTextureRef Fallback)
{
    if (Texture && Texture->GetResource() && Texture->GetResource()->TextureRHI.IsValid())
    {
        return RegisterExternalTexture(GraphBuilder, Texture->GetResource()->TextureRHI, Name);
    }
    return Fallback;
}

FScreenPassTexture FMiasmaSceneViewExtension::PostProcessCallback_RenderThread(
    FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessMaterialInputs& Inputs)
{
    RDG_EVENT_SCOPE(GraphBuilder, "Miasma");

    static bool bLoggedOnce = false;
    if (!bLoggedOnce) { bLoggedOnce = true; UE_LOG(LogTemp, Warning, TEXT("Miasma callback fired")); }

    const FScreenPassTexture SceneColor = FScreenPassTexture::CopyFromSlice(
        GraphBuilder, Inputs.GetInput(EPostProcessMaterialInput::SceneColor));
    if (!SceneColor.IsValid()) return SceneColor;

    // --- shared per-frame setup -------------------------------------------------
    const FIntPoint  Extent    = SceneColor.Texture->Desc.Extent;
    const FViewInfo& ViewInfo  = static_cast<const FViewInfo&>(View);
    FRDGTextureRef   SceneDepth =
        Inputs.SceneTextures.SceneTextures->GetContents()->SceneDepthTexture;
    const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(View.GetFeatureLevel());

    const FIntRect  ViewRect    = SceneColor.ViewRect;
    const FIntPoint ViewSize    = ViewRect.Size();
    const FIntPoint DepthExtent = SceneDepth->Desc.Extent;
    const FIntRect  DepthRect   = ViewInfo.ViewRect;

    const FVector2f ColorUVScale((float)ViewSize.X / Extent.X, (float)ViewSize.Y / Extent.Y);
    const FVector2f ColorUVBias ((float)ViewRect.Min.X / Extent.X, (float)ViewRect.Min.Y / Extent.Y);
    const FVector2f DepthUVScale((float)DepthRect.Width()  / DepthExtent.X,
                                 (float)DepthRect.Height() / DepthExtent.Y);
    const FVector2f DepthUVBias ((float)DepthRect.Min.X / DepthExtent.X,
                                 (float)DepthRect.Min.Y / DepthExtent.Y);
    const float FlowResScale = (float)ViewSize.Y / 1440.0f;


    // --- authored textures ------------------------------------------------------
    FRDGTextureRef WhiteDummy = GraphBuilder.RegisterExternalTexture(GSystemTextures.WhiteDummy);

    FRDGTextureRef CubicNoiseTex = MiasmaRegisterAuthored(
        GraphBuilder, CubicNoiseTexture.Get(), TEXT("Miasma.CubicNoise"), WhiteDummy);
    FRDGTextureRef DirtMaskTex = MiasmaRegisterAuthored(
        GraphBuilder, DirtMaskTexture.Get(), TEXT("Miasma.DirtMask"), WhiteDummy);
    FRDGTextureRef DisplacementNoiseTex = MiasmaRegisterAuthored(
        GraphBuilder, DisplacementNoiseTexture.Get(), TEXT("Miasma.DisplacementNoise"), WhiteDummy);
    FRDGTextureRef BlueNoiseTex = MiasmaRegisterAuthored(
    GraphBuilder, BlueNoiseTexture.Get(), TEXT("Miasma.BlueNoise"), WhiteDummy);

    FRDGTextureRef SmokeAtlasTex = MiasmaRegisterAuthored(
    GraphBuilder, SmokeAtlasTexture.Get(), TEXT("Miasma.SmokeAtlas"), WhiteDummy);
    
    const bool bHasBlueNoise = BlueNoiseTexture.IsValid()
                            && BlueNoiseTexture->GetResource() != nullptr;



    const FMiasmaBlendedSettings& Blended =
     View.FinalPostProcessSettings.BlendableManager
         .GetSingleFinalDataConst<FMiasmaBlendedSettings>();

    FMiasmaRenderSettings Settings =
       ResolveMiasmaSettings(ApplyDebugOverrides(Blended.Values), (float)ViewSize.X);
    Settings.AmbientIntensity = Blended.AmbientWeight;
    const bool bAmbient = Settings.AmbientIntensity > KINDA_SMALL_NUMBER;
    FRDGTextureDesc LcDesc = SceneColor.Texture->Desc;
    LcDesc.Extent  = ViewSize; 
    LcDesc.Flags  |= TexCreate_UAV | TexCreate_ShaderResource | TexCreate_RenderTargetable;
    LcDesc.NumMips = 1;
    FRDGTextureRef LinearColor = GraphBuilder.CreateTexture(LcDesc, TEXT("Miasma.LinearColor"));

    FRDGTextureRef FlowField = GraphBuilder.CreateTexture(
     FRDGTextureDesc::Create2D(ViewSize, PF_G16R16F, FClearValueBinding::Black,
         TexCreate_ShaderResource | TexCreate_RenderTargetable),
     TEXT("Miasma.FlowField"));
    AddClearRenderTargetPass(GraphBuilder, FlowField, FLinearColor::Black);

    const FIntPoint BlurRes(FMath::Max(1, ViewSize.X / 2), FMath::Max(1, ViewSize.Y / 2));
    FRDGTextureRef LinearDepth = GraphBuilder.CreateTexture(
   FRDGTextureDesc::Create2D(BlurRes, PF_R32_FLOAT, FClearValueBinding::Black,
    TexCreate_ShaderResource | TexCreate_UAV), TEXT("Miasma.LinearDepth"));

    PendingDebugTexture = nullptr;
    PendingDebugMode    = 0;
    

    // Linear depth for next frame's 4-tap term.
       
    {
        FMiasmaLinearDepthCS::FParameters* P =
            GraphBuilder.AllocParameters<FMiasmaLinearDepthCS::FParameters>();
        P->SceneDepthTex     = SceneDepth;
        P->PointClampSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp>::GetRHI();
        P->OutLinearDepth    = GraphBuilder.CreateUAV(LinearDepth);
        P->View              = ViewInfo.ViewUniformBuffer;
        P->OutRes            = BlurRes;
        P->DepthUVScale      = DepthUVScale;
        P->DepthUVBias       = DepthUVBias;
        TShaderMapRef<FMiasmaLinearDepthCS> CS(ShaderMap);
        FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MiasmaLinearDepth"),
            ERDGPassFlags::Compute, CS, P,
            FComputeShaderUtils::GetGroupCount(BlurRes, FIntPoint(8, 8)));
    }

    // Passes are appended below, in the order they run.

    if (bAmbient)
    {

        // --- Pass 00: diffuse light on white albedo ----
        FRDGTextureRef DiffuseLight = GraphBuilder.CreateTexture(
            FRDGTextureDesc::Create2D(ViewSize, PF_FloatRGBA, FClearValueBinding::Black,
                TexCreate_ShaderResource | TexCreate_UAV),
            TEXT("Miasma.DiffuseLight"));
        {
            FMiasmaDiffuseLightCS::FParameters* P =
                GraphBuilder.AllocParameters<FMiasmaDiffuseLightCS::FParameters>();

            P->View              = ViewInfo.ViewUniformBuffer;
            P->SceneTextures     = Inputs.SceneTextures.SceneTextures;
            P->SceneColorTex     = SceneColor.Texture;
            P->PointClampSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp>::GetRHI();
            P->OutDiffuseLight   = GraphBuilder.CreateUAV(DiffuseLight);
            P->RenderRes         = ViewSize;
            P->ColorUVScale      = ColorUVScale;
            P->ColorUVBias       = ColorUVBias;
            P->DepthUVScale      = DepthUVScale;
            P->DepthUVBias       = DepthUVBias;
            P->MinAlbedo         = CVarMiasmaMinAlbedo.GetValueOnRenderThread();
            P->MaxValue          = CVarMiasmaDiffuseMax.GetValueOnRenderThread();
            P->Mode = (uint32)FMath::Clamp(CVarMiasmaDiffuseMode.GetValueOnRenderThread(), 0, 2);

            TShaderMapRef<FMiasmaDiffuseLightCS> CS(ShaderMap);
            FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MiasmaDiffuseLight"),
                ERDGPassFlags::Compute, CS, P,
                FComputeShaderUtils::GetGroupCount(ViewSize, FIntPoint(8, 8)));
        }

        // --- Pass 00b: edge-aware blur (Horizontal + Vertical) ------------------
        // Step = k * (height, width) px (axes intentionally swapped).
        constexpr float MiasmaLightBlurK = 8.096e-4f;   // blur radius per pixel of view height
        FRDGTextureRef LightBlur = DiffuseLight;
        if (CVarMiasmaLightBlur.GetValueOnRenderThread() != 0)
        {
            const FRDGTextureDesc BlurDesc = FRDGTextureDesc::Create2D(ViewSize, PF_FloatRGBA,
                FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV);
            FRDGTextureRef BlurH = GraphBuilder.CreateTexture(BlurDesc, TEXT("Miasma.LightBlurH"));
            LightBlur            = GraphBuilder.CreateTexture(BlurDesc, TEXT("Miasma.LightBlur"));

            auto AddLightBlur = [&](FRDGTextureRef Src, FRDGTextureRef Dst, FVector2f Step)
            {
                FMiasmaLightBlurCS::FParameters* P =
                    GraphBuilder.AllocParameters<FMiasmaLightBlurCS::FParameters>();
                P->View               = ViewInfo.ViewUniformBuffer;
                P->InputTex           = Src;
                P->SceneDepthTex      = SceneDepth;
                P->LinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
                P->PointClampSampler  = TStaticSamplerState<SF_Point,    AM_Clamp, AM_Clamp>::GetRHI();
                P->OutTex             = GraphBuilder.CreateUAV(Dst);
                P->RenderRes          = ViewSize;
                P->StepPx             = Step;
                P->DepthUVScale       = DepthUVScale;
                P->DepthUVBias        = DepthUVBias;
                P->GaussSigma         = FMath::Max(0.1f, CVarMiasmaLightBlurSigma.GetValueOnRenderThread());
                P->DepthTolerance     = FMath::Max(1e-3f, CVarMiasmaLightBlurDepthTol.GetValueOnRenderThread());

                TShaderMapRef<FMiasmaLightBlurCS> CS(ShaderMap);
                FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MiasmaLightBlur"),
                    ERDGPassFlags::Compute, CS, P,
                    FComputeShaderUtils::GetGroupCount(ViewSize, FIntPoint(8, 8)));
            };

            AddLightBlur(DiffuseLight, BlurH,     FVector2f(MiasmaLightBlurK * ViewSize.Y, 0.0f));
            AddLightBlur(BlurH,        LightBlur, FVector2f(0.0f, MiasmaLightBlurK * ViewSize.X));
        }
        // --- Pass 01: lightness mask -------------------------------
        const FIntPoint LightnessRes(FMath::Max(1, ViewSize.X / 2), FMath::Max(1, ViewSize.Y / 2));

        FRDGTextureRef Lightness = GraphBuilder.CreateTexture(
            FRDGTextureDesc::Create2D(LightnessRes, PF_R16F, FClearValueBinding::Black,
                TexCreate_ShaderResource | TexCreate_UAV),
            TEXT("Miasma.Lightness"));
        {
            FMiasmaLightnessCS::FParameters* P =
                GraphBuilder.AllocParameters<FMiasmaLightnessCS::FParameters>();

            P->InputTexture       = SceneColor.Texture;
            P->InputTexture2      = LightBlur;   // blurred diffuse light (pass 00 + 00b)
            P->SceneDepthTex      = SceneDepth;
            P->LinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
            P->PointClampSampler  = TStaticSamplerState<SF_Point,    AM_Clamp, AM_Clamp>::GetRHI();
            P->OutLightness       = GraphBuilder.CreateUAV(Lightness);
            P->View               = ViewInfo.ViewUniformBuffer;
            P->RenderRes    = LightnessRes;
            P->ColorUVScale = FVector2f((float)ViewSize.X / Extent.X, (float)ViewSize.Y / Extent.Y);
            P->ColorUVBias  = FVector2f((float)ViewRect.Min.X / Extent.X, (float)ViewRect.Min.Y / Extent.Y);
            P->DepthUVScale = FVector2f((float)DepthRect.Width()  / DepthExtent.X,
                                        (float)DepthRect.Height() / DepthExtent.Y);
            P->DepthUVBias  = FVector2f((float)DepthRect.Min.X / DepthExtent.X,
                                        (float)DepthRect.Min.Y / DepthExtent.Y);

            P->LumaCutoff = Settings.LumaCutoff;
            P->NearFadeStart = Settings.NearFadeStartMetres;
            P->NearFadeEnd   = Settings.NearFadeEndMetres;
            P->LightnessBalance = 0.4f;  
            P->LightnessMin     = 0.15f;
            P->LightnessMax     = 1.5f;
            P->VignetteScale    = Settings.VignetteScale;    
            P->VignetteBias     = Settings.VignetteBias;    
            P->VignetteSqueeze  = Settings.VignetteSqueeze;     

            // Custom stencil for the "counts as dark" modes. If the custom depth pass did not
            // run this frame, bind scene stencil as a placeholder and fall back to scene darkness.
            FRDGTextureSRVRef StencilSRV =
                Inputs.SceneTextures.SceneTextures->GetContents()->CustomStencilTexture;
            uint32 DarknessSource = Settings.DarknessSource;
            if (!StencilSRV)
            {
                StencilSRV = GraphBuilder.CreateSRV(
                    FRDGTextureSRVDesc::CreateWithPixelFormat(SceneDepth, PF_X24_G8));
                DarknessSource = 0;
            }
            P->CustomStencilTex    = StencilSRV;
            P->StencilExtent       = StencilSRV->Desc.Texture->Desc.Extent;
            P->DarknessSource      = DarknessSource;
            P->StencilValue        = Settings.DarknessStencilValue;
            P->StencilIgnoresFades = Settings.bStencilIgnoresFades;

            TShaderMapRef<FMiasmaLightnessCS> CS(ShaderMap);
            FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MiasmaLightness"),
                ERDGPassFlags::Compute, CS, P,
                FComputeShaderUtils::GetGroupCount(LightnessRes, FIntPoint(8, 8)));
        }

        // --- Pass 02: foreground redraw----------------------------
        // 512x1024 is authored and portrait — deliberately not the screen aspect.
        const FIntPoint RedrawRes(512, 1024);

        FRDGTextureRef Redraw = GraphBuilder.CreateTexture(
            FRDGTextureDesc::Create2D(RedrawRes, PF_FloatRGBA, FClearValueBinding::Black,
                TexCreate_ShaderResource | TexCreate_UAV),
            TEXT("Miasma.Redraw"));
        {
            FRDGTextureRef BlackDummy =
                GraphBuilder.RegisterExternalTexture(GSystemTextures.BlackDummy);

            FMiasmaRedrawCS::FParameters* P =
                GraphBuilder.AllocParameters<FMiasmaRedrawCS::FParameters>();

            P->InputTexture       = SceneColor.Texture;
            P->LightnessTex       = Lightness;
            P->DisplacementNoise = DisplacementNoiseTex;
            P->LinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
            P->LinearWrapSampler  = TStaticSamplerState<SF_Bilinear, AM_Wrap,  AM_Wrap >::GetRHI();
            P->OutRedraw          = GraphBuilder.CreateUAV(Redraw);
            P->RenderRes          = RedrawRes;
            P->ColorUVScale       = ColorUVScale;
            P->ColorUVBias        = ColorUVBias;

            P->Time              = View.Family->Time.GetWorldTimeSeconds();
            P->Intensity         = Settings.EchoIntensity;   
            P->UVScale           = 1.0f;     
            P->UVDistortionScale = 0.0f;   
            P->Subtraction       = Settings.EchoSubtraction;    

            TShaderMapRef<FMiasmaRedrawCS> CS(ShaderMap);
            FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MiasmaRedraw"),
                ERDGPassFlags::Compute, CS, P,
                FComputeShaderUtils::GetGroupCount(RedrawRes, FIntPoint(8, 8)));
        }
    
        // --- Pass 03: foreground feedback --------------------------

        FRDGTextureRef FgDebug = GraphBuilder.CreateTexture(
        FRDGTextureDesc::Create2D(BlurRes, PF_FloatRGBA, FClearValueBinding::Black,
            TexCreate_ShaderResource | TexCreate_UAV), TEXT("Miasma.FgDebug"));

        AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(FgDebug), FLinearColor::Black);
        

        FRDGTextureRef PrevLinearDepth =
            (PrevLinearDepthRT.IsValid() && PrevLinearDepthRT->GetDesc().Extent == BlurRes)
            ? GraphBuilder.RegisterExternalTexture(PrevLinearDepthRT, TEXT("Miasma.PrevLinearDepth"))
            : LinearDepth;

        const FRDGTextureDesc BlurDesc = FRDGTextureDesc::Create2D(
            BlurRes, PF_G16R16F, FClearValueBinding::Black,
            TexCreate_ShaderResource | TexCreate_UAV);

        FRDGTextureRef PrevBlur;
        if (BlurTargetRT.IsValid() && BlurTargetRT->GetDesc().Extent == BlurRes)
        {
            PrevBlur = GraphBuilder.RegisterExternalTexture(BlurTargetRT, TEXT("Miasma.PrevBlur"));
        }
        else
        {
            PrevBlur = GraphBuilder.CreateTexture(BlurDesc, TEXT("Miasma.BlurInit"));
            AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(PrevBlur), FLinearColor::Black);
        }

        FRDGTextureRef BlurTarget = GraphBuilder.CreateTexture(BlurDesc, TEXT("Miasma.BlurTarget"));
        {
            FMiasmaForegroundCS::FParameters* P =
                GraphBuilder.AllocParameters<FMiasmaForegroundCS::FParameters>();

            P->LightnessTex       = Lightness;
            P->DirtMaskTex        = DirtMaskTex;      // authored
            P->CubicNoiseTex      = CubicNoiseTex;    // authored
            P->SceneDepthTex      = SceneDepth;
            P->PrevLinearDepth    = PrevLinearDepth;
            P->PrevBlur           = PrevBlur;
            P->LinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
            P->PointClampSampler  = TStaticSamplerState<SF_Point,    AM_Clamp, AM_Clamp>::GetRHI();
            P->LinearWrapSampler  = TStaticSamplerState<SF_Bilinear, AM_Wrap,  AM_Wrap >::GetRHI();
            P->OutBlurTarget      = GraphBuilder.CreateUAV(BlurTarget);
            P->View               = ViewInfo.ViewUniformBuffer;
            P->BlurRes            = BlurRes;
            P->DepthUVScale       = DepthUVScale;
            P->DepthUVBias        = DepthUVBias;
            P->DebugOut = GraphBuilder.CreateUAV(FgDebug);
            P->Time              = View.Family->Time.GetWorldTimeSeconds();
            P->DeltaTime         = FMath::Max(View.Family->Time.GetDeltaWorldTimeSeconds(), 1e-5f);
            P->UVDistortionScale = 0.0f;     // not read by this pass
            P->DistortionAmount  = 0.52f;   
            P->BlurAmount        = 0.5f;    
            P->FeedbackFadeSpeed = Settings.FeedbackFadeSpeed;   
            P->DepthOffset       = 1.5f;     
            P->LightInfluence    = Settings.LightInfluence;   
            P->DirtAmount        = Settings.DirtAmount;  

            TShaderMapRef<FMiasmaForegroundCS> CS(ShaderMap);
            FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MiasmaForegroundFeedback"),
                ERDGPassFlags::Compute, CS, P,
                FComputeShaderUtils::GetGroupCount(BlurRes, FIntPoint(8, 8)));
        }

        // --- Flow buffer: created here--------------
 

        // --- Pass 04: compose foreground offsets into flow  ---------
        {
     
            FMiasmaAdditiveBlitPS::FParameters* P =
           GraphBuilder.AllocParameters<FMiasmaAdditiveBlitPS::FParameters>();

            P->InputTexture       = BlurTarget;
            P->LinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
            P->InvTargetRes       = FVector2f(1.0f / ViewSize.X, 1.0f / ViewSize.Y);
            P->Intensity = Settings.AmbientIntensity * FlowResScale;
            P->RenderTargets[0]   = FRenderTargetBinding(FlowField, ERenderTargetLoadAction::ELoad);

            TShaderMapRef<FMiasmaAdditiveBlitPS> PS(ShaderMap);
            FPixelShaderUtils::AddFullscreenPass(
                GraphBuilder, ShaderMap, RDG_EVENT_NAME("MiasmaAdditiveBlit"), PS, P,
                FIntRect(FIntPoint::ZeroValue, ViewSize),
                // ONE / ONE / ADD — the accumulation happens in the blend unit.
                TStaticBlendState<CW_RGB, BO_Add, BF_One, BF_One, BO_Add, BF_One, BF_One>::GetRHI());
        
        }

        // --- Pass 05: visual echo ---------------------------------
        // Redraw composited over scene colour. Output replaces scene colour downstream.
        {
            FMiasmaVisualEchoCS::FParameters* P =
                GraphBuilder.AllocParameters<FMiasmaVisualEchoCS::FParameters>();

            P->RedrawTex          = Redraw;
            P->LightnessTex       = Lightness;
            P->SceneColorTex      = SceneColor.Texture;
            P->LinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
            P->OutLinearColor     = GraphBuilder.CreateUAV(LinearColor);
            P->RenderRes          = ViewSize;
            P->ColorUVScale       = ColorUVScale;
            P->ColorUVBias        = ColorUVBias;
            P->Intensity = Settings.EchoIntensity * Settings.AmbientIntensity;   
            P->Subtraction        = Settings.EchoSubtraction;     
            P->SceneColorTexelOffset = ViewRect.Min;

            TShaderMapRef<FMiasmaVisualEchoCS> CS(ShaderMap);
            FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MiasmaVisualEcho"),
                ERDGPassFlags::Compute, CS, P,
                FComputeShaderUtils::GetGroupCount(ViewSize, FIntPoint(8, 8)));
        }

        // --- Pass 06: particle sim ---------------------------------
        const FIntPoint VeilRes(320, 180);
        const FIntPoint PRes(196, 196);

        auto RegisterOrCreate = [&](TRefCountPtr<IPooledRenderTarget>& RT, const FRDGTextureDesc& Desc,
                                  const TCHAR* Name, bool bClear, bool bUint) -> FRDGTextureRef
        {
            if (RT.IsValid() && RT->GetDesc().Extent == Desc.Extent)
                return GraphBuilder.RegisterExternalTexture(RT, Name);
            FRDGTextureRef Tex = GraphBuilder.CreateTexture(Desc, Name);
            if (bClear)
            {
                FRDGTextureUAVRef UAV = GraphBuilder.CreateUAV(Tex);
                if (bUint) AddClearUAVPass(GraphBuilder, UAV, FUintVector4(0, 0, 0, 0));
                else       AddClearUAVPass(GraphBuilder, UAV, FLinearColor::Black);
            }
            return Tex;
        };

        const FRDGTextureDesc PosDesc = FRDGTextureDesc::Create2D(PRes, PF_A32B32G32R32F,
            FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV);
        const FRDGTextureDesc VeilDesc = FRDGTextureDesc::Create2D(VeilRes, PF_FloatRGBA,
           FClearValueBinding::Black,
           TexCreate_ShaderResource | TexCreate_UAV | TexCreate_RenderTargetable);
        const FRDGTextureDesc FrontDesc = FRDGTextureDesc::Create2D(VeilRes, PF_R32_UINT,
            FClearValueBinding::Black,
            TexCreate_ShaderResource | TexCreate_UAV | TexCreate_RenderTargetable);

        FRDGTextureRef ParticlePos = RegisterOrCreate(ParticlePosRT, PosDesc,   TEXT("Miasma.Pos"),   true, false);
        FRDGTextureRef ParticleVel = RegisterOrCreate(ParticleVelRT, PosDesc,   TEXT("Miasma.Vel"),   true, false);
        FRDGTextureRef VeilTex     = RegisterOrCreate(VeilRT,        VeilDesc,  TEXT("Miasma.Veil"),  true, false);
        FRDGTextureRef DepthFront  = RegisterOrCreate(DepthFrontRT,  FrontDesc, TEXT("Miasma.Front"), true, true);

        {
            FMiasmaSimCS::FParameters* P = GraphBuilder.AllocParameters<FMiasmaSimCS::FParameters>();
            P->SceneDepthTex      = SceneDepth;
            P->LightnessTex       = Lightness;
            P->LinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
            P->OutVeil            = GraphBuilder.CreateUAV(VeilTex);
            P->OutPos             = GraphBuilder.CreateUAV(ParticlePos);
            P->OutVel             = GraphBuilder.CreateUAV(ParticleVel);
            P->OutDepthFront      = GraphBuilder.CreateUAV(DepthFront);
            P->TranslatedWorldToClip = FMatrix44f(View.ViewMatrices.GetTranslatedWorldToClip());
            P->ClipToTranslatedWorld = FMatrix44f(View.ViewMatrices.GetClipToTranslatedWorld());
            P->PreViewTranslation    = FVector3f(View.ViewMatrices.GetPreViewTranslation());
            P->Resolution         = VeilRes;
            P->BufferRes          = PRes;
            P->DepthUVScale       = DepthUVScale;
            P->DepthUVBias        = DepthUVBias;

            P->Wind               = Settings.Wind;
            P->WorldTime          = View.Family->Time.GetWorldTimeSeconds();
            P->DeltaTime          = FMath::Max(View.Family->Time.GetDeltaWorldTimeSeconds(), 1e-5f);
            P->ParticleLifetime   = Settings.ParticleLifetime;    
            P->NoiseMultiplier    = Settings.NoiseMultiplier;
            P->SizeStart          = Settings.SizeStart;     
            P->SizeEnd            = Settings.SizeEnd;      
            P->SpawnDarkThreshold = Settings.SpawnDarkThreshold;
            P->SpeedScale         = Miasma::MetresToCm;

            TShaderMapRef<FMiasmaSimCS> CS(ShaderMap);
            FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MiasmaSim"),
                ERDGPassFlags::Compute, CS, P,
                FComputeShaderUtils::GetGroupCount(PRes, FIntPoint(8, 8)));
        }

        // --- Pass 07: reproject the veil ---------------------------
        FRDGTextureRef VeilReprojected =
            GraphBuilder.CreateTexture(VeilDesc, TEXT("Miasma.VeilReprojected"));
        {
            FMiasmaReprojectVeilPS::FParameters* P =
                GraphBuilder.AllocParameters<FMiasmaReprojectVeilPS::FParameters>();

            P->VeilTex    = VeilTex;
            P->VeilDepth  = DepthFront;
            P->LinearBorderBlackSampler =
                TStaticSamplerState<SF_Bilinear, AM_Border, AM_Border>::GetRHI();
            P->Resolution   = VeilRes;
            P->InvTargetRes = FVector2f(1.0f / VeilRes.X, 1.0f / VeilRes.Y);
            P->View = ViewInfo.ViewUniformBuffer;
            P->RenderTargets[0] =
                FRenderTargetBinding(VeilReprojected, ERenderTargetLoadAction::ENoAction);

            TShaderMapRef<FMiasmaReprojectVeilPS> PS(ShaderMap);
            FPixelShaderUtils::AddFullscreenPass(
                GraphBuilder, ShaderMap, RDG_EVENT_NAME("MiasmaReprojectVeil"), PS, P,
                FIntRect(FIntPoint::ZeroValue, VeilRes));
        }
        // --- Pass 08: reproject the depth front --------------------
        FRDGTextureRef FrontReprojected =
            GraphBuilder.CreateTexture(FrontDesc, TEXT("Miasma.FrontReprojected"));
        {
            FMiasmaReprojectDepthPS::FParameters* P =
                GraphBuilder.AllocParameters<FMiasmaReprojectDepthPS::FParameters>();

            P->DepthSrc       = DepthFront;
            P->Resolution     = VeilRes;
            P->InvTargetRes   = FVector2f(1.0f / VeilRes.X, 1.0f / VeilRes.Y);
            P->View = ViewInfo.ViewUniformBuffer;
            P->RenderTargets[0] =
                FRenderTargetBinding(FrontReprojected, ERenderTargetLoadAction::ENoAction);

            TShaderMapRef<FMiasmaReprojectDepthPS> PS(ShaderMap);
            FPixelShaderUtils::AddFullscreenPass(
                GraphBuilder, ShaderMap, RDG_EVENT_NAME("MiasmaReprojectDepth"), PS, P,
                FIntRect(FIntPoint::ZeroValue, VeilRes));
        }
        // --- Pass 09: fade away -----------------------------------
        FRDGTextureRef VeilFaded = GraphBuilder.CreateTexture(VeilDesc, TEXT("Miasma.VeilFaded"));
        {
            FMiasmaFadeAwayPS::FParameters* P =
                GraphBuilder.AllocParameters<FMiasmaFadeAwayPS::FParameters>();

            P->VeilTex            = VeilReprojected;
            P->SceneDepthTex      = SceneDepth;
            P->VeilDepth          = FrontReprojected;
            P->LinearWrapSampler  = TStaticSamplerState<SF_Bilinear, AM_Wrap,  AM_Wrap >::GetRHI();
            P->LinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
            P->Resolution         = VeilRes;
            P->InvTargetRes       = FVector2f(1.0f / VeilRes.X, 1.0f / VeilRes.Y);
            P->DepthUVScale       = DepthUVScale;
            P->DepthUVBias        = DepthUVBias;
            P->DeltaTime          = FMath::Max(View.Family->Time.GetDeltaWorldTimeSeconds(), 1e-5f);
            P->EvaporateSpeed     = Settings.EvaporateSpeed;
            P->ReferenceFrameRate = Miasma::ReferenceFrameRate;
            P->RenderTargets[0]   = FRenderTargetBinding(VeilFaded, ERenderTargetLoadAction::ENoAction);

            TShaderMapRef<FMiasmaFadeAwayPS> PS(ShaderMap);
            FPixelShaderUtils::AddFullscreenPass(
                GraphBuilder, ShaderMap, RDG_EVENT_NAME("MiasmaFadeAway"), PS, P,
                FIntRect(FIntPoint::ZeroValue, VeilRes));
        }

        // --- Pass 10: fade away depth -----------------------------
        {
            FMiasmaFadeAwayDepthCS::FParameters* P =
                GraphBuilder.AllocParameters<FMiasmaFadeAwayDepthCS::FParameters>();

            P->SceneDepthTex      = SceneDepth;
            P->VeilTex            = VeilFaded;          // post-fade alpha
            P->LinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
            P->DepthFront         = GraphBuilder.CreateUAV(FrontReprojected);
            P->Resolution         = VeilRes;
            P->DepthUVScale       = DepthUVScale;
            P->DepthUVBias        = DepthUVBias;
            P->FarLimit           = 0.9999f;           
            P->SlowStep           = 0.0002f;            
            P->FastStep           = 0.0102f;            
            P->ThinThreshold      = 0.1f;               

            TShaderMapRef<FMiasmaFadeAwayDepthCS> CS(ShaderMap);
            FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MiasmaFadeAwayDepth"),
                ERDGPassFlags::Compute, CS, P,
                FComputeShaderUtils::GetGroupCount(VeilRes, FIntPoint(8, 8)));
        }

        // --- Pass 11: veil into flow ------------------------------
        {
                FMiasmaVeilToFlowPS::FParameters* P =
               GraphBuilder.AllocParameters<FMiasmaVeilToFlowPS::FParameters>();

                P->VeilTex            = VeilFaded;
                P->SceneDepthTex      = SceneDepth;
                P->LinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
                P->View               = ViewInfo.ViewUniformBuffer;
                P->InvTargetRes       = FVector2f(1.0f / ViewSize.X, 1.0f / ViewSize.Y);
                P->TargetRes          = FVector2f((float)ViewSize.X, (float)ViewSize.Y);
                P->DepthUVScale       = DepthUVScale;
                P->DepthUVBias        = DepthUVBias;
                P->WorldTime          = 0.0f;
                P->BlurIntensity      = Settings.BlurIntensity;
                P->Intensity          = Settings.MiasmaFlowIntensity * Settings.AmbientIntensity
                  * FlowResScale;
                P->DepthOffset        = Settings.MiasmaFlowDepthOffset;
                P->RenderTargets[0]   = FRenderTargetBinding(FlowField, ERenderTargetLoadAction::ELoad);

                TShaderMapRef<FMiasmaVeilToFlowPS> PS(ShaderMap);
                FPixelShaderUtils::AddFullscreenPass(
                    GraphBuilder, ShaderMap, RDG_EVENT_NAME("MiasmaVeilToFlow"), PS, P,
                    FIntRect(FIntPoint::ZeroValue, ViewSize),
                    TStaticBlendState<CW_RGB, BO_Add, BF_One, BF_One, BO_Add, BF_One, BF_One>::GetRHI());

            
        }
        // The reprojected versions are what survive to next frame.
        GraphBuilder.QueueTextureExtraction(VeilFaded,        &VeilRT);  
        GraphBuilder.QueueTextureExtraction(FrontReprojected, &DepthFrontRT);

        GraphBuilder.QueueTextureExtraction(ParticlePos, &ParticlePosRT);
        GraphBuilder.QueueTextureExtraction(ParticleVel, &ParticleVelRT);
 

        GraphBuilder.QueueTextureExtraction(BlurTarget,  &BlurTargetRT);
        GraphBuilder.QueueTextureExtraction(LinearDepth, &PrevLinearDepthRT);

        switch (CVarMiasmaDebugView.GetValueOnRenderThread())
        {
        case 1:  PendingDebugTexture = Lightness;        PendingDebugMode = 1; break;
        case 2:  PendingDebugTexture = Redraw;           PendingDebugMode = 0; break;
        case 3:  PendingDebugTexture = Redraw;           PendingDebugMode = 2; break;
        case 4:  PendingDebugTexture = BlurTarget;       PendingDebugMode = 3; break;
        case 5:  PendingDebugTexture = BlurTarget;       PendingDebugMode = 4; break;
        case 6:  PendingDebugTexture = FgDebug;          PendingDebugMode = 0; break;
        case 10: PendingDebugTexture = VeilFaded;        PendingDebugMode = 3; break;
        case 11: PendingDebugTexture = VeilFaded;        PendingDebugMode = 2; break;
        case 12: PendingDebugTexture = FrontReprojected; PendingDebugMode = 1; break;
        case 16: PendingDebugTexture = DiffuseLight;     PendingDebugMode = 0; break;
        case 17: PendingDebugTexture = LightBlur;        PendingDebugMode = 0; break;
        default: break;
        }

    }
    else
    {
        // Same contract as pass 05: the view lands at texel (0,0).
        AddDrawTexturePass(
            GraphBuilder,
            ViewInfo,                                    // FScreenPassViewInfo
            SceneColor.Texture,                          // InputTexture
            LinearColor,                                 // OutputTexture
            ViewRect.Min,                                // InputPosition
            FIntPoint::ZeroValue,                        // OutputPosition
            ViewSize,                                    // Size
            TStaticSamplerState<SF_Point>::GetRHI());    // Sampler
    }


    TArray<FMiasmaFlowDrawItem> FlowItems;
    GatherMiasmaFlowDrawItems(View.Family->Scene, GFrameCounterRenderThread, FlowItems);

    // Flow quads draw in a fixed emitter order: passive smoke drawn premultiplied-over
    // between the burn emitters damps them.
    // Stable sort so equal orders (e.g. several enemies) keep their gather order.
    FlowItems.StableSort([](const FMiasmaFlowDrawItem& A, const FMiasmaFlowDrawItem& B)
    {
        return A.Look.DrawOrder < B.Look.DrawOrder;
    });

    // Finish particle dumps started on an earlier frame.
    for (int32 i = GMiasmaParticleDumps.Num() - 1; i >= 0; --i)
    {
        FMiasmaParticleDump& D = GMiasmaParticleDumps[i];
        if (D.Readback->IsReady())
        {
            int32 Pitch = 0, Height = 0;
            const void* Data = D.Readback->Lock(Pitch, &Height);
            WriteParticleDump(D, Data, Pitch);
            D.Readback->Unlock();
            GMiasmaParticleDumps.RemoveAtSwap(i);
        }
    }

    // Start new ones, one per emitter instance drawn this frame.
    if (GMiasmaParticleDumps.Num() == 0 && GMiasmaDumpParticlesRequested.exchange(false))
    {
        for (int32 i = 0; i < FlowItems.Num(); ++i)
        {
            FRDGTextureRef Tex = GraphBuilder.RegisterExternalTexture(FlowItems[i].ParticleData);
            FMiasmaParticleDump& D = GMiasmaParticleDumps.AddDefaulted_GetRef();
            D.Readback     = MakeUnique<FRHIGPUTextureReadback>(TEXT("MiasmaParticleDump"));
            D.Size         = Tex->Desc.Extent;
            D.Index        = i;
            D.DrawOrder    = FlowItems[i].Look.DrawOrder;
            D.Mode         = (int32)FlowItems[i].Look.Mode;
            D.QuadMag      = FlowItems[i].Look.QuadMag;
            D.QuadMagScale = Settings.QuadMagScale;
            D.ViewOrigin   = (FVector3f)ViewInfo.ViewMatrices.GetViewOrigin();
            D.ViewRight    = (FVector3f)ViewInfo.GetViewRight();
            D.ViewUp       = (FVector3f)ViewInfo.GetViewUp();
            D.ViewForward  = (FVector3f)ViewInfo.GetViewDirection();
            D.ProjX        = (float)ViewInfo.ViewMatrices.GetViewToClip().M[0][0];
            D.ProjY        = (float)ViewInfo.ViewMatrices.GetViewToClip().M[1][1];
            D.ViewSize     = ViewSize;
            AddEnqueueCopyPass(GraphBuilder, D.Readback.Get(), Tex,
                               FResolveRect(0, 0, D.Size.X, D.Size.Y), 0);
        }
    }
    
    
    // --- Pass 12: particle quads into flow ---------------
    // Rasterises each particle as a velocity-stretched quad and blends the result
    // additively into FlowField. Every source loads the existing contents, so any
    // number of emitters accumulate into the same buffer.
    //
    if (CVarMiasmaQuads.GetValueOnRenderThread() != 0)
    {
        // Niagara writes this every frame. Skip rather than draw garbage if it is missing.
        // One draw per live UMiasmaComponent. Each instance owns its particle RT, so
        // ExecIndex() collisions between enemies are gone. Passes accumulate into
        // FlowField because every one of them loads and blends additively.
        struct FQuadSource
        {
            FRDGTextureRef         Texture;
            FRHITexture*         Atlas;     // null = profile / project smoke atlas
            FMiasmaEmitterLook Look;
        };
        TArray<FQuadSource, TInlineAllocator<8>> Sources;
        
        // Already filtered to this view's scene and to buffers written this frame, so
        // the editor world's frozen particles and idle emitters are excluded.
        for (const FMiasmaFlowDrawItem& Item : FlowItems)
        {
            FRDGTextureRef Tex = GraphBuilder.RegisterExternalTexture(Item.ParticleData);
            Sources.Add({Tex, Item.AtlasTexture.GetReference(), Item.Look});
        }
        FRDGTextureRef QuadDepth = GraphBuilder.CreateTexture(
            FRDGTextureDesc::Create2D(ViewSize, PF_DepthStencil, FClearValueBinding::DepthFar,
                TexCreate_DepthStencilTargetable | TexCreate_ShaderResource),
            TEXT("Miasma.QuadDepth"));
        {
            FMiasmaDepthCopyPS::FParameters* DP =
                GraphBuilder.AllocParameters<FMiasmaDepthCopyPS::FParameters>();
            DP->SceneDepthTex     = SceneDepth;
            DP->PointClampSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp>::GetRHI();
            DP->InvViewSize       = FVector2f(1.0f / ViewSize.X, 1.0f / ViewSize.Y);
            DP->DepthUVScale = DepthUVScale;
            DP->DepthUVBias = DepthUVBias;
            DP->RenderTargets.DepthStencil = FDepthStencilBinding(QuadDepth,
                ERenderTargetLoadAction::ENoAction, ERenderTargetLoadAction::ENoAction,
                FExclusiveDepthStencil::DepthWrite_StencilNop);

            TShaderMapRef<FMiasmaDepthCopyPS> DepthCopyPS(ShaderMap);
            FPixelShaderUtils::AddFullscreenPass(GraphBuilder, ShaderMap,
                RDG_EVENT_NAME("MiasmaQuadDepthCopy"), DepthCopyPS, DP,
                FIntRect(FIntPoint::ZeroValue, ViewSize),
                TStaticBlendState<>::GetRHI(),
                TStaticRasterizerState<>::GetRHI(),
                TStaticDepthStencilState<true, CF_Always>::GetRHI(),
                0, ERDGPassFlags::None);
        }

        for (int32 InstIdx = 0; InstIdx < Sources.Num(); ++InstIdx)
        {
            if (!Sources[InstIdx].Texture) { continue; }
            
            const FQuadSource& Src = Sources[InstIdx];
            
            const int32 MaxQuads = FMath::Min(
                CVarMiasmaQuadMax.GetValueOnRenderThread(),
                Src.Texture->Desc.Extent.X);

            if (MaxQuads <= 0) { continue; }

            FMiasmaQuadsParameters* P = GraphBuilder.AllocParameters<FMiasmaQuadsParameters>();
            P->ParticleData      = Src.Texture;

            if (Src.Look.Mode == EMiasmaQuadMode::Sprite)
            {
                P->FlipbookTex = Src.Atlas
                ? RegisterExternalTexture(GraphBuilder, Sources[InstIdx].Atlas, TEXT("Miasma.EmitterAtlas")): SmokeAtlasTex;

                P->Shape             = CVarMiasmaQuadShape.GetValueOnRenderThread();
            }
            else
            {
                P->FlipbookTex = Src.Atlas
                ? RegisterExternalTexture(GraphBuilder, Sources[InstIdx].Atlas, TEXT("Miasma.EmitterAtlas")): WhiteDummy;
                P->Shape             = 1;
            }
            
            P->LinearWrapSampler = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Clamp>::GetRHI();
            P->TranslatedWorldToClip = FMatrix44f(ViewInfo.ViewMatrices.GetTranslatedWorldToClip());
            P->PreViewTranslation  = FVector4f((FVector3f)ViewInfo.ViewMatrices.GetPreViewTranslation(), 0.0f);
            P->ViewRight = FVector4f((FVector3f)ViewInfo.GetViewRight(), 0.0f);
            P->ViewUp = FVector4f((FVector3f)ViewInfo.GetViewUp(), 0.0f);
            P->TargetRes         = FVector2f((float)ViewSize.X, (float)ViewSize.Y);
            P->InvTargetRes      = FVector2f(1.0f / ViewSize.X, 1.0f / ViewSize.Y);
            P->DepthToWorldScale = 100.0f;
            P->ProjScaleY        = (float)ViewInfo.ViewMatrices.GetViewToClip().M[1][1];
            P->ProjScaleX        = (float)ViewInfo.ViewMatrices.GetViewToClip().M[0][0];
            P->ViewForward       = FVector4f((FVector3f)ViewInfo.GetViewDirection(), 0.0f);

            // Per-emitter look. Each line replaces a hardcoded value:
            const FMiasmaEmitterLook& Look = Sources[InstIdx].Look;

            P->InvFrameCount = 1.0f / (float)FMath::Max(1, Look.AtlasColumns); 
            P->InvRowCount   = 1.0f / (float)FMath::Max(1, Look.AtlasRows);   
            P->StretchScale  = Look.StretchScale;                               
            P->MinPixelSize  = Look.MinPixelSize;                               
            P->MaxPixelSize  = (Look.MaxPixelSize > 0.0f)                       
                             ? Look.MaxPixelSize : 1.0e9f;                      
            P->NearFadeMin   = Look.NearFadeMin;                                
            P->NearFadeMax   = Look.NearFadeMax;                                
            P->FarFadeMin    = Look.FarFadeMin;                                 
            P->FarFadeMax    = Look.FarFadeMax;                                 
            P->Mode          = (int32)Look.Mode;
            P->AxisGain      = Look.AxisGain * 100 * Settings.QuadMagScale;

          
            P->FadeScale = Look.FadeScale * Settings.QuadFadeScale;
            P->QuadMag   = Look.QuadMag   * Settings.QuadMagScale * FlowResScale;
            P->LinearDepthTex    = LinearDepth;   // created unconditionally
            P->PointClampSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp>::GetRHI();
            P->RenderTargets.DepthStencil = FDepthStencilBinding(QuadDepth,
        ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ENoAction,
        FExclusiveDepthStencil::DepthRead_StencilNop);
            P->RenderTargets[0]  = FRenderTargetBinding(FlowField, ERenderTargetLoadAction::ELoad);

            TShaderMapRef<FMiasmaQuadsVS> VS(ShaderMap);
            TShaderMapRef<FMiasmaQuadsPS> PS(ShaderMap);
            const int32 NumQuads = MaxQuads;  

            const EMiasmaQuadBlend Blend = Look.Blend;

            GraphBuilder.AddPass(
                RDG_EVENT_NAME("MiasmaQuads [%d] order %d", InstIdx, Src.Look.DrawOrder),
                P, ERDGPassFlags::Raster,
                [P, VS, PS, NumQuads, ViewSize, Blend](FRHICommandList& RHICmdList)
                {
                    FGraphicsPipelineStateInitializer PSOInit;
                    RHICmdList.ApplyCachedRenderTargets(PSOInit);

                    // The PS output is already premultiplied (flow * a) and its alpha is a,
                    // so InverseSourceAlpha works even though the flow target has no alpha.
                    PSOInit.BlendState = (Blend == EMiasmaQuadBlend::Additive)
                        ? TStaticBlendState<CW_RGB, BO_Add, BF_One, BF_One,
                                            BO_Add, BF_One, BF_One>::GetRHI()
                        : TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha,
                                            BO_Add, BF_Zero, BF_InverseSourceAlpha>::GetRHI();
                    PSOInit.RasterizerState   = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
                    PSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_DepthNearOrEqual>::GetRHI();
                    PSOInit.PrimitiveType     = PT_TriangleList;
                    PSOInit.BoundShaderState.VertexDeclarationRHI =
                        GEmptyVertexDeclaration.VertexDeclarationRHI;
                    PSOInit.BoundShaderState.VertexShaderRHI = VS.GetVertexShader();
                    PSOInit.BoundShaderState.PixelShaderRHI  = PS.GetPixelShader();

                    SetGraphicsPipelineState(RHICmdList, PSOInit, 0);
                    SetShaderParameters(RHICmdList, VS, VS.GetVertexShader(), *P);
                    SetShaderParameters(RHICmdList, PS, PS.GetPixelShader(),  *P);

                    RHICmdList.SetViewport(0, 0, 0.0f, (float)ViewSize.X, (float)ViewSize.Y, 1.0f);
                    RHICmdList.DrawPrimitive(0, 2 * NumQuads, 1);   // 2 triangles per quad
                });
        }
    }
    if (FlowReadback.IsValid() && FlowReadback->IsReady())
    {
        int32 RowPitch = 0, Height = 0;
        const void* Data = FlowReadback->Lock(RowPitch, &Height);
        WriteFlowDDS(Data, RowPitch, FlowReadbackSize, FlowReadbackFormat);
        FlowReadback->Unlock();
        FlowReadback.Reset();
    }

    // Start a new dump when the command was issued.
    if (!FlowReadback.IsValid() && GMiasmaDumpFlowRequested.exchange(false))
    {
        FlowReadbackSize   = FlowField->Desc.Extent;
        FlowReadbackFormat = FlowField->Desc.Format;
        FlowReadback = MakeUnique<FRHIGPUTextureReadback>(TEXT("MiasmaFlowDump"));
        AddEnqueueCopyPass(GraphBuilder, FlowReadback.Get(), FlowField,
                           FResolveRect(0, 0, FlowReadbackSize.X, FlowReadbackSize.Y), 0);
    }
    // --- Pass 13: UV flow -------------------------------------
    FRDGTextureRef FlowTarget;
    {
        FRDGTextureDesc Desc = SceneColor.Texture->Desc;
        Desc.Extent  = ViewSize;
        Desc.Flags  |= TexCreate_UAV | TexCreate_ShaderResource;
        Desc.NumMips = 1;
        FlowTarget = GraphBuilder.CreateTexture(Desc, TEXT("Miasma.FlowTarget"));

        AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(FlowTarget), FLinearColor::Black);

        FMiasmaUVFlowCS::FParameters* P =
            GraphBuilder.AllocParameters<FMiasmaUVFlowCS::FParameters>();

        P->ColorTex           = LinearColor;      // pass 05 output, not raw scene colour
        P->FlowField          = FlowField;
        P->LinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
        P->OutFlowTarget      = GraphBuilder.CreateUAV(FlowTarget);
        P->Resolution         = ViewSize;
        P->Time               = View.Family->Time.GetWorldTimeSeconds() * Settings.UVFlowRate;
        P->Amplitude          = 2.0f;   
        P->Bias               = -1.0f;   

   
        TShaderMapRef<FMiasmaUVFlowCS> CS(ShaderMap);
        FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MiasmaUVFlow"),
            ERDGPassFlags::Compute, CS, P,
            FComputeShaderUtils::GetGroupCount(ViewSize, FIntPoint(8, 8)));
    }

        // --- Pass 14: advected vector blur ------------------------
    // Final pass. Marches along the flow field, accumulates pass 13's colour with
    // per-channel dispersion weights, darkens by flow magnitude.
    FRDGTextureRef SmearTarget;
    {
        FRDGTextureDesc Desc = SceneColor.Texture->Desc;
        Desc.Extent  = ViewSize;
        Desc.Flags  |= TexCreate_UAV | TexCreate_ShaderResource;
        Desc.NumMips = 1;
        SmearTarget = GraphBuilder.CreateTexture(Desc, TEXT("Miasma.SmearTarget"));

        const FIntPoint ColorExtent = FlowTarget->Desc.Extent;

        FMiasmaVectorBlurCS::FParameters* P =
            GraphBuilder.AllocParameters<FMiasmaVectorBlurCS::FParameters>();

        P->ColorTex           = FlowTarget;    //pass 13s output
        P->FlowField          = FlowField;     //Shared flow buffer
        P->BlueNoiseTex       = BlueNoiseTex; 
        P->PassthroughTex     = LinearColor;   // Scene color the blur composites over
        P->LinearClampSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
        P->OutSmear           = GraphBuilder.CreateUAV(SmearTarget);

        P->Resolution         = ViewSize;
        P->ColorInvExtent     = FVector2f(1.0f / ColorExtent.X, 1.0f / ColorExtent.Y);
        P->ColorUVMax         = FVector2f((ViewSize.X - 0.5f) / ColorExtent.X,
                                          (ViewSize.Y - 0.5f) / ColorExtent.Y);
        P->FrameIndex         = View.Family->FrameNumber;
        P->MaxTaps            = FMath::Max(1.0f, Settings.SmearMaxTaps);
        P->Dispersion         = 	Settings.SmearDispersion;
        P->DarkenAmount       = Settings.SmearDarken;
        P->DarkenLength       = Settings.SmearDarkenLengthPixels;
        P->DarkenTint         = Settings.SmearDarkenTint;
        P->BlueNoiseValid     = bHasBlueNoise ? 1.0f : 0.0f;

        TShaderMapRef<FMiasmaVectorBlurCS> CS(ShaderMap);
        FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MiasmaVectorBlur"),
            ERDGPassFlags::Compute, CS, P,
            FComputeShaderUtils::GetGroupCount(ViewSize, FIntPoint(8, 8)));
    }

   
    //DEBUG____________________________________________________________________________
    // Blit modes: 0 RGB, 1 red->grey, 2 alpha->grey, 3 signed RG, 4 unsigned RG.
    switch (CVarMiasmaDebugView.GetValueOnRenderThread())
    {
    case 7:  PendingDebugTexture = FlowField;   PendingDebugMode = 3; break;
    case 8:  PendingDebugTexture = FlowField;   PendingDebugMode = 4; break;
    case 9:  PendingDebugTexture = LinearColor; PendingDebugMode = 0; break;
    case 13: PendingDebugTexture = FlowTarget;  PendingDebugMode = 0; break;
    case 14: PendingDebugTexture = SmearTarget; PendingDebugMode = 0; break;
    case 15: PendingDebugTexture = FlowField;   PendingDebugMode = 5; break;
    default: break;
    }

    return FScreenPassTexture(SmearTarget, FIntRect(FIntPoint::ZeroValue, ViewSize));
}

FScreenPassTexture FMiasmaSceneViewExtension::DebugCallback_RenderThread(
    FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessMaterialInputs& Inputs)
{
    const FScreenPassTexture SceneColor = FScreenPassTexture::CopyFromSlice(
        GraphBuilder, Inputs.GetInput(EPostProcessMaterialInput::SceneColor));

    FScreenPassTexture Result = SceneColor;

    if (PendingDebugTexture && SceneColor.IsValid())
    {
        const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(View.GetFeatureLevel());
        Result = MiasmaDebugBlit(GraphBuilder, ShaderMap, PendingDebugTexture,
                                   PendingDebugMode, SceneColor, SceneColor.ViewRect);
    }
    PendingDebugTexture = nullptr;

    // Required when this is the last pass writing to the back buffer — true in Game View.
    if (Inputs.OverrideOutput.IsValid())
    {
        AddDrawTexturePass(GraphBuilder, View, Result, Inputs.OverrideOutput);
        return FScreenPassTexture(Inputs.OverrideOutput.Texture, Inputs.OverrideOutput.ViewRect);
    }
    return Result;
}
