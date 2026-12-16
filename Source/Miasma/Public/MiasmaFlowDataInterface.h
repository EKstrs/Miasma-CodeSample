#pragma once

#include "CoreMinimal.h"
#include "MiasmaEmitterPreset.h"
#include "NiagaraDataInterface.h"
#include "RendererInterface.h"
#include "MiasmaFlowDataInterface.generated.h"


class FSceneInterface;
struct FMiasmaFlowDrawItem
{
	TRefCountPtr<IPooledRenderTarget> ParticleData;
	FMiasmaEmitterLook Look;
	FTextureRHIRef AtlasTexture;
};

void GatherMiasmaFlowDrawItems(const FSceneInterface* Scene, uint64 Frame, TArray<FMiasmaFlowDrawItem>& OutItems);

bool HasAnyMiasmaFlowInstances(const FSceneInterface* Scene);

UCLASS(EditInlineNew, Category = "Miasma", meta = (DisplayName = "Miasma Flow"))

class MIASMA_API UMiasmaFlowDataInterface : public UNiagaraDataInterface
{
	GENERATED_BODY()

public:
	explicit UMiasmaFlowDataInterface(const FObjectInitializer& ObjectInitializer);
	// Startup: "add me to Niagara's type menus"
	virtual void PostInitProperties() override;

	// Emitter compile: "can you run on CPU / GPU?"  -> GPU only
	virtual bool CanExecuteOnTarget(ENiagaraSimTarget Target) const override;

	virtual bool InitPerInstanceData(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance) override;
	virtual void DestroyPerInstanceData(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance) override;
	virtual int32 PerInstanceDataSize() const override;

	virtual void ProvidePerInstanceDataForRenderThread(void* DataForRenderThread, void* PerInstanceData, const FNiagaraSystemInstanceID& SystemInstance) override;


	virtual void BuildShaderParameters(FNiagaraShaderParametersBuilder& ShaderParametersBuilder) const override;
	virtual void SetShaderParameters(const FNiagaraDataInterfaceSetShaderParametersContext& Context) const override;

	UPROPERTY(EditAnywhere, Category = "Miasma", meta = (DisplayName = "Miasma Preset"), meta = (ToolTip = "Preset for the emitter | If not set, uses project default | if neither, uses empty preset"))
	TObjectPtr<UMiasmaEmitterPreset> MiasmaEmitterPreset; 

	/** Determines if this DataInterface is the same as another.*/
	virtual bool Equals(const UNiagaraDataInterface* Other) const override;

	
#if WITH_EDITORONLY_DATA
	virtual void GetParameterDefinitionHLSL(const FNiagaraDataInterfaceGPUParamInfo& ParamInfo,FString& OutHLSL) override;

	virtual bool GetFunctionHLSL(const FNiagaraDataInterfaceGPUParamInfo& ParamInfo,const FNiagaraDataInterfaceGeneratedFunction& FunctionInfo, int FunctionInstanceIndex, FString& OutHLSL) override;
	virtual bool AppendCompileHash(FNiagaraCompileHashVisitor* InVisitor) const override;

	virtual void GetFeedback(UNiagaraSystem* Asset, UNiagaraComponent* Component,
						 TArray<FNiagaraDataInterfaceError>& OutErrors,
						 TArray<FNiagaraDataInterfaceFeedback>& OutWarnings,
						 TArray<FNiagaraDataInterfaceFeedback>& OutInfo) override;

protected:

	virtual void GetFunctionsInternal(TArray<FNiagaraFunctionSignature>& OutFunctions) const override;
#endif

	virtual bool CopyToInternal(UNiagaraDataInterface* Destination) const override;

private:
	static const FName WriteParticleName;

	void UpdateMiasmaEmitterPreset(struct FNDIMiasmaFlowInstanceData* InstanceData) const;
};