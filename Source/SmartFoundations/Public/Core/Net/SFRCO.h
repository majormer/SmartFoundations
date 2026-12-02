// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#pragma once

#include "CoreMinimal.h"
#include "FGRemoteCallObject.h"
#include "FGConstructionMessageInterface.h"
#include "Features/Spacing/SFSpacingTypes.h"
#include "Features/Scaling/SFScalingSpec.h"
#include "Features/Extend/SFExtendTypes.h"      // FSFExtendTopology ([EXTEND-MP] topology RCO)
#include "Features/Extend/SFExtendCommitSpec.h" // FSFExtendCommitSpec ([EXTEND-MP] commit staging)
#include "Features/Walk/SFWalkCommitSpec.h"      // FSFWalkCommitSpec (Smart Walking #356 Slice 3 commit staging)
#include "Features/ObserverPreview/SFObserverPreviewSnapshot.h"
#include "Features/Upgrade/SFUpgradeExecutionService.h"
#include "Features/Upgrade/SFUpgradeTraversalService.h" // [UPGRADE-MP] FSFTraversalConfig/Result
#include "SFRCO.generated.h"

class APawn;

/**
 * Smart! Remote Call Object
 * 
 * Handles client→server RPC calls for scaling, spacing, and arrow visibility.
 * Registered via SML's Remote Call Object Registry during module startup.
 * 
 */
UCLASS(Within = FGPlayerController)
class SMARTFOUNDATIONS_API USFRCO : public UFGRemoteCallObject
{
	GENERATED_BODY()

public:
	UFUNCTION(Server, Reliable)
	void Server_SetSmartSessionEnabled(bool bEnabled);
    /** Atomic plan/native payload envelope; the authority re-derives and validates the topology. */
    UFUNCTION(Server, Reliable, WithValidation)
    void Server_ConstructExtendNative(FNetConstructionID Id, FConstructHologramMessage Data, FSFExtendCommitSpec Intent);
    UFUNCTION(Client, Reliable)
    void Client_RejectExtendNative(FNetConstructionID Id, FGuid RequestId);

    UFUNCTION(Server, Unreliable)
    void Server_SubmitObserverPreview(const FSFObserverPreviewSnapshot& Snapshot);
    UFUNCTION(Client, Reliable)
    void Client_ReceiveObserverPreview(int32 BuilderPreviewId, APawn* BuilderPawn, const FSFObserverPreviewSnapshot& Snapshot);

	//~ Begin UFGRemoteCallObject Interface
	virtual bool ShouldRegisterRemoteCallObject(const class AFGGameMode* GameMode) const override;
	//~ End UFGRemoteCallObject Interface

	// ========================================
	// Scaling RPCs
	// ========================================

	/**
	 * Client requests to apply scaling offset to their active hologram
	 * 
	 * @param HologramActor - The hologram being scaled (authority check target)
	 * @param Axis - Which axis to scale (X=0, Y=1, Z=2)
	 * @param Delta - Increment direction (+1 or -1)
	 * @param NewCounter - Client's proposed counter value (server validates)
	 */
	UFUNCTION(Server, Reliable, WithValidation)
	void Server_ApplyScaling(
		AFGHologram* HologramActor,
		uint8 Axis,
		int32 Delta,
		int32 NewCounter
	);

	/**
	 * Client requests to reset all scaling offsets to zero
	 * 
	 * @param HologramActor - The hologram to reset
	 */
	UFUNCTION(Server, Reliable, WithValidation)
	void Server_ResetScaling(AFGHologram* HologramActor);

	// ========================================
	// Spacing RPCs
	// ========================================

	/**
	 * Client requests to change spacing mode (None→X→XY→XYZ→None)
	 * 
	 * @param NewMode - Desired spacing mode
	 */
	UFUNCTION(Server, Reliable, WithValidation)
	void Server_SetSpacingMode(ESFSpacingMode NewMode);

	// ========================================
	// Arrow Visibility RPCs
	// ========================================

	/**
	 * Client requests to toggle arrow visibility
	 * 
	 * @param bVisible - New visibility state
	 */
	UFUNCTION(Server, Reliable, WithValidation)
	void Server_ToggleArrows(bool bVisible);

	// ========================================
	// MP spec-based scaling construction
	// ========================================

	/**
	 * Client stages the compact grid spec on the server right before firing the build gun.
	 * The server keys it by this RCO's owning player controller; the AFGBuildableHologram::Construct
	 * hook consumes it (matched by instigator + build class) and expands the grid server-side.
	 * Sent on EVERY client fire - with an INVALID spec when there is no grid - so a stale spec from
	 * a failed construct can never leak into a later fire (overwrite semantics).
	 */
	UFUNCTION(Server, Reliable, WithValidation)
	void Server_StageScalingSpec(FSFScalingSpec Spec);

