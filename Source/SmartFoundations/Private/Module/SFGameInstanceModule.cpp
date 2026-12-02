// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "SFGameInstanceModule.h"
#include "SmartFoundations.h"

// Force UHT to parse these classes so AccessTransformers apply
#include "Hologram/FGHologram.h"
#include "Hologram/FGConveyorBeltHologram.h"
#include "Hologram/FGConveyorAttachmentHologram.h"
#include "Hologram/FGSplineHologram.h"
#include "Hologram/FGBuildableHologram.h"
#include "Hologram/FGBlueprintHologram.h"
#include "Hologram/FGConveyorPoleHologram.h"      // #341: belt-support parent hologram (covers stackable/wall/ceiling)
#include "Hologram/FGPoleHologram.h"              // [MP-SPEC] multi-step gate: pole height step
#include "Hologram/FGFloodlightHologram.h"        // [MP-SPEC] multi-step gate: floodlight angle step
#include "Hologram/FGStandaloneSignHologram.h"    // [MP-SPEC] multi-step gate: sign height step
#include "Holograms/Logistics/SFConveyorBeltHologram.h"  // #341: DrainStackBuiltConveyors
#include "FGConstructDisqualifier.h"
#include "FGCentralStorageSubsystem.h"
#include "FGGameState.h"
#include "Core/SF_ATAnchor.h"

// SML hooking for cost aggregation and blueprint construct
#include "Patching/NativeHookManager.h"
#include "Subsystem/SFSubsystem.h"
#include "Services/SFRecipeManagementService.h"
#include "Services/SFChainActorService.h"  // [CHAIN-FIX] post-construct chain-hygiene sweep
#include "Features/AutoConnect/SFAutoConnectService.h"
#include "Features/Extend/SFExtendService.h"
#include "Features/Scaling/SFWallOutletPlacement.h"
#include "Features/Dismantle/SFLightweightGroupRefund.h"
#include "Features/Dismantle/Net/SFActorGroupRefundPreview.h"
#include "Features/Dismantle/Net/SFBlueprintGroupReplication.h"

// #513: all-mode construct payload guard
#include "Equipment/FGBuildGunBuild.h"        // UFGBuildGunStateBuild::InternalConstructHologram / GetHologram
#include "Equipment/FGBuildGun.h"             // [#368] AFGBuildGun::GetBuildGunStateFor / EBuildGunState
#include "FGCharacterPlayer.h"                // [#368] AFGCharacterPlayer::GetBuildGun
#include "Buildables/FGBuildableManufacturer.h" // [#368] UFGManufacturerClipboardSettings
#include "FGGameUserSettings.h" // [#484] FG.SampleCopySettings fallback gate on remote clients
#include "FGFactoryClipboard.h"
#include "FGRecipe.h"                         // [#368] UFGRecipe
#include "UObject/StrongObjectPtr.h"
#include "Core/Net/SFNetworkHelper.h"     // FSFNetworkHelper::IsClient
#include "Engine/Engine.h"                     // GEngine on-screen message

// MP spec-based construction: class-agnostic hooks + RCO spec staging
#include "Holograms/Core/SFScalingSpecExpansion.h"
#include "Data/SFBuildableSizeRegistry.h"
#include "Data/SFHologramDataRegistry.h"   // [EXTEND-MP] JsonCloneId wiring anchors post-construct
#include "Subsystem/SFHologramHelperService.h"
#include "Core/Net/SFRCO.h"
#include "FGPlayerController.h"
#include "FGBlueprintProxy.h"   // server-side Smart Dismantle group for spec-built grids

// For chain actor rebuilding
#include "Buildables/FGBuildableFactory.h"   // [EXTEND-MP] commit wiring pass anchor
#include "TimerManager.h"                    // [EXTEND-MP] next-tick commit wiring pass
#include "Buildables/FGBuildableConveyorBase.h"
#include "Buildables/FGBuildableConveyorBelt.h"
#include "Buildables/FGBuildableConveyorLift.h"
#include "FGBuildableSubsystem.h"
#include "FGConveyorChainActor.h"
#include "Hologram/FGWallAttachmentHologram.h"        // [#364-MP] wall-support server re-validation
#include "Buildables/FGBuildableBlueprintDesigner.h"  // [#365-MP] designer containment re-derive
#include "EngineUtils.h"                              // [#365-MP] TActorIterator over designers

