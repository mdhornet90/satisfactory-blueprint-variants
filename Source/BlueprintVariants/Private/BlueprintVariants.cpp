// Blueprint Variants, milestone M1 ("listen only"; ~/satisfactory-homegrown-tools/ROADMAP.md, "Portable in-game
// blueprint variants"). When a blueprint is saved or its description changes, read its tags and report what the mod
// *would* generate, as an in-game notification and in FactoryGame.log. Writes nothing.
//
// It also logs every hooked call (which function, which blueprint), because M1's other job is to find out which
// game functions fire for which player action:
//   AFGBlueprintSubsystem::WriteBlueprintToArchive   (serialises the designer's buildables; gives us the row kinds)
//   AFGBlueprintSubsystem::WriteBlueprintToDisk       (.sbp)
//   AFGBlueprintSubsystem::WriteBlueprintConfigToDisk (.sbpcfg; the game writes it three times per save)
//   UFGBlueprintRemoteCallObject::Server_SaveBlueprintInDesigner / Server_SetBlueprintRecordData (the requests)
// Calls for the same blueprint within Debounce seconds are combined into one event.

#include "BlueprintVariants.h"

#include "Buildables/FGBuildable.h"
#include "Containers/Ticker.h"
#include "FGBlueprintSubsystem.h"
#include "FGFactoryBlueprintTypes.h"
#include "Notify.h"
#include "Patching/NativeHookManager.h"
#include "VariantTags.h"

DEFINE_LOG_CATEGORY(LogBlueprintVariants);

namespace BlueprintVariants
{
	namespace
	{
		constexpr float Debounce = 0.5f;
		const TCHAR* NotificationTitle = TEXT("Blueprint tools"); // POC parity (ROADMAP, "In-game notifications")

		struct FPending
		{
			FString Description;
			bool bHaveDescription = false;
			FRows Rows;
			TArray<FString> Calls; // which hooks fired, in order (for the log)
		};

		TMap<FString, FPending> Pending;
		TWeakObjectPtr<UWorld> PendingWorld;
		bool bFlushScheduled = false;

		void Flush();

		FPending& Note(UWorld* World, const FString& Name, const TCHAR* Call)
		{
			UE_LOG(LogBlueprintVariants, Log, TEXT("Hook: %s \"%s\""), Call, *Name);
			if (World)
			{
				PendingWorld = World;
			}
			FPending& Entry = Pending.FindOrAdd(Name);
			Entry.Calls.Add(Call);
			if (!bFlushScheduled)
			{
				bFlushScheduled = true;
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
				{
					Flush();
					return false; // one-shot
				}), Debounce);
			}
			return Entry;
		}

		void NoteRecord(UWorld* World, const FBlueprintRecord& Record, const TCHAR* Call)
		{
			FPending& Entry = Note(World, Record.BlueprintName, Call);
			Entry.Description = Record.BlueprintDescription;
			Entry.bHaveDescription = true;
		}

		FRows RowsOf(const TArray<AFGBuildable*>& Buildables)
		{
			// Same test as lib.mjs: typePath includes ConveyorAttachmentSplitter_C / ConveyorAttachmentMerger_C
			// (plain splitters and mergers only; smart and programmable splitters are other classes).
			FRows Rows;
			Rows.bKnown = true;
			for (const AFGBuildable* Buildable : Buildables)
			{
				if (!Buildable)
				{
					continue;
				}
				const FString ClassName = Buildable->GetClass()->GetName();
				Rows.bSplitters |= ClassName.Contains(TEXT("ConveyorAttachmentSplitter_C"));
				Rows.bMergers |= ClassName.Contains(TEXT("ConveyorAttachmentMerger_C"));
			}
			return Rows;
		}

		// The report for one blueprint, or empty if there's nothing to say in game (untagged, or a generated copy).
		FString Report(const FString& Name, const FPending& Entry)
		{
			const FTags Tags = ParseTags(Entry.Description);
			if (Tags.Generated.IsSet())
			{
				UE_LOG(LogBlueprintVariants, Log, TEXT("\"%s\" is a generated copy ([generated: %s]); never used as a source"),
					*Name, *Tags.Generated.GetValue());
				return FString();
			}
			TArray<FString> Lines;
			if (Tags.Variants.IsSet())
			{
				const FVariantsPlan Plan = PlanVariants(Name, Tags.Variants.GetValue(), Entry.Rows);
				if (!Plan.Error.IsEmpty())
				{
					Lines.Add(FString::Printf(TEXT("Can't generate from it: %s"), *Plan.Error));
				}
				else
				{
					Lines.Add(TEXT("Would generate:"));
					for (const FPlannedCopy& Copy : Plan.Copies)
					{
						Lines.Add(FString::Printf(TEXT("  %s"), *Copy.Target));
					}
					if (Plan.NotRequested.Num() > 0)
					{
						Lines.Add(FString::Printf(TEXT("Not requested by the tag: %s"), *FString::Join(Plan.NotRequested, TEXT(", "))));
					}
					if (Plan.bAssumedSides)
					{
						Lines.Add(TEXT("(Description change only: rows not checked, both sides assumed.)"));
					}
				}
			}
			if (Tags.Mirror.IsSet())
			{
				Lines.Add(TEXT("[mirror]: not handled by this version (planned for 1.1)."));
			}
			if (Lines.Num() == 0)
			{
				return FString();
			}
			Lines.Insert(FString::Printf(TEXT("%s saved."), *Name), 0);
			Lines.Add(TEXT("Test build: nothing was written."));
			return FString::Join(Lines, TEXT("\n"));
		}

		void Flush()
		{
			bFlushScheduled = false;
			TMap<FString, FPending> Batch = MoveTemp(Pending);
			Pending.Reset();
			UWorld* World = PendingWorld.Get();
			for (const TPair<FString, FPending>& It : Batch)
			{
				const FPending& Entry = It.Value;
				UE_LOG(LogBlueprintVariants, Log, TEXT("Event \"%s\": calls [%s], rows %s"), *It.Key,
					*FString::Join(Entry.Calls, TEXT(", ")),
					!Entry.Rows.bKnown ? TEXT("unknown")
						: *FString::Printf(TEXT("splitters %d, mergers %d"), Entry.Rows.bSplitters, Entry.Rows.bMergers));
				if (!Entry.bHaveDescription)
				{
					continue;
				}
				const FString Message = Report(It.Key, Entry);
				if (Message.IsEmpty())
				{
					continue;
				}
				UE_LOG(LogBlueprintVariants, Log, TEXT("Report:\n%s"), *Message);
				PushNotification(World, NotificationTitle, Message);
			}
		}
	}
}

