// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#pragma once

#include "CoreMinimal.h"
#include "UI/FGInteractWidget.h"
#include "Components/CanvasPanel.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Components/Border.h"
#include "Components/VerticalBox.h"
#include "Components/HorizontalBox.h"
#include "Components/EditableTextBox.h"
#include "Components/SpinBox.h"
#include "Components/ComboBoxString.h"
#include "Components/Image.h"
#include "Components/CheckBox.h"
#include "Components/SizeBox.h"
#include "Input/Reply.h"
#include "Input/Events.h"
#include "HUD/SFHUDTypes.h"
#include "Features/Restore/SFRestoreTypes.h"
#include "SmartSettingsFormWidget.generated.h"

// Forward declarations
class USFSubsystem;
class AFGHologram;
class UCanvasPanelSlot;
class UWidgetSwitcher;
struct FSFCloneTopology;

/**
 * Smart! Settings Form Widget
 * Provides visual interface for adjusting Smart! settings
 * 
 * Uses UFGInteractWidget as base class (correct Satisfactory pattern):
 * - Displayed via CreateWidget + AddToViewport
 * - UI components bound via BindWidget from Blueprint
 * - Populates values from CounterState on open
 */
UCLASS(BlueprintType, Blueprintable)
class SMARTFOUNDATIONS_API USmartSettingsFormWidget : public UFGInteractWidget
{
    GENERATED_BODY()
    friend class FSFTabbedRestoreDraftsTest;
    friend class FSFPresetOverwriteWorkflowTest;
    friend class FSFPresetImportWorkflowTest;
    friend class FSFInterfaceOwnershipTest;
    friend class FSFPanelToggleCloseTest;
    friend class FSFExtendPanelWorkflowTest;
    friend class FSFScalingSpacingControlsTest;
    friend class FSFPipeControlUnlocksTest;

public:
    // Called by subsystem to populate form with current values
    void PopulateFromCounterState(USFSubsystem* Subsystem);
    
    // Called by subsystem when toggle key pressed while form is open
    // Reverts unapplied changes and closes the form
    void CancelAndClose();
    void ShowRestorePanel(bool bShow);
    void ShowExtendPanel(bool bShow);
    void CancelExtendSourceSelection();
    void RefreshExtendPanel();
    bool IsExtendPanelShown() const { return bShowingExtendPanel; }
    bool IsForCurrentHologram() const;
    bool HasPendingPresetLoad() const { return PendingPanelPreset.IsValid(); }
    bool HasPendingConfirmation() const { return bWaitingForConfirmation; }

private:
    bool bShowingExtendPanel = false;
    bool bSelectingExtendSource = false;
    UPROPERTY(Transient) TObjectPtr<UVerticalBox> ExtendControls;
    UPROPERTY(Transient) TObjectPtr<UBorder> ExtendPickLayer;
    UPROPERTY(Transient) TObjectPtr<UTextBlock> ExtendSourceSummary;
    UPROPERTY(Transient) TObjectPtr<UTextBlock> ExtendSourceStatus;
    UPROPERTY(Transient) TObjectPtr<UTextBlock> ExtendSelectLabel;
    void BuildExtendControls(UVerticalBox* Body);
    void AcceptExtendSource(class AFGBuildable* Source);
    class AFGBuildable* ResolveExtendSource(const FVector2D& Position);
    void UpdateExtendHover(const FVector2D& Position);
    void ClearExtendHover();
    TWeakObjectPtr<class AFGBuildable> ExtendHoveredSource;
    UFUNCTION() void OnSelectExtendSource();
    UFUNCTION() void OnExtendDirection();
    virtual FReply NativeOnPreviewMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
    TWeakObjectPtr<AFGHologram> PlacementContext;
    FText SuspendedModuleName;
    bool bModuleNameShowsUnavailable = false;
    UPROPERTY(Transient) TObjectPtr<UWidgetSwitcher> TaskContentSwitcher;
    UPROPERTY(Transient) TObjectPtr<UWidget> PlacementFooter;
    UPROPERTY(Transient) TObjectPtr<UWidget> PlacementFooterRule;
    UPROPERTY(Transient) TObjectPtr<UWidget> FamilySectionHeading;
    UPROPERTY(Transient) TObjectPtr<UWidget> WallSectionHeading;
    void RefreshContextControls();
public:

protected:
    // Core UI Components (bound from Blueprint)
    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UBorder> BackgroundPanel;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UTextBlock> TitleText;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UVerticalBox> ContentContainer;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<UButton> CloseButton;

