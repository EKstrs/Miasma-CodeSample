using UnrealBuildTool;
using System.IO;

public class Miasma : ModuleRules
{
	public Miasma(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[] { "Niagara"});
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "Projects",
			"RenderCore", "RHI", "Renderer", "Niagara", "NiagaraCore", "DeveloperSettings"
		});

		// FViewInfo / FSceneTextures live in Renderer's private headers.
		PrivateIncludePaths.AddRange(new string[]
		{
			Path.Combine(EngineDirectory, "Source/Runtime/Renderer/Private"),
			Path.Combine(EngineDirectory, "Source/Runtime/Renderer/Internal"),
		});
	}
}