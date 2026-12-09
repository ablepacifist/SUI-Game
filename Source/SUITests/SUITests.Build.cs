using UnrealBuildTool;

// Editor-only automation tests for every module.
public class SUITests : ModuleRules
{
	public SUITests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp20;
		// Each test file keeps its own small helpers - Frigate, Patrol... - in an anonymous namespace. Merged, "unity"
		// compilation would put two files' helpers in one unit and clash whenever the grouping shifts, so compile the
		// test files one by one.
		bUseUnity = false;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "SUICore", "SUIData", "SUISim", "SUIPresentation", "SUIControl", "SUIUI", "SUIGame" });
		PrivateDependencyModuleNames.AddRange(new string[] { "UnrealEd", "Json", "JsonUtilities", "Slate", "SlateCore", "InputCore", "EnhancedInput" });
	}
}
