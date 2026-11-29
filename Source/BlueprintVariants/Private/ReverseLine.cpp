#include "ReverseLine.h"

#include "Buildables/FGBuildable.h"
#include "Buildables/FGBuildableConveyorBelt.h"
#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "FGFactoryConnectionComponent.h"

namespace BlueprintVariants
{
	namespace
	{
		// lib.mjs PORT_SWAP
		const TMap<FString, FString>& PortSwap(ERowKind Kind)
		{
			static const TMap<FString, FString> Splitter = {
				{ TEXT("Input1"), TEXT("Output1") }, { TEXT("Output1"), TEXT("Input1") },
				{ TEXT("Output2"), TEXT("Output3") }, { TEXT("Output3"), TEXT("Output2") } };
			static const TMap<FString, FString> Merger = {
				{ TEXT("Input1"), TEXT("Output1") }, { TEXT("Output1"), TEXT("Input1") },
				{ TEXT("Input2"), TEXT("Input3") }, { TEXT("Input3"), TEXT("Input2") } };
			return Kind == ERowKind::Splitter ? Splitter : Merger;
		}
		const TMap<FString, FString> BeltSwap = {
			{ TEXT("ConveyorAny0"), TEXT("ConveyorAny1") }, { TEXT("ConveyorAny1"), TEXT("ConveyorAny0") } };

		UFGFactoryConnectionComponent* FindPort(AActor* Owner, const FString& Name)
		{
			TInlineComponentArray<UFGFactoryConnectionComponent*> Comps(Owner);
			for (UFGFactoryConnectionComponent* C : Comps)
			{
				if (C->GetFName().ToString() == Name)
				{
					return C;
				}
			}
			return nullptr;
		}

		FObjectPropertyBase* ConnectedProp()
		{
			static FObjectPropertyBase* Prop = FindFProperty<FObjectPropertyBase>(
				UFGFactoryConnectionComponent::StaticClass(), TEXT("mConnectedComponent"));
			return Prop;
		}

		// The replicated "is connected" flag that goes with mConnectedComponent (IsConnected() reads it).
		FBoolProperty* HasConnectedProp()
		{
			static FBoolProperty* Prop = FindFProperty<FBoolProperty>(
				UFGFactoryConnectionComponent::StaticClass(), TEXT("mHasConnectedComponent"));
			return Prop;
		}

		// Data-level write, like the Node version (no SetConnection side effects in the blueprint world). The flag
		// is kept in step: left stale, the game logs "Clearing connection ... with mHasConnectedComponent == true but
		// did not have a valid ConnectedComponent" for every port the swap disconnected (2026-11-29).
		void SetConnected(UFGFactoryConnectionComponent* Comp, UFGFactoryConnectionComponent* To)
		{
			ConnectedProp()->SetObjectPropertyValue_InContainer(Comp, To);
			HasConnectedProp()->SetPropertyValue_InContainer(Comp, To != nullptr);
		}

		// lib.mjs: r.z = w; r.w = -z; then the sign with w >= 0 (yaw +180 for the yaw-only attachments).
		FQuat TurnedHalf(const FQuat& Q)
		{
			FQuat R(Q.X, Q.Y, Q.W, -Q.Z);
			if (R.W < 0)
			{
				R.Z = -R.Z;
				R.W = -R.W;
			}
			return R;
		}

		// Sets the actor's rotation even if its root is Static (buildables usually are): SetActorRotation refuses to
		// move a static component in a game world, so fall back to writing the root's relative rotation directly and
		// recomputing its transform. The saved transform is read from the root's component-to-world transform.
		bool SetRotation(AActor* Actor, const FQuat& Rotation, TArray<FString>& Notes)
		{
			Actor->SetActorRotation(Rotation, ETeleportType::TeleportPhysics);
			// AngularDistance ignores the quaternion sign (q and -q are the same rotation).
			if (Actor->GetActorQuat().AngularDistance(Rotation) < 1e-4)
			{
				return true;
			}
			USceneComponent* Root = Actor->GetRootComponent();
			if (!Root || Root->GetAttachParent())
			{
				return false;
			}
			Root->SetRelativeRotation_Direct(Rotation.Rotator());
			Root->UpdateComponentToWorld(EUpdateTransformFlags::None, ETeleportType::TeleportPhysics);
			Notes.AddUnique(TEXT("rotation set directly on the (static) root component"));
			return Actor->GetActorQuat().AngularDistance(Rotation) < 1e-3;
		}
	}

