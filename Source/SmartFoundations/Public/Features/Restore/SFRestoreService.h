// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

/**
 * SFRestoreService - Smart Restore Enhanced Service
 *
 * Named preset system that captures and restores Smart Panel configuration.
 * Handles capture, apply, JSON persistence, compact string export/import,
 * and integration with Extend topology for "Import from Last Extend".
 *
 * Architecture:
 * - Reads from USFSubsystem (CounterState, ActiveRecipe, AutoConnectRuntimeSettings)
 * - Writes to USFSubsystem (UpdateCounterState, SetBuildGunRecipe, etc.)
 * - JSON file storage at {GameUserDir}/SmartFoundations/Presets/
 * - Compact sharing via SR1:<base64> format
 *
 * GUI wiring (Smart Panel dropdown, capture checklist dialog) is separate —
 * this service provides the backend that the UI calls into.
 */

#pragma once

#include "CoreMinimal.h"
#include "UObject/NoExportTypes.h"
#include "Features/Restore/SFRestoreTypes.h"
#include "Equipment/FGBuildGun.h"
#include "TimerManager.h"
#include "SFRestoreService.generated.h"

class USFSubsystem;
struct FSFCounterState;

UCLASS()
class SMARTFOUNDATIONS_API USFRestoreService : public UObject
{
	GENERATED_BODY()

public:
	/** Initialize with owning subsystem reference */
	void Initialize(USFSubsystem* InSubsystem);

	// ==================== Capture ====================

	/**
	 * Capture the current Smart Panel state into a new preset.
	 * Reads grid, spacing, steps, stagger, rotation from CounterState,
	 * recipe from the recipe management service, and auto-connect from
	 * the runtime settings. Only populates fields whose CaptureFlag is true.
	 *
	 * @param Name          User-defined preset name
	 * @param CaptureFlags  Which field groups to include
	 * @return The captured preset (not yet persisted — call SavePreset to store)
	 */
	UFUNCTION(BlueprintCallable, Category = "Smart|Restore")
	FSFRestorePreset CaptureCurrentState(
		const FString& Name,
		const FSFRestoreCaptureFlags& CaptureFlags) const;

	/**
	 * #427 flush-then-capture: capture with an explicit counter-state snapshot instead of the
	 * committed subsystem state. The Smart Panel is apply-on-commit, so typed-but-unapplied
	 * spinbox values haven't reached GetCounterState() yet - the widget parses its inputs into
	 * a state and passes it here, so Save records what's ON SCREEN (no side effects, no grid
	 * regeneration). Everything else (recipes, auto-connect, topology) reads live as usual.
	 * (Not a CaptureCurrentState overload: UHT forbids overloading a UFUNCTION name.)
	 */
	FSFRestorePreset CapturePanelState(
		const FString& Name,
		const FSFRestoreCaptureFlags& CaptureFlags,
		const FSFCounterState& OverrideCounterState) const;

	// ==================== Apply ====================

	/**
	 * Apply a preset to the current Smart Panel state.
	 * Auto-switches the build gun to the preset's building class (for Modules this IS the
	 * auto-equip: the manifold previews immediately around the equipped source building).
	 * Fields whose CaptureFlag was false when saved are left untouched.
	 *
	 * @param Preset  The preset to apply
	 * @param bIncludeCounterState  When false, the counter state (grid/transforms) is NOT pushed
	 *        into the subsystem - #427 Grid Preset apply populates the PANEL instead and lets the
	 *        panel's own apply path commit (honoring Apply Immediately). Module apply passes true:
	 *        the replay session seeds its scalable size from the preset's counters.
	 * @return true if the preset was applied successfully, false if the
	 *         building class is unavailable or recipe lookup failed
	 */
	UFUNCTION(BlueprintCallable, Category = "Smart|Restore")
	bool ApplyPreset(const FSFRestorePreset& Preset, bool bIncludeCounterState = true);

	// ==================== Persistence (JSON) ====================

	/** Create a new named preset. An occupied filename is always refused. */
	UFUNCTION(BlueprintCallable, Category = "Smart|Restore")
	bool SavePreset(const FSFRestorePreset& Preset);

	/** Identify the existing preset before asking the player to replace it. */
	UFUNCTION(BlueprintCallable, Category = "Smart|Restore")
	bool GetPresetOverwriteToken(const FSFRestorePreset& Preset, FString& OutToken) const;

	/** Replace only the same, unchanged preset for which the player confirmed overwrite. */
	UFUNCTION(BlueprintCallable, Category = "Smart|Restore")
	bool ReplaceConfirmedPreset(const FSFRestorePreset& Preset, const FString& ExpectedToken);

	/** Delete a preset by name. Returns true if the file was removed. */
	UFUNCTION(BlueprintCallable, Category = "Smart|Restore")
	bool DeletePreset(const FString& Name);

	/** Load all presets from disk. */
	UFUNCTION(BlueprintCallable, Category = "Smart|Restore")
	TArray<FSFRestorePreset> LoadAllPresets() const;

	/** Load a single preset by name. Returns default preset if not found. */
	UFUNCTION(BlueprintCallable, Category = "Smart|Restore")
	FSFRestorePreset LoadPreset(const FString& Name, bool& bOutFound) const;

	/** Get the list of all saved preset names (without loading full data). */
	UFUNCTION(BlueprintCallable, Category = "Smart|Restore")
	TArray<FString> GetPresetNames() const;

	/** Check if a preset with this name already exists on disk. */
	UFUNCTION(BlueprintCallable, Category = "Smart|Restore")
	bool PresetExists(const FString& Name) const;

	// ==================== Export / Import (compact string) ====================

	/**
	 * Export a preset to a compact clipboard-friendly string.
	 * Format: SR1:<base64-encoded-json>
	 */
	UFUNCTION(BlueprintCallable, Category = "Smart|Restore")
	FString ExportToString(const FSFRestorePreset& Preset) const;

	/**
	 * Import a preset from a compact string.
	 * @param Encoded  The SR1:... string
	 * @param bOutSuccess  Set to true if import succeeded
	 * @return The imported preset (only valid if bOutSuccess is true)
	 */
	UFUNCTION(BlueprintCallable, Category = "Smart|Restore")
	FSFRestorePreset ImportFromString(const FString& Encoded, bool& bOutSuccess) const;

	// ==================== Extend Integration ====================

	/**
	 * Check if the last Extend topology is available for import.
	 * @return true if GetCurrentTopology().bIsValid on the Extend service
	 */
	UFUNCTION(BlueprintCallable, Category = "Smart|Restore")
	bool IsLastExtendAvailable() const;

	/**
	 * Import from the last Extend topology.
	 * Pre-populates BuildingClassName from the source factory and recipe
	 * from the source factory's current production recipe.
	 * Grid/transform fields come from the current CounterState.
	 *
	 * @param Name          Preset name for the imported preset
	 * @param CaptureFlags  Which field groups to include
	 * @param bOutSuccess   Set to true if import succeeded
	 * @return The preset (only valid if bOutSuccess is true)
	 */
	UFUNCTION(BlueprintCallable, Category = "Smart|Restore")
	FSFRestorePreset ImportFromLastExtend(
		const FString& Name,
		const FSFRestoreCaptureFlags& CaptureFlags,
		bool& bOutSuccess) const;

	bool IsRestoreSessionActive() const { return bRestoreSessionActive; }
	const FString& GetActiveRestorePresetName() const { return ActiveRestorePresetName; }
	void ClearActiveRestoreSession(const TCHAR* Reason);

	/** Native equip/recipe entry is not a user exit from an already active build session. */
	bool IsAwaitingBuildState(const AFGBuildGun* BuildGun) const;
	virtual void BeginDestroy() override;

	/** Validate that all preset recipes/buildables are unlocked in the current game state.
	 *  Public since #427: the Restore UI's details panes show availability ("Requires X") and
	 *  disable Apply from the same check that gates the apply itself. */
	bool ValidatePresetUnlocks(const FSFRestorePreset& Preset, FString& OutFailureReason) const;

	// === [#473] Recently-used restores (session-only) ===

	/** Step the recently-applied preset list while U is held: +1 = older (Num9), -1 = newer
	 *  (Num3). Wraps both ways; the first step of a hold arms the MOST RECENT entry. Arming works
	 *  exactly like panel-Apply (build-gun switch, values, module replay) - the click still
	 *  places. Entries that were deleted or fail to arm are SILENTLY dropped from the list and the
	 *  step continues in the same direction (maintainer decision, 2026-07-09). */
	void CycleRecentPreset(int32 Direction);

	/** The U-hold ended. The list order is frozen while a hold walks it (alt-tab semantics - a
	 *  stable walk needs a stable order); this commits the last gesture-armed preset's recency to
	 *  the front and resets the cursor. */
	void OnRecentCycleHoldReleased();

private:
	friend class FSFExtendPowerPersistenceTest;
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FSFPresetFileFixture;
	FString PresetsDirOverride;
#endif
	TWeakObjectPtr<USFSubsystem> Subsystem;
	bool bRestoreSessionActive = false;
	FString ActiveRestorePresetName;
	TWeakObjectPtr<AFGBuildGun> RestoreBuildGun;
	bool bAwaitingBuildState = false;
	FTimerHandle RestoreReplayTimer;

	UFUNCTION()
	void OnRestoreBuildGunStateChanged(EBuildGunState NewState);

	// [#473] Session-only MRU of successfully applied preset names (newest first, unique, cap 8).
	// Deliberately NOT persisted and NOT a setting - nothing survives a game restart.
	TArray<FString> RecentPresetNames;
	int32 RecentCycleIndex = INDEX_NONE;   // cursor during a U-hold walk; INDEX_NONE = not walking
	FString PendingRecentArmName;          // gesture-armed; recency commits on U release
	bool bGestureApplyInProgress = false;  // keeps ApplyPreset from reordering mid-walk
	static constexpr int32 MaxRecentPresets = 8;
	void RecordRecentPreset(const FString& Name);

	/** Get or create the preset storage directory */
	FString GetPresetsDir() const;

	/** Serialize a preset to a JSON object */
	TSharedPtr<FJsonObject> PresetToJson(const FSFRestorePreset& Preset) const;

	/** Deserialize a preset from a JSON object */
	bool JsonToPreset(const TSharedPtr<FJsonObject>& JsonObj, FSFRestorePreset& OutPreset) const;

	/** Sanitize a preset name for use as a filename (alphanumeric + underscore) */
	FString SanitizeFileName(const FString& Name) const;

	/** Get the full file path for a preset by name */
	FString GetPresetFilePath(const FString& Name) const;

	bool ReadOverwriteTarget(const FSFRestorePreset& Preset, FSFRestorePreset& OutExisting, FString& OutToken) const;
	bool WritePreset(const FSFRestorePreset& Preset, const FString* ExpectedToken);

	void ReplayExtendTopologyWhenHologramReady(TSharedRef<const FSFRestorePreset> Preset, uint64 ExpectedSerial,
        TWeakObjectPtr<UWorld> ExpectedWorld, TWeakObjectPtr<AFGHologram> LastAttemptedRoot,
        TWeakObjectPtr<AFGHologram> SettlingRoot, int32 SettleTicksRemaining);

	/** [#473] Grid-preset arm from the recents gesture: the captured VALUES can't land
	 *  synchronously - ApplyPreset's build-gun switch spawns the new hologram over the next
	 *  ticks and its registration resets per-build state; ApplyPreset also never regenerates
	 *  the child grid (the panel's own Apply does that). Mirrors the module replay's
	 *  retry/settle deferral, then commits counter state + AC settings + regenerates.
	 *  ExpectedSerial guards staleness: the deferral aborts only when a NEWER arm superseded it.
	 *  (It must NOT key on ActiveRestorePresetName - registration-time cleanup of a previous
	 *  module session legitimately empties that name, which is exactly the module->grid-preset
	 *  cycle path.) */
	void ApplyPresetValuesWhenHologramReady(TSharedRef<const FSFRestorePreset> Preset, uint64 ExpectedSerial, int32 AttemptsRemaining, int32 SettleTicksRemaining);

	/** [#473] Bumped by every ApplyPreset - any newer arm supersedes pending value-deferrals. */
	uint64 ArmSerial = 0;
};
