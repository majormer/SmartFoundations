// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#pragma once
#include "CoreMinimal.h"
#include "Configuration/ConfigManager.h"
#include "Engine/Engine.h"
#include "Smart_ConfigStruct.generated.h"

/*
 * Mod Configuration Asset '/SmartFoundations/SmartFoundations/Config/Smart_Config' is now organized
 * into named sections (Belt / Pipe / Power Auto-Connect, Building Behavior, HUD, Arrows). In SML a
 * named config section maps to a NESTED struct field, so the menu's section layout is mirrored by
 * the sub-structs below and FSmart_ConfigStruct_Sections.
 *
 * The public FSmart_ConfigStruct remains FLAT and unchanged so existing consuming code is untouched.
 * GetActiveConfig() fills the nested sections struct from the config system and copies the values
 * down into the flat struct it returns. Fields that are not menu settings (AutoConnectMode,
 * PowerPoleMk1-4MaxConnections) are not part of any section and keep their flat defaults.
 */

// ── Section mirror sub-structs (field names must match the config asset's leaf keys) ──

USTRUCT(BlueprintType)
struct FSmart_BlueprintAutoConnectConfigSection {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadWrite) bool bBlueprintSeamAutoConnectEnabled{true};
};

USTRUCT(BlueprintType)
struct FSmart_AutoConnectBehaviorConfigSection {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadWrite) int32 NearbyLogisticsRange{25};
};

USTRUCT(BlueprintType)
struct FSmart_BeltConfigSection {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadWrite) bool bAutoConnectEnabled{};
    UPROPERTY(BlueprintReadWrite) bool bAutoConnectDistributors{};
    UPROPERTY(BlueprintReadWrite) int32 BeltLevelMain{};
    UPROPERTY(BlueprintReadWrite) int32 BeltLevelToBuilding{};
    UPROPERTY(BlueprintReadWrite) int32 BeltRoutingMode{};
    UPROPERTY(BlueprintReadWrite) int32 LiftUsageMode{};
    UPROPERTY(BlueprintReadWrite) bool bStackableBeltEnabled{true};
};

USTRUCT(BlueprintType)
struct FSmart_PipeConfigSection {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadWrite) bool bPipeAutoConnectEnabled{};
    UPROPERTY(BlueprintReadWrite) int32 PipeLevelMain{};
    UPROPERTY(BlueprintReadWrite) int32 PipeLevelToBuilding{};
    UPROPERTY(BlueprintReadWrite) int32 PipeRoutingMode{};
    UPROPERTY(BlueprintReadWrite) bool PipeIndicator{};
};

USTRUCT(BlueprintType)
struct FSmart_HypertubeConfigSection {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadWrite) bool bHypertubeAutoConnectEnabled{true};
    UPROPERTY(BlueprintReadWrite) int32 HypertubeRoutingMode{};
};

USTRUCT(BlueprintType)
struct FSmart_PowerConfigSection {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadWrite) bool bPowerAutoConnectEnabled{};
    UPROPERTY(BlueprintReadWrite) bool bScaleDaisyChainPower{true};
    UPROPERTY(BlueprintReadWrite) int32 PowerConnectMode{};
    UPROPERTY(BlueprintReadWrite) int32 PowerConnectRange{};
    UPROPERTY(BlueprintReadWrite) int32 PowerConnectReserved{1};
};

// [#217 / AV-FP fix] The dedicated FSmart_ScalingSettingsConfigSection USTRUCT was removed - its new
// reflection registration was the chunk that tipped BitDefender's Gen:Variant.Lazy ML heuristic. The
// four scroll-increment settings now live in FSmart_BuildingBehaviorConfigSection (an existing section,
// so no new USTRUCT is generated), which keeps the mod's aggregate config reflection under threshold.

