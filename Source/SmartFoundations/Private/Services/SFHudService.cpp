// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Services/SFHudService.h"
#include "Buildables/FGBuildable.h"
#include "Data/SFBuildableSizeRegistry.h"
#include "Shared/SFGridArc.h"
#include "Holograms/Core/SFScalingSpecExpansion.h"
#include "Holograms/Core/SFSignSupportMode.h"
// NOTE: SFDeferredCostService removed - child holograms automatically aggregate costs via GetCost()
#include "Subsystem/SFSubsystem.h"
#include "Features/AutoConnect/SFAutoConnectService.h"
#include "Features/Extend/SFRestoreRowRadius.h"
#include "Features/Extend/SFExtendService.h"
#include "Features/Restore/SFRestoreService.h"
#include "Features/Walk/SFWalkService.h"
#include "SmartFoundations.h"
#include "HUD/SFHUDTypes.h"
#include "HUD/SFHudWidget.h"
#include "Subsystem/SFHologramHelperService.h"
#include "Hologram/FGBlueprintHologram.h"
#include "Hologram/FGHologram.h"
#include "Kismet/GameplayStatics.h"
#include "GameFramework/HUD.h"
#include "Engine/Canvas.h"
#include "CanvasItem.h"
#include "Engine/Texture2D.h"
#include "Blueprint/UserWidget.h"
#include "Config/Smart_ConfigStruct.h"
#include "UI/SFInterfacePreferences.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Resources/FGItemDescriptor.h"
#include "ItemAmount.h"
#include "FGCentralStorageSubsystem.h"
#include "FGPlayerController.h"
#include "FGCharacterPlayer.h"
#include "FGInventoryComponent.h"
#include "EnhancedInputSubsystems.h"
#include "InputAction.h"
#include "Engine/LocalPlayer.h"
#include "InputCoreTypes.h"

#define LOCTEXT_NAMESPACE "SmartFoundations"

// [#209] Player Relative: label for the ACTIVE transform row - the view-relative ROLE the wheel is
// driving (re-tap cycles it). Inactive value rows keep their absolute axis labels.
static FText SF_PlayerRelativeRoleLabel(USFSubsystem::ESFPlayerRelativeSlot Slot)
{
	switch (Slot)
	{
	case USFSubsystem::ESFPlayerRelativeSlot::Side:     return LOCTEXT("HUD_RoleLateral", "Lateral");
	case USFSubsystem::ESFPlayerRelativeSlot::Vertical: return LOCTEXT("HUD_RoleVertical", "Vertical");
	default:                                            return LOCTEXT("HUD_RoleForward", "Forward");
	}
}

static FText SF_TransformRoleLabel(
	USFSubsystem::ESFPlayerRelativeSlot Slot,
	bool bExtendActive)
{
	if (bExtendActive && Slot != USFSubsystem::ESFPlayerRelativeSlot::Vertical)
	{
		return Slot == USFSubsystem::ESFPlayerRelativeSlot::Side
			? LOCTEXT("HUD_RoleRows", "Rows")
			: LOCTEXT("HUD_RoleChain", "Chain");
	}
	return SF_PlayerRelativeRoleLabel(Slot);
}

static float SF_BaseRowRadius(const USFSubsystem& Subsystem, const FSFCounterState& State)
{
	AFGHologram* Parent = Subsystem.GetActiveHologram();
	if (!IsValid(Parent)) return 0.0f;

	if (USFExtendService* Extend = Subsystem.GetExtendService())
	{
		if (Extend->IsRestoredCloneTopologyActive())
			return Extend->OwnsRestoredPreview(Parent) ? GetRestoredBaseRowRadius(Parent, State) : 0.0f;
		if (Subsystem.IsExtendModeActive())
		{
			const AFGBuildable* Source = Extend->GetCurrentTarget();
			if (!IsValid(Source)) return 0.0f;
			const FVector Size = USFBuildableSizeRegistry::GetProfile(Source->GetClass()).DefaultSize;
			return FMath::Abs(SFGridArc::RadiusFromPitch(SFGridArc::ExtendChainPitch(State, Size), State.RotationZ));
		}
	}

	const AFGBlueprintHologram* Blueprint = Cast<AFGBlueprintHologram>(Parent);
	if (Blueprint ? Blueprint->mBlueprintDescName.IsEmpty() : !Parent->GetBuildClass()) return 0.0f;
	const auto* Helper = Subsystem.GetHologramHelper();
	if (Helper && Helper->IsZoopActive()) return 0.0f;
	// Horizontal stagger along the progression axis adds a linear displacement to the arc.
	if ((State.RotationAxis == ESFScaleAxis::Y ? State.StaggerY : State.StaggerX) != 0) return 0.0f;
	const float Pitch = SFGridArc::ScalingPitch(State, Subsystem.GetCachedBuildingSize());
	return FMath::Abs(SFGridArc::RadiusFromPitch(Pitch, State.RotationZ));
}

void USFHudService::Initialize(USFSubsystem* InSubsystem)
{
	Subsystem = InSubsystem;
}

void USFHudService::UpdateWidgetDisplay(const FString& FirstLine, const FString& SecondLine)
{
    // Ensure HUD binding is active (lazy init)
    EnsureHUDBinding();

    // Store text for HUD canvas drawing
    if (!FirstLine.IsEmpty() || !SecondLine.IsEmpty())
    {
        UE_LOG(LogSmartUI, VeryVerbose, TEXT("[Counter Display] Line1: '%s' Line2: '%s'"), *FirstLine, *SecondLine);
        CurrentCounterText = FirstLine;
        if (!SecondLine.IsEmpty())
        {
            CurrentCounterText += FString::Printf(TEXT("\n%s"), *SecondLine);
        }

        UE_LOG(LogSmartUI, VeryVerbose, TEXT("HUD(UpdateWidgetDisplay): '%s'"), *CurrentCounterText.Replace(TEXT("\n"), TEXT(" | ")));
    }
    else
    {
        CurrentCounterText.Empty();
    }
}