    // SpinBox inputs (bound from Blueprint) - BindWidgetOptional for graceful fallback
    // Grid inputs: integer values, min 1, delta 1
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USpinBox> GridXInput;
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USizeBox> GridXInputSizeBox;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USpinBox> GridYInput;
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USizeBox> GridYInputSizeBox;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USpinBox> GridZInput;
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USizeBox> GridZInputSizeBox;

    // Grid direction toggle buttons (+ or - direction per axis)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> GridXDirToggle;
    
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> GridYDirToggle;
    
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> GridZDirToggle;
    
    // Direction toggle button labels (show "+" or "-")
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> GridXDirLabel;
    
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> GridYDirLabel;
    
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> GridZDirLabel;
    
    // === Grid Total Display & Warning ===
    
    // Grid total display (shows "Grid Total: X objects")
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> GridTotalText;
    
    // Grid warning text (shows warning message for large grids)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> GridWarningText;

    // Spacing inputs: float values in meters, min 0, delta 0.5
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USpinBox> SpacingXInput;
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USizeBox> SpacingXInputSizeBox;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USpinBox> SpacingYInput;
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USizeBox> SpacingYInputSizeBox;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USpinBox> SpacingZInput;
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USizeBox> SpacingZInputSizeBox;

    // Steps inputs: float values in meters, min 0, delta 0.5
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USpinBox> StepsXInput;
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USizeBox> StepsXInputSizeBox;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USpinBox> StepsYInput;
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USizeBox> StepsYInputSizeBox;

    // Stagger inputs: float values in meters, min 0, delta 0.5
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USpinBox> StaggerXInput;
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USizeBox> StaggerXInputSizeBox;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USpinBox> StaggerYInput;
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USizeBox> StaggerYInputSizeBox;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USpinBox> StaggerZXInput;
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USizeBox> StaggerZXInputSizeBox;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USpinBox> StaggerZYInput;
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USizeBox> StaggerZYInputSizeBox;

    // Rotation inputs: float values in degrees, min -180, max 180, delta 1.
    // Rotation is always yaw (around Z); the combo below selects the PROGRESSION axis (#372).
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USpinBox> RotationZInput;
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USizeBox> RotationZInputSizeBox;

    // [#372] Rotation progression axis selector: "X" (yaw builds up along the run) or "Y" (rows fan out).
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> RotationAxisComboBox;

    // Apply button (bound from Blueprint)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<class UButton> ApplyBtn;
    
    // Issue #165: Reset button - zeros spacing, steps, stagger, and rotation (not grid counters)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<class UButton> ResetBtn;

    // #356 Smart Walking: enters Walk mode on the held buildable and closes the panel so you can steer the run.
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<class UButton> WalkPathButton;
    
    // Apply Immediately checkbox (near Apply button)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCheckBox> ApplyImmediatelyCheckBox;

    // Contextual section headers and summaries (optional)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> AutoConnectHeaderText;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> AutoConnectSummaryText;
    
    // === Belt Auto-Connect Controls ===
    
    // Container for belt auto-connect controls (visibility toggled based on hologram type)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UVerticalBox> BeltAutoConnectContainer;
    
    // Belt auto-connect enabled checkbox
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCheckBox> BeltEnabledCheckBox;
    
    // Belt tier for main connections (distributor-to-distributor)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> BeltTierMainComboBox;
    
    // Belt tier for building connections (distributor-to-building)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> BeltTierToBuildingComboBox;
    
    // Stackable belt direction row (visibility toggled for stackable poles only)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UHorizontalBox> StackableBeltDirectionRow;
    
    // Stackable belt direction (Forward/Backward)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> StackableBeltDirectionComboBox;
    
    // Chain distributors checkbox (manifold mode)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCheckBox> BeltChainCheckBox;
    
    // Belt routing mode ComboBox (Default, Curve, Straight)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> BeltRoutingModeComboBox;
    
