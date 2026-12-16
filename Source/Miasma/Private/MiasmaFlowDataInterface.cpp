#include "MiasmaFlowDataInterface.h"

#include "NiagaraCompileHashVisitor.h"
#include "NiagaraShaderParametersBuilder.h"
#include "NiagaraSystemInstance.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphDefinitions.h"
#include "RenderGraphUtils.h"
#include "TextureResource.h"
#include "Debugging/SlateDebugging.h"
#include "Engine/Texture2D.h"
#include "UObject/Class.h"
#include "NiagaraComponent.h"
#include "Engine/World.h"
#include "Logging/TokenizedMessage.h"
#include "UObject/PrintStaleReferencesOptions.h"

#define LOCTEXT_NAMESPACE "MiasmaFlowDataInterface"


struct FNDIMiasmaFlowProxy;
const FName UMiasmaFlowDataInterface::WriteParticleName(TEXT("WriteParticle"));
static const TCHAR* MiasmaFlowShaderFile = TEXT("/Miasma/MiasmaFlowDataInterface.ush");


/** Live particles per emitter instance. Also the width of the particle data texture:
 *  one column per particle, 4 rows, RGBA32f = 32 KB. Writes past this are dropped by
 *  the GPU with no error, so the shader range-checks against it. */
static constexpr int32 MaxParticlesPerEmitter = 512;

namespace
{
	BEGIN_SHADER_PARAMETER_STRUCT(FShaderParameters,)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, ParticleData)
	END_SHADER_PARAMETER_STRUCT()
}

struct FNDIMiasmaFlowInstanceData
{
	FSceneInterface* Scene = nullptr;
	FMiasmaEmitterLook Look;
	FTextureRHIRef AtlasTexture;
};

struct FNDIMiasmaFlowInstanceData_RT
{
	TRefCountPtr<IPooledRenderTarget> ParticleData;
	uint64 LastWriteFrame = 0;
	const FSceneInterface* Scene = nullptr;
	FMiasmaEmitterLook Look;
	FTextureRHIRef AtlasTexture;
};

static TSet<FNDIMiasmaFlowProxy*>& GetMiasmaFlowProxyRegistry()
{
	check(IsInRenderingThread());
	static TSet<FNDIMiasmaFlowProxy*> Registry;
	return Registry;
}


struct FNDIMiasmaFlowProxy : public FNiagaraDataInterfaceProxy
{
	static FRDGTextureRef EnsureParticleTexture(FRDGBuilder& GraphBuilder, FNDIMiasmaFlowInstanceData_RT& InstanceData_RT)
	{
		FRDGTextureRef Texture = nullptr;
		if (!InstanceData_RT.ParticleData.IsValid())
		{
			FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(FIntPoint(MaxParticlesPerEmitter, 4), PF_A32B32G32R32F,
			                                                 FClearValueBinding::Black,
			                                                 ETextureCreateFlags::UAV |
			                                                 ETextureCreateFlags::ShaderResource);
			Texture = GraphBuilder.CreateTexture(Desc, TEXT("Miasma.ParticleData"));
			InstanceData_RT.ParticleData = GraphBuilder.ConvertToExternalTexture(Texture);
		}
		else
		{
			Texture = GraphBuilder.RegisterExternalTexture(InstanceData_RT.ParticleData);
		}

		return Texture;
	}

	virtual int32 PerInstanceDataPassedToRenderThreadSize() const override { return sizeof(FNDIMiasmaFlowInstanceData); }

	static void ProvidePerInstanceDataForRenderThread(void* InDataForRenderThread, void* InDataFromGameThread,
	                                                  const FNiagaraSystemInstanceID& SystemInstance)
	{
		// initialize the render thread instance data into the pre-allocated memory
		FNDIMiasmaFlowInstanceData* DataForRenderThread = new(InDataForRenderThread) FNDIMiasmaFlowInstanceData();

		const FNDIMiasmaFlowInstanceData* DataFromGameThread = static_cast<FNDIMiasmaFlowInstanceData*>(
			InDataFromGameThread);
		*DataForRenderThread = *DataFromGameThread;
	}

