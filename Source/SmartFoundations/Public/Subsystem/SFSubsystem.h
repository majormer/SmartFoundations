// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/UniquePtr.h"
#include "InputActionValue.h"
#include "Math/IntVector.h"

#include "Core/Construction/SFStagedBuildCommits.h"
#include "Features/Spacing/SFSpacingTypes.h"
#include "Features/Scaling/SFScalingTypes.h"
#include "Features/Arrows/FSFArrowTypes.h"
#include "HUD/SFHUDTypes.h"
#include "Features/Scaling/SFScalingSpec.h"
#include "Features/Extend/SFExtendCommitSpec.h"   // [EXTEND-MP] staged Extend commit
#include "Features/Walk/SFWalkCommitSpec.h"        // Smart Walking (#356 Slice 3) staged walk commit
#include "Config/Smart_ConfigStruct.h"
#include "Services/SFGridStateService.h"           // [#217] FSFScrollIncrements (by-value member)

// Service includes - needed for FSFBuildingMetadata and FSplinePointData struct members
#include "Services/SFRecipeManagementService.h"
#include "Features/Extend/SFExtendService.h"

// TUniquePtr member includes - complete type required for destructor generation
#include "Subsystem/SFInputHandler.h"
#include "Input/SFLatchedTransform.h"              // [#482] tap-to-toggle transform mode policy
#include "Subsystem/SFPositionCalculator.h"
#include "Subsystem/SFValidationService.h"
#include "Subsystem/SFHologramHelperService.h"
#include "Features/Arrows/SFArrowModule_StaticMesh.h"
#include "Features/PipeAutoConnect/SFPipeAutoConnectManager.h"
#include "Features/PowerAutoConnect/SFPowerAutoConnectManager.h"

// Forward declaration for chain actor system
class AFGBuildableSubsystem;
class AFGBlueprintProxy;

// Forward declarations - replaces heavy includes (PIMPL-style)
class AFGPlayerController;
class AFGBuildableConveyorBelt;
class AFGHologram;
class AFGSplineHologram;
class AFGBuildable;
class AFGBuildableFactory;
class AFGBuildablePowerPole;
class AFGBuildablePipeline;
class AFGBuildableManufacturer;
class UFGRecipe;
class UFGItemDescriptor;
class UInputAction;
class UTexture2D;
class UCanvas;
class AHUD;
class UUserWidget;

// Smart! service forward declarations (TUniquePtr members are included above)
// Note: FSFPipeAutoConnectManager and FSFPowerAutoConnectManager are now included

// Smart! UObject service forward declarations
class USFAutoConnectService;
class USFAutoConnectOrchestrator;
class USFExtendService;
class USFRadarPulseService;
class USFRecipeManagementService;
class USFHudService;
class USFHintBarService;
class USFUpgradeAuditService;
class USFUpgradeExecutionService;
class USFGridStateService;
class USFGridSpawnerService;
class USFGridTransformService;
class USFChainActorService;
class USFConstructionOperationCoordinator;
class USFRestoreService;
class USFWalkService;
class USFWalkPanelWidget;
struct FSFRestoreAutoConnectState;

// Smart! hologram forward declarations
class ASFBuildableHologram;
class ASFFactoryHologram;
class ASFWireHologram;
class ASFLogisticsHologram;
class ASFFoundationHologram;
class USmartSettingsFormWidget;
struct FSFInterfaceCapabilities;

// Adapter interface forward declaration
class ISFHologramAdapter;

#ifndef SMART_ARROWS_ENABLED
#define SMART_ARROWS_ENABLED 1  // Arrow visualization enabled (Task 17)
#endif

/** Maximum grid size limit to prevent UObject exhaustion */
#ifndef SMART_MAX_GRID_SIZE
#define SMART_MAX_GRID_SIZE INT_MAX
#endif

#include "SFSubsystem.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnSFHologramLifecycleEvent, class AFGHologram*, Hologram);

/**
 * Smart! World Subsystem - Modern SML 3.11.x approach
 * Handles hologram scaling, input management, and Smart! features
 */
UCLASS(BlueprintType, Blueprintable)
class SMARTFOUNDATIONS_API USFSubsystem : public UWorldSubsystem, public FTickableGameObject
{
    friend class FSFExtendAuthorityScope;
    friend class FSFExtendAuthorityIsolationTest;
    friend class FSFWalkInputCleanupTest;
    friend class FSFWalkPanelRefreshTest;
    friend class FSFWalkDetachedPreviewTest;
    friend class FSFHudDaisyChainTest;
    friend class FSFScalingSpacingControlsTest;
    friend class FSFPipeControlUnlocksTest;
	GENERATED_BODY()
    friend class FSFPanelToggleCloseTest;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FSFSupportPipeTierTest;
    // An isolated Editor world has no SML settings store. Exercise both live input policies.
    TOptional<bool> PlayerRelativeControlsForTest;
    // The Editor SDK has no recipe manager. Exercise both sides of the player unlock queries.
    TOptional<int32> HighestPipeTierForTest;
    TOptional<bool> CleanPipesUnlockedForTest;
#endif

public:
    /** Ensure GridSpawnerService exists (lazy init) */
    /** Get grid spawner service (creates on first access) - implemented in .cpp */
    USFGridSpawnerService* GetGridSpawnerService();
	USFSubsystem();

	/** Destructor - defaulted inline since header includes complete TUniquePtr types */
	virtual ~USFSubsystem() = default;

	/** UWorldSubsystem interface */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	
	/** FTickableGameObject interface - for progressive batch processing (Phase 4) */
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableInEditor() const override { return false; }
	virtual bool IsTickableWhenPaused() const override { return false; }
	virtual bool IsTickable() const override { return true; }
	virtual ETickableTickType GetTickableTickType() const override { return ETickableTickType::Always; }
	virtual UWorld* GetTickableGameObjectWorld() const override { return GetWorld(); }

    /** Arrow update tick (called via timer) */
    UFUNCTION()
    void TickArrows();

    /** React when a spawned child hologram is destroyed */
    UFUNCTION()
    void OnChildHologramDestroyed(AActor* DestroyedActor);

    /** React when the parent hologram is destroyed (e.g., when building is placed) */
    UFUNCTION()
    void OnParentHologramDestroyed(AActor* DestroyedActor);

	/** Get the Smart! subsystem instance */
	UFUNCTION(BlueprintCallable, Category = "Smart!")
	static USFSubsystem* Get(const UObject* WorldContext);

	/** Hologram lifecycle delegates for external integration (SmartCamera uses these) */
	UPROPERTY(BlueprintAssignable, Category = "Smart!|Holograms")
	FOnSFHologramLifecycleEvent OnHologramCreated;

	UPROPERTY(BlueprintAssignable, Category = "Smart!|Holograms")
	FOnSFHologramLifecycleEvent OnHologramDestroyed;

	/** Input system management */
	UFUNCTION(BlueprintCallable, Category = "Smart! Input")
	void SetupPlayerInput(AFGPlayerController* PlayerController);

	/** Check and setup input periodically */
	UFUNCTION()
	void CheckForPlayerController();

	/** Rebind shortly after SetupPlayerInput to catch post-initialization state */
	UFUNCTION()
	void RebindAfterDelay();

    // ========================================
    // Facade Accessors for Grid Spawner Service (Phase 2)
    // ========================================
public:
    const FIntVector& GetGridCounters() const { return GridCounters; }
    FIntVector& AccessGridCountersRef() { return GridCounters; }
    const FVector& GetCachedBuildingSize() const { return CachedBuildingSize; }
    const FVector& GetLastLoggedItemSize() const { return LastLoggedItemSize; }
    void SetLastLoggedItemSize(const FVector& In) { LastLoggedItemSize = In; }
    FSFValidationService* GetValidationService() const { return ValidationService.Get(); }
    FSFPositionCalculator* GetPositionCalculator() const { return PositionCalculator.Get(); }
    AFGPlayerController* GetLastController() const { return LastController.Get(); }
    bool IsArrowsRuntimeVisible() const { return bArrowsRuntimeVisible; }
    FSFArrowModule_StaticMesh* GetArrowModule() const { return ArrowModule.Get(); }
    TSharedPtr<class ISFHologramAdapter> GetCurrentAdapter() const { return CurrentAdapter; }
    ELastAxisInput GetLastAxisInput() const { return LastAxisInput; }
    bool IsSuppressChildUpdates() const { return bSuppressChildUpdates; }
    float& AccessBaselineHeightZRef() { return BaselineHeightZ; }
    const FVector& GetCachedAnchorOffset() const { return CachedAnchorOffset; }

    /** [#168] Smart! Blueprints: measured per-blueprint content-convention delta between the
     *  PARENT hologram (root re-seated by the interactive build-gun flow) and a freshly staged
     *  CLONE (natural LoadBlueprintToOtherWorld convention). Applied in child positioning
     *  (rotated into the parent frame) so clone contents tile exactly like the parent's.
     *  Measured at first child staging; zeroed on hologram registration. */
    const FVector& GetBlueprintChildContentDelta() const { return BlueprintChildContentDelta; }
    void SetBlueprintChildContentDelta(const FVector& InDelta) { BlueprintChildContentDelta = InDelta; }

    /** [#168-MP] Transient player-facing notice rendered by the Smart HUD (e.g. a refused
     *  multiplayer fire: grid over the per-placement caps). GEngine on-screen debug messages do
     *  NOT render in Shipping builds - every MP guard that relied on them was silently invisible
     *  (live 2026-07-07: six refused fires read as "the build stopped triggering"). The HUD is
     *  the surface players actually see while aiming; the refused grid stays live, so the notice
     *  shows exactly when it's actionable. */
    void ShowSmartNotice(const FString& Text, float Seconds = 8.0f)
    {
        SmartNoticeText = Text;
        SmartNoticeExpiry = GetWorld() ? GetWorld()->GetTimeSeconds() + Seconds : 0.0;
        UpdateCounterDisplay();
    }
    FString GetActiveSmartNotice() const
    {
        return (GetWorld() && GetWorld()->GetTimeSeconds() < SmartNoticeExpiry) ? SmartNoticeText : FString();
    }

	// ========================================
	// RPC Handler Methods (Called by SFRCO)
	// ========================================

	/**
	 * Apply scaling offset from server RPC
	 * Called by SFRCO after server validates the request
	 */
	void ApplyScalingFromRPC(AFGHologram* HologramActor, uint8 Axis, int32 Delta, int32 NewCounter);

	/**
	 * Reset all scaling offsets from server RPC
	 * Called by SFRCO after server validates the request
	 */
	void ResetScalingFromRPC(AFGHologram* HologramActor);

	/**
	 * Set spacing mode from server RPC
	 * Called by SFRCO after server validates the request
	 */
	void SetSpacingModeFromRPC(ESFSpacingMode NewMode);

    /** Set arrow visibility from server RPC
     * Called by SFRCO after server validates the request
     */
    void SetArrowVisibilityFromRPC(bool bVisible);

	/** Poll for active holograms and auto-register them */
	UFUNCTION()
	void PollForActiveHologram();

	// ========================================
	// Enhanced Input Action Handlers (Axis1D-based)
	// ========================================
	
	/** Grid Scaling - Axis1D handlers (replace ±X/Y/Z button pairs) */
	UFUNCTION()
	void OnScaleXChanged(const FInputActionValue& Value);

	UFUNCTION()
	void OnScaleYChanged(const FInputActionValue& Value);

	UFUNCTION()
	void OnScaleZChanged(const FInputActionValue& Value);