	// ========================================
	// [#368] Vanilla clipboard recipe sync
	// ========================================

	/**
	 * Client syncs the SERVER's build-gun clipboard recipe to its chosen recipe. Vanilla's
	 * PasteSettings re-applies the player's sampled clipboard to the built manufacturer after Smart's
	 * spec-construction SetRecipe (last-writer-wins), so without this a stale sampled clipboard
	 * overrides a U/Panel recipe pick on the authoritative build. Per-player: the server resolves the
	 * pawn from THIS RCO's owning controller only (never a cached/current player), so one client's
	 * pick cannot bleed onto another's build. Recipe==null clears (recipe-less placement / holster).
	 */
	UFUNCTION(Server, Reliable, WithValidation)
	void Server_SetClipboardRecipe(TSubclassOf<class UFGRecipe> Recipe);

	// ========================================
	// Extend MP: server-side topology walk
	// ========================================

	/**
	 * [EXTEND-MP] Client asks the server to walk the Extend connection topology for a target
	 * building. A network client cannot walk locally: mConnectedComponent is UPROPERTY(SaveGame)
	 * (server-only), so GetConnection() is null on clients by design. The server has the
	 * authoritative graph; it walks and replies with Client_ReceiveExtendTopology. The topology
	 * references replicated actors + their default-subobject components, so the client resolves
	 * every reference against its local proxies.
	 */
	UFUNCTION(Server, Reliable, WithValidation)
	void Server_RequestExtendTopology(class AFGBuildable* SourceBuilding);

	/** [EXTEND-MP] Server's reply: the walked topology (bIsValid=false = nothing to extend,
	 *  which the client caches briefly as a negative result to avoid request spam). */
	UFUNCTION(Client, Reliable)
	void Client_ReceiveExtendTopology(FSFExtendTopology Topology);

	/**
	 * [EXTEND-MP] Client stages the Extend commit (fresh clone topology + preview cost) right
	 * before firing the build gun; the Construct hook consumes it (matched by instigator + build
	 * class) and reconstructs the clone children server-side. Overwrite semantics like the
	 * scaling spec (an invalid commit is an explicit clear).
	 */
	UFUNCTION(Server, Reliable, WithValidation)
	void Server_StageExtendCommit(FSFExtendCommitSpec Spec);

	// ========================================
	// Smart Walking MP (#356 Slice 3): spec-based walk commit
	// ========================================

	/**
	 * Client stages the Smart Walking commit (origin frame + per-segment authored deltas + conveyance
	 * config + preview cost) right before firing the build gun. The Construct hook consumes it (matched
	 * by instigator + seed build class) and reconstructs the walk poles + belts server-side from the
	 * deltas - PARAMETERS ONLY, like the Extend commit. Overwrite semantics (an invalid commit is an
	 * explicit clear), so a stale commit from an abandoned walk can never leak into a later fire.
	 */
	UFUNCTION(Server, Reliable, WithValidation)
	void Server_StageWalkCommit(FSFWalkCommitSpec Spec);

	// ========================================
	// Upgrade Audit RPCs
	// ========================================

	void RequestUpgradeAudit(FSFUpgradeAuditParams Params);
	void CancelUpgradeAuditRequest();
	void SendUpgradeAuditResult(FGuid RequestId, const FSFUpgradeAuditResult& Result);

	UFUNCTION(Server, Reliable, WithValidation)
	void Server_StartUpgradeAudit(FSFUpgradeAuditParams Params);

	UFUNCTION(Server, Reliable)
	void Server_CancelUpgradeAudit(FGuid RequestId);

	// Header carries counts and bucket layout only. The client pulls one bounded page at a time.
	UFUNCTION(Client, Reliable)
	void Client_BeginUpgradeAuditResult(FGuid RequestId, FSFUpgradeAuditResult Header, int32 TotalEntries);
	UFUNCTION(Server, Reliable)
	void Server_RequestUpgradeAuditPage(FGuid RequestId, int32 Offset);
	UFUNCTION(Client, Reliable)
	void Client_ReceiveUpgradeAuditPage(FGuid RequestId, int32 Offset, const TArray<FSFUpgradeAuditEntry>& Entries);

	// ========================================
	// Upgrade Execution + Traversal RPCs ([UPGRADE-MP])
	// ========================================

