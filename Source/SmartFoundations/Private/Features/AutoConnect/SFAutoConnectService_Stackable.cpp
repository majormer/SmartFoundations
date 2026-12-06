// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

/**
 * USFAutoConnectService - stackable conveyor/pipe supports + power-pole auto-connect. Split out of SFAutoConnectService.cpp (slice AC,
 * pure impl-split, one class across .cpp) to keep each file <2k. No behavior change.
 */

#include "Shared/SFSupportGridFrame.h"
#include "Features/PipeAutoConnect/SFPipeTierSettings.h"
#include "Shared/Conduits/SFConveyanceLength.h"
#include "Features/AutoConnect/SFAutoConnectServiceImpl.h"
#include "Features/HypertubeAutoConnect/SFHypertubeSpanBuilder.h"   // #405: SFHypertube::BuildOrUpdateSpan (new slice)
#include "Features/Scaling/SFGridCoordComponent.h"                  // #418: children carry their own grid cell
#include "Components/SplineComponent.h"

namespace
{
	bool ValidateSupportBeltRoute(AFGHologram* ParentHologram, ASFConveyorBeltHologram* BeltHologram)
	{
		if (!ParentHologram || !BeltHologram)
		{
			return false;
		}

		const USplineComponent* Spline = BeltHologram->GetSplineComponent();
		const float SplineLength = Spline ? Spline->GetSplineLength() : 0.0f;
		if (SFConveyanceLength::ExceedsNativeLimit(SplineLength, *BeltHologram))
		{
			ParentHologram->AddConstructDisqualifier(UFGCDConveyorTooLong::StaticClass());
			BeltHologram->SetPlacementMaterialState(EHologramMaterialState::HMS_ERROR);
			return false;
		}

		// Reuse the same synchronous vanilla verdict used by distributor Auto-Connect. The tag selects
		// ASFConveyorBeltHologram's validation branch even though this is a parented preview child.
		BeltHologram->Tags.AddUnique(FName(TEXT("SF_BeltAutoConnectChild")));
		BeltHologram->CheckValidPlacement();
		if (!BeltHologram->GetLastVanillaPlacementValid())
		{
			ParentHologram->AddConstructDisqualifier(BeltHologram->WasLastRejectTooSteep()
				? UFGCDConveyorTooSteep::StaticClass()
				: UFGCDConveyorInvalidShape::StaticClass());
			BeltHologram->SetPlacementMaterialState(EHologramMaterialState::HMS_ERROR);
			return false;
		}

		return true;
	}

	bool ValidateSupportPipeRoute(AFGHologram* ParentHologram, ASFPipelineHologram* PipeHologram)
	{
		if (!ParentHologram || !PipeHologram)
		{
			return false;
		}

		bool bTooLong = false;
		if (!PipeHologram->ValidateCurrentSpline(bTooLong))
		{
			const TSubclassOf<UFGConstructDisqualifier> Disqualifier = bTooLong
				? UFGCDPipeTooLong::StaticClass()
				: UFGCDPipeInvalidShape::StaticClass();
			ParentHologram->AddConstructDisqualifier(Disqualifier);
			PipeHologram->ResetConstructDisqualifiers();
			PipeHologram->AddConstructDisqualifier(Disqualifier);
			PipeHologram->SetPlacementMaterialState(EHologramMaterialState::HMS_ERROR);
			return false;
		}

		PipeHologram->ResetConstructDisqualifiers();
		return true;
	}
}

// Shared belt/pipe auto-connect exit-normal resolver (#398 belts, #400 pipes, + wall hardening). Exits each support
// along its FACING so a rotated/arc run BOWS toward the connector normal instead of a straight chord that facets at
// the support. WALL supports exit PERPENDICULAR to the wall (#268) via the RightVector and SKIP the near-perpendicular
// guard (perpendicular IS their intent); all other supports use the forward vector and DO apply the guard. In every
// case: HORIZONTAL direction from the facing (the curve) + PITCH from the chord (so a height delta doesn't ramp — the
// #291 reason these were chords) + sign-flip toward the run. A straight run reduces to the chord (no spurious curve).
FVector USFAutoConnectService::ResolveSupportExitNormal(AFGHologram* Pole, const FVector& Chord, bool bUseRightVector)
{
	if (Pole && SFSupportGridFrame::UsesParentRotation(Pole->GetBuildClass()))
	{
		return SFSupportGridFrame::RunNormal(Pole->GetActorRotation(), Chord);
	}
	const FVector ChordH = FVector(Chord.X, Chord.Y, 0.0f).GetSafeNormal();
	FVector FacingH = Pole ? (bUseRightVector ? Pole->GetActorRightVector() : Pole->GetActorForwardVector()) : FVector::ZeroVector;
	FacingH.Z = 0.0f;
	FacingH = FacingH.GetSafeNormal();
	if (FacingH.IsNearlyZero() || ChordH.IsNearlyZero())
	{
		return Chord;   // degenerate (vertical run / no facing) — straight chord
	}
	if (FVector::DotProduct(FacingH, ChordH) < 0.0f)
	{
		FacingH = -FacingH;   // orient toward the run direction
	}
	// Non-wall supports exit ALONG the run, so a facing wildly off the chord is degenerate (#291 S-curve) → chord.
	// Wall supports exit perpendicular by design (#268), so they skip this guard.
	if (!bUseRightVector && FVector::DotProduct(FacingH, ChordH) < 0.5f)
	{
		return Chord;
	}
	// Horizontal exit from the facing (the curve) + the chord's pitch (no #291 ramp).
	return (FacingH + FVector(0.0f, 0.0f, Chord.Z)).GetSafeNormal();
}

void USFAutoConnectService::ProcessFloorHolePipes(AFGHologram* ParentHologram)
{
	if (!ParentHologram || !Subsystem)
	{
		return;
	}
	
	// Get or create the pipe auto-connect manager for this hologram
	TSharedPtr<FSFPipeAutoConnectManager>* ManagerPtr = PipeAutoConnectManagers.Find(ParentHologram);
	
	if (!ManagerPtr || !ManagerPtr->IsValid())
	{
		// Create new manager for this hologram
		TSharedPtr<FSFPipeAutoConnectManager> NewManager = MakeShared<FSFPipeAutoConnectManager>();
		NewManager->Initialize(Subsystem, this);
		PipeAutoConnectManagers.Add(ParentHologram, NewManager);
		ManagerPtr = PipeAutoConnectManagers.Find(ParentHologram);
	}
	
	if (!ManagerPtr || !ManagerPtr->IsValid())
	{
		return;
	}
	
	FSFPipeAutoConnectManager* Manager = ManagerPtr->Get();
	
	// Issue #198: Skip if Smart is disabled for current action (double-tap)
	if (Subsystem->IsSmartDisabledForCurrentAction())
	{
		Manager->ClearFloorHolePipePreviews();
		return;
	}
	
	// Get runtime settings
	const auto& RuntimeSettings = Subsystem->GetAutoConnectRuntimeSettings();
	if (!RuntimeSettings.bEnabled || !RuntimeSettings.bPipeAutoConnectEnabled)
	{
		Manager->ClearFloorHolePipePreviews();
		return;
	}
	
	// Delegate to PipeAutoConnectManager which has the pipe spawning infrastructure
	Manager->ProcessFloorHolePipes(ParentHologram);
}