	/** Mouse Wheel - Unified context-aware handler
	 * Routes mouse wheel input to the active Smart! feature:
	 * - Spacing mode → Adjusts spacing counter
	 * - Steps mode → Adjusts steps counter
	 * - Stagger mode → Adjusts stagger counter
	 * - Default (no mode) → Continuous scaling
	 * Replaces chord-based mouse wheel bindings with code-based routing */
	UFUNCTION()
	void OnMouseWheelChanged(const FInputActionValue& Value);

	/** Grid Scaling - Modifier tracking for Z-axis wheel detection */
	UFUNCTION()
	void OnModifierScaleXPressed(const FInputActionValue& Value);
	
	UFUNCTION()
	void OnModifierScaleXReleased(const FInputActionValue& Value);

	UFUNCTION()
	void OnModifierScaleYPressed(const FInputActionValue& Value);
	
	UFUNCTION()
	void OnModifierScaleYReleased(const FInputActionValue& Value);

	/** Spacing - Mode tracking + Axis adjustment */
	UFUNCTION()
	void OnSpacingModeChanged(const FInputActionValue& Value);

	UFUNCTION()
	void OnSpacingCycleAxis();

	/** Steps - Mode tracking + Axis adjustment */
	UFUNCTION()
	void OnStepsModeChanged(const FInputActionValue& Value);

	/** Generic Cycle Axis - Context-aware mode swapper for all modal features
	 * Works with whichever mode is currently active:
	 * - Spacing mode (Semicolon) → Cycles spacing axis
	 * - Steps mode (I) → Cycles steps axis
	 * - Stagger mode (Y) → Cycles stagger axis (lateral grid offset)
	 * Bound to Num0 without chord - detects active mode automatically */
	UFUNCTION()
	void OnCycleAxis();

	/** Stagger - Mode tracking + Axis adjustment */
	UFUNCTION()
	void OnStaggerModeChanged(const FInputActionValue& Value);

	/** Rotation - Mode tracking + Axis adjustment (Radial/Arc placement) */
	UFUNCTION()
	void OnRotationModeChanged(const FInputActionValue& Value);

	/** UNIFIED VALUE ADJUSTMENT - Context-aware handler for all modal features
	 * Routes increase/decrease input to the currently active mode:
	 * - Spacing mode → Adjusts spacing counter
	 * - Steps mode → Adjusts steps counter
	 * - Stagger mode → Adjusts stagger counter
	 * - Default (no mode) → Adjusts ScaleX counter
	 * Replaces: OnSpacingAdjustChanged, OnStepsAdjustChanged, OnStaggerAdjustChanged */
	UFUNCTION()
	void OnValueIncreased(const FInputActionValue& Value);

	UFUNCTION()
	void OnValueDecreased(const FInputActionValue& Value);

	/** Toggle Arrows + Debug Spline Analyzer (Num1) */
    UFUNCTION()
    void OnToggleArrows();
    
	/** Settings Form Interface (Phase 0 Validation) */
	UFUNCTION()
	void OnToggleSettingsForm();

	/** Smart Upgrade Panel - opens when holding upgrade-capable hologram (belt/lift/pipe/pump/power pole/wall outlet) */
	UFUNCTION()
	void OnToggleUpgradePanel();

    /** Local interface tasks: 0 Scaling, 1 Walking, 2 Upgrade, 3 Restore, 4 Extend. */
    bool CanNavigateInterfaceTask(int32 Task, FText* Reason = nullptr) const;
    FText GetInterfaceNavigationBlockReason() const;
    FSFInterfaceCapabilities GetInterfaceCapabilities() const;
    bool IsWalkingOnlyContext() const;
    void NavigateInterfaceTask(int32 Task);
    void OpenSettingsPanel();
    void CloseInactiveInterfaceTasks(UUserWidget* Closing);

	/** Clear the upgrade panel widget reference (called by widget on close) */
	void ClearUpgradePanelWidget() { UpgradePanelWidget.Reset(); }

	/** Close button handler for fallback mode (when Blueprint isn't using USmartUpgradePanel) */
	UFUNCTION()
	void OnUpgradePanelCloseClicked();

	/** Check if current context supports Smart Upgrade (holding upgrade-capable hologram) */
	UFUNCTION(BlueprintCallable, Category = "Smart! Upgrade")
	bool IsUpgradeCapableContext() const;

	/** Find nearby buildings within specified radius (used by Auto-Connect Service) */
	TArray<AFGBuildable*> FindNearbyBuildings(FVector Center, float Radius);

	/** Hologram management */
	UFUNCTION(BlueprintCallable, Category = "Smart! Holograms")
	void RegisterActiveHologram(AFGHologram* Hologram);

	UFUNCTION(BlueprintCallable, Category = "Smart! Holograms")
	void UnregisterActiveHologram(AFGHologram* Hologram);

	AFGHologram* GetActiveHologram() const { return ActiveHologram.Get(); }
	
	AFGPlayerController* GetLastPlayerController() const { return LastController.Get(); }

	/** Build gun state tracking for diagnostics */
	UFUNCTION(BlueprintCallable, Category = "Smart! Debug")
	void OnBuildGunEquipped();

	UFUNCTION(BlueprintCallable, Category = "Smart! Debug")
	void OnBuildGunUnequipped();

	/** Track build gun state changes and log active input contexts */
	UFUNCTION(BlueprintCallable, Category = "Smart! Debug")
	void OnBuildGunStateChanged(const FString& NewStateName, const FString& OldStateName);

	/** Log all currently active input mapping contexts */
	UFUNCTION(BlueprintCallable, Category = "Smart! Debug")
	void LogActiveInputContexts(const FString& CallerContext);

	// ========================================
	// Build HUD Counter Display
	// ========================================

	  /** Build formatted counter display strings for HUD overlay
	 * Returns pair of strings: FirstLine (grid dimensions, offsets), SecondLine (mode indicators, warnings)
	 * Example: FirstLine = "4x3x2 P:1.5/2.0/0m", SecondLine = "Spacing:X+Y"
	 */
	TPair<FString, FString> BuildCounterDisplayLines() const;

	/** Get clean display name for recipe (removes Recipe_ prefix and _C suffix) */
	FString GetRecipeDisplayName(TSubclassOf<UFGRecipe> Recipe) const;

	  /** Get the primary product's icon texture for a recipe */
  UTexture2D* GetRecipePrimaryProductIcon(TSubclassOf<UFGRecipe> Recipe) const;

	/** Get recipe display name with first ingredient shown */
	FString GetRecipeWithIngredient(TSubclassOf<UFGRecipe> Recipe) const;

	  /** Get recipe display name with inputs and outputs as indented lines */
  FString GetRecipeWithInputsOutputs(TSubclassOf<UFGRecipe> Recipe) const;

  /** Get current recipe index and total for HUD display (proxy to recipe service) */
  void GetRecipeDisplayInfo(int32& OutCurrentIndex, int32& OutTotalRecipes) const;

  /** Get the active recipe class for HUD (proxy to recipe service) */
  TSubclassOf<UFGRecipe> GetActiveRecipe() const;

	/** Update HUD widget text (will be implemented with widget in 34.2+)
	 * For now, just builds and logs the strings
	 */
	  void UpdateCounterDisplay();

	/** Update widget visibility and text based on content */
	void UpdateWidgetDisplay(const FString& FirstLine, const FString& SecondLine);

	/** Draw counter text directly to HUD canvas */
	  void DrawCounterToHUD(AHUD* HUD, UCanvas* Canvas);

  // Lightweight modal-state accessors for HUD service (implemented in .cpp due to forward declarations)
  bool IsSpacingModeActive() const;
  /** Transform that owns the Scaling controls when keys overlap or a transform is latched. */
  ESFLatchedTransformMode GetEffectiveScalingAdjustment() const;
  bool IsStepsModeActive() const;
  bool IsStaggerModeActive() const;
  bool IsRotationModeActive() const;
  bool IsRecipeModeActive() const { return bRecipeModeActive; }
  bool IsAutoConnectSettingsModeActive() const { return bAutoConnectSettingsModeActive; }
  bool IsExtendModeActive() const;
	bool IsRestoredExtendModeActive() const;
	bool ShouldSuppressNormalGridChildren() const;
	void ClearNormalGridChildrenForExtendSuppression(const TCHAR* Context);

  // Note: EXTEND mode is AUTOMATIC - no toggle needed!
  // Activates when pointing at a compatible building of the same type

  // Axis accessors - read from CounterState (authoritative source)
  ESFScaleAxis GetCurrentSpacingAxis() const { return GetCounterState().SpacingAxis; }
  ESFScaleAxis GetCurrentStepsAxis() const { return GetCounterState().StepsAxis; }
  ESFScaleAxis GetCurrentStaggerAxis() const { return GetCounterState().StaggerAxis; }
  ESFScaleAxis GetCurrentRotationAxis() const { return GetCounterState().RotationAxis; }

  // [#209] The axis the next wheel notch will drive, for the HUD highlight. Classic = the cycled
  // axis (same as GetCurrent*); Player Relative = the mode's current target slot resolved against
  // the player's facing RIGHT NOW, so the highlight follows the view live. (SFSubsystem.cpp)
  ESFScaleAxis GetEffectiveSpacingAxis() const;
  ESFScaleAxis GetEffectiveStepsAxis() const;
  ESFScaleAxis GetEffectiveStaggerAxis() const;
  ESFScaleAxis GetEffectiveRotationAxis() const;
  ELastAxisInput GetEffectiveArrowAxisInput(int32* OutDirectionSign = nullptr) const;

  /** [#209] Player Relative master switch (Smart_Config, read live). */
  bool IsPlayerRelativeEnabled() const;

  /** [#209] View-relative target slot: which direction (relative to the player) an input drives. */
  enum class ESFPlayerRelativeSlot : uint8 { Forward, Side, Vertical };

  // [#209] Current target ROLE per transform, for the HUD's active-row label under Player
  // Relative (Forward/Lateral/Vertical - re-tap cycles it; the label is the player's feedback).
  ESFPlayerRelativeSlot GetSpacingRole() const  { return PlayerRelativeSlots.Spacing; }
  ESFPlayerRelativeSlot GetStepsRole() const    { return PlayerRelativeSlots.Steps; }
  ESFPlayerRelativeSlot GetStaggerRole() const  { return PlayerRelativeSlots.Stagger; }
  ESFPlayerRelativeSlot GetRotationRole() const { return PlayerRelativeSlots.Rotation; }

  // Modifier accessors for scaling highlight (implemented in .cpp due to forward declarations)
  bool IsModifierScaleXActive() const;
  bool IsModifierScaleYActive() const;

	// ========================================
	// Service Accessors
	// ========================================

	/** Get hologram helper service */
	FSFHologramHelperService* GetHologramHelper() const { return HologramHelper.Get(); }

	/** Get auto-connect service */
	USFAutoConnectService* GetAutoConnectService() const { return AutoConnectService; }

	/** Get extend service */
	USFExtendService* GetExtendService() const { return ExtendService; }

	/** Get radar pulse diagnostic service */
	USFRadarPulseService* GetRadarPulseService() const { return RadarPulseService; }

	/** Get Smart Walking service (#356) */
	USFWalkService* GetWalkService() const { return WalkService; }

	/** Visit preview actors owned by this build outside the native hologram child tree. */
	bool VisitDetachedBuildPreviews(const AFGHologram* Root, TFunctionRef<bool(AFGHologram*)> Visit) const;

	/** True while a Smart Walking Path is being steered. */
	UFUNCTION(BlueprintCallable, Category = "Smart Walking")
	bool IsWalkModeActive() const { return bWalkModeActive; }

	/** Enter Smart Walking on the held hologram (seeds a Path). No-op if already walking or no seed. */
	UFUNCTION(BlueprintCallable, Category = "Smart Walking")
	void EnterWalkMode();