	/**
	 * Client requests a Smart Upgrade batch execution. The whole pipeline (target gathering,
	 * hologram replacement, connection capture/repair, chain stabilization, cost) is world
	 * mutation and MUST run with authority - running it client-side spawns client-only actors
	 * and desyncs (the #334 hazard class). PlayerController is overridden server-side from the
	 * RCO owner; the client-supplied field is never trusted.
	 */
	UFUNCTION(Server, Reliable, WithValidation)
	void Server_StartUpgrade(FSFUpgradeExecutionParams Params);
	/** Synchronization only; never retains selection, pays or constructs. */
	UFUNCTION(Server, Reliable, WithValidation)
	void Server_RequestUpgradeWorldContext(FGuid Challenge);
	UFUNCTION(Client, Reliable)
	void Client_ReceiveUpgradeWorldContext(FGuid Challenge, FGuid AuthorityWorldGeneration);
    /** Shared construction context synchronization; never queues an action. */
    UFUNCTION(Server, Reliable, WithValidation)
    void Server_RequestConstructionWorldContext(FGuid Challenge);
    UFUNCTION(Client, Reliable)
    void Client_ReceiveConstructionWorldContext(FGuid Challenge, FGuid AuthorityWorldGeneration);
	UFUNCTION(Server, Reliable, WithValidation)
	void Server_CancelUpgrade(FGuid RequestId, int64 RequestSequence, FGuid AuthorityWorldGeneration);

	/** Server sends the execution result back; injected into the client's local execution
	 *  service so panel delegates fire as in SP. */
	UFUNCTION(Client, Reliable)
	void Client_ReceiveUpgradeResult(FSFUpgradeExecutionResult Result);

	/**
	 * Client requests a network traversal walk. Traversal follows factory/pipe/circuit
	 * connection components whose connection values are server-only (the same null-GetConnection
	 * client limitation as the Extend topology walk), so the walk must run on the server.
	 */
	UFUNCTION(Server, Reliable, WithValidation)
	void Server_StartUpgradeTraversal(AFGBuildable* AnchorBuildable, FSFTraversalConfig Config);

	/** Server sends the traversal result back; injected via
	 *  USFUpgradeTraversalService::InjectTraversalResult (tier counts recomputed client-side). */
	UFUNCTION(Client, Reliable)
	void Client_ReceiveTraversalResult(FSFTraversalResult Result);

	/**
	 * [EXTEND-MP] Server pushes the AUTHORITATIVELY derived clone topology to the building client
	 * after every Extend commit reconstruction. The client's own capture poisons every segment
	 * connection (GetConnection() is null on clients), so a preset saved on a client via
	 * Import-from-Last-Extend carried empty wiring targets and restored builds came out with
	 * unconnected belt segments (live finding 2026-06-10). The client caches this copy and
	 * GetLastCloneTopology prefers it.
	 */
	UFUNCTION(Client, Reliable)
	void Client_ReceiveServerCloneTopology(FSFCloneTopology Topology);

	//~ Begin UObject Interface
	virtual void GetLifetimeReplicatedProps(TArray<class FLifetimeProperty>& OutLifetimeProps) const override;
	//~ End UObject Interface

	// SML requires a Remote Call Object to have at least one replicated UPROPERTY (registered in
	// GetLifetimeReplicatedProps) - otherwise the RCO does not replicate and its client->server RPCs
	// silently do nothing. (See the official SML multiplayer docs.) This dummy satisfies that requirement;
	// nothing reads it. Without it, the scaling/spacing/arrow/upgrade RPCs above never actually run.
	UPROPERTY(Replicated)
	bool bDummyReplicated = true;

protected:
	// ========================================
	// Validation & Security
	// ========================================

	/**
	 * Validate scaling parameters and caller authority
	 * Returns true if request is valid, false otherwise
	 */
	bool ValidateScalingRequest(
		AFGHologram* HologramActor,
		uint8 Axis,
		int32 Delta,
		int32 NewCounter
	) const;

	/**
	 * Clamp counter to safe range [-100, 100]
	 * Prevents overflow and abuse
	 */
	int32 ClampCounter(int32 Counter) const;

	/**
	 * Check if caller has authority to modify the hologram
	 * (Placeholder for future ownership/permission checks)
	 */
	bool HasHologramAuthority(AFGHologram* HologramActor) const;

	/**
	 * Check rate limiting for spam prevention
	 * (Placeholder for throttling logic - Task #22)
	 */
	bool CheckRateLimit() const;

private:
	void ArmIncomingAuditTimeout();
	void FinishIncomingAudit(bool bSuccess);
	void ResetOutgoingAudit();

	FGuid IncomingAuditId;
	FSFUpgradeAuditResult IncomingAuditResult;
	int32 IncomingAuditTotal = INDEX_NONE;
	int32 IncomingAuditOffset = 0;
	FTimerHandle IncomingAuditTimeout;

	FGuid OutgoingAuditId;
	TArray<FSFUpgradeAuditEntry> OutgoingAuditEntries;
	int32 OutgoingAuditOffset = 0;
	FTimerHandle OutgoingAuditTimeout;

	// Future: Rate limiting state per client
	// TMap<AFGPlayerController*, float> LastRequestTime;
};
