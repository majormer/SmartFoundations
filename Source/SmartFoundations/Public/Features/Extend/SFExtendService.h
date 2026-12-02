// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

/**
 * SFExtendService - EXTEND Feature Service
 *
 * Enables cloning of factory infrastructure (belts, lifts, pipes, distributors, junctions)
 * when placing a matching factory hologram over an existing factory building.
 *
 * Architecture (as of Dec 2025):
 * - Topology capture via WalkTopology() builds FSFExtendTopology
 * - JSON-based spawning via FSFCloneTopology::SpawnChildHolograms()
 * - Child holograms added to parent via AddChild() for vanilla cost aggregation
 * - Post-build wiring via FSFWiringManifest after factory construction
 *
 * Key Files:
 * - SFExtendService.h/.cpp - Main service (topology, previews, diagnostics)
 * - SFExtendCloneTopology.h/.cpp - clone topology capture/transform/spawn
 * - SFWiringManifest.h/.cpp - Post-build connection wiring
 *
 * Legacy systems removed (Dec 2025 cleanup):
 * - Deferred build system (PendingBuilds arrays, BuildPending* functions)
 * - Manual spawning functions (SpawnExtend*Child, SpawnManifold*Child)
 * - Old JSON system (SFExtendTopologyJSON)
 * - Cost injection (vanilla handles via AddChild)
 */

#pragma once

#include "CoreMinimal.h"
#include "UObject/NoExportTypes.h"
#include "UObject/ObjectKey.h"
#include "FGFactoryConnectionComponent.h"
#include "FGPipeConnectionComponent.h"
#include "Hologram/FGHologram.h"  // For EHologramMaterialState
#include "ItemAmount.h"  // For FItemAmount
#include "HUD/SFHUDTypes.h"  // For FSFCounterState
#include "Features/Extend/SFExtendTypes.h"  // For FSFExtendTopology, FSFConnectionChainNode, FSFPipeConnectionChainNode
#include "Features/Extend/SFExtendDetectionService.h"
#include "Features/Extend/SFExtendTopologyService.h"
#include "Features/Extend/SFExtendHologramService.h"
#include "Features/Extend/SFExtendWiringService.h"
#include "Features/Extend/SFExtendScaledService.h"  // For FSFScaledExtendClone (ScaledExtendClones member)
#include "SFExtendService.generated.h"

class AFGBuildable;
struct FSFExtendCommitSpec;
class UFGCircuitConnectionComponent;
class AFGBuildableConveyorBase;
class AFGBuildableConveyorBelt;
class AFGBuildableConveyorLift;
class AFGBuildableConveyorAttachment;
class AFGBuildablePipeline;
class AFGBuildablePipelineJunction;
class AFGBuildableFactory;
class AFGBuildablePole;
class AFGBuildablePowerPole;
class AFGHologram;
class AFGBuildGun;
class UFGBuildGunStateBuild;
class ASFFactoryHologram;
class ASFConveyorBeltHologram;
class ASFConveyorLiftHologram;
class ASFPipelineHologram;
class ASFPipelineJunctionChildHologram;
class USFExtendDiagnosticsService;
class USFExtendRestoreReplayService;
class USFExtendScaledService;
class USFSubsystem;
struct FSplinePointData;
struct FSFCloneTopology;
struct FSFWiringManifest;
class FSFExtendWiringInvocation;
struct FSFExtendNativeInputOperation;
class FSFConstructionOperationRecord;

// ESFExtendDirection enum moved to SFExtendDetectionService.h
// Topology structs (FSFConnectionChainNode, FSFPipeConnectionChainNode, FSFExtendTopology) moved to SFExtendTypes.h

// Diagnostic snapshot structs (FSFCapturedConnection/SplinePoint/Buildable, FSFBuildableSnapshot)
// and the before/after capture logic now live in SFExtendDiagnosticsService.h/.cpp (T1 split).

/**
 * Service for managing EXTEND feature - clones factory buildings with their
 * connected infrastructure (belts, distributors, pipes, junctions).
 *
 * EXTEND performs 1:1 topology cloning, duplicating the exact infrastructure
 * layout rather than discovering new connections like auto-connect.
 */
UCLASS()
class SMARTFOUNDATIONS_API USFExtendService : public UObject
{
    friend class FSFExtendAuthorityIsolationTest;
    friend class FSFRestorePreviewFrameTest;
    GENERATED_BODY()

    // Restore-replay logic lives in USFExtendRestoreReplayService but operates on this
    // service's shared replay/wiring state (StoredCloneTopology, Json* maps, etc.) in place.
    friend class USFExtendRestoreReplayService;
    // Scaled Extend planning/preview lives in USFExtendScaledService but operates on this
    // service's shared scaled/wiring state (ScaledExtendClones, StoredCloneTopology, etc.) in place.
    friend class USFExtendScaledService;
    // Narrow test fixture for the server spawn-to-merged-plan boundary.
    friend class FSFExtendServerPowerPlanTest;
    // Post-build wiring (E-chain / built-child / manifold / JSON) lives in USFExtendWiringService
    // but operates on this service's shared registry maps + StoredCloneTopology in place (slice E2).
    friend class USFExtendWiringService;

public:
    USFExtendService();

    /** Initialize with owning subsystem reference */
    void Initialize(USFSubsystem* InSubsystem);

