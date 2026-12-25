using UnrealBuildTool;

public class TableTennisEditorTarget : TargetRules
{
	public TableTennisEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.V8;
		IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
		ExtraModuleNames.AddRange(new[] { "RallyPhysics", "RallyLink", "RallyVision", "TableTennis" });
	}
}
