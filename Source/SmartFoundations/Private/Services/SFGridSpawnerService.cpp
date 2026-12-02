// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Services/SFGridSpawnerService.h"
#include "Subsystem/SFSubsystem.h"
#include "Subsystem/SFHologramHelperService.h"
#include "Subsystem/SFValidationService.h"
#include "Subsystem/SFPositionCalculator.h"
#include "Features/AutoConnect/SFAutoConnectService.h"
#include "Features/AutoConnect/SFAutoConnectOrchestrator.h"
#include "Features/PipeAutoConnect/SFPipeConnectorFinder.h"
#include "Holograms/Adapters/ISFHologramAdapter.h"
#include "Buildables/FGBuildable.h"
#include "Hologram/FGWaterPumpHologram.h"
#include "Hologram/FGBuildableHologram.h"
#include "Hologram/FGBlueprintHologram.h"  // [#168] blueprint clone content-convention correction
#include "Holograms/Logistics/SFConveyorBeltHologram.h"
#include "Holograms/Logistics/SFPassthroughChildHologram.h"
#include "Hologram/FGCeilingLightHologram.h"
#include "Hologram/FGFloodlightHologram.h"
#include "Hologram/FGWallAttachmentHologram.h"
#include "Hologram/FGStandaloneSignHologram.h"
#include "Holograms/Logistics/SFWaterPumpChildHologram.h"
#include "Data/SFBuildableSizeRegistry.h"
#include "Features/Scaling/SFGridCoordComponent.h"
#include "Features/Scaling/SFScalingSpec.h"
#include "Holograms/Core/SFSignHologramState.h"
#include "Holograms/Core/SFSignSupportMode.h"
#include "SmartFoundations.h"
#include "FGPlayerController.h"
#include "FGCharacterPlayer.h"
#include "FGInventoryComponent.h"
#include "FGPipeConnectionComponent.h"
#include "Features/Arrows/SFArrowModule_StaticMesh.h"

namespace
{
    void GatherJunctionGridGuidelines(AFGBuildableHologram& Junction, TArray<FFGHologramGuidelineData>& OutGuides)
    {
        constexpr float AlignmentToleranceCm = 1.0f;
        constexpr float SearchRadiusCm = 1200.0f;
        const FVector CellLocation = Junction.GetActorLocation();
        const auto CellPorts = Junction.GetRelevantPipeConnectionsForGuidelines();
        TArray<AFGBuildable*> Nearby;
        FSFPipeConnectorFinder::FindNearbyPipeBuildings(&Junction, SearchRadiusCm, Nearby);
        for (AFGBuildable* Anchor : Nearby)
        {
            if (!Junction.ShouldActorBeConsideredForGuidelines(Anchor))
            {
                continue;
            }

            TArray<UFGPipeConnectionComponent*> AnchorPorts;
            FSFPipeConnectorFinder::GetPipeConnectors(Anchor, AnchorPorts);
            const TArray<AActor*> Excluded = {&Junction, Anchor};
            for (UFGPipeConnectionComponent* AnchorPort : AnchorPorts)
            {
                for (UFGPipeConnectionComponent* CellPort : CellPorts)
                {
                    if (CellPort && Junction.AreConnectionsAlignedForGuidelines(CellPort, AnchorPort,
                            FVector::ZeroVector, AlignmentToleranceCm, 10.0f)
                        && Junction.IsClearPathForGuidelines(CellPort->GetComponentLocation(),
                            AnchorPort->GetComponentLocation(), Excluded))
                    {
                        OutGuides.Emplace(AnchorPort, CellPort, AnchorPort->GetComponentTransform(),
                            CellPort->GetComponentLocation() - CellLocation, EGuideLineType::GLT_Pipe);
                    }
                }
            }
        }
    }

    bool SuppressExtendOwnedGridOperation(USFSubsystem* Subsystem, const TCHAR* Context, bool bWarnOnSuppressedRegen)
    {
        if (!Subsystem || !Subsystem->ShouldSuppressNormalGridChildren())
        {
            return false;
        }

        const bool bRestoredExtendActive = Subsystem->IsRestoredExtendModeActive();
        if (bWarnOnSuppressedRegen && bRestoredExtendActive)
        {
            SF_RESTORE_DIAGNOSTIC_LOG(LogSmartGrid, Warning,
                TEXT("[SmartRestore][Extend] WARNING normal grid regeneration while restored topology active: context=%s parent=%s"),
                Context,
                *GetNameSafe(Subsystem->GetActiveHologram()));
        }
        else
        {
            SF_RESTORE_DIAGNOSTIC_LOG(LogSmartGrid, Log,
                TEXT("[SmartRestore][Extend] Suppressing normal Smart grid spawn/update: context=%s parent=%s liveExtend=%d restoredExtend=%d"),
                Context,
                *GetNameSafe(Subsystem->GetActiveHologram()),
                Subsystem->IsExtendModeActive() ? 1 : 0,
                bRestoredExtendActive ? 1 : 0);
        }

        Subsystem->ClearNormalGridChildrenForExtendSuppression(Context);
        return true;
    }
}

