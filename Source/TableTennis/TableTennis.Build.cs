using UnrealBuildTool;

public class TableTennis : ModuleRules
{
	public TableTennis(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		// Several files use the same names for their own helpers, such as TestFlags in the tests,
		// so they can't share one merged source file.
		bUseUnity = false;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "RallyPhysics", "RallyLink", "RallyVision", "ControlRig", "RigVM", "UMG" });
		PrivateDependencyModuleNames.AddRange(new[] { "InputCore", "EnhancedInput", "AnimationCore", "AudioMixer", "Niagara", "ProceduralMeshComponent", "Slate", "SlateCore" });
		PublicIncludePaths.Add(ModuleDirectory);
	}
}