	virtual void
	ConsumePerInstanceDataFromGameThread(void* PerInstanceData, const FNiagaraSystemInstanceID& InstanceID) override
	{
		FNDIMiasmaFlowInstanceData* InstanceDataFromGT = static_cast<FNDIMiasmaFlowInstanceData*>(PerInstanceData);

		if (!SystemInstancesToInstanceData_RT.Contains(InstanceID))
		{
			GetMiasmaFlowProxyRegistry().Add(this);
		}
		FNDIMiasmaFlowInstanceData_RT& InstanceData = SystemInstancesToInstanceData_RT.FindOrAdd(InstanceID);
		InstanceData.Scene = InstanceDataFromGT->Scene;
		InstanceData.Look = InstanceDataFromGT->Look;
		InstanceData.AtlasTexture = InstanceDataFromGT->AtlasTexture;

		// we call the destructor here to clean up the GT data. Without this we could be leaking memory.
		InstanceDataFromGT->~FNDIMiasmaFlowInstanceData();
	}


	virtual ~FNDIMiasmaFlowProxy()
	{
		GetMiasmaFlowProxyRegistry().Remove(this);
	}

	TMap<FNiagaraSystemInstanceID, FNDIMiasmaFlowInstanceData_RT> SystemInstancesToInstanceData_RT;
};

void GatherMiasmaFlowDrawItems(const FSceneInterface* Scene, uint64 Frame,
                                 TArray<FMiasmaFlowDrawItem>& OutItems)
{
	for (FNDIMiasmaFlowProxy* Proxy : GetMiasmaFlowProxyRegistry())
	{
		for (const auto& Pair : Proxy->SystemInstancesToInstanceData_RT)
		{
			if (Pair.Value.Scene != Scene) continue;
			if (Pair.Value.LastWriteFrame != Frame) continue;
			if (!Pair.Value.ParticleData) continue;
			FMiasmaFlowDrawItem& Item = OutItems.AddDefaulted_GetRef();
			Item.ParticleData = Pair.Value.ParticleData;
			Item.Look = Pair.Value.Look;
			Item.AtlasTexture = Pair.Value.AtlasTexture;
		}
	}
}

bool HasAnyMiasmaFlowInstances(const FSceneInterface* Scene)
{
	for (FNDIMiasmaFlowProxy* Proxy : GetMiasmaFlowProxyRegistry())
	{
		for (const auto& Pair : Proxy->SystemInstancesToInstanceData_RT)
		{
			if (Pair.Value.Scene == Scene)
			{
				return true;
			}
		}
	}
	return false;
}


bool UMiasmaFlowDataInterface::InitPerInstanceData(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance)
{
	FNDIMiasmaFlowInstanceData* InstanceData = new(PerInstanceData) FNDIMiasmaFlowInstanceData;
	if (const UWorld* World = SystemInstance->GetWorld())
	{
		InstanceData->Scene = World->Scene;
	}
	UpdateMiasmaEmitterPreset(InstanceData);

	return true;
}

void UMiasmaFlowDataInterface::DestroyPerInstanceData(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance)
{
	FNDIMiasmaFlowInstanceData* InstanceData = static_cast<FNDIMiasmaFlowInstanceData*>(PerInstanceData);
	InstanceData->~FNDIMiasmaFlowInstanceData();

	ENQUEUE_RENDER_COMMAND(RemoveProxy)
	(
		[RT_Proxy=GetProxyAs<FNDIMiasmaFlowProxy>(), InstanceID=SystemInstance->GetId()](
		FRHICommandListImmediate& CmdList)
		{
			RT_Proxy->SystemInstancesToInstanceData_RT.Remove(InstanceID);
			if (RT_Proxy->SystemInstancesToInstanceData_RT.IsEmpty())
			{
				GetMiasmaFlowProxyRegistry().Remove(RT_Proxy);
			}
		}
	);
}

int32 UMiasmaFlowDataInterface::PerInstanceDataSize() const
{
	return sizeof(FNDIMiasmaFlowInstanceData);
}

void UMiasmaFlowDataInterface::ProvidePerInstanceDataForRenderThread(void* DataForRenderThread, void* PerInstanceData,
                                                                       const FNiagaraSystemInstanceID& SystemInstance)
{
	FNDIMiasmaFlowInstanceData* InstanceData = static_cast<FNDIMiasmaFlowInstanceData*>(PerInstanceData);
	UpdateMiasmaEmitterPreset(InstanceData);
	FNDIMiasmaFlowProxy::ProvidePerInstanceDataForRenderThread(DataForRenderThread, PerInstanceData, SystemInstance);
}