    /** Preserve native construction/debit timing while correlating its wiring callbacks.
     * This receipt arbitrates invocation only; cohort leases and settlement are separate. */
    TSharedPtr<FSFExtendWiringInvocation> BeginNativeWiringCapture(AFGHologram* Root, FNetConstructionID NativeId);
    void EndNativeWiringCapture(const TSharedPtr<FSFExtendWiringInvocation>& Invocation);
    TSharedPtr<FSFExtendWiringInvocation> CaptureNativeWiringInvocation() const;
    void BindNativeWiringParent(AFGHologram* Root, FNetConstructionID NativeId, AActor* Parent, const TArray<AActor*>& Children);
    bool RunNativePostBuildWiring(const TSharedPtr<FSFExtendWiringInvocation>& Invocation, AFGBuildableFactory* Parent);
    const FSFCloneTopology* GetCapturedWiringTopology() const;
    const TMap<FString, TObjectPtr<AActor>>* GetCapturedWiringActors() const;
    const TArray<FSFScaledExtendClone>* GetCapturedScaledWiringPlans() const;
    AFGBuildable* ResolveCapturedWiringSource(const FString& Name) const;
    bool IsExecutingCapturedWiring() const;
    /** Conveyor edges for this invocation are owned by the native-phase adapter. */
    bool IsExecutingOwnedConveyorWiring() const;
    /** Bracket the original native Construct-then-pay continuation. */
    bool PrepareOwnedNativePayment(AFGHologram* Root);
    /** Retain bounded pre-effect refusal evidence for the operation summary. */
    void NoteOwnedNativeInputRefusal(AFGHologram* Root, const TCHAR* Stage);
    void ObserveOwnedNativePayment();
    bool IsExecutingOwnedNativeInput() const;
    bool PrepareOwnedLiftAttachments(AFGHologram* Lift);
    /** Intercepts the legacy settings timer during an owned construction only. */
    bool CaptureOwnedFactorySettingsRequest(AFGBuildable* Target, class AFGCharacterPlayer* Player);
    /** Validate stock classes, captured settings and native floor-hole placement before construction/payment. */
    bool ValidateCapturedConstructionPlan(AFGHologram* Root) const;
    /** Returns true when native input is queued/rejected; the hook must cancel its current call.
     * Dispatch must call the named native method, never capture the hook's scope. */
    bool QueueNativeBuildInput(UFGBuildGunStateBuild* Receiver, bool bReleased, bool bFinalStep,
        TFunction<void(UFGBuildGunStateBuild*, bool)> Dispatch);
    /** Own the complete remote deserialize/validate/construct/pay envelope. */
    bool QueueRemoteBuildInput(UFGBuildGunStateBuild* Receiver, const FSFExtendCommitSpec& Intent,
        const FString& MessageDigest, TFunction<void(UFGBuildGunStateBuild*)> Dispatch,
        TFunction<void()> RejectBeforeDispatch);
    bool PrepareRemoteNativeInput(AFGHologram* Root);
    bool EnterRemoteNativeEnvelope(UFGBuildGunStateBuild* Receiver);
    bool MarkOwnedNativeConstructionInvoked(AFGHologram* Root);
    /** Borrow only for the synchronous authority-isolation scope; never transfer registry ownership. */
    bool AttachNativeInputOwner(USFExtendService* Owner);
    void DetachNativeInputOwner();

    // ==================== Mode Management ====================
    // EXTEND mode is AUTOMATIC - activates when pointing at a compatible building
    // No manual toggle needed (matches original Smart! behavior)

    /** Check if EXTEND mode is currently active (has valid target) */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    bool IsExtendModeActive() const { return bHasValidTarget; }

    /** Get the current extend target building (nullptr if not active) */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    AFGBuildable* GetCurrentTarget() const { return CurrentExtendTarget.Get(); }

    /** Force clear the extend state (called when hologram changes) */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    void ClearExtendState();

    /** Shutdown service */
    void Shutdown();

    /** Check if final cleanup is needed and perform it (call when build gun leaves build mode) */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    void CheckAndPerformFinalCleanup();

    // ==================== Scaled Extend (Issue #265) ====================

    /**
     * Notify the extend service that grid state has changed (counter, spacing, steps, rotation).
     * Called from subsystem when inputs modify grid counters during extend mode.
     * Triggers recalculation of clone positions and respawning of preview holograms.
     */
    void OnScaledExtendStateChanged();

    /** Get the current extend clone count (|X| = buildings being placed; X=1 is the single parent preview) */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    int32 GetExtendCloneCount() const;

    /** Get the current extend row count (Y counter) */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    int32 GetExtendRowCount() const;

    /** Number of vertical layers, including the source layer. */
    int32 GetExtendLayerCount() const;

    /** Check if Scaled Extend is active (extend mode + clone count > 1 or row count > 1) */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    bool IsScaledExtendActive() const;

    /**
     * [#373] World position of the FURTHEST scaled-extend clone (the leading factory building), used by
     * the Smart Camera to frame the head of the run. Reads the clones the extend service already computed
     * (ScaledExtendClones: each carries a WorldOffset from the source building, already including direction
     * sign / spacing / steps / arc / rows), so the camera tracks the real placement instead of re-deriving
     * it. Returns FallbackLocation if there are no clones (e.g. between rebuilds) or the source is gone.
     */
    FVector GetFurthestScaledCloneWorldPosition(const FVector& FallbackLocation) const;

    /**
     * [#373] World position of the FURTHEST clone for a SMART RESTORE of an Extend pattern, used by the
     * Smart Camera. Restore is a distinct path from live scaled extend (IsScaledExtendActive is false -
     * no live target), so the camera would otherwise fall to the generic grid formula, which computes the
     * MIRROR of the restore's actual direction. This computes the furthest cell with the SAME function the
     * restored clones use (CalculateRestoredScaledClonePlacement), relative to the stored restore parent,
     * so the focus can never disagree with the placement. Returns FallbackLocation if no restore is active.
     */
    FVector GetFurthestRestoredCloneWorldPosition(const FVector& FallbackLocation) const;

    /** Existing run focus plus its actual directed final step; false outside a usable Extend/Restore. */
    bool TryGetCameraRunFrame(const AFGHologram* Hologram, FTransform& OutFrame) const;

    /**
     * Get the invalidation reason if the current scaled extend configuration is invalid.
     * Returns empty string if valid.
     */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    FString GetScaledExtendInvalidReason() const { return ScaledExtendInvalidReason; }

    /**
     * Check if the current scaled extend configuration is valid for placement.
     * Returns false if belt/pipe constraints are violated.
     */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    bool IsScaledExtendValid() const { return bScaledExtendValid; }

    /** Material state Extend child previews should mirror (recomputed each RefreshExtension). */
    EHologramMaterialState GetExtendChildMaterialState() const { return ExtendChildMaterialState; }

