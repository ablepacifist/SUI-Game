using UnrealBuildTool;

// Editor-only tools: content validation commandlet and import helpers.
public class SUIEditor : ModuleRules
{
	public SUIEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp20;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "SUICore", "SUIData", "SUISim" });
		PrivateDependencyModuleNames.AddRange(new string[] { "UnrealEd" });
	}
}
