using UnrealBuildTool;

// Primary game module: game mode, sim subsystem, battle controller, sandboxes and unit factory.
public class SUIGame : ModuleRules
{
	public SUIGame(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp20;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "SUICore", "SUIData", "SUISim", "SUIPresentation", "SUIControl", "SUIUI" });
		PrivateDependencyModuleNames.AddRange(new string[] { "Slate", "SlateCore" });
	}
}
