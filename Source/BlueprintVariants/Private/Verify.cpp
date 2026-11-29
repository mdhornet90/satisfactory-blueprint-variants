#include "Verify.h"

#include "BlueprintVariants.h"
#include "BlueprintWorldSave.h"
#include "Buildables/FGBuildable.h"
#include "Buildables/FGBuildableConveyorBelt.h"
#include "Buildables/FGBuildableWire.h"
#include "FGBlueprintSubsystem.h"
#include "FGCircuitConnectionComponent.h"
#include "FGFactoryBlueprintTypes.h"
#include "FGFactoryConnectionComponent.h"
#include "Generate.h"
#include "HAL/FileManager.h"

namespace BlueprintVariants
{
	namespace
	{
		const TCHAR* ReadBackSubfolder = TEXT("readback");
		const int32 MaxDifferencesReported = 5;
		const double MaxRotationDifference = 1e-3; // radians
		const double MaxSplineDifference = 0.01;   // cm

		// Pieces are matched across the two sets by class and position: the transform never moves a piece.
		FString PieceKey(const AActor* Piece)
		{
			const FVector L = Piece->GetActorLocation();
			return FString::Printf(TEXT("%s@%d,%d,%d"), *Piece->GetClass()->GetName(),
				FMath::RoundToInt(L.X), FMath::RoundToInt(L.Y), FMath::RoundToInt(L.Z));
		}

		FString DescribeEnd(const UActorComponent* End)
		{
			return End && End->GetOwner() ? FString::Printf(TEXT("%s.%s"), *PieceKey(End->GetOwner()), *End->GetName()) : TEXT("none");
		}

		class FDifferences
		{
		public:
			void Add(const FString& Where, const FString& What)
			{
				if (Lines.Num() < MaxDifferencesReported)
				{
					Lines.Add(FString::Printf(TEXT("%s: %s"), *Where, *What));
				}
				++Count;
			}
			FString Summary() const
			{
				return Count == 0 ? FString()
					: FString::Printf(TEXT("%d difference%s after reading it back: %s"), Count, Count == 1 ? TEXT("") : TEXT("s"),
						*FString::Join(Lines, TEXT("; ")));
			}
		private:
			TArray<FString> Lines;
			int32 Count = 0;
		};

		FString StageCopyUnderSourceName(const FString& CopyName, const FString& SourceName, FString& OutFolder)
		{
			OutFolder = FString::Printf(TEXT("%s/%s"), ScratchFolder, ReadBackSubfolder);
			IFileManager::Get().MakeDirectory(*OutFolder, true);
			for (const TCHAR* Extension : { TEXT("sbp"), TEXT("sbpcfg") })
			{
				const FString From = FString::Printf(TEXT("%s/%s.%s"), ScratchFolder, *CopyName, Extension);
				const FString To = FString::Printf(TEXT("%s/%s.%s"), *OutFolder, *SourceName, Extension);
				if (IFileManager::Get().Copy(*To, *From) != COPY_OK)
				{
					return FString::Printf(TEXT("couldn't stage %s for reading back"), *From);
				}
			}
			return FString();
		}

		TArray<FString> SortedNames(const TArray<UActorComponent*>& Components)
		{
			TArray<FString> Names;
			for (const UActorComponent* C : Components)
			{
				Names.Add(C->GetName());
			}
			Names.Sort();
			return Names;
		}

		void CompareFactoryConnections(const AFGBuildable* Written, const AFGBuildable* Read, const FString& Key, FDifferences& Diffs)
		{
			TInlineComponentArray<UFGFactoryConnectionComponent*> ReadPorts(Read);
			TInlineComponentArray<UFGFactoryConnectionComponent*> WrittenPorts(Written);
			for (const UFGFactoryConnectionComponent* W : WrittenPorts)
			{
				const UFGFactoryConnectionComponent* const* R = ReadPorts.FindByPredicate(
					[W](const UFGFactoryConnectionComponent* P) { return P->GetFName() == W->GetFName(); });
				const FString Expected = DescribeEnd(W->GetConnection());
				const FString Actual = R ? DescribeEnd((*R)->GetConnection()) : TEXT("(port missing)");
				if (Expected != Actual)
				{
					Diffs.Add(FString::Printf(TEXT("%s.%s"), *Key, *W->GetName()), FString::Printf(TEXT("connected to %s, expected %s"), *Actual, *Expected));
				}
			}
		}