void USFAutoConnectService::ProcessStackableConveyorPoles(AFGHologram* ParentHologram)
{
	if (!ParentHologram || !Subsystem)
	{
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🚧 ProcessStackableConveyorPoles: null parent hologram or subsystem"));
		return;
	}
	
	// Issue #198: Skip if Smart is disabled for current action (double-tap)
	if (Subsystem->IsSmartDisabledForCurrentAction())
	{
		CleanupAllStackableBelts(ParentHologram);
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🚧 ProcessStackableConveyorPoles: Skipped - Smart disabled for current action"));
		return;
	}

	// Get runtime settings
	const auto& RuntimeSettings = Subsystem->GetAutoConnectRuntimeSettings();
	if (!RuntimeSettings.bEnabled || !RuntimeSettings.bStackableBeltEnabled)
	{
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🚧 ProcessStackableConveyorPoles: Auto-connect disabled (global=%d, stackable belt=%d) - clearing belt children"),
			RuntimeSettings.bEnabled, RuntimeSettings.bStackableBeltEnabled);
		
		// Clear all existing stackable belt children when disabled
		CleanupAllStackableBelts(ParentHologram);
		return;
	}
	
	// Track active pole pairs for orphan removal at end
	TSet<uint64> ActivePolePairs;

	// ========================================================================
	// GRID-BASED BELT CONNECTIONS (same approach as pipes)
	// ========================================================================
	// Connect poles that are X-neighbors in the grid (same Y, same Z, adjacent X).
	// This is the same logic used by ProcessStackablePipeSupports().
	//
	// Grid iteration order (how children are spawned): Z → X → Y
	// For each Z layer:
	//   For each X column:
	//     For each Y row:
	//       Spawn child (skipping [0,0,0] which is parent)
	//
	// To find X-neighbors, we need poles at [X, Y, Z] and [X+1, Y, Z].
	// ========================================================================

	// Get hologram helper to find children
	FSFHologramHelperService* HologramHelper = Subsystem->GetHologramHelper();
	if (!HologramHelper)
	{
		UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("🚧 No HologramHelper available"));
		return;
	}

	// Get grid dimensions from CounterState to understand the grid structure
	const FSFCounterState& CounterState = Subsystem->GetCounterState();
	int32 XCount = FMath::Abs(CounterState.GridCounters.X);
	int32 YCount = FMath::Abs(CounterState.GridCounters.Y);
	int32 ZCount = FMath::Abs(CounterState.GridCounters.Z);

	// Collect ALL poles for belt connections (parent + children)
	TArray<AFGHologram*> AllPoles;
	AllPoles.Add(ParentHologram);

	TArray<TWeakObjectPtr<AFGHologram>> SpawnedChildren = HologramHelper->GetSpawnedChildren();
	for (const TWeakObjectPtr<AFGHologram>& ChildPtr : SpawnedChildren)
	{
		if (ChildPtr.IsValid() && IsBeltSupportHologram(ChildPtr.Get()))
		{
			AllPoles.Add(ChildPtr.Get());
		}
	}

	if (AllPoles.Num() < 2)
	{
		// [#397] Grid shrank back to a single pole (e.g. scale out then un-scale): no pairs remain, so every belt
		// still tracked for this parent is now orphaned. Clean them up before returning — previously this returned
		// early WITHOUT cleanup, so the orphan-removal at the end of the pairing loop never ran in the shrink-to-one
		// case, leaving the last preview belt behind until a new pole spawned and re-entered the loop. Mirrors the
		// stackable-pipe fix (#391, line ~425). Preview-only cleanup, identical on SP and MP.
		CleanupAllStackableBelts(ParentHologram);
		return;
	}
	
	UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("🚧 Found %d belt support poles (parent + %d children), Grid[%d,%d,%d]"), 
		AllPoles.Num(), AllPoles.Num() - 1, XCount, YCount, ZCount);

	// Get belt tier from settings
	int32 BeltTier = RuntimeSettings.BeltTierMain;
	if (BeltTier == 0)
	{
		AFGPlayerController* PlayerController = Cast<AFGPlayerController>(
			ParentHologram->GetConstructionInstigator()->GetController());
		BeltTier = Subsystem->GetHighestUnlockedBeltTier(PlayerController);
	}

	// Get belt direction from settings (0=Forward, 1=Backward)
	bool bReverseDirection = RuntimeSettings.StackableBeltDirection == 1;

	// Issue #268: Wall conveyor poles scale along Y axis instead of X.
	// Detect this so we connect Y-neighbors instead of X-neighbors.
	bool bConnectAlongY = IsWallConveyorPoleHologram(ParentHologram);

	// Build a map from grid position [X,Y,Z] to hologram for fast neighbor lookup
	TMap<int64, AFGHologram*> GridToHologram;
	
	auto PackGridPos = [](int32 X, int32 Y, int32 Z) -> int64 {
		return ((int64)(X + 128) << 16) | ((int64)(Y + 128) << 8) | (int64)(Z + 128);
	};
	
	// Parent is at [0,0,0]
	GridToHologram.Add(PackGridPos(0, 0, 0), ParentHologram);
	
	// #418 coordinate keying: children carry their own grid cell (USFGridCoordComponent) - read
	// it directly instead of re-deriving cells from spawn order, which silently mis-mapped
	// neighbors whenever an inner grid axis grew mid-placement.
	for (const TWeakObjectPtr<AFGHologram>& ChildPtr : SpawnedChildren)
	{
		FIntVector Cell;
		if (ChildPtr.IsValid() && IsBeltSupportHologram(ChildPtr.Get())
			&& USFGridCoordComponent::TryGetCell(ChildPtr.Get(), Cell))
		{
			GridToHologram.Add(PackGridPos(Cell.X, Cell.Y, Cell.Z), ChildPtr.Get());
		}
	}
	
	UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("🚧 Mapped %d conveyor poles to grid positions"), GridToHologram.Num());

	// Connect neighbors along the primary axis:
	// - Most belt supports: X-neighbors ([X,Y,Z] -> [X+1,Y,Z])
	// - Wall conveyor poles: Y-neighbors ([X,Y,Z] -> [X,Y+1,Z]) because they scale along Y
	int32 BeltIndex = 0;
	const int32 PrimaryCount = bConnectAlongY ? YCount : XCount;
	for (int32 Z = 0; Z < ZCount; ++Z)
	{
		for (int32 Y = 0; Y < YCount; ++Y)
		{
			for (int32 X = 0; X < XCount; ++X)
			{
				// Skip if we're at the last position along the primary axis
				if (bConnectAlongY && Y >= YCount - 1) continue;
				if (!bConnectAlongY && X >= XCount - 1) continue;

				AFGHologram** SourcePtr = GridToHologram.Find(PackGridPos(X, Y, Z));
				AFGHologram** TargetPtr = bConnectAlongY
					? GridToHologram.Find(PackGridPos(X, Y + 1, Z))
					: GridToHologram.Find(PackGridPos(X + 1, Y, Z));
				
				if (!SourcePtr || !TargetPtr || !*SourcePtr || !*TargetPtr)
				{
					continue; // One or both neighbors missing
				}
				
				// ========================================================================
				// DISTANCE AND ANGLE RESTRICTIONS
				// ========================================================================
				// Skip if poles are too far apart (>50m) or angle too steep (>30°)
				FVector Pos1 = (*SourcePtr)->GetActorLocation();
				FVector Pos2 = (*TargetPtr)->GetActorLocation();
				float Distance = FVector::Dist(Pos1, Pos2);
				
				// The native ceiling includes a small allowance for rotated endpoint rounding.
				if (SFConveyanceLength::ExceedsNativeLimit(Distance, *GetDefault<ASFConveyorBeltHologram>()))
				{
					ParentHologram->AddConstructDisqualifier(UFGCDConveyorTooLong::StaticClass());
					UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🚧 Belt skipped: distance %.1f cm > 56m between [%d,%d,%d] and [%d,%d,%d]"),
						Distance, X, Y, Z, X + 1, Y, Z);
					continue;
				}
				
				// Angle restriction: >30° from horizontal
				FVector DirectionVec = (Pos2 - Pos1).GetSafeNormal();
				float VerticalComponent = FMath::Abs(DirectionVec.Z);
				float AngleDegrees = FMath::RadiansToDegrees(FMath::Asin(VerticalComponent));
				if (AngleDegrees > 30.0f)
				{
					ParentHologram->AddConstructDisqualifier(UFGCDConveyorTooSteep::StaticClass());
					UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🚧 Belt skipped: angle %.1f° > 30° between [%d,%d,%d] and [%d,%d,%d]"),
						AngleDegrees, X, Y, Z, X + 1, Y, Z);
					continue;
				}
				
				// Direction: Forward connects X -> X+1, Backward connects X+1 -> X
				AFGHologram* SourcePole = bReverseDirection ? *TargetPtr : *SourcePtr;
				AFGHologram* TargetPole = bReverseDirection ? *SourcePtr : *TargetPtr;

				// Get the SnapOnly0 connector from each pole for positioning
				UFGFactoryConnectionComponent* SourceConnector = nullptr;
				UFGFactoryConnectionComponent* TargetConnector = nullptr;

				TArray<UFGFactoryConnectionComponent*> SourceConnectors;
				SourcePole->GetComponents<UFGFactoryConnectionComponent>(SourceConnectors);
				if (SourceConnectors.Num() > 0)
				{
					SourceConnector = SourceConnectors[0];
				}
				
				TArray<UFGFactoryConnectionComponent*> TargetConnectors;
				TargetPole->GetComponents<UFGFactoryConnectionComponent>(TargetConnectors);
				if (TargetConnectors.Num() > 0)
				{
					TargetConnector = TargetConnectors[0];
				}

				// Track this pole pair as active
				uint64 PairKey = MakePolePairKey(SourcePole, TargetPole);
				ActivePolePairs.Add(PairKey);

				// Chain identity (THESIS §5.1b): a run is the line of belts along the primary axis
				// at fixed secondary coords. StackChainId is unique per run (high bit set to avoid
				// colliding with Extend's small chain ids); StackChainIndex is the 0-based position
				// along the run (the primary-axis coord). At Construct each belt connects to its
				// Index±1 neighbour (by registry reference) and registers — connect-then-register.
				const int32 RunSecondary = bConnectAlongY ? X : Y;
				const int32 StackChainId = 0x40000000 | ((RunSecondary & 0xFFF) << 12) | (Z & 0xFFF);
				const int32 StackChainIndex = bConnectAlongY ? Y : X;

				// Create or update belt hologram child
				AFGHologram* BeltChild = UpdateOrCreateBeltForPolePair(
					ParentHologram, SourcePole, TargetPole,
					SourceConnector, TargetConnector, BeltTier, BeltIndex++,
					StackChainId, StackChainIndex);
				
				if (!BeltChild)
				{
					UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("🚧 ⚠️ Failed to create belt for grid [%d,%d,%d] -> [%d,%d,%d]"),
						X, Y, Z, X + 1, Y, Z);
				}
			}
		}
	}
	
	// Remove orphaned belts (poles that were removed from grid)
	RemoveOrphanedBelts(ParentHologram, ActivePolePairs);
	
	// Ensure visibility is correct for all tracked belts
	FStackableBeltState* FinalState = StackableBeltStates.Find(ParentHologram);
	if (FinalState)
	{
		bool bParentLocked = ParentHologram->IsHologramLocked();
		for (auto& Pair : FinalState->BeltsByPolePair)
		{
			if (Pair.Value.IsValid())
			{
				AFGHologram* Belt = Pair.Value.Get();
				Belt->SetActorHiddenInGame(false);
				Belt->SetPlacementMaterialState(USFHologramDataService::GetRawPlacementMaterialState(ParentHologram));
				
				if (bParentLocked && !Belt->IsHologramLocked())
				{
					Belt->LockHologramPosition(true);
				}
			}
		}
	}
}