    /**
     * Depot-aware affordability for the whole extend. Compares the aggregated extend cost
     * (GetCost(true), which includes belt/pipe/lift child costs via the GetCost hook) against the
     * player inventory PLUS the Dimensional Depot (central storage). Vanilla's own CheckCanAfford
     * ignores the depot, so ASFFactoryHologram::CheckCanAfford uses this to keep the preview's
     * FGCDUnaffordable disqualifier correct, and RefreshExtension uses it to drive ExtendMaterialState.
     * Returns true when the cost cannot be evaluated (null args) so it never blocks spuriously.
     */
    bool CanAffordExtendCost(class AFGHologram* Hologram, class UFGInventoryComponent* Inventory) const;

    /**
     * Resolve the material state an Extend child preview hologram should display.
     *
     * Child holograms (belts/pipes/lifts/distributors/etc.) re-run CheckValidPlacement
     * every frame via the build gun's validation cascade, which fires AFTER our
     * RefreshExtension propagation and would otherwise reset them to HMS_OK (or read a
     * stale HMS_OK from the parent before the build gun applies the parent's
     * insufficient-materials red). Reading this authoritative, frame-order-independent
     * value instead keeps child previews in sync with the extend's real state.
     *
     * Returns the last computed extend child state while Extend mode is active, otherwise
     * HMS_OK so non-Extend uses of these hologram classes are unaffected. Safe to call
     * from any child hologram's CheckValidPlacement.
     */
    static EHologramMaterialState ResolveChildPreviewMaterialState(const UObject* WorldContext);

    // ==================== Direction Cycling (delegates to DetectionService) ====================

    /** Get current extend direction */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    ESFExtendDirection GetExtendDirection() const;

    /** Cycle to next/previous direction (called from mouse wheel) */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    void CycleExtendDirection(int32 Delta);

    /** Keep the building-relative selector aligned when input writes a signed Chain counter. */
    void SynchronizeDirectionFromCounterState(const FSFCounterState& State);

    /** Apply the current building-relative selector to the signed Chain counter. Returns true if updated. */
    bool SynchronizeChainCounterToDirection();

    /** Get offset vector for current direction based on building size */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    FVector GetDirectionOffset(const FVector& BuildingSize, const FRotator& BuildingRotation) const;

    /** Check if a specific direction is valid (no building blocking the target position) */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    bool IsDirectionValid(ESFExtendDirection Direction) const;

    /** Get the list of valid directions for the current target */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    TArray<ESFExtendDirection> GetValidDirections() const;

    /** Get the detection service (for direct access if needed) */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    USFExtendDetectionService* GetDetectionService() const { return DetectionService; }

    // ==================== Topology Walking (delegates to TopologyService) ====================

    /** Walk the connection topology from a factory building */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    bool WalkTopology(AFGBuildable* SourceBuilding);

    /** Get the current cached topology */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    const FSFExtendTopology& GetCurrentTopology() const;

    /** [EXTEND-MP] Client-side: store a server-walked topology (USFRCO reply). WalkTopology's
     *  client branch consumes it on the next activation tick. */
    void ReceiveServerTopology(const FSFExtendTopology& Topology);

    /** [EXTEND-MP] Client-side: cache the AUTHORITATIVELY derived clone topology the server
     *  pushes after every Extend commit reconstruction. GetLastCloneTopology prefers this on
     *  clients - the client's own capture has empty segment connections (GetConnection() null),
     *  which poisoned presets saved via Import-from-Last-Extend (live finding 2026-06-10:
     *  restored builds came out with unconnected belt segments). */
    void ReceiveServerCloneTopology(const struct FSFCloneTopology& Topology);

    /** [EXTEND-MP] Server-side: install the staged commit's clone topology as StoredCloneTopology
     *  so the post-build wiring pass (WireBuiltChildConnections, fed by the registries the clone
     *  children populate during Construct) finds the same state an SP build would have. */
    void SetStoredCloneTopologyForServerCommit(const struct FSFCloneTopology& Clone);

    /** [EXTEND-MP] Server-side: install the commit's SOURCE building as the Extend session anchor
     *  (LastBuiltFromBuilding + CurrentExtendTarget). The dedi never runs the preview pipeline, so
     *  the post-build wiring state it normally sets must come from the staged commit - without it
     *  the #344 daisy-chain head is null and building-to-building power never wires (live finding
     *  2026-06-10). */
    void SetServerCommitSourceBuilding(AFGBuildable* Source);

    /** [EXTEND-MP] Client-side capture: copy the active Scaled Extend clone PARAMETERS (offsets /
     *  rotations / grid coords) into the commit spec. Empty when Scaled Extend is not active. */
    void GetScaledClonePlanForCommit(TArray<struct FSFExtendCommitScaledClone>& OutClones) const;

    /** [EXTEND-MP] Client-side: build the full Extend commit spec from the live session (fresh
     *  clone topology at the hologram's CURRENT position, preview cost, source building, scaled
     *  clone parameters). Returns false when no valid Extend session backs the hologram. */
    bool BuildCommitSpecForMP(AFGHologram* ParentHologram, struct FSFExtendCommitSpec& OutSpec) const;

    /** [EXTEND-MP] Client-side: PRE-STAGE the commit on the server (throttled, ~4/s) while the
     *  Extend preview is active. The commit RPC is LARGE (spline data -> fragmented bunches) and
     *  the construct RPC is tiny; staged-at-fire lost the cross-channel race live (2026-06-10:
     *  rotated scaled fire built a bare parent). Continuous pre-staging makes the commit long
     *  since staged when the fire lands; the fire-time stage remains as the final refresh. */
    void MaybeStageCommitForMP(AFGHologram* ParentHologram);

    /** [EXTEND-MP] Client-side: stage an explicit CLEAR (invalid commit) so a stale pre-staged
     *  commit can never be consumed by a later non-Extend construct. Called on session teardown
     *  and on every non-Extend fire of a scalable class. */
    void StageCommitClearForMP();