// Tiny linker anchor to ensure StaticClass() is referenced
static void SF_ForceUHT_SeeFGHolograms()
{
    (void)AFGHologram::StaticClass();
    (void)AFGConveyorBeltHologram::StaticClass();
    (void)AFGSplineHologram::StaticClass();
}

// Force UHT to include the anchor class in reflection graph
static void SF_ForceUHT_SeeAnchor()
{
    (void)USF_ATAnchor::StaticClass();
}

USFGameInstanceModule::USFGameInstanceModule()
{
	// Blueprint will set bRootModule = true
	// C++ class is Abstract and should not set root module flag
}

void USFGameInstanceModule::DispatchLifecycleEvent(ELifecyclePhase Phase)
{
	Super::DispatchLifecycleEvent(Phase);

	if (Phase == ELifecyclePhase::POST_INITIALIZATION)
	{
		UE_LOG(LogSmartFoundations, Log, TEXT("Smart! GameInstanceModule: POST_INITIALIZATION - Registering Smart! configuration"));

		// Smart! configuration is declared declaratively in SFGameInstanceModule_BP's
		// ModConfigurations array (EditDefaultsOnly) and is registered with the ConfigManager
		// automatically by UGameInstanceModule::RegisterDefaultContent during the INITIALIZATION
		// lifecycle phase (which runs before this POST_INITIALIZATION). Do NOT re-add it here:
		// a runtime ModConfigurations.Add is redundant and duplicates the entry in the live module
		// instance. The blueprint's ModConfigurations array is the single source of truth.
		// (The empty config menu under 1.2 was a separate issue, fixed in the Smart_Config asset:
		// its RootSection had bHidden=true, which the 1.2 Mods menu uses to skip the property tree.)

		// #348: cost-aggregation GetCost hook removed - auto-connect belts/pipes are child
		// holograms, so vanilla GetCost(includeChildren) already counts them (no manual add).

		// Register SML hook for blueprint construct (chain actor rebuilding like AutoLink)
		RegisterBlueprintConstructHook();

		// #341: Register SML hook on the belt-support parent Construct (in-frame chain registration;
		// one hook covers stackable / wall / ceiling - see RegisterBeltSupportConstructHook).
		RegisterBeltSupportConstructHook();

		// #513: refuse an oversized serialized Smart-grid payload before construction in every net mode,
		// retaining the active preview so the player can scale down. Backstop for the client chunker below.
		RegisterConstructPayloadGuardHook();

		// MP Slice 0 chunking: shrink an oversized client grid to a fit-in-one-RPC chunk at the fire handler,
		// before vanilla serializes (Increment 1 = single-chunk proof). See the method comment.
		RegisterClientGridChunkFireHook();

		// MP spec-based scaling construction (class-agnostic hook path - covers ALL scalable
		// buildables including BP hologram wrappers, no hologram swap). See the method comment.
		RegisterSpecConstructionHooks();
		FSFWallOutletPlacement::RegisterHooks();
		FSFLightweightGroupRefund::RegisterHooks();
		FSFActorGroupRefundPreview::RegisterHooks();
		FSFBlueprintGroupReplication::RegisterHooks();

		// [#368/#279] Wire the orphaned holster cleanup to the real build-gun unequip event.
		RegisterBuildGunUnequipHook();

		// [#489] Let vanilla's clipboard decision govern implicit recipe/shard/Somersloop capture.
		RegisterBuildGunClipboardSampleHook();

		// [#162/#429] Consume wheel rotation at the build-gun chokepoint while Smart! owns the
		// moment (fixes the InfiniteNudge rotate-while-scaling conflict). See the header comment.
		RegisterBuildGunScrollSuppressionHook();

		// [#478/#342] Deterministic Extend pin toggle at the Hold key's lock seam; the polled
		// unlock-detection it replaces false-pinned Extend on one side of a chain.
		RegisterExtendHologramLockHook();

		// [#470] Registry-disabled validation must actually disable vanilla child holograms'
		// CheckValidPlacement (false creature/materials errors on scaled Extend). See header.
		RegisterManagedHologramValidationHook();

	}
}

