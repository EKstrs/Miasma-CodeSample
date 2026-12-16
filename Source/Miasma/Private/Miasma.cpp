#include "Miasma.h"
#include "MiasmaSceneViewExtension.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "ShaderCore.h"
#include "SceneViewExtension.h"

#define LOCTEXT_NAMESPACE "FMiasmaModule"

void FMiasmaModule::StartupModule()
{
	// Must run at PostConfigInit, before the shader compiler starts.
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Miasma"));
	check(Plugin.IsValid());

	const FString ShaderDir = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Shaders"));
	AddShaderSourceDirectoryMapping(TEXT("/Miasma"), ShaderDir);

	// GEngine does not exist at PostConfigInit, and NewExtension registers against it.
	// Defer until the engine is up.
	PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddLambda([this]()
	{
		ViewExtension = FSceneViewExtensions::NewExtension<FMiasmaSceneViewExtension>();
	});
}

void FMiasmaModule::ShutdownModule()
{
	if (PostEngineInitHandle.IsValid())
	{
		FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
		PostEngineInitHandle.Reset();
	}
	ViewExtension.Reset();
}

#undef LOCTEXT_NAMESPACE
IMPLEMENT_MODULE(FMiasmaModule, Miasma)