void USFHudService::DrawCounterToHUD(AHUD* HUD, UCanvas* Canvas)
{
    if (!Subsystem.IsValid()) return;

    // Task handoffs suspend windows, and Walking can hide without closing its draft.
    // Reconcile against the actual windows each draw so an earlier open/close flag
    // cannot leave the HUD hidden after control has returned to the world.
    bHUDSuppressed = Subsystem->IsInterfaceTaskPanelVisible();

    // Pull config every draw (keeps code simple and up to date)
    FSmart_ConfigStruct CurrentConfig = FSmart_ConfigStruct::GetActiveConfig(Subsystem.Get());
    HUDScaleMultiplier = CurrentConfig.HUDScale;
    CachedConfig.bShowHUD = CurrentConfig.bShowHUD;

    // Determine if the widget should be visible
    const bool bShouldShow = CachedConfig.bShowHUD
        && !bHUDSuppressed
        && !bLayoutEditorActive
        && Subsystem->GetActiveHologram() != nullptr;

    // Ensure widget exists
    if (!HudWidget)
    {
        CreateHudWidget();
    }

    if (!HudWidget) return;

    if (!bShouldShow)
    {
        if (HudWidget->IsInViewport())
        {
            HudWidget->SetVisibility(ESlateVisibility::Collapsed);
        }
        return;
    }

    // Show widget if hidden
    if (!HudWidget->IsInViewport())
    {
        HudWidget->AddToViewport(0);
    }
    HudWidget->SetVisibility(ESlateVisibility::SelfHitTestInvisible);

    // Configure scale and theme (only applies if changed)
    HudWidget->SetHudScale(HUDScaleMultiplier);
    HudWidget->SetTheme(CurrentConfig.HUDTheme);

    // Position via viewport coordinates
    const float ClampedPosX = FMath::Clamp(CurrentConfig.HUDPositionX, 0.0f, 1.0f);
    const float ClampedPosY = FMath::Clamp(CurrentConfig.HUDPositionY, 0.0f, 1.0f);
    FVector2D ViewportSize = FVector2D::ZeroVector;
    if (GEngine && GEngine->GameViewport)
    {
        GEngine->GameViewport->GetViewportSize(ViewportSize);
    }
    HudWidget->SetPositionInViewport(SFInterface::ClampPosition(FVector2D(ViewportSize.X * ClampedPosX, ViewportSize.Y * ClampedPosY),
        HudWidget->GetDesiredSize() * UWidgetLayoutLibrary::GetViewportScale(HudWidget), ViewportSize));

    // Rebuild display lines every frame to capture dynamic values (lift height, etc.)
    TPair<FString, FString> DisplayLines = BuildCounterDisplayLines();
    CurrentCounterText = DisplayLines.Key;
    if (!DisplayLines.Value.IsEmpty())
    {
        CurrentCounterText += FString::Printf(TEXT("\n%s"), *DisplayLines.Value);
    }

    if (CurrentCounterText.IsEmpty())
    {
        HudWidget->SetVisibility(ESlateVisibility::Collapsed);
        return;
    }

    // Parse multi-line text
    TArray<FString> Lines;
    CurrentCounterText.ParseIntoArray(Lines, TEXT("\n"), true);

    // Get recipe icon if applicable
    UTexture2D* RecipeIcon = nullptr;
    TSubclassOf<UFGRecipe> ActiveRecipe = Subsystem->GetActiveRecipe();
    if (ActiveRecipe)
    {
        RecipeIcon = Subsystem->GetRecipePrimaryProductIcon(ActiveRecipe);
    }

    // Update the UMG widget with current content
    HudWidget->SetPlayerRelative(Subsystem->IsPlayerRelativeEnabled());
    HudWidget->UpdateContent(Lines, RecipeIcon);
}

// ========================================================================
// UMG WIDGET LIFECYCLE
// ========================================================================

void USFHudService::CreateHudWidget()
{
    if (HudWidget) return;
    if (!Subsystem.IsValid()) return;

    UWorld* World = Subsystem->GetWorld();
    if (!World) return;

    APlayerController* PC = UGameplayStatics::GetPlayerController(World, 0);
    if (!PC) return;

    HudWidget = CreateWidget<USFHudWidget>(PC);
    if (HudWidget)
    {
        HudWidget->SetVisibility(ESlateVisibility::Collapsed);
        UE_LOG(LogSmartUI, VeryVerbose, TEXT("SFHudService: Created UMG HUD widget"));
    }
}

void USFHudService::DestroyHudWidget()
{
    if (HudWidget)
    {
        if (HudWidget->IsInViewport())
        {
            HudWidget->RemoveFromParent();
        }
        HudWidget = nullptr;
        UE_LOG(LogSmartUI, Verbose, TEXT("SFHudService: Destroyed UMG HUD widget"));
    }
}

void USFHudService::InitializeWidgets()
{
	// HUD binding will happen lazily when first needed
	if (Subsystem.IsValid())
	{
		UE_LOG(LogSmartUI, Verbose, TEXT("USFHudService: InitializeWidgets - HUD will bind on first use"));
	}
}

void USFHudService::EnsureHUDBinding()
{
	if (!Subsystem.IsValid()) return;

	// Already bound?
	if (CachedHUD.IsValid())
	{
		return;
	}

	// Try to bind to HUD's PostRender event for direct canvas drawing
	if (UWorld* World = Subsystem->GetWorld())
	{
		if (APlayerController* PC = UGameplayStatics::GetPlayerController(World, 0))
		{
			if (AHUD* HUD = PC->GetHUD())
			{
				CachedHUD = HUD;
				HUD->OnHUDPostRender.AddUObject(this, &USFHudService::DrawCounterToHUD);
				UE_LOG(LogSmartUI, Verbose, TEXT("USFHudService: ✅ Bound USFHudService::DrawCounterToHUD to HUD PostRender"));
			}
			else
			{
				UE_LOG(LogSmartUI, Verbose, TEXT("USFHudService: ❌ PC->GetHUD() returned nullptr"));
			}
		}
		else
		{
			UE_LOG(LogSmartUI, Verbose, TEXT("USFHudService: ❌ GetPlayerController returned nullptr"));
		}
	}
	else
	{
		UE_LOG(LogSmartUI, Verbose, TEXT("USFHudService: GetWorld() returned nullptr"));
	}
}

void USFHudService::CleanupWidgets()
{
	DestroyHudWidget();

	if (AHUD* HUD = CachedHUD.Get())
	{
		HUD->OnHUDPostRender.RemoveAll(this);
		UE_LOG(LogSmartUI, Verbose, TEXT("USFHudService: Unbound USFHudService::DrawCounterToHUD from HUD"));
	}
	CachedHUD.Reset();
}