// #348: The GetCost aggregation hook was removed. Smart's auto-connect belts and pipe junctions
// are now child holograms (tagged SF_BeltAutoConnectChild / SF_PipeAutoConnectChild and AddChild'd
// to the distributor/junction), so vanilla AFGHologram::GetCost(includeChildren) - which the build
// gun's affordability path uses - already counts them. The old hook also added
// GetBeltPreviewsCost/GetPipePreviewsCost on top of that base cost, double-counting the auto-connect
// belt and pipe cost in the build-gun preview (placement charged 2x the dismantle refund). With
// the children counted by vanilla, that manual addition is redundant, so the hook is gone.

void USFGameInstanceModule::RegisterBlueprintConstructHook()
{
    // Native Blueprint construction owns its returned conveyors' registration.
    // The former global Construct-AFTER bounce also touched vanilla Blueprints
    // and inferred a mutation fence from a synchronous return. No hook is needed.
    // Smart's additional conveyor edges are owned by their construction adapter.
}

// Drain the placement-local stack bookkeeping after native construction. Each
// conveyor was configured before its own BeginPlay and registered natively.
static void SF_RegisterStackBuiltRunInFrame(AFGBuildableHologram* Hologram, const TCHAR* /*HookLabel*/)
{
    if (!Hologram || Hologram->GetHologramChildren().IsEmpty()) return;
    TArray<AFGBuildableConveyorBase*> Built;
    ASFConveyorBeltHologram::DrainStackBuiltConveyors(Built);
    // Do not Remove/Add already registered belts merely because they connect.
    // This is bookkeeping only, not a chain settlement or success claim.
}

void USFGameInstanceModule::RegisterBeltSupportConstructHook()
{
	// SML Hook: AFGConveyorPoleHologram::Construct (AFTER) - covers ALL belt-support pole grids:
	// stackable poles, wall poles, and ceiling mounts.  [#341]
	//
	// IMPORTANT (verified live 2026-06-08): AFGConveyorPoleHologram does NOT override Construct, so the hooked
	// method resolves to the base AFGBuildableHologram::Construct, and SML's vtable patch is broad enough that
	// this single hook fires for sibling belt-support hologram classes too - confirmed by the log firing on
	// Holo_ConveyorWallAttachment_C and Holo_ConveyorCeilingAttachment_C, not just stackable poles. So one hook
	// suffices; a separate AFGWallAttachmentHologram hook was redundant and removed. The handler is typed
	// AFGBuildableHologram* to match the base method. The GetHologramChildren()>0 + DrainStackBuiltConveyors()
	// guards make it a cheap no-op for any other hologram the broad patch may also fire for.
	SUBSCRIBE_METHOD_VIRTUAL_AFTER(
		AFGConveyorPoleHologram::Construct,
		GetMutableDefault<AFGConveyorPoleHologram>(),
		[](AActor* returnValue, AFGBuildableHologram* hologram, TArray<AActor*>& out_children, FNetConstructionID NetConstructionID)
		{
			SF_RegisterStackBuiltRunInFrame(hologram, TEXT("BELT-SUPPORT"));
		}
	);

	UE_LOG(LogSmartFoundations, Verbose, TEXT("✅ AFGConveyorPoleHologram::Construct hook registered (#341 belt-support construction bookkeeping: stackable/wall/ceiling)"));
}

