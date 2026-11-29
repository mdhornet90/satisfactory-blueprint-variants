// M2 pipeline, per planned copy (ROADMAP "Portable in-game blueprint variants", M2). Everything happens in the game's
// separate blueprint world, never the player's world, and files are only written to the scratch folder:
//   1. LoadStoredBlueprint(source descriptor, identity, useBlueprintWorld=true): a fresh copy of the source's pieces
//      (lib.mjs plan(): build() loads a fresh copy every time).
//   2. ReverseLine for the splitter and/or merger rows.
//   3. WriteBlueprintToArchive with the copy's record, GetSessionBlueprintPath redirected to the scratch folder: it
//      serialises and then calls WriteBlueprintToDisk itself (the game's own writer). BlueprintWorldSave.cpp fixes
//      what the writer gets wrong for blueprint-world pieces (components, cost).
//      Side effect: WriteBlueprintToDisk adds the file to the in-memory multiplayer manifest
//      (AddOrModifyEntryToServerManifest). The game compares manifests only in BeginPlay and in network messages,
//      so this is harmless in single-player (and wanted in M3).
//   4. Read the copy back through the game's loader and compare it with the pieces it was written from (Verify.cpp).
//   5. Destroy the spawned pieces.
// No descriptor is created (that's AFGBuildableBlueprintDesigner::SaveBlueprint's job), so nothing shows in the menu.

#include "Generate.h"

#include "BlueprintVariants.h"
#include "BlueprintWorldSave.h"
#include "Buildables/FGBuildable.h"
#include "FGBlueprintSubsystem.h"
#include "FGFactoryBlueprintTypes.h"
#include "HAL/FileManager.h"
#include "ReverseLine.h"
#include "Verify.h"

namespace BlueprintVariants
{
	FString RedirectBlueprintPath;
	bool bGenerating = false;
	const TCHAR* ScratchFolder = TEXT("Z:/home/chris/satisfactory-homegrown-mods/scratch/blueprint-variants-m2");

	namespace
	{
		// Placeholder until the mod's own fingerprint exists (M3); 8 hex digits so the Node tag parser still reads it.
		const TCHAR* PlaceholderFingerprint = TEXT("00000000");

		// What every copy of one source needs.
		struct FGenerationSession
		{
			AFGBlueprintSubsystem* Subsystem = nullptr;
			UFGBlueprintDescriptor* SourceDescriptor = nullptr;
			FBlueprintRecord SourceRecord;
			FIntVector Dimensions;
			FString SourceText; // description without tags
			TArray<FItemAmount> SourceCost;
			const FVariantsPlan* Plan = nullptr;
		};

		// The outcome of one copy: on success the summary line and warnings, otherwise the error.
		struct FCopyResult
		{
			FString Error;
			FString Summary;
			TArray<FString> Warnings;
		};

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

		FString ReverseRequestedRows(const TArray<AFGBuildable*>& Pieces, const FPlannedCopy& Copy, FString& OutSummary)
		{
			TArray<FString> Summary;
			for (const ERowKind Kind : { ERowKind::Splitter, ERowKind::Merger })
			{
				if ((Kind == ERowKind::Splitter && !Copy.bFlipIn) || (Kind == ERowKind::Merger && !Copy.bFlipOut))
				{
					continue;
				}
				const FReverseResult R = ReverseLine(Pieces, Kind);
				for (const FString& Note : R.Notes)
				{
					UE_LOG(LogBlueprintVariants, Log, TEXT("%s: %s"), *Copy.Target, *Note);
				}
				if (!R.Error.IsEmpty())
				{
					return R.Error;
				}
				Summary.Add(FString::Printf(TEXT("%s rows: %d turned, %d belts, %d links"),
					Kind == ERowKind::Splitter ? TEXT("splitter") : TEXT("merger"), R.Attachments, R.Belts, R.Links));
			}
			OutSummary = FString::Join(Summary, TEXT("; "));
			return FString();
		}

