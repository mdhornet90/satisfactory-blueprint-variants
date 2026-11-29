#include "BlueprintWorldSave.h"

#include "BlueprintVariants.h"
#include "Buildables/FGBuildable.h"
#include "FGBlueprintSubsystem.h"
#include "FGFactoryBlueprintTypes.h"
#include "FGSaveInterface.h"
#include "Patching/NativeHookManager.h"

namespace BlueprintVariants
{
	FBlueprintWorldSave* ActiveBlueprintWorldSave = nullptr;

	namespace
	{
		void AppendMissingSavedComponents(const TArray<AFGBuildable*>& Pieces, TArray<UObject*>& ObjectsToSerialize)
		{
			TSet<UObject*> Already(ObjectsToSerialize);
			for (const AFGBuildable* Piece : Pieces)
			{
				for (UActorComponent* Component : SavedComponentsOf(Piece))
				{
					if (!Already.Contains(Component))
					{
						Already.Add(Component);
						ObjectsToSerialize.Add(Component);
						++ActiveBlueprintWorldSave->ComponentsAdded;
					}
				}
			}
		}

		void ReplaceWithSourceCost(TArray<FBlueprintItemAmount>& Cost)
		{
			Cost.Reset();
			for (FItemAmount Amount : ActiveBlueprintWorldSave->SourceCost)
			{
				Cost.Emplace(Amount);
			}
		}
	}

	TArray<UActorComponent*> SavedComponentsOf(const AFGBuildable* Piece)
	{
		TArray<UActorComponent*> Saved;
		if (!IsValid(Piece))
		{
			return Saved;
		}
		TInlineComponentArray<UActorComponent*> Components(Piece);
		for (UActorComponent* Component : Components)
		{
			if (Component && Component->GetClass()->ImplementsInterface(UFGSaveInterface::StaticClass())
				&& IFGSaveInterface::Execute_ShouldSave(Component))
			{
				Saved.Add(Component);
			}
		}
		return Saved;
	}

	void InstallBlueprintWorldSaveHooks()
	{
#if !WITH_EDITOR
		SUBSCRIBE_METHOD_AFTER(AFGBlueprintSubsystem::CollectObjects,
			[](AFGBlueprintSubsystem* Self, TArray<AFGBuildable*>& Pieces, TArray<UObject*>& ObjectsToSerialize)
			{
				if (ActiveBlueprintWorldSave)
				{
					ActiveBlueprintWorldSave->bCollectObjectsHookRan = true;
					AppendMissingSavedComponents(Pieces, ObjectsToSerialize);
				}
			});

		// The FBlueprintItemAmount overload is the one WriteBlueprintToArchive calls (it calls the FItemAmount one).
		SUBSCRIBE_METHOD_EXPLICIT_AFTER(
			void (AFGBlueprintSubsystem::*)(const TArray<AFGBuildable*>&, TArray<FBlueprintItemAmount>&) const,
			AFGBlueprintSubsystem::CalculateBlueprintCost,
			[](const AFGBlueprintSubsystem* Self, const TArray<AFGBuildable*>& Pieces, TArray<FBlueprintItemAmount>& Cost)
			{
				if (ActiveBlueprintWorldSave)
				{
					ActiveBlueprintWorldSave->bCostHookRan = true;
					ReplaceWithSourceCost(Cost);
				}
			});
#endif
	}
}