// [#368] Sync the player's vanilla build-gun clipboard recipe so vanilla's PasteSettings applies the
// SAME recipe Smart's spec-construction does. See the header for the full rationale. Friend access to
// UFGBuildGunStateBuild::mSampledClipboardSettings comes from Config/AccessTransformers.ini.
void USFGameInstanceModule::SetBuildStateClipboardRecipe(AFGCharacterPlayer* Player, TSubclassOf<UFGRecipe> Recipe)
{
	if (!Player)
	{
		return;
	}
	AFGBuildGun* Gun = Player->GetBuildGun();
	if (!Gun)
	{
		return;
	}
	// Resolve the BUILD state object directly (not GetCurrentState) so this works even when the gun
	// has already left build state on holster - the clear path needs that.
	UFGBuildGunStateBuild* BuildState = Cast<UFGBuildGunStateBuild>(Gun->GetBuildGunStateFor(EBuildGunState::BGS_BUILD));
	if (!BuildState)
	{
		return;
	}

	if (!Recipe)
	{
		// Clear: restore recipe-less placement. Only drop a manufacturer clipboard Smart may have set;
		// never stomp a non-manufacturer sampled clipboard the player legitimately holds.
		if (Cast<UFGManufacturerClipboardSettings>(BuildState->mSampledClipboardSettings))
		{
			BuildState->mSampledClipboardSettings = nullptr;
		}
		return;
	}

	// Read-modify-write: change only the recipe, preserving any sampled overclock/Somersloop on an
	// existing manufacturer clipboard. Create a neutral clipboard if there isn't one yet.
	UFGManufacturerClipboardSettings* Settings = Cast<UFGManufacturerClipboardSettings>(BuildState->mSampledClipboardSettings);
	if (!Settings)
	{
		Settings = NewObject<UFGManufacturerClipboardSettings>(BuildState);
		Settings->mTargetPotential = 1.0f;
		Settings->mTargetProductionBoost = 0.0f;
		Settings->mReachablePotential = 1.0f;
		Settings->mReachableProductionBoost = 0.0f;
		Settings->mOverclockingShardDescriptor = nullptr;
		Settings->mProductionBoostShardDescriptor = nullptr;
		BuildState->mSampledClipboardSettings = Settings;
	}
	Settings->mRecipe = Recipe;
}

void USFGameInstanceModule::RegisterBuildGunUnequipHook()
{
	// [#368/#279] AFGBuildGun::UnEquip fires on a true holster (weapon in hand / different equipment),
	// unlike just opening the build menu. We hold the gun here, so the build state (and its clipboard)
	// is reachable even though the player is leaving build mode. This is the live trigger the orphaned
	// USFSubsystem::OnBuildGunUnequipped() always needed.
	SUBSCRIBE_METHOD_VIRTUAL_AFTER(
		AFGBuildGun::UnEquip,
		GetMutableDefault<AFGBuildGun>(),
		[](AFGBuildGun* self)
		{
			if (!self)
			{
				return;
			}

			AFGCharacterPlayer* Instigator = self->GetInstigatorCharacter();

			// Confirmed 2026-06-20: the instigator is ALWAYS detached by the time this AFTER hook runs
			// (logged instigator=None / locallyControlled=NO on every holster in a live SP test) - which
			// is why the original "bail if !Player" gate never cleared the recipe. The local-build-gun
			// fallback below is the real working path. Verbose: kept for future diagnosis, quiet by default.
			UE_LOG(LogSmartFoundations, Verbose,
				TEXT("[#392] AFGBuildGun::UnEquip: gun=%s instigator=%s locallyControlled=%s"),
				*GetNameSafe(self), *GetNameSafe(Instigator),
				(Instigator && Instigator->IsLocallyControlled()) ? TEXT("YES") : TEXT("NO"));

			// Local player only - never react to another player's replicated unequip on a listen host.
			// The instigator can be detached mid-UnEquip (our AFTER hook runs after the body), so a hard
			// "bail if instigator null" would silently skip the holster clear in exactly the case we care
			// about. When the instigator is gone, match this gun against the LOCAL player's build gun
			// instead: that stays correct on a listen host (a remote player's gun won't match) and on a
			// dedicated server (no local controller -> never matches), while still firing in SP/client.
			bool bIsLocal = false;
			if (Instigator)
			{
				bIsLocal = Instigator->IsLocallyControlled();
			}
			else if (UWorld* World = self->GetWorld())
			{
				if (APlayerController* PC = World->GetFirstPlayerController())
				{
					if (PC->IsLocalController())
					{
						AFGCharacterPlayer* LocalChar = Cast<AFGCharacterPlayer>(PC->GetPawn());
						bIsLocal = (LocalChar && LocalChar->GetBuildGun() == self);
					}
				}
			}
			if (!bIsLocal)
			{
				return;
			}

			// Clear the LOCAL build-gun clipboard recipe directly via this gun (reliable mid-unequip).
			if (UFGBuildGunStateBuild* BuildState = Cast<UFGBuildGunStateBuild>(self->GetBuildGunStateFor(EBuildGunState::BGS_BUILD)))
			{
				if (Cast<UFGManufacturerClipboardSettings>(BuildState->mSampledClipboardSettings))
				{
					BuildState->mSampledClipboardSettings = nullptr;
				}
			}

			// Run the holster cleanup: clears Smart's remembered recipe (HUD resets) and fires the
			// per-player RCO to clear the SERVER's clipboard copy, plus the existing context cleanup.
			if (USFSubsystem* Subsystem = USFSubsystem::Get(self->GetWorld()))
			{
				Subsystem->OnBuildGunUnequipped();
			}
		});

	UE_LOG(LogSmartFoundations, Verbose, TEXT("[#392] AFGBuildGun::UnEquip hook registered (holster recipe + clipboard clear)"));
}