	/** Exit Smart Walking (Slice 0: tears down the preview). No-op if not walking. */
	UFUNCTION(BlueprintCallable, Category = "Smart Walking")
	void ExitWalkMode();

	/** Toggle Smart Walking on/off. Reached by the Slice 4 Smart Panel button. */
	UFUNCTION(BlueprintCallable, Category = "Smart Walking")
	void ToggleWalkMode();

	/** Commit the active segment and start a new one (advance). */
	UFUNCTION(BlueprintCallable, Category = "Smart Walking")
	void WalkAdvance();

	/** Destructive back-up of the active segment. */
	UFUNCTION(BlueprintCallable, Category = "Smart Walking")
	void WalkBackUp();

	/** Steer the active segment by deltas: advance (cm), turn (deg), rise (cm), shift (cm). */
	UFUNCTION(BlueprintCallable, Category = "Smart Walking")
	void WalkNudgeActive(float DeltaAdvanceCm, float DeltaTurnDeg, float DeltaRiseCm, float DeltaShiftCm);

	/** Create + show the dedicated Walk widget (the segment list/timeline). Reached by the Smart Panel button. */
	UFUNCTION(BlueprintCallable, Category = "Smart Walking")
	void OpenWalkPanel();

	/** #356: while a walk is engaged, K toggles this panel IN LIEU OF the Smart Panel — hide it to steer with a clean
	 *  screen (HUD badge only), restore it to review the segment path. Creates the panel if it isn't up yet. */
	UFUNCTION(BlueprintCallable, Category = "Smart Walking")
	void ToggleWalkPanel();

	/** True while the Walk panel is up (in viewport + Visible). The HUD uses this to suppress its walk readout,
	 *  which otherwise draws over/through the panel; it returns when the panel is hidden via K. */
	bool IsWalkPanelVisible() const;

	/** Actual visible task windows own HUD suppression; suspended/closed drafts do not. */
	bool IsInterfaceTaskPanelVisible() const;

	/** Check if Smart! is actively scaling (grid > 1x1x1) — any axis with abs > 1 */
	bool IsSmartScalingActive() const
	{
		return GetCounterState().HasExpandedGrid();
	}

	/** Get recipe management service */
	USFRecipeManagementService* GetRecipeManagementService() const { return RecipeManagementService; }

	/** Get upgrade audit service */
	USFUpgradeAuditService* GetUpgradeAuditService() const { return UpgradeAuditService; }

	/** Get upgrade execution service */
	USFUpgradeExecutionService* GetUpgradeExecutionService() const { return UpgradeExecutionService; }

	/** Get restore service (Smart Restore Enhanced) */
	USFRestoreService* GetRestoreService() const { return RestoreService; }

	/** Abort Restore's logical arm and preview together, including native build-gun state changes. */
	bool AbortRestoreSession(const TCHAR* Reason);

	/** Get or create orchestrator for a parent distributor hologram */
	USFAutoConnectOrchestrator* GetOrCreateOrchestrator(AFGHologram* ParentHologram);

	/** Called when a power pole is built to create actual power connections */
	void OnPowerPoleBuilt(class AFGBuildablePowerPole* BuiltPole);

	/** Check if power pole connections are ready for auto-connect */
	bool ArePowerConnectionsReady(class AFGBuildablePowerPole* PowerPole);

	/** Process deferred power pole connections */
	void ProcessDeferredPowerPoleConnections();

	/** Add power pole to deferred connection queue */
	void QueuePowerPoleForDeferredConnection(class AFGBuildablePowerPole* PowerPole);

	/** Register a power pole as built from the grid system */
	void RegisterGridBuiltPowerPole(class AFGBuildablePowerPole* PowerPole);

	/** Check if a power pole was built from the grid system */
	bool IsGridBuiltPowerPole(class AFGBuildablePowerPole* PowerPole);

	/** Cleanup invalid entries from grid-built poles registry */
	void CleanupGridBuiltPowerPoles();

	/** Get all grid-built power poles (for position-based lookup) */
	const TArray<TWeakObjectPtr<AFGBuildablePowerPole>>& GetGridBuiltPowerPoles();

	/** 
	 * Register a pipe for deferred wiring after all junctions are built.
	 * Called from SFPipelineHologram::Construct() since OnActorSpawned fires
	 * before tags are transferred to the built actor.
	 * @param Pipe The built pipeline to register for deferred wiring
	 */
	void RegisterPipeForDeferredWiring(class AFGBuildablePipeline* Pipe);

	/**
	 * [#168] Wire a blueprint SEAM pipe SYNCHRONOUSLY at construct — the pipe analog of the belt
	 * seam wiring (ASFConveyorBeltHologram::Construct's immediate 50cm scan). Both endpoints scan
	 * for a nearby unconnected, direction-compatible pipe connector on an already-BUILT actor and
	 * SetConnection, then the joined networks are merged + marked for rebuild so fluid flows.
	 * Unlike RegisterPipeForDeferredWiring (next-tick queue in the current world, for the junction path's
	 * unpredictable build order), the seam conduits construct AFTER every blueprint copy, so exact
	 * in-frame wiring is both safe and more reliable — and it merges networks, which the deferred
	 * path never does.
	 * @return number of endpoints wired (0-2).
	 */
	int32 WireBlueprintSeamPipe(class AFGBuildablePipeBase* Pipe);

	/**
	 * Planned building connections from preview phase (for build-time execution)
	 * Key: Building that should be connected (weak pointer to avoid dangling refs)
	 * Value: Location of the pole hologram that won the bid for this building
	 * This map is populated during preview and consumed during build.
	 * Public so power managers can access it from both service and subsystem.
	 */
	TMap<TWeakObjectPtr<AFGBuildable>, FVector> PlannedBuildingConnections;
	
	/**
	 * Cached/committed building connections - snapshot taken when build starts.
	 * This prevents the NEW parent hologram (spawned after build) from overwriting
	 * the mappings that the build phase needs. The build phase reads from this cache.
	 * Uses weak pointers to safely handle buildings that may be destroyed before timer fires.
	 */
	TMap<TWeakObjectPtr<AFGBuildable>, FVector> CommittedBuildingConnections;
	
	/**
	 * Planned pole-to-pole connections from preview phase (for build-time execution)
	 * Stores pairs of pole locations that should be connected.
	 * This is essential for rotated grids where world-space axis alignment doesn't work.
	 */
	TArray<TPair<FVector, FVector>> PlannedPoleConnections;
	
	/**
	 * DEFERRED pole connections queue - persists across multiple builds until consumed.
	 * When a build happens, planned connections are ADDED to this queue (not overwritten).
	 * When poles spawn and connect, the used connections are REMOVED from this queue.
	 * This allows multiple overlapping builds without race conditions.
	 */
	TArray<TPair<FVector, FVector>> DeferredPoleConnections;
	
	/** Cache the current PlannedBuildingConnections for build phase consumption */
	void CommitBuildingConnections();
	
	/** Remove a connection from the deferred queue (called after successful connection) */
	void RemoveDeferredPoleConnection(const FVector& PoleA, const FVector& PoleB);
	
	/** Check if there are any deferred pole connections waiting */
	bool HasDeferredPoleConnections() const { return DeferredPoleConnections.Num() > 0; }

	/** Clear all deferred pole connections (called when grid axis changes or hologram unequipped) */
	void ClearDeferredPoleConnections();
	
	/** Get the deferred pole connections (for OnPowerPoleBuilt to use) */
	const TArray<TPair<FVector, FVector>>& GetDeferredPoleConnections() const { return DeferredPoleConnections; }

	/** Count unique pole connections (treats A→B and B→A as same connection) */
	int32 GetUniqueDeferredPoleConnectionCount() const;

	/** Add a planned pole-to-pole connection */
	void AddPlannedPoleConnection(const FVector& PoleA, const FVector& PoleB);

	/** Clear planned pole connections */
	void ClearPlannedPoleConnections() { PlannedPoleConnections.Empty(); }

protected:

	/** Currently active hologram for scaling operations */
	UPROPERTY(BlueprintReadOnly, Category = "Smart! State")
	TWeakObjectPtr<AFGHologram> ActiveHologram;

	/** #487: transient power-chain previews belong to the active scaling session, not to a
	 * particular factory hologram subclass. Vanilla factory holograms are the normal scaling path. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<ASFWireHologram>> ScaleDaisyChainPreviews;

	TArray<TPair<FVector, FVector>> CachedScaleDaisyChainSpans;
	TWeakObjectPtr<AFGHologram> ScaleDaisyChainPreviewOwner;

	void RefreshScaleDaisyChainPreviews();
	void DestroyScaleDaisyChainPreviews();

	/** Current scaling offset accumulator (DEPRECATED - use GridCounters) */
	UPROPERTY(BlueprintReadOnly, Category = "Smart! Scaling")
	FVector CurrentScalingOffset = FVector::ZeroVector;

	/** Grid array counters (DEPRECATED - use CounterState.GridCounters)
	 * Kept temporarily for Blueprint compatibility during refactoring
	 * CRITICAL: Zero is never allowed - counters represent number of items!
	 * Positive = build forward/right/up, Negative = build backward/left/down
	 * Initial state is (1,1,1) = 1 foundation at origin */
	UPROPERTY(BlueprintReadOnly, Category = "Smart! Scaling")
	FIntVector GridCounters = FIntVector(1, 1, 1);

	/** Scaling step size in Unreal units (50 = 0.5m) */
	UPROPERTY(EditDefaultsOnly, Category = "Smart! Config")
	float ScaleStepSize = 50.0f;

	/** Has input been set up for the current player */
	UPROPERTY()
	bool bInputSetupCompleted = false;

    /** Last axis input for arrow highlighting (non-replicated, local visualization state) */
    ELastAxisInput LastAxisInput = ELastAxisInput::None;

    // ========================================
    // [#209] Player Relative target state (the ESFPlayerRelativeSlot enum is public, above)
    // ========================================

    /**
     * Per-transform current target slot under Player Relative. Runtime-only - deliberately NOT in
     * FSFCounterState, so presets/Restore/MP never capture a view-dependent slot. Stagger's FAMILY
     * (Stack/Flat) is absolute build context and lives in the stored StaggerAxis 4-state instead
     * (family = projection; see USFGridStateService::SetStaggerFamily). Reset on build-gun holster.
     */
    struct FSFPlayerRelativeSlots
    {
        ESFPlayerRelativeSlot Spacing  = ESFPlayerRelativeSlot::Forward;
        ESFPlayerRelativeSlot Steps    = ESFPlayerRelativeSlot::Forward;   // Forward/Side only
        ESFPlayerRelativeSlot Stagger  = ESFPlayerRelativeSlot::Forward;   // drift within the family
        ESFPlayerRelativeSlot Rotation = ESFPlayerRelativeSlot::Forward;   // Forward/Side only
    };
    FSFPlayerRelativeSlots PlayerRelativeSlots;

    /**
     * [#209] Re-tap detection: a mode-key press within SFModeKeyReTapSeconds of its release
     * advances the transform target (stagger: flips the family). Real-time seconds.
     */
    double LastSpacingModeReleaseSeconds  = -1000.0;
    double LastStepsModeReleaseSeconds    = -1000.0;
    double LastStaggerModeReleaseSeconds  = -1000.0;
    double LastRotationModeReleaseSeconds = -1000.0;

    /** [#209] Last facing-resolved axis the HUD highlighted; Tick refreshes the HUD when it moves. */
    ESFScaleAxis LastHudEffectiveAxis = ESFScaleAxis::X;

