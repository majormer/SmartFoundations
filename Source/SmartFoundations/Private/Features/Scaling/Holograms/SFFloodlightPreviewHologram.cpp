// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "Features/Scaling/Holograms/SFFloodlightPreviewHologram.h"
#include "SmartFoundations.h"
#include "Features/Scaling/SFFloodlightHologramState.h"
#include "Components/StaticMeshComponent.h"

// SP/MP DIVERGENCE MAP — Floodlight proxy scaling
//  1. Local authority: a brief typed cell applies the selected native angle at commit.
//  2. Remote client: authority expands the serialized native root into the same typed cells.
void ASFFloodlightPreviewHologram::SyncGeometry(AFGHologram* Parent)
{
    bGeometryReady = false;
    if (!SFFloodlightHologramState::IsHandled(Parent) || Parent->GetBuildClass() != GetBuildClass()) return;
    TArray<UStaticMeshComponent*> Sources;
    if (!SFFloodlightHologramState::GetSelectedMeshes(Parent, Sources)) return;
    NativeCostMultiplier = Parent->GetBaseCostMultiplier();
    if (NativeCostMultiplier <= 0) return;
    SyncSelectedMeshPreviews(*Parent, Sources, GeometryPreviews);
    ApplyPreviewMeshMaterialState(GeometryPreviews, GetHologramMaterialState());
    bGeometryReady = true;
}

int32 ASFFloodlightPreviewHologram::GetBaseCostMultiplier() const { return NativeCostMultiplier; }
void ASFFloodlightPreviewHologram::SetPlacementMaterialState(EHologramMaterialState MaterialState)
{
    Super::SetPlacementMaterialState(MaterialState);
    ApplyPreviewMeshMaterialState(GeometryPreviews, MaterialState);
}

AActor* ASFFloodlightPreviewHologram::Construct(TArray<AActor*>& OutChildren, FNetConstructionID ConstructionID)
{
    AFGHologram* Parent = GetParentHologram();
    if (!bGeometryReady || !SFFloodlightHologramState::IsHandled(Parent)) return nullptr;
    AFGHologram* Native = SFFloodlightHologramState::SpawnConstructionCell(Parent, this,
        TEXT("NativeFloodlightConstruction"), GetActorTransform());
    if (!Native) return nullptr;
    AActor* Built = Native->Construct(OutChildren, ConstructionID);
    if (IsValid(Native)) Native->Destroy();
    return Built;
}
