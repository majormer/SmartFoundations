// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Holograms/Logistics/SFPassthroughChildHologram.h"
#include "SmartFoundations.h"
#include "Core/Construction/SFNativeFloorHolePlacement.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "FGConstructDisqualifier.h"
#include "Data/SFHologramDataRegistry.h"
#include "Data/SFHologramData.h"
#include "Subsystem/SFSubsystem.h"
#include "Features/Extend/SFExtendService.h"
#include "UObject/UnrealType.h"
#include "UObject/StrongObjectPtr.h"
#include "Features/Scaling/SFLiftFloorHoleGridRequest.h"

ASFPassthroughChildHologram::ASFPassthroughChildHologram()
{
    // Minimal constructor — tick and collision disabled post-spawn (not here)
    // Matches working ASFConveyorAttachmentChildHologram pattern
}

void ASFPassthroughChildHologram::CopyBlueprintPlacementPermissionFrom(AFGHologram* ParentHologram)
{
    if (!IsValid(ParentHologram) || !GetBuildClass()
        || GetBuildClass() != ParentHologram->GetBuildClass())
    {
        return;
    }

    // #526: raw deferred spawning bypasses the build gun's initialization of this
    // permission (FGHologram.h). Designer ownership alone does not make the child
    // placeable: vanilla adds NotAllowedInBlueprint and the parent inherits the failure.
    // Match the vanilla parent's permission, including false; never authorize a different
    // buildable or bypass designer bounds/connection checks. Same contract as #461's swap.
    if (FProperty* PermissionProperty = AFGHologram::StaticClass()->FindPropertyByName(
        TEXT("mCanBePlacedInBlueprintDesigner")))
    {
        PermissionProperty->CopyCompleteValue(
            PermissionProperty->ContainerPtrToValuePtr<void>(this),
            PermissionProperty->ContainerPtrToValuePtr<void>(ParentHologram));
    }
}

void ASFPassthroughChildHologram::CheckValidPlacement()
{
    auto* Root = GetParentHologram();
    if (Root && ActorHasTag(TEXT("SF_ExtendChild")))
    {
        while (Root->GetParentHologram()) Root = Root->GetParentHologram();
        const APawn* Builder = Root->GetConstructionInstigator();
        if (Builder && Builder->IsLocallyControlled())
        {
            ResetConstructDisqualifiers();
            const double Now = GetWorld()->GetTimeSeconds();
            const FTransform& Pose = GetActorTransform();
            // A second player can change the floor while the builder holds a still preview.
            if (Now >= NextMountProbeTime || !Pose.Equals(LastMountProbePose, 0.1f))
            {
                LastMountProbePose = Pose;
                NextMountProbeTime = Now + 0.5;
                bHasPotentialMount = FSFNativeFloorHolePlacement::HasPotentialMount(Root, this, mSnappedBuildingThickness);
            }
            if (!bHasPotentialMount)
            {
                AddConstructDisqualifier(UFGCDMustSnap::StaticClass());
                SetPlacementMaterialState(EHologramMaterialState::HMS_ERROR);
                return;
            }
            SetPlacementMaterialState(EHologramMaterialState::HMS_OK);
            return;
        }
    }
    const auto* Data = USFHologramDataRegistry::GetData(this);
    if (!Data || Data->bNeedToCheckPlacement) ResetConstructDisqualifiers();
    SetPlacementMaterialState(EHologramMaterialState::HMS_OK);
}

AActor* ASFPassthroughChildHologram::Construct(TArray<AActor*>& out_children, FNetConstructionID constructionID)
{
    UE_LOG(LogSmartHologram, Verbose, TEXT("PASSTHROUGH CHILD: Construct() called for %s"), *GetName());
    
    TStrongObjectPtr<ASFPassthroughChildHologram> KeepCell(this);
    const bool LiftHole = GetBuildClass() && GetBuildClass()->GetFName() == TEXT("Build_FoundationPassthrough_Lift_C");
    const bool ExtendChild = ActorHasTag(TEXT("SF_ExtendChild"));
    if (LiftHole && ExtendChild)
    {
        auto* SS = USFSubsystem::Get(GetWorld());
        auto* Extend = SS ? SS->GetExtendService() : nullptr;
        if (!Extend || !Extend->IsExecutingOwnedNativeInput()) return nullptr;
    }
    const bool GridCell = LiftHole && !ExtendChild && ActorHasTag(TEXT("SF_GridChild"));
    if (GridCell && !FSFLiftFloorHoleGridRequest::ClaimCell(this, constructionID)) return nullptr;
    // Delegate to vanilla passthrough construction — handles floor hole building creation
    AActor* BuiltActor = Super::Construct(out_children, constructionID);
    if (GridCell) FSFLiftFloorHoleGridRequest::ObserveCell(this, BuiltActor);
    
    if (BuiltActor)
    {
        // Register in JsonBuiltActors for post-build passthrough↔lift linking (Issue #260)
        FSFHologramData* HoloData = USFHologramDataRegistry::GetData(this);
        if (HoloData && !HoloData->JsonCloneId.IsEmpty())
        {
            if (USFSubsystem* SmartSubsystem = USFSubsystem::Get(GetWorld()))
            {
                if (USFExtendService* ExtendService = SmartSubsystem->GetExtendService())
                {
                    ExtendService->RegisterJsonBuiltActor(HoloData->JsonCloneId, BuiltActor);
                }
            }
        }
        
        UE_LOG(LogSmartHologram, Verbose, TEXT("PASSTHROUGH CHILD: Successfully built %s -> %s (CloneId=%s)"),
            *GetName(), *BuiltActor->GetName(),
            HoloData ? *HoloData->JsonCloneId : TEXT("none"));
    }
    else
    {
        UE_LOG(LogSmartHologram, Verbose, TEXT("PASSTHROUGH CHILD: Construct returned nullptr for %s"), *GetName());
    }
    
    return BuiltActor;
}

void ASFPassthroughChildHologram::Destroyed()
{
    USFHologramDataRegistry::ClearData(this);
    Super::Destroyed();
}

void ASFPassthroughChildHologram::SetHologramLocationAndRotation(const FHitResult& hitResult)
{
    // Block parent from moving this child — our grid system positions it manually.
    // Same pattern as ASFConveyorBeltHologram for Extend children.
}

void ASFPassthroughChildHologram::SetSnappedThickness(float InThickness)
{
    // Access our own protected member via 'this' (valid C++)
    mSnappedBuildingThickness = InThickness;
    NextMountProbeTime = -1.0;
    
    // Rebuild mesh to reflect the new thickness
    RebuildMeshesAndUpdateClearance();
    
    UE_LOG(LogSmartHologram, Verbose, TEXT("PASSTHROUGH CHILD: %s set thickness=%.0f, mesh rebuilt"),
        *GetName(), mSnappedBuildingThickness);
}

void ASFPassthroughChildHologram::SetHologramNudgeLocation()
{
	// [#497] Vanilla's locked-parent placement path (UFGBuildGunStateBuild::TickState ->
	// AFGHologram::UpdateHologramPlacement (FGHologram.cpp:440) -> SetHologramNudgeLocation
	// (FGHologram.cpp:2120)) cascades through mChildren with a PLAIN SetActorLocation of
	// lock-location + nudge offset - bypassing the SetHologramLocationAndRotation no-op entirely.
	// Extend locks its parent, children never capture a lock location (ZeroVector), so the cascade
	// dragged every child to world origin every tick (caught by the #497 origin-trap stack dump).
	// Smart owns this child's transform; parent nudges are propagated by Smart's own
	// transform-change follow. No-op, mirroring the #418 drift contract.
}
