using UnrealBuildTool;

// Slate HUD: top bar, selection panel, radar, overlays, flight HUDs and debug readout.
public class SUIUI : ModuleRules
{
	public SUIUI(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp20;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "SUICore", "SUIData", "SUISim", "SUIPresentation", "SUIControl" });
		PrivateDependencyModuleNames.AddRange(new string[] { "Slate", "SlateCore", "InputCore", "RenderCore", "RHI" });
	}
}
