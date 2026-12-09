using UnrealBuildTool;

public class LevelAnchor : ModuleRules
{
    public LevelAnchor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[] {
            "Core", "CoreUObject", "Engine", "InputCore", "ApplicationCore", "AppFramework", "Slate", "SlateCore",
            "LevelEditor", "UnrealEd", "EditorFramework", "ToolMenus", "TypedElementFramework",
            "EditorInteractiveToolsFramework", "InteractiveToolsFramework"
        });
    }
}
