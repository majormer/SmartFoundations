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
    TArray<float> WirePrimitiveData;

    bool HasDeformation() const { return Spline.IsSet() || !WirePrimitiveData.IsEmpty(); }

    bool operator==(const FSFObserverMeshPose& Other) const
    {
        return Location == Other.Location && Rotation == Other.Rotation
            && ScaleHundredths == Other.ScaleHundredths && MeshIndex == Other.MeshIndex
            && MaterialState == Other.MaterialState && Spline == Other.Spline
            && WirePrimitiveData == Other.WirePrimitiveData;
    }
};

USTRUCT()
struct FSFObserverPreviewSnapshot
{
    GENERATED_BODY()

    // One Refinery Extend copy can use 26 parts. Fit three complete copies and
    // keep the existing limits on parts and curves per message.
    static constexpr int32 MaxParts = 96;
    static constexpr int32 MaxPartsPerFragment = 32;
    static constexpr int32 MaxDeformedPartsPerFragment = 8;
    static constexpr int32 MaxWirePrimitiveValues = 36;
    static constexpr int32 MaxFragments = (MaxParts + MaxDeformedPartsPerFragment - 1) / MaxDeformedPartsPerFragment;
    static constexpr int32 MaxMeshes = 16;
    static constexpr int32 MaxMeshPathLength = 160;
    static constexpr int32 MaxTotalMeshPathBytes = 1536;

    uint32 Revision = 0;
    uint8 FragmentIndex = 0;
    uint8 FragmentCount = 1;
    TArray<FString> MeshPaths;
    TArray<FSFObserverMeshPose> Parts;

    bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess);
    bool HasValidLayout() const;
    bool HasValidFragment() const;
    TArray<FSFObserverPreviewSnapshot> Split() const;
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

// A preview is published and rendered only after its entire revision arrives.
struct FSFObserverPreviewAssembly
{
    bool Add(const FSFObserverPreviewSnapshot& Fragment, uint32 AppliedRevision, double Now,
        FSFObserverPreviewSnapshot& Complete);
    void Expire(double Now);

    uint32 GetPendingRevision() const { return Fragments.IsEmpty() ? 0 : NewestRevision; }

private:
    void Reset();
    uint32 NewestRevision = 0;
    double Deadline = 0;
    int32 Received = 0;
    int32 PartsReceived = 0;
    TArray<TOptional<FSFObserverPreviewSnapshot>, TInlineAllocator<FSFObserverPreviewSnapshot::MaxFragments>> Fragments;
};