void USFAutoConnectService::ProcessStackablePipelineSupports(AFGHologram* ParentHologram)
{
	if (!ParentHologram || !Subsystem)
	{
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🔧 ProcessStackablePipelineSupports: null parent hologram or subsystem"));
		return;
	}
	
	// Issue #198: Skip if Smart is disabled for current action (double-tap)
	if (Subsystem->IsSmartDisabledForCurrentAction())
	{
		CleanupAllStackablePipes(ParentHologram);
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🔧 ProcessStackablePipelineSupports: Skipped - Smart disabled for current action"));
		return;
	}

	// Get runtime settings
	const auto& RuntimeSettings = Subsystem->GetAutoConnectRuntimeSettings();
	if (!RuntimeSettings.bEnabled || !RuntimeSettings.bPipeAutoConnectEnabled)
	{
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🔧 ProcessStackablePipelineSupports: Auto-connect disabled (global=%d, pipe=%d) - clearing pipe children"),
			RuntimeSettings.bEnabled, RuntimeSettings.bPipeAutoConnectEnabled);
		
		// Clear all existing stackable pipe children when disabled
		CleanupAllStackablePipes(ParentHologram);
		return;
	}
	
	// Track active pole pairs for orphan removal at end
	TSet<uint64> ActivePolePairs;

	UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("🔧 ProcessStackablePipelineSupports: Starting pipeline support analysis for %s"), 
		*ParentHologram->GetName());

	// ========================================================================
	// STACKABLE PIPE SUPPORT AUTO-CONNECT
	// ========================================================================
	// This system automatically spawns pipe holograms between scaled stackable
	// pipe supports (poles). Key concepts:
	//
	// COORDINATE SYSTEMS:
	// - World Space: Absolute game coordinates (e.g., X=292000, Y=-127300)
	// - Local Space: Relative to an actor's origin (e.g., X=0, Y=0 at actor center)
	// - Spline data for pipe holograms must be in LOCAL space relative to the
	//   pipe hologram's spawn position. If you use world coordinates, the pipe
	//   will render at the wrong location (offset by the world position).
	//
	// CONNECTOR POSITIONS:
	// - Pole holograms have PCT_SNAP_ONLY connectors (SnapOnly0) that are just
	//   snap points, not fluid connections. Pipes snap TO these but don't
	//   actually connect to them for fluid flow.
	// - When hologram is LOCKED, GetComponentLocation() may return stale data.
	//   Use GetActorLocation() + RotateVector(GetRelativeLocation()) instead.
	//
	// PIPE-TO-PIPE WIRING:
	// - Actual fluid connections are pipe-to-pipe at pole locations
	// - After build, FindCompatibleOverlappingConnection() finds adjacent pipes
	// - SetConnection() wires them together, then MergeNetworks() for fluid flow
	//
	// HOLOGRAM SPAWNING PATTERN (same as Extend):
	// 1. SpawnActor<ASFPipelineHologram> with bDeferConstruction=true
	// 2. SetBuildClass() BEFORE FinishSpawning (or GetDefaultBuildable crashes)
	// 3. Tag with SF_StackableChild for PostHologramPlacement skip
	// 4. FinishSpawning() - creates mSplineComponent
	// 5. SetSplineDataAndUpdate() - sets mSplineData in LOCAL coordinates
	// 6. AddChild() - registers with parent for vanilla build system
	// 7. TriggerMeshGeneration() - creates visible spline mesh components
	// 8. ForceApplyHologramMaterial() - applies hologram material to meshes
	// ========================================================================
	
	// Get hologram helper to find children
	FSFHologramHelperService* HologramHelper = Subsystem->GetHologramHelper();
	if (!HologramHelper)
	{
		UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("🔧 No HologramHelper available"));
		return;
	}

	// Get grid dimensions from CounterState to understand the grid structure
	// Children are spawned in order: Z → X → Y (innermost), skipping [0,0,0] (parent)
	const FSFCounterState& CounterState = Subsystem->GetCounterState();
	int32 XCount = FMath::Abs(CounterState.GridCounters.X);
	int32 YCount = FMath::Abs(CounterState.GridCounters.Y);
	int32 ZCount = FMath::Abs(CounterState.GridCounters.Z);
	
	// Collect ALL supports for pipe connections (parent + children)
	// Parent is at grid position [0,0,0], children follow in spawn order
	TArray<AFGHologram*> AllSupports;
	
	// Include parent hologram first (grid position [0,0,0])
	AllSupports.Add(ParentHologram);
	
	// Then add all children in their spawn order (which matches grid iteration order)
	TArray<TWeakObjectPtr<AFGHologram>> SpawnedChildren = HologramHelper->GetSpawnedChildren();
	for (const TWeakObjectPtr<AFGHologram>& ChildPtr : SpawnedChildren)
	{
		if (ChildPtr.IsValid() && IsPipeSupportHologram(ChildPtr.Get()))
		{
			AllSupports.Add(ChildPtr.Get());
		}
	}

	if (AllSupports.Num() < 2)
	{
		// [#391] Grid shrank back to a single support (e.g. scale out then un-scale): no pairs
		// remain, so every pipe still tracked for this parent is now orphaned. Clean them up
		// before returning. Previously this returned early WITHOUT cleanup, so the orphan-removal
		// at the end of the pairing loop never ran for the shrink-to-one case — the last pipe was
		// left behind until a new support spawned on the other side re-entered the loop and ran
		// RemoveOrphanedPipes (the reporter's "removed when a new pole spawns on the other side").
		// Preview-only cleanup, identical on SP and MP; also prevents a built orphan if fired.
		CleanupAllStackablePipes(ParentHologram);
		return;
	}
	
	UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("🔧 Found %d stackable pipeline supports (parent + %d children), Grid[%d,%d,%d]"), 
		AllSupports.Num(), AllSupports.Num() - 1, XCount, YCount, ZCount);
	
	// ========================================================================
	// GRID-BASED PIPE CONNECTIONS
	// ========================================================================
	// Connect poles that are X-neighbors in the grid (same Y, same Z, adjacent X).
	// This works correctly with stepping because we use grid indices, not world positions.
	//
	// Grid iteration order (how children are spawned): Z → X → Y
	// For each Z layer:
	//   For each X column:
	//     For each Y row:
	//       Spawn child (skipping [0,0,0] which is parent)
	//
	// To find X-neighbors, we need poles at [X, Y, Z] and [X+1, Y, Z].
	// ========================================================================

	// Get pipe tier and style from global settings
	int32 PipeTier = SFPipeTierSettings::GetSupportTier(RuntimeSettings);
	bool bWithIndicator = RuntimeSettings.bPipeIndicator;
	
	// Handle tier 0 (Auto mode) - resolve to highest unlocked tier
	if (PipeTier == 0)
	{
		AFGPlayerController* PlayerController = Cast<AFGPlayerController>(
			ParentHologram->GetConstructionInstigator()->GetController());
		PipeTier = Subsystem->GetHighestUnlockedPipeTier(PlayerController);
		if (PipeTier == 0) PipeTier = 2; // Default to Mk2 if detection fails
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🔧 STACKABLE PIPE: Auto tier resolved to Mk%d"), PipeTier);
	}

	// Build a map from grid position [X,Y,Z] to hologram for fast neighbor lookup
	// Key = packed grid position, Value = hologram pointer
	TMap<int64, AFGHologram*> GridToHologram;
	
	auto PackGridPos = [](int32 X, int32 Y, int32 Z) -> int64 {
		// Pack X, Y, Z into a single int64 key (each can be -128 to 127)
		return ((int64)(X + 128) << 16) | ((int64)(Y + 128) << 8) | (int64)(Z + 128);
	};
	
	// Parent is at [0,0,0]
	GridToHologram.Add(PackGridPos(0, 0, 0), ParentHologram);
	
	// #418 coordinate keying: children carry their own grid cell (USFGridCoordComponent) - read
	// it directly instead of re-deriving cells from spawn order, which silently mis-mapped
	// neighbors whenever an inner grid axis grew mid-placement.
	for (const TWeakObjectPtr<AFGHologram>& ChildPtr : SpawnedChildren)
	{
		FIntVector Cell;
		if (ChildPtr.IsValid() && IsPipeSupportHologram(ChildPtr.Get())
			&& USFGridCoordComponent::TryGetCell(ChildPtr.Get(), Cell))
		{
			GridToHologram.Add(PackGridPos(Cell.X, Cell.Y, Cell.Z), ChildPtr.Get());
		}
	}
	
	UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("🔧 Mapped %d supports to grid positions"), GridToHologram.Num());

	// Connect grid neighbors along the scaling axis. Stackable + standard supports scale along
	// X; WALL pipeline supports scale along Y (#364, mirroring #268's wall conveyor poles) - so
	// connect Y-neighbors ([X,Y,Z] -> [X,Y+1,Z]) for them, X-neighbors otherwise.
	const bool bConnectAlongY = IsWallPipelineSupportHologram(ParentHologram);
	int32 PipeIndex = 0;
	for (int32 Z = 0; Z < ZCount; ++Z)
	{
		for (int32 Y = 0; Y < YCount; ++Y)
		{
			for (int32 X = 0; X < XCount; ++X)
			{
				// Stop one short of the end along the connect axis (we connect to +1)
				if (bConnectAlongY && Y >= YCount - 1) continue;
				if (!bConnectAlongY && X >= XCount - 1) continue;

				AFGHologram** SourcePtr = GridToHologram.Find(PackGridPos(X, Y, Z));
				AFGHologram** TargetPtr = bConnectAlongY
					? GridToHologram.Find(PackGridPos(X, Y + 1, Z))
					: GridToHologram.Find(PackGridPos(X + 1, Y, Z));

				if (!SourcePtr || !TargetPtr || !*SourcePtr || !*TargetPtr)
				{
					continue; // One or both neighbors missing
				}

				// ========================================================================
				// DISTANCE AND ANGLE RESTRICTIONS
				// ========================================================================
				// Skip if poles are too far apart (>50m) or angle too steep (>30°)
				FVector Pos1 = (*SourcePtr)->GetActorLocation();
				FVector Pos2 = (*TargetPtr)->GetActorLocation();
				float Distance = FVector::Dist(Pos1, Pos2);

				// Match the native pipe ceiling rather than truncating its numerical allowance.
				if (SFConveyanceLength::ExceedsNativeLimit(Distance, *GetDefault<ASFPipelineHologram>()))
				{
					ParentHologram->AddConstructDisqualifier(UFGCDPipeTooLong::StaticClass());
					UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🔧 Pipe skipped: distance %.1f cm > 56m between [%d,%d,%d] and next along %hs"),
						Distance, X, Y, Z, bConnectAlongY ? "Y" : "X");
					continue;
				}
				
				AFGHologram* SourceSupport = *SourcePtr;
				AFGHologram* TargetSupport = *TargetPtr;
				
				// Get the SnapOnly0 connector from each pole hologram for accurate positioning
				UFGPipeConnectionComponent* SourceConnector = nullptr;
				UFGPipeConnectionComponent* TargetConnector = nullptr;
				
				TArray<UFGPipeConnectionComponent*> SourceConnectors;
				SourceSupport->GetComponents<UFGPipeConnectionComponent>(SourceConnectors);
				if (SourceConnectors.Num() > 0)
				{
					SourceConnector = SourceConnectors[0];
				}
				
				TArray<UFGPipeConnectionComponent*> TargetConnectors;
				TargetSupport->GetComponents<UFGPipeConnectionComponent>(TargetConnectors);
				if (TargetConnectors.Num() > 0)
				{
					TargetConnector = TargetConnectors[0];
				}
				
				// Track this pole pair as active
				uint64 PairKey = MakePolePairKey(SourceSupport, TargetSupport);
				ActivePolePairs.Add(PairKey);
				
				// Update or create pipe for this pole pair
				UpdateOrCreatePipeForPolePair(
					ParentHologram,
					SourceSupport,
					TargetSupport,
					SourceConnector,
					TargetConnector,
					PipeTier,
					bWithIndicator,
					PipeIndex++);
			}
		}
	}
	
	// Remove pipes for pole pairs that no longer exist (e.g., grid scaled down)
	RemoveOrphanedPipes(ParentHologram, ActivePolePairs);
	
	// ========================================================================
	// VISIBILITY REFRESH FOR ALL TRACKED PIPES
	// ========================================================================
	// When parent is locked (during scaling), vanilla may hide children.
	// Ensure ALL tracked pipes have correct visibility regardless of pole pair changes.
	// This runs AFTER all updates to catch any pipes that weren't individually updated.
	FStackablePipeState* FinalState = StackablePipeStates.Find(ParentHologram);
	if (FinalState)
	{
		bool bParentLocked = ParentHologram->IsHologramLocked();
		EHologramMaterialState ParentMaterialState = USFHologramDataService::GetRawPlacementMaterialState(ParentHologram);
		
		for (auto& Pair : FinalState->PipesByPolePair)
		{
			if (Pair.Value.IsValid())
			{
				ASFPipelineHologram* Pipe = Cast<ASFPipelineHologram>(Pair.Value.Get());
				if (Pipe)
				{
					// GRID SCALING PATTERN: Children must match parent's lock state for visibility
					// (from SFHologramHelperService::RestoreChildLock documentation)
					bool bPipeLocked = Pipe->IsHologramLocked();
					if (bParentLocked && !bPipeLocked)
					{
						Pipe->LockHologramPosition(true);  // Match parent's locked state
					}
					else if (!bParentLocked && bPipeLocked)
					{
						Pipe->LockHologramPosition(false);  // Match parent's unlocked state
					}
					
					// Ensure visibility and material state
					Pipe->SetActorHiddenInGame(false);
					Pipe->SetPlacementMaterialState(ParentMaterialState);
				}
			}
		}
	}
}

