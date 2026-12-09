using UnrealBuildTool;

// IDs, commands, command queue and recorder, sim clock, seeded random, events, units.
public class SUICore : ModuleRules
{
	public SUICore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp20;

		PublicDependencyModuleNames.AddRange(new string[] { "Core" });
		PrivateDependencyModuleNames.AddRange(new string[] {  });
	}
}
