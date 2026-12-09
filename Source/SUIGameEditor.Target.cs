using UnrealBuildTool;

public class SUIGameEditorTarget : TargetRules
{
	public SUIGameEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.V7;
		IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_8;
		ExtraModuleNames.AddRange(new string[] { "SUIGame", "SUIEditor", "SUITests" });
	}
}