    /**
     * [#209] For the active modal transform under Player Relative: optionally select a slot
     * (bSelectSlot - the wheel keeps driving it afterwards), then resolve it to a concrete
     * (axis, sign) for DispatchValueAdjust. Stagger resolves within the stored family and writes
     * the concrete member back to StaggerAxis (input-time write). Returns false when Player
     * Relative is off, no modal transform is active, or the slot doesn't exist for the mode
     * (vertical outside spacing) - callers fall through to classic behavior.
     */
    bool ResolvePlayerRelativeModalTarget(bool bSelectSlot, ESFPlayerRelativeSlot DesiredSlot,
        ESFScaleAxis& OutAxis, int32& OutSign);

    /** [#209] Num0/re-tap under Player Relative: advance the active mode's target slot. */
    void AdvancePlayerRelativeSlot();

    /** [#209] Stagger family (Stack/Flat) projection on StaggerAxis - direct set + flip (both control modes). */
    void SetStaggerFamilyProjection(bool bStack);
    void ToggleStaggerFamilyProjection();

	/** Cached hologram transform to detect movement (optimization: only update arrows when hologram moves) */
	FTransform LastHologramTransform;

	/** Cached axis input to detect changes (optimization: only update visibility when input changes) */
	ELastAxisInput LastKnownAxisInput = ELastAxisInput::None;

	/** Cached PR role direction for arrow orientation (0 preserves classic orientation). */
	int32 LastKnownArrowDirectionSign = 0;
	
	/** Cached child count to detect grid structure changes (triggers arrow position updates) */
	int32 LastChildCount = 0;
	
	/** Cached building size from adapter (calculated once at hologram registration, reused for all positioning) */
	FVector CachedBuildingSize = FVector(800.0f, 800.0f, 100.0f);
	
	/** Cached anchor offset for attachment-type pivot compensation (from registry profile) */
	FVector CachedAnchorOffset = FVector::ZeroVector;

	/** [#168] Smart! Blueprints: per-blueprint clone content-convention delta (see accessor) */
	FVector BlueprintChildContentDelta = FVector::ZeroVector;

	/** [#168] Identity (mBlueprintDescName) of the blueprint whose BUILD SESSION owns the current
	 *  spacing values. The 1m/1m/1m default is a starting point applied once per session; while
	 *  the same blueprint stays in play (fire respawns, menu round trips) the player's override
	 *  (including 0) sticks. Cleared - re-arming the default - when the session ends: recipe
	 *  change away (RegisterActiveHologram else-branch) or holster (OnBuildGunUnequipped).
	 *  Only global settings persist between builds. Empty = no session. */
	FString BlueprintSpacingDefaultAppliedFor;

	/** [#168-MP] Transient HUD notice state (see ShowSmartNotice) */
	FString SmartNoticeText;
	double SmartNoticeExpiry = 0.0;

	/** Cached multi-step hologram properties for child sync (Issue #200)
	 * Tracks parent's fixture angle and build step to detect changes and propagate to children */
	int32 CachedParentFixtureAngle = INT_MIN;
	uint8 CachedParentBuildStep = 0;

	/** #354: cached standard-conveyor-pole height (mPoleVariationIndex) for child sync. */
	int32 CachedParentPoleVariation = INT_MIN;

	/** #354: cached pole child count - re-sync height + belts when a pole is scaled in/out. */
	int32 CachedPoleChildCount = -1;

	/** #364: cached standard-pipeline-support state for child sync (height variation, vertical
	 *  angle of the top piece, and child count for scale-in/out re-sync). */
	int32 CachedParentPipePoleVariation = INT_MIN;
	float CachedParentPipePoleAngle = -FLT_MAX;
	int32 CachedPipePoleChildCount = -1;

	/** Sync multi-step hologram properties (e.g. floodlight angle) from parent to children (Issue #200) */
	void SyncMultiStepHologramProperties();

	/** Timer handle for checking player controller availability */
	FTimerHandle PlayerControllerCheckTimer;

	/** Timer for deferred rebind */
	FTimerHandle DeferredRebindTimer;

	/** Timer for hologram polling */
	FTimerHandle HologramPollTimer;

	/** Timer for context monitoring */
	FTimerHandle ContextMonitorTimer;

	/** Timer for arrow tick updates */
	FTimerHandle ArrowTickTimer;

	/** Timer for periodic cleanup of dead hologram entries */
	FTimerHandle PeriodicCleanupTimer;

	/** Timer for debounced recipe regeneration */
	FTimerHandle RecipeRegenerationTimer;

	void ProcessDeferredPipeWiring();
	FTimerHandle DeferredPipeWiringTimer;
	TArray<TWeakObjectPtr<AFGBuildablePipeline>> PendingDeferredPipes;

	/** Timer for deferred power pole connections */
	FTimerHandle PowerPoleDeferredTimer;

	/** Pending power poles waiting for connections */
	UPROPERTY()
	TArray<TWeakObjectPtr<AFGBuildablePowerPole>> PendingPowerPoleConnections;

	/** Registry of power poles built from the grid system */
	UPROPERTY()
	TArray<TWeakObjectPtr<AFGBuildablePowerPole>> GridBuiltPowerPoles;

	/** Flag to track if wire costs have been deducted for the current build cycle */
	bool bPowerCostsDeductedThisCycle = false;

	/** Last detected player controller */
	UPROPERTY()
	TWeakObjectPtr<AFGPlayerController> LastController;

	/** Settings Form Widget (Phase 0 Validation) */
	UPROPERTY()
	TWeakObjectPtr<class USmartSettingsFormWidget> SettingsFormWidget;

	/** Smart Walking dedicated widget (#356) */
	UPROPERTY()
	TWeakObjectPtr<class USFWalkPanelWidget> WalkPanelWidget;

	/** Settings Form Widget Class (Blueprint reference) - initialized in constructor */
	UPROPERTY(EditDefaultsOnly, Category = "Smart! UI")
	TSubclassOf<class USmartSettingsFormWidget> SettingsFormWidgetClass;

	/** Smart Upgrade Panel Widget */
	UPROPERTY()
	TWeakObjectPtr<class UUserWidget> UpgradePanelWidget;

	/** Track last known build gun state for diagnostics */
	UPROPERTY()
	FString LastBuildGunState;

    /** Last recipe we logged from the build gun (for change detection) */
    UPROPERTY()
    TObjectPtr<UClass> LastLoggedRecipeClass = nullptr;

    /** Last item size we logged (to avoid spam). Logged when it changes beyond a small tolerance. */
    UPROPERTY()
    FVector LastLoggedItemSize = FVector::ZeroVector;

    /** Current hologram adapter for grid calculations */
    TSharedPtr<class ISFHologramAdapter> CurrentAdapter;

    /** Last item size we logged (to avoid spam). Logged when it changes beyond a small tolerance. */
    TUniquePtr<FSFArrowModule_StaticMesh> ArrowModule;
    
    // ========================================
    // Phase 0 Extracted Modules (Task #61.6)
    // ========================================
    
    /** Input handler module - Enhanced Input management (Phase 0 extraction) */
    TUniquePtr<FSFInputHandler> InputHandler;
    
    /** Position calculator module - Grid position/offset calculations (Phase 0 extraction) */
    TUniquePtr<FSFPositionCalculator> PositionCalculator;
    
    /** Validation service module - Placement and grid validation (Phase 0 extraction) */
	TUniquePtr<FSFValidationService> ValidationService;
	
	/** Hologram helper service module - Lifecycle and grid management (Phase 0 extraction) */
	TUniquePtr<FSFHologramHelperService> HologramHelper;
	
	/** Auto-connect service - Belt preview connections for distributors (Refactor: Issue #XXX) */
	UPROPERTY()
	TObjectPtr<USFAutoConnectService> AutoConnectService;

	/** EXTEND service - Factory topology cloning (Issue #219) */
	UPROPERTY()
	TObjectPtr<USFExtendService> ExtendService;

	/** Radar Pulse diagnostic service - Object snapshot and diff system */
	UPROPERTY()
	TObjectPtr<USFRadarPulseService> RadarPulseService;

	/** Smart Walking service - progressive per-segment build mode (#356) */
	UPROPERTY()
	TObjectPtr<USFWalkService> WalkService;

	/** Pipe Auto-Connect manager - feature-level coordinator (junctions + manifolds) */
	TUniquePtr<FSFPipeAutoConnectManager> PipeAutoConnectManager;

	/** Power Auto-Connect manager - feature-level coordinator (power poles + building connections) */
	TUniquePtr<FSFPowerAutoConnectManager> PowerAutoConnectManager;

	/** Auto-connect orchestrators - One per parent distributor hologram */
	UPROPERTY()
	TMap<TObjectPtr<AFGHologram>, TObjectPtr<USFAutoConnectOrchestrator>> AutoConnectOrchestrators;

    /** Recipe management service - Factory crafting recipe selection and application */
    UPROPERTY()
    TObjectPtr<USFRecipeManagementService> RecipeManagementService;

    /** Restore service - Smart Restore Enhanced preset system */
    UPROPERTY()
    TObjectPtr<USFRestoreService> RestoreService;

    /** Upgrade audit service - Scans world for upgradeable buildables */
    UPROPERTY()
    TObjectPtr<USFUpgradeAuditService> UpgradeAuditService;

    /** Upgrade execution service - Performs batch upgrades */
    UPROPERTY()
    TObjectPtr<USFUpgradeExecutionService> UpgradeExecutionService;
    
    /** HUD service - Binding and widget lifecycle */
    UPROPERTY()
    TObjectPtr<USFHudService> HudService;

    /** Hint bar service - Vanilla hint bar integration (Issue #281) */
    UPROPERTY()
    TObjectPtr<USFHintBarService> HintBarService;

    /** Chain actor service - Canonical chain invalidation + synchronous rebuild (v29.2.2) */
    UPROPERTY()
    TObjectPtr<USFChainActorService> ChainActorService = nullptr;

    UPROPERTY(Transient)
    TObjectPtr<USFConstructionOperationCoordinator> ConstructionCoordinator = nullptr;
    int64 NextConstructionRequestSequence = 0;

    // NOTE: DeferredCostService removed - child holograms automatically aggregate costs via GetCost()

    // NOTE: RecipeCostInjector removed - child holograms automatically aggregate costs via GetCost()

    /** Grid spawner service - Child spawn/update/destroy orchestration (Phase 2 extraction) */
    UPROPERTY()
    TObjectPtr<USFGridSpawnerService> GridSpawnerService = nullptr;

    /** Grid state service - Single source of truth for counters and axes */
    UPROPERTY()
    TObjectPtr<USFGridStateService> GridStateService = nullptr;

    /** Grid transform service - Movement detection and propagation (Phase 3 extraction) */
    UPROPERTY()
    TObjectPtr<USFGridTransformService> GridTransformService = nullptr;
    
    // NOTE: SpawnedChildren tracking moved to HologramHelper (Phase 2 extraction)
    // Use HologramHelper->GetSpawnedChildren() to access children
    
    /** Flag to prevent update cascades during mass child destruction */
    bool bSuppressChildUpdates = false;
    
    /** Flag set when large grid destruction detected - persists until all children cleared */
    bool bInMassDestruction = false;

    /** Baseline height when children were first spawned (for tracking vertical nudge delta) */
    float BaselineHeightZ = 0.0f;

    /** Blueprint proxy for the current Smart! grid placement session.
     * Groups all buildings placed in a single grid operation so they can be
     * dismantled together using vanilla's Blueprint Dismantle mode (R key).
     * Created on first building spawn when grid > 1x1x1, cleared on hologram unregister. */
    UPROPERTY()
    TWeakObjectPtr<AFGBlueprintProxy> CurrentBuildProxy;