    // Belt routing mode row (visibility toggled for distributors)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UHorizontalBox> BeltRoutingModeRow;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UHorizontalBox> LiftUsageModeRow;
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> LiftUsageModeComboBox;
    
    // Label widgets for hiding irrelevant text
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> BeltTierToBuildingLabel;
    
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> BeltChainLabel;
    
    // Direction label for stackable poles
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> StackableBeltDirectionLabel;

    // === Pipe Auto-Connect Controls ===
    
    // Container for pipe auto-connect controls (visibility toggled based on hologram type)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UVerticalBox> PipeAutoConnectContainer;
    
    // Pipe auto-connect enabled checkbox
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCheckBox> PipeEnabledCheckBox;
    
    // Pipe tier for main connections (junction-to-junction)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> PipeTierMainComboBox;
    
    // Pipe tier for building connections (junction-to-building)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> PipeTierToBuildingComboBox;
    
    // Label widgets for hiding irrelevant text/rows
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UHorizontalBox> PipeTierMainRow;
    
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UHorizontalBox> PipeTierToBuildingRow;
    
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> PipeTierMainLabel;
    
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> PipeTierToBuildingLabel;
    
    // Pipe flow indicator row (only shown if clean pipes are unlocked)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UHorizontalBox> PipeIndicatorRow;
    
    // Pipe flow indicator checkbox (true = with flow indicators, false = clean/no indicators)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCheckBox> PipeIndicatorCheckBox;
    
    // Pipe routing mode ComboBox (Auto, Auto2D, Straight, Curve, Noodle, HorizontalToVertical)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> PipeRoutingModeComboBox;
    
    // Pipe routing mode label
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> PipeRoutingModeLabel;

    // === Hypertube Auto-Connect Controls (#405) ===

    // Container for hypertube auto-connect controls (enable checkbox + routing combo + label)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UVerticalBox> HypertubeAutoConnectContainer;

    // Hypertube auto-connect enabled checkbox (independent of pipe)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCheckBox> HypertubeEnabledCheckBox;

    // Hypertube routing mode ComboBox (Auto, Auto2D, Straight, Curve, Noodle, HorizontalToVertical)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> HypertubeRoutingModeComboBox;

    // Hypertube routing mode label
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> HypertubeRoutingModeLabel;

    // === Power Auto-Connect Controls ===
    
    // Container for power auto-connect controls (visibility toggled based on hologram type)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UVerticalBox> PowerAutoConnectContainer;
    
    // Power auto-connect enabled checkbox
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCheckBox> PowerEnabledCheckBox;

    // Per-build factory/generator daisy-chain override (#487)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCheckBox> ScaleDaisyChainPowerCheckBox;
    
    // Power grid axis ComboBox (Auto, X, Y, X+Y)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> PowerGridAxisComboBox;
    
    // Power reserved slots ComboBox (0-5)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> PowerReservedComboBox;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> RecipeHeaderText;

    // Container for recipe details with icons (replaces RecipeSummaryText)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UVerticalBox> RecipeDetailsContainer;

    // Recipe selection ComboBox
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> RecipeComboBox;

    // Recipe icon display (next to ComboBox)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UImage> RecipeIcon;
    
    // Smart! logo image in header
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UImage> SmartLogoImage;
    
    // Clear recipe button
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> ClearRecipeButton;

    // === Smart Restore Controls ===

    // Restore section container (collapsible)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UVerticalBox> RestoreContainer;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UBorder> RestoreSidePanel;

    // Preset dropdown — populated from GetPresetNames()
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> PresetDropdown;

    // Preset name input for saving
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UEditableTextBox> PresetNameInput;

    // Preset description/metadata display
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UEditableTextBox> PresetDescriptionInput;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> PresetCreatedAtValue;

    // Action buttons
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> ApplyPresetBtn;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> SavePresetBtn;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> DeletePresetBtn;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> UpdatePresetBtn;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> ExportPresetBtn;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> ImportPresetBtn;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> ImportFromExtendBtn;