void USFGameInstanceModule::RecreateSampledBuildHologram(UFGBuildGunStateBuild& BuildState, TSubclassOf<UFGRecipe> Recipe)
{
	if (!Recipe || BuildState.GetActiveRecipe() != Recipe)
	{
		return;
	}

	// Clearing the recipe normally clears the native clipboard and sampled swatch. The
	// Water Extractor is switching preview implementations within the same build session.
	const TStrongObjectPtr<UFGFactoryClipboardSettings> Clipboard(BuildState.mSampledClipboardSettings.Get());
	const bool bSampledCustomization = BuildState.mHasSampledCustomizationData;
	const FFactoryCustomizationData Customization = BuildState.mSampledCustomizationData;
	const auto RestoreSample = [&]()
	{
		BuildState.mSampledClipboardSettings = Clipboard.Get();
		BuildState.mHasSampledCustomizationData = bSampledCustomization;
		if (bSampledCustomization)
		{
			BuildState.mSampledCustomizationData = Customization;
		}
	};
	BuildState.SetActiveRecipe(nullptr);
	RestoreSample();
	BuildState.SetActiveRecipe(Recipe);
	RestoreSample();
	if (bSampledCustomization)
	{
		if (auto* Hologram = Cast<AFGBuildableHologram>(BuildState.GetHologram()))
		{
			Hologram->SetCustomizationData(Customization);
		}
	}
}

static USFRecipeManagementService* SF_GetLocalRecipeService(UFGBuildGunStateBuild* BuildState)
{
	AFGBuildGun* Gun = BuildState ? BuildState->GetBuildGun() : nullptr;
	AFGCharacterPlayer* Player = Gun ? Gun->GetInstigatorCharacter() : nullptr;
	if (!Player || !Player->IsLocallyControlled())
	{
		return nullptr;
	}

	USFSubsystem* Subsystem = USFSubsystem::Get(Gun->GetWorld());
	return Subsystem ? Subsystem->GetRecipeManagementService() : nullptr;
}

