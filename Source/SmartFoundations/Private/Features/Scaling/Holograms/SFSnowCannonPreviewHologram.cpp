// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "Features/Scaling/Holograms/SFSnowCannonPreviewHologram.h"
#include "SmartFoundations.h"
#include "Features/Scaling/SFSnowCannonHologramState.h"
#include "Components/StaticMeshComponent.h"

// SP/MP DIVERGENCE MAP — Jump-pad proxy scaling
//  1. Local authority: a brief typed cell applies the selected native launch angle at commit.
//  2. Remote client: authority expands the serialized native root into the same typed cells.
void ASFSnowCannonPreviewHologram::SyncGeometry(AFGHologram* Parent)
{
    bGeometryReady = false;
    if (!SFSnowCannonHologramState::IsHandled(Parent) || Parent->GetBuildClass() != GetBuildClass()) return;
    TArray<UStaticMeshComponent*> Sources;
    if (!SFSnowCannonHologramState::GetSelectedMeshes(Parent, Sources)) return;
    NativeCostMultiplier = Parent->GetBaseCostMultiplier();
    if (NativeCostMultiplier <= 0) return;
    SyncSelectedMeshPreviews(*Parent, Sources, GeometryPreviews);
    ApplyPreviewMeshMaterialState(GeometryPreviews, GetHologramMaterialState());
    bGeometryReady = true;
}

int32 ASFSnowCannonPreviewHologram::GetBaseCostMultiplier() const { return NativeCostMultiplier; }
void ASFSnowCannonPreviewHologram::SetPlacementMaterialState(EHologramMaterialState MaterialState)
{
    Super::SetPlacementMaterialState(MaterialState);
    ApplyPreviewMeshMaterialState(GeometryPreviews, MaterialState);
}

AActor* ASFSnowCannonPreviewHologram::Construct(TArray<AActor*>& OutChildren, FNetConstructionID ConstructionID)
{
    AFGHologram* Parent = GetParentHologram();
    if (!bGeometryReady || !SFSnowCannonHologramState::IsHandled(Parent)) return nullptr;
    AFGHologram* Native = SFSnowCannonHologramState::SpawnConstructionCell(Parent, this,
        TEXT("NativeJumpPadConstruction"), GetActorTransform());
    if (!Native) return nullptr;
    AActor* Built = Native->Construct(OutChildren, ConstructionID);
    if (IsValid(Native)) Native->Destroy();
    return Built;
}