    // Capture checklist checkboxes
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCheckBox> CaptureGridCheckBox;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCheckBox> CaptureSpacingCheckBox;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCheckBox> CaptureStepsCheckBox;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCheckBox> CaptureStaggerCheckBox;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCheckBox> CaptureRotationCheckBox;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCheckBox> CaptureRecipeCheckBox;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UCheckBox> CaptureAutoConnectCheckBox;

    // Section toggle for collapsible Restore section
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> RestoreSectionToggle;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> RestoreSectionHeader;

    // === #427 Restore redesign: tabbed Restore region (built PROGRAMMATICALLY at construct) ===
    // BuildRestoreTabUI() replaces RestoreSidePanel's designer content with a two-tab layout
    // (Grid Presets | Modules), reparenting the still-relevant bound widgets (dropdown, name/
    // description inputs, action buttons) into the new structure. The Blueprint asset is left
    // untouched - the only designer dependency is the RestoreSidePanel border itself. Everything
    // below is created in C++ (same pattern as CreateRecipeDetailRow / the Walk panel).

    UPROPERTY() TObjectPtr<UWidgetSwitcher> RestoreTabSwitcher;
    UPROPERTY() TObjectPtr<UButton> GridPresetsTabButton;
    UPROPERTY() TObjectPtr<UButton> ModulesTabButton;
    UPROPERTY() TObjectPtr<UTextBlock> GridPresetsTabLabel;
    UPROPERTY() TObjectPtr<UTextBlock> ModulesTabLabel;

    // Grid Presets tab
    UPROPERTY() TObjectPtr<UTextBlock> GridPresetDetailsText;
    UPROPERTY() TObjectPtr<UButton> LoadToPanelBtn;
    UPROPERTY() TObjectPtr<UTextBlock> LoadToPanelBtnLabel;

    // Modules tab
    UPROPERTY() TObjectPtr<UTextBlock> ClipboardSummaryText;
    UPROPERTY() TObjectPtr<UEditableTextBox> ModuleNameInput;
    UPROPERTY() TObjectPtr<UComboBoxString> ModuleDropdown;
    UPROPERTY() TObjectPtr<UTextBlock> ModuleDetailsText;
    UPROPERTY() TObjectPtr<UButton> ModuleApplyBtn;
    UPROPERTY() TObjectPtr<UTextBlock> ModuleApplyBtnLabel;
    UPROPERTY() TObjectPtr<UButton> ModuleDeleteBtn;
    UPROPERTY() TObjectPtr<UButton> ModuleExportBtn;
    UPROPERTY() TObjectPtr<UButton> ModuleImportBtn;
    
    // === Confirmation Dialog Widgets ===
    
    // SizeBox container for confirmation dialog (controls size, hidden by default)
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<USizeBox> ConfirmationSizeBox;
    
    // Border inside SizeBox for background styling
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UBorder> ConfirmationOverlay;
    
    // Confirmation dialog title text
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> ConfirmationTitle;
    
    // Confirmation dialog message text
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> ConfirmationMessage;
    
    // Confirmation "Continue" button
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> ConfirmYesButton;
    
    // Confirmation "Cancel" button
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> ConfirmNoButton;

    // Native widget lifecycle
    virtual void NativeConstruct() override;
    virtual void NativeTick(const FGeometry& Geometry, float DeltaTime) override;
    virtual void NativeOnMouseCaptureLost(const FCaptureLostEvent& Event) override;
    virtual void NativeDestruct() override;

    /** Present the original bound controls in the shared placement/context/footer layout. */
    void BuildPlacementMatrix();

    // Keyboard handling for Escape key
    virtual FReply NativeOnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;

    // Issue #230: own Up/Down arrow stepping for focused SpinBoxes in the tunnel phase, before the
    // engine SSpinBox consumes them (its arrow path leaves stale text that reverts on focus loss).
    virtual FReply NativeOnPreviewKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;

    // Mouse handling for dragging (right mouse button)
    virtual FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
    virtual FReply NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
    virtual FReply NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;

private:
    // Cached reference to subsystem for apply
    TWeakObjectPtr<USFSubsystem> CachedSubsystem;

    // Dragging support. [#427/Q8] The Restore side panel no longer drags independently - it is
    // DOCKED to the main panel (one draggable unit); UpdateRestoreDockPosition keeps it attached.
    bool bIsDragging = false;
    bool bPanelPositionRestored = false;
    FVector2D DragOffset = FVector2D::ZeroVector;