	FReverseResult ReverseLine(const TArray<AFGBuildable*>& Buildables, ERowKind Kind)
	{
		FReverseResult Result;
		if (!ConnectedProp() || !HasConnectedProp())
		{
			Result.Error = TEXT("UFGFactoryConnectionComponent::mConnectedComponent or mHasConnectedComponent not found");
			return Result;
		}
		const TCHAR* ClassTag = Kind == ERowKind::Splitter ? TEXT("ConveyorAttachmentSplitter_C") : TEXT("ConveyorAttachmentMerger_C");

		TSet<AActor*> Atts;
		for (AFGBuildable* B : Buildables)
		{
			if (B && B->GetClass()->GetName().Contains(ClassTag))
			{
				Atts.Add(B);
			}
		}
		// Belts touching these attachments.
		TSet<AActor*> Belts;
		for (AActor* A : Atts)
		{
			TInlineComponentArray<UFGFactoryConnectionComponent*> Comps(A);
			for (UFGFactoryConnectionComponent* C : Comps)
			{
				UFGFactoryConnectionComponent* Other = C->GetConnection();
				if (Other && Cast<AFGBuildableConveyorBelt>(Other->GetOwner()))
				{
					Belts.Add(Other->GetOwner());
				}
			}
		}
		Result.Attachments = Atts.Num();
		Result.Belts = Belts.Num();
		if (Atts.Num() == 0)
		{
			Result.Error = FString::Printf(TEXT("no %s rows"), Kind == ERowKind::Splitter ? TEXT("splitter") : TEXT("merger"));
			return Result;
		}

		// Every link with an endpoint on a line object (lib.mjs `affected`), as unique pairs.
		TArray<TPair<UFGFactoryConnectionComponent*, UFGFactoryConnectionComponent*>> Affected;
		TSet<TPair<UFGFactoryConnectionComponent*, UFGFactoryConnectionComponent*>> Seen;
		TSet<UFGFactoryConnectionComponent*> Touched;
		for (TSet<AActor*>* Group : { &Atts, &Belts })
		{
			for (AActor* A : *Group)
			{
				TInlineComponentArray<UFGFactoryConnectionComponent*> Comps(A);
				for (UFGFactoryConnectionComponent* C : Comps)
				{
					Touched.Add(C);
					UFGFactoryConnectionComponent* Other = C->GetConnection();
					if (!Other)
					{
						continue;
					}
					auto Key = C < Other ? MakeTuple(C, Other) : MakeTuple(Other, C);
					if (!Seen.Contains(Key))
					{
						Seen.Add(Key);
						Affected.Add(Key);
					}
				}
			}
		}
		Result.Links = Affected.Num();

		auto MapPort = [&](UFGFactoryConnectionComponent* P) -> UFGFactoryConnectionComponent*
		{
			AActor* Owner = P->GetOwner();
			const FString Port = P->GetFName().ToString();
			const FString* NewName = Atts.Contains(Owner) ? PortSwap(Kind).Find(Port)
				: Belts.Contains(Owner) ? BeltSwap.Find(Port) : nullptr;
			if (!Atts.Contains(Owner) && !Belts.Contains(Owner))
			{
				return P;
			}
			return NewName ? FindPort(Owner, *NewName) : nullptr;
		};

		// Check the whole mapping before changing anything.
		TArray<TPair<UFGFactoryConnectionComponent*, UFGFactoryConnectionComponent*>> NewLinks;
		for (const auto& L : Affected)
		{
			UFGFactoryConnectionComponent* NA = MapPort(L.Key);
			UFGFactoryConnectionComponent* NB = MapPort(L.Value);
			if (!NA || !NB)
			{
				UFGFactoryConnectionComponent* Bad = !NA ? L.Key : L.Value;
				Result.Error = FString::Printf(TEXT("missing component for %s.%s"), *Bad->GetOwner()->GetName(), *Bad->GetName());
				return Result;
			}
			NewLinks.Add(MakeTuple(NA, NB));
			Touched.Add(L.Key);
			Touched.Add(L.Value);
		}

		// Geometry: attachments turn 180 degrees.
		for (AActor* A : Atts)
		{
			if (!SetRotation(A, TurnedHalf(A->GetActorQuat()), Result.Notes))
			{
				Result.Error = FString::Printf(TEXT("could not turn %s"), *A->GetName());
				return Result;
			}
		}
		// Belts: reverse the spline points (local frame), swapping and negating the tangents.
		for (AActor* A : Belts)
		{
			TArray<FSplinePointData>* Points = Cast<AFGBuildableConveyorBelt>(A)->GetMutableSplinePointData();
			if (!Points)
			{
				Result.Error = FString::Printf(TEXT("no spline data on %s"), *A->GetName());
				return Result;
			}
			TArray<FSplinePointData> Old = *Points;
			const int32 N = Old.Num();
			for (int32 I = 0; I < N; ++I)
			{
				const FSplinePointData& G = Old[N - 1 - I];
				(*Points)[I].Location = G.Location;
				(*Points)[I].ArriveTangent = -G.LeaveTangent;
				(*Points)[I].LeaveTangent = -G.ArriveTangent;
			}
		}
		// Rewire: clear every touched component, then set the mapped links both ways.
		for (UFGFactoryConnectionComponent* C : Touched)
		{
			SetConnected(C, nullptr);
		}
		for (const auto& L : NewLinks)
		{
			SetConnected(L.Key, L.Value);
			SetConnected(L.Value, L.Key);
		}
		return Result;
	}
}
