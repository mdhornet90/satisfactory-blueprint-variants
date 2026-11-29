// Checks a written copy by reading it back through the game's own blueprint loader, into the blueprint world (never the
// player's world), and comparing the result with the pieces it was written from: same pieces (class and position),
// rotations, saved components, every factory connection, belt splines and power wire ends.
// This is the guard against game updates changing how blueprints are written or read: a copy that doesn't survive
// the round trip is reported as failed instead of being kept (M3 will only install copies that pass).
#pragma once

#include "CoreMinimal.h"

class AFGBlueprintSubsystem;
class AFGBuildable;
class UFGBlueprintDescriptor;

namespace BlueprintVariants
{
	// Empty if the copy at <ScratchFolder>/<CopyName>.sbp reads back the same as Written; otherwise what differs.
	// The loader reads by descriptor name, so the copy is staged under the source's name in a sub-folder and read with
	// the source's descriptor, GetSessionBlueprintPath redirected there.
	FString VerifyCopyByReadingItBack(AFGBlueprintSubsystem* Subsystem, UFGBlueprintDescriptor* SourceDescriptor,
		const FString& CopyName, const TArray<AFGBuildable*>& Written);
}
