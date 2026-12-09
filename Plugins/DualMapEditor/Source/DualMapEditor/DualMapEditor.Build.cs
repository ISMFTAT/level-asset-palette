using UnrealBuildTool;

public class DualMapEditor : ModuleRules
{
    public DualMapEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine", "UnrealEd", "Slate", "SlateCore",
            "AssetRegistry", "ContentBrowser", "ToolMenus", "InputCore", "ApplicationCore", "LevelEditor"
        });
        if (Target.Platform == UnrealTargetPlatform.Win64)
        {
            PrivateDependencyModuleNames.Add("MainFrame");
            PublicSystemLibraries.Add("user32.lib");
        }
    }
}