// ============================================================================
// #405: STACKABLE HYPERTUBE SUPPORT AUTO-CONNECT (S2b preview)
// ============================================================================
void USFAutoConnectService::ProcessStackableHypertubeSupports(AFGHologram* ParentHologram)
{
	if (!ParentHologram || !Subsystem)
	{
		return;
	}

	if (Subsystem->IsSmartDisabledForCurrentAction())
	{
		CleanupAllStackableHypertubes(ParentHologram);
		return;
	}

	const auto& RuntimeSettings = Subsystem->GetAutoConnectRuntimeSettings();
	if (!RuntimeSettings.bEnabled || !RuntimeSettings.bHypertubeAutoConnectEnabled)
	{
		CleanupAllStackableHypertubes(ParentHologram);
		return;
	}

	TSet<uint64> ActivePolePairs;

	FSFHologramHelperService* HologramHelper = Subsystem->GetHologramHelper();
	if (!HologramHelper)
	{
		return;
	}

	const FSFCounterState& CounterState = Subsystem->GetCounterState();
	int32 XCount = FMath::Abs(CounterState.GridCounters.X);
	int32 YCount = FMath::Abs(CounterState.GridCounters.Y);
	int32 ZCount = FMath::Abs(CounterState.GridCounters.Z);

	TArray<TWeakObjectPtr<AFGHologram>> SpawnedChildren = HologramHelper->GetSpawnedChildren();

	TMap<int64, AFGHologram*> GridToHologram;
	auto PackGridPos = [](int32 X, int32 Y, int32 Z) -> int64 {
		return ((int64)(X + 128) << 16) | ((int64)(Y + 128) << 8) | (int64)(Z + 128);
	};

	GridToHologram.Add(PackGridPos(0, 0, 0), ParentHologram);

	// #418 coordinate keying: children carry their own grid cell (USFGridCoordComponent) - read
	// it directly instead of re-deriving cells from spawn order, which silently mis-mapped
	// neighbors whenever an inner grid axis grew mid-placement.
	for (const TWeakObjectPtr<AFGHologram>& ChildPtr : SpawnedChildren)
	{
		FIntVector Cell;
		if (ChildPtr.IsValid() && IsHypertubeAutoConnectSupportHologram(ChildPtr.Get())
			&& USFGridCoordComponent::TryGetCell(ChildPtr.Get(), Cell))
		{
			GridToHologram.Add(PackGridPos(Cell.X, Cell.Y, Cell.Z), ChildPtr.Get());
		}
	}

	if (GridToHologram.Num() < 2)
	{
		CleanupAllStackableHypertubes(ParentHologram);
		return;
	}

	// Stackables connect X neighbours; native wall supports connect rotated Y neighbours.
	const bool bConnectAlongY = SFSupportGridFrame::UsesParentRotation(ParentHologram->GetBuildClass());
	FStackableHypertubeState& State = StackableHypertubeStates.FindOrAdd(ParentHologram);
	for (int32 Z = 0; Z < ZCount; ++Z)
	{
		for (int32 Y = 0; Y < YCount; ++Y)
		{
			for (int32 X = 0; X < XCount; ++X)
			{
				if ((bConnectAlongY && Y >= YCount - 1) || (!bConnectAlongY && X >= XCount - 1)) continue;
				AFGHologram** SourcePtr = GridToHologram.Find(PackGridPos(X, Y, Z));
				AFGHologram** TargetPtr = bConnectAlongY ? GridToHologram.Find(PackGridPos(X, Y + 1, Z)) : GridToHologram.Find(PackGridPos(X + 1, Y, Z));
				if (!SourcePtr || !TargetPtr || !*SourcePtr || !*TargetPtr)
				{
					continue;
				}

				AFGHologram* SourceSupport = *SourcePtr;
				AFGHologram* TargetSupport = *TargetPtr;

				uint64 PairKey = MakePolePairKey(SourceSupport, TargetSupport);
				ActivePolePairs.Add(PairKey);

				TWeakObjectPtr<AFGHologram>* ExistingPtr = State.SpansByPolePair.Find(PairKey);
				AFGHologram* ExistingSpan = (ExistingPtr && ExistingPtr->IsValid()) ? ExistingPtr->Get() : nullptr;

				// Pass ParentHologram (grid root) as the AddChild parent — pipe-parity: the stackable-pipe AC
				// AddChild's spans to the grid-root ParentHologram, and its mChildren removal walks that same root. #405.
				AFGHologram* Span = SFHypertube::BuildOrUpdateSpan(Subsystem, SourceSupport, TargetSupport, ExistingSpan, ParentHologram);

				if (Span)
				{
					State.SpansByPolePair.Add(PairKey, Span);
				}
				else if (ExistingSpan)
				{
					if (ExistingSpan->IsValidLowLevel())
					{
						// Span is AddChild'd into ParentHologram's mChildren — drop the stale ptr before destroying. #405.
						if (FArrayProperty* ChildrenProp = FindFProperty<FArrayProperty>(AFGHologram::StaticClass(), TEXT("mChildren")))
						{
							if (TArray<AFGHologram*>* ParentChildrenArray = ChildrenProp->ContainerPtrToValuePtr<TArray<AFGHologram*>>(ParentHologram))
							{
								ParentChildrenArray->Remove(ExistingSpan);
							}
						}
						ExistingSpan->Destroy();
					}
					State.SpansByPolePair.Remove(PairKey);
				}
			}
		}
	}

	RemoveOrphanedHypertubes(ParentHologram, ActivePolePairs);

	FStackableHypertubeState* FinalState = StackableHypertubeStates.Find(ParentHologram);
	if (FinalState)
	{
		const bool bParentLocked = ParentHologram->IsHologramLocked();
		const EHologramMaterialState ParentMaterialState = USFHologramDataService::GetRawPlacementMaterialState(ParentHologram);
		for (auto& Pair : FinalState->SpansByPolePair)
		{
			if (Pair.Value.IsValid())
			{
				AFGHologram* Span = Pair.Value.Get();
				const bool bSpanLocked = Span->IsHologramLocked();
				if (bParentLocked && !bSpanLocked)
				{
					Span->LockHologramPosition(true);
				}
				else if (!bParentLocked && bSpanLocked)
				{
					Span->LockHologramPosition(false);
				}
				Span->SetActorHiddenInGame(false);
				Span->SetPlacementMaterialState(ParentMaterialState);
			}
		}
	}
}

void USFAutoConnectService::RemoveOrphanedHypertubes(AFGHologram* ParentHologram, const TSet<uint64>& ActivePolePairs)
{
	if (!ParentHologram)
	{
		return;
	}

	FStackableHypertubeState* State = StackableHypertubeStates.Find(ParentHologram);
	if (!State)
	{
		return;
	}

	// Spans are AddChild'd into the parent's mChildren (pipe-parity), so drop the stale ptr there before
	// destroying the actor — exactly like RemoveOrphanedPipes. #405.
	FArrayProperty* ChildrenProp = FindFProperty<FArrayProperty>(AFGHologram::StaticClass(), TEXT("mChildren"));
	TArray<AFGHologram*>* ParentChildrenArray = ChildrenProp
		? ChildrenProp->ContainerPtrToValuePtr<TArray<AFGHologram*>>(ParentHologram)
		: nullptr;

	TArray<uint64> KeysToRemove;
	for (auto& Pair : State->SpansByPolePair)
	{
		if (!ActivePolePairs.Contains(Pair.Key))
		{
			KeysToRemove.Add(Pair.Key);
			if (Pair.Value.IsValid())
			{
				AFGHologram* Span = Pair.Value.Get();
				if (ParentChildrenArray) { ParentChildrenArray->Remove(Span); }
				Span->Destroy();
			}
		}
	}

	for (uint64 Key : KeysToRemove)
	{
		State->SpansByPolePair.Remove(Key);
	}
}

void USFAutoConnectService::CleanupAllStackableHypertubes(AFGHologram* ParentHologram)
{
	if (!ParentHologram)
	{
		return;
	}

	FStackableHypertubeState* State = StackableHypertubeStates.Find(ParentHologram);
	if (!State || State->SpansByPolePair.Num() == 0)
	{
		return;
	}

	FArrayProperty* ChildrenProp = FindFProperty<FArrayProperty>(AFGHologram::StaticClass(), TEXT("mChildren"));
	TArray<AFGHologram*>* ParentChildrenArray = ChildrenProp
		? ChildrenProp->ContainerPtrToValuePtr<TArray<AFGHologram*>>(ParentHologram)
		: nullptr;

	for (auto& Pair : State->SpansByPolePair)
	{
		if (Pair.Value.IsValid())
		{
			AFGHologram* Span = Pair.Value.Get();
			if (ParentChildrenArray) { ParentChildrenArray->Remove(Span); }
			Span->Destroy();
		}
	}

	State->SpansByPolePair.Empty();
	StackableHypertubeStates.Remove(ParentHologram);
}

void USFAutoConnectService::CleanupAllStackableHypertubesAllParents()
{
	if (StackableHypertubeStates.Num() == 0)
	{
		return;
	}

	FArrayProperty* ChildrenProp = FindFProperty<FArrayProperty>(AFGHologram::StaticClass(), TEXT("mChildren"));
	for (auto& ParentPair : StackableHypertubeStates)
	{
		AFGHologram* Parent = ParentPair.Key.Get();
		TArray<AFGHologram*>* ParentChildrenArray = (ChildrenProp && IsValid(Parent))
			? ChildrenProp->ContainerPtrToValuePtr<TArray<AFGHologram*>>(Parent)
			: nullptr;

		for (auto& SpanPair : ParentPair.Value.SpansByPolePair)
		{
			if (SpanPair.Value.IsValid())
			{
				AFGHologram* Span = SpanPair.Value.Get();
				if (ParentChildrenArray) { ParentChildrenArray->Remove(Span); }
				Span->Destroy();
			}
		}
	}

	StackableHypertubeStates.Empty();
}

// ========================================================================
// POLE-PAIR BASED PIPE TRACKING
// ========================================================================

uint64 USFAutoConnectService::MakePolePairKey(const AFGHologram* PoleA, const AFGHologram* PoleB)
{
	if (!PoleA || !PoleB) return 0;
	
	uint32 IdA = PoleA->GetUniqueID();
	uint32 IdB = PoleB->GetUniqueID();
	
	// Sort IDs so (A,B) and (B,A) produce the same key
	uint32 LowId = FMath::Min(IdA, IdB);
	uint32 HighId = FMath::Max(IdA, IdB);
	
	return ((uint64)LowId << 32) | (uint64)HighId;
}

