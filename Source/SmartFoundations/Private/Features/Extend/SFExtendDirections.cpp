// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "Features/Extend/SFExtendDirections.h"
#include "Features/Extend/SFExtendService.h"
#include "Buildables/FGBuildableConveyorAttachment.h"
#include "Buildables/FGBuildableConveyorBase.h"
#include "Buildables/FGBuildableFactory.h"
#include "Buildables/FGBuildablePipeline.h"
#include "Buildables/FGBuildablePipelineJunction.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "FGFactoryConnectionComponent.h"
#include "FGPipeConnectionComponent.h"
#include "Data/SFBuildableSizeRegistry.h"
#include "SmartFoundations.h"

namespace
{
    FVector ChainAxis(ESFExtendDirection Direction, const FRotator& Rotation)
    {
        const FVector Forward = Rotation.Vector();
        return Direction == ESFExtendDirection::Left ? -Forward : Forward;
    }
}

FVector SFExtendDirections::Offset(ESFExtendDirection Direction, const FVector& Size, const FRotator& Rotation)
{
    return ChainAxis(Direction, Rotation) * Size.X;
}

bool SFExtendDirections::IsOpen(ESFExtendDirection Direction, AFGBuildable* SourceBuilding, const USFExtendService* Service)
{
    if (!IsValid(SourceBuilding))
    {
        return false;
    }

    UWorld* World = SourceBuilding->GetWorld();
    if (!World)
    {
        return false;
    }

    const FRotator BuildingRotation = SourceBuilding->GetActorRotation();

    const FVector DirAxis = ChainAxis(Direction, BuildingRotation);

    // ========================================================================
    // (1) Connection-consumption disqualifier  (Issue #338 - primary check)
    // ------------------------------------------------------------------------
    // A direction is "occupied" when the manifold can no longer be wired that
    // way - i.e. the backbone connector on a chain's distributor/junction that
    // faces DirAxis is ALREADY connected to a neighbour. This is the authoritative
    // signal for "don't toggle back into the chain", and unlike a geometric probe
    // it never trips on open space, so it removes the false positives that forced
    // players to carve out large empty areas just to extend.
    //
    // Aggregation (per user decision): ANY consumed chain blocks the direction, so
    // a partially-wireable extend that would leave some lanes unconnected is refused.
    // ========================================================================
    const FSFExtendTopology* Topology = Service ? &Service->GetCurrentTopology() : nullptr;
    if (Topology && (!Topology->bIsValid || Topology->SourceBuilding.Get() != SourceBuilding))
    {
        Topology = nullptr;
    }
    if (Topology)
    {
        // Walk a belt backbone connector outward; returns true only if it reaches another
        // conveyor attachment (splitter/merger) within a bounded number of hops - i.e. the
        // manifold chain genuinely continues that way. A connector that merely leads to an
        // external feed/sink belt (or a factory) returns false, so an end-of-manifold unit
        // can still be extended toward its feed side (avoids being MORE restrictive than the
        // old geometric check, which is the opposite of what we want).
        auto BeltLeadsToDistributor = [](UFGFactoryConnectionComponent* StartOnDistributor) -> bool
        {
            UFGFactoryConnectionComponent* Near = StartOnDistributor ? StartOnDistributor->GetConnection() : nullptr;
            for (int32 Hop = 0; Near && Hop < 64; ++Hop)
            {
                AActor* Owner = Near->GetOwner();
                if (Cast<AFGBuildableConveyorAttachment>(Owner))
                {
                    return true; // splitter/merger -> chain continues
                }
                AFGBuildableConveyorBase* Belt = Cast<AFGBuildableConveyorBase>(Owner);
                if (!Belt)
                {
                    return false; // factory / terminal -> not a chain distributor
                }
                UFGFactoryConnectionComponent* Far =
                    (Belt->GetConnection0() == Near) ? Belt->GetConnection1() : Belt->GetConnection0();
                Near = Far ? Far->GetConnection() : nullptr;
            }
            return false;
        };

        auto PipeLeadsToJunction = [](UFGPipeConnectionComponentBase* StartOnJunction) -> bool
        {
            UFGPipeConnectionComponentBase* Near = StartOnJunction ? StartOnJunction->GetConnection() : nullptr;
            for (int32 Hop = 0; Near && Hop < 64; ++Hop)
            {
                AActor* Owner = Near->GetOwner();
                if (Cast<AFGBuildablePipelineJunction>(Owner))
                {
                    return true; // junction -> chain continues
                }
                AFGBuildablePipeline* Pipe = Cast<AFGBuildablePipeline>(Owner);
                if (!Pipe)
                {
                    return false;
                }
                UFGPipeConnectionComponentBase* Far =
                    (Pipe->GetPipeConnection0() == Near) ? Pipe->GetPipeConnection1() : Pipe->GetPipeConnection0();
                Near = Far ? Far->GetConnection() : nullptr;
            }
            return false;
        };

        // True if `Distributor` has a backbone connector facing DirAxis whose chain genuinely
        // continues to another distributor/junction that way (not merely an external feed).
        auto BackboneConsumedTowardDir = [&](AFGBuildable* Distributor) -> bool
        {
            if (!IsValid(Distributor))
            {
                return false;
            }
            const FVector Center = Distributor->GetActorLocation();

            // Belt distributors (splitters / mergers)
            TArray<UFGFactoryConnectionComponent*> BeltConns;
            Distributor->GetComponents<UFGFactoryConnectionComponent>(BeltConns);
            for (UFGFactoryConnectionComponent* Conn : BeltConns)
            {
                if (!Conn || !Conn->IsConnected())
                {
                    continue;
                }
                const FVector Facing = (Conn->GetComponentLocation() - Center).GetSafeNormal();
                if (FVector::DotProduct(Facing, DirAxis) > 0.5f && BeltLeadsToDistributor(Conn))
                {
                    return true;
                }
            }

            // Pipe junctions
            TArray<UFGPipeConnectionComponentBase*> PipeConns;
            Distributor->GetComponents<UFGPipeConnectionComponentBase>(PipeConns);
            for (UFGPipeConnectionComponentBase* Conn : PipeConns)
            {
                if (!Conn || !Conn->IsConnected())
                {
                    continue;
                }
                const FVector Facing = (Conn->GetComponentLocation() - Center).GetSafeNormal();
                if (FVector::DotProduct(Facing, DirAxis) > 0.5f && PipeLeadsToJunction(Conn))
                {
                    return true;
                }
            }
            return false;
        };

        auto AnyBeltChainConsumed = [&](const TArray<FSFConnectionChainNode>& Chains) -> bool
        {
            for (const FSFConnectionChainNode& Chain : Chains)
            {
                if (BackboneConsumedTowardDir(Chain.Distributor.Get()))
                {
                    return true;
                }
            }
            return false;
        };
        auto AnyPipeChainConsumed = [&](const TArray<FSFPipeConnectionChainNode>& Chains) -> bool
        {
            for (const FSFPipeConnectionChainNode& Chain : Chains)
            {
                if (BackboneConsumedTowardDir(Chain.Junction.Get()))
                {
                    return true;
                }
            }
            return false;
        };

        if (AnyBeltChainConsumed(Topology->InputChains) ||
            AnyBeltChainConsumed(Topology->OutputChains) ||
            AnyPipeChainConsumed(Topology->PipeInputChains) ||
            AnyPipeChainConsumed(Topology->PipeOutputChains))
        {
            SF_EXTEND_DIAGNOSTIC_LOG(LogSmartExtend, Log,
                TEXT(" EXTEND: Direction %s disqualified - manifold backbone already wired that way (chain consumed)"),
                Direction == ESFExtendDirection::Right ? TEXT("Right") : TEXT("Left"));
            return false;
        }
    }

    // ========================================================================
    // (2) Foreign-collision backstop  (tight)
    // ------------------------------------------------------------------------
    // Extend disables vanilla clearance checks (ASFFactoryHologram::CheckValidPlacement
    // skips Super during Extend), so without this nothing stops a clone spawning inside
    // an unrelated building. Keep it deliberately tight: real building size, probing only
    // the actual placement cell, oriented to the building, and ignoring every actor that
    // belongs to the source manifold. Only a genuine machine (AFGBuildableFactory) overlap
    // blocks - foundations, belts, splitters and poles do not.
    // ========================================================================
    const UClass* SourceClass = SourceBuilding->GetClass();
    const FVector PlacementSize = USFBuildableSizeRegistry::GetProfile(SourceClass).DefaultSize;
    const FVector TargetCenter = SourceBuilding->GetActorLocation() + DirAxis * PlacementSize.X;
    FVector ProbeSize = PlacementSize;
    if (!USFBuildableSizeRegistry::HasProfile(SourceClass))
    {
        // Placement uses the fallback pitch. Fit its actual body at that cell in the same
        // local frame as the oriented overlap box, so yaw cannot change its dimensions.
        const FBox LocalBounds = SourceBuilding->CalculateComponentsBoundingBoxInLocalSpace(true);
        if (LocalBounds.IsValid) ProbeSize = LocalBounds.GetSize() * SourceBuilding->GetActorScale3D().GetAbs();
    }
    // [#385] Same-level wrong-side probe. The horizontal extent stays within the next cell so a
    // machine already occupying that cell beside us still blocks the direction. But the VERTICAL
    // extent is clamped to a thin slab: overlap is allowed (vanilla allows it), and a manifold
    // stacked a few walls above/below was never "the wrong side". Previously HalfExtent scaled
    // with full building height, so the box reached onto other floors and blocked a legitimate
    // stacked manifold (a 3-wall gap failed while a 4-wall gap worked â€” reporter @maxstudy).
    FVector HalfExtent = ProbeSize * 0.45f;
    HalfExtent.Z = 50.0f;                       // vertical: same level only, ignore stacked neighbours

    TArray<FOverlapResult> Overlaps;
    FCollisionQueryParams QueryParams;
    QueryParams.AddIgnoredActor(SourceBuilding);

    // Ignore the source manifold's own parts so the backstop only catches FOREIGN obstructions.
    if (Topology)
    {
        auto IgnoreActor = [&](AActor* A) { if (A) { QueryParams.AddIgnoredActor(A); } };
        auto IgnoreBeltChains = [&](const TArray<FSFConnectionChainNode>& Chains)
        {
            for (const FSFConnectionChainNode& C : Chains)
            {
                IgnoreActor(C.Distributor.Get());
                for (const auto& Conv : C.Conveyors)    { IgnoreActor(Conv.Get()); }
                for (const auto& Pole : C.SupportPoles) { IgnoreActor(Pole.Get()); }
                for (const auto& Pass : C.Passthroughs) { IgnoreActor(Pass.Get()); }
            }
        };
        auto IgnorePipeChains = [&](const TArray<FSFPipeConnectionChainNode>& Chains)
        {
            for (const FSFPipeConnectionChainNode& C : Chains)
            {
                IgnoreActor(C.Junction.Get());
                for (const auto& Pipe : C.Pipelines)     { IgnoreActor(Pipe.Get()); }
                for (const auto& Pole : C.SupportPoles)  { IgnoreActor(Pole.Get()); }
                for (const auto& Pass : C.Passthroughs)  { IgnoreActor(Pass.Get()); }
                for (const auto& Att : C.PipeAttachments){ IgnoreActor(Att.Get()); }
            }
        };
        IgnoreBeltChains(Topology->InputChains);
        IgnoreBeltChains(Topology->OutputChains);
        IgnorePipeChains(Topology->PipeInputChains);
        IgnorePipeChains(Topology->PipeOutputChains);
    }

    const bool bHasOverlap = World->OverlapMultiByChannel(
        Overlaps,
        TargetCenter,
        BuildingRotation.Quaternion(),
        ECC_WorldStatic,
        FCollisionShape::MakeBox(HalfExtent),
        QueryParams);

    if (bHasOverlap)
    {
        for (const FOverlapResult& Overlap : Overlaps)
        {
            if (AFGBuildableFactory* Factory = Cast<AFGBuildableFactory>(Overlap.GetActor()))
            {
                SF_EXTEND_DIAGNOSTIC_LOG(LogSmartExtend, Log,
                    TEXT(" EXTEND: Direction %s blocked by foreign building %s (collision backstop)"),
                    Direction == ESFExtendDirection::Right ? TEXT("Right") : TEXT("Left"),
                    *Factory->GetName());
                return false;
            }
        }
    }

    return true;
}

TArray<ESFExtendDirection> SFExtendDirections::OpenSides(AFGBuildable* SourceBuilding, const USFExtendService* Service)
{
    TArray<ESFExtendDirection> Sides;
    for (const auto Direction : {ESFExtendDirection::Right, ESFExtendDirection::Left})
    {
        if (IsOpen(Direction, SourceBuilding, Service)) Sides.Add(Direction);
    }
    return Sides;
}
