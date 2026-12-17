using UnrealBuildTool;

public class WorkHourTracker : ModuleRules
{
    public WorkHourTracker(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new string[] {
            "Core", "CoreUObject", "Engine", "EngineSettings",
            "ApplicationCore", "Slate", "SlateCore", "ToolMenus"
        });
    }
}