AFGHologram* USFAutoConnectService::UpdateOrCreatePipeForPolePair(
	AFGHologram* ParentHologram,
	AFGHologram* SourcePole,
	AFGHologram* TargetPole,
	UFGPipeConnectionComponent* SourceConnector,
	UFGPipeConnectionComponent* TargetConnector,
	int32 PipeTier,
	bool bWithIndicator,
	int32 PipeIndex)
{
	if (!ParentHologram || !SourcePole || !TargetPole || !Subsystem)
	{
		return nullptr;
	}
	
	uint64 PairKey = MakePolePairKey(SourcePole, TargetPole);
	FStackablePipeState& State = StackablePipeStates.FindOrAdd(ParentHologram);
	
	// Get pole positions - these should be WORLD positions
	FVector SourcePolePos = SourcePole->GetActorLocation();
	FVector TargetPolePos = TargetPole->GetActorLocation();
	
	// Calculate positions using pole actor location + connector relative offset
	FVector StartPos, EndPos;
	if (SourceConnector)
	{
		FVector ConnectorRelative = SourceConnector->GetRelativeLocation();
		StartPos = SourcePolePos + SourcePole->GetActorRotation().RotateVector(ConnectorRelative);
	}
	else
	{
		// No connector component on hologram - use pole location + Z offset for snap point
		StartPos = SourcePolePos + FVector(0, 0, 200.0f);
	}
	
	if (TargetConnector)
	{
		FVector ConnectorRelative = TargetConnector->GetRelativeLocation();
		EndPos = TargetPolePos + TargetPole->GetActorRotation().RotateVector(ConnectorRelative);
	}
	else
	{
		// No connector component on hologram - use pole location + Z offset for snap point
		EndPos = TargetPolePos + FVector(0, 0, 200.0f);
	}
	
	// DEBUG: Log positions to diagnose pipe placement issue
	UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🔧 PIPE POSITIONS [%d]: SourcePole=%s @ %s, TargetPole=%s @ %s"),
		PipeIndex, *SourcePole->GetName(), *SourcePolePos.ToString(), *TargetPole->GetName(), *TargetPolePos.ToString());
	UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🔧 PIPE ENDPOINTS [%d]: Start=%s, End=%s, Dist=%.1f"),
		PipeIndex, *StartPos.ToString(), *EndPos.ToString(), FVector::Dist(StartPos, EndPos));
	
	// [#400] Bow toward each support's facing — the pipe analog of the belt #398 fix — via the shared resolver.
	// Wall pipeline supports exit perpendicular (RightVector, #268), others along the forward facing; both get the
	// chord-pitch (no #291 ramp) and the perpendicular guard. Replaces the old #291 straight-chord carryover that
	// faceted at every support on a rotated run. A straight run still reduces to the chord.
	const FVector Direction = (EndPos - StartPos);
	const FVector ToTarget = Direction.GetSafeNormal();
	const FVector ToSource = (-Direction).GetSafeNormal();

	FVector StartNormal = ResolveSupportExitNormal(SourcePole, ToTarget, IsWallPipelineSupportHologram(SourcePole));
	FVector EndNormal   = ResolveSupportExitNormal(TargetPole, ToSource, IsWallPipelineSupportHologram(TargetPole));

	if (StartNormal.IsNearlyZero())
	{
		StartNormal = SourcePole ? SourcePole->GetActorForwardVector().GetSafeNormal() : FVector::ForwardVector;
	}
	if (EndNormal.IsNearlyZero())
	{
		EndNormal = TargetPole ? (-TargetPole->GetActorForwardVector()).GetSafeNormal() : -FVector::ForwardVector;
	}
	
	UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🔧 STACKABLE PIPE: Routing endpoints StartN=%s EndN=%s"), *StartNormal.ToString(), *EndNormal.ToString());
	
	// ========================================================================
	// BUILD 6-POINT SPLINE WITH 50CM STRAIGHT SECTIONS AT EACH END
	// ========================================================================
	// Stackable poles have connectors facing each other horizontally.
	// The pipe should stick out 50cm straight (parallel to ground) from each
	// pole before curving to meet in the middle.
	
	float Distance = FVector::Dist(StartPos, EndPos);
	
	// Skip if too long (game engine limit)
	if (SFConveyanceLength::ExceedsNativeLimit(Distance, *GetDefault<ASFPipelineHologram>()))
	{
		ParentHologram->AddConstructDisqualifier(UFGCDPipeTooLong::StaticClass());
		UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("🔧 STACKABLE PIPE: Skipping pipe %d - distance %.1f exceeds max %.1f"),
			PipeIndex, Distance, GetDefault<ASFPipelineHologram>()->GetMaxSplineLength());
		return nullptr;
	}
	
	// Horizontal direction between poles (parallel to ground)
	FVector HorizontalDir = EndPos - StartPos;
	HorizontalDir.Z = 0;  // Remove vertical component
	HorizontalDir = HorizontalDir.GetSafeNormal();
	
	// End position in local space
	FVector EndLocal = EndPos - StartPos;
	
	// 50cm straight section at each end
	const float StraightLength = 50.0f;
	
	// Calculate the key positions first
	FVector Point1Pos = HorizontalDir * StraightLength;                    // 50cm out from start
	FVector Point4Pos = EndLocal - HorizontalDir * StraightLength;         // 50cm in from end
	
	// The curve direction is the direct path from Point 1 to Point 4
	FVector CurveVector = Point4Pos - Point1Pos;
	FVector CurveDir = CurveVector.GetSafeNormal();
	float CurveLength = CurveVector.Size();
	
	// Tangent strengths - scale with curve length for smooth transitions
	const float HorizontalTangent = 50.0f;
	float CurveTangent = FMath::Max(50.0f, CurveLength * 0.25f);
	
	// Build 6-point spline in LOCAL space (relative to StartPos)
	TArray<FSplinePointData> SplinePoints;
	
	// Point 0: Start connector - pipe exits horizontally
	FSplinePointData Point0;
	Point0.Location = FVector::ZeroVector;
	Point0.ArriveTangent = HorizontalDir * HorizontalTangent;
	Point0.LeaveTangent = HorizontalDir * HorizontalTangent;
	SplinePoints.Add(Point0);
	
	// Point 1: End of 50cm straight section from start - transition to curve
	FSplinePointData Point1;
	Point1.Location = Point1Pos;
	Point1.ArriveTangent = HorizontalDir * HorizontalTangent;
	Point1.LeaveTangent = CurveDir * CurveTangent;
	SplinePoints.Add(Point1);
	
	// Point 2: 1/3 along the curve section
	FSplinePointData Point2;
	Point2.Location = Point1Pos + CurveDir * (CurveLength * 0.33f);
	Point2.ArriveTangent = CurveDir * CurveTangent;
	Point2.LeaveTangent = CurveDir * CurveTangent;
	SplinePoints.Add(Point2);
	
	// Point 3: 2/3 along the curve section
	FSplinePointData Point3;
	Point3.Location = Point1Pos + CurveDir * (CurveLength * 0.67f);
	Point3.ArriveTangent = CurveDir * CurveTangent;
	Point3.LeaveTangent = CurveDir * CurveTangent;
	SplinePoints.Add(Point3);
	
	// Point 4: Start of 50cm straight section at end - transition from curve
	FSplinePointData Point4;
	Point4.Location = Point4Pos;
	Point4.ArriveTangent = CurveDir * CurveTangent;
	Point4.LeaveTangent = HorizontalDir * HorizontalTangent;
	SplinePoints.Add(Point4);
	
	// Point 5: End connector - pipe enters horizontally
	FSplinePointData Point5;
	Point5.Location = EndLocal;
	Point5.ArriveTangent = HorizontalDir * HorizontalTangent;
	Point5.LeaveTangent = HorizontalDir * HorizontalTangent;
	SplinePoints.Add(Point5);
	
	UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("🔧 STACKABLE PIPE: 6-point spline (dist=%.1f, curve=%.1f)"), Distance, CurveLength);
	
	// Check if we already have a pipe for this pole pair
	TWeakObjectPtr<AFGHologram>* ExistingPipePtr = State.PipesByPolePair.Find(PairKey);
	if (ExistingPipePtr && ExistingPipePtr->IsValid())
	{
		ASFPipelineHologram* ExistingPipe = Cast<ASFPipelineHologram>(ExistingPipePtr->Get());
		if (ExistingPipe)
		{
			// Check if tier/indicator has changed - if so, we need to recreate the pipe
			UClass* DesiredBuildClass = Subsystem->GetPipeClassFromConfig(PipeTier, bWithIndicator, nullptr);
			UClass* CurrentBuildClass = ExistingPipe->GetBuildClass();
			
			if (DesiredBuildClass && CurrentBuildClass != DesiredBuildClass)
			{
				// Tier or indicator changed - destroy existing pipe and create new one below
				UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🔧 STACKABLE PIPE: Tier/indicator changed for pair 0x%016llX - recreating pipe"), PairKey);
				
				// Remove from parent's mChildren array
				FArrayProperty* ChildrenProp = FindFProperty<FArrayProperty>(AFGHologram::StaticClass(), TEXT("mChildren"));
				if (ChildrenProp)
				{
					TArray<AFGHologram*>* ParentChildrenArray = ChildrenProp->ContainerPtrToValuePtr<TArray<AFGHologram*>>(ParentHologram);
					if (ParentChildrenArray)
					{
						ParentChildrenArray->Remove(ExistingPipe);
					}
				}
				
				ExistingPipe->Destroy();
				State.PipesByPolePair.Remove(PairKey);
				State.RouteSigByPolePair.Remove(PairKey);
				ExistingPipePtr = nullptr;  // Fall through to create new pipe
			}
			else
			{
			int32 PipeRoutingMode = 0;
			if (USFSubsystem* SmartSubsystem = USFSubsystem::Get(GetWorld()))
			{
				PipeRoutingMode = SmartSubsystem->GetAutoConnectRuntimeSettings().PipeRoutingMode;
			}

			// [#497] Skip the whole unlock -> reroute -> remesh -> relock when nothing changed —
			// same UObject-storm fix as the belt path (LockHologramPosition broadcasts a
			// representation update that creates a UMG widget per call; see FSFStackableRouteSig).
			FSFStackableRouteSig RouteSig;
			RouteSig.Start = StartPos;
			RouteSig.End = EndPos;
			RouteSig.StartNormal = StartNormal;
			RouteSig.EndNormal = EndNormal;
			RouteSig.RoutingMode = PipeRoutingMode;
			RouteSig.BuildClass = CurrentBuildClass;
			if (const FSFStackableRouteSig* LastSig = State.RouteSigByPolePair.Find(PairKey))
			{
				if (LastSig->Matches(RouteSig))
				{
					ExistingPipe->SetActorHiddenInGame(false);
					ExistingPipe->SetPlacementMaterialState(USFHologramDataService::GetRawPlacementMaterialState(ParentHologram));
					return ExistingPipe;
				}
			}

			// ========================================================================
			// GRID SCALING PATTERN: Temporary unlock -> Update -> Restore lock
			// Same pattern as SFGridSpawnerService uses for grid children visibility
			// ========================================================================
			bool bParentLocked = ParentHologram->IsHologramLocked();
			bool bPipeWasLocked = ExistingPipe->IsHologramLocked();

			// Step 1: Temporarily unlock for positioning (same as TemporarilyUnlockChild)
			if (bParentLocked && bPipeWasLocked)
			{
				ExistingPipe->LockHologramPosition(false);
			}

			// Step 2: Update position and spline data
			ExistingPipe->SetActorLocation(StartPos);
			// [#383] Drive the vanilla pipe build-mode descriptors (all six modes); falls back internally.
			if (!ExistingPipe->ApplyPipeBuildModeRouting(PipeRoutingMode, StartPos, StartNormal, EndPos, EndNormal))
			{
				ExistingPipe->SetSplineDataAndUpdate(SplinePoints);
			}
			ValidateSupportPipeRoute(ParentHologram, ExistingPipe);
			
			// Step 3: Ensure visibility state is correct
			ExistingPipe->SetActorHiddenInGame(false);
			ExistingPipe->SetPlacementMaterialState(USFHologramDataService::GetRawPlacementMaterialState(ParentHologram));
			
			// Step 4: Regenerate mesh and apply hologram material
			ExistingPipe->TriggerMeshGeneration();
			ExistingPipe->ForceApplyHologramMaterial();
			
			// Step 5: Restore lock state (same as RestoreChildLock)
			// Children must match parent's lock state for visibility
			if (bParentLocked)
			{
				ExistingPipe->LockHologramPosition(true);
			}

			State.RouteSigByPolePair.Add(PairKey, RouteSig);

			UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("🔧 STACKABLE PIPE: Updated existing pipe %s for pair 0x%016llX (locked=%d)"),
				*ExistingPipe->GetName(), PairKey, bParentLocked ? 1 : 0);
			
			return ExistingPipe;
			}  // end else (tier unchanged)
		}  // end if (ExistingPipe)
	}  // end if (ExistingPipePtr)
	
	// CREATE new pipe hologram
	UClass* PipeBuildClass = Subsystem->GetPipeClassFromConfig(PipeTier, bWithIndicator, nullptr);
	if (!PipeBuildClass)
	{
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🔧 STACKABLE PIPE: No pipe build class for tier %d"), PipeTier);
		return nullptr;
	}
	
	static int32 StackablePipeCounter = 0;
	FName ChildName(*FString::Printf(TEXT("StackablePipe_%d"), StackablePipeCounter++));
	
	FActorSpawnParameters SpawnParams;
	SpawnParams.Name = ChildName;
	SpawnParams.Owner = ParentHologram->GetOwner();
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	SpawnParams.bDeferConstruction = true;
	
	UWorld* World = ParentHologram->GetWorld();
	if (!World)
	{
		return nullptr;
	}
	
	ASFPipelineHologram* PipeChild = World->SpawnActor<ASFPipelineHologram>(
		ASFPipelineHologram::StaticClass(),
		StartPos,
		FRotator::ZeroRotator,
		SpawnParams
	);
	
	if (!PipeChild)
	{
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🔧 STACKABLE PIPE: SpawnActor returned null"));
		return nullptr;
	}
	
	PipeChild->SetReplicates(false);
	PipeChild->SetReplicateMovement(false);
	PipeChild->SetBuildClass(PipeBuildClass);
	PipeChild->Tags.AddUnique(FName(TEXT("SF_StackableChild")));
	
	// Set the pipe recipe so vanilla can aggregate costs for children
	TSubclassOf<UFGRecipe> PipeRecipe = Subsystem->GetPipeRecipeForTier(PipeTier, bWithIndicator);
	if (PipeRecipe)
	{
		PipeChild->SetRecipe(PipeRecipe);
	}
	
	USFHologramDataService::DisableValidation(PipeChild);
	USFHologramDataService::MarkAsChild(PipeChild, ParentHologram, ESFChildHologramType::AutoConnect);
	
	// Store data for post-build wiring
	FSFHologramData* HoloData = USFHologramDataService::GetOrCreateData(PipeChild);
	if (HoloData)
	{
		HoloData->bIsStackablePipe = true;
		HoloData->StackablePipeConn0 = SourceConnector;
		HoloData->StackablePipeConn1 = TargetConnector;
		HoloData->StackablePipeIndex = PipeIndex;
	}
	
	// [#497] BEFORE FinishSpawning: inert clearance-detector registration (see belt path).
	PipeChild->SetActorEnableCollision(false);
	PipeChild->FinishSpawning(FTransform(StartPos));
	
	// Set snapped connections for validation
	if (SourceConnector || TargetConnector)
	{
		FProperty* SnappedProp = AFGPipelineHologram::StaticClass()->FindPropertyByName(TEXT("mSnappedConnectionComponents"));
		if (SnappedProp)
		{
			void* PropAddr = SnappedProp->ContainerPtrToValuePtr<void>(PipeChild);
			UFGPipeConnectionComponentBase** SnappedArray = static_cast<UFGPipeConnectionComponentBase**>(PropAddr);
			if (SnappedArray)
			{
				SnappedArray[0] = SourceConnector;
				SnappedArray[1] = TargetConnector;
			}
		}
	}
	
	int32 PipeRoutingMode = 0;
	if (USFSubsystem* SmartSubsystem = USFSubsystem::Get(GetWorld()))
	{
		PipeRoutingMode = SmartSubsystem->GetAutoConnectRuntimeSettings().PipeRoutingMode;
	}
	// [#383] Drive the vanilla pipe build-mode descriptors (all six modes); falls back internally.
	if (!PipeChild->ApplyPipeBuildModeRouting(PipeRoutingMode, StartPos, StartNormal, EndPos, EndNormal))
	{
		PipeChild->SetSplineDataAndUpdate(SplinePoints);
	}
	PipeChild->SetActorHiddenInGame(false);
	PipeChild->SetActorEnableCollision(false);
	PipeChild->SetActorTickEnabled(false);
	PipeChild->RegisterAllComponents();
	PipeChild->SetPlacementMaterialState(EHologramMaterialState::HMS_OK);
	
	ParentHologram->AddChild(PipeChild, ChildName);
	ValidateSupportPipeRoute(ParentHologram, PipeChild);
	
	PipeChild->TriggerMeshGeneration();
	PipeChild->ForceApplyHologramMaterial();
	
	// Track by pole-pair key
	State.PipesByPolePair.Add(PairKey, PipeChild);

	// [#497] Record the routed signature so unchanged pairs skip the whole update next eval.
	{
		FSFStackableRouteSig CreatedSig;
		CreatedSig.Start = StartPos;
		CreatedSig.End = EndPos;
		CreatedSig.StartNormal = StartNormal;
		CreatedSig.EndNormal = EndNormal;
		CreatedSig.RoutingMode = PipeRoutingMode;
		CreatedSig.BuildClass = PipeBuildClass;
		State.RouteSigByPolePair.Add(PairKey, CreatedSig);
	}

	UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🔧 STACKABLE PIPE: Created new pipe %s for pair 0x%016llX (dist=%.1f)"),
		*ChildName.ToString(), PairKey, Distance);
	
	return PipeChild;
}