    /** Track the hologram that owns the current proxy to detect new build sessions */
    UPROPERTY()
    TWeakObjectPtr<AFGHologram> CurrentProxyOwner;

private:
	// ========================================
	// Centralized Counter State (HUD Refactoring)
	// ========================================
	
	/** Centralized counter state for HUD display
	 * Single source of truth for all counter values
	 * Use GetCounterState() / UpdateCounterState() for access
	 * DO NOT access individual counter variables directly!
	 */
	FSFCounterState CounterState;
	void CommitCounterState(const FSFCounterState& NewState, bool bReconcileGridSize);
	bool ApplyPlacementValueAdjust(int32 Steps, int32 Direction, bool bUseAxisOverride, ESFScaleAxis Axis, int32 AxisSign);

public:
	/** Get current counter state (read-only)
     * Service is the authoritative source; local CounterState is kept in sync for migration.
     * Implementation in .cpp due to forward declaration of USFGridStateService.
     */
    const FSFCounterState& GetCounterState() const;

	/** Accessor for HUD service (read-only pointer) */

	/** Accessor for chain actor service (nullable if BuildableSubsystem is not yet available) */
	USFChainActorService* GetChainActorService() const { return ChainActorService; }
	USFConstructionOperationCoordinator* GetConstructionCoordinator() const { return ConstructionCoordinator; }
	/** Shared by construction features for this world; never allocate again for a delivery retry. */
	int64 AllocateConstructionRequestSequence()
	{
		return IsInGameThread() && NextConstructionRequestSequence < MAX_int64 ? ++NextConstructionRequestSequence : 0;
	}
	USFHudService* GetHudService() const { return HudService; }

	/** Accessor for hint bar service */
	USFHintBarService* GetHintBarService() const { return HintBarService; }

	// NOTE: GetDeferredCostService() removed - child holograms automatically aggregate costs via GetCost()

	// NOTE: GetRecipeCostInjector() removed - child holograms automatically aggregate costs via GetCost()
	
	/** Update counter state and trigger HUD refresh */
	void UpdateCounterState(const FSFCounterState& NewState);

	/** Commit a player's resolved local geometry from world controls or the Panel. */
	void ApplyPlacementEdit(const FSFCounterState& NewState);
	void ApplyPlacementEdit(const FSFCounterState& NewState, const AFGHologram* EditingParent);

    /** Reset all counters to defaults and refresh HUD */
    void ResetCounters();

// ========================================
// MP spec-based scaling construction - SERVER-side per-player spec staging
// (Client stages via USFRCO::Server_StageScalingSpec at fire time; the AFGBuildableHologram::
//  Construct hook consumes it, matched by instigator + build class. Overwrite semantics: every
//  fire stages - an invalid spec when there is no grid - so stale specs cannot leak.)
// ========================================

    /** Server: stage (or clear, when !Spec.bValid) the pending scaling spec for a player. */
    void StageScalingSpecForPlayer(class APlayerController* PC, const FSFScalingSpec& Spec);

    /** Local build-assistance switch. Survives recipes and holstering, not world changes. */
    UFUNCTION(BlueprintPure, Category = "Smart! Input")
    bool IsSmartEnabledForSession() const { return bSmartSessionEnabled; }

    UFUNCTION(BlueprintCallable, Category = "Smart! Input")
    void ToggleSmartForSession();

    void SetSmartEnabledForSession(bool bEnabled);
    void SyncSmartSessionStateToAuthority(AFGPlayerController* PC);
    void AcceptConstructionWorldContext(AFGPlayerController* PC, FGuid Challenge, FGuid Generation);
    bool StampRemoteConstructionRequest(AFGPlayerController* PC, FSFExtendCommitSpec& Spec);
    void PrepareOutgoingExtendIntent(AFGHologram* Root, const FSFExtendCommitSpec& Spec);
    bool BindOutgoingExtendConstructionId(AFGHologram* Root, FNetConstructionID Id);
    bool TakeOutgoingExtendIntent(FNetConstructionID Id, FSFExtendCommitSpec& Out);
    bool AcceptExtendNativeRejection(FNetConstructionID Id, FGuid RequestId);
    void ForgetOutgoingExtendConstructionId(FNetConstructionID Id);

    /** Authority opt-out is per requesting player, never a server-wide switch. */
    void SetSmartEnabledForPlayer(APlayerController* PC, bool bEnabled);
    bool IsSmartEnabledForPlayer(APlayerController* PC) const;

    /** Server: peek the staged spec for a construct instigator if it matches the build class. */
    bool PeekScalingSpecForInstigator(class APawn* Instigator, UClass* BuildClass, FSFScalingSpec& OutSpec) const;

    /** Server: consume (clear) the staged spec for a construct instigator if it matches. */
    bool ConsumeScalingSpecForInstigator(class APawn* Instigator, UClass* BuildClass, FSFScalingSpec& OutSpec);

    // [EXTEND-MP] Same staging model for the Extend commit (clone topology + cost), staged via
    // USFRCO::Server_StageExtendCommit at fire time, consumed by the same Construct hook.

    /** Server: stage (or clear, when !Spec.bValid) the pending Extend commit for a player. */
    void StageExtendCommitForPlayer(class APlayerController* PC, const FSFExtendCommitSpec& Spec);

    /** Server: peek the staged Extend commit for a construct instigator if it matches. */
    bool PeekExtendCommitForInstigator(class APawn* Instigator, UClass* BuildClass, FSFExtendCommitSpec& OutSpec) const;

    /** Server: consume (clear) the staged Extend commit for a construct instigator if it matches. */
    bool ConsumeExtendCommitForInstigator(class APawn* Instigator, UClass* BuildClass, FSFExtendCommitSpec& OutSpec);

    // Smart Walking (#356 Slice 3): same staging model for the walk commit (origin + per-segment deltas
    // + conveyance config + cost), staged via USFRCO::Server_StageWalkCommit at fire time, consumed by
    // the same Construct hook to reconstruct the walk poles + belts server-side.

    /** Server: stage (or clear, when !Spec.bValid) the pending walk commit for a player. */
    void StageWalkCommitForPlayer(class APlayerController* PC, const FSFWalkCommitSpec& Spec);

    /** Server: peek the staged walk commit for a construct instigator if it matches. */
    bool PeekWalkCommitForInstigator(class APawn* Instigator, UClass* BuildClass, FSFWalkCommitSpec& OutSpec) const;

    /** Server: consume (clear) the staged walk commit for a construct instigator if it matches. */
    bool ConsumeWalkCommitForInstigator(class APawn* Instigator, UClass* BuildClass, FSFWalkCommitSpec& OutSpec);

private:
    /** Server-only: pending scaling spec per player controller (transient, never saved). */
    bool bSmartSessionEnabled = true;
    bool bSmartSessionStatePending = false;
    TWeakObjectPtr<AFGPlayerController> SessionStateController;
    TWeakObjectPtr<AFGPlayerController> ConstructionContextController;
    FGuid ConstructionContextChallenge;
    FGuid RemoteConstructionWorldGeneration;
    double LastConstructionContextRequestSeconds = -1000.0;
    TMap<FObjectKey, FSFExtendCommitSpec> OutgoingExtendIntents;
    TMap<FString, FSFExtendCommitSpec> SerializedExtendIntents;
    TMap<FString, FGuid> InFlightExtendRequests;
    TSet<TWeakObjectPtr<APlayerController>> SmartDisabledPlayers;

    TMap<TWeakObjectPtr<APlayerController>, FSFScalingSpec> StagedScalingSpecs;

    /** Transient server intents. Walk takes precedence over a matching Extend preview. */
    TSFStagedBuildCommits<FSFExtendCommitSpec> StagedExtendCommits;
    TSFStagedBuildCommits<FSFWalkCommitSpec> StagedWalkCommits;
    bool HasStagedExtendWithoutWalk(APlayerController* Player, UClass* BuildClass) const;

public:

// ========================================
// Scaling Operations (Phase 0: Public for InputHandler access)
// ========================================

    /** Apply axis-specific scaling based on input */
    void ApplyAxisScaling(ESFScaleAxis Axis, int32 StepDelta, const TCHAR* DebugLabel);

private:
	// ========================================
	// Internal Scaling Operations
	// ========================================

	/** Apply scaling to the hologram by a delta amount */
	void ApplyScalingToHologram(const FVector& ScaleDelta);

	/** Modifier key state for Z-axis wheel detection */
	bool bModifierScaleXActive = false;
	bool bModifierScaleYActive = false;

	/** Hologram lock ownership tracking (Task 52)
	 * Tracks whether WE locked the hologram (vs. vanilla hold system)
	 * - true: We locked it with modifiers, we'll unlock when modifiers released
	 * This prevents us from unlocking holograms that vanilla hold locked */
	bool bLockedByModifier = false;

	/** Auto-Hold state tracking (Issue #273)
	 * bAutoHoldActive: true when Smart! locked the hologram due to a grid modification
	 * bAutoHoldUserOverrode: true when user pressed Hold to manually release our auto-lock;
	 *   suppresses re-locking until the next grid change */
	bool bAutoHoldActive = false;
	bool bAutoHoldUserOverrode = false;

	/** Lazy initialization flag (Task #58) - true after first hologram registration */
	bool bSubsystemInitialized = false;
	
	/** Feature mode state */
	bool bSpacingModeActive = false;
	bool bStepsModeActive = false;
	bool bStaggerModeActive = false;
	bool bRotationModeActive = false;

	// ==================== [#482] Tap-to-toggle (latching) transform modes ====================
	// Optional activation-policy layer (bToggleTransformModes, default OFF, read live per event)
	// for controllers/Steam Input radial menus, which send momentary taps and cannot hold a key.
	// The latch records POLICY only: the effective state still lives in the same mode booleans
	// (subsystem + FSFInputHandler mirrors), so the HUD, wheel suppression, lock ownership,
	// Player Relative, Walking, and Extend all consume the identical predicates in both modes.
	// Pure decision logic lives in SFLatchedTransform.h (unit-tested).

	/** The currently latched mode; None when unlatched or the setting is off. */
	ESFLatchedTransformMode LatchedTransformMode = ESFLatchedTransformMode::None;

	/** Build class active when the latch engaged - a REPLACEMENT hologram of the same class
	 *  (vanilla's post-build recreate) keeps the latch; a different class clears it. */
	UPROPERTY(Transient)
	TObjectPtr<UClass> LatchedModeBuildClass = nullptr;

	/** Run one raw modal input event through the latch policy. Returns true when the event was
	 *  consumed (latch mode) - the caller's hold path must then be skipped entirely. Returns
	 *  false when the setting is off (after clearing any stale latch), so the hold path runs
	 *  byte-for-byte unchanged. */
	bool HandleLatchTransformModeInput(ESFLatchedTransformMode TappedMode, const FInputActionValue& Value);

	/** Apply a latch transition: updates BOTH mode-boolean stores exactly once, dispatches the
	 *  Recipe service enter/exit (incl. the Restore recency commit on exit), and acquires the
	 *  hologram lock on None->mode / releases it on mode->None (switches keep it held). */
	void ApplyLatchedTransformMode(ESFLatchedTransformMode NewMode, const TCHAR* Reason);

	/** Clear any active latch (lifecycle boundaries: build gun leaves BGS_BUILD or unequips,
	 *  incompatible hologram registers, Smart Panel opens, setting turned off mid-latch). */
	void ClearLatchedTransformMode(const TCHAR* Reason);

	/** Set one mode's effective booleans in both stores without hold-path side effects
	 *  (no re-tap timestamps, no per-press lock calls). */
	void SetLatchedModeFlags(ESFLatchedTransformMode Mode, bool bActive);

	/** Smart Walking top-level mode (#356). Mutually exclusive with grid-scaling; routes scale input to WalkService. */
	bool bWalkModeActive = false;