    /** [EXTEND-MP] Server-side: reconstruct the Scaled Extend clone sets for a staged commit.
     *  Re-walks the SOURCE building's graph (authoritative on the server), installs the shipped
     *  per-clone parameters as ScaledExtendClones, and re-runs the SAME spawn pipeline the SP
     *  preview uses (SpawnScaledExtendPreviews) against the constructing parent - regenerating
     *  factory children, infrastructure topologies, rotation fix-ups, and lanes identically.
     *  Requires SetServerCommitSourceBuilding to have been called. Returns clone sets installed. */
    int32 ReconstructScaledCommitOnServer(AFGHologram* ParentHologram,
        const TArray<struct FSFExtendCommitScaledClone>& Clones);

    /** [EXTEND-MP] Server-side: reconstruct the FULL staged commit at the construct seam. Walks
     *  the source graph (authoritative - GetConnection() is real here, unlike the client where it
     *  is null and poisons every captured segment connection), derives the parent clone topology
     *  via CaptureFromTopology + FromSource(ParentOffset), installs it as StoredCloneTopology,
     *  spawns the parent clone set, then reconstructs the scaled clone sets. Returns children
     *  spawned for the parent set. A RESTORE commit (Spec.bIsRestore) has no source building to
     *  walk: the preset TEMPLATE arrives in the spec; the panel state + production recipe are
     *  installed and the SAME SP replay pipeline runs (ReplayRestoreCloneTopology). */
    int32 ReconstructCommitOnServer(AFGHologram* ParentHologram, const struct FSFExtendCommitSpec& Spec);

    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    const FSFExtendTopology& GetLastExtendTopology() const;

    TSharedPtr<FSFCloneTopology> GetLastCloneTopology() const;
    bool ReplayRestoreCloneTopology(AFGHologram* ParentHologram, const FSFCloneTopology& CloneTopology);
    void TickRestoredCloneTopology(float DeltaTime);
    void OnRestoredCloneTopologyStateChanged();
    bool IsRestoredCloneTopologyActive() const { return bRestoredCloneTopologyActive; }
    bool OwnsRestoredPreview(const AFGHologram* Hologram) const
    {
        return Hologram && bRestoredCloneTopologyActive && RestoredCloneParentHologram.Get() == Hologram;
    }
    bool IsHologramCompatibleWithRestoredCloneTopology(AFGHologram* ParentHologram) const;
    void ClearRestoredCloneTopologySession(const TCHAR* Reason);

    /** Clear cached topology data */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    void ClearTopology();

    /** Get the topology service (for direct access if needed) */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    USFExtendTopologyService* GetTopologyService() const { return TopologyService; }

    /** Get the hologram service (for direct access if needed) */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    USFExtendHologramService* GetHologramService() const { return HologramService; }

    /** Get the wiring service (for direct access if needed) */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    USFExtendWiringService* GetWiringService() const { return WiringService; }

    // ==================== Extension Execution ====================

    /**
     * Attempt to extend from a hit building
     * Called from TryUpgrade hook when EXTEND mode is active
     * @return true if extension preview was created
     */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    bool TryExtendFromBuilding(AFGBuildable* HitBuilding, AFGHologram* SourceHologram);

    /** Explicit local source selection shares native hover eligibility and commit handling. */
    bool CanSelectPanelSource(AFGBuildable* Source, AFGHologram* Hologram) const;
    bool CanOfferPanel(AFGHologram* Hologram) const;
    bool SelectPanelSource(AFGBuildable* Source, AFGHologram* Hologram);

    /** Refresh extension previews (called during hologram update) */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    void RefreshExtension(AFGHologram* SourceHologram, bool bForceRefresh = false);

    /** #342: manual Extend hold ("pin"). The vanilla Hold key (H) toggles this via
     *  HandleHologramLockToggle (deterministic hook at the build state's lock seam), so the player
     *  can freeze the current Extend preview unchanged and look around to verify clearance.
     *  Tracked SEPARATELY from bExtendCommitted (the scale-action commit) so toggling the pin never
     *  disturbs scaled Extend / transform behaviour; either flag makes Extend sticky. */
    void SetExtendManualHold(bool bHold) { bExtendManualHold = bHold; }
    bool IsExtendManualHoldActive() const { return bExtendManualHold; }

    /** [#478] Deterministic Hold-key (H) handling for the active Extend hologram, called AFTER
     *  vanilla's ToggleHologramPositionLock unlocked it. TOGGLES the manual pin per the Extend
     *  intent model: pin ON = deliberate commit of a non-scaled Extend (sticky, inspect from any
     *  angle); pin OFF = back to transient (look-away releases). The positional lock is always
     *  re-asserted â€” Extend owns placement while active. Never touches bExtendCommitted, so H can
     *  never un-stick a scaled Extend. Returns true when the press was consumed for Extend. */
    bool HandleHologramLockToggle(AFGHologram* Hologram);

    /** True when this is the hologram currently owned by the live Extend session. */
    bool IsCurrentExtendHologram(const AFGHologram* Hologram) const
    {
        return Hologram && CurrentExtendHologram.Get() == Hologram;
    }

    /** Clean up all extension child holograms */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    void CleanupExtension(AFGHologram* SourceHologram);

    // ==================== Phase 2: Belt Preview ====================

    /** Create belt preview holograms for all connection chains */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    void CreateBeltPreviews(AFGHologram* ParentHologram);

    /** Clear all belt preview holograms */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    void ClearBeltPreviews();

    // ==================== Post-Build Wiring ====================

    /**
     * Connect all chain elements (belts/lifts) after they've been built.
     * Called from deferred timer after factory construction.
     * @param NewFactory The newly constructed factory building
     */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    void ConnectAllChainElements(AFGBuildableFactory* NewFactory);

    /**
     * Wire connections between built child holograms using hologramâ†’buildable mapping from registry.
     * Must be called AFTER all child holograms are built via AddChild mechanism.
     * @param NewFactory The newly constructed factory building
     */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend")
    void WireBuiltChildConnections(AFGBuildableFactory* NewFactory);

    bool HasPendingPostBuildWiring() const;
    bool IsPostBuildWiringInProgress() const;

    /**
     * Generate wiring manifest from stored clone topology and execute all connections.
     * This is Phase 5/6 of the EXTEND workflow - called in deferred tick after build.
     * @param NewFactory The newly constructed factory building
     * @return Number of connections successfully wired
     */
    int32 GenerateAndExecuteWiring(AFGBuildableFactory* NewFactory);