USTRUCT(BlueprintType)
struct FSmart_BuildingBehaviorConfigSection {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadWrite) bool bBlueprintPlacementSafetyLimit{true};
    UPROPERTY(BlueprintReadWrite) bool bPreserveUpgradeDismantleGroups{true};
    UPROPERTY(BlueprintReadWrite) bool bExtendEnabled{true};
    UPROPERTY(BlueprintReadWrite) bool bExtendPowerEnabled{true};
    UPROPERTY(BlueprintReadWrite) bool bExtendDaisyChainPower{true};
    UPROPERTY(BlueprintReadWrite) bool bExtendDaisyChainPoleless{true};
    UPROPERTY(BlueprintReadWrite) bool bAutoHoldOnGridChange{true};  // [#279] default ON (restores pre-config behavior)
    UPROPERTY(BlueprintReadWrite) bool bApplyImmediately{};
    UPROPERTY(BlueprintReadWrite) bool bPlayerRelativeControls{};    // [#209] global; world-context scaling relative to facing (Panel stays absolute)
    UPROPERTY(BlueprintReadWrite) bool bToggleTransformModes{};      // [#482] tap-to-toggle (latch) transform modes for controller/accessibility; default OFF
    // [#217 / AV-FP fix] Scroll increments folded in here - no new USTRUCT, keeps config reflection under the AV threshold.
    UPROPERTY(BlueprintReadWrite) float SpacingIncrement{0.5f};
    UPROPERTY(BlueprintReadWrite) float BlueprintSpacingX{1.0f};
    UPROPERTY(BlueprintReadWrite) float BlueprintSpacingY{1.0f};
    UPROPERTY(BlueprintReadWrite) float BlueprintSpacingZ{1.0f};
    UPROPERTY(BlueprintReadWrite) float StepsIncrement{0.5f};
    UPROPERTY(BlueprintReadWrite) float StaggerIncrement{0.5f};
    UPROPERTY(BlueprintReadWrite) float RotationIncrement{5.0f};
};

USTRUCT(BlueprintType)
struct FSmart_HUDConfigSection {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadWrite) bool bShowHUD{};
    UPROPERTY(BlueprintReadWrite) float HUDScale{};
    UPROPERTY(BlueprintReadWrite) float HUDPositionX{0.02f};
    UPROPERTY(BlueprintReadWrite) float HUDPositionY{0.25f};
    UPROPERTY(BlueprintReadWrite) int32 HUDTheme{};
};

USTRUCT(BlueprintType)
struct FSmart_ArrowsConfigSection {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadWrite) bool bShowArrows{};
    UPROPERTY(BlueprintReadWrite) bool bShowArrowOrbit{true};
    UPROPERTY(BlueprintReadWrite) bool bShowArrowLabels{true};
};

/* Nested struct whose field names match the config asset's section keys. Used only to fill from
 * the config system; values are copied into the flat FSmart_ConfigStruct below. */
USTRUCT(BlueprintType)
struct FSmart_ConfigStruct_Sections {
    GENERATED_BODY()
    UPROPERTY(BlueprintReadWrite) FSmart_BeltConfigSection BeltAutoConnect;
    UPROPERTY(BlueprintReadWrite) FSmart_PipeConfigSection PipeAutoConnect;
    UPROPERTY(BlueprintReadWrite) FSmart_HypertubeConfigSection HypertubeAutoConnect;
    UPROPERTY(BlueprintReadWrite) FSmart_PowerConfigSection PowerAutoConnect;
    UPROPERTY(BlueprintReadWrite) FSmart_BlueprintAutoConnectConfigSection BlueprintAutoConnect;
    UPROPERTY(BlueprintReadWrite) FSmart_AutoConnectBehaviorConfigSection AutoConnectBehavior;
    // [#217 / AV-FP fix] ScalingSettings section member removed; scroll increments live in BuildingBehavior.
    UPROPERTY(BlueprintReadWrite) FSmart_BuildingBehaviorConfigSection BuildingBehavior;
    UPROPERTY(BlueprintReadWrite) FSmart_HUDConfigSection HUD;
    UPROPERTY(BlueprintReadWrite) FSmart_ArrowsConfigSection Arrows;
};

