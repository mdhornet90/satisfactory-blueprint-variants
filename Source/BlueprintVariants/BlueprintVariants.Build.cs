using UnrealBuildTool;

public class BlueprintVariants : ModuleRules
{
	public BlueprintVariants(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp20;

		// UMG/Slate for the notification widget. FactoryGame and DummyHeaders follow the Alpakit C++ template,
		// so SML's and the game's headers resolve.
		PrivateDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Engine",
			"UMG", "Slate", "SlateCore",
			"DummyHeaders",
			"FactoryGame", "SML",
		});
	}
}