	/** #356 reframe: in walk mode, route the active transform modal (spacing/rotation/steps/stagger) to the ACTIVE
	 *  segment instead of the grid. Returns true if it handled the adjust (caller should return). */
	bool RouteWalkValueAdjust(int32 AccumulatedSteps, int32 Direction);
	
	// All counter and axis fields migrated to CounterState
	// Deprecated mirrors removed - use GetCounterState() accessors
	
	/** Check if any Smart! modal features are currently active (Task 52)
	 * @return true if any of X/Z modifiers, Spacing, Steps, or Stagger modes are active */
	bool IsAnyModalFeatureActive() const;

	/** [#296] If the build gun is in a Zoop/Vertical Zoop mode while a Smart! grid is scaled out,
	 * snap it back to the hologram's default build mode. In a zoop mode, primary fire doesn't
	 * construct the scaled grid - it silently discards it - so the mode is a pure footgun while
	 * Smart! scaling drives the multi-placement. No-op unless the active hologram is actually in
	 * a zoop mode (covers Vertical Zoop via the AFGFoundationHologram override). */
	void ResetZoopBuildModeForScaling();

public:
	/** Try to acquire hologram lock for Smart! features (Task 52)
	 * Only locks if not already locked by vanilla hold system
	 * @return true if we acquired the lock, false if already locked by vanilla hold */
	bool TryAcquireHologramLock();
	
	/** Try to release hologram lock for Smart! features (Task 52)
	 * Only unlocks if WE locked it AND no other Smart! modal features are active */
	void TryReleaseHologramLock();
	
	/** Get the world position of the furthest top hologram in the grid
	 * This is the hologram at grid position (maxX, maxY, 1) - the top of the column furthest from the parent
	 * Used by SmartCamera to position its PiP viewport for optimal grid viewing
	 * @return World position of the furthest top hologram, or parent position if no grid */
	FVector GetFurthestTopHologramPosition() const;
	/** Regenerate child hologram grid based on current counters */
	void RegenerateChildHologramGrid();
	
	/** Update positions of all child holograms in grid */
	void UpdateChildPositions();

	/** Ensure children match current parent transform (called on transform changes) */
	void UpdateChildrenForCurrentTransform();

	/** Calculate world position for child at grid index */
	FVector CalculateChildPosition(int32 X, int32 Y, int32 Z, const FVector& ParentLocation, const FRotator& ParentRotation, const FVector& ItemSize, int32 GridIndex = 0) const;

	/** Factory: Create appropriate adapter for a hologram */
	TSharedPtr<class ISFHologramAdapter> CreateHologramAdapter(AFGHologram* Hologram);

	/** Queue a child hologram for destruction on the next tick */
	void QueueChildForDestroy(AFGHologram* Child);

	/** Flush queued child destructions (runs on next tick) */
	void FlushPendingDestroy();

    /** Force-destroy any queued children regardless of state (use when build gun is unequipped or hologram cleared) */
    void ForceDestroyPendingChildren();

    /** Determine if it's safe to actually destroy children without racing build gun validation */
    bool CanSafelyDestroyChildren() const;

	/** [#162/#429] Should the wheel's build-gun scroll (rotation) be suppressed for this hologram?
	 * True while Smart! "owns the moment" on its active hologram: a modal window is open (anything in
	 * IsAnyModalFeatureActive - a future hold+wheel mode that registers there inherits suppression
	 * automatically) or Smart! owns the hologram lock (modifier lock / auto-hold). A lock the USER
	 * engaged (vanilla Hold, InfiniteNudge) is not ours to police, so vanilla/IN locked behavior
	 * stands there. Queried by the UFGBuildGunStateBuild::Scroll_Implementation hook
	 * (SFGameInstanceModule): cancelling at that chokepoint sits BELOW the input layer, so it also
	 * starves scroll-driven rotation from other mods' AFGHologram::Scroll hooks (InfiniteNudge)
	 * that no input-context removal could reach. */
	bool ShouldSuppressBuildGunScroll(const AFGHologram* BuildGunHologram) const;

	/** Whether a flush has been scheduled for next tick */
	bool bPendingDestroyScheduled = false;

	/** Pending children to destroy safely next tick */
	TArray<TWeakObjectPtr<AFGHologram>> PendingDestroyChildren;

    /** Timer used to schedule next-tick flush */
    FTimerHandle PendingDestroyTick;

    // ========================================
    // Configuration System (Task 69)
    // ========================================

	/** Runtime arrow visibility state (affected by Num1 toggle, initialized from config) */
	bool bArrowsRuntimeVisible = true;

	/** Cached configuration loaded on startup */
	struct FSmart_ConfigStruct CachedConfig;

	/** [#217] Converted/quantized/clamped scroll increments, refreshed whenever CachedConfig is.
	 *  Read by the grid value-adjust path and the Smart Walking value-adjust path. */
	FSFScrollIncrements CachedScrollIncrements;

	/** [#217] Recompute CachedScrollIncrements from CachedConfig (call after any CachedConfig refresh). */
	void RefreshScrollIncrements();

	/** Has configuration been loaded yet */
	bool bConfigLoaded = false;

public:
	/** Get cached configuration */
	const FSmart_ConfigStruct& GetCachedConfig() const { return CachedConfig; }

	// ========================================
	// Recipe Copying System - Public Access
	// ========================================
	
	/** Stored production recipe from sampled building for copying to child buildings */
	UPROPERTY(Transient)
	TSubclassOf<UFGRecipe> StoredProductionRecipe;
	
	/** Cached display name for stored production recipe (performance optimization) */
	FString StoredRecipeDisplayName;
	
	/** Whether we have a valid stored production recipe (public for helper service access) */
	UPROPERTY(Transient)
	bool bHasStoredProductionRecipe = false;
	
	/** Apply stored production recipe to target building after construction */
	void ApplyStoredProductionRecipeToBuilding(class AFGBuildable* TargetBuilding);

	/** Clear stored production recipe */
	void ClearStoredProductionRecipe();

	// ========================================
	// Recipe Selector System - Unified State Management
	// ========================================
	
	/** Recipe source tracking for priority system */
	enum class ERecipeSource {
		None,              // No recipe set
		Copied,            // From middle-click sampling  
		ManuallySelected   // From U + Num8/5 selector
	};

	/** Whether recipe mode is currently active (U key held) */
	bool bRecipeModeActive = false;

	/** Unified active recipe (single source of truth) */
	UPROPERTY(Transient)
	TSubclassOf<UFGRecipe> ActiveRecipe;

	/** Source of the current active recipe */
	ERecipeSource ActiveRecipeSource = ERecipeSource::None;

	/** Array of all discovered/unlocked recipes */
	UPROPERTY(Transient)
	TArray<TSubclassOf<UFGRecipe>> UnlockedRecipes;

	/** Cached sorted recipes for current hologram type */
	UPROPERTY(Transient)
	TArray<TSubclassOf<UFGRecipe>> SortedFilteredRecipes;

	/** Current index in the filtered unlocked recipes array */
	int32 CurrentRecipeIndex = 0;

	/** Recipe mode handler (U key press/release) */
	UFUNCTION()
	void OnRecipeModeChanged(const FInputActionValue& Value);

	/** Recipe cycling functions */
	void CycleRecipeForward(int32 AccumulatedSteps);
	void CycleRecipeBackward(int32 AccumulatedSteps);
	void SetActiveRecipeByIndex(int32 Index);
	void AddRecipeToUnlocked(TSubclassOf<UFGRecipe> Recipe);
	TArray<TSubclassOf<UFGRecipe>> GetFilteredRecipesForCurrentHologram();
	void ClearAllRecipes();
	
	/** Apply active recipe to parent hologram */
	void ApplyRecipeToParentHologram();
	bool IsRecipeCompatibleWithHologram(TSubclassOf<UFGRecipe> Recipe, UClass* HologramBuildClass);

	/** Check if building is a production building that supports recipes */
	bool IsProductionBuilding(class AFGBuildable* Building) const;

	// ========================================
	// Auto-Connect Settings Mode (Context-Aware U Button)
	// ========================================
	
	/** Identities shared by the Auto-Connect HUD and settings navigation. */
	enum class EAutoConnectSetting
	{
		Enabled,                 // Global on/off toggle
		BeltTierMain,           // Belt tier for main connections (distributor-to-distributor)
		BeltTierToBuilding,     // Belt tier for building connections (distributor-to-building)
		ChainDistributors,      // Enable distributor chaining (manifolds)
		LiftUsageMode,          // Factory lift placement
		BeltRoutingMode,        // Belt routing mode: Auto, 2D, Straight, Curve
		PipeTierMain,           // Pipe tier for main connections (junction-to-junction)
		PipeTierToBuilding,     // Pipe tier for building connections (junction-to-building)
		PipeIndicator,          // Pipe style: Normal (with indicators) vs Clean (no indicators)
		PipeRoutingMode,        // Pipe routing mode: Auto, 2D, Straight, Curve
		HypertubeEnabled,       // Hypertube auto-connect enable toggle
		HypertubeRoutingMode,   // Hypertube routing mode: Auto, 2D, Straight, Curve, Noodle, H→V
		StackableBeltEnabled,   // Stackable Pole: Belt auto-connect on/off
		StackableBeltTier,      // Stackable Pole: Belt tier (reuses BeltTierMain value)
		StackableBeltDirection, // Stackable Pole: Belt direction (Forward/Backward)
		PowerEnabled,           // Power: Global on/off toggle for power
		PowerReserved,          // Power: Reserved connections per pole (0-5)
		PowerGridAxis,          // Power: Grid connection axis (Auto, X, Y, X+Y)
		PowerBuildingRange      // Passive HUD readout for the configuration-only range
	};
	
	/** Whether auto-connect settings mode is active (U held on distributor or pipe junction) */
	bool bAutoConnectSettingsModeActive = false;
	
	/** Current setting being adjusted */
	EAutoConnectSetting CurrentAutoConnectSetting = EAutoConnectSetting::Enabled;
	
	/** Temporary runtime overrides for current placement (reset when hologram changes) */
	struct FAutoConnectRuntimeSettings
	{
		bool bBlueprintSeamAutoConnectEnabled = true; // Blueprint copy seams, independent of nearby belt/pipe masters
		float NearbyLogisticsRange = 2500.0f; // Connector-to-connector candidate cap in cm (1-56m)
		bool bEnabled = true;          // Belt auto-connect enabled
		int32 BeltTierMain = 0;        // 0=Auto, 1-6=Mk1-Mk6
		int32 BeltTierToBuilding = 0;  // 0=Auto, 1-6=Mk1-Mk6
		bool bChainDistributors = true;  // Enable distributor chaining (manifolds)
		int32 LiftUsageMode = 0;       // 0=Belts Only, 1=Lift at Distributor, 2=Lift at Building
		int32 BeltRoutingMode = 0;     // 0=Default, 1=Curve, 2=Straight (matches vanilla belt build modes)
		bool bPipeAutoConnectEnabled = true;  // Pipe auto-connect enabled
		int32 PipeTierMain = 0;        // 0=Auto, 1-2=Mk1-Mk2
		int32 PipeTierToBuilding = 0;  // 0=Auto, 1-2=Mk1-Mk2
		bool bPipeIndicator = true;    // true=Normal (with indicators), false=Clean (no indicators)
		int32 PipeRoutingMode = 0;     // 0=Auto, 1=Auto2D, 2=Straight, 3=Curve, 4=Noodle, 5=HorizontalToVertical (matches vanilla)
		bool bHypertubeAutoConnectEnabled = true;  // Hypertube auto-connect enabled (independent of pipe)
		int32 HypertubeRoutingMode = 0; // 0=Auto..5=HorizontalToVertical (own setting; consumed by SFHypertubeSpanBuilder)