    // Cached canvas slots for dragging. [#352 restructure] The panel is ONE canvas child
    // (BackgroundPanel contains header + ScaleBox'd content in real layout containers), so
    // dragging moves a single slot. The old seven-floater lockstep (six cached slots + six
    // relative offsets, re-synced on every layout change) is gone with the RenderTransform
    // hack that required it.
    UCanvasPanelSlot* BackgroundPanelSlot = nullptr;
    UCanvasPanelSlot* RestoreSidePanelSlot = nullptr;

    // Issue #231: Snapshot all SpinBox values on any change. On commit, UMG may
    // overwrite internal values from stale text. We restore from our snapshot.
    TMap<USpinBox*, float> SpinBoxValueSnapshot;
    bool bRestoringSpinBoxValues = false;

    // Grid direction state (true = positive, false = negative)
    bool bGridXPositive = true;
    bool bGridYPositive = true;
    bool bGridZPositive = true;
    
    // Apply immediately mode (false = defer to Apply button or Enter key)
    bool bApplyImmediately = false;
    
    // Extend mode flag (set in PopulateFromCounterState, applied in NativeConstruct)
    bool bIsExtendMode = false;
    
    // Tracks if Apply Immediately was enabled before being auto-disabled for large grids
    bool bApplyImmediatelyWasEnabled = false;
    
    // === Large Grid Warning Thresholds ===
    static constexpr int32 GRID_WARNING_THRESHOLD_CAUTION = 100;   // Yellow warning
    static constexpr int32 GRID_WARNING_THRESHOLD_WARNING = 500;   // Orange warning, confirmation required
    static constexpr int32 GRID_WARNING_THRESHOLD_DANGER = 1000;   // Red warning, strong confirmation required
    
    // Cached last-applied state for cancel/revert on Escape
    FSFCounterState LastAppliedState;
    bool bLastAppliedGridXPositive = true;
    bool bLastAppliedGridYPositive = true;
    bool bLastAppliedGridZPositive = true;

    // Cached recipe array for ComboBox index mapping
    TArray<TSubclassOf<class UFGRecipe>> CachedRecipeList;

    // Button click handlers
    UFUNCTION()
    void OnCloseButtonClicked();

    UFUNCTION()
    void OnApplyButtonClicked();
    
    // Issue #165: Reset spacing, steps, stagger, and rotation to zero
    UFUNCTION()
    void OnResetButtonClicked();

    UFUNCTION()
    void OnSignSupportButtonClicked();
    void RefreshSignSupportControl();
    void RefreshWallRotationControl();
    UFUNCTION()
    void OnWallRotationChanged(FString SelectedItem, ESelectInfo::Type SelectionType);

    // #356 Smart Walking: toggle Walk mode on the held buildable, then close the panel to steer.
    UFUNCTION()
    void OnWalkPathButtonClicked();
    
    // Actually apply the current values (called after confirmation if needed)
    void ApplyCurrentValues();

    // ComboBox selection handler
    UFUNCTION()
    void OnRecipeSelectionChanged(FString SelectedItem, ESelectInfo::Type SelectionType);
    
    // Clear recipe button handler
    UFUNCTION()
    void OnClearRecipeButtonClicked();

    // === Smart Restore Handlers ===

    UFUNCTION()
    void OnApplyPresetClicked();

    UFUNCTION()
    void OnSavePresetClicked();

    UFUNCTION()
    void OnDeletePresetClicked();

    UFUNCTION()
    void OnUpdatePresetClicked();

    UFUNCTION()
    void OnExportPresetClicked();

    UFUNCTION()
    void OnImportPresetClicked();

    UFUNCTION()
    void OnImportFromExtendClicked();

    void ImportPresetCode(const FString& ClipboardText);
    void SaveGridPresetFromPanel(const FString& Name, bool bUpdateExistingOnly);
    void RequestPresetSave(const FSFRestorePreset& Preset, bool bUpdateExistingOnly = false);
    void FinishPresetSave(const FSFRestorePreset& Preset, bool bSaved);