void USFGridSpawnerService::Initialize(USFSubsystem* InSubsystem)
{
    Subsystem = InSubsystem;
}

namespace SFJunctionGridGuides
{
void Refresh(AFGHologram* Root)
{
    if (!IsValid(Root) || Root->GetParentHologram() || Root->GetNetMode() == NM_DedicatedServer
        || !USFAutoConnectService::IsPipelineJunctionHologram(Root))
    {
        return;
    }

    const USFSubsystem* Smart = USFSubsystem::Get(Root->GetWorld());
    const FSFHologramHelperService* Helper = Smart && Smart->GetActiveHologram() == Root
        ? Smart->GetHologramHelper() : nullptr;
    const auto* ParentBuildable = Cast<AFGBuildableHologram>(Root);
    if (!Helper || !ParentBuildable)
    {
        return;
    }

    for (const TWeakObjectPtr<AFGHologram>& Entry : Helper->GetSpawnedChildren())
    {
        auto* Junction = Cast<AFGBuildableHologram>(Entry.Get());
        if (!Junction || Junction->GetParentHologram() != Root || Junction->GetBuildClass() != Root->GetBuildClass())
        {
            continue;
        }

        TArray<FFGHologramGuidelineData> Guides;
        if (!Root->IsHidden() && !ParentBuildable->GetHideGuidelineVisuals()
            && !Junction->GetHideGuidelineVisuals() && !Junction->IsHidden())
        {
            constexpr float AlignedConnectionToleranceCm = 1.0f;
            Junction->GatherNearbyGuidelines(Junction->GetActorLocation(), Guides, AlignedConnectionToleranceCm);
            if (Guides.IsEmpty() && !Junction->GetActorEnableCollision())
            {
                GatherJunctionGridGuidelines(*Junction, Guides);
            }
        }

        // Native placement refreshes the child previews and may clear their guide meshes.
        // Update our positioned cells after that refresh, without snapping them away from the grid.
        Junction->UpdateGuidelineVisuals(Guides);
    }
}
}

void USFGridSpawnerService::RegenerateChildHologramGrid()
{
    if (!Subsystem.IsValid()) return;
    USFSubsystem* SS = Subsystem.Get();
    if (!SS) return;

    if (SuppressExtendOwnedGridOperation(SS, TEXT("RegenerateChildHologramGrid"), true))
    {
        return;
    }

    if (AFGHologram* ParentHologram = SS->GetActiveHologram())
    {
        SFSignSupportMode::BeforeGridUpdate(ParentHologram);
        if (FSFHologramHelperService* HologramHelper = SS->GetHologramHelper())
        {
            auto UpdateCallback = [SS]()
            {
                if (USFGridSpawnerService* SpawnerLocal = SS->GetGridSpawnerService())
                {
                    SpawnerLocal->UpdateChildPositions();
                }
            };

            // NOTE: ValidationService/Adapter/Controller accessed via SS accessors or members
            FIntVector& GridRef = SS->AccessGridCountersRef();
            float& BaselineRef = SS->AccessBaselineHeightZRef();
            HologramHelper->RegenerateChildHologramGrid(
                ParentHologram,
                GridRef,                      // non-const ref (may be adjusted)
                SS->GetValidationService(),
                SS->GetCurrentAdapter(),
                SS->GetLastController(),
                BaselineRef,                  // non-const ref (may be adjusted)
                UpdateCallback
            );

            // Sync adjusted grid back to CounterState (authoritative)
            FSFCounterState NewState = SS->GetCounterState();
            NewState.GridCounters = SS->GetGridCounters();
            SS->UpdateCounterState(NewState);

            // The helper invokes UpdateCallback after child count changes. Calling
            // UpdateChildPositions() again here cancels/restarts the same progressive
            // batch and doubles the work during rapid scaling.
        }
    }
}

void USFGridSpawnerService::QueueChildForDestroy(AFGHologram* Child)
{
    if (!Subsystem.IsValid()) return;
    USFSubsystem* SS = Subsystem.Get();
    if (!SS || !Child) return;

    if (FSFHologramHelperService* Helper = SS->GetHologramHelper())
    {
        // Detach subsystem delegate if bound to prevent re-entrancy
        if (Child->OnDestroyed.IsAlreadyBound(SS, &USFSubsystem::OnChildHologramDestroyed))
        {
            Child->OnDestroyed.RemoveDynamic(SS, &USFSubsystem::OnChildHologramDestroyed);
        }
        Helper->QueueChildForDestroy(Child);
    }
}

void USFGridSpawnerService::FlushPendingDestroy()
{
    if (!Subsystem.IsValid()) return;
    USFSubsystem* SS = Subsystem.Get();
    if (!SS) return;

    if (FSFHologramHelperService* Helper = SS->GetHologramHelper())
    {
        Helper->FlushPendingDestroy();
    }
}

bool USFGridSpawnerService::CanSafelyDestroyChildren() const
{
    if (!Subsystem.IsValid()) return true;
    const USFSubsystem* SS = Subsystem.Get();
    if (!SS) return true;
    if (const FSFHologramHelperService* Helper = SS->GetHologramHelper())
    {
        return Helper->CanSafelyDestroyChildren(SS->GetActiveHologram());
    }
    return !SS->GetActiveHologram();
}

