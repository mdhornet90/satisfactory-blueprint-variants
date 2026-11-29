// Row reversal on live buildables: a port of reverseLine() in ~/satisfactory-homegrown-tools/lib.mjs (the reference
// implementation). Works on the saved data the Node version edits: the attachments' rotation, the belts' spline points
// (mSplineData) and the connection components' mConnectedComponent.
#pragma once

#include "CoreMinimal.h"

class AFGBuildable;

namespace BlueprintVariants
{
	enum class ERowKind { Splitter, Merger };

	struct FReverseResult
	{
		int32 Attachments = 0;
		int32 Belts = 0;
		int32 Links = 0;
		FString Error; // set if nothing usable was produced
		TArray<FString> Notes; // e.g. which rotation path was used
	};

	FReverseResult ReverseLine(const TArray<AFGBuildable*>& Buildables, ERowKind Kind);
}
