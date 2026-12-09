using UnrealBuildTool;

// Unit actors, visual binding, effects, audio, outlines and environment.
public class SUIPresentation : ModuleRules
{
	public SUIPresentation(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp20;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "SUICore", "SUIData", "SUISim" });
		PrivateDependencyModuleNames.AddRange(new string[] { "RenderCore", "Json", "Niagara" });
	}
}
