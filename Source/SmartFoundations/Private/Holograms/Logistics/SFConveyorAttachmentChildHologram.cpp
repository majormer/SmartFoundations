// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Holograms/Logistics/SFConveyorAttachmentChildHologram.h"
#include "SmartFoundations.h"
#include "Data/SFHologramDataRegistry.h"
#include "Data/SFHologramData.h"
#include "Features/Extend/SFExtendService.h"
#include "Subsystem/SFSubsystem.h"
#include "Buildables/FGBuildable.h"
#include "FGBuildableSubsystem.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "FGConstructDisqualifier.h"
#include "Logging/LogMacros.h"
#include "FGFactoryConnectionComponent.h"

namespace
{
EGuideLineConnectionType GetGuideConnectionType(const UFGFactoryConnectionComponent& Port)
{
    switch (Port.GetDirection())
    {
    case EFactoryConnectionDirection::FCD_INPUT: return EGuideLineConnectionType::GLCT_Input;
    case EFactoryConnectionDirection::FCD_OUTPUT: return EGuideLineConnectionType::GLCT_Output;
    case EFactoryConnectionDirection::FCD_ANY: return EGuideLineConnectionType::GLCT_Any;
    default: return EGuideLineConnectionType::GLCT_None;
    }
}

void GatherPositionedAttachmentGuides(ASFConveyorAttachmentChildHologram& Preview, float ToleranceCm,
    TArray<FFGHologramGuidelineData>& OutGuides)
{
    const auto* Buildables = AFGBuildableSubsystem::Get(Preview.GetWorld());
    if (!Buildables) return;

    constexpr float SearchRadiusCm = 1200.0f;
    const FVector Position = Preview.GetActorLocation();
    const auto PreviewPorts = Preview.GetRelevantFactoryConnectionsForGuidelines();
    const FVector Extent(SearchRadiusCm);
    TArray<AFGBuildable*> Anchors;
    Buildables->GetCollidingBuildablesInBoundingBox(Anchors, FBox(Position - Extent, Position + Extent));
    for (AFGBuildable* Anchor : Anchors)
    {
        if (!IsValid(Anchor) || !Preview.ShouldActorBeConsideredForGuidelines(Anchor))
        {
            continue;
        }
        const TArray<AActor*> Excluded = {&Preview, Anchor};
        const TInlineComponentArray<UFGFactoryConnectionComponent*> AnchorPorts(Anchor);
        for (UFGFactoryConnectionComponent* AnchorPort : AnchorPorts)
        {
            for (UFGFactoryConnectionComponent* PreviewPort : PreviewPorts)
            {
                if (IsValid(PreviewPort) && IsValid(AnchorPort)
                    && Preview.AreConnectionsAlignedForGuidelines(PreviewPort, AnchorPort, FVector::ZeroVector, ToleranceCm, 10.0f)
                    && Preview.IsClearPathForGuidelines(PreviewPort->GetComponentLocation(), AnchorPort->GetComponentLocation(), Excluded))
                {
                    OutGuides.Emplace(AnchorPort, PreviewPort, AnchorPort->GetComponentTransform(),
                        PreviewPort->GetComponentLocation() - Position, EGuideLineType::GLT_ConveyorBelt,
                        GetGuideConnectionType(*AnchorPort), GetGuideConnectionType(*PreviewPort));
                }
            }
        }
    }
}
}

ASFConveyorAttachmentChildHologram::ASFConveyorAttachmentChildHologram()
{
    // Minimal constructor - most behavior handled by base class
}

void ASFConveyorAttachmentChildHologram::SetCapturedDistributorSettings(const FSFCapturedDistributorSettings& Values)
{
    CapturedDistributorSettings = Values;
    TArray<UFGFactoryConnectionComponent*> Ports; GetComponents(Ports);
    for (auto* Port : Ports)
        if (IsValid(Port))
            if (const auto* Direction = Values.FindDirection(Port->GetName()))
                Port->SetDirection(static_cast<EFactoryConnectionDirection>(*Direction));
}

void ASFConveyorAttachmentChildHologram::ConfigureComponents(AFGBuildable* Buildable) const
{
    Super::ConfigureComponents(Buildable);
    if (CapturedDistributorSettings.bCaptured && !CapturedDistributorSettings.ApplyDirectionsBeforeBeginPlay(Buildable))
        UE_LOG(LogSmartExtend, Warning, TEXT("Distributor native port configuration does not match captured roles for %s"), *GetNameSafe(Buildable));
}

void ASFConveyorAttachmentChildHologram::SetHologramLocationAndRotation(const FHitResult& hitResult)
{
    // #497 drift-proof no-op: the clone topology owns the transform. Vanilla parent propagation calls
    // this on every mChildren entry per frame and would reposition the distributor toward the parent
    // hit result — the reason the extend service historically re-applied positions every frame.
}