    /** Re-evaluate exact native power sockets/capacity before native affordability/construction. */
    bool ValidatePowerPlanForConstruction(AFGHologram* Parent, FString& OutReason) const;

    /**
     * Register a built conveyor (belt or lift) with its chain ID and index for later wiring.
     * Called from belt/lift hologram's Construct() method.
     * @param ChainId The chain this conveyor belongs to
     * @param ChainIndex The index within the chain (for ordering)
     * @param BuiltConveyor The built conveyor buildable (belt or lift)
     * @param bIsInputChain True if this is an input chain (items flow to factory)
     */
    void RegisterBuiltConveyor(int32 ChainId, int32 ChainIndex, AFGBuildableConveyorBase* BuiltConveyor, bool bIsInputChain);

    /**
     * Get a previously built conveyor by chain ID and index.
     * Used during Construct() to get the previous belt for chain linking.
     * @param ChainId The chain to look up
     * @param ChainIndex The index within the chain
     * @return The built conveyor, or nullptr if not found
     */
    AFGBuildableConveyorBase* GetBuiltConveyor(int32 ChainId, int32 ChainIndex) const;

    /**
     * Register a built distributor with its chain ID for later wiring.
     * Called from distributor hologram's Construct() method.
     * @param ChainId The chain this distributor belongs to
     * @param BuiltDistributor The built distributor buildable
     */
    void RegisterBuiltDistributor(int32 ChainId, AFGBuildable* BuiltDistributor);

    /**
     * Get a previously built distributor by chain ID.
     * Used during Construct() to get the distributor for chain linking.
     * @param ChainId The chain to look up
     * @return The built distributor, or nullptr if not found
     */
    AFGBuildable* GetBuiltDistributor(int32 ChainId) const;

    /**
     * Copy user-configured settings from every source distributor to its cloned counterpart.
     * Covers Smart/Programmable Splitter sort rules (Issues #298, #299) and Priority Merger
     * input priorities. Vanilla 3-way splitters/mergers are skipped automatically since neither
     * cast matches. Called at the start of WireBuiltChildConnections() so filters are in place
     * before connections start flowing items.
     * @return Number of distributors whose configuration was successfully copied
     */
    int32 CopyDistributorConfigurations();

    /**
     * Get the distributor connector name for a chain.
     * Used during Construct() to find the correct output on the cloned distributor.
     * @param ChainId The chain to look up
     * @return The connector name (e.g., "Output1", "Output2"), or NAME_None if not found
     */
    FName GetDistributorConnectorName(int32 ChainId) const;

    /**
     * Set the distributor connector name for a chain.
     * Called when capturing source topology.
     * @param ChainId The chain ID
     * @param ConnectorName The connector name (e.g., "Output1", "Output2")
     */
    void SetDistributorConnectorName(int32 ChainId, FName ConnectorName);

    /**
     * Register a built pipe junction with its chain ID for later wiring.
     * Called from junction hologram's Construct() method.
     * @param ChainId The pipe chain this junction belongs to
     * @param BuiltJunction The built junction buildable
     */
    void RegisterBuiltJunction(int32 ChainId, AFGBuildable* BuiltJunction);

    /**
     * Register a built pipe with its chain ID and index for later wiring.
     * Called from pipe hologram's Construct() method.
     * @param ChainId The pipe chain this pipe belongs to
     * @param ChainIndex The index of this pipe within the chain
     * @param BuiltPipe The built pipe buildable
     * @param bIsInputChain Whether this is an input chain (true) or output chain (false)
     */
    void RegisterBuiltPipe(int32 ChainId, int32 ChainIndex, AFGBuildablePipeline* BuiltPipe, bool bIsInputChain);

    // ==================== Manifold Connections ====================



    /**
     * Create a pipe between two junction connectors for manifold connection.
     * @param FromConnector The connector on the source junction
     * @param ToConnector The connector on the clone junction
     * @return true if pipe was created successfully
     */
    bool CreateManifoldPipe(UFGPipeConnectionComponentBase* FromConnector, UFGPipeConnectionComponentBase* ToConnector);

    /**
     * Get the source factory building from the cached topology.
     * @return The source factory that was extended from, or nullptr if not set
     */
    AFGBuildableFactory* GetSourceFactory() const;

    /**
     * Wire a manifold pipe to its source and clone junctions after building.
     * Called from SFPipelineHologram::Construct() for manifold pipes.
     * @param BuiltPipe The just-built manifold pipe
     * @param SourceConnector The connector on the source junction
     * @param CloneChainId The chain ID to find the clone junction
     */
    void WireManifoldPipe(AFGBuildablePipeline* BuiltPipe, UFGPipeConnectionComponentBase* SourceConnector, int32 CloneChainId);


    // ==================== Utility Functions ====================

public:

    /** Provide a valid floor hit result to a hologram to prevent "Surface is too uneven" errors */
    void ProvideFloorHitResult(AFGHologram* Hologram, const FVector& Location);

    // ==================== Build Gun Hologram Swapping ====================

    /**
     * Swap the build gun's active hologram to our custom ASFFactoryHologram.
     * This gives us control over SetHologramLocationAndRotation for EXTEND positioning.
     * @param VanillaHologram The current vanilla factory hologram
     * @param bTrackAsExtendSwap When true (Extend), record SwappedHologram/bHasSwappedHologram so
     *        RestoreOriginalHologram works. Pass false to reuse the mechanism without putting the
     *        Extend service into "swapped" state.
     * @return The swapped custom hologram, or nullptr if swap failed
     */
    AFGHologram* SwapToSmartFactoryHologram(AFGHologram* VanillaHologram, bool bTrackAsExtendSwap = true);
    static UClass* GetExtendRootHologramClass(const UClass* BuildClass);

    /**
     * Restore the original hologram when EXTEND mode ends.
     * Called from ClearExtendState.
     */
    void RestoreOriginalHologram();

protected:
    /** Check if a building is a valid factory for extension (delegates to DetectionService) */
    bool IsValidExtendTarget(AFGBuildable* Building) const;