		void CompareSplines(const AFGBuildable* Written, const AFGBuildable* Read, const FString& Key, FDifferences& Diffs)
		{
			const AFGBuildableConveyorBelt* W = Cast<AFGBuildableConveyorBelt>(Written);
			const AFGBuildableConveyorBelt* R = Cast<AFGBuildableConveyorBelt>(Read);
			if (!W || !R)
			{
				return;
			}
			const TArray<FSplinePointData>& A = W->GetSplinePointData();
			const TArray<FSplinePointData>& B = R->GetSplinePointData();
			bool bSame = A.Num() == B.Num();
			for (int32 I = 0; bSame && I < A.Num(); ++I)
			{
				bSame = A[I].Location.Equals(B[I].Location, MaxSplineDifference)
					&& A[I].ArriveTangent.Equals(B[I].ArriveTangent, MaxSplineDifference)
					&& A[I].LeaveTangent.Equals(B[I].LeaveTangent, MaxSplineDifference);
			}
			if (!bSame)
			{
				Diffs.Add(Key, TEXT("belt spline differs"));
			}
		}

		void CompareWireEnds(const AFGBuildable* Written, const AFGBuildable* Read, const FString& Key, FDifferences& Diffs)
		{
			const AFGBuildableWire* W = Cast<AFGBuildableWire>(Written);
			const AFGBuildableWire* R = Cast<AFGBuildableWire>(Read);
			for (int32 End = 0; W && R && End < 2; ++End)
			{
				const FString Expected = DescribeEnd(W->GetConnection(End));
				const FString Actual = DescribeEnd(R->GetConnection(End));
				if (Expected != Actual)
				{
					Diffs.Add(FString::Printf(TEXT("%s end %d"), *Key, End), FString::Printf(TEXT("on %s, expected %s"), *Actual, *Expected));
				}
			}
		}

		void ComparePiece(const AFGBuildable* Written, const AFGBuildable* Read, const FString& Key, FDifferences& Diffs)
		{
			if (Written->GetActorQuat().AngularDistance(Read->GetActorQuat()) > MaxRotationDifference)
			{
				Diffs.Add(Key, FString::Printf(TEXT("rotation %s, expected %s"),
					*Read->GetActorRotation().ToCompactString(), *Written->GetActorRotation().ToCompactString()));
			}
			if (SortedNames(SavedComponentsOf(Written)) != SortedNames(SavedComponentsOf(Read)))
			{
				Diffs.Add(Key, TEXT("saved components differ"));
			}
			CompareFactoryConnections(Written, Read, Key, Diffs);
			CompareSplines(Written, Read, Key, Diffs);
			CompareWireEnds(Written, Read, Key, Diffs);
		}

		FString CompareReadBackWithWritten(const TArray<AFGBuildable*>& Written, const TArray<AFGBuildable*>& Read)
		{
			FDifferences Diffs;
			if (Written.Num() != Read.Num())
			{
				Diffs.Add(TEXT("pieces"), FString::Printf(TEXT("%d read back, %d written"), Read.Num(), Written.Num()));
			}
			TMultiMap<FString, const AFGBuildable*> WrittenByKey;
			for (const AFGBuildable* W : Written)
			{
				WrittenByKey.Add(PieceKey(W), W);
			}
			for (const AFGBuildable* R : Read)
			{
				const FString Key = PieceKey(R);
				const AFGBuildable* const* W = WrittenByKey.Find(Key);
				if (!W)
				{
					Diffs.Add(Key, TEXT("read back but not written"));
					continue;
				}
				ComparePiece(*W, R, Key, Diffs);
				WrittenByKey.RemoveSingle(Key, *W);
			}
			for (const TPair<FString, const AFGBuildable*>& Left : WrittenByKey)
			{
				Diffs.Add(Left.Key, TEXT("written but not read back"));
			}
			return Diffs.Summary();
		}
	}

	FString VerifyCopyByReadingItBack(AFGBlueprintSubsystem* Subsystem, UFGBlueprintDescriptor* SourceDescriptor,
		const FString& CopyName, const TArray<AFGBuildable*>& Written)
	{
		FString Folder;
		const FString StageError = StageCopyUnderSourceName(CopyName, SourceDescriptor->GetBlueprintNameAsString(), Folder);
		if (!StageError.IsEmpty())
		{
			return StageError;
		}
		TArray<AFGBuildable*> Read;
		{
			TGuardValue<FString> Redirect(RedirectBlueprintPath, Folder);
			Subsystem->LoadStoredBlueprint(SourceDescriptor, FTransform::Identity, Read, true);
		}
		const FString Result = Read.Num() == 0 ? TEXT("nothing read back") : CompareReadBackWithWritten(Written, Read);
		DestroyBlueprintWorldPieces(Subsystem, Read);
		return Result;
	}
}