void UMiasmaFlowDataInterface::PostInitProperties()
{
	Super::PostInitProperties();

	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		UE_LOG(LogTemp, Warning, TEXT("Miasma Flow DI: registered"));
		ENiagaraTypeRegistryFlags Flags = ENiagaraTypeRegistryFlags::AllowAnyVariable |
			ENiagaraTypeRegistryFlags::AllowParameter;
		FNiagaraTypeRegistry::Register(FNiagaraTypeDefinition(GetClass()), Flags);
	}
}

bool UMiasmaFlowDataInterface::CanExecuteOnTarget(ENiagaraSimTarget Target) const
{
	return Target == ENiagaraSimTarget::GPUComputeSim;
}


#if WITH_EDITORONLY_DATA
void UMiasmaFlowDataInterface::GetParameterDefinitionHLSL(const FNiagaraDataInterfaceGPUParamInfo& ParamInfo,
                                                            FString& OutHLSL)
{
	const TMap<FString, FStringFormatArg> TemplateArgs =
	{
		{TEXT("ParameterName"), ParamInfo.DataInterfaceHLSLSymbol},
		{TEXT("MaxParticles"), MaxParticlesPerEmitter},
	};
	AppendTemplateHLSL(OutHLSL, MiasmaFlowShaderFile, TemplateArgs);
}

bool UMiasmaFlowDataInterface::GetFunctionHLSL(const FNiagaraDataInterfaceGPUParamInfo& ParamInfo,
                                                 const FNiagaraDataInterfaceGeneratedFunction& FunctionInfo,
                                                 int FunctionInstanceIndex, FString& OutHLSL)
{
	return FunctionInfo.DefinitionName == WriteParticleName;
}

bool UMiasmaFlowDataInterface::AppendCompileHash(FNiagaraCompileHashVisitor* InVisitor) const
{
	if (!Super::AppendCompileHash(InVisitor))
	{
		return false;
	}

	InVisitor->UpdateShaderFile(MiasmaFlowShaderFile);
	InVisitor->UpdateShaderParameters<FShaderParameters>();
	return true;
}