void USFGridSpawnerService::ForceDestroyPendingChildren()
{
    if (!Subsystem.IsValid()) return;
    USFSubsystem* SS = Subsystem.Get();
    if (!SS) return;

    if (FSFHologramHelperService* Helper = SS->GetHologramHelper())
    {
        Helper->ForceDestroyPendingChildren();
    }
}

void USFGridSpawnerService::UpdateChildPositions()
{
    if (!Subsystem.IsValid()) return;
    USFSubsystem* SS = Subsystem.Get();
    if (!SS) return;

    if (SuppressExtendOwnedGridOperation(SS, TEXT("UpdateChildPositions"), false))
    {
        return;
    }

    // Phase 2: Get children from HologramHelper (now owns SpawnedChildren tracking)
    TArray<TWeakObjectPtr<AFGHologram>> SpawnedChildren;
    if (FSFHologramHelperService* HologramHelper = SS->GetHologramHelper())
    {
        SpawnedChildren = HologramHelper->GetSpawnedChildren();
    }

    if (!SS->GetActiveHologram())
    {
        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("UpdateChildPositions: Early return - No active hologram"));
        return;
    }

    SFSignSupportMode::BeforeGridUpdate(SS->GetActiveHologram());

    // CRITICAL: Even if there are no children, we must trigger the orchestrator to clean up orphaned previews
    if (SpawnedChildren.Num() == 0)
    {
        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("UpdateChildPositions: No children - triggering orchestrator for cleanup"));

        if (AFGHologram* Parent = SS->GetActiveHologram())
        {
            if (USFAutoConnectOrchestrator* Orchestrator = SS->GetOrCreateOrchestrator(Parent))
            {
                // Phase 4: Type-safe grid cleanup (Belts vs Pipes vs Power vs Support Structures)
                if (USFAutoConnectService::IsDistributorHologram(Parent))
                {
                    Orchestrator->OnGridChanged();
                }
                if (USFAutoConnectService::IsPipelineJunctionHologram(Parent))
                {
                    Orchestrator->OnPipeGridChanged();
                }
                if (USFAutoConnectService::IsPowerPoleHologram(Parent))
                {
                    Orchestrator->OnPowerPolesMoved();  // Don't force recreate for cleanup
                }
                // Issue #220: Support structure auto-connect (stackable poles)
                if (USFAutoConnectService::IsBeltSupportHologram(Parent))
                {
                    Orchestrator->OnStackableConveyorPolesChanged();
                }
                if (USFAutoConnectService::IsPipeSupportHologram(Parent))
                {
                    Orchestrator->OnStackablePipelineSupportsChanged();
                }
                // #405: Stackable hypertube support auto-connect (preview)
                if (USFAutoConnectService::IsHypertubeAutoConnectSupportHologram(Parent))
                {
                    Orchestrator->OnStackableHypertubeSupportsChanged();
                }
                // Issue #187: Floor hole pipe auto-connect
                if (USFAutoConnectService::IsPassthroughPipeHologram(Parent))
                {
                    Orchestrator->OnFloorHolePipesChanged();
                }
                // [#168] Smart! Blueprints: seam conduits orphan-clean when the grid empties
                if (Cast<AFGBlueprintHologram>(Parent))
                {
                    Orchestrator->OnBlueprintSeamsChanged();
                }
                UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   🎯 Orchestrator: Triggered cleanup for valid types (no children)"));
            }
        }
        return;
    }

    UE_LOG(LogSmartGrid, VeryVerbose, TEXT("UpdateChildPositions: Called with %d children"), SpawnedChildren.Num());

    // Drop any invalid or disabled children before iterating
    int32 OriginalCount = SpawnedChildren.Num();
    int32 DisabledCount = 0;
    int32 InvalidCount = 0;

    if (FSFHologramHelperService* HologramHelper = SS->GetHologramHelper())
    {
        SpawnedChildren.RemoveAll([&DisabledCount, &InvalidCount](const TWeakObjectPtr<AFGHologram>& Child)
        {
            if (!Child.IsValid())
            {
                InvalidCount++;
                return true;  // Remove null/invalid children
            }

            if (Child->IsDisabled())
            {
                DisabledCount++;
                UE_LOG(LogSmartGrid, VeryVerbose, TEXT("      Filtering disabled child: %s"), *Child->GetName());
                return true;
            }

            return false;
        });
    }

    if (DisabledCount > 0 || InvalidCount > 0)
    {
        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   Filtered SpawnedChildren: %d total → %d active (removed %d disabled, %d invalid)"),
            OriginalCount, SpawnedChildren.Num(), DisabledCount, InvalidCount);
    }

    if (SpawnedChildren.Num() == 0)
    {
        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   No active children to position after filtering"));
        return;
    }

    AFGHologram* ParentHologram = SS->GetActiveHologram();
    FVector ParentLocation = ParentHologram->GetActorLocation();
    FRotator ParentRotation = ParentHologram->GetActorRotation();
    FVector ParentNudgeOffset = ParentHologram->GetHologramNudgeOffset();

    // DEBUG: Log parent state including nudge offset
    FVector ParentAnchorOffset = SS->GetCachedAnchorOffset();
    UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   🔍 PARENT STATE: Location=%s, NudgeOffset=%s, AnchorOffset=%s"),
        *ParentLocation.ToString(), *ParentNudgeOffset.ToString(), *ParentAnchorOffset.ToString());

    // Use cached building size
    FVector ItemSize = SS->GetCachedBuildingSize();

    if (!ItemSize.Equals(SS->GetLastLoggedItemSize(), 0.5f))
    {
        SS->SetLastLoggedItemSize(ItemSize);
        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("ITEM SIZE USED FOR SPACING: %s (CachedBuildingSize=%s)"),
            *ItemSize.ToString(), *SS->GetCachedBuildingSize().ToString());
    }

    // Use a single live grid snapshot for this whole positioning pass. The helper
    // mutates the legacy grid reference while rebuilding children, and CounterState
    // can lag behind during the same scale input tick.
    const FIntVector GridCounters = SS->GetGridCounters();
    const FIntVector CounterStateGrid = SS->GetCounterState().GridCounters;
    FSFCounterState PositionCounterState = SS->GetCounterState();
    PositionCounterState.GridCounters = GridCounters;

    if (CounterStateGrid != GridCounters)
    {
        UE_LOG(LogSmartGrid, Verbose,
            TEXT("UpdateChildPositions: CounterState grid [%d,%d,%d] differs from live grid [%d,%d,%d]; using live grid for child transforms."),
            CounterStateGrid.X, CounterStateGrid.Y, CounterStateGrid.Z,
            GridCounters.X, GridCounters.Y, GridCounters.Z);
    }

    // Calculate grid dimensions from the live grid snapshot
    int32 XCount = FMath::Abs(GridCounters.X);
    int32 YCount = FMath::Abs(GridCounters.Y);
    int32 ZCount = FMath::Abs(GridCounters.Z);

    // Calculate grid directions
    int32 XDir = GridCounters.X >= 0 ? 1 : -1;
    int32 YDir = GridCounters.Y >= 0 ? 1 : -1;
    int32 ZDir = GridCounters.Z >= 0 ? 1 : -1;

    UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   Grid dimensions: %dx%dx%d, directions: [%d,%d,%d]"),
        XCount, YCount, ZCount, XDir, YDir, ZDir);

    // #418 coordinate keying: build the positioning batch from each child's OWN grid cell
    // (USFGridCoordComponent) instead of re-deriving cells from array order against the CURRENT
    // grid dimensions. The old decode made YCount the divisor of every child's cell, so growing
    // the inner axis (Y) remapped every existing child -> full-grid visible refresh. Cells are
    // stored unsigned; direction is applied here from the live counters, so flipping a scale
    // direction repositions children correctly without changing their identity.
    TArray<FSFHologramHelperService::FGridIndex> GridIndices;
    GridIndices.Reserve(SpawnedChildren.Num());

    for (int32 ChildArrayIndex = 0; ChildArrayIndex < SpawnedChildren.Num(); ++ChildArrayIndex)
    {
        const TWeakObjectPtr<AFGHologram>& ChildPtr = SpawnedChildren[ChildArrayIndex];
        FIntVector Cell;
        if (!ChildPtr.IsValid() || !USFGridCoordComponent::TryGetCell(ChildPtr.Get(), Cell))
        {
            // No cell yet (child predates assignment; picked up on the next regen) - skip
            // rather than guess a position from array order.
            continue;
        }

        FSFHologramHelperService::FGridIndex GridIndex;
        GridIndex.X = Cell.X * XDir;
        GridIndex.Y = Cell.Y * YDir;
        GridIndex.Z = Cell.Z * ZDir;
        GridIndex.ChildArrayIndex = ChildArrayIndex;
        GridIndices.Add(GridIndex);
    }

    UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   Pre-computed %d grid indices for progressive batch"), GridIndices.Num());
    if (GridIndices.Num() == 0 && SpawnedChildren.Num() > 0)
    {
        UE_LOG(LogSmartGrid, Verbose,
            TEXT("UpdateChildPositions: Computed zero grid indices for %d children. Live grid is [%d,%d,%d]. Children will remain at spawn locations."),
            SpawnedChildren.Num(), GridCounters.X, GridCounters.Y, GridCounters.Z);
    }

    // Create update callback (called once per child during batch processing)
    auto UpdateCallback = [SS, SpawnedChildren, GridIndices, ParentHologram, ParentLocation, ParentRotation, ItemSize, PositionCounterState](int32 IndexInBatch) -> void
    {
        if (!GridIndices.IsValidIndex(IndexInBatch))
        {
            UE_LOG(LogSmartGrid, VeryVerbose,
                TEXT("UpdateChildPositions: Invalid batch index %d for %d grid indices"),
                IndexInBatch, GridIndices.Num());
            return;
        }

        FSFHologramHelperService* HologramHelper = SS->GetHologramHelper();
        if (!HologramHelper) return;

        const FSFHologramHelperService::FGridIndex& GridIndex = GridIndices[IndexInBatch];
        const TWeakObjectPtr<AFGHologram>& Child = SpawnedChildren[GridIndex.ChildArrayIndex];

        if (!Child.IsValid())
        {
            return;
        }

        AFGHologram* ChildHologram = Child.Get();
        if (!IsValid(ChildHologram))
        {
            return;
        }

        if (ASFConveyorBeltHologram* BeltChild = Cast<ASFConveyorBeltHologram>(ChildHologram))
        {
            UE_LOG(LogSmartGrid, VeryVerbose,
                TEXT("GRID POSITIONER touching belt child %s (parent=%s) grid=[%d,%d,%d] loc=%s"),
                *BeltChild->GetName(),
                *GetNameSafe(ParentHologram),
                GridIndex.X, GridIndex.Y, GridIndex.Z,
                *BeltChild->GetActorLocation().ToString());
        }

        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("      Positioning child %d at grid [%d,%d,%d]"),
            GridIndex.ChildArrayIndex, GridIndex.X, GridIndex.Y, GridIndex.Z);

        // CRITICAL FIX: DO NOT pass AnchorOffset to CalculateChildPosition
        //
        // DISCOVERY: CalculateChildPosition can add AnchorOffset to the returned position,
        // but the direct actor transform path expects the final world position.
        // Passing AnchorOffset here would still pre-offset children before placement.
        //
        // EXAMPLE: Splitter with AnchorOffset.Z = -100cm
        // - CalculateChildPosition with AnchorOffset: returns Z=8699.990 + (-100) = 8599.990
        // - Direct actor placement uses that already-offset position
        // - Result: 100cm too low
        //
        // SOLUTION: Pass FVector::ZeroVector to CalculateChildPosition and let
        // the direct actor transform path place the child without hologram API tracing/snapping.
        // This prevents AnchorOffset from being applied a second time.

        // Calculate position using PositionCalculator (NO AnchorOffset - direct actor transform path)
        FVector ChildPosition = ParentLocation;
        if (FSFPositionCalculator* PosCalc = SS->GetPositionCalculator())
        {
            ChildPosition = PosCalc->CalculateChildPosition(
                GridIndex.X,
                GridIndex.Y,
                GridIndex.Z,
                ParentLocation,
                ParentRotation,
                ItemSize,
                PositionCounterState,
                GridIndex.ChildArrayIndex,
                FVector::ZeroVector, // No anchor double-compensation.
                ParentHologram->GetBuildClass()
            );
        }

        // [#168] SMART! BLUEPRINTS - content-convention correction. The parent's root was
        // re-seated by the interactive build-gun flow; clones carry the natural staged
        // convention, so their CONTENTS hang off the root shifted by a constant per-blueprint
        // delta (measured at staging, e.g. (+100,-400,0)). Shift the clone ROOT by the delta
        // (rotated into the parent frame) so preview AND construction - both root-derived -
        // tile exactly like the parent.
        {
            const FVector BlueprintContentDelta = SS->GetBlueprintChildContentDelta();
            if (!BlueprintContentDelta.IsZero() && Cast<AFGBlueprintHologram>(ChildHologram))
            {
                ChildPosition += ParentRotation.RotateVector(BlueprintContentDelta);
            }
        }

        // === COMPREHENSIVE DIAGNOSTIC LOGGING ===
        FVector OldPosition = ChildHologram->GetActorLocation();
        const bool bParentWasLocked = ParentHologram->IsHologramLocked();

        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   ╔═══ CHILD %d POSITIONING START ═══"), GridIndex.ChildArrayIndex);
        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   ║ OldPos: %s"), *OldPosition.ToString());
        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   ║ CalcPos: %s (from PositionCalculator)"), *ChildPosition.ToString());
        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   ║ ParentLocked: %d"), bParentWasLocked ? 1 : 0);

        // Get AnchorOffset for diagnostics
        FVector ChildAnchorOffset = FVector::ZeroVector;
        if (AFGBuildableHologram* BuildableChild = Cast<AFGBuildableHologram>(ChildHologram))
        {
            UClass* ChildBuildClass = BuildableChild->GetBuildClass();
            if (ChildBuildClass)
            {
                FSFBuildableSizeProfile ChildProfile = USFBuildableSizeRegistry::GetProfile(ChildBuildClass);
                ChildAnchorOffset = ChildProfile.AnchorOffset;
                UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   ║ ChildAnchorOffset: %s (from registry)"), *ChildAnchorOffset.ToString());
            }
        }

        // Calculate child rotation - includes arc rotation if radial transform is active
        FRotator ChildRotation = ParentRotation;
        const FSFCounterState& Counter = PositionCounterState;
        if (!FMath::IsNearlyZero(Counter.RotationZ))
        {
            // ROTATION MODE: Each child rotates progressively along the arc
            // Each building rotates to face tangent to the arc (same direction as arc curves)
            // The rotation matches the arc direction - positive RotationZ = clockwise arc = clockwise building rotation
            // [#372] Yaw builds up along the SAME axis the arc progresses on (matches the position
            // fan): default X (run curves), or Y when RotationAxis == Y (rows fan out). GridIndex.X/.Y
            // are signed (X*XDir / Y*YDir). Without the Y case a 1-wide Y grid keeps X==0 -> no turn.
            // Y-progression swaps the arc's forward/curve axes (X<->Y), a reflection that flips the
            // tangent handedness - negate the Y case so each building turns WITH the fan, not against it.
            const int32 RotProgress = (Counter.RotationAxis == ESFScaleAxis::Y) ? -GridIndex.Y : GridIndex.X;
            float ChildYawOffset = RotProgress * Counter.RotationZ;
            ChildRotation.Yaw += ChildYawOffset;

            UE_LOG(LogSmartGrid, Verbose,
                TEXT("🔄 Spawn Child[%d] progress=%d: ParentYaw=%.1f° + Offset=%.1f° = FinalYaw=%.1f°"),
                GridIndex.ChildArrayIndex, RotProgress, ParentRotation.Yaw, ChildYawOffset, ChildRotation.Yaw);
        }
        // Issue #171: Use actor transforms directly for ALL children instead of
        // SetHologramLocationAndRotation, which floor-traces/snaps and applies offsets.
        // #418 coordinate keying: cells are stable, so on a pure grow an existing child's target
        // transform is IDENTICAL - skip the actor move (and its transform/render churn) when the
        // child is already in place. Intended-transform tracking still runs unconditionally so
        // the Tier-3 drift re-apply always has a current target.
        const bool bAlreadyPlaced = ChildHologram->GetActorLocation().Equals(ChildPosition, 0.1f)
            && ChildHologram->GetActorRotation().Equals(ChildRotation, 0.05f);
        if (!bAlreadyPlaced)
        {
            ChildHologram->SetActorLocationAndRotation(ChildPosition, ChildRotation);
        }
        HologramHelper->TrackScalingChildTransform(ChildHologram, ChildPosition, ChildRotation);

        // Check position AFTER API call
        FVector NewPosition = ChildHologram->GetActorLocation();
        float DeltaZ = NewPosition.Z - OldPosition.Z;
        float OffsetFromCalc = NewPosition.Z - ChildPosition.Z;

        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   ║ NewPos: %s (after SetActorLocationAndRotation)"), *NewPosition.ToString());
        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   ║ Delta Z: %.1f cm (NewPos - OldPos)"), DeltaZ);
        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   ║ Offset from CalcPos: %.1f cm (NewPos - CalcPos)"), OffsetFromCalc);

        // Check if offset matches AnchorOffset
        if (FMath::Abs(OffsetFromCalc - ChildAnchorOffset.Z) < 1.0f)
        {
            UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   ║ ⚠️ MATCHES AnchorOffset.Z! Engine applied offset."));
        }
        else if (FMath::Abs(OffsetFromCalc) < 1.0f)
        {
            UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   ║ ✅ NO OFFSET - Position matches CalcPos exactly."));
        }
        else
        {
            UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   ║ ❓ UNEXPECTED OFFSET - Doesn't match AnchorOffset or zero."));
        }

        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   ╚═══════════════════════════════════"));

        // Delegate floor validation to ValidationService
        if (AFGBuildableHologram* BuildableChild = Cast<AFGBuildableHologram>(ChildHologram))
        {
            if (FSFValidationService* Validation = SS->GetValidationService())
            {
                const FSFCounterState& CurrentCounter = PositionCounterState;
                const bool bStepsActive = (FMath::Abs(CurrentCounter.StepsX) > 0.1f || FMath::Abs(CurrentCounter.StepsY) > 0.1f);
                const bool bNeedsFloorValidation = Validation->ShouldEnableFloorValidation(
                    ParentHologram,
                    GridIndex.Z,
                    bStepsActive
                );

                if (BuildableChild->GetNeedsValidFloor() != bNeedsFloorValidation)
                {
                    BuildableChild->SetNeedsValidFloor(bNeedsFloorValidation);
                }
            }
        }

        // Issue #200: Ceiling lights and wall floodlights have CheckValidPlacement() overrides
        // that check for ceiling/wall snapping. Children can't satisfy these checks since they're
        // positioned by Smart! via SetActorLocation. Disable tick to prevent CheckValidPlacement
        // from adding disqualifiers, and force valid material state.
        const bool bNeedsPlacementBypass = ParentHologram->IsA(AFGCeilingLightHologram::StaticClass())
            || ParentHologram->IsA(AFGFloodlightHologram::StaticClass())
            || ParentHologram->IsA(AFGWallAttachmentHologram::StaticClass())
            || USFAutoConnectService::IsRegularConveyorPoleHologram(ParentHologram)   // #354: standard conveyor pole
            || USFAutoConnectService::IsRegularPipelinePoleHologram(ParentHologram);  // #364: standard pipeline support
        if (bNeedsPlacementBypass)
        {
            ChildHologram->SetActorTickEnabled(false);
            ChildHologram->ResetConstructDisqualifiers();
            if (ChildHologram->GetHologramMaterialState() != EHologramMaterialState::HMS_OK)
            {
                ChildHologram->SetPlacementMaterialState(EHologramMaterialState::HMS_OK);
            }
        }

        // Ensure child visibility and material state match parent
        ChildHologram->SetActorHiddenInGame(false);
        if (bParentWasLocked)
        {
            ChildHologram->SetActorTickEnabled(false);
            ChildHologram->ResetConstructDisqualifiers();
        }
        // Issue #197: Water pump children run their own CheckValidPlacement() to validate
        // water position. Don't override their material state — let validation determine it.
        const bool bHasOwnValidation = ChildHologram->IsA(ASFWaterPumpChildHologram::StaticClass());
        if (!bNeedsPlacementBypass && !bHasOwnValidation)
        {
            EHologramMaterialState DesiredState = ParentHologram->GetHologramMaterialState();
            if (ChildHologram->GetHologramMaterialState() != DesiredState)
            {
                ChildHologram->SetPlacementMaterialState(DesiredState);
            }
        }

        // Restore lock state via HologramHelperService
        HologramHelper->RestoreChildLock(ChildHologram, bParentWasLocked);

        if (ParentHologram->IsA<AFGStandaloneSignHologram>())
        {
            FIntVector Cell;
            if (USFGridCoordComponent::TryGetCell(ChildHologram, Cell))
            {
                // Companion height and mounting offset depend on the final cell pose.
                // Synchronizing before this progressive move uses the previous pose
                // and can overlap poles or reject a restored height after Auto/None.
                FSFScalingSpec Spec;
                Spec.Counters = PositionCounterState;
                Spec.ItemSize = USFBuildableSizeRegistry::GetProfile(ParentHologram->GetBuildClass()).DefaultSize;
                SFSignHologramState::ApplyGridCell(ParentHologram, ChildHologram, Cell, Spec);
            }
        }

        // Special logging for water extractors
        if (ChildHologram->IsA(ASFWaterPumpChildHologram::StaticClass()))
        {
            UE_LOG(LogSmartGrid, VeryVerbose, TEXT("  [WATER EXTRACTOR] Child %s moved from %s to %s (Grid[%d,%d,%d])"),
                *ChildHologram->GetName(), *OldPosition.ToString(), *ChildPosition.ToString(),
                GridIndex.X, GridIndex.Y, GridIndex.Z);
        }
    };

    // Completion callback
    auto CompletionCallback = [SS]() -> void
    {
        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   Progressive batch reposition complete"));

        if (AFGHologram* Parent = SS->GetActiveHologram())
        {
            if (AFGPlayerController* PC = SS->GetLastController())
            {
                if (AFGCharacterPlayer* Character = Cast<AFGCharacterPlayer>(PC->GetPawn()))
                {
                    if (UFGInventoryComponent* Inventory = Character->GetInventory())
                    {
                        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   Validating parent after batch reposition"));
                        Parent->ValidatePlacementAndCost(Inventory);
                    }
                }
            }

            // Now that children are definitively positioned, trigger debounced evaluation via public API
            if (USFAutoConnectOrchestrator* Orchestrator = SS->GetOrCreateOrchestrator(Parent))
            {
                // Phase 4: Type-safe grid updates
                if (USFAutoConnectService::IsDistributorHologram(Parent))
                {
                    Orchestrator->OnGridChanged();
                }
                if (USFAutoConnectService::IsPipelineJunctionHologram(Parent))
                {
                    Orchestrator->OnPipeGridChanged();
                }
                if (USFAutoConnectService::IsPowerPoleHologram(Parent))
                {
                    Orchestrator->OnPowerPolesMoved();  // Don't force recreate for position updates
                }
                // Issue #220: Support structure auto-connect (stackable poles)
                if (USFAutoConnectService::IsBeltSupportHologram(Parent))
                {
                    Orchestrator->OnStackableConveyorPolesChanged();
                }
                if (USFAutoConnectService::IsPipeSupportHologram(Parent))
                {
                    Orchestrator->OnStackablePipelineSupportsChanged();
                }
                // #405: Stackable hypertube support auto-connect (preview)
                if (USFAutoConnectService::IsHypertubeAutoConnectSupportHologram(Parent))
                {
                    Orchestrator->OnStackableHypertubeSupportsChanged();
                }
                // Issue #187: Floor hole pipe auto-connect
                if (USFAutoConnectService::IsPassthroughPipeHologram(Parent))
                {
                    Orchestrator->OnFloorHolePipesChanged();
                }
                // [#168] Smart! Blueprints: children are definitively positioned — evaluate seams
                if (Cast<AFGBlueprintHologram>(Parent))
                {
                    Orchestrator->OnBlueprintSeamsChanged();
                }

                UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   🎯 Orchestrator: Grid updates triggered in CompletionCallback"));
            }
        }

#if SMART_ARROWS_ENABLED
        if (SS->IsArrowsRuntimeVisible() && SS->GetCurrentAdapter() && SS->GetCurrentAdapter()->IsValid())
        {
            if (UWorld* World = SS->GetWorld())
            {
                if (AFGHologram* Parent = SS->GetActiveHologram())
                {
                    FTransform CurrentTransform = SS->GetCurrentAdapter()->GetBaseTransform();
                    if (FSFArrowModule_StaticMesh* ArrowModule = SS->GetArrowModule())
                    {
                        int32 ArrowDirectionSign = 0;
                        const ELastAxisInput ArrowAxis = SS->GetEffectiveArrowAxisInput(&ArrowDirectionSign);
                        ArrowModule->UpdateArrows(World, CurrentTransform, ArrowAxis, true, ArrowDirectionSign);
                        UE_LOG(LogSmartGrid, Verbose, TEXT("   Arrows updated after child positioning"));
                    }
                }
            }
        }
#endif
    };

    if (FSFHologramHelperService* HologramHelper = SS->GetHologramHelper())
    {
        HologramHelper->BeginProgressiveBatchReposition(
            GridIndices,
            UpdateCallback,
            CompletionCallback,
            ParentHologram
        );
    }
    else
    {
        UE_LOG(LogSmartGrid, Verbose, TEXT("HologramHelper not available for progressive batch!"));
    }
}