    /** Get the player's build gun */
    AFGBuildGun* GetPlayerBuildGun() const;

    /** Get the build gun's build state */
    UFGBuildGunStateBuild* GetBuildGunBuildState(AFGBuildGun* BuildGun) const;

private:
    TSharedPtr<FSFExtendWiringInvocation> NativeWiringInvocation;
    TSharedPtr<FSFExtendWiringInvocation> ExecutingNativeWiringInvocation;
    bool bNativeWiringCaptureActive = false;
    TMap<FObjectKey, TSharedPtr<FSFExtendNativeInputOperation>> NativeBuildInputs;
    TSharedPtr<FSFExtendNativeInputOperation> ExecutingNativeBuildInput;
    FSFConstructionOperationRecord* NativeInputRecordInCurrentStack = nullptr;
    FGuid GetExecutingNativeInputId(AFGHologram* Root) const;
    const TMap<FString, FObjectKey>* GetExecutingNativeInputSources() const;
    bool CanExecuteOwnedInputWiring(const FGuid& Id) const;
    bool ClaimOwnedInputWiring();
    bool ExecuteOwnedConveyorWiring();
    bool ApplyOwnedDistributorSettings();
    bool ValidateOwnedDistributorSettings(const TSharedPtr<FSFExtendNativeInputOperation>& Operation) const;
    bool ExecuteOwnedPowerWire(const FSFCloneHologram& Plan, UClass* WireClass,
        UFGCircuitConnectionComponent* From, UFGCircuitConnectionComponent* To);
    bool ValidateOwnedPowerWiring(const TSharedPtr<FSFExtendNativeInputOperation>& Operation) const;
    bool HasObservedOwnedNativePayment() const;
    void ContinueOwnedFactorySettings(const TSharedPtr<FSFExtendNativeInputOperation>& Operation,
        FSFConstructionOperationRecord& Record);
    void ObserveOwnedInputWiring();
    void FinishOwnedNativeInputDispatch(const TSharedPtr<FSFExtendNativeInputOperation>& Operation,
        FSFConstructionOperationRecord& Record);
    void ObserveOwnedNativeInput(const TSharedPtr<FSFExtendNativeInputOperation>& Operation,
        FSFConstructionOperationRecord& Record);
    void CaptureOwnedInputOutputs(const TSharedPtr<FSFExtendWiringInvocation>& Invocation);
    void ShutdownNativeBuildInputs();
    /** Owning subsystem */
    UPROPERTY()
    TWeakObjectPtr<USFSubsystem> Subsystem;

    /** Detection service for target validation and direction management */
    UPROPERTY()
    TObjectPtr<USFExtendDetectionService> DetectionService = nullptr;

    /** Topology service for walking and capturing connection chains */
    UPROPERTY()
    TObjectPtr<USFExtendTopologyService> TopologyService = nullptr;

    /** Hologram service for child hologram management and preview spawning */
    UPROPERTY()
    TObjectPtr<USFExtendHologramService> HologramService = nullptr;

    /** Wiring service for post-build connection wiring (interface only - implementation here for now) */
    UPROPERTY()
    TObjectPtr<USFExtendWiringService> WiringService = nullptr;

    /** Diagnostics service for EXTEND before/after world snapshots (pure diagnostics; no gameplay path) */
    UPROPERTY()
    TObjectPtr<USFExtendDiagnosticsService> DiagnosticsService = nullptr;

    /** Restore-replay service for Smart Restore Extend clone-topology replay (operates on this service's shared state) */
    UPROPERTY()
    TObjectPtr<USFExtendRestoreReplayService> RestoreReplayService = nullptr;

    /** Scaled Extend service (planning/preview/validate; operates on this service's shared state) */
    UPROPERTY()
    TObjectPtr<USFExtendScaledService> ScaledService = nullptr;

    /** Do we have a valid extend target this frame */
    UPROPERTY()
    bool bHasValidTarget = false;

    /** Building we're currently extending from */
    UPROPERTY()
    TWeakObjectPtr<AFGBuildable> CurrentExtendTarget;

    /** Our custom hologram that replaced the vanilla one (for cleanup) */
    UPROPERTY()
    TWeakObjectPtr<AFGHologram> SwappedHologram;

    /** Whether we've swapped the vanilla hologram for our custom one */
    UPROPERTY()
    bool bHasSwappedHologram = false;

    /** Child hologram previews for belt connections (these BUILD but may be invisible) */
    UPROPERTY()
    TArray<TObjectPtr<AFGHologram>> BeltPreviewHolograms;

    /** Intended world positions for child holograms (engine resets them to origin, we force them back) */
    TMap<AFGHologram*, FVector> ChildIntendedPositions;

    /** Intended world rotations for child holograms */
    TMap<AFGHologram*, FRotator> ChildIntendedRotations;

    /** The hologram we've initialized for EXTEND (to detect when build gun creates a new one) */
    UPROPERTY()
    TWeakObjectPtr<AFGHologram> CurrentExtendHologram;

    /** Counters for unique child hologram naming (NEVER reset - engine uses name TMap that persists) */
    int32 ExtendDistributorCounter = 0;
    int32 ExtendMergerCounter = 0;
    int32 ExtendInputBeltCounter = 0;
    int32 ExtendOutputBeltCounter = 0;
    int32 ExtendJunctionCounter = 0;
    int32 ExtendInputPipeCounter = 0;
    int32 ExtendOutputPipeCounter = 0;

    /** Counter for unique lift hologram naming */
    int32 ExtendInputLiftCounter = 0;
    int32 ExtendOutputLiftCounter = 0;

    /** Temporary storage for built chain elements - used by ConnectAllChainElements */
    /** Key: ChainId, Value: Map of ChainIndex to built conveyor (belt or lift) */
    TMap<int32, TMap<int32, AFGBuildableConveyorBase*>> BuiltChainElements;

    /** Track which chains are input vs output for connection direction */
    TMap<int32, bool> ChainIsInputMap;

    // ==================== Hologram Connection Wiring (prevents child pole spawning) ====================