void USFGameInstanceModule::RegisterBuildGunClipboardSampleHook()
{
	// Reset before vanilla makes its copy decision. If the gameplay option is OFF,
	// SampleClipboardSettingsFromActor is never reached and the reset is the final state.
	SUBSCRIBE_METHOD_VIRTUAL(
		UFGBuildGunStateBuild::OnActorSampled_Implementation,
		GetMutableDefault<UFGBuildGunStateBuild>(),
		[](auto& scope, UFGBuildGunStateBuild* self, AActor* actor)
		{
			if (USFRecipeManagementService* RecipeService = SF_GetLocalRecipeService(self))
			{
				RecipeService->BeginImplicitSettingsSample();
			}
		});

	// This non-virtual function is vanilla's authoritative settings-copy seam. Its presence in the
	// current actor-sampling call means the gameplay preference allowed copying; the resulting
	// manufacturer clipboard verifies that the sampled actor supplied compatible factory settings.
	SUBSCRIBE_METHOD_AFTER(
		UFGBuildGunStateBuild::SampleClipboardSettingsFromActor,
		[](UFGBuildGunStateBuild* self, AActor* actor)
		{
			USFRecipeManagementService* RecipeService = SF_GetLocalRecipeService(self);
			AFGBuildableManufacturer* Manufacturer = Cast<AFGBuildableManufacturer>(actor);
			UFGManufacturerClipboardSettings* Clipboard = self
				? Cast<UFGManufacturerClipboardSettings>(self->mSampledClipboardSettings)
				: nullptr;
			if (RecipeService && Manufacturer && Clipboard)
			{
				RecipeService->CaptureVanillaSampledProductionSettings(Manufacturer);
			}
		});

	SUBSCRIBE_METHOD_VIRTUAL_AFTER(
		UFGBuildGunStateBuild::OnActorSampled_Implementation,
		GetMutableDefault<UFGBuildGunStateBuild>(),
		[](UFGBuildGunStateBuild* self, AActor* actor)
		{
			if (USFRecipeManagementService* RecipeService = SF_GetLocalRecipeService(self))
			{
				// [#484] Remote-client fallback: on NM_Client, vanilla only populates the SERVER's
				// clipboard (Server_SampleClipboardSettingsFromActor); the local
				// SampleClipboardSettingsFromActor seam the capture hook above observes never runs,
				// so an MP client captured NOTHING (live-proven: vanillaCopy=NO on every MP sample,
				// and every Extend commit shipped empty factory settings). Honor the SAME vanilla
				// preference by reading FG.SampleCopySettings directly - the one case #489's
				// "never read the option independently" rule cannot hold, because the seam that
				// rule relies on does not exist client-side. mCurrentRecipe is replicated, so the
				// capture reads real state; shard inventories may not be replicated when never
				// interacted with, in which case the capture degrades to recipe-only.
				if (!RecipeService->CapturedImplicitSettingsThisSample())
				{
					AFGBuildGun* Gun = self->GetBuildGun();
					UWorld* World = Gun ? Gun->GetWorld() : nullptr;
					AFGBuildableManufacturer* Manufacturer = Cast<AFGBuildableManufacturer>(actor);
					if (World && World->GetNetMode() == NM_Client && Manufacturer)
					{
						// FG.SampleCopySettings is registered as a BOOL option: GetBoolOptionValue
						// reads it correctly while GetIntOptionValue returns 0 even when it is ON
						// (live-diagnosed 2026-07-14 - the int read silently failed this gate).
						UFGGameUserSettings* UserSettings = UFGGameUserSettings::GetFGGameUserSettings();
						if (UserSettings && UserSettings->GetBoolOptionValue(TEXT("FG.SampleCopySettings")))
						{
							RecipeService->CaptureVanillaSampledProductionSettings(Manufacturer);
						}
					}
				}
				RecipeService->FinishImplicitSettingsSample(actor);
			}
		});

	UE_LOG(LogSmartFoundations, Verbose,
		TEXT("[#489] Build-gun clipboard sampling hooks registered (vanilla-authoritative MMB settings capture)"));
}

