// Makes the game's own blueprint writer (AFGBlueprintSubsystem::WriteBlueprintToArchive) work on pieces that live in
// the blueprint world, so generating copies never puts anything into the player's world. The writer assumes its pieces
// are in the subsystem's (main) world, and from the blueprint world it (CL520140, 2026-11-29):
//   - drops every component: CollectObjects' FFastSaveReferenceCollector only allows the main world's levels, so
//     only the pieces themselves (passed in directly) get saved. Each actor still lists its components by name.
//   - writes an empty cost list: CalculateBlueprintCost adds up dismantle refunds, and blueprint-world pieces have
//     none (CanDismantle is false for them).
// Two after-hooks fix that while a write is active: CollectObjects gets the missing components appended, and the cost
// is replaced by the source's (a variant has exactly the source's pieces, so exactly its cost). Each hook records
// that it ran, so a game update that renames or bypasses either function fails the copy instead of writing a broken one.
#pragma once

#include "CoreMinimal.h"
#include "ItemAmount.h"

class AFGBuildable;

namespace BlueprintVariants
{
	struct FBlueprintWorldSave
	{
		TArray<FItemAmount> SourceCost;
		bool bCollectObjectsHookRan = false;
		int32 ComponentsAdded = 0;
		bool bCostHookRan = false;
	};

	// Non-null only while the mod writes a copy (Generate.cpp); the hooks do nothing otherwise.
	extern FBlueprintWorldSave* ActiveBlueprintWorldSave;

	void InstallBlueprintWorldSaveHooks();

	// Each piece's components that the save system writes: they implement IFGSaveInterface and ShouldSave() is true.
	// (Matches the component list the game writes into each actor's save header; Verify.cpp relies on it too.)
	TArray<UActorComponent*> SavedComponentsOf(const AFGBuildable* Piece);
}
