// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "Features/Scaling/SFConveyorLiftFloorSeam.h"

#include "Buildables/FGBuildableFoundation.h"
#include "Core/SFNativeHit.h"
#include "Engine/World.h"

namespace
{
    constexpr double PlaneTolerance = 0.1; // centimetres
    constexpr double EdgeTolerance = 0.01;

    bool ReadSurface(const FHitResult& Original, SFConveyorLiftFloorSeam::FSurface& Out)
    {
        if (!Original.bBlockingHit || Original.bStartPenetrating || Original.ImpactNormal.Z < 0.999) return false;
        FHitResult Resolved = Original;
        SFNativeHit::ResolveForPlacement(Resolved);
        const auto* Floor = Cast<AFGBuildableFoundation>(Resolved.GetActor());
        if (!IsValid(Floor) || Floor->mIsFrame || !FMath::IsNearlyZero(Floor->mElevation)
            || Floor->GetActorUpVector().Z < 0.999 || Floor->mWidth <= 0 || Floor->mDepth <= 0) return false;
        // A lightweight collision component can own many tiles. Use the actual
        // instance's native floor transform before resolving the next hit.
        Out = {Floor->GetActorTransform(), FVector2D(Floor->mWidth, Floor->mDepth) * 0.5,
            Original.ImpactPoint, Original.ImpactNormal};
        return true;
    }
}

bool SFConveyorLiftFloorSeam::CoversRequestedCenter(TConstArrayView<FSurface> Surfaces, const FVector& Center)
{
    if (Surfaces.Num() != 4) return false;
    const FSurface& First = Surfaces[0];
    bool bDistinctTiles = false;
    uint8 Quadrants = 0;
    for (const FSurface& Surface : Surfaces)
    {
        if (Surface.Normal.Z < 0.999 || !FMath::IsNearlyEqual(Surface.Point.Z, First.Point.Z, PlaneTolerance)) return false;
        const FVector Projected = Surface.Foundation.InverseTransformPosition(FVector(Center.X, Center.Y, Surface.Point.Z));
        if (FMath::Abs(Projected.X) > Surface.HalfExtent.X + EdgeTolerance
            || FMath::Abs(Projected.Y) > Surface.HalfExtent.Y + EdgeTolerance) return false;
        const FVector Offset = First.Foundation.InverseTransformVectorNoScale(Surface.Point - Center);
        if (FMath::IsNearlyZero(Offset.X) || FMath::IsNearlyZero(Offset.Y)) return false;
        const uint8 Quadrant = (Offset.X > 0 ? 1 : 0) | (Offset.Y > 0 ? 2 : 0);
        Quadrants |= 1 << Quadrant;
        bDistinctTiles |= FVector::DistSquared2D(First.Foundation.GetLocation(), Surface.Foundation.GetLocation()) > 1.0;
    }
    return bDistinctTiles && Quadrants == 0xF;
}

bool SFConveyorLiftFloorSeam::FindHits(UWorld* World, const FTransform& Pose, const FVector& Start, const FVector& End,
    const FCollisionQueryParams& Query, TConstArrayView<FHitResult> CenterHits, TArray<FHitResult>& Out)
{
    if (!World) return false;
    auto Trace = [&](const FVector& Offset, FHitResult& Hit, FSurface& Surface)
    {
        return World->LineTraceSingleByChannel(Hit, Start + Offset, End + Offset, ECC_Visibility, Query)
            && ReadSurface(Hit, Surface);
    };
    // A ray precisely between touching native meshes can miss both. Obtain
    // the actual floor's frame with a one-centimetre probe. Four real top hits
    // around the requested point distinguish an interior seam from an outer edge.
    FSurface First;
    FHitResult Hit;
    if (!Trace(Pose.GetUnitAxis(EAxis::X), Hit, First) && !Trace(Pose.GetUnitAxis(EAxis::Y), Hit, First)) return false;
    const FVector X = First.Foundation.GetUnitAxis(EAxis::X);
    const FVector Y = First.Foundation.GetUnitAxis(EAxis::Y);
    TArray<FSurface, TInlineAllocator<4>> Surfaces;
    TArray<FHitResult, TInlineAllocator<4>> Hits;
    for (const FVector Offset : {X + Y, X - Y, -X + Y, -X - Y})
    {
        FSurface Surface;
        if (!Trace(Offset, Hit, Surface)) return false;
        Surfaces.Add(Surface);
        Hits.Add(Hit);
    }
    if (!CoversRequestedCenter(Surfaces, Pose.GetLocation())) return false;
    for (const FHitResult& Center : CenterHits)
    {
        if (!Center.bBlockingHit || Center.ImpactPoint.Z < Surfaces[0].Point.Z - PlaneTolerance) continue;
        FSurface CenterSurface;
        if (!ReadSurface(Center, CenterSurface)
            || !FMath::IsNearlyEqual(CenterSurface.Point.Z, Surfaces[0].Point.Z, PlaneTolerance)) return false;
    }
    // Native placement receives the real instance, collision component and impact point.
    Out.Append(Hits.GetData(), Hits.Num());
    return true;
}