void USFAutoConnectService::RemoveOrphanedPipes(AFGHologram* ParentHologram, const TSet<uint64>& ActivePolePairs)
{
	if (!ParentHologram)
	{
		return;
	}
	
	FStackablePipeState* State = StackablePipeStates.Find(ParentHologram);
	if (!State)
	{
		return;
	}
	
	// Get parent's mChildren array for removal
	FArrayProperty* ChildrenProp = FindFProperty<FArrayProperty>(AFGHologram::StaticClass(), TEXT("mChildren"));
	TArray<AFGHologram*>* ParentChildrenArray = nullptr;
	if (ChildrenProp)
	{
		ParentChildrenArray = ChildrenProp->ContainerPtrToValuePtr<TArray<AFGHologram*>>(ParentHologram);
	}
	
	// Find and remove pipes for pole pairs that are no longer active
	TArray<uint64> KeysToRemove;
	for (auto& Pair : State->PipesByPolePair)
	{
		if (!ActivePolePairs.Contains(Pair.Key))
		{
			KeysToRemove.Add(Pair.Key);
			
			if (Pair.Value.IsValid())
			{
				AFGHologram* Pipe = Pair.Value.Get();
				if (ParentChildrenArray)
				{
					ParentChildrenArray->Remove(Pipe);
				}
				UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🔧 STACKABLE PIPE: Removing orphaned pipe %s (pair 0x%016llX)"),
					*Pipe->GetName(), Pair.Key);
				Pipe->Destroy();
			}
		}
	}
	
	for (uint64 Key : KeysToRemove)
	{
		State->PipesByPolePair.Remove(Key);
		State->RouteSigByPolePair.Remove(Key);
	}
}

void USFAutoConnectService::CleanupAllStackablePipes(AFGHologram* ParentHologram)
{
	if (!ParentHologram)
	{
		return;
	}
	
	FStackablePipeState* State = StackablePipeStates.Find(ParentHologram);
	if (!State || State->PipesByPolePair.Num() == 0)
	{
		return;
	}
	
	UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🔧 STACKABLE PIPE CLEANUP: Removing all %d pipes for %s"),
		State->PipesByPolePair.Num(), *ParentHologram->GetName());
	
	// Get parent's mChildren array for removal
	FArrayProperty* ChildrenProp = FindFProperty<FArrayProperty>(AFGHologram::StaticClass(), TEXT("mChildren"));
	TArray<AFGHologram*>* ParentChildrenArray = nullptr;
	if (ChildrenProp)
	{
		ParentChildrenArray = ChildrenProp->ContainerPtrToValuePtr<TArray<AFGHologram*>>(ParentHologram);
	}
	
	for (auto& Pair : State->PipesByPolePair)
	{
		if (Pair.Value.IsValid())
		{
			AFGHologram* Pipe = Pair.Value.Get();
			if (ParentChildrenArray)
			{
				ParentChildrenArray->Remove(Pipe);
			}
			Pipe->Destroy();
		}
	}
	
	State->PipesByPolePair.Empty();
	StackablePipeStates.Remove(ParentHologram);
}

void USFAutoConnectService::FinalizeBeltChildrenVisibility(AFGHologram* ParentHologram)
{
	if (!ParentHologram)
	{
		return;
	}
	
	// Get belt previews for this distributor. #436: side-connection and manifold belts now live in
	// SEPARATE maps (see DistributorManifoldBeltPreviews field comment) - finalize BOTH, or the
	// manifold lane belts spawn but never get made visible/material-matched (the happy-path
	// "manifold lanes don't show" regression from the initial map split).
	TArray<TSharedPtr<FBeltPreviewHelper>>* Previews = DistributorBeltPreviews.Find(ParentHologram);
	TArray<TSharedPtr<FBeltPreviewHelper>>* ManifoldPreviews = DistributorManifoldBeltPreviews.Find(ParentHologram);
	if ((!Previews || Previews->Num() == 0) && (!ManifoldPreviews || ManifoldPreviews->Num() == 0))
	{
		return;
	}

	// Finalize visibility and locking for all belt children (matches stackable pattern)
	bool bParentLocked = ParentHologram->IsHologramLocked();
	EHologramMaterialState ParentMaterialState = USFHologramDataService::GetRawPlacementMaterialState(ParentHologram);

	auto FinalizeSet = [bParentLocked, ParentMaterialState](const TArray<TSharedPtr<FBeltPreviewHelper>>* Set)
	{
		if (!Set)
		{
			return;
		}
		for (const TSharedPtr<FBeltPreviewHelper>& Preview : *Set)
		{
			if (Preview.IsValid() && Preview->IsPreviewValid())
			{
				AFGSplineHologram* BeltChild = Preview->GetHologram();
				if (BeltChild)
				{
					// Ensure visibility (critical for locked parent updates)
					BeltChild->SetActorHiddenInGame(false);

					// Match parent's material state (valid/invalid)
					BeltChild->SetPlacementMaterialState(ParentMaterialState);

					// Match parent's lock state
					if (bParentLocked && !BeltChild->IsHologramLocked())
					{
						BeltChild->LockHologramPosition(true);
					}
				}
			}
		}
	};
	FinalizeSet(Previews);
	// Manifold previews are only finalized (and un-hidden) while distributor chaining is enabled;
	// with Chain off they are deliberately HIDDEN mid-aim (HideManifoldDistributorPreviews) and this
	// pass must not flip them back on.
	if (Subsystem && Subsystem->GetAutoConnectRuntimeSettings().bChainDistributors)
	{
		FinalizeSet(ManifoldPreviews);
	}

	UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("✅ Finalized visibility for %d side + %d manifold belt children of %s (locked=%d)"),
		Previews ? Previews->Num() : 0, ManifoldPreviews ? ManifoldPreviews->Num() : 0, *ParentHologram->GetName(), bParentLocked ? 1 : 0);
}

void USFAutoConnectService::ProcessPowerPoles(AFGHologram* ParentHologram)
{
	if (!ParentHologram)
	{
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("⚡ ProcessPowerPoles: null parent hologram"));
		return;
	}
	
	// Issue #198: Skip if Smart is disabled for current action (double-tap)
	if (Subsystem && Subsystem->IsSmartDisabledForCurrentAction())
	{
		// Clear any existing previews since we're disabled
		ClearAllPowerPreviews();
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("⚡ ProcessPowerPoles: Skipped - Smart disabled for current action"));
		return;
	}

	UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("⚡ ProcessPowerPoles: Starting power pole analysis for %s"), 
		*ParentHologram->GetName());

	// Get or create power manager for this parent hologram
	TSharedPtr<FSFPowerAutoConnectManager>* ManagerPtr = PowerAutoConnectManagers.Find(ParentHologram);
	
	if (!ManagerPtr || !ManagerPtr->IsValid())
	{
		// Create new manager
		TSharedPtr<FSFPowerAutoConnectManager> NewManager = MakeShared<FSFPowerAutoConnectManager>();
		NewManager->Initialize(Subsystem, this);
		PowerAutoConnectManagers.Add(ParentHologram, NewManager);
		ManagerPtr = &PowerAutoConnectManagers[ParentHologram];
		
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("⚡ ProcessPowerPoles: Created new power manager"));
	}

	// Process all power poles through the manager
	if (ManagerPtr->IsValid())
	{
		(*ManagerPtr)->ProcessAllPowerPoles(ParentHologram);
		
		// Power pole affordability is now handled by GetCost hook - vanilla ValidatePlacementAndCost
	// will automatically check the total cost (poles + wires) and add disqualifiers
	}
}

void USFAutoConnectService::ClearAllPowerPreviews()
{
	UE_LOG(LogSmartAutoConnect, Verbose, TEXT("⚡ ClearAllPowerPreviews: Clearing all power line previews (%d managers)"),
		PowerAutoConnectManagers.Num());
	
	// CRITICAL: Commit planned connections BEFORE clearing anything!
	// This is called when build happens (hologram destroyed), so we need to preserve
	// the planned connections for the deferred OnPowerPoleBuilt processing.
	// The new hologram will trigger ProcessAllPowerPoles which would clear PlannedPoleConnections
	// BEFORE OnActorSpawned can call CommitBuildingConnections, so we do it here first.
	if (Subsystem)
	{
		Subsystem->CommitBuildingConnections();
	}
	
	// Clear all power lines from all managers
	for (auto& Pair : PowerAutoConnectManagers)
	{
		if (Pair.Value.IsValid())
		{
			Pair.Value->ClearPowerLinePreviews();
			Pair.Value->ClearAllReservations();
			Pair.Value->ResetSpacingState();
		}
	}
	
	// Now remove all managers
	PowerAutoConnectManagers.Empty();
	
	// Note: power wire costs now aggregate through real child holograms.
}

FSFPowerAutoConnectManager* USFAutoConnectService::GetPowerManager(AFGHologram* PoleHologram)
{
	if (!PoleHologram)
	{
		return nullptr;
	}
	
	if (TSharedPtr<FSFPowerAutoConnectManager>* ManagerPtr = PowerAutoConnectManagers.Find(PoleHologram))
	{
		if (ManagerPtr->IsValid())
		{
			return ManagerPtr->Get();
		}
	}
	
	return nullptr;
}

