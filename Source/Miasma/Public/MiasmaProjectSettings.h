
#pragma once

#include "MiasmaProfile.h"
#include "Engine/DeveloperSettings.h"
#include "MiasmaProjectSettings.generated.h"


class UTexture2D;
class UMiasmaEmitterPreset;

UCLASS(config = Game, defaultconfig, meta = (DisplayName = "Miasma"))
class MIASMA_API UMiasmaProjectSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	/** Applied to every view before any volume blends over it. */
	UPROPERTY(EditAnywhere, config, Category = "Miasma")
	TSoftObjectPtr<UMiasmaProfile> DefaultProfile;


	UPROPERTY(EditAnywhere, config, Category = "Miasma|Textures")
	TSoftObjectPtr<UTexture2D> CubicNoise;

	UPROPERTY(EditAnywhere, config, Category = "Miasma|Textures")
	TSoftObjectPtr<UTexture2D> DirtMask;

	UPROPERTY(EditAnywhere, config, Category = "Miasma|Textures")
	TSoftObjectPtr<UTexture2D> DisplacementNoise;

	UPROPERTY(EditAnywhere, config, Category = "Miasma|Textures")
	TSoftObjectPtr<UTexture2D> BlueNoise;

	UPROPERTY(EditAnywhere, config, Category = "Miasma|Textures")
	TSoftObjectPtr<UTexture2D> SmokeAtlas;

	/** Look for any emitter slot with no preset. Null = FMiasmaEmitterLook defaults. */
	UPROPERTY(EditAnywhere, config, Category = "Miasma|Emitters")
	TSoftObjectPtr<UMiasmaEmitterPreset> DefaultEmitterPreset;
};