/* Struct generated from Mod Configuration Asset '/SmartFoundations/SmartFoundations/Config/Smart_Config' */
/* Property order matches Blueprint config UI (grouped by feature, usage-frequency top-to-bottom) */
USTRUCT(BlueprintType)
struct FSmart_ConfigStruct {
    GENERATED_BODY()
public:

    // ── Blueprint Auto-Connect ──

    UPROPERTY(BlueprintReadWrite)
    bool bBlueprintSeamAutoConnectEnabled{true};

    UPROPERTY(BlueprintReadWrite)
    int32 NearbyLogisticsRange{25};

    // ── Belt Auto-Connect ──

    UPROPERTY(BlueprintReadWrite)
    bool bAutoConnectEnabled{};

    UPROPERTY(BlueprintReadWrite)
    bool bAutoConnectDistributors{};

    UPROPERTY(BlueprintReadWrite)
    int32 AutoConnectMode{};

    UPROPERTY(BlueprintReadWrite)
    int32 BeltLevelMain{};

    UPROPERTY(BlueprintReadWrite)
    int32 BeltLevelToBuilding{};

    // Belt routing mode: 0=Default, 1=Curve, 2=Straight
    UPROPERTY(BlueprintReadWrite)
    int32 BeltRoutingMode{};

    // 0=Belts Only, 1=Lift at Distributor, 2=Lift at Building
    UPROPERTY(BlueprintReadWrite)
    int32 LiftUsageMode{};

    UPROPERTY(BlueprintReadWrite)
    bool bStackableBeltEnabled{true};

    UPROPERTY(BlueprintReadWrite)
    bool bPreserveUpgradeDismantleGroups{true};

    // ── Pipe Auto-Connect ──

    UPROPERTY(BlueprintReadWrite)
    bool bPipeAutoConnectEnabled{};

    UPROPERTY(BlueprintReadWrite)
    int32 PipeLevelMain{};

    UPROPERTY(BlueprintReadWrite)
    int32 PipeLevelToBuilding{};

    // Pipe routing mode: 0=Auto, 1=Auto2D, 2=Straight, 3=Curve, 4=Noodle, 5=HorizontalToVertical
    UPROPERTY(BlueprintReadWrite)
    int32 PipeRoutingMode{};

    UPROPERTY(BlueprintReadWrite)
    bool PipeIndicator{};

    // ── Hypertube Auto-Connect ──

    UPROPERTY(BlueprintReadWrite)
    bool bHypertubeAutoConnectEnabled{true};

    // Hypertube routing mode: 0=Auto, 1=Auto2D, 2=Straight, 3=Curve, 4=Noodle, 5=HorizontalToVertical
    UPROPERTY(BlueprintReadWrite)
    int32 HypertubeRoutingMode{};

    // ── Power Auto-Connect ──

    UPROPERTY(BlueprintReadWrite)
    bool bPowerAutoConnectEnabled{};

    // Scale daisy-chain power: when scaling factories/generators and Upgraded Power Connectors is
    // unlocked, wire adjacent grid cells building-to-building along local X (Issue #487).
    UPROPERTY(BlueprintReadWrite)
    bool bScaleDaisyChainPower{true};

    UPROPERTY(BlueprintReadWrite)
    int32 PowerConnectMode{};

    UPROPERTY(BlueprintReadWrite)
    int32 PowerConnectRange{};

    UPROPERTY(BlueprintReadWrite)
    int32 PowerConnectReserved{1};

    UPROPERTY(BlueprintReadWrite)
    int32 PowerPoleMk1MaxConnections{};

    UPROPERTY(BlueprintReadWrite)
    int32 PowerPoleMk2MaxConnections{};

    UPROPERTY(BlueprintReadWrite)
    int32 PowerPoleMk3MaxConnections{};

    UPROPERTY(BlueprintReadWrite)
    int32 PowerPoleMk4MaxConnections{};

    // ── Extend ──

    // Extend feature enabled (Issue #257) - persistent toggle from settings menu
    UPROPERTY(BlueprintReadWrite)
    bool bExtendEnabled{true};

    // Power Extend: include power poles when using Extend feature (Issue #229)
    UPROPERTY(BlueprintReadWrite)
    bool bExtendPowerEnabled{true};

    // Extend daisy-chain power: chain building-to-building power along the lane when the
    // Upgraded Power Connectors upgrade is unlocked (Issue #344)
    UPROPERTY(BlueprintReadWrite)
    bool bExtendDaisyChainPower{true};

    // Extend daisy-chain on pole-less sources: when the source building has no power pole and no
    // existing daisy link (starting a fresh manifold), wire the new buildings together via daisy
    // chain. Sources already daisy-chained are always continued regardless of this flag (Issue #344)
    UPROPERTY(BlueprintReadWrite)
    bool bExtendDaisyChainPoleless{true};

    // ── Scaling ──

    // Local placing-client safeguard only; never changes authority's other validation.
    UPROPERTY(BlueprintReadWrite)
    bool bBlueprintPlacementSafetyLimit{true};

    // Auto-Hold: automatically lock hologram position after any grid modification (Issue #273)
    // Unlike Scaled Extend, this lock can be manually released by pressing the vanilla Hold key
    // [#279] default ON - restores the pre-config-option behavior the feature replaced
    UPROPERTY(BlueprintReadWrite)
    bool bAutoHoldOnGridChange{true};

    // ── Smart Panel ──

    // Apply settings immediately without clicking Apply button
    UPROPERTY(BlueprintReadWrite)
    bool bApplyImmediately{};

    // [#209] Player Relative Controls: while building in the world, scaling and the other
    // transforms resolve relative to the direction you're facing (the Smart Panel, being a
    // frozen UI, always stays absolute X/Y/Z). Global setting, default OFF (opt-in).
    UPROPERTY(BlueprintReadWrite)
    bool bPlayerRelativeControls{};

    // [#482] Tap-to-toggle (latching) transform modes: tap a transform key (Spacing/Steps/
    // Stagger/Rotation, or U on a factory) to latch the mode on; tap again to release; tap a
    // different one to switch. For controller/Steam Input radial menus and accessibility -
    // those send momentary taps and cannot hold a key. Default OFF (opt-in): when off, the
    // hold-to-activate behavior is untouched. Read live at the input event.
    UPROPERTY(BlueprintReadWrite)
    bool bToggleTransformModes{};

    // ── Scaling Settings (#217 scroll increments) ──
    // How much each mouse-wheel notch changes a transform. Distance settings are METERS (converted
    // to cm at read); rotation is DEGREES. These drive the grid AND (shared 1:1) Extend, Restore,
    // and Smart Walking. Defaults preserve the previous hardcoded grid behavior (0.5 m / 5°).
    // Filled from the config asset's "BuildingBehavior" section [#217 / AV-FP fix: folded, was ScalingSettings].
    UPROPERTY(BlueprintReadWrite)
    float SpacingIncrement{0.5f};

    UPROPERTY(BlueprintReadWrite)
    float BlueprintSpacingX{1.0f};
    UPROPERTY(BlueprintReadWrite)
    float BlueprintSpacingY{1.0f};
    UPROPERTY(BlueprintReadWrite)
    float BlueprintSpacingZ{1.0f};

    UPROPERTY(BlueprintReadWrite)
    float StepsIncrement{0.5f};

    UPROPERTY(BlueprintReadWrite)
    float StaggerIncrement{0.5f};

    UPROPERTY(BlueprintReadWrite)
    float RotationIncrement{5.0f};

    // ── HUD (set and forget) ──

    UPROPERTY(BlueprintReadWrite)
    bool bShowHUD{};

    UPROPERTY(BlueprintReadWrite)
    float HUDScale{};

    // HUD Position (0.0-1.0 normalized screen coordinates) - Issue #175
    UPROPERTY(BlueprintReadWrite)
    float HUDPositionX{0.02f};  // Default: 2% from left edge

    UPROPERTY(BlueprintReadWrite)
    float HUDPositionY{0.25f};  // Default: 25% from top edge

