// Description tags and generation plans: a port of parseTags() and the [variants] half of plan() in
// ~/satisfactory-homegrown-tools/lib.mjs (the reference implementation). Keep the two in step.
#pragma once

#include "CoreMinimal.h"

namespace BlueprintVariants
{
	// Tags found in a description: [variants], [variants: <words>], [mirror], [mirror: <name>], [generated: ...].
	// Tag names are case-insensitive; a value is what follows the colon, trimmed. Later tags of a kind win.
	struct FTags
	{
		TOptional<FString> Variants;
		TOptional<FString> Mirror;
		TOptional<FString> Generated;
		FString Text; // the description without its tags, trimmed
	};

	FTags ParseTags(const FString& Description);

	// Which row kinds the blueprint has: splitter rows (input side) and merger rows (output side).
	// Unknown when only the description was written (no buildables to look at).
	struct FRows
	{
		bool bKnown = false;
		bool bSplitters = false;
		bool bMergers = false;
	};

	struct FPlannedCopy
	{
		FString Target; // e.g. "Foundry Array 3x1 L-R"
		FString Code;   // e.g. "L-R"
		bool bFlipIn = false;  // reverse the splitter rows
		bool bFlipOut = false; // reverse the merger rows
	};

	// What a [variants] source asks for. Error is set (and Copies empty) when the tag can't be used.
	struct FVariantsPlan
	{
		FString SourceCode; // the source's own side code as written, e.g. "R-R"
		TArray<FPlannedCopy> Copies;
		TArray<FString> NotRequested; // siblings the tag doesn't ask for
		FString Error;
		bool bAssumedSides = false;   // bare [variants] with unknown rows: assumed both sides
	};

	FVariantsPlan PlanVariants(const FString& Name, const FString& TagValue, const FRows& Rows);

	// A copy's description (lib.mjs plan() `describe`): the source text without tags, with the first
	// "input… on the left/right side" and/or "output… on the left/right side" swapped, then a blank line and
	// [generated: from <source code> #<fingerprint>]. Line breaks are \r\n, as the game writes them.
	FString DescribeCopy(const FString& SourceText, const FPlannedCopy& Copy, const FString& SourceCode,
		const FString& Fingerprint, TArray<FString>& OutWarnings);
}