		// Stackable Pole Settings (shared for belt/pipe support structures)
		bool bStackableBeltEnabled = true;  // Stackable conveyor pole belt auto-connect enabled
		int32 StackableBeltDirection = 0;   // Belt direction: 0=Forward (along grid X+), 1=Backward (against grid X-)
		
		// Power Settings
		bool bConnectPower = true;     // Power auto-connect enabled
		bool bScaleDaisyChainPower = true; // Scale factories/generators with building-to-building power along local X (Issue #487)
		bool bExtendPower = true;      // Include power poles when using Extend (Issue #229)
		bool bExtendDaisyChain = true; // Daisy-chain building power along the extend lane when unlocked (Issue #344)
		bool bExtendDaisyChainPoleless = true; // Start a new daisy chain when the source is pole-less and unwired (Issue #344)
		int32 PowerReserved = 1;       // Reserved connections per pole (0-5)
		int32 PowerGridAxis = 0;       // 0=Auto, 1=X, 2=Y, 3=X+Y
		float PowerBuildingRange = 5000.0f; // Search radius for buildings in cm (default 50m, max 30000cm/300m)
		
		bool bInitialized = false;     // Track if settings have been modified by user
		
		/** Initialize from config */
		void InitFromConfig(const FSmart_ConfigStruct& Config)
		{
			bBlueprintSeamAutoConnectEnabled = Config.bBlueprintSeamAutoConnectEnabled;
			NearbyLogisticsRange = static_cast<float>(FMath::Clamp(Config.NearbyLogisticsRange, 1, 56)) * 100.0f;
			bEnabled = Config.bAutoConnectEnabled;
			BeltTierMain = Config.BeltLevelMain;
			BeltTierToBuilding = Config.BeltLevelToBuilding;
			bChainDistributors = Config.bAutoConnectDistributors;
			BeltRoutingMode = Config.BeltRoutingMode;
			LiftUsageMode = FMath::Clamp(Config.LiftUsageMode, 0, 2);
			bStackableBeltEnabled = Config.bStackableBeltEnabled;
			bPipeAutoConnectEnabled = Config.bPipeAutoConnectEnabled;
			PipeTierMain = Config.PipeLevelMain;
			PipeTierToBuilding = Config.PipeLevelToBuilding;
			bPipeIndicator = Config.PipeIndicator;
			PipeRoutingMode = Config.PipeRoutingMode;
			bHypertubeAutoConnectEnabled = Config.bHypertubeAutoConnectEnabled;
			HypertubeRoutingMode = Config.HypertubeRoutingMode;

			// Power settings from config
			bConnectPower = Config.bPowerAutoConnectEnabled;
			// The persistent Power Auto-Connect switch is the global master. A deliberate
			// per-build Panel override may subsequently turn this effective value back on.
			bScaleDaisyChainPower = Config.bPowerAutoConnectEnabled && Config.bScaleDaisyChainPower;
			bExtendPower = Config.bExtendPowerEnabled;
			bExtendDaisyChain = Config.bExtendDaisyChainPower;
			bExtendDaisyChainPoleless = Config.bExtendDaisyChainPoleless;
			PowerReserved = Config.PowerConnectReserved;
			PowerGridAxis = Config.PowerConnectMode;
			PowerBuildingRange = static_cast<float>(Config.PowerConnectRange) * 100.0f;  // Convert from meters to cm

			bInitialized = false;  // Reset to not modified when initialized from config
		}

		/** [#371] Compare only the config-derived fields (the ones InitFromConfig sets). Excludes
		 *  bInitialized and StackableBeltDirection (not config-backed). Used to tell whether the
		 *  global config has changed since the runtime settings were last synced to it. */
		bool EqualsConfigDerived(const FAutoConnectRuntimeSettings& O) const
		{
			return bBlueprintSeamAutoConnectEnabled == O.bBlueprintSeamAutoConnectEnabled
				&& NearbyLogisticsRange == O.NearbyLogisticsRange
				&& bEnabled == O.bEnabled
				&& BeltTierMain == O.BeltTierMain
				&& BeltTierToBuilding == O.BeltTierToBuilding
				&& bChainDistributors == O.bChainDistributors
				&& BeltRoutingMode == O.BeltRoutingMode
				&& LiftUsageMode == O.LiftUsageMode
				&& bStackableBeltEnabled == O.bStackableBeltEnabled
				&& bPipeAutoConnectEnabled == O.bPipeAutoConnectEnabled
				&& PipeTierMain == O.PipeTierMain
				&& PipeTierToBuilding == O.PipeTierToBuilding
				&& bPipeIndicator == O.bPipeIndicator
				&& PipeRoutingMode == O.PipeRoutingMode
				&& bHypertubeAutoConnectEnabled == O.bHypertubeAutoConnectEnabled
				&& HypertubeRoutingMode == O.HypertubeRoutingMode
				&& bConnectPower == O.bConnectPower
				&& bScaleDaisyChainPower == O.bScaleDaisyChainPower
				&& bExtendPower == O.bExtendPower
				&& bExtendDaisyChain == O.bExtendDaisyChain
				&& bExtendDaisyChainPoleless == O.bExtendDaisyChainPoleless
				&& PowerReserved == O.PowerReserved
				&& PowerGridAxis == O.PowerGridAxis
				&& PowerBuildingRange == O.PowerBuildingRange;
		}

		/** [#371] True if configs A and B produce identical auto-connect defaults (i.e. the global
		 *  config did not change in any way Smart's runtime settings care about). */
		static bool ConfigDefaultsMatch(const FSmart_ConfigStruct& A, const FSmart_ConfigStruct& B)
		{
			FAutoConnectRuntimeSettings RA; RA.InitFromConfig(A);
			FAutoConnectRuntimeSettings RB; RB.InitFromConfig(B);
			return RA.EqualsConfigDerived(RB);
		}
	};
	
	/** Runtime settings for current placement (overrides config while active) */
	FAutoConnectRuntimeSettings AutoConnectRuntimeSettings;
	
	/** Cycle to next auto-connect setting */
	void CycleAutoConnectSetting();
	
	/** Adjust current auto-connect setting value */
	void AdjustAutoConnectSetting(int32 Delta);
	
	/** Get display string for current auto-connect setting */
	FString GetAutoConnectSettingDisplayString() const;
	FString GetAutoConnectSettingDisplayString(EAutoConnectSetting Setting) const;
	
	/** Settings that differ from global config, in HUD display order. */
	TArray<FString> GetDirtyAutoConnectSettings() const;
	TArray<EAutoConnectSetting> GetDirtyAutoConnectSettingIds() const;
	
	/** Check if current hologram is an auto-connect capable type (distributor, pipe junction, power pole, stackable support) */
	bool IsCurrentHologramAutoConnectCapable() const;

	/** [#487] True when the hologram is a factory/generator and upgraded connectors are unlocked. */
	bool IsScaleDaisyChainAvailable(AFGHologram* Hologram = nullptr) const;

	/** [#487] Whether the per-build daisy override differs from the effective global default. */
	bool IsScaleDaisyChainPowerOverrideDirty() const;

	/** Check if the current hologram can SEED a Smart Walk (a stackable belt/pipe support) — gates the Walk Path button. */
	bool IsCurrentHologramWalkable() const;
	
	/** Get current auto-connect runtime settings (for use by auto-connect service) */
	const FAutoConnectRuntimeSettings& GetAutoConnectRuntimeSettings() const { return AutoConnectRuntimeSettings; }
	
	/** Reset runtime settings to match config (called when hologram changes) */
	void ResetAutoConnectRuntimeSettings();

	/** Set auto-connect runtime settings from a restore preset */
	void SetAutoConnectRuntimeSettingsFromPreset(const FSFRestoreAutoConnectState& PresetState);

	/** Switch build gun to a building identified by recipe class name.
	 *  Used by Smart Restore to auto-switch to the preset's building.
	 *  @return true if recipe was found and set, false if unavailable */
	bool SetBuildGunByRecipeName(const FString& RecipeClassName);
	
	// ========================================
	// One-Shot Smart Disable (Issue #198)
	// Double-tap CycleAxis (no modifier) to disable auto-connect for next action
	// ========================================
	
	/** One-shot flag to disable Smart auto-connect for the next placement action
	 *  Set by double-tapping IA_Smart_CycleAxis with no modifier held
	 *  Reset when: hologram changes, build gun unequipped, or placement completes */
	bool bDisableSmartForNextAction = false;
	
	/** Timestamp of last CycleAxis tap for double-tap detection */
	double LastCycleAxisTapTime = 0.0;
	
	/** Time window for double-tap detection (seconds) */
	static constexpr double DoubleTapWindow = 1.0;
	
	/** Check if Smart is temporarily disabled for current action */
	bool IsSmartDisabledForCurrentAction() const { return !bSmartSessionEnabled || bDisableSmartForNextAction; }
	
	/** Reset the one-shot disable flags (auto-connect and Extend) */
	void ResetSmartDisableFlag();
	
	// ========================================
	// Extend Toggle (Issue #257)
	// Double-tap CycleAxis also disables Extend for session
	// Config menu provides persistent disable
	// ========================================
	
	/** One-shot flag to disable Extend for current session.
	 *  Set by double-tapping IA_Smart_CycleAxis (same trigger as auto-connect disable).
	 *  Reset when: hologram changes, build gun unequipped (same as auto-connect). */
	bool bExtendDisabledForSession = false;
	
	/** Persistent config flag: false = Extend globally disabled from settings menu */
	bool bExtendEnabledByConfig = true;
	
	/** Check if Extend is currently disabled (session OR config) */
	bool IsExtendDisabled() const { return !bSmartSessionEnabled || bExtendDisabledForSession || !bExtendEnabledByConfig; }
	
	// === Belt Auto-Connect Setters (for Settings Form) ===
	
	/** Set belt auto-connect enabled */
	void SetAutoConnectBeltEnabled(bool bEnabled);
	
	/** Set belt tier for main connections (0=Auto, 1-6=Mk1-Mk6) */
	void SetAutoConnectBeltTierMain(int32 Tier);
	
	/** Set belt tier for building connections (0=Auto, 1-6=Mk1-Mk6) */
	void SetAutoConnectBeltTierToBuilding(int32 Tier);
	
	/** Set belt chain distributors enabled */
	void SetAutoConnectBeltChain(bool bEnabled);
	
	/** Set stackable belt direction */
	void SetAutoConnectStackableBeltDirection(int32 Direction);
	
	/** Set belt routing mode (0=Default, 1=Curve, 2=Straight) */
	void SetAutoConnectBeltRoutingMode(int32 Mode);
	void SetAutoConnectLiftUsageMode(int32 Mode);
	
	// === Pipe Auto-Connect Setters (for Settings Form) ===
	
	/** Set pipe auto-connect enabled */
	void SetAutoConnectPipeEnabled(bool bEnabled);
	
	/** Set pipe tier for main connections (0=Auto, 1-2=Mk1-Mk2) */
	void SetAutoConnectPipeTierMain(int32 Tier);
	
	/** Set pipe tier for building connections (0=Auto, 1-2=Mk1-Mk2) */
	void SetAutoConnectPipeTierToBuilding(int32 Tier);
	
	/** Set pipe indicator style (true=Normal with indicators, false=Clean) */
	void SetAutoConnectPipeIndicator(bool bIndicator);
	
	/** Set pipe routing mode (0=Auto, 1=Auto2D, 2=Straight, 3=Curve, 4=Noodle, 5=HorizontalToVertical) */
	void SetAutoConnectPipeRoutingMode(int32 Mode);

