using UnrealBuildTool;

// The simulation world: units, motion, combat, squadrons, AI and match. No Engine dependency.
public class SUISim : ModuleRules
{
	public SUISim(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp20;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "SUICore", "SUIData" });
		PrivateDependencyModuleNames.AddRange(new string[] {  });
	}
}
