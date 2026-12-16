#pragma once
#include "CoreMinimal.h"
#include "PooledRenderTarget.h"
#include "Modules/ModuleManager.h"

class FMiasmaSceneViewExtension;

class FMiasmaModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	TSharedPtr<FMiasmaSceneViewExtension, ESPMode::ThreadSafe> ViewExtension;
	FDelegateHandle PostEngineInitHandle;
	
	TRefCountPtr<IPooledRenderTarget> BlurTargetRT;
	TRefCountPtr<IPooledRenderTarget> PrevLinearDepthRT;
};