    // HUD color theme: 0=Default (FICSIT Orange), 1=Dark, 2=Classic, 3=High Contrast, 4=Minimal, 5=Monochrome
    UPROPERTY(BlueprintReadWrite)
    int32 HUDTheme{};

    // ── Arrows (set and forget) ──

    UPROPERTY(BlueprintReadWrite)
    bool bShowArrows{};

    // Enable animated orbiting of directional arrows around the hologram
    UPROPERTY(BlueprintReadWrite)
    bool bShowArrowOrbit{true};

    // Show X/Y/Z text labels on directional arrows
    UPROPERTY(BlueprintReadWrite)
    bool bShowArrowLabels{true};

    /* Retrieves active configuration value and returns object of this struct containing it.
     * The config asset is organized into sections, so we fill the nested sections struct and copy
     * the values into this flat struct (keeping all existing consumers unchanged). */
    static FSmart_ConfigStruct GetActiveConfig(UObject* WorldContext) {
        FSmart_ConfigStruct_Sections Sections{};
        FConfigId ConfigId{"SmartFoundations", ""};
        // Null-guard the whole chain: during world teardown / engine PreExit the GameInstance's
        // subsystems (incl. UConfigManager) are already deinitialized while subsystem Deinitialize
        // code can still run display/cleanup paths that read config. Returning defaults there is
        // correct; dereferencing was an exit crash (EXCEPTION_ACCESS_VIOLATION in
        // FillConfigurationStruct via USFSubsystem::Deinitialize -> UpdateCounterDisplay, 2026-07-09).
        if (const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr) {
            if (UGameInstance* GameInstance = World->GetGameInstance()) {
                if (UConfigManager* ConfigManager = GameInstance->GetSubsystem<UConfigManager>()) {
                    ConfigManager->FillConfigurationStruct(ConfigId, FDynamicStructInfo{FSmart_ConfigStruct_Sections::StaticStruct(), &Sections});
                }
            }
        }

        return FromSections(Sections);
    }

