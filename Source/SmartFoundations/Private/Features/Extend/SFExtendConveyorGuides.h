// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#pragma once

#include "Buildables/FGBuildable.h"
#include "FGBuildableSubsystem.h"
#include "FGFactoryConnectionComponent.h"
#include "Hologram/FGBuildableHologram.h"

// Extend previews keep their authored transform and are deliberately excluded
// from native placement collision. Read aligned connections from the same
// nearby buildables without running the native placement step.
namespace SFExtendConveyorGuides
{
inline EGuideLineConnectionType GetGuideConnectionType(const UFGFactoryConnectionComponent& Port)
{
    switch (Port.GetDirection())
    {
    case EFactoryConnectionDirection::FCD_INPUT: return EGuideLineConnectionType::GLCT_Input;
    case EFactoryConnectionDirection::FCD_OUTPUT: return EGuideLineConnectionType::GLCT_Output;
    case EFactoryConnectionDirection::FCD_ANY: return EGuideLineConnectionType::GLCT_Any;
    default: return EGuideLineConnectionType::GLCT_None;
    }
}

inline void GatherAt(AFGBuildableHologram& Preview, const FVector& QueryCenter,
    TConstArrayView<UFGFactoryConnectionComponent*> PreviewPorts, float ToleranceCm,
    TArray<FFGHologramGuidelineData>& OutGuides)
{
    const auto* Buildables = AFGBuildableSubsystem::Get(Preview.GetWorld());
    if (!Buildables) return;

    constexpr float SearchRadiusCm = 1200.0f;
    const FVector Position = Preview.GetActorLocation();
    const FVector Extent(SearchRadiusCm);
    TArray<AFGBuildable*> Anchors;
    Buildables->GetCollidingBuildablesInBoundingBox(Anchors, FBox(QueryCenter - Extent, QueryCenter + Extent));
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
