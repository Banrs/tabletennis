using UnrealBuildTool;

public class RallyVision : ModuleRules
{
	public RallyVision(ReadOnlyTargetRules Target) : base(Target)
	{
		// The camera code uses reference counting, which the shared headers were not compiled for.
		PCHUsage = PCHUsageMode.NoPCHs;
		bEnableObjCAutomaticReferenceCounting = true;
		bEnableObjCExceptions = true;
		PublicDependencyModuleNames.Add("Core");
		if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			PublicFrameworks.AddRange(new[] { "AVFoundation", "CoreImage", "CoreML", "CoreMedia", "CoreVideo", "ImageIO", "Vision" });
		}
	}
}
