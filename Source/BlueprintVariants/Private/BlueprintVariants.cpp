// Blueprint Variants (~/satisfactory-homegrown-tools/ROADMAP.md, "Portable in-game blueprint variants").
// Milestone M2: when a [variants] source is saved in the Blueprint Designer, generate its copies and write them to a
// scratch folder outside the game (Generate.cpp). A description-only edit just reports (copies' descriptions are M3).
//
// Triggers (M1 results, single-player): a designer save calls WriteBlueprintToDisk, WriteBlueprintToArchive (which
// has the buildables, so the row kinds are known) and WriteBlueprintConfigToDisk x2; a description edit in the menu
// calls only WriteBlueprintConfigToDisk x2. The RCO requests (Server_SaveBlueprintInDesigner, ...) never fire in
// single-player, so they aren't hooked. Calls for the same blueprint within Debounce seconds are one event.
// GetSessionBlueprintPath is hooked so the mod's own writes can go to the scratch folder (RedirectBlueprintPath).

#include "BlueprintVariants.h"

#include "BlueprintWorldSave.h"
#include "Buildables/FGBuildable.h"
#include "Containers/Ticker.h"
#include "FGBlueprintSubsystem.h"
#include "FGFactoryBlueprintTypes.h"
#include "Generate.h"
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
			FRows Rows;            // known when WriteBlueprintToArchive ran, i.e. a designer save
			TArray<FString> Calls; // which hooks fired, in order (for the log)
		};

		TMap<FString, FPending> Pending;
		TWeakObjectPtr<AFGBlueprintSubsystem> PendingSubsystem;
		bool bFlushScheduled = false;

		void Flush();

		FPending* Note(AFGBlueprintSubsystem* Subsystem, const FBlueprintRecord& Record, const TCHAR* Call)
		{
			if (bGenerating)
			{
				return nullptr; // the mod's own loads/writes
			}
			UE_LOG(LogBlueprintVariants, Log, TEXT("Hook: %s \"%s\""), Call, *Record.BlueprintName);
			PendingSubsystem = Subsystem;
			FPending& Entry = Pending.FindOrAdd(Record.BlueprintName);
			Entry.Calls.Add(Call);
			Entry.Description = Record.BlueprintDescription;
			Entry.bHaveDescription = true;
			if (!bFlushScheduled)
			{
				bFlushScheduled = true;
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
				{
					Flush();
					return false; // one-shot
				}), Debounce);
			}
			return &Entry;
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

		// The report for one blueprint (generating if it's a designer save of a usable [variants] source), or empty
		// if there's nothing to say in game (untagged, or a generated copy).
		FString Process(AFGBlueprintSubsystem* Subsystem, const FString& Name, const FPending& Entry)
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
				else if (Entry.Rows.bKnown && Subsystem)
				{
					const FGenerateReport Report = GenerateToScratch(Subsystem, Name, Entry.Description, Plan);
					Lines.Add(FString::Printf(TEXT("Wrote %d test cop%s to scratch, each checked by reading it back (not in your menu)%s:"), Report.Written,
						Report.Written == 1 ? TEXT("y") : TEXT("ies"),
						Report.Failed ? *FString::Printf(TEXT(", %d failed"), Report.Failed) : TEXT("")));
					for (const FString& L : Report.Lines)
					{
						Lines.Add(FString::Printf(TEXT("  %s"), *L));
					}
				}
				else
				{
					Lines.Add(TEXT("Description changed. Would update the descriptions of:"));
					for (const FPlannedCopy& Copy : Plan.Copies)
					{
						Lines.Add(FString::Printf(TEXT("  %s"), *Copy.Target));
					}
					if (Plan.bAssumedSides)
					{
						Lines.Add(TEXT("(Description change only: rows not checked, both sides assumed.)"));
					}
				}
				if (Plan.Error.IsEmpty() && Plan.NotRequested.Num() > 0)
				{
					Lines.Add(FString::Printf(TEXT("Not requested by the tag: %s"), *FString::Join(Plan.NotRequested, TEXT(", "))));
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
			Lines.Add(TEXT("Test build: your blueprint folder wasn't touched."));
			return FString::Join(Lines, TEXT("\n"));
		}

		void Flush()
		{
			bFlushScheduled = false;
			TMap<FString, FPending> Batch = MoveTemp(Pending);
			Pending.Reset();
			AFGBlueprintSubsystem* Subsystem = PendingSubsystem.Get();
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
				const FString Message = Process(Subsystem, It.Key, Entry);
				if (Message.IsEmpty())
				{
					continue;
				}
				UE_LOG(LogBlueprintVariants, Log, TEXT("Report:\n%s"), *Message);
				PushNotification(Subsystem ? Subsystem->GetWorld() : nullptr, NotificationTitle, Message);
			}
		}
	}
}

void FBlueprintVariantsModule::StartupModule()
{
#if !WITH_EDITOR
	using namespace BlueprintVariants;

	InstallBlueprintWorldSaveHooks();

	SUBSCRIBE_METHOD_AFTER(AFGBlueprintSubsystem::WriteBlueprintToArchive,
		[](const FBlueprintHeader& Header, AFGBlueprintSubsystem* Self, const FBlueprintRecord& Record,
		   const FTransform& Origin, const TArray<AFGBuildable*>& Buildables, FIntVector Dimensions)
		{
			if (FPending* Entry = Note(Self, Record, TEXT("WriteBlueprintToArchive")))
			{
				Entry->Rows = RowsOf(Buildables);
			}
		});

	SUBSCRIBE_METHOD_AFTER(AFGBlueprintSubsystem::WriteBlueprintToDisk,
		[](const bool& bOk, AFGBlueprintSubsystem* Self, const FBlueprintRecord& Record)
		{
			Note(Self, Record, bOk ? TEXT("WriteBlueprintToDisk") : TEXT("WriteBlueprintToDisk(failed)"));
		});

	SUBSCRIBE_METHOD_AFTER(AFGBlueprintSubsystem::WriteBlueprintConfigToDisk,
		[](const bool& bOk, AFGBlueprintSubsystem* Self, const FBlueprintRecord& Record)
		{
			Note(Self, Record, bOk ? TEXT("WriteBlueprintConfigToDisk") : TEXT("WriteBlueprintConfigToDisk(failed)"));
		});

	// The mod's own writes go to RedirectBlueprintPath while it's set (WriteBlueprintToDisk calls this directly).
	SUBSCRIBE_METHOD(AFGBlueprintSubsystem::GetSessionBlueprintPath,
		[](auto& Scope, AFGBlueprintSubsystem* Self)
		{
			if (!RedirectBlueprintPath.IsEmpty())
			{
				// Call the original first, then override. For a function returning a struct by value, SML 3.12 copies
				// the result into the caller's return slot by assignment (NativeHookManager.h, ApplyCallUserTypeByValue),
				// and only the original constructs that slot: overriding without calling it made FString's assignment
				// free a garbage pointer and crashed the game (2026-11-29).
				Scope(Self);
				UE_LOG(LogBlueprintVariants, Log, TEXT("GetSessionBlueprintPath redirected to %s"), *RedirectBlueprintPath);
				Scope.Override(RedirectBlueprintPath);
			}
		});

	UE_LOG(LogBlueprintVariants, Log, TEXT("Blueprint Variants (M2, writes to scratch only): hooks installed"));
#endif
}

IMPLEMENT_MODULE(FBlueprintVariantsModule, BlueprintVariants)