	/** Set hypertube auto-connect enabled */
	void SetAutoConnectHypertubeEnabled(bool bEnabled);

	/** Set hypertube routing mode (0=Auto, 1=Auto2D, 2=Straight, 3=Curve, 4=Noodle, 5=HorizontalToVertical) */
	void SetAutoConnectHypertubeRoutingMode(int32 Mode);
	
	/** Get highest unlocked pipe tier for current player */
	int32 GetHighestUnlockedPipeTier(AFGPlayerController* PlayerController);
	
	/** Check if clean (no indicator) pipes are unlocked for player */
	bool AreCleanPipesUnlocked(AFGPlayerController* PlayerController);
	
	// === Power Auto-Connect Setters (for Settings Form) ===
	
	/** Set power auto-connect enabled */
	void SetAutoConnectPowerEnabled(bool bEnabled);
	
	/** Set power grid axis (0=Auto, 1=X, 2=Y, 3=X+Y) */
	void SetAutoConnectPowerGridAxis(int32 Axis);
	
	/** Set power reserved slots (0-5) */
	void SetAutoConnectPowerReserved(int32 Reserved);

	/** [#487] Set the per-build factory daisy-chain override. */
	void SetScaleDaisyChainPowerEnabled(bool bEnabled);
	
	/** Trigger auto-connect preview refresh (for Apply Immediately mode) */
	void TriggerAutoConnectRefresh();
	
	// ========================================
	// Building Registry System (Session Tracking)
	// ========================================
	
	/** Registry of all Smart-created buildings this session */
	UPROPERTY()
	TMap<TObjectPtr<AFGBuildable>, FSFBuildingMetadata> SmartBuildingRegistry;
	
	/** Current placement group ID (increments with each placement operation) */
	int32 CurrentPlacementGroupID = 0;
	
	/** Register a Smart-created building in the session registry */
	void RegisterSmartBuilding(AFGBuildable* Building, int32 IndexInGroup, bool bIsParent);
	
	/** Apply recipes to all buildings in current placement group */
	void ApplyRecipesToCurrentPlacement();
	
	/** Handle actor spawn to apply stored recipes from child holograms */
	UFUNCTION()
	void OnActorSpawned(AActor* SpawnedActor);
	
	/** Find recipe for spawned building using fuzzy matching (class + spatial proximity) */
	TSubclassOf<class UFGRecipe> FindRecipeForSpawnedBuilding(class AFGBuildableManufacturer* SpawnedBuilding);
	
	/** Apply recipe to building after delay (for timing issues) */
	UFUNCTION()
	void ApplyRecipeDelayed(class AFGBuildableManufacturer* ManufacturerBuilding, TSubclassOf<class UFGRecipe> Recipe);
	
	/** Clear blueprint proxy flag (called by timer) */
	UFUNCTION()
	void ClearBlueprintProxyFlag();
	
	/** Clear current placement tracking (called after recipes applied) */
	void ClearCurrentPlacement();

	// ========================================
	// Phase 4: Runtime Hologram Swapping
	// ========================================
	
	/** Attempt to swap vanilla hologram to custom Smart hologram
	 * @param OriginalHologram The vanilla hologram created by Satisfactory
	 * @return The original hologram if no swap needed, or the new custom hologram
	 */
	AFGHologram* TrySwapToSmartHologram(AFGHologram* OriginalHologram);


	// ========================================
	// Smart Auto-Connect: Distributor Lifecycle
	// ========================================
	
	/** Hook called when distributor hologram moves (per-frame update) */
	void OnDistributorHologramUpdated(AFGHologram* DistributorHologram);
	
	// DEPRECATED: OnPipeJunctionHologramUpdated removed - use USFAutoConnectOrchestrator::OnPipeJunctionsMoved() instead
	// Note: Auto-connect functions are now handled by SFAutoConnectService / Orchestrator pattern

	// ========================================
	// Belt Tier Configuration Helpers (PUBLIC for Auto-Connect)
	// ========================================
	
	/** Get belt class for specified tier (1-6), returns nullptr if tier unavailable
	 * @param Tier Belt tier (1=Mk1, 2=Mk2, ..., 6=Mk6)
	 * @param PlayerController Player to check unlock status (optional, skips unlock check if null)
	 * @return Belt class if available and unlocked, nullptr otherwise
	 */
	UClass* GetBeltClassForTier(int32 Tier, AFGPlayerController* PlayerController = nullptr);
	
	/** Get belt class based on config (handles "Auto" mode and unlock validation)
	 * @param ConfigTier Configured tier (0=Auto, 1-6=specific tier)
	 * @param PlayerController Player to check unlocks and determine auto tier
	 * @return Belt class if available, nullptr if tier unavailable/locked (disables that belt category)
	 */
	UClass* GetBeltClassFromConfig(int32 ConfigTier, AFGPlayerController* PlayerController);
	
	/** Get highest unlocked belt tier for player (for "Auto" mode)
	 * @param PlayerController Player to check unlocks
	 * @return Highest unlocked tier (1-6), or 1 if player is null
	 */
	int32 GetHighestUnlockedBeltTier(AFGPlayerController* PlayerController);
	
	/** Get highest unlocked power pole tier for player
	 * @param PlayerController Player to check unlocks
	 * @return Highest unlocked tier (1-3), or 1 if player is null
	 */
	int32 GetHighestUnlockedPowerPoleTier(AFGPlayerController* PlayerController);
	
	/** Get highest unlocked wall outlet tier for player
	 * Single and double wall outlets unlock independently in vanilla progression,
	 * so callers must indicate which family they are probing (Issue #267).
	 * @param PlayerController Player to check unlocks
	 * @param bDouble false = single-sided wall outlets (Build_PowerPoleWall*), true = double-sided (Build_PowerPoleWallDouble*)
	 * @return Highest unlocked tier (1-3), or 1 if player is null
	 */
	int32 GetHighestUnlockedWallOutletTier(AFGPlayerController* PlayerController, bool bDouble = false);
	
	/** Get pipe class based on tier and indicator style
	 * @param Tier Pipe tier (1=Mk1, 2=Mk2)
	 * @param bWithIndicator true=Normal (with flow indicators), false=Clean (no indicators)
	 * @param PlayerController Player to check unlock status (optional, skips unlock check if null)
	 * @return Pipe class if available and unlocked, nullptr otherwise
	 */
	UClass* GetPipeClassForTier(int32 Tier, bool bWithIndicator, AFGPlayerController* PlayerController = nullptr);
	
	/**
	 * Get belt recipe for a specific tier
	 * @param Tier Belt tier (1=Mk1, 2=Mk2, 3=Mk3, 4=Mk4, 5=Mk5, 6=Mk6)
	 * @return Belt recipe class if found, nullptr otherwise
	 */
	TSubclassOf<UFGRecipe> GetBeltRecipeForTier(int32 Tier);
	
	/** Get pipe recipe for a specific tier
	 * @param Tier Pipe tier (1=Mk1, 2=Mk2)
	 * @param bWithIndicator True for normal pipes, false for clean/no-indicator pipes
	 * @return Pipe recipe class if found, nullptr otherwise
	 */
	TSubclassOf<UFGRecipe> GetPipeRecipeForTier(int32 Tier, bool bWithIndicator);
	
	/** Get pipe class based on config (handles "Auto" mode and unlock validation)
	 * @param ConfigTier Configured tier (0=Auto, 1-2=specific tier)
	 * @param bWithIndicator true=Normal (with flow indicators), false=Clean (no indicators)
	 * @param PlayerController Player to check unlocks and determine auto tier
	 * @return Pipe class if available, nullptr if tier unavailable/locked (disables that pipe category)
	 */
	UClass* GetPipeClassFromConfig(int32 ConfigTier, bool bWithIndicator, AFGPlayerController* PlayerController);

	/** #405: resolve the single hypertube buildable class (Build_PipeHyper_C), unlock-gated. Hypertubes have
	 *  no tier/indicator, so this is the one-class analog of GetPipeClassFromConfig. Null if not unlocked. */
	UClass* GetHypertubeClassFromConfig(AFGPlayerController* PlayerController);

private:
	EAutoConnectSetting ResolveSelectableAutoConnectSetting(EAutoConnectSetting Setting);

	/** Load configuration from SML config system */
	void LoadConfiguration();

	/** Clean up state during world transitions and save loads */
	void CleanupStateForWorldTransition();

	/** Create and initialize HUD widgets */
	void InitializeWidgets();

	/** Ensure HUD binding is active (lazy initialization) */
	void EnsureHUDBinding();

	/** Clean up HUD widgets */
	void CleanupWidgets();

	/** Initialize hologram destruction callbacks for deterministic cleanup */
	void InitializeHologramCleanup();

	/** Handle actor destruction for automatic hologram registry cleanup */
	UFUNCTION()
	void OnActorDestroyed(AActor* DestroyedActor);

	/** Start periodic cleanup of dead hologram entries */
	void StartPeriodicCleanup();

	/** Stop periodic cleanup timer */
	void StopPeriodicCleanup();

	/** Perform periodic cleanup of dead hologram entries */
	UFUNCTION()
	void OnPeriodicCleanup();

	// ========================================
	// Hologram Creation Functions (Phase 4 Implementation)
	// ========================================
	
	/** Create a custom foundation hologram to replace a vanilla one */
	ASFFoundationHologram* CreateCustomFoundationHologram(AFGHologram* OriginalHologram);
	
	/** Create a custom factory hologram to replace a vanilla one */
	ASFFactoryHologram* CreateCustomFactoryHologram(AFGHologram* OriginalHologram);
	
	/** Create a custom logistics hologram to replace a vanilla one */
	ASFLogisticsHologram* CreateCustomLogisticsHologram(AFGHologram* OriginalHologram);
	
	/** Copy essential properties from original hologram to custom hologram */
	void CopyHologramProperties(AFGHologram* Source, AFGHologram* Destination);
	
	/** Replace original hologram with custom one in build gun system */
	bool ReplaceHologramInBuildGun(AFGHologram* OriginalHologram, AFGHologram* CustomHologram);

	// ========================================
	// Debug Tools
	// ========================================


	// ========================================
	// Stackable Pipe Support Deferred Build (Issue #220)
	// ========================================
	// Data extracted from pipe previews before hologram destruction
	// Used to build pipes when stackable pipe supports spawn
	
	/** Data structure for deferred stackable pipe build */
	struct FStackablePipeBuildData
	{
		FVector SourceHologramPosition;
		FVector TargetHologramPosition;
		TArray<FSplinePointData> SplineData;
		int32 PipeTier = 0;
	};
	
	/** Pending pipe build data extracted before hologram destruction */
	TArray<FStackablePipeBuildData> PendingStackablePipeBuildData;
	
	/** Hologram positions for matching to spawned actors */
	TArray<FVector> PendingStackablePipeHologramPositions;
	
	/** Parent position for sorting */
	FVector PendingStackablePipeParentPosition;
	
	/** Scale axis for sorting */
	FVector PendingStackablePipeScaleAxis;
	
	/** Whether we have pending stackable pipe build data */
	bool bStackablePipeBuildPending = false;
	
	/** Expected number of stackable pipe supports to spawn */
	int32 StackablePipeSupportExpectedCount = 0;
	
	/** Number of stackable pipe supports spawned so far */
	int32 StackablePipeSupportSpawnedCount = 0;

public:
	/** Cache hologram positions for deferred stackable pipe build (called from ProcessStackablePipelineSupports) */
	void CacheStackablePipeHologramPositions(const TArray<AFGHologram*>& AllSupports, AFGHologram* ParentHologram);
	
	/** Clear the stackable pipe build cache */
	void ClearStackablePipeBuildCache();

};