    UFUNCTION()
    void OnPresetSelectionChanged(FString SelectedItem, ESelectInfo::Type SelectionType);

    UFUNCTION()
    void OnRestoreSectionToggleClicked();

    // === #427 tabbed Restore handlers ===

    UFUNCTION()
    void OnGridPresetsTabClicked();

    UFUNCTION()
    void OnModulesTabClicked();

    UFUNCTION()
    void OnLoadToPanelClicked();

    UFUNCTION()
    void OnModuleApplyClicked();

    UFUNCTION()
    void OnModuleDeleteClicked();

    UFUNCTION()
    void OnModuleExportClicked();

    UFUNCTION()
    void OnModuleImportClicked();

    UFUNCTION()
    void OnModuleSelectionChanged(FString SelectedItem, ESelectInfo::Type SelectionType);

    /** #427: build the two-tab Restore UI inside RestoreSidePanel (see member block above). */
    void BuildRestoreTabUI();

    /** Switch the visible Restore tab (0 = Grid Presets, 1 = Modules) + tab button accents. */
    void SetActiveRestoreTab(int32 TabIndex);

    /** [Q8] Dock the Restore side panel to the main panel's right edge - one draggable unit. */
    void UpdateRestoreDockPosition();

    /** Refresh the Modules list (kind-filtered) from disk. */
    void RefreshModuleDropdown(const FString& PreferredSelection = FString());

    /** Read-only details for the selected Grid Preset / Module. */
    void UpdateGridPresetDetails(const FString& PresetName);
    void UpdateModuleDetails(const FString& ModuleName);

    /** Live "Extend clipboard" staging-slot description (#427 capture visibility). */
    void UpdateClipboardSlot();

    /** Role-grouped per-unit composition, e.g. "1 distributor, 6 belt segments, 1 lift". */
    FString SummarizeTopologyByRole(const FSFCloneTopology& Topology) const;

    /** "Recipe_ConstructorMk1_C" -> "Constructor" (falls back to the raw name). */
    FString FriendlyBuildingNameFromRecipeName(const FString& RecipeClassName) const;

    /** Parse the panel inputs into a counter state WITHOUT committing (#427 flush-then-capture). */
    FSFCounterState ReadPanelCounterState() const;

    /** Styled programmatic action button (style copied from an existing BP button). */
    UButton* MakeRestoreActionButton(const FText& Label, UButton* StyleReference, UTextBlock** OutLabel = nullptr);

    int32 ActiveRestoreTabIndex = 0;
    FTimerHandle ClipboardRefreshTimerHandle;

    // Refresh the preset dropdown from disk
    void RefreshPresetDropdown(const FString& PreferredSelection = FString());

    // Update description/timestamp display for the selected preset
    void UpdateRestorePresetDetails(const FString& PresetName);

    // Populate the main Smart Panel counter inputs from a selected Restore preset without applying them yet
    void PopulateSmartPanelFromPreset(const FSFRestorePreset& Preset);
    void TickPendingPresetLoad();
    TSharedPtr<const FSFRestorePreset> PendingPanelPreset;
    int32 PresetLoadAttempts = 0;
    int32 PresetLoadSettleTicks = 0;

    // Build the counter state the preset would apply, preserving current state for uncaptured groups
    FSFCounterState BuildPendingCounterStateFromPreset(const FSFRestorePreset& Preset) const;

    // Update counter input widgets from a state snapshot without triggering Apply Immediately
    void PopulateCounterInputsFromState(const FSFCounterState& State);

    // Read optional description text from the Restore panel
    FString GetPresetDescriptionText() const;

    // Format saved UTC timestamps for compact local display
    FString FormatPresetTimestampForDisplay(const FString& IsoTimestamp) const;

    // Build capture flags from checkbox state
    FSFRestoreCaptureFlags GetCaptureFlags() const;

    // Update Import from Extend button enabled state
    void UpdateExtendImportButtonState();

    // Keep Restore action text readable on light button backgrounds
    void UpdateRestoreButtonTextColors();
    
    // === Grid Direction Toggle Handlers ===
    
    UFUNCTION()
    void OnGridXDirToggleClicked();
    