    static FSmart_ConfigStruct FromSections(const FSmart_ConfigStruct_Sections& Sections) {
        FSmart_ConfigStruct ConfigStruct{};
        // Blueprint Auto-Connect
        ConfigStruct.bBlueprintSeamAutoConnectEnabled = Sections.BlueprintAutoConnect.bBlueprintSeamAutoConnectEnabled;
        ConfigStruct.bBlueprintPlacementSafetyLimit = Sections.BuildingBehavior.bBlueprintPlacementSafetyLimit;

        // Auto-Connect Behavior
        ConfigStruct.NearbyLogisticsRange = Sections.AutoConnectBehavior.NearbyLogisticsRange;

        // Belt Auto-Connect
        ConfigStruct.bAutoConnectEnabled      = Sections.BeltAutoConnect.bAutoConnectEnabled;
        ConfigStruct.bAutoConnectDistributors = Sections.BeltAutoConnect.bAutoConnectDistributors;
        ConfigStruct.BeltLevelMain            = Sections.BeltAutoConnect.BeltLevelMain;
        ConfigStruct.BeltLevelToBuilding      = Sections.BeltAutoConnect.BeltLevelToBuilding;
        ConfigStruct.BeltRoutingMode          = Sections.BeltAutoConnect.BeltRoutingMode;
        ConfigStruct.LiftUsageMode = FMath::Clamp(Sections.BeltAutoConnect.LiftUsageMode, 0, 2);
        ConfigStruct.bStackableBeltEnabled    = Sections.BeltAutoConnect.bStackableBeltEnabled;

        // Pipe Auto-Connect
        ConfigStruct.bPipeAutoConnectEnabled  = Sections.PipeAutoConnect.bPipeAutoConnectEnabled;
        ConfigStruct.PipeLevelMain            = Sections.PipeAutoConnect.PipeLevelMain;
        ConfigStruct.PipeLevelToBuilding      = Sections.PipeAutoConnect.PipeLevelToBuilding;
        ConfigStruct.PipeRoutingMode          = Sections.PipeAutoConnect.PipeRoutingMode;
        ConfigStruct.PipeIndicator            = Sections.PipeAutoConnect.PipeIndicator;

        // Hypertube Auto-Connect
        ConfigStruct.bHypertubeAutoConnectEnabled = Sections.HypertubeAutoConnect.bHypertubeAutoConnectEnabled;
        ConfigStruct.HypertubeRoutingMode         = Sections.HypertubeAutoConnect.HypertubeRoutingMode;

        // Power Auto-Connect
        ConfigStruct.bPowerAutoConnectEnabled = Sections.PowerAutoConnect.bPowerAutoConnectEnabled;
        ConfigStruct.bScaleDaisyChainPower    = Sections.PowerAutoConnect.bScaleDaisyChainPower;
        ConfigStruct.PowerConnectMode         = Sections.PowerAutoConnect.PowerConnectMode;
        ConfigStruct.PowerConnectRange        = Sections.PowerAutoConnect.PowerConnectRange;
        ConfigStruct.PowerConnectReserved     = Sections.PowerAutoConnect.PowerConnectReserved;

        // Scaling Settings (#217 scroll increments) - filled from the BuildingBehavior section [AV-FP fix].
        ConfigStruct.SpacingIncrement         = Sections.BuildingBehavior.SpacingIncrement;
        ConfigStruct.BlueprintSpacingX        = Sections.BuildingBehavior.BlueprintSpacingX;
        ConfigStruct.BlueprintSpacingY        = Sections.BuildingBehavior.BlueprintSpacingY;
        ConfigStruct.BlueprintSpacingZ        = Sections.BuildingBehavior.BlueprintSpacingZ;
        ConfigStruct.StepsIncrement           = Sections.BuildingBehavior.StepsIncrement;
        ConfigStruct.StaggerIncrement         = Sections.BuildingBehavior.StaggerIncrement;
        ConfigStruct.RotationIncrement        = Sections.BuildingBehavior.RotationIncrement;

        // Building Behavior (Extend + Scaling + Smart Panel)
        ConfigStruct.bPreserveUpgradeDismantleGroups = Sections.BuildingBehavior.bPreserveUpgradeDismantleGroups;
        ConfigStruct.bExtendEnabled           = Sections.BuildingBehavior.bExtendEnabled;
        ConfigStruct.bExtendPowerEnabled      = Sections.BuildingBehavior.bExtendPowerEnabled;
        ConfigStruct.bExtendDaisyChainPower   = Sections.BuildingBehavior.bExtendDaisyChainPower;
        ConfigStruct.bExtendDaisyChainPoleless = Sections.BuildingBehavior.bExtendDaisyChainPoleless;
        ConfigStruct.bAutoHoldOnGridChange    = Sections.BuildingBehavior.bAutoHoldOnGridChange;
        ConfigStruct.bApplyImmediately        = Sections.BuildingBehavior.bApplyImmediately;
        ConfigStruct.bPlayerRelativeControls  = Sections.BuildingBehavior.bPlayerRelativeControls;
        ConfigStruct.bToggleTransformModes    = Sections.BuildingBehavior.bToggleTransformModes;  // [#482]

        // HUD
        ConfigStruct.bShowHUD                 = Sections.HUD.bShowHUD;
        ConfigStruct.HUDScale                 = Sections.HUD.HUDScale;
        ConfigStruct.HUDPositionX             = Sections.HUD.HUDPositionX;
        ConfigStruct.HUDPositionY             = Sections.HUD.HUDPositionY;
        ConfigStruct.HUDTheme                 = Sections.HUD.HUDTheme;

        // Arrows
        ConfigStruct.bShowArrows              = Sections.Arrows.bShowArrows;
        ConfigStruct.bShowArrowOrbit          = Sections.Arrows.bShowArrowOrbit;
        ConfigStruct.bShowArrowLabels         = Sections.Arrows.bShowArrowLabels;

        // AutoConnectMode and PowerPoleMk1-4MaxConnections are not menu settings; they keep the
        // flat struct defaults above (this matches prior behavior, where they were never config-filled).
        return ConfigStruct;
    }
};