void ASFConveyorAttachmentChildHologram::RefreshAlignmentGuides(const AFGBuildableHologram& Parent)
{
    const bool bShowGuides = !IsHidden() && !Parent.IsHidden()
        && !GetHideGuidelineVisuals() && !Parent.GetHideGuidelineVisuals();
    if (!bShowGuides)
    {
        if (bAlignmentGuideRefreshActive)
        {
            ClearGuidelineVisuals();
            AlignmentGuides.Reset();
            bAlignmentGuideRefreshActive = false;
        }
        return;
    }

    constexpr double GuideRefreshIntervalSeconds = 0.125;
    const double Now = FPlatformTime::Seconds();
    const FTransform Transform = GetActorTransform();
    if (!bAlignmentGuideRefreshActive || Now >= NextAlignmentGuideRefresh
        || !AlignmentGuideTransform.Equals(Transform, 0.01))
    {
        // Extend owns the transform. Draw at that position without snapping the clone.
        constexpr float AlignmentToleranceCm = 1.0f;
        AlignmentGuides.Reset();
        GatherNearbyGuidelines(Transform.GetLocation(), AlignmentGuides, AlignmentToleranceCm);
        if (AlignmentGuides.IsEmpty() && !GetActorEnableCollision())
        {
            GatherPositionedAttachmentGuides(*this, AlignmentToleranceCm, AlignmentGuides);
        }
        UpdateGuidelineVisuals(AlignmentGuides);
        AlignmentGuideTransform = Transform;
        NextAlignmentGuideRefresh = Now + GuideRefreshIntervalSeconds;
        bAlignmentGuideRefreshActive = true;
        return;
    }

    // Native placement can clear a child's guide meshes between nearby-port queries.
    if (!AlignmentGuides.IsEmpty() && (!mInstancedGuidelineMeshComponent
        || mInstancedGuidelineMeshComponent->GetInstanceCount() == 0 || !mInstancedGuidelineMeshComponent->IsVisible()))
    {
        UpdateGuidelineVisuals(AlignmentGuides);
    }
}

void ASFConveyorAttachmentChildHologram::CheckValidPlacement()
{
    // Check data structure for validation control
    bool bShouldSkip = ShouldSkipValidation();
    UE_LOG(LogSmartHologram, VeryVerbose, TEXT("🔧 EXTEND CheckValidPlacement: %s - ShouldSkip=%d"), 
        *GetName(), bShouldSkip);
    
    if (bShouldSkip)
    {
        // The build gun derives a preview's red/cyan from its construct disqualifiers, NOT from
        // SetPlacementMaterialState (GetHologramMaterialState reflects disqualifiers). Mirror the
        // extend's authoritative state by carrying the same "unaffordable" disqualifier the parent
        // does; cleared when affordable so the preview returns to cyan.
        const EHologramMaterialState ChildState = USFExtendService::ResolveChildPreviewMaterialState(this);
        ResetConstructDisqualifiers();
        if (ChildState == EHologramMaterialState::HMS_ERROR)
        {
            AddConstructDisqualifier(UFGCDUnaffordable::StaticClass());
        }
        SetPlacementMaterialState(ChildState);
        return; // Skip own validation - state mirrors the extend parent
    }
    
    // Normal validation
    Super::CheckValidPlacement();
}

AActor* ASFConveyorAttachmentChildHologram::Construct(TArray<AActor*>& out_children, FNetConstructionID constructionID)
{
    // Call parent to build the distributor
    AActor* BuiltActor = Super::Construct(out_children, constructionID);
    
    // Register with SFExtendService if this is an EXTEND child
    if (BuiltActor)
    {
        AFGBuildable* BuiltBuildable = Cast<AFGBuildable>(BuiltActor);
        
        // Get the chain ID from our hologram data
        FSFHologramData* HoloData = USFHologramDataRegistry::GetData(this);
        if (HoloData && HoloData->ExtendChainId >= 0 && BuiltBuildable)
        {
            // Get the subsystem and extend service
            USFSubsystem* Subsystem = USFSubsystem::Get(GetWorld());
            if (Subsystem)
            {
                USFExtendService* ExtendService = Subsystem->GetExtendService();
                if (ExtendService)
                {
                    ExtendService->RegisterBuiltDistributor(HoloData->ExtendChainId, BuiltBuildable);
                    
                    UE_LOG(LogSmartHologram, VeryVerbose, TEXT("🔧 EXTEND: Distributor %s registered in Construct() for chain %d"),
                        *BuiltBuildable->GetName(), HoloData->ExtendChainId);
                }
            }
        }
        
        // Register with ExtendService for JSON-based post-build wiring
        if (HoloData && !HoloData->JsonCloneId.IsEmpty())
        {
            USFSubsystem* Subsystem = USFSubsystem::Get(GetWorld());
            if (Subsystem)
            {
                USFExtendService* ExtendService = Subsystem->GetExtendService();
                if (ExtendService)
                {
                    ExtendService->RegisterJsonBuiltActor(HoloData->JsonCloneId, BuiltActor);
                }
            }
        }
    }
    
    return BuiltActor;
}

void ASFConveyorAttachmentChildHologram::Destroyed()
{
    // Clean up data structure
    USFHologramDataRegistry::ClearData(this);
    
    Super::Destroyed();
}

bool ASFConveyorAttachmentChildHologram::ShouldSkipValidation() const
{
    // Check if we have data structure with validation disabled
    if (const FSFHologramData* Data = USFHologramDataRegistry::GetData(this))
    {
        return !Data->bNeedToCheckPlacement;
    }

    return false; // Default to validation if no data structure
}

void ASFConveyorAttachmentChildHologram::SetHologramNudgeLocation()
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