TArray<FPowerPoleGridNode> USFAutoConnectService::AnalyzeGridTopology(const TArray<AFGHologram*>& AllPoles)
{
	TArray<FPowerPoleGridNode> GridNodes;
	
	UE_LOG(LogSmartAutoConnect, Verbose, TEXT("⚡ AnalyzeGridTopology: Analyzing %d poles"), AllPoles.Num());
	
	if (AllPoles.Num() == 0)
	{
		return GridNodes;
	}
	
	// Issue #244: Use GRID POSITIONS instead of spatial distance for neighbor detection
	// This correctly handles transforms like stepping, rotation, stagger that change positions
	// Grid positions are computed from array index - children spawn in Z→X→Y order
	// Parent is at (0,0,0), first child at (0,1,0), etc.
	
	// Get grid dimensions from subsystem
	USFSubsystem* SmartSubsystem = USFSubsystem::Get(AllPoles[0]->GetWorld());
	if (!SmartSubsystem)
	{
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("⚡ AnalyzeGridTopology: No subsystem - falling back to empty"));
		return GridNodes;
	}
	
	const FSFCounterState& CounterState = SmartSubsystem->GetCounterState();
	UE_LOG(LogSmartAutoConnect, Verbose, TEXT("⚡ AnalyzeGridTopology: Grid dimensions %dx%dx%d"),
		FMath::Abs(CounterState.GridCounters.X), FMath::Abs(CounterState.GridCounters.Y), FMath::Abs(CounterState.GridCounters.Z));

	// Build a map from grid cell to pole hologram.
	// #459: children carry their own UNSIGNED grid cell via USFGridCoordComponent (#418 coordinate
	// keying) - read it directly instead of decoding the cell from array index. GetHologramChildren()
	// is no longer in strict Z→X→Y spawn order since the time-budget batcher / deferred construction
	// landed, so the old index decode mis-mapped every pole and made the power lines wire diagonally
	// across the grid regardless of Grid Axis mode. Mirrors the belt-support sibling fixed at the same
	// time (ProcessStackable*Supports, ~line 200). Cells are unsigned, so neighbors step by +/-1 below.
	TMap<FIntVector, AFGHologram*> GridPositionToPole;
	TMap<AFGHologram*, FIntVector> PoleToGridPosition;

	// Parent is always at cell (0,0,0) and never carries a coord component (it is the grid origin).
	if (AllPoles.Num() > 0 && AllPoles[0])
	{
		const FIntVector ParentPos(0, 0, 0);
		GridPositionToPole.Add(ParentPos, AllPoles[0]);
		PoleToGridPosition.Add(AllPoles[0], ParentPos);
	}

	// Children (AllPoles[1..]) self-report their cell. Skip any that never got keyed (they simply
	// go unwired rather than being mis-mapped).
	for (int32 PoleIndex = 1; PoleIndex < AllPoles.Num(); ++PoleIndex)
	{
		AFGHologram* Pole = AllPoles[PoleIndex];
		if (!Pole)
		{
			continue;
		}
		FIntVector Cell;
		if (USFGridCoordComponent::TryGetCell(Pole, Cell))
		{
			GridPositionToPole.Add(Cell, Pole);
			PoleToGridPosition.Add(Pole, Cell);
		}
	}

	UE_LOG(LogSmartAutoConnect, Verbose, TEXT("⚡ AnalyzeGridTopology: Mapped %d poles to grid positions"), PoleToGridPosition.Num());
	
	// Now find neighbors by grid position (adjacent = differ by 1 in exactly one axis)
	for (AFGHologram* Pole : AllPoles)
	{
		if (!Pole)
		{
			continue;
		}
		
		FIntVector* GridPosPtr = PoleToGridPosition.Find(Pole);
		if (!GridPosPtr)
		{
			continue;
		}
		
		FIntVector GridPos = *GridPosPtr;
		
		FPowerPoleGridNode Node;
		Node.Pole = Pole;
		Node.GridPosition = FIntVector2(GridPos.X, GridPos.Y);
		
		// Find X-axis neighbors (differ by 1 in X, same Y and Z). Cells are unsigned, so step +/-1.
		FIntVector XPosNeighbor(GridPos.X + 1, GridPos.Y, GridPos.Z);
		FIntVector XNegNeighbor(GridPos.X - 1, GridPos.Y, GridPos.Z);

		if (AFGHologram** XPosPtr = GridPositionToPole.Find(XPosNeighbor))
		{
			Node.XAxisNeighbors.Add(*XPosPtr);
		}
		if (AFGHologram** XNegPtr = GridPositionToPole.Find(XNegNeighbor))
		{
			Node.XAxisNeighbors.Add(*XNegPtr);
		}

		// Find Y-axis neighbors (differ by 1 in Y, same X and Z).
		FIntVector YPosNeighbor(GridPos.X, GridPos.Y + 1, GridPos.Z);
		FIntVector YNegNeighbor(GridPos.X, GridPos.Y - 1, GridPos.Z);
		
		if (AFGHologram** YPosPtr = GridPositionToPole.Find(YPosNeighbor))
		{
			Node.YAxisNeighbors.Add(*YPosPtr);
		}
		if (AFGHologram** YNegPtr = GridPositionToPole.Find(YNegNeighbor))
		{
			Node.YAxisNeighbors.Add(*YNegPtr);
		}
		
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("⚡ Pole %s at grid[%d,%d,%d]: %d X-neighbors, %d Y-neighbors"),
			*Pole->GetName(), GridPos.X, GridPos.Y, GridPos.Z,
			Node.XAxisNeighbors.Num(), Node.YAxisNeighbors.Num());
		
		GridNodes.Add(Node);
	}
	
	return GridNodes;
}

bool USFAutoConnectService::AreGridAxisNeighbors(AFGHologram* PoleA, AFGHologram* PoleB, 
	const FVector& GridXAxis, const FVector& GridYAxis, bool bXAxis)
{
	if (!PoleA || !PoleB)
	{
		return false;
	}
	
	FVector PosA = PoleA->GetActorLocation();
	FVector PosB = PoleB->GetActorLocation();
	
	// Maximum connection distance: 100m (10000cm)
	float Distance = FVector::Dist(PosA, PosB);
	if (Distance > 10000.0f)
	{
		return false;
	}
	
	FVector Delta = PosB - PosA;
	
	// Project delta onto grid axes
	// GridXAxis = Forward (columns), GridYAxis = Right (rows)
	float DeltaGridX = FVector::DotProduct(Delta, GridXAxis);  // Component along grid X (Forward)
	float DeltaGridY = FVector::DotProduct(Delta, GridYAxis);  // Component along grid Y (Right)
	float DeltaZ = Delta.Z; // Z is always world Z (height)
	
	// Tolerance for "same axis" detection (1m = 100cm)
	const float AxisTolerance = 100.0f;
	
	if (bXAxis)
	{
		// X-axis neighbors: Small Y component and Z difference, significant X component
		// This checks if they're on the same axis, but NOT if they're immediate neighbors
		// The immediate neighbor check is done in ConnectPoleToNeighbors by finding closest
		return FMath::Abs(DeltaGridY) < AxisTolerance && FMath::Abs(DeltaZ) < AxisTolerance;
	}
	else
	{
		// Y-axis neighbors: Small X component and Z difference, significant Y component
		return FMath::Abs(DeltaGridX) < AxisTolerance && FMath::Abs(DeltaZ) < AxisTolerance;
	}
}

int32 USFAutoConnectService::CalculateCableCost(float Distance)
{
	// Convert cm to meters
	float DistanceInMeters = Distance / 100.0f;
	
	// 1 Cable per 25 meters, rounded up
	int32 CablesNeeded = FMath::CeilToInt(DistanceInMeters / 25.0f);
	
	return FMath::Max(1, CablesNeeded); // Minimum 1 cable
}

// ========================================
// STACKABLE CONVEYOR POLE BELT FUNCTIONS
// ========================================

