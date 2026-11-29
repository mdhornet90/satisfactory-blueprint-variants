// M2: generate the planned copies of a [variants] source and write them to a scratch folder outside the game.
#pragma once

#include "CoreMinimal.h"
#include "VariantTags.h"

class AFGBlueprintSubsystem;

namespace BlueprintVariants
{
	// While set (non-empty), AFGBlueprintSubsystem::GetSessionBlueprintPath() returns this folder instead (see the hook
	// in BlueprintVariants.cpp), so the game's own WriteBlueprintToDisk writes there.
	extern FString RedirectBlueprintPath;
	// True while the mod itself loads/writes blueprints; the hooks ignore those calls.
	extern bool bGenerating;

	// Scratch folder for M2 (Chris's machine only; a setting in M4). Z: is Proton's view of the Linux root.
	extern const TCHAR* ScratchFolder;

	struct FGenerateReport
	{
		TArray<FString> Lines; // one or more per copy, for the notification and the log
		int32 Written = 0;
		int32 Failed = 0;
	};

	FGenerateReport GenerateToScratch(AFGBlueprintSubsystem* Subsystem, const FString& SourceName, const FString& SourceDescription,
		const FVariantsPlan& Plan);

	// Destroys pieces the mod spawned in the blueprint world and drops them from the subsystem's list of them.
	void DestroyBlueprintWorldPieces(AFGBlueprintSubsystem* Subsystem, const TArray<class AFGBuildable*>& Spawned);
}