void UMiasmaFlowDataInterface::GetFeedback(UNiagaraSystem* Asset, UNiagaraComponent* Component,
											 TArray<FNiagaraDataInterfaceError>& OutErrors,
											 TArray<FNiagaraDataInterfaceFeedback>& OutWarnings,
											 TArray<FNiagaraDataInterfaceFeedback>& OutInfo)
{
	Super::GetFeedback(Asset, Component, OutErrors, OutWarnings, OutInfo);
	

	if (MiasmaEmitterPreset == nullptr && Miasma::GetDefaultEmitterPreset() == nullptr)
	{
		OutWarnings.Emplace(
			LOCTEXT("NoPresetDetail",
				"No Miasma Emitter Preset is set, and the project has no Default Emitter Preset, so "
				"this emitter draws with fallback values. Set a preset below (to create one: Data->DataAsset-MiasmaEmitterPreset), or "
				"set a project default in Project Settings > Plugins > Miasma."),
			LOCTEXT("NoPresetSummary", "No emitter preset"),
			FNiagaraDataInterfaceFix());
	}
	const UMiasmaEmitterPreset* Preset = MiasmaEmitterPreset
		? MiasmaEmitterPreset.Get()
		: Miasma::GetDefaultEmitterPreset();

	if (Preset && Preset->Look.Mode != EMiasmaQuadMode::Sprite && Preset->Atlas && Preset->Atlas->SRGB)
	{
		OutWarnings.Emplace(
			LOCTEXT("ModeOrAtlasWrongDetail",
				"The preset's mode is not sprite but the atlas is set to a texture using sRGB. Disable sRGB or use different emitter mode"),
			LOCTEXT("ModeOrAtlasWrongSummary", "Vector texture is sRGB"),
			FNiagaraDataInterfaceFix());
	}
	
}
void UMiasmaFlowDataInterface::GetFunctionsInternal(TArray<FNiagaraFunctionSignature>& OutFunctions) const
{
	FNiagaraFunctionSignature Sig;
	Sig.Name = WriteParticleName;
	Sig.Description = LOCTEXT("WriteParticleName Function description", "Write particle into flow buffer");
	Sig.bMemberFunction = true;
	Sig.bRequiresExecPin = true;
	Sig.AddInput(FNiagaraVariable(FNiagaraTypeDefinition(GetClass()), TEXT("Miasma flow interface")));
	Sig.AddInput(FNiagaraVariable(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Execute")));
	Sig.AddInput(FNiagaraVariable(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Position")));
	Sig.AddInput(FNiagaraVariable(FNiagaraTypeDefinition::GetVec2Def(), TEXT("SpriteSize")));
	Sig.AddInput(FNiagaraVariable(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Velocity")));
	Sig.AddInput(FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("SpriteRotation")));
	Sig.AddInput(FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Alpha")));
	Sig.AddInput(FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Frame")));
	Sig.AddInput(FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("MagScale")));
	Sig.AddInput(FNiagaraVariable(FNiagaraTypeDefinition::GetIntDef(), TEXT("AtlasRow")));
	OutFunctions.Add(Sig);
}
#endif


UMiasmaFlowDataInterface::UMiasmaFlowDataInterface(FObjectInitializer const& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Proxy.Reset(new FNDIMiasmaFlowProxy());
}


void UMiasmaFlowDataInterface::BuildShaderParameters(FNiagaraShaderParametersBuilder& ShaderParametersBuilder) const
{
	ShaderParametersBuilder.AddNestedStruct<FShaderParameters>();
}

void UMiasmaFlowDataInterface::SetShaderParameters(
	const FNiagaraDataInterfaceSetShaderParametersContext& Context) const
{
	FNDIMiasmaFlowProxy& DIProxy = Context.GetProxy<FNDIMiasmaFlowProxy>();
	FNDIMiasmaFlowInstanceData_RT* InstanceData_RT =
		DIProxy.SystemInstancesToInstanceData_RT.Find(Context.GetSystemInstanceID());
	check(InstanceData_RT);

	FShaderParameters* Parameters = Context.GetParameterNestedStruct<FShaderParameters>();
	if (!Context.IsResourceBound(&Parameters->ParticleData))
	{
		return;
	}

	// Clear runs in SetShaderParams instead of PreStage.
	// PreStage runs whenever niagara ticks emitter. In here we know the texture is about to be written thus we can clear it safely. 

	FRDGBuilder& GraphBuilder = Context.GetGraphBuilder();
	FRDGTextureRef Texture = FNDIMiasmaFlowProxy::EnsureParticleTexture(GraphBuilder, *InstanceData_RT);
	FRDGTextureUAVRef UAV = GraphBuilder.CreateUAV(Texture);

	// Once per frame, ahead of the first dispatch that writes it. Stale columns from dead
	// particles hold alpha 0 and cull in the VS. LastWriteFrame is also what the gather
	// checks, so a buffer is only drawn on frames Niagara actually wrote it.
	if (InstanceData_RT->LastWriteFrame != GFrameCounterRenderThread)
	{
		AddClearUAVPass(GraphBuilder, UAV, FLinearColor::Transparent);
		InstanceData_RT->LastWriteFrame = GFrameCounterRenderThread;
	}

	Parameters->ParticleData = UAV;
}


bool UMiasmaFlowDataInterface::Equals(const UNiagaraDataInterface* Other) const
{
	if (!Super::Equals(Other)) { return false; }

	if (const UMiasmaFlowDataInterface* FDI = Cast<UMiasmaFlowDataInterface>(Other))
	{
		return FDI->MiasmaEmitterPreset == MiasmaEmitterPreset;
	}

	return false;
}

bool UMiasmaFlowDataInterface::CopyToInternal(UNiagaraDataInterface* Destination) const
{
	if (!Super::CopyToInternal(Destination)) { return false; }

	if (UMiasmaFlowDataInterface* FDI = Cast<UMiasmaFlowDataInterface>(Destination))
	{
		FDI->MiasmaEmitterPreset = this->MiasmaEmitterPreset;
		return true;
	}
	return false;
}

void UMiasmaFlowDataInterface::UpdateMiasmaEmitterPreset(FNDIMiasmaFlowInstanceData* InstanceData) const
{
	const UMiasmaEmitterPreset* Preset = MiasmaEmitterPreset
		? MiasmaEmitterPreset.Get()
		: Miasma::GetDefaultEmitterPreset();
	InstanceData->AtlasTexture = nullptr;
	InstanceData->Look = FMiasmaEmitterLook();

	if (Preset)
	{
		InstanceData->Look = Preset->Look;
		
		if (const UTexture2D* Atlas = Preset->Atlas)
		{
			if (const FTextureResource* Resource = Atlas->GetResource())
			{
				InstanceData->AtlasTexture = Resource->TextureRHI;
			}
		}
	}
}
#undef LOCTEXT_NAMESPACE