void USFGameInstanceModule::RegisterBuildGunScrollSuppressionHook()
{
	// [#162/#429] Scroll_Implementation is a virtual override -> must be SUBSCRIBE_METHOD_VIRTUAL
	// with a CDO sample (plain SUBSCRIBE_METHOD compiles but fatal-asserts at install). The lambda
	// runs BEFORE the original; scope.Cancel() swallows the delta so neither vanilla rotation nor
	// Server_Scroll nor AFGHologram::Scroll (InfiniteNudge's hook point) ever run. When we don't
	// cancel, the original auto-forwards and the wheel is fully vanilla.
	SUBSCRIBE_METHOD_VIRTUAL(UFGBuildGunStateBuild::Scroll_Implementation,
		GetMutableDefault<UFGBuildGunStateBuild>(),
		[](auto& scope, UFGBuildGunStateBuild* self, int32 delta)
		{
			if (!self)
			{
				return;
			}
			AFGBuildGun* Gun = self->GetBuildGun();
			UWorld* World = Gun ? Gun->GetWorld() : nullptr;
			if (!World)
			{
				return;
			}

			// Local player only - never police a remote player's build gun on a listen host.
			// (On a dedicated server ActiveHologram is never set, so the gate below stays false.)
			APlayerController* LocalPC = World->GetFirstPlayerController();
			APawn* LocalPawn = (LocalPC && LocalPC->IsLocalController()) ? LocalPC->GetPawn() : nullptr;
			APawn* InstigatorPawn = Gun->GetInstigator();
			if (LocalPawn && InstigatorPawn && InstigatorPawn != LocalPawn)
			{
				return;
			}

			USFSubsystem* Subsystem = USFSubsystem::Get(World);
			if (Subsystem && Subsystem->ShouldSuppressBuildGunScroll(self->GetHologram()))
			{
				scope.Cancel();
			}
		});

	UE_LOG(LogSmartFoundations, Verbose, TEXT("[#162] UFGBuildGunStateBuild::Scroll_Implementation hook registered (wheel-rotation suppression while Smart! owns the hologram)"));
}

void USFGameInstanceModule::RegisterExtendHologramLockHook()
{
	SUBSCRIBE_METHOD_AFTER(
		UFGBuildGunStateBuild::ToggleHologramPositionLock,
		[](UFGBuildGunStateBuild* self)
		{
			if (!self)
			{
				return;
			}

			AFGBuildGun* Gun = self->GetBuildGun();
			UWorld* World = Gun ? Gun->GetWorld() : nullptr;
			USFSubsystem* Subsystem = World ? USFSubsystem::Get(World) : nullptr;
			USFExtendService* ExtendService = Subsystem ? Subsystem->GetExtendService() : nullptr;
			if (ExtendService)
			{
				ExtendService->HandleHologramLockToggle(self->GetHologram());
			}
		});

	UE_LOG(LogSmartFoundations, Verbose,
		TEXT("[#478] UFGBuildGunStateBuild::ToggleHologramPositionLock hook registered (deterministic Extend pin toggle)"));
}

void USFGameInstanceModule::RegisterManagedHologramValidationHook()
{
	// Runs BEFORE the vanilla body; Cancel() skips it entirely. Fires only for holograms whose
	// vtable resolves to AFGBuildableHologram::CheckValidPlacement — every vanilla buildable
	// hologram (and BP subclass) but none of Smart's overriding classes, which already consult
	// the registry themselves. The registry lookup is a pointer-keyed map probe: cheap enough
	// for the per-frame validation cascade.
	SUBSCRIBE_METHOD_VIRTUAL(AFGBuildableHologram::CheckValidPlacement,
		GetMutableDefault<AFGBuildableHologram>(),
		[](auto& scope, AFGBuildableHologram* self)
		{
			if (!self)
			{
				return;
			}
			if (const FSFHologramData* Data = USFHologramDataRegistry::GetData(self))
			{
				if (!Data->bNeedToCheckPlacement)
				{
					// Managed preview child: the owning Smart parent carries aggregate validity.
					// Clear residual disqualifiers (a pre-registration validation pass may have
					// left some) so a stale flag cannot survive indefinitely once we cancel.
					self->ResetConstructDisqualifiers();
					scope.Cancel();
					return;
				}
			}
			scope(self);
			// Restore can keep a native factory root. Its placement virtual must
			// reflect the owned Restore plan's validity just like SFFactoryHologram.
			// Exact parent identity keeps another player's preview out of this gate.
			USFSubsystem* Subsystem = USFSubsystem::Get(self->GetWorld());
			USFExtendService* Extend = Subsystem ? Subsystem->GetExtendService() : nullptr;
			if (Extend && Extend->OwnsRestoredPreview(self) && !Extend->IsScaledExtendValid())
				self->AddConstructDisqualifier(UFGCDInvalidPlacement::StaticClass());
		});

	UE_LOG(LogSmartFoundations, Verbose,
		TEXT("[#470] AFGBuildableHologram::CheckValidPlacement hook registered (registry-disabled validation now covers vanilla child holograms)"));
}