    UFUNCTION()
    void OnGridYDirToggleClicked();
    
    UFUNCTION()
    void OnGridZDirToggleClicked();
    
    // Update direction label text based on state
    void UpdateGridDirectionLabel(UTextBlock* Label, bool bPositive);
    
    // === SpinBox Value Changed Handlers ===
    
    UFUNCTION()
    void OnSpinBoxValueChanged(float Value);
    
    UFUNCTION()
    void OnSpinBoxValueCommitted(float Value, ETextCommit::Type CommitMethod);
    
    // Grid SpinBox value changed - updates warning display
    UFUNCTION()
    void OnGridSpinBoxValueChanged(float Value);
    
    // === Apply Immediately Checkbox Handler ===
    
    UFUNCTION()
    void OnApplyImmediatelyChanged(bool bIsChecked);
    
    // === Form Close/Cancel Helpers ===
    
    // Close form and restore HUD/input
    void CloseForm();
    
    // Revert to last applied state (for Escape cancel)
    void RevertToLastAppliedState();
    
    // Cache current state as last applied
    void CacheCurrentStateAsApplied();
    
    // Check if any text input has keyboard focus
    bool IsAnyTextInputFocused() const;

    // Issue #230: return the Smart Panel SpinBox that currently has keyboard focus (or nullptr).
    class USpinBox* GetFocusedSpinBox() const;

    // Update recipe icon from selected recipe
    void UpdateRecipeIcon(TSubclassOf<class UFGRecipe> Recipe);
    
    // Populate recipe details container with icons and text
    void PopulateRecipeDetails(TSubclassOf<class UFGRecipe> Recipe);
    
    // Helper to create a recipe detail row with icon and text
    UWidget* CreateRecipeDetailRow(UTexture2D* Icon, const FString& Text, const FLinearColor& TextColor);
    
    // === Belt Auto-Connect Handlers ===
    
    // Populate belt tier ComboBoxes with unlocked tiers only
    void PopulateBeltTierComboBoxes();
    
    // Update belt auto-connect controls from runtime settings
    void UpdateBeltAutoConnectControls();
    
    // Belt enabled checkbox changed
    UFUNCTION()
    void OnBeltEnabledChanged(bool bIsChecked);
    
    // Belt tier main ComboBox changed
    UFUNCTION()
    void OnBeltTierMainChanged(FString SelectedItem, ESelectInfo::Type SelectionType);

    /** [#372] Rotation progression-axis combo changed (X = build up along run, Y = rows fan out). */
    UFUNCTION()
    void OnRotationAxisChanged(FString SelectedItem, ESelectInfo::Type SelectionType);
    
    // Belt tier to building ComboBox changed
    UFUNCTION()
    void OnBeltTierToBuildingChanged(FString SelectedItem, ESelectInfo::Type SelectionType);
    
    // Belt chain checkbox changed
    UFUNCTION()
    void OnBeltChainChanged(bool bIsChecked);
    
    // Stackable belt direction changed (repurposed from BeltTierToBuilding)
    UFUNCTION()
    void OnStackableBeltDirectionChanged(FString SelectedItem, ESelectInfo::Type SelectionType);
    
    // Belt routing mode ComboBox changed
    UFUNCTION()
    void OnBeltRoutingModeChanged(FString SelectedItem, ESelectInfo::Type SelectionType);
    UFUNCTION()
    void OnLiftUsageModeChanged(FString SelectedItem, ESelectInfo::Type SelectionType);
    
    // Cached list of unlocked belt tiers (0=Auto, 1-6=Mk1-Mk6)
    TArray<int32> CachedBeltTiers;
    
    // Helper to convert tier value to display string
    FString BeltTierToDisplayString(int32 Tier) const;
    
    // Helper to convert display string back to tier value
    int32 DisplayStringToBeltTier(const FString& DisplayString) const;
    
    // === Pipe Auto-Connect Handlers ===
    
    // Populate pipe tier ComboBoxes with unlocked tiers only
    void PopulatePipeTierComboBoxes();
    
    // Update pipe auto-connect controls from runtime settings
    void UpdatePipeAutoConnectControls();
    
    // Update stackable belt pole auto-connect controls from runtime settings
    void UpdateStackableBeltAutoConnectControls();
    