AFGHologram* USFAutoConnectService::UpdateOrCreateBeltForPolePair(
	AFGHologram* ParentHologram,
	AFGHologram* SourcePole,
	AFGHologram* TargetPole,
	UFGFactoryConnectionComponent* SourceConnector,
	UFGFactoryConnectionComponent* TargetConnector,
	int32 BeltTier,
	int32 BeltIndex,
	int32 StackChainId,
	int32 StackChainIndex)
{
	if (!ParentHologram || !SourcePole || !TargetPole || !Subsystem)
	{
		return nullptr;
	}
	
	uint64 PairKey = MakePolePairKey(SourcePole, TargetPole);
	FStackableBeltState& State = StackableBeltStates.FindOrAdd(ParentHologram);
	
	// Get connector positions for spline routing
	// NOTE: Stackable pole connectors are SnapOnly0 - they're snap points, not directional connectors
	// The connector normal points UP (vertical), not toward the next pole
	// For belt routing, we need HORIZONTAL direction between poles
	FVector StartPos = SourceConnector ? SourceConnector->GetComponentLocation() : SourcePole->GetActorLocation();
	FVector EndPos = TargetConnector ? TargetConnector->GetComponentLocation() : TargetPole->GetActorLocation();
	
	// Issue #291: For stackable/ceiling poles, the belt must exit the pole pointing DIRECTLY at
	// the partner pole (including pitch from any height delta). Using the pole's forward vector
	// produced a visible bulge/ramp at the pole whenever pole forward didn't exactly match
	// ToTarget — e.g., slight Z delta between poles (Dot > 0 so the old sign flip didn't fire),
	// or pole rotation perpendicular to the grid axis (Dot ≈ 0, also no flip → S-curve).
	//
	// Issue #268: Wall conveyor poles exit belts perpendicular to the wall (RightVector),
	// which is a deliberate orientation choice on the pole itself — preserve that behavior.
	const bool bUseRightVector = IsWallConveyorPoleHologram(ParentHologram);

	FVector Direction = (EndPos - StartPos);
	const FVector ToTarget = Direction.GetSafeNormal();
	const FVector ToSource = (-Direction).GetSafeNormal();

	FVector StartNormal;
	FVector EndNormal;

	// [#398 belts + wall hardening] Route both branches through the shared resolver: wall poles exit perpendicular
	// (RightVector, #268); stackable / ceiling / regular exit along the forward facing. Both now get the chord-pitch
	// and perpendicular handling, so every belt pole type bows on a rotated run without ramping on height deltas.
	StartNormal = ResolveSupportExitNormal(SourcePole, ToTarget, bUseRightVector);
	EndNormal   = ResolveSupportExitNormal(TargetPole, ToSource, bUseRightVector);

	// Degenerate fallbacks (overlapping poles / zero direction)
	if (StartNormal.IsNearlyZero())
	{
		StartNormal = SourcePole ? SourcePole->GetActorForwardVector().GetSafeNormal() : FVector::ForwardVector;
	}
	if (EndNormal.IsNearlyZero())
	{
		EndNormal = TargetPole ? (-TargetPole->GetActorForwardVector()).GetSafeNormal() : -FVector::ForwardVector;
	}
	
	UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🚧 STACKABLE BELT: Routing from %s to %s, StartN=%s EndN=%s, Dist=%.1f"),
		*StartPos.ToString(),
		*EndPos.ToString(),
		*StartNormal.ToString(),
		*EndNormal.ToString(),
		Direction.Size());
	
	// Check if we already have a belt for this pole pair
	TWeakObjectPtr<AFGHologram>* ExistingBeltPtr = State.BeltsByPolePair.Find(PairKey);
	if (ExistingBeltPtr && ExistingBeltPtr->IsValid())
	{
		ASFConveyorBeltHologram* ExistingBelt = Cast<ASFConveyorBeltHologram>(ExistingBeltPtr->Get());
		if (ExistingBelt)
		{
			// Check if tier has changed - if so, recreate the belt
			UClass* DesiredBuildClass = Subsystem->GetBeltClassForTier(BeltTier, nullptr);
			UClass* CurrentBuildClass = ExistingBelt->GetBuildClass();
			
			if (DesiredBuildClass && CurrentBuildClass != DesiredBuildClass)
			{
				// Tier changed - destroy existing belt and create new one below
				UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🚧 STACKABLE BELT: Tier changed for pair 0x%016llX - recreating belt"), PairKey);
				
				FArrayProperty* ChildrenProp = FindFProperty<FArrayProperty>(AFGHologram::StaticClass(), TEXT("mChildren"));
				if (ChildrenProp)
				{
					TArray<AFGHologram*>* ParentChildrenArray = ChildrenProp->ContainerPtrToValuePtr<TArray<AFGHologram*>>(ParentHologram);
					if (ParentChildrenArray)
					{
						ParentChildrenArray->Remove(ExistingBelt);
					}
				}
				
				ExistingBelt->Destroy();
				State.BeltsByPolePair.Remove(PairKey);
				State.RouteSigByPolePair.Remove(PairKey);
				ExistingBeltPtr = nullptr;
			}
			else
			{
				int32 BeltRoutingMode = 0;
				if (USFSubsystem* SmartSubsystem = USFSubsystem::Get(GetWorld()))
				{
					BeltRoutingMode = SmartSubsystem->GetAutoConnectRuntimeSettings().BeltRoutingMode;
				}

				// [#497] Skip the whole unlock -> reroute -> remesh -> relock when nothing changed.
				// The relock churn wasn't just wasted CPU: vanilla LockHologramPosition broadcasts an
				// actor-representation update whose UI listener creates a UMG widget per call — at
				// hundreds of pairs per debounced eval that allocation storm hit the 2.1M UObject cap
				// (fatal). During a scaling drag existing pairs never move; only new pairs route.
				FSFStackableRouteSig RouteSig;
				RouteSig.Start = StartPos;
				RouteSig.End = EndPos;
				RouteSig.StartNormal = StartNormal;
				RouteSig.EndNormal = EndNormal;
				RouteSig.RoutingMode = BeltRoutingMode;
				RouteSig.BuildClass = CurrentBuildClass;
				if (const FSFStackableRouteSig* LastSig = State.RouteSigByPolePair.Find(PairKey))
				{
					if (LastSig->Matches(RouteSig))
					{
						// Idempotent/cheap upkeep only (material state early-outs on same state).
						ExistingBelt->SetActorHiddenInGame(false);
						ExistingBelt->SetPlacementMaterialState(USFHologramDataService::GetRawPlacementMaterialState(ParentHologram));
						return ExistingBelt;
					}
				}

				// Update existing belt position and spline
				bool bParentLocked = ParentHologram->IsHologramLocked();
				bool bBeltWasLocked = ExistingBelt->IsHologramLocked();

				if (bParentLocked && bBeltWasLocked)
				{
					ExistingBelt->LockHologramPosition(false);
				}

				ExistingBelt->SetActorLocation(StartPos);
				// [#380] Drive the vanilla build-mode descriptors so Curve/Straight actually take effect
				// (shared with Extend lanes); falls back to AutoRouteSplineWithNormals internally.
				ExistingBelt->ApplyBeltBuildModeRouting(BeltRoutingMode, StartPos, StartNormal, EndPos, EndNormal);
				ValidateSupportBeltRoute(ParentHologram, ExistingBelt);

				ExistingBelt->SetActorHiddenInGame(false);
				ExistingBelt->SetPlacementMaterialState(USFHologramDataService::GetRawPlacementMaterialState(ParentHologram));
				ExistingBelt->TriggerMeshGeneration();
				ExistingBelt->ForceApplyHologramMaterial();

				if (bParentLocked)
				{
					ExistingBelt->LockHologramPosition(true);
				}

				State.RouteSigByPolePair.Add(PairKey, RouteSig);

				UE_LOG(LogSmartAutoConnect, VeryVerbose, TEXT("🚧 STACKABLE BELT: Updated existing belt %s for pair 0x%016llX"),
					*ExistingBelt->GetName(), PairKey);

				return ExistingBelt;
			}
		}
	}
	
	// CREATE new belt hologram
	UClass* BeltBuildClass = Subsystem->GetBeltClassForTier(BeltTier, nullptr);
	const TSubclassOf<UFGRecipe> BeltRecipe = Subsystem->GetBeltRecipeForTier(BeltTier);
	if (!BeltBuildClass || !BeltRecipe)
	{
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🚧 STACKABLE BELT: No belt build class for tier %d"), BeltTier);
		return nullptr;
	}
	
	static int32 StackableBeltCounter = 0;
	FName ChildName(*FString::Printf(TEXT("StackableBelt_%d"), StackableBeltCounter++));
	
	FActorSpawnParameters SpawnParams;
	SpawnParams.Name = ChildName;
	SpawnParams.Owner = ParentHologram->GetOwner();
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	SpawnParams.bDeferConstruction = true;
	
	UWorld* World = ParentHologram->GetWorld();
	if (!World)
	{
		return nullptr;
	}
	
	ASFConveyorBeltHologram* BeltChild = World->SpawnActor<ASFConveyorBeltHologram>(
		ASFConveyorBeltHologram::StaticClass(),
		StartPos,
		FRotator::ZeroRotator,
		SpawnParams
	);
	
	if (!BeltChild)
	{
		UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🚧 STACKABLE BELT: SpawnActor returned null"));
		return nullptr;
	}
	
	BeltChild->SetReplicates(false);
	BeltChild->SetReplicateMovement(false);
	BeltChild->SetBuildClass(BeltBuildClass);
	// Bind the selected native recipe before quoting or validating this preview.
	// Late binding at commit can change the price from the recipe-less fallback.
	BeltChild->SetRecipe(BeltRecipe);
	BeltChild->Tags.AddUnique(FName(TEXT("SF_StackableChild")));
	// [#497] BEFORE FinishSpawning: with actor collision already off, BeginPlay registers the
	// clearance detector inert — no overlap storm against thousands of sibling detectors (the
	// old post-spawn SetActorEnableCollision(false) paid the storm TWICE: registration at
	// BeginPlay, teardown at the disable; capture 13).
	BeltChild->SetActorEnableCollision(false);

	// [#331] Propagate the Blueprint Designer context: vanilla copies the hologram's designer
	// onto the constructed buildable (pre-BeginPlay), so a Smart-spawned hologram that lacks it
	// builds buildables the designer never tracks (invisible to blueprint capture).
	if (AFGBuildableBlueprintDesigner* Designer = ParentHologram->GetBlueprintDesigner())
	{
		BeltChild->SetInsideBlueprintDesigner(Designer);
	}
	
	USFHologramDataService::DisableValidation(BeltChild);
	USFHologramDataService::MarkAsChild(BeltChild, ParentHologram, ESFChildHologramType::AutoConnect);
	
	// Store data for post-build wiring (ConfigureComponents will use this)
	FSFHologramData* HoloData = USFHologramDataService::GetOrCreateData(BeltChild);
	if (HoloData)
	{
		HoloData->bIsStackableBelt = true;
		HoloData->StackableBeltIndex = BeltIndex;
		// Store pole connector references for ConfigureComponents to wire after construction
		HoloData->StackableBeltConn0 = SourceConnector;  // Belt output connects to source pole
		HoloData->StackableBeltConn1 = TargetConnector;  // Belt input connects to target pole
		// Chain identity: at Construct the belt connects (by reference) to its run neighbour(s)
		// and registers — connect-then-register (THESIS §5.1b). -1 = not a chain member.
		HoloData->StackChainId = StackChainId;
		HoloData->StackChainIndex = StackChainIndex;
	}
	
	BeltChild->FinishSpawning(FTransform(StartPos));
	
	// Set snapped connections to prevent child pole spawning
	BeltChild->SetSnappedConnections(SourceConnector, TargetConnector);
	
	int32 BeltRoutingMode = 0;
	if (USFSubsystem* SmartSubsystem = USFSubsystem::Get(GetWorld()))
	{
		BeltRoutingMode = SmartSubsystem->GetAutoConnectRuntimeSettings().BeltRoutingMode;
	}
	// [#380] Drive the vanilla build-mode descriptors so Curve/Straight actually take effect
	// (shared with Extend lanes); falls back to AutoRouteSplineWithNormals internally.
	BeltChild->ApplyBeltBuildModeRouting(BeltRoutingMode, StartPos, StartNormal, EndPos, EndNormal);
	
	BeltChild->SetActorHiddenInGame(false);
	BeltChild->SetActorEnableCollision(false);
	BeltChild->SetActorTickEnabled(false);
	BeltChild->RegisterAllComponents();
	BeltChild->SetPlacementMaterialState(EHologramMaterialState::HMS_OK);
	
	ParentHologram->AddChild(BeltChild, ChildName);
	ValidateSupportBeltRoute(ParentHologram, BeltChild);
	
	BeltChild->TriggerMeshGeneration();
	BeltChild->ForceApplyHologramMaterial();
	
	// Track by pole-pair key
	State.BeltsByPolePair.Add(PairKey, BeltChild);

	// [#497] Record the routed signature so unchanged pairs skip the whole update next eval.
	{
		FSFStackableRouteSig CreatedSig;
		CreatedSig.Start = StartPos;
		CreatedSig.End = EndPos;
		CreatedSig.StartNormal = StartNormal;
		CreatedSig.EndNormal = EndNormal;
		CreatedSig.RoutingMode = BeltRoutingMode;
		CreatedSig.BuildClass = BeltBuildClass;
		State.RouteSigByPolePair.Add(PairKey, CreatedSig);
	}

	UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🚧 STACKABLE BELT: Created new belt %s for pair 0x%016llX"),
		*ChildName.ToString(), PairKey);
	
	return BeltChild;
}

void USFAutoConnectService::RemoveOrphanedBelts(AFGHologram* ParentHologram, const TSet<uint64>& ActivePolePairs)
{
	if (!ParentHologram)
	{
		return;
	}
	
	FStackableBeltState* State = StackableBeltStates.Find(ParentHologram);
	if (!State)
	{
		return;
	}
	
	FArrayProperty* ChildrenProp = FindFProperty<FArrayProperty>(AFGHologram::StaticClass(), TEXT("mChildren"));
	TArray<AFGHologram*>* ParentChildrenArray = nullptr;
	if (ChildrenProp)
	{
		ParentChildrenArray = ChildrenProp->ContainerPtrToValuePtr<TArray<AFGHologram*>>(ParentHologram);
	}
	
	TArray<uint64> KeysToRemove;
	for (auto& Pair : State->BeltsByPolePair)
	{
		if (!ActivePolePairs.Contains(Pair.Key))
		{
			KeysToRemove.Add(Pair.Key);
			
			if (Pair.Value.IsValid())
			{
				AFGHologram* Belt = Pair.Value.Get();
				if (ParentChildrenArray)
				{
					ParentChildrenArray->Remove(Belt);
				}
				UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🚧 STACKABLE BELT: Removing orphaned belt %s (pair 0x%016llX)"),
					*Belt->GetName(), Pair.Key);
				Belt->Destroy();
			}
		}
	}
	
	for (uint64 Key : KeysToRemove)
	{
		State->BeltsByPolePair.Remove(Key);
		State->RouteSigByPolePair.Remove(Key);
	}
}

void USFAutoConnectService::CleanupAllStackableBelts(AFGHologram* ParentHologram)
{
	if (!ParentHologram)
	{
		return;
	}
	
	FStackableBeltState* State = StackableBeltStates.Find(ParentHologram);
	if (!State || State->BeltsByPolePair.Num() == 0)
	{
		return;
	}
	
	UE_LOG(LogSmartAutoConnect, Verbose, TEXT("🚧 CleanupAllStackableBelts: Cleaning up %d belt children for %s"),
		State->BeltsByPolePair.Num(), *ParentHologram->GetName());
	
	FArrayProperty* ChildrenProp = FindFProperty<FArrayProperty>(AFGHologram::StaticClass(), TEXT("mChildren"));
	TArray<AFGHologram*>* ParentChildrenArray = nullptr;
	if (ChildrenProp)
	{
		ParentChildrenArray = ChildrenProp->ContainerPtrToValuePtr<TArray<AFGHologram*>>(ParentHologram);
	}
	
	for (auto& Pair : State->BeltsByPolePair)
	{
		if (Pair.Value.IsValid())
		{
			AFGHologram* Belt = Pair.Value.Get();
			if (ParentChildrenArray)
			{
				ParentChildrenArray->Remove(Belt);
			}
			Belt->Destroy();
		}
	}
	
	State->BeltsByPolePair.Empty();
	StackableBeltStates.Remove(ParentHologram);
}