TPair<FString, FString> USFHudService::BuildCounterDisplayLines() const
{
	if (!Subsystem.IsValid())
	{
		return TPair<FString, FString>(FString(), FString());
	}

	const FSFCounterState& State = Subsystem->GetCounterState();

	TArray<FString> Lines;

	// Header
	Lines.Add(LOCTEXT("HUD_Header", "SMART!").ToString());
	if (SFSignSupportMode::IsAvailable(Subsystem->GetActiveHologram()))
	{
		Lines.Add(SFSignSupportMode::GetLabel(Subsystem->GetActiveHologram()).ToString());
	}

    // Issue #160: Zoop warning display
	if (FSFHologramHelperService* Helper = Subsystem->GetHologramHelper())
	{
		if (Helper->IsZoopActive())
		{
			Lines.Add(LOCTEXT("HUD_ZoopActive", "*Zoop Active - Scaling Disabled").ToString());
		}
	}

	// Issue #198 + #257: Smart disable warning display
	if (Subsystem->IsSmartDisabledForCurrentAction() || Subsystem->IsExtendDisabled())
	{
		if (Subsystem->IsSmartDisabledForCurrentAction() && Subsystem->IsExtendDisabled())
		{
			Lines.Add(LOCTEXT("HUD_SmartDisabled", "*Smart: Scaling only (double-tap to re-enable)").ToString());
		}
		else if (Subsystem->IsSmartDisabledForCurrentAction())
		{
			Lines.Add(LOCTEXT("HUD_AutoConnectDisabled", "*Auto-Connect Disabled (double-tap to re-enable)").ToString());
		}
		else
		{
			Lines.Add(LOCTEXT("HUD_ExtendDisabled", "*Extend Disabled").ToString());
		}
	}

	// Auto-connect skip summary: connections that were selected but dropped by a validity gate
	// (shape/distance). The invalid previews stay hidden and the build stays valid - this line
	// notifies the player that something didn't connect, and why, instead of silent vanishing.
	// Gated on AC capability so a leftover tally never shows against an unrelated hologram.
	if (USFAutoConnectService* AutoConnectService = Subsystem->IsCurrentHologramAutoConnectCapable()
		? Subsystem->GetAutoConnectService() : nullptr)
	{
		const FSFAutoConnectSkipSummary& Skips = AutoConnectService->GetSkipSummary();

		if (Skips.BeltTotal() > 0)
		{
			TArray<FString> Reasons;
            if (Skips.BeltsMisalignedPorts > 0)
                Reasons.Add(FText::Format(LOCTEXT("HUD_SkipReason_MisalignedPorts", "misaligned ports ({0})"),
                    Skips.BeltsMisalignedPorts).ToString());
			if (Skips.BeltsTooSteep > 0)
			{
				Reasons.Add(FText::Format(LOCTEXT("HUD_SkipReason_TooSteep", "too steep ({0})"),
					Skips.BeltsTooSteep).ToString());
			}
			if (Skips.BeltsInvalidShape > 0)
			{
				Reasons.Add(FText::Format(LOCTEXT("HUD_SkipReason_InvalidShape", "invalid shape ({0})"),
					Skips.BeltsInvalidShape).ToString());
			}
			if (Skips.BeltLanesBlocked > 0)
			{
				Reasons.Add(FText::Format(LOCTEXT("HUD_SkipReason_LaneBlocked", "lane blocked ({0})"),
					Skips.BeltLanesBlocked).ToString());
			}
			Lines.Add(FString(SFHud::WarningLinePrefix) + FText::Format(LOCTEXT("HUD_BeltsSkipped", "*{0} belt connection(s) skipped: {1}"),
				Skips.BeltTotal(), FText::FromString(FString::Join(Reasons, TEXT(", ")))).ToString());
		}

		if (Skips.PipeTotal() > 0)
		{
			TArray<FString> Reasons;
			if (Skips.PipesInvalidShape > 0)
			{
				Reasons.Add(FText::Format(LOCTEXT("HUD_SkipReason_InvalidShape", "invalid shape ({0})"),
					Skips.PipesInvalidShape).ToString());
			}
			if (Skips.PipesTooFar > 0)
			{
				Reasons.Add(FText::Format(LOCTEXT("HUD_SkipReason_TooFar", "too far ({0})"),
					Skips.PipesTooFar).ToString());
			}
			if (Skips.PipesTooClose > 0)
			{
				Reasons.Add(FText::Format(LOCTEXT("HUD_SkipReason_TooClose", "too close ({0})"),
					Skips.PipesTooClose).ToString());
			}
			Lines.Add(FString(SFHud::WarningLinePrefix) + FText::Format(LOCTEXT("HUD_PipesSkipped", "*{0} pipe connection(s) skipped: {1}"),
				Skips.PipeTotal(), FText::FromString(FString::Join(Reasons, TEXT(", ")))).ToString());
		}
	}

	if (USFAutoConnectService* AutoConnectService = Subsystem->IsCurrentHologramAutoConnectCapable()
		? Subsystem->GetAutoConnectService() : nullptr)
	{
		const FSFAutoConnectSkipSummary& Skips = AutoConnectService->GetSkipSummary();
		if (Skips.HypertubeTotal() > 0)
		{
			TArray<FString> Reasons;
			if (Skips.HypertubesInvalidShape > 0)
				Reasons.Add(FText::Format(LOCTEXT("HUD_SkipReason_InvalidShape", "invalid shape ({0})"), Skips.HypertubesInvalidShape).ToString());
			if (Skips.HypertubesTooFar > 0)
				Reasons.Add(FText::Format(LOCTEXT("HUD_SkipReason_TooFar", "too far ({0})"), Skips.HypertubesTooFar).ToString());
			if (Skips.HypertubesTooClose > 0)
				Reasons.Add(FText::Format(LOCTEXT("HUD_SkipReason_TooClose", "too close ({0})"), Skips.HypertubesTooClose).ToString());
			Lines.Add(FString(SFHud::WarningLinePrefix) + FText::Format(LOCTEXT("HUD_HypertubesSkipped", "*{0} Hypertube connection(s) skipped: {1}"),
				Skips.HypertubeTotal(), FText::FromString(FString::Join(Reasons, TEXT(", ")))).ToString());
		}
	}

	// [#168-MP] Transient guard notice (e.g. a refused multiplayer fire: grid over the
	// per-placement caps). GEngine debug messages don't render in Shipping - this HUD line is
	// the surface players actually see; the refused grid stays live while it shows.
	{
		const FString Notice = Subsystem->GetActiveSmartNotice();
		if (!Notice.IsEmpty())
		{
			Lines.Add(FString(SFHud::WarningLinePrefix) + Notice);
		}
	}

	if (Subsystem->IsRestoredExtendModeActive())
	{
		// [#427] Module stamp-session banner: the previously invisible replay session, surfaced.
		// Two states: READY (holding the matching source building - scroll to scale, fire to
		// stamp, repeatable) vs PROMPT (not holding it - say WHICH building to equip). Exits are
		// the familiar Smart patterns (switch building/recipe, holster), so no extra affordance.
		USFRestoreService* RestoreSvc = Subsystem->GetRestoreService();
		USFExtendService* ExtendSvc = Subsystem->GetExtendService();
		const FString PresetName = (RestoreSvc && RestoreSvc->IsRestoreSessionActive())
			? RestoreSvc->GetActiveRestorePresetName()
			: FString();
		const FText NameText = FText::FromString(PresetName.IsEmpty()
			? LOCTEXT("HUD_Module_Unnamed", "Module").ToString()
			: PresetName);

		const bool bHoldingSource = ExtendSvc
			&& ExtendSvc->IsHologramCompatibleWithRestoredCloneTopology(Subsystem->GetActiveHologram())
			&& Subsystem->GetActiveHologram() != nullptr;
		if (bHoldingSource)
		{
			Lines.Add(FText::Format(
				LOCTEXT("HUD_Module_Ready", "*Module \"{0}\": scroll to scale, fire to stamp (repeatable)"),
				NameText).ToString());
		}
		else
		{
			Lines.Add(FText::Format(
				LOCTEXT("HUD_Module_HoldPrompt", "*Module \"{0}\": equip its source building to place it"),
				NameText).ToString());
		}
	}

	// Lift height display (for conveyor lifts and pipe lifts)
	if (CachedLiftHeight != 0.0f)
	{
		const float AbsHeight = FMath::Abs(CachedLiftHeight) / 100.0f;
		const float WorldHeightMeters = CachedWorldHeight / 100.0f;
		Lines.Add(FText::Format(LOCTEXT("HUD_LiftHeight", "Lift: \u2195 {0}m  \u21D3 {1}m"),
			FText::FromString(FString::Printf(TEXT("%.1f"), AbsHeight)),
			FText::FromString(FString::Printf(TEXT("%.1f"), WorldHeightMeters))).ToString());
	}

	// Scaled Extend indicator (Issue #265)
	if (Subsystem->IsExtendModeActive())
	{
		USFExtendService* ExtendSvc = Subsystem->GetExtendService();
		if (ExtendSvc)
		{
            if (auto* Source = ExtendSvc->GetCurrentTarget())
            {
                FText PanelKey = LOCTEXT("HUD_ExtendPanelAction", "Smart Panel");
                if (auto* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr)
                    if (auto* Player = PC->GetLocalPlayer())
                        if (auto* Input = Player->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
                        {
                            static TWeakObjectPtr<UInputAction> Action;
                            if (!Action.IsValid()) Action = LoadObject<UInputAction>(nullptr, TEXT("/SmartFoundations/SmartFoundations/Input/Actions/IA_Smart_ToggleSettingsForm.IA_Smart_ToggleSettingsForm"));
                            if (Action.IsValid()) for (const FKey& Key : Input->QueryKeysMappedToAction(Action.Get()))
                                if (!Key.IsGamepadKey()) { PanelKey = Key.GetDisplayName(); break; }
                        }
                Lines.Add(FText::Format(LOCTEXT("HUD_ExtendSource", "Extend from {0} · {1} → Extend"), Source->mDisplayName, PanelKey).ToString());
            }
			int32 CloneCount = ExtendSvc->GetExtendCloneCount();
			int32 RowCount = ExtendSvc->GetExtendRowCount();
            const int32 LayerCount = ExtendSvc->GetExtendLayerCount();

			if (CloneCount > 0 || RowCount > 1 || LayerCount > 1)
			{
				// Show Extend with the number of buildings actually being placed. CloneCount is
				// already the total (|X|: parent preview + additional scaled clones) — the source
				// building is not part of the build and must not be counted.
				FString ExtendLine = FText::Format(LOCTEXT("HUD_ExtendScaled", "*Extend: {0}x{1}"),
					FText::AsNumber(CloneCount), FText::AsNumber(RowCount)).ToString();
                if (LayerCount > 1) ExtendLine += FString::Printf(TEXT("x%d"), LayerCount);
				if (!ExtendSvc->IsScaledExtendValid())
				{
					FString Reason = ExtendSvc->GetScaledExtendInvalidReason();
					ExtendLine += Reason.IsEmpty()
					? FString(TEXT(" ")) + LOCTEXT("HUD_Invalid", "[INVALID]").ToString()
					: FString::Printf(TEXT(" [%s]"), *Reason);
				}
				Lines.Add(ExtendLine);
			}
			else
			{
				Lines.Add(LOCTEXT("HUD_ExtendActive", "*Extend Active").ToString());
			}
		}
		else
		{
			Lines.Add(LOCTEXT("HUD_ExtendActive", "*Extend Active").ToString());
		}
	}

	// Smart Walking (#356): while walking, the build state IS the segment path — show the walk's segment count
	// + heading and the active segment's adjusters in place of the grid counter (which doesn't apply on foot).
	bool bWalkActive = false;
	if (USFWalkService* Walk = Subsystem->GetWalkService())
	{
		if (Walk->IsActive())
		{
			bWalkActive = true;
			const TArray<FSFWalkSegmentView> Views = Walk->GetSegmentViews();
			const float HeadDeg = Views.Num() > 0 ? Views.Last().ExitHeadingDeg : 0.0f;
			const FText Conveyance = Walk->GetConveyanceType() == ESFWalkConveyanceType::VehiclePath
                ? LOCTEXT("HUD_Walk_VehiclePath", "vehicle path") : Walk->GetConveyanceType() == ESFWalkConveyanceType::Railroad
                ? LOCTEXT("HUD_Walk_Rail", "rail") : (Walk->GetConveyanceType() == ESFWalkConveyanceType::Pipe)
                ? LOCTEXT("HUD_Walk_Pipe", "pipe") : Walk->GetConveyanceType() == ESFWalkConveyanceType::Hypertube
                ? LOCTEXT("HUD_Walk_Hypertube", "Hypertube") : LOCTEXT("HUD_Walk_Belt", "belt");
			// Compact one-line badge — heading now shows the 16-point compass + degrees, and the per-segment detail
			// lives in the Walk panel, not the HUD (this used to be two verbose lines that cluttered the screen).
			if (!Subsystem->IsWalkPanelVisible())   // panel shows this readout itself; HUD draws over it (badge returns when the panel is hidden via K)
			{
				FString WalkLine = FText::Format(LOCTEXT("HUD_Walk", "*Walk  {0} seg | head {1} {2}deg | {3}"),
					FText::AsNumber(Views.Num()),
					FText::FromString(SFHeadingToCompass16(HeadDeg)),
					FText::AsNumber(FMath::RoundToInt(HeadDeg)),
					Conveyance).ToString();
				// Explain WHY a walk is invalid (too long / too steep) right in the badge — mirrors Extend's [reason] append.
				const FString InvalidReason = Walk->GetInvalidShapeReason();
				if (!InvalidReason.IsEmpty()) { WalkLine += FString::Printf(TEXT("  [%s]"), *InvalidReason); }
				Lines.Add(WalkLine);
                if (Walk->IsResuming()) { Lines.Add(Walk->GetResumeSummary()); }
			}
		}
	}

	// Grid dimensions and count (suppress during Extend — the Extend indicator already shows clone×row —
	// and during Walk, which shows its own segment readout above)
	if (!Subsystem->IsExtendModeActive() && !bWalkActive)
	{
		if (State.GridCounters.X != 1 || State.GridCounters.Y != 1 || State.GridCounters.Z != 1)
		{
			int32 ValidChildCount = 0;
			if (FSFHologramHelperService* Helper = Subsystem->GetHologramHelper())
			{
				const TArray<TWeakObjectPtr<AFGHologram>> CurrentChildren = Helper->GetSpawnedChildren();
				for (const TWeakObjectPtr<AFGHologram>& ChildPtr : CurrentChildren)
				{
					if (AFGHologram* Child = ChildPtr.Get())
					{
						if (IsValid(Child))
						{
							++ValidChildCount;
						}
					}
				}
			}

			const int32 TotalCount = 1 + ValidChildCount;
			const FString GridLine = FText::Format(LOCTEXT("HUD_Grid", "Grid: {0}x{1}x{2} ({3})"),
				FText::AsNumber(FMath::Abs(State.GridCounters.X)),
				FText::AsNumber(FMath::Abs(State.GridCounters.Y)),
				FText::AsNumber(FMath::Abs(State.GridCounters.Z)),
				FText::AsNumber(TotalCount)).ToString();
			Lines.Add(GridLine);
		}
		else
		{
			Lines.Add(LOCTEXT("HUD_GridDefault", "Grid: 1x1x1").ToString());
		}
	}

	// Recipe display
	{
		int32 CurrentIndex = 0;
		int32 TotalRecipes = 0;
		Subsystem->GetRecipeDisplayInfo(CurrentIndex, TotalRecipes);
		TSubclassOf<UFGRecipe> ActiveRecipe = Subsystem->GetActiveRecipe();

		// CRITICAL FIX: Only show recipe if it is compatible with the CURRENT hologram
		// This prevents stale recipes from persisting on the HUD when switching between incompatible buildings
		bool bIsCompatible = true;
		if (AFGHologram* ActiveHologram = Subsystem->GetActiveHologram())
		{
			if (UClass* HologramClass = ActiveHologram->GetBuildClass())
			{
				// Check compatibility via recipe service (exposed through subsystem proxy)
				bIsCompatible = Subsystem->IsRecipeCompatibleWithHologram(ActiveRecipe, HologramClass);
			}
		}

		if (ActiveRecipe && TotalRecipes > 0 && bIsCompatible)
		{
			Lines.Add(TEXT("[RECIPE_ICON]"));
			const FString RecipeWithDetails = Subsystem->GetRecipeWithInputsOutputs(ActiveRecipe);
			// Add '*' marker when recipe mode is active to render this line in yellow
			const bool bRecipeActive = Subsystem->IsRecipeModeActive();
			const FString RecipeLine = bRecipeActive
				? FText::Format(LOCTEXT("HUD_RecipeActive", "Recipe* {0}/{1}: {2}"),
					FText::AsNumber(CurrentIndex + 1), FText::AsNumber(TotalRecipes), FText::FromString(RecipeWithDetails)).ToString()
				: FText::Format(LOCTEXT("HUD_Recipe", "Recipe {0}/{1}: {2}"),
					FText::AsNumber(CurrentIndex + 1), FText::AsNumber(TotalRecipes), FText::FromString(RecipeWithDetails)).ToString();
			Lines.Add(RecipeLine);
		}
	}

	// Auto-Connect Settings display (distributors, pipe junctions, and power poles only)
	// Only show settings if the current hologram supports auto-connect
	{
		const bool bAutoConnectActive = Subsystem->IsAutoConnectSettingsModeActive();

		// Only fetch and display dirty settings if we're in settings mode OR
		// if the current hologram is an auto-connect type (distributor, pipe junction, power pole, stackable support)
		// This prevents stale settings from showing on non-auto-connect holograms
		const bool bIsAutoConnectHologram = Subsystem->IsCurrentHologramAutoConnectCapable();

		if (bIsAutoConnectHologram)
		{
			const TArray<USFSubsystem::EAutoConnectSetting> DirtySettings = Subsystem->GetDirtyAutoConnectSettingIds();

			if (bAutoConnectActive)
			{
				// First, render all dirty settings, highlighting the active one
				for (const USFSubsystem::EAutoConnectSetting Setting : DirtySettings)
				{
					const bool bIsCurrent = Setting == Subsystem->CurrentAutoConnectSetting;
					Lines.Add(FText::Format(LOCTEXT("HUD_SettingsActive", "Settings: {0}{1}"),
						FText::FromString(Subsystem->GetAutoConnectSettingDisplayString(Setting)),
						FText::FromString(bIsCurrent ? TEXT("*") : TEXT(""))).ToString());
				}

				// If the current setting is not dirty (matches config), still show it as active
				if (!DirtySettings.Contains(Subsystem->CurrentAutoConnectSetting))
				{
					Lines.Add(FText::Format(LOCTEXT("HUD_SettingsCurrent", "Settings: {0}*"),
						FText::FromString(Subsystem->GetAutoConnectSettingDisplayString())).ToString());
				}
			}
			else
			{
				// When not in settings mode, show all dirty settings without highlight
				for (const USFSubsystem::EAutoConnectSetting Setting : DirtySettings)
				{
					Lines.Add(FText::Format(LOCTEXT("HUD_Settings", "Settings: {0}"),
						FText::FromString(Subsystem->GetAutoConnectSettingDisplayString(Setting))).ToString());
				}
			}
		}
	}

	// Issue #487: factory daisy chaining is a per-build Smart Panel override, not part of the
	// U-held pole settings cycle (factories use U for recipes). Keep the HUD passive: show the
	// effective value when a chain is planned or when the player has overridden the default.
	if (AFGHologram* ActiveHologram = Subsystem->GetActiveHologram();
		ActiveHologram && Subsystem->IsScaleDaisyChainAvailable(ActiveHologram))
	{
		const bool bPlanned = SFScalingSpecExpansion::HasScaleDaisyChainRow(ActiveHologram->GetBuildClass(), State);
		if (bPlanned || Subsystem->IsScaleDaisyChainPowerOverrideDirty())
		{
			const bool bEnabled = Subsystem->GetAutoConnectRuntimeSettings().bScaleDaisyChainPower;
			Lines.Add(FText::Format(LOCTEXT("HUD_ScaleDaisyChain", "Power Chain: {0}"),
				FText::FromString(bEnabled ? TEXT("ON") : TEXT("OFF"))).ToString());
		}
	}

	// Value-adjust readout. While walking, these scroll controls drive the ACTIVE SEGMENT (RouteWalkValueAdjust),
	// so show that segment's LIVE adjusters here instead of the grid counter — which the walk never touches, so it
	// sat frozen (the "spacing/rotation/steps not updating" report). Off-walk it's the grid as before. '*' marks the
	// mode currently being scrolled (renders yellow), matching the grid rows below.
	const ESFLatchedTransformMode Adjustment = Subsystem->GetEffectiveScalingAdjustment();
	if (bWalkActive)
	{
		USFWalkService* WalkSvc = Subsystem->GetWalkService();
		const TArray<FSFWalkSegmentView> WViews = WalkSvc ? WalkSvc->GetSegmentViews() : TArray<FSFWalkSegmentView>();
		const FSFWalkSegmentView* AV = nullptr;
		for (const FSFWalkSegmentView& V : WViews) { if (V.bActive) { AV = &V; break; } }
		if (AV)
		{
			const bool bSpc = Subsystem->IsSpacingModeActive();
			const bool bRot = Subsystem->IsRotationModeActive();
			const bool bStp = Subsystem->IsStepsModeActive();
			const bool bStg = Subsystem->IsStaggerModeActive();
			// Advance is always shown (every segment has one); Turn/Rise/Shift show when held or non-zero.
			Lines.Add(FText::Format(LOCTEXT("HUD_WalkAdvance", "Advance{0}: {1}m"),
				FText::FromString(bSpc ? TEXT("*") : TEXT("")),
				FText::FromString(FString::Printf(TEXT("%.1f"), AV->Advance / 100.0f))).ToString());
			if (bRot || !FMath::IsNearlyZero(AV->TurnDegrees))
			{
				Lines.Add(FText::Format(LOCTEXT("HUD_WalkTurn", "Turn{0}: {1}°"),
					FText::FromString(bRot ? TEXT("*") : TEXT("")),
					FText::FromString(FString::Printf(TEXT("%.1f"), AV->TurnDegrees))).ToString());
			}
			if (bStp || !FMath::IsNearlyZero(AV->Rise))
			{
				Lines.Add(FText::Format(LOCTEXT("HUD_WalkRise", "Rise{0}: {1}m"),
					FText::FromString(bStp ? TEXT("*") : TEXT("")),
					FText::FromString(FString::Printf(TEXT("%.1f"), AV->Rise / 100.0f))).ToString());
			}
			if (bStg || !FMath::IsNearlyZero(AV->Shift))
			{
				Lines.Add(FText::Format(LOCTEXT("HUD_WalkShift", "Shift{0}: {1}m"),
					FText::FromString(bStg ? TEXT("*") : TEXT("")),
					FText::FromString(FString::Printf(TEXT("%.1f"), AV->Shift / 100.0f))).ToString());
			}
		}
	}
	else
	{
	// Spacing lines
	const bool bSpacingActive = Adjustment == ESFLatchedTransformMode::Spacing;
	const ESFScaleAxis SpacingAxis = Subsystem->GetEffectiveSpacingAxis();
	// [#209] Player Relative: the ACTIVE row is labeled by its ROLE (Forward/Lateral/Vertical -
	// what the wheel drives; re-tap cycles it). Inactive rows keep absolute axis labels.
	const bool bPRRoles = Subsystem->IsPlayerRelativeEnabled();
    // Show when value is non-zero (negatives allowed) or while held on active axis
    const bool bShowSpacingX = (State.SpacingX != 0) || (bSpacingActive && SpacingAxis == ESFScaleAxis::X);
    const bool bShowSpacingY = (State.SpacingY != 0) || (bSpacingActive && SpacingAxis == ESFScaleAxis::Y);
    const bool bIsExtendActive = Subsystem->IsExtendModeActive();
    const bool bShowSpacingZ = ((State.SpacingZ != 0) || (bSpacingActive && SpacingAxis == ESFScaleAxis::Z));
	bool bAnySpacingPrinted = false;
	if (bShowSpacingX)
	{
		const bool bIsActive = (bSpacingActive && SpacingAxis == ESFScaleAxis::X);
		if (bIsActive && bPRRoles)
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_SpacingRole", "Spacing [{0}]*: {1}m"),
				SF_TransformRoleLabel(Subsystem->GetSpacingRole(), bIsExtendActive),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.SpacingX / 100.0f))).ToString());
		}
		else
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_SpacingX", "Spacing [X]{0}: {1}m"),
				FText::FromString(bIsActive ? TEXT("*") : TEXT("")),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.SpacingX / 100.0f))).ToString());
		}
		bAnySpacingPrinted = true;
	}
	if (bShowSpacingY)
	{
		const bool bIsActive = (bSpacingActive && SpacingAxis == ESFScaleAxis::Y);
		if (bIsActive && bPRRoles)
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_SpacingRole", "Spacing [{0}]*: {1}m"),
				SF_TransformRoleLabel(Subsystem->GetSpacingRole(), bIsExtendActive),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.SpacingY / 100.0f))).ToString());
		}
		else
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_SpacingY", "Spacing [Y]{0}: {1}m"),
				FText::FromString(bIsActive ? TEXT("*") : TEXT("")),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.SpacingY / 100.0f))).ToString());
		}
		bAnySpacingPrinted = true;
	}
	if (bShowSpacingZ)
	{
		const bool bIsActive = (bSpacingActive && SpacingAxis == ESFScaleAxis::Z);
		if (bIsActive && bPRRoles)
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_SpacingRole", "Spacing [{0}]*: {1}m"),
				SF_TransformRoleLabel(Subsystem->GetSpacingRole(), bIsExtendActive),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.SpacingZ / 100.0f))).ToString());
		}
		else
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_SpacingZ", "Spacing [Z]{0}: {1}m"),
				FText::FromString(bIsActive ? TEXT("*") : TEXT("")),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.SpacingZ / 100.0f))).ToString());
		}
		bAnySpacingPrinted = true;
	}
	if (bSpacingActive && !bAnySpacingPrinted)
	{
		Lines.Add(LOCTEXT("HUD_SpacingDefault", "Spacing*: 0.0m").ToString());
	}

	// Steps lines
	const bool bStepsActive = Adjustment == ESFLatchedTransformMode::Steps;
	const ESFScaleAxis StepsAxis = Subsystem->GetEffectiveStepsAxis();
    // Show when value is non-zero (negatives allowed) or while held on active axis
    const bool bShowStepsX = (State.StepsX != 0) || (bStepsActive && StepsAxis == ESFScaleAxis::X);
    const bool bShowStepsY = (State.StepsY != 0) || (bStepsActive && StepsAxis == ESFScaleAxis::Y);
	bool bAnyStepsPrinted = false;
	if (bShowStepsX)
	{
		const bool bIsActive = (bStepsActive && StepsAxis == ESFScaleAxis::X);
		if (bIsActive && bPRRoles)
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_StepsRole", "Steps [{0}]*: {1}m"),
				SF_TransformRoleLabel(Subsystem->GetStepsRole(), bIsExtendActive),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.StepsX / 100.0f))).ToString());
		}
		else
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_StepsX", "Steps [X]{0}: {1}m columns"),
				FText::FromString(bIsActive ? TEXT("*") : TEXT("")),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.StepsX / 100.0f))).ToString());
		}
		bAnyStepsPrinted = true;
	}
	if (bShowStepsY)
	{
		const bool bIsActive = (bStepsActive && StepsAxis == ESFScaleAxis::Y);
		if (bIsActive && bPRRoles)
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_StepsRole", "Steps [{0}]*: {1}m"),
				SF_TransformRoleLabel(Subsystem->GetStepsRole(), bIsExtendActive),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.StepsY / 100.0f))).ToString());
		}
		else
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_StepsY", "Steps [Y]{0}: {1}m rows"),
				FText::FromString(bIsActive ? TEXT("*") : TEXT("")),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.StepsY / 100.0f))).ToString());
		}
		bAnyStepsPrinted = true;
	}
	if (bStepsActive && !bAnyStepsPrinted)
	{
		Lines.Add(LOCTEXT("HUD_StepsDefault", "Steps*: 0.0m").ToString());
	}

	// Stagger lines (suppress entirely during Extend — stagger is blocked)
	const bool bStaggerActive = !bIsExtendActive && Adjustment == ESFLatchedTransformMode::Stagger;
	const ESFScaleAxis StaggerAxis = Subsystem->GetEffectiveStaggerAxis();
    // Show when value is non-zero (negatives allowed) or while held on active axis
    const bool bShowStaggerX = !bIsExtendActive && ((State.StaggerX != 0) || (bStaggerActive && StaggerAxis == ESFScaleAxis::X));
    const bool bShowStaggerY = !bIsExtendActive && ((State.StaggerY != 0) || (bStaggerActive && StaggerAxis == ESFScaleAxis::Y));
    const bool bShowStaggerZX = !bIsExtendActive && ((State.StaggerZX != 0) || (bStaggerActive && StaggerAxis == ESFScaleAxis::ZX));
    const bool bShowStaggerZY = !bIsExtendActive && ((State.StaggerZY != 0) || (bStaggerActive && StaggerAxis == ESFScaleAxis::ZY));
	bool bAnyStaggerPrinted = false;
	// [#209] PR active-row label carries family + role ("Stagger [Stack/Forward]*") - with the
	// axis token replaced by the role, Stack/Flat would otherwise vanish from the HUD (and Num0
	// toggles it, so it must stay visible).
	const FText StaggerFamilyLabel = (StaggerAxis == ESFScaleAxis::ZX || StaggerAxis == ESFScaleAxis::ZY)
		? LOCTEXT("HUD_StaggerFamilyStack", "Stack")
		: LOCTEXT("HUD_StaggerFamilyFlat", "Flat");
	if (bShowStaggerX)
	{
		const bool bIsActive = (bStaggerActive && StaggerAxis == ESFScaleAxis::X);
		if (bIsActive && bPRRoles)
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_StaggerRole", "Stagger [{0}/{1}]*: {2}m"),
				StaggerFamilyLabel, SF_PlayerRelativeRoleLabel(Subsystem->GetStaggerRole()),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.StaggerX / 100.0f))).ToString());
		}
		else
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_StaggerX", "Stagger [X]{0}: {1}m sideways"),
				FText::FromString(bIsActive ? TEXT("*") : TEXT("")),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.StaggerX / 100.0f))).ToString());
		}
		bAnyStaggerPrinted = true;
	}
	if (bShowStaggerY)
	{
		const bool bIsActive = (bStaggerActive && StaggerAxis == ESFScaleAxis::Y);
		if (bIsActive && bPRRoles)
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_StaggerRole", "Stagger [{0}/{1}]*: {2}m"),
				StaggerFamilyLabel, SF_PlayerRelativeRoleLabel(Subsystem->GetStaggerRole()),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.StaggerY / 100.0f))).ToString());
		}
		else
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_StaggerY", "Stagger [Y]{0}: {1}m forward"),
				FText::FromString(bIsActive ? TEXT("*") : TEXT("")),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.StaggerY / 100.0f))).ToString());
		}
		bAnyStaggerPrinted = true;
	}
	if (bShowStaggerZX)
	{
		const bool bIsActive = (bStaggerActive && StaggerAxis == ESFScaleAxis::ZX);
		if (bIsActive && bPRRoles)
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_StaggerRole", "Stagger [{0}/{1}]*: {2}m"),
				StaggerFamilyLabel, SF_PlayerRelativeRoleLabel(Subsystem->GetStaggerRole()),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.StaggerZX / 100.0f))).ToString());
		}
		else
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_StaggerZX", "Stagger [ZX]{0}: {1}m shift forward"),
				FText::FromString(bIsActive ? TEXT("*") : TEXT("")),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.StaggerZX / 100.0f))).ToString());
		}
		bAnyStaggerPrinted = true;
	}
	if (bShowStaggerZY)
	{
		const bool bIsActive = (bStaggerActive && StaggerAxis == ESFScaleAxis::ZY);
		if (bIsActive && bPRRoles)
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_StaggerRole", "Stagger [{0}/{1}]*: {2}m"),
				StaggerFamilyLabel, SF_PlayerRelativeRoleLabel(Subsystem->GetStaggerRole()),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.StaggerZY / 100.0f))).ToString());
		}
		else
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_StaggerZY", "Stagger [ZY]{0}: {1}m shift sideways"),
				FText::FromString(bIsActive ? TEXT("*") : TEXT("")),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.StaggerZY / 100.0f))).ToString());
		}
		bAnyStaggerPrinted = true;
	}
	if (bStaggerActive && !bAnyStaggerPrinted)
	{
		Lines.Add(LOCTEXT("HUD_StaggerDefault", "Stagger*: 0.0m").ToString());
	}

	// Rotation lines (radial/arc placement). Rotation is ALWAYS yaw; RotationAxis is the
	// PROGRESSION axis (X-clones vs Y-rows), never Z. Show the row whenever rotation is active
	// or a non-zero angle is set — NOT gated on a specific axis value.
	const bool bRotationActive = Adjustment == ESFLatchedTransformMode::Rotation;
	const ESFScaleAxis RotationAxis = Subsystem->GetEffectiveRotationAxis();
	// [#209] Under PR while held, the label is the ROLE (Forward/Lateral progression); otherwise
	// the absolute progression axis.
	const FText RotationAxisLabelText = (bRotationActive && Subsystem->IsPlayerRelativeEnabled())
		? SF_TransformRoleLabel(Subsystem->GetRotationRole(), bIsExtendActive)
		: FText::FromString((RotationAxis == ESFScaleAxis::Y) ? TEXT("Y") : TEXT("X"));
	const bool bShowRotationZ = !FMath::IsNearlyZero(State.RotationZ) || bRotationActive;
	bool bAnyRotationPrinted = false;
	if (bShowRotationZ)
	{
		const bool bIsActive = bRotationActive;

		// DESIGN DECISION: Show degrees + abbreviated calculated info
		// Calculate radius and buildings-per-circle for user reference
		const float Radius = SF_BaseRowRadius(*Subsystem.Get(), State) / 100.0f;
		int32 BuildingsPerCircle = (FMath::Abs(State.RotationZ) > KINDA_SMALL_NUMBER)
			? FMath::RoundToInt(360.0f / FMath::Abs(State.RotationZ))
			: 0;

		if (Radius > 0.0f && BuildingsPerCircle > 0)
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_RotationZFull", "Rotation [{0}]{1}: {2}\u00B0 (R={3}m, {4}/circle)"),
				RotationAxisLabelText,
				FText::FromString(bIsActive ? TEXT("*") : TEXT("")),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.RotationZ)),
				FText::FromString(FString::Printf(TEXT("%.1f"), Radius)),
				FText::AsNumber(BuildingsPerCircle)).ToString());
		}
		else
		{
			Lines.Add(FText::Format(LOCTEXT("HUD_RotationZ", "Rotation [{0}]{1}: {2}\u00B0"),
				RotationAxisLabelText,
				FText::FromString(bIsActive ? TEXT("*") : TEXT("")),
				FText::FromString(FString::Printf(TEXT("%.1f"), State.RotationZ))).ToString());
		}
		bAnyRotationPrinted = true;
	}
	if (bRotationActive && !bAnyRotationPrinted)
	{
		Lines.Add(LOCTEXT("HUD_RotationDefault", "Rotation*: 0.0\u00B0").ToString());
	}
	}   // end else (!bWalkActive) \u2014 grid value-adjust readout

	// Resolve the live input mappings, including player remaps. The HUD does not
	// invent another keybind or duplicate Player Relative axis resolution.
	const TCHAR* HintAction = nullptr;
	FText HintLabel;
	if (Adjustment == ESFLatchedTransformMode::Spacing) {HintAction = TEXT("Spacing_Mode"); HintLabel = LOCTEXT("HUD_Hint_Spacing", "Adjust spacing");}
	else if (Adjustment == ESFLatchedTransformMode::Steps) {HintAction = TEXT("Steps_Mode"); HintLabel = LOCTEXT("HUD_Hint_Steps", "Adjust steps");}
	else if (Adjustment == ESFLatchedTransformMode::Stagger) {HintAction = TEXT("Stagger_Mode"); HintLabel = LOCTEXT("HUD_Hint_Stagger", "Adjust stagger");}
	else if (Adjustment == ESFLatchedTransformMode::Rotation) {HintAction = TEXT("Rotation_Mode"); HintLabel = LOCTEXT("HUD_Hint_Rotation", "Adjust rotation");}
	if (HintAction && !bWalkActive)
	{
		APlayerController* Controller = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
		ULocalPlayer* Player = Controller ? Controller->GetLocalPlayer() : nullptr;
		auto* Input = Player ? Player->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
		if (Input)
		{
			static TMap<FString,TWeakObjectPtr<UInputAction>> Actions;
			auto KeyFor = [&](const FString& Name)
			{
				auto& Cached = Actions.FindOrAdd(Name);
				if (!Cached.IsValid()) Cached = LoadObject<UInputAction>(nullptr, *FString::Printf(TEXT("/SmartFoundations/SmartFoundations/Input/Actions/IA_Smart_%s.IA_Smart_%s"), *Name, *Name));
				if (Cached.IsValid()) for (const FKey& Key : Input->QueryKeysMappedToAction(Cached.Get())) if (!Key.IsGamepadKey()) return Key;
				return FKey();
			};
			const FKey Modifier = KeyFor(HintAction), Adjust = KeyFor(TEXT("MouseWheel"));
			if (Modifier.IsValid() && Adjust.IsValid())
			{
				const FText AdjustKeyLabel = Adjust == EKeys::MouseWheelAxis ? LOCTEXT("HUD_Hint_Scroll", "Scroll") : Adjust.GetDisplayName();
				const FText Binding = FText::Format(LOCTEXT("HUD_Hint_Chord", "{0} + {1}"), Modifier.GetDisplayName(), AdjustKeyLabel);
				Lines.Add(FString(SFHud::HintLinePrefix) + HintLabel.ToString() + TEXT("\t") + Binding.ToString());
			}
		}
	}
	const FString FirstLine = FString::Join(Lines, TEXT("\n"));
	const FString SecondLine = TEXT("");
	return TPair<FString, FString>(FirstLine, SecondLine);
}

void USFHudService::UpdateLiftHeight(float LiftHeight, float WorldHeight)
{
	CachedLiftHeight = LiftHeight;
	CachedWorldHeight = WorldHeight;
}

void USFHudService::ClearLiftHeight()
{
	CachedLiftHeight = 0.0f;
	CachedWorldHeight = 0.0f;
}

void USFHudService::ResetState()
{
	// Clear all cached display text
	CurrentCounterText.Empty();

	// Clear lift height
	CachedLiftHeight = 0.0f;
	CachedWorldHeight = 0.0f;

	UE_LOG(LogSmartUI, Verbose, TEXT("HUD state reset for new hologram"));
}

#undef LOCTEXT_NAMESPACE