    // Update stackable pipe support auto-connect controls from runtime settings
    void UpdateStackablePipeAutoConnectControls();

    // Update hypertube auto-connect controls from runtime settings (#405)
    void UpdateHypertubeAutoConnectControls();

    // Pipe enabled checkbox changed
    UFUNCTION()
    void OnPipeEnabledChanged(bool bIsChecked);
    
    // Pipe tier main ComboBox changed
    UFUNCTION()
    void OnPipeTierMainChanged(FString SelectedItem, ESelectInfo::Type SelectionType);
    
    // Pipe tier to building ComboBox changed
    UFUNCTION()
    void OnPipeTierToBuildingChanged(FString SelectedItem, ESelectInfo::Type SelectionType);
    
    // Pipe indicator checkbox changed
    UFUNCTION()
    void OnPipeIndicatorChanged(bool bIsChecked);
    
    // Pipe routing mode ComboBox changed
    UFUNCTION()
    void OnPipeRoutingModeChanged(FString SelectedItem, ESelectInfo::Type SelectionType);

    // Hypertube enabled checkbox changed (#405)
    UFUNCTION()
    void OnHypertubeEnabledChanged(bool bIsChecked);

    // Hypertube routing mode ComboBox changed (#405)
    UFUNCTION()
    void OnHypertubeRoutingModeChanged(FString SelectedItem, ESelectInfo::Type SelectionType);

    // Cached list of unlocked pipe tiers (0=Auto, 1-2=Mk1-Mk2)
    TArray<int32> CachedPipeTiers;
    
    // Helper to convert pipe tier value to display string
    FString PipeTierToDisplayString(int32 Tier) const;
    
    // Helper to convert display string back to pipe tier value
    int32 DisplayStringToPipeTier(const FString& DisplayString) const;
    
    // === Power Auto-Connect Handlers ===
    
    // Populate power ComboBoxes
    void PopulatePowerComboBoxes();
    
    // Update power auto-connect controls from runtime settings
    void UpdatePowerAutoConnectControls();
    
    // Power enabled checkbox changed
    UFUNCTION()
    void OnPowerEnabledChanged(bool bIsChecked);

    UFUNCTION()
    void OnScaleDaisyChainPowerChanged(bool bIsChecked);
    
    // Power grid axis ComboBox changed
    UFUNCTION()
    void OnPowerGridAxisChanged(FString SelectedItem, ESelectInfo::Type SelectionType);
    
    // Power reserved slots ComboBox changed
    UFUNCTION()
    void OnPowerReservedChanged(FString SelectedItem, ESelectInfo::Type SelectionType);
    
    // Helper to convert grid axis value to display string
    FString PowerGridAxisToDisplayString(int32 Axis) const;
    
    // Helper to convert display string back to grid axis value
    int32 DisplayStringToPowerGridAxis(const FString& DisplayString) const;
    
    // === Large Grid Warning System ===
    
    // Calculate current grid total from SpinBox values
    int32 CalculateGridTotal() const;
    
    // Update grid total display and warning text based on current values
    void UpdateGridWarningDisplay();
    
    // Check if confirmation is required before applying (grid >= 500)
    bool RequiresApplyConfirmation() const;
    
    // Show confirmation dialog for large grid operations
    // Returns true if user confirmed, false if cancelled
    void ShowLargeGridConfirmation(TFunction<void()> OnConfirmed);
    
    // Handle Apply Immediately auto-disable for large grids
    void UpdateApplyImmediatelyState();
    
    // Pending confirmation callback (stored while dialog is shown)
    TFunction<void()> PendingConfirmCallback;
    
    // Flag to track if we're waiting for confirmation
    bool bWaitingForConfirmation = false;
    
    // === Confirmation Dialog Handlers ===
    
    // Show the confirmation dialog with specified message
    void ShowConfirmationDialog(const FString& Title, const FString& Message, const FLinearColor& TitleColor);
    
    // Hide the confirmation dialog
    void HideConfirmationDialog();
    
    // Confirmation button handlers
    UFUNCTION()
    void OnConfirmYesClicked();
    
    UFUNCTION()
    void OnConfirmNoClicked();
};
