// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#pragma once

#include "CoreMinimal.h"
#include "Engine/NetSerialization.h"
#include "SFObserverPreviewSnapshot.generated.h"

struct FSFObserverSplineShape
{
    FVector3f Start = FVector3f::ZeroVector;
    FVector3f StartTangent = FVector3f::ZeroVector;
    FVector3f End = FVector3f::ZeroVector;
    FVector3f EndTangent = FVector3f::ZeroVector;
    FVector3f Up = FVector3f::UpVector;
    FVector2f StartScale = FVector2f(1.0f, 1.0f);
    FVector2f EndScale = FVector2f(1.0f, 1.0f);
    FVector2f StartOffset = FVector2f::ZeroVector;
    FVector2f EndOffset = FVector2f::ZeroVector;
    float StartRoll = 0.0f;
    float EndRoll = 0.0f;
    float BoundaryMin = 0.0f;
    float BoundaryMax = 0.0f;
    uint8 ForwardAxis = 0;
    bool bSmoothInterpolation = false;

    bool IsValid() const;
    void Serialize(FArchive& Ar);
    bool operator==(const FSFObserverSplineShape& Other) const = default;
};

struct FSFObserverMeshPose
{
    FVector_NetQuantize10 Location;
    FRotator Rotation = FRotator::ZeroRotator;
    FVector_NetQuantize10 ScaleHundredths = FVector(100.0);
    uint8 MeshIndex = 0;
    uint8 MaterialState = 0;
    TOptional<FSFObserverSplineShape> Spline;

    bool operator==(const FSFObserverMeshPose& Other) const
    {
        return Location == Other.Location && Rotation == Other.Rotation
            && ScaleHundredths == Other.ScaleHundredths && MeshIndex == Other.MeshIndex
            && MaterialState == Other.MaterialState && Spline == Other.Spline;
    }
};

USTRUCT()
struct FSFObserverPreviewSnapshot
{
    GENERATED_BODY()

    static constexpr int32 MaxParts = 64;
    static constexpr int32 MaxSplineParts = 8;
    static constexpr int32 MaxMeshes = 16;
    static constexpr int32 MaxMeshPathLength = 160;
    static constexpr int32 MaxTotalMeshPathBytes = 1536;

    uint32 Revision = 0;
    TArray<FString> MeshPaths;
    TArray<FSFObserverMeshPose> Parts;

    bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess);
    bool HasValidLayout() const;
    static bool IsApprovedMeshPath(const FString& Path);

    static bool IsNewer(uint32 Incoming, uint32 Previous)
    {
        return Incoming != 0 && (Previous == 0 || static_cast<int32>(Incoming - Previous) > 0);
    }
};

template<>
struct TStructOpsTypeTraits<FSFObserverPreviewSnapshot> : TStructOpsTypeTraitsBase2<FSFObserverPreviewSnapshot>
{
    enum { WithNetSerializer = true };
};