    /** Per-chain tracking of pipe holograms in spawn order (ChainId â†’ array of pipe holograms) */
    TMap<int32, TArray<ASFPipelineHologram*>> PipeChainHologramMap;

    /** Junction hologram for each pipe chain (ChainId â†’ junction hologram) */
    TMap<int32, class ASFPipelineJunctionChildHologram*> PipeChainJunctionMap;

    /** Unified chain map for all conveyors (belts + lifts) indexed by position (ChainId â†’ ChainIndex â†’ Hologram) */
    TMap<int32, TMap<int32, AFGHologram*>> UnifiedConveyorChainMap;

    /** Distributor hologram for each belt chain (ChainId â†’ distributor hologram) */
    TMap<int32, AFGHologram*> BeltChainDistributorMap;

    /** Built conveyor buildables per chain, indexed by position (ChainId â†’ (Index â†’ Conveyor)) */
    TMap<int32, TMap<int32, AFGBuildableConveyorBase*>> BuiltConveyorsByChain;

    /** Built distributor buildables per chain (populated during Construct(), used by WireBuiltChildConnections) */
    TMap<int32, AFGBuildable*> BuiltDistributorsByChain;

    /** Built junction buildables per pipe chain (populated during Construct(), used by WireBuiltChildConnections) */
    TMap<int32, AFGBuildable*> BuiltJunctionsByChain;

    /** Built pipe buildables per chain, indexed by position (ChainId â†’ (Index â†’ Pipe)) */
    TMap<int32, TMap<int32, AFGBuildablePipeline*>> BuiltPipesByChain;

    /** Track chain direction for built chains (true = input chain, false = output chain) */
    TMap<int32, bool> BuiltChainIsInputMap;

    /** Track pipe chain direction separately (true = input chain, false = output chain) */
    TMap<int32, bool> BuiltPipeChainIsInputMap;

    /** Source (original) distributors per chain - for manifold connections (ChainId â†’ source distributor) */
    TMap<int32, AFGBuildable*> SourceDistributorsByChain;

    /** Source (original) junctions per pipe chain - for manifold connections (ChainId â†’ source junction) */
    TMap<int32, AFGBuildable*> SourceJunctionsByChain;

    /** Distributor connector name per chain (ChainId â†’ ConnectorName like "Output1", "Output2") */
    /** Used during Construct() to find the correct output on the cloned distributor */
    TMap<int32, FName> DistributorConnectorNameByChain;

    // WirePipeChainConnections / WireBeltChainConnections / FindPipe/FactoryConnectionByIndex
    // moved to USFExtendWiringService (slice E2a).

    /** Clear all connection wiring tracking maps (forwards to WiringService) */
    void ClearConnectionWiringMaps();

    /** Building we just built from - prevents immediate re-activation on same building after build */
    UPROPERTY()
    TWeakObjectPtr<AFGBuildable> LastBuiltFromBuilding;

    // A failed direction check should not rewalk the same manifold every frame.
    TWeakObjectPtr<AFGBuildable> BlockedExtendTarget;
    TWeakObjectPtr<AFGHologram> BlockedExtendHologram;
    double RetryBlockedExtendAt = 0.0;

    UPROPERTY()
    FSFExtendTopology LastExtendTopology;

    // [EXTEND-MP] Client-side cache of the last SERVER-walked topology (USFRCO reply), keyed by
    // building with a short TTL. bIsValid=false entries are negative results ("nothing to extend
    // here") cached to stop per-tick request spam while aiming.
    UPROPERTY()
    FSFExtendTopology CachedServerTopology;

    UPROPERTY()
    TWeakObjectPtr<AFGBuildable> CachedServerTopologyBuilding;

    double CachedServerTopologyTime = 0.0;

    /** [EXTEND-MP] Request throttle: last building asked for + when. */
    UPROPERTY()
    TWeakObjectPtr<AFGBuildable> PendingTopologyRequestBuilding;

    double LastTopologyRequestTime = 0.0;

    /** [EXTEND-MP] Pre-stage throttle for the commit RPC. */
    double LastCommitStageTime = 0.0;

    TSharedPtr<FSFCloneTopology> LastCloneTopology;

    /** [EXTEND-MP] Client cache of the server-derived clone topology (pushed after every commit
     *  reconstruction; full segment connections - see ReceiveServerCloneTopology). */
    TSharedPtr<FSFCloneTopology> ServerDerivedCloneTopology;

    // ==================== Scaled Extend State (Issue #265) ====================

    /** Whether the current scaled extend configuration is valid for placement */
    bool bScaledExtendValid = true;

    /** Authoritative material state for Extend child previews; set each RefreshExtension. */
    EHologramMaterialState ExtendChildMaterialState = EHologramMaterialState::HMS_OK;

    /** #497 set-once: last state swept across the child previews by RefreshExtension. The sweep now
     *  runs only when this changes â€” children are painted at spawn, so re-sweeping an unchanged state
     *  every frame only churned render proxies (the Extend GPU lag). */
    EHologramMaterialState LastSyncedExtendChildMaterialState = EHologramMaterialState::HMS_OK;
    bool bExtendChildMaterialStateSynced = false;

    /** #497 clone reuse: deep copy of the clone-1 topology BEFORE any scaled-clone merge, captured
     *  after the full rebuild's rotation pass. Every merge rebuilds StoredCloneTopology from a fresh
     *  copy of this base, so incremental (count-only) rebuilds can re-merge without re-deriving. */
    TSharedPtr<FSFCloneTopology> ScaledExtendBaseTopology;

    /** #497 (77Ã—1 = 3 fps profile): frame-memo for CanAffordExtendCost. Vanilla's per-frame
     *  ValidatePlacementAndCost (via our CheckCanAfford) and RefreshExtension each ran the FULL
     *  GetCost(includeChildren) child walk â€” the single walk per frame is kept (its #357 preview
     *  keep-alive side effect is load-bearing), the duplicates return this memo. */
    mutable uint64 LastAffordabilityFrame = MAX_uint64;
    mutable bool bLastAffordabilityResult = true;

    /** Reason why current configuration is invalid (empty if valid) */
    FString ScaledExtendInvalidReason;