		FString WriteCopyToScratch(const FGenerationSession& Session, const FPlannedCopy& Copy, const TArray<AFGBuildable*>& Pieces,
			TArray<FString>& OutWarnings)
		{
			FBlueprintRecord Record = Session.SourceRecord;
			Record.BlueprintName = Copy.Target;
			Record.FilteredBlueprintName = Copy.Target;
			Record.BlueprintDescription = DescribeCopy(Session.SourceText, Copy, Session.Plan->SourceCode, PlaceholderFingerprint, OutWarnings);

			const FString ScratchFile = FString::Printf(TEXT("%s/%s.sbp"), ScratchFolder, *Copy.Target);
			const FDateTime Before = IFileManager::Get().GetTimeStamp(*ScratchFile); // MinValue if there's none yet
			FBlueprintWorldSave Fixups;
			Fixups.SourceCost = Session.SourceCost;
			{
				// WriteBlueprintToArchive writes the files itself (it calls WriteBlueprintToDisk; CL520140), so the
				// redirect has to cover it. Calling it outside the redirect overwrote the real copies (2026-11-29).
				TGuardValue<FString> Redirect(RedirectBlueprintPath, ScratchFolder);
				TGuardValue<FBlueprintWorldSave*> Active(ActiveBlueprintWorldSave, &Fixups);
				Session.Subsystem->WriteBlueprintToArchive(Record, FTransform::Identity, Pieces, Session.Dimensions);
			}
			UE_LOG(LogBlueprintVariants, Log, TEXT("%s: CollectObjects hook %s (%d components added), cost hook %s"), *Copy.Target,
				Fixups.bCollectObjectsHookRan ? TEXT("ran") : TEXT("DIDN'T RUN"), Fixups.ComponentsAdded,
				Fixups.bCostHookRan ? TEXT("ran") : TEXT("DIDN'T RUN"));

			if (!Fixups.bCollectObjectsHookRan || !Fixups.bCostHookRan)
			{
				return TEXT("the game's blueprint writer didn't call CollectObjects/CalculateBlueprintCost as expected (game update?)");
			}
			if (IFileManager::Get().GetTimeStamp(*ScratchFile) <= Before)
			{
				return TEXT("no new .sbp in the scratch folder after WriteBlueprintToArchive");
			}
			UE_LOG(LogBlueprintVariants, Log, TEXT("%s: written to %s"), *Copy.Target, ScratchFolder);
			return FString();
		}

		FCopyResult GenerateOneCopy(const FGenerationSession& Session, const FPlannedCopy& Copy)
		{
			FCopyResult Result;
			TArray<AFGBuildable*> Pieces;
			Session.Subsystem->LoadStoredBlueprint(Session.SourceDescriptor, FTransform::Identity, Pieces, true);
			UE_LOG(LogBlueprintVariants, Log, TEXT("%s: loaded %d pieces into the blueprint world"), *Copy.Target, Pieces.Num());

			Result.Error = Pieces.Num() == 0 ? TEXT("the source loaded no pieces") : ReverseRequestedRows(Pieces, Copy, Result.Summary);
			if (Result.Error.IsEmpty())
			{
				Result.Error = WriteCopyToScratch(Session, Copy, Pieces, Result.Warnings);
			}
			if (Result.Error.IsEmpty())
			{
				Result.Error = VerifyCopyByReadingItBack(Session.Subsystem, Session.SourceDescriptor, Copy.Target, Pieces);
				UE_LOG(LogBlueprintVariants, Log, TEXT("%s: read back %s"), *Copy.Target,
					Result.Error.IsEmpty() ? TEXT("identical") : *Result.Error);
			}
			DestroyBlueprintWorldPieces(Session.Subsystem, Pieces);
			return Result;
		}
	}

	void DestroyBlueprintWorldPieces(AFGBlueprintSubsystem* Subsystem, const TArray<AFGBuildable*>& Spawned)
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

	FGenerateReport GenerateToScratch(AFGBlueprintSubsystem* Subsystem, const FString& SourceName, const FString& SourceDescription,
		const FVariantsPlan& Plan)
	{
		FGenerateReport Report;
		FGenerationSession Session;
		Session.Subsystem = Subsystem;
		Session.Plan = &Plan;
		Session.SourceDescriptor = FindDescriptor(Subsystem, SourceName);
		if (!Session.SourceDescriptor)
		{
			Report.Lines.Add(FString::Printf(TEXT("Can't generate: no menu entry found for \"%s\""), *SourceName));
			Report.Failed = Plan.Copies.Num();
			return Report;
		}
		Subsystem->GetBlueprintRecordForDescriptor(Session.SourceDescriptor, Session.SourceRecord);
		Session.Dimensions = Session.SourceDescriptor->GetDimensionsOnInstance();
		Session.SourceDescriptor->GetBlueprintCost(Session.SourceCost);
		Session.SourceText = ParseTags(SourceDescription).Text;
		IFileManager::Get().MakeDirectory(ScratchFolder, true);

		TGuardValue<bool> Guard(bGenerating, true);
		for (const FPlannedCopy& Copy : Plan.Copies)
		{
			const FCopyResult Result = GenerateOneCopy(Session, Copy);
			if (!Result.Error.IsEmpty())
			{
				++Report.Failed;
				Report.Lines.Add(FString::Printf(TEXT("%s: FAILED, %s"), *Copy.Target, *Result.Error));
				continue;
			}
			++Report.Written;
			Report.Lines.Add(FString::Printf(TEXT("%s: %s"), *Copy.Target, *Result.Summary));
			for (const FString& W : Result.Warnings)
			{
				Report.Lines.Add(FString::Printf(TEXT("  warning: %s"), *W));
			}
		}
		return Report;
	}
}