void USFGridSpawnerService::UpdateChildrenForCurrentTransform()
{
    if (!Subsystem.IsValid()) return;
    USFSubsystem* SS = Subsystem.Get();
    if (!SS) return;

    if (SuppressExtendOwnedGridOperation(SS, TEXT("UpdateChildrenForCurrentTransform"), false))
    {
        return;
    }

    if (!SS->GetActiveHologram() || !SS->GetHologramHelper())
    {
        return;
    }

    const FTransform NewTransform = SS->GetActiveHologram()->GetActorTransform();

    auto UpdateCallback = [SS]()
    {
        if (USFGridSpawnerService* Spawner = SS->GetGridSpawnerService())
        {
            Spawner->UpdateChildPositions();
        }
    };

    auto ValidateCallback = [SS]()
    {
        if (AFGPlayerController* PC = SS->GetLastController())
        {
            if (AFGCharacterPlayer* Character = Cast<AFGCharacterPlayer>(PC->GetPawn()))
            {
                if (UFGInventoryComponent* Inventory = Character->GetInventory())
                {
                    if (AFGHologram* Parent = SS->GetActiveHologram())
                    {
                        Parent->ValidatePlacementAndCost(Inventory);
                    }
                }
            }
        }
    };

    // Reuse progressive batch reposition pattern after transform change
    if (AFGHologram* Parent = SS->GetActiveHologram())
    {
        // Kick child positions update; validation is executed in completion callback
        UpdateCallback();
        ValidateCallback();

        // Schedule auto-connect evaluation on next tick to coalesce any rapid updates
        if (UWorld* World = SS->GetWorld())
        {
            TWeakObjectPtr<USFSubsystem> WeakSS = SS;
            FTimerDelegate D;
            D.BindLambda([WeakSS]()
            {
                if (!WeakSS.IsValid()) return;
                if (AFGHologram* ParentLater = WeakSS->GetActiveHologram())
                {
                    if (USFAutoConnectOrchestrator* Orchestrator = WeakSS->GetOrCreateOrchestrator(ParentLater))
                    {
                        // Phase 4: Type-safe movement updates
                        if (USFAutoConnectService::IsDistributorHologram(ParentLater))
                        {
                            Orchestrator->OnDistributorsMoved();
                        }
                        if (USFAutoConnectService::IsPipelineJunctionHologram(ParentLater))
                        {
                            Orchestrator->OnPipeJunctionsMoved();
                        }
                        if (USFAutoConnectService::IsPowerPoleHologram(ParentLater))
                        {
                            Orchestrator->OnPowerPolesMoved();
                        }
                        // Issue #220: Support structure auto-connect (stackable poles)
                        if (USFAutoConnectService::IsBeltSupportHologram(ParentLater))
                        {
                            Orchestrator->OnStackableConveyorPolesChanged();
                        }
                        if (USFAutoConnectService::IsPipeSupportHologram(ParentLater))
                        {
                            Orchestrator->OnStackablePipelineSupportsChanged();
                        }
                        // #405: Stackable hypertube support auto-connect (preview)
                        if (USFAutoConnectService::IsHypertubeAutoConnectSupportHologram(ParentLater))
                        {
                            Orchestrator->OnStackableHypertubeSupportsChanged();
                        }
                        // Issue #187: Floor hole pipe auto-connect
                        if (USFAutoConnectService::IsPassthroughPipeHologram(ParentLater))
                        {
                            Orchestrator->OnFloorHolePipesChanged();
                        }
                        // [#168] Smart! Blueprints: transforms move endpoints — re-route seams
                        if (Cast<AFGBlueprintHologram>(ParentLater))
                        {
                            Orchestrator->OnBlueprintSeamsChanged();
                        }

                        UE_LOG(LogSmartGrid, VeryVerbose, TEXT("   🎯 Orchestrator: Movement updates triggered (next tick)"));
                    }
                }
            });
            World->GetTimerManager().SetTimerForNextTick(D);
        }
    }
}