void FBlueprintVariantsModule::StartupModule()
{
#if !WITH_EDITOR
	using namespace BlueprintVariants;

	SUBSCRIBE_METHOD_AFTER(AFGBlueprintSubsystem::WriteBlueprintToArchive,
		[](const FBlueprintHeader& Header, AFGBlueprintSubsystem* Self, const FBlueprintRecord& Record,
		   const FTransform& Origin, const TArray<AFGBuildable*>& Buildables, FIntVector Dimensions)
		{
			FPending& Entry = Note(Self->GetWorld(), Record.BlueprintName, TEXT("WriteBlueprintToArchive"));
			Entry.Rows = RowsOf(Buildables);
			Entry.Description = Record.BlueprintDescription;
			Entry.bHaveDescription = true;
		});

	SUBSCRIBE_METHOD_AFTER(AFGBlueprintSubsystem::WriteBlueprintToDisk,
		[](const bool& bOk, AFGBlueprintSubsystem* Self, const FBlueprintRecord& Record)
		{
			NoteRecord(Self->GetWorld(), Record, bOk ? TEXT("WriteBlueprintToDisk") : TEXT("WriteBlueprintToDisk(failed)"));
		});

	SUBSCRIBE_METHOD_AFTER(AFGBlueprintSubsystem::WriteBlueprintConfigToDisk,
		[](const bool& bOk, AFGBlueprintSubsystem* Self, const FBlueprintRecord& Record)
		{
			NoteRecord(Self->GetWorld(), Record, bOk ? TEXT("WriteBlueprintConfigToDisk") : TEXT("WriteBlueprintConfigToDisk(failed)"));
		});

	// The requests (diagnostics only: they show which player action started the writes).
	SUBSCRIBE_METHOD_VIRTUAL_AFTER(UFGBlueprintRemoteCallObject::Server_SaveBlueprintInDesigner_Implementation,
		GetMutableDefault<UFGBlueprintRemoteCallObject>(),
		[](UFGBlueprintRemoteCallObject* Self, AFGBuildableBlueprintDesigner* Designer, AFGPlayerController* Controller,
		   FBlueprintRecord Record, FBlueprintCategoryRecord CategoryRecord, FBlueprintSubCategoryRecord SubCategoryRecord)
		{
			Note(Self->GetWorld(), Record.BlueprintName, TEXT("Server_SaveBlueprintInDesigner"));
		});

	SUBSCRIBE_METHOD_VIRTUAL_AFTER(UFGBlueprintRemoteCallObject::Server_SetBlueprintRecordData_Implementation,
		GetMutableDefault<UFGBlueprintRemoteCallObject>(),
		[](UFGBlueprintRemoteCallObject* Self, const TArray<FBlueprintRecord>& Records)
		{
			for (const FBlueprintRecord& Record : Records)
			{
				NoteRecord(Self->GetWorld(), Record, TEXT("Server_SetBlueprintRecordData"));
			}
		});

	UE_LOG(LogBlueprintVariants, Log, TEXT("Blueprint Variants (M1, listen only): hooks installed"));
#endif
}

IMPLEMENT_MODULE(FBlueprintVariantsModule, BlueprintVariants)