    /**
     * All clone sets for Scaled Extend. FSFScaledExtendClone was relocated to
     * SFExtendScaledService.h (slice E1) so the scaled service + the post-build wiring path
     * share it; the scaled planning/preview/validate methods moved to USFExtendScaledService.
     */
    TArray<FSFScaledExtendClone> ScaledExtendClones;

    /** Clear all scaled extend clone data and holograms (forwards to ScaledService) */
    void ClearScaledExtendClones();

    /**
     * Issue #288: Validate cloned power pole capacity for pump wiring.
     * For each clone pole, sum the connections we're planning to make:
     *   1 (clone factory) + 1 (inter-pole wire back to source) + N (cloned pumps)
     * If the projected total exceeds the pole's tier cap, sets
     * ScaledExtendInvalidReason and returns false. Runs for both single-clone
     * and scaled Extend.
     */
    bool ValidatePowerCapacity();

    /** Flag indicating EXTEND was active and needs final cleanup when build gun leaves build mode */
    bool bNeedsFinalCleanup = false;

    /** Whether the user has committed to Extend by scaling beyond a single clone. FOLLOWS the
     *  scaled state (grid >1 on Chain or Rows), it is not a one-way latch: scaling back to a
     *  single clone returns the session to transient, where looking away deactivates Extend
     *  normally (allows middle-click sampling) and the Hold pin (H) is the explicit way to keep
     *  it. While committed, sticky extend keeps Extend alive when looking away until the build
     *  gun goes away. */
    bool bExtendCommitted = false;

    /** [#478] SynchronizeChainCounterToDirection writes the signed Chain counter through
     *  UpdateCounterState, which is indistinguishable from a user scale action at the scaled
     *  service's commit site â€” without this latch, activating Extend on the side whose sign
     *  differs from the pre-Extend counter silently commits (sticky), so look-away never
     *  releases the locked preview. Set just before the programmatic counter write; consumed
     *  by the next scaled rebuild instead of committing. */
    bool bSuppressCommitOnCounterSync = false;

    /** #342: true when the player deliberately pinned the current Extend with the vanilla Hold key (H).
     *  Independent of bExtendCommitted; either makes Extend sticky. Kept separate so toggling the manual
     *  pin can never un-stick a scale-committed (scaled) Extend. Default false â€” never auto-set on
     *  engagement, so free-form placement and look-away teardown stay unchanged. */
    bool bExtendManualHold = false;

    /** Counter snapshot taken when Extend activates.
     *  Restored when Extend deactivates so normal scaling isn't polluted with Extend's counters. */
    FSFCounterState PreExtendCounterSnapshot;
    bool bHasCounterSnapshot = false;

    // ==================== JSON-Based Wiring (Phase 5/6) ====================

    /** Stored clone topology for post-build wiring (Phase 5) */
    TSharedPtr<FSFCloneTopology> StoredCloneTopology;

    /** Map of clone_id -> spawned hologram for post-build wiring (cleared after build).
     *  UPROPERTY so the GC tracks these pointers and NULLs them on collection instead of leaving
     *  dangling raws (the holograms are preview actors the engine destroys). Without this, a stale
     *  entry passes a bare null check and is dereferenced (use-after-free). */
    UPROPERTY()
    TMap<FString, TObjectPtr<AFGHologram>> JsonSpawnedHolograms;

    /** Map of clone_id -> built actor (populated during Construct(), used for wiring).
     *  UPROPERTY for GC tracking â€” collected/demolished actors become null rather than dangling. */
    UPROPERTY()
    TMap<FString, TObjectPtr<AActor>> JsonBuiltActors;

    /** Cached preview locations for restored scaled factories; hologram pointers are often invalid by post-build wiring time. */
    TMap<FString, FVector> RestoredScaledFactoryPreviewLocations;

    bool bRestoredCloneTopologyActive = false;
    TWeakObjectPtr<AFGHologram> RestoredCloneParentHologram;
    TSharedPtr<FSFCloneTopology> RestoredCloneTopologyTemplate;
    TSharedPtr<FSFCloneTopology> RestoredCloneBaseTopology;
    FVector RestoredCloneLastParentLocation = FVector::ZeroVector;
    FRotator RestoredCloneLastParentRotation = FRotator::ZeroRotator;
    bool bRestoredScaledWiringDeferred = false;
    bool bRestoredScaledWiringRetryScheduled = false;
    int32 RestoredScaledWiringRetryAttempts = 0;

    // Restore-replay helpers (BuildRestoredCloneTopologyForCurrentState, ClearRestoredCloneTopologyPreview,
    // SpawnRestoredScaledFactoryHolograms, SpawnRestoredCloneTopology) moved to USFExtendRestoreReplayService (T1 split).

    // ==================== Power Extend Tracking (Issue #229) ====================

    /** Source power pole data for post-build wiring, keyed by clone_id (e.g., "power_pole_0") */
    struct FSFSourcePoleWiringData
    {
        TWeakObjectPtr<class AFGBuildablePowerPole> SourcePole;
        bool bSourceHasFreeConnections = false;
        int32 SourceFreeConnections = 0;
        int32 MaxConnections = 4;
    };
    TMap<FString, FSFSourcePoleWiringData> PowerPoleWiringData;

public:
    /** Register a built actor with its clone_id (called from hologram Construct()) */
    void RegisterJsonBuiltActor(const FString& CloneId, AActor* BuiltActor);

    /** Get a built actor by its clone_id (for pre-tick wiring in ConfigureComponents) */
    AFGBuildable* GetBuiltActorByCloneId(const FString& CloneId) const;

    /** Get a source buildable by its actor name (for lane segments connecting to existing buildables) */
    AFGBuildable* GetSourceBuildableByName(const FString& ActorName) const;

public:
    // ==================== Diagnostic Capture (delegates to DiagnosticsService) ====================

    /** Capture the "before" snapshot when preview phase starts */
    void CapturePreviewSnapshot();

    /** Capture the "after" snapshot and log diff when all builds complete */
    void CapturePostBuildSnapshotAndLogDiff();

    /** Whether a preview snapshot has been captured (guards re-capture in CreateBeltPreviews) */
    bool HasPreviewSnapshot() const;
};
