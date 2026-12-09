using UnrealBuildTool;

// Input setup, RTS camera, selection, orders, possession and chase cameras.
public class SUIControl : ModuleRules
{
	public SUIControl(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp20;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "SUICore", "SUIData", "SUISim", "SUIPresentation" });
		PrivateDependencyModuleNames.AddRange(new string[] {  });
	}
}
