#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Engine/BlendableInterface.h"
#include "MiasmaSettings.h"
#include "MiasmaProfile.generated.h"

class UTexture2D;
class UMiasmaProfile;

namespace Miasma
{
    /** Game-thread cache of the project default. Re-read by RefreshProjectDefaults. */
    MIASMA_API const FMiasmaSettings& GetProjectDefaults();

    /** Call from the game thread when the project settings may have changed. */
    MIASMA_API void RefreshProjectDefaults();

    MIASMA_API const UMiasmaProfile* GetActiveTextureProfile();
}


struct FMiasmaBlendedSettings
{
    FMiasmaSettings Values;
    float AmbientWeight = 0.0f;

   
    void SetBaseValues();
    
    static const FName& GetFName()
    {
        static const FName Name(TEXT("FMiasmaBlendedSettings"));
        return Name;
    }
};

UCLASS(BlueprintType, CollapseCategories, meta = (DisplayName = "Miasma Profile"))
class MIASMA_API UMiasmaProfile : public UDataAsset, public IBlendableInterface
{
    GENERATED_BODY()

public:
    /** 0 = no effect, 1 = full. Multiplied with the volume's own blendable weight. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Miasma",
              meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float BlendWeight = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Miasma",
              meta = (ShowOnlyInnerProperties))
    FMiasmaSettings Settings;

    //~ IBlendableInterface
    virtual void OverrideBlendableSettings(FSceneView& View, float Weight) const override;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Miasma|Textures")
    TSoftObjectPtr<UTexture2D> CubicNoise;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Miasma|Textures")
    TSoftObjectPtr<UTexture2D> DirtMask;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Miasma|Textures")
    TSoftObjectPtr<UTexture2D> DisplacementNoise;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Miasma|Textures")
    TSoftObjectPtr<UTexture2D> BlueNoise;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Miasma|Textures")
    TSoftObjectPtr<UTexture2D> SmokeAtlas;
};