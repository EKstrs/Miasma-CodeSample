// Miasma EmitterPreset.h
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "MiasmaEmitterPreset.generated.h"

class UTexture2D;

UENUM(BlueprintType)
enum class EMiasmaQuadBlend : uint8
{
	Additive          UMETA(DisplayName = "Additive"),
	PremultipliedOver UMETA(DisplayName = "Premultiplied Over"),  // nearer particles replace flow
};

UENUM(BlueprintType)
enum class EMiasmaQuadMode : uint8
{
	Sprite UMETA(DisplayName = "Sprite"),
	VectorStamp  UMETA(DisplayName = "Vector Stamp"),
	VelocityAligned	UMETA(DisplayName = "Velocity Aligned"),
};

USTRUCT(BlueprintType)
struct FMiasmaEmitterLook
{
	GENERATED_BODY()

	/** Flow draw order: lower values draw first. Default order:
 *  1 Type1, 2 Type2, 3 Type3, 4 Passive E1, 5 Type5, 6 Passive E2,
 *  7 Type7, 8 Passive E3/E4, 9 Type8 (eraser, always last). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Output")
	int32 DrawOrder = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Output")
	EMiasmaQuadBlend Blend = EMiasmaQuadBlend::Additive;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Output")
	EMiasmaQuadMode Mode = EMiasmaQuadMode::Sprite;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Output",  meta = (EditCondition = "Mode != EMiasmaQuadMode::Sprite", EditConditionHides))
	FVector2f AxisGain =  FVector2f(-300, 0);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Atlas", meta = (ClampMin = "1"))
	int32 AtlasColumns = 32;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Atlas", meta = (ClampMin = "1"))
    int32 AtlasRows = 1;

    /** 1/cm.*/
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Shape")
    float StretchScale = 0.003f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Shape")
    float MinPixelSize = 1.0f;

    /** 0 = uncapped. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Shape")
    float MaxPixelSize = 0.0f;

    /** Reciprocal of the soft-occlusion distance, 1/cm. 0 disables. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Fades")
    float FadeScale = 9.412e-4f;

    /** Fades IN with distance, cm. Max <= Min disables. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Fades")
    float NearFadeMin = 0.0f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Fades")
    float NearFadeMax = 0.0f;

    /** Fades OUT with distance, cm. Max <= Min disables. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Fades")
    float FarFadeMin = 0.0f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Fades")
    float FarFadeMax = 0.0f;

    /** Flow gain. Niagara writes the 0..1 curve into MagScale. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Output",  meta = (EditCondition = "Mode == EMiasmaQuadMode::Sprite", EditConditionHides))
    float QuadMag = 2500.f;
};


/** One emitter type's flow look, shared by every enemy that uses it. */
UCLASS(BlueprintType, meta = (DisplayName = "Miasma Emitter Preset"))
class MIASMA_API UMiasmaEmitterPreset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Miasma",
			  meta = (ShowOnlyInnerProperties))
	FMiasmaEmitterLook Look;

	/** SPRITE MODE: The flipbook Look.AtlasColumns/AtlasRows describe. On the same asset on purpose, so a
	 *  layout can't end up on the wrong texture. Null = the profile / project smoke atlas.
	 *
	 *  STAMP MODE: Holds RG Vector Texture, Import as linear with sRGB off (BC5), NULL = Uniform white
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Miasma|Atlas")
	TObjectPtr<UTexture2D> Atlas = nullptr;
};

namespace Miasma
{
	/** Project Settings > Miasma  > Default Emitter Preset. Game thread. May be null. */
	MIASMA_API const UMiasmaEmitterPreset* GetDefaultEmitterPreset();
}

