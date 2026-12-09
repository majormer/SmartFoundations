// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once
#include "CoreMinimal.h"

class UWorld;
struct FCollisionQueryParams;
struct FHitResult;

namespace SFConveyorLiftFloorSeam
{
    struct FSurface
    {
        FTransform Foundation;
        FVector2D HalfExtent;
        FVector Point;
        FVector Normal;
    };

    bool CoversRequestedCenter(TConstArrayView<FSurface> Surfaces, const FVector& Center);
    bool FindHits(UWorld* World, const FTransform& Pose, const FVector& Start, const FVector& End,
        const FCollisionQueryParams& Query, TConstArrayView<FHitResult> CenterHits, TArray<FHitResult>& Out);
}
