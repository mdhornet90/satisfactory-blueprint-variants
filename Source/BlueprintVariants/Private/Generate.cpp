// M2 pipeline, per planned copy (ROADMAP "Portable in-game blueprint variants", M2):
//   1. LoadStoredBlueprint(source descriptor, identity, useBlueprintWorld=true): a fresh copy of the source's pieces in
//      the game's separate blueprint world (lib.mjs plan(): build() loads a fresh copy every time).
//   2. ReverseLine for the splitter and/or merger rows.
//   3. A record for the copy: the source's record with the copy's name and description.
//   4. WriteBlueprintToArchive(record, identity, pieces, dimensions), then WriteBlueprintToDisk(record) with
//      GetSessionBlueprintPath redirected to the scratch folder (the game's own writer, outside the game folder).
//      Known side effect: WriteBlueprintToDisk also adds the file to the in-memory multiplayer manifest
//      (AddOrModifyEntryToServerManifest); harmless in single-player, gone on reload, and wanted in M3.
//   5. Destroy the spawned pieces.
// No descriptor is created (that's AFGBuildableBlueprintDesigner::SaveBlueprint's job), so nothing shows in the menu.

#include "Generate.h"

#include "BlueprintVariants.h"
#include "Buildables/FGBuildable.h"
#include "FGBlueprintSubsystem.h"
#include "FGFactoryBlueprintTypes.h"
#include "HAL/FileManager.h"
#include "ReverseLine.h"

namespace BlueprintVariants
{
	FString RedirectBlueprintPath;
	bool bGenerating = false;
	const TCHAR* ScratchFolder = TEXT("Z:/home/chris/satisfactory-homegrown-mods/scratch/blueprint-variants-m2");

	namespace
	{
		// Placeholder until the mod's own fingerprint exists (M3); 8 hex digits so the Node tag parser still reads it.
		const TCHAR* PlaceholderFingerprint = TEXT("00000000");

		UFGBlueprintDescriptor* FindDescriptor(AFGBlueprintSubsystem* Subsystem, const FString& Name)
		{
			TArray<UFGBlueprintDescriptor*> All;
			Subsystem->GetBlueprintDescriptors_Internal(All);
			for (UFGBlueprintDescriptor* Desc : All)
			{
				if (Desc && Desc->GetBlueprintNameAsString() == Name)
				{
					return Desc;
				}
			}
			return nullptr;
		}

		int32 WorldBuildableCount(AFGBlueprintSubsystem* Subsystem)
		{
			return Subsystem->mBlueprintWorldBuildables.Num();
		}

		// Destroys the pieces we spawned and drops them from the subsystem's (public) list of blueprint-world buildables.
		void Cleanup(AFGBlueprintSubsystem* Subsystem, const TArray<AFGBuildable*>& Spawned)
		{
			for (AFGBuildable* B : Spawned)
			{
				if (IsValid(B))
				{
					Subsystem->mBlueprintWorldBuildables.Remove(B);
					B->Destroy();
				}
			}
		}
	}

	FGenerateReport GenerateToScratch(AFGBlueprintSubsystem* Subsystem, const FString& SourceName, const FString& SourceDescription,
		const FVariantsPlan& Plan)
	{
		FGenerateReport Report;
		UFGBlueprintDescriptor* SourceDesc = FindDescriptor(Subsystem, SourceName);
		if (!SourceDesc)
		{
			Report.Lines.Add(FString::Printf(TEXT("Can't generate: no menu entry found for \"%s\""), *SourceName));
			Report.Failed = Plan.Copies.Num();
			return Report;
		}
		FBlueprintRecord SourceRecord;
		Subsystem->GetBlueprintRecordForDescriptor(SourceDesc, SourceRecord);
		const FIntVector Dimensions = SourceDesc->GetDimensionsOnInstance();
		const FString SourceText = ParseTags(SourceDescription).Text;
		IFileManager::Get().MakeDirectory(ScratchFolder, true);

		TGuardValue<bool> Guard(bGenerating, true);
		for (const FPlannedCopy& Copy : Plan.Copies)
		{
			const int32 Before = WorldBuildableCount(Subsystem);
			TArray<AFGBuildable*> Pieces;
			Subsystem->LoadStoredBlueprint(SourceDesc, FTransform::Identity, Pieces, true);
			const int32 Loaded = WorldBuildableCount(Subsystem);
			UE_LOG(LogBlueprintVariants, Log, TEXT("%s: loaded %d pieces into the blueprint world (world list %d -> %d)"),
				*Copy.Target, Pieces.Num(), Before, Loaded);
			if (Pieces.Num() == 0)
			{
				Report.Lines.Add(FString::Printf(TEXT("%s: FAILED, the source loaded no pieces"), *Copy.Target));
				++Report.Failed;
				continue;
			}

			FString Error;
			TArray<FString> Summary, Notes;
			for (const ERowKind Kind : { ERowKind::Splitter, ERowKind::Merger })
			{
				if ((Kind == ERowKind::Splitter && !Copy.bFlipIn) || (Kind == ERowKind::Merger && !Copy.bFlipOut) || !Error.IsEmpty())
				{
					continue;
				}
				const FReverseResult R = ReverseLine(Pieces, Kind);
				Notes.Append(R.Notes);
				if (!R.Error.IsEmpty())
				{
					Error = R.Error;
					break;
				}
				Summary.Add(FString::Printf(TEXT("%s rows: %d turned, %d belts, %d links"),
					Kind == ERowKind::Splitter ? TEXT("splitter") : TEXT("merger"), R.Attachments, R.Belts, R.Links));
			}
			for (const FString& Note : Notes)
			{
				UE_LOG(LogBlueprintVariants, Log, TEXT("%s: %s"), *Copy.Target, *Note);
			}

			if (Error.IsEmpty())
			{
				TArray<FString> Warnings;
				FBlueprintRecord Record = SourceRecord;
				Record.BlueprintName = Copy.Target;
				Record.FilteredBlueprintName = Copy.Target;
				Record.BlueprintDescription = DescribeCopy(SourceText, Copy, Plan.SourceCode, PlaceholderFingerprint, Warnings);
				Subsystem->WriteBlueprintToArchive(Record, FTransform::Identity, Pieces, Dimensions);
				bool bWritten;
				{
					TGuardValue<FString> Redirect(RedirectBlueprintPath, ScratchFolder);
					bWritten = Subsystem->WriteBlueprintToDisk(Record);
				}
				if (bWritten)
				{
					++Report.Written;
					Report.Lines.Add(FString::Printf(TEXT("%s: %s"), *Copy.Target, *FString::Join(Summary, TEXT("; "))));
					for (const FString& W : Warnings)
					{
						Report.Lines.Add(FString::Printf(TEXT("  warning: %s"), *W));
					}
					UE_LOG(LogBlueprintVariants, Log, TEXT("%s: written to %s (multiplayer manifest gets an in-memory entry for it; harmless in single-player)"),
						*Copy.Target, ScratchFolder);
				}
				else
				{
					Error = TEXT("WriteBlueprintToDisk failed");
				}
			}
			if (!Error.IsEmpty())
			{
				++Report.Failed;
				Report.Lines.Add(FString::Printf(TEXT("%s: FAILED, %s"), *Copy.Target, *Error));
			}

			Cleanup(Subsystem, Pieces);
			UE_LOG(LogBlueprintVariants, Log, TEXT("%s: cleaned up (world list now %d)"), *Copy.Target, WorldBuildableCount(Subsystem));
		}
		return Report;
	}
}
