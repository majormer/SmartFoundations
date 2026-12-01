// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Features/ObserverPreview/SFObserverPreviewSnapshot.h"
#include "Misc/PackageName.h"

bool FSFObserverSplineShape::IsValid() const
{
    const auto Within = [](const auto& Value, float Limit)
    {
        return !Value.ContainsNaN() && Value.GetAbsMax() <= Limit;
    };
    return ForwardAxis < 3 && !Up.ContainsNaN() && FMath::IsNearlyEqual(Up.SizeSquared(), 1.0f, 0.02f)
        && Within(Start, 8000.0f) && Within(End, 8000.0f)
        && Within(StartTangent, 16000.0f) && Within(EndTangent, 16000.0f)
        && Within(StartScale, 100.0f) && Within(EndScale, 100.0f)
        && Within(StartOffset, 8000.0f) && Within(EndOffset, 8000.0f)
        && FMath::Abs(StartRoll) <= 360.0f && FMath::Abs(EndRoll) <= 360.0f
        && FMath::Abs(BoundaryMin) <= 8000.0f && FMath::Abs(BoundaryMax) <= 8000.0f;
}

void FSFObserverSplineShape::Serialize(FArchive& Ar)
{
    Ar << Start << StartTangent << End << EndTangent << Up;
    Ar << StartScale << EndScale << StartOffset << EndOffset;
    Ar << StartRoll << EndRoll << BoundaryMin << BoundaryMax;
    Ar.SerializeBits(&ForwardAxis, 2);
    uint8 Smooth = bSmoothInterpolation ? 1 : 0;
    Ar.SerializeBits(&Smooth, 1);
    bSmoothInterpolation = Smooth != 0;
}

bool FSFObserverPreviewSnapshot::IsApprovedMeshPath(const FString& Path)
{
    if (Path.Len() > MaxMeshPathLength || !Path.StartsWith(TEXT("/Game/FactoryGame/Buildable/"), ESearchCase::CaseSensitive)
        || !FPackageName::IsValidObjectPath(Path))
    {
        return false;
    }

    // The wire format uses one ASCII byte per character. Package and asset names
    // are validated before a client can resolve them through its asset registry.
    for (TCHAR Character : Path)
    {
        if (!(Character >= 'A' && Character <= 'Z') && !(Character >= 'a' && Character <= 'z')
            && !(Character >= '0' && Character <= '9') && Character != '/'
            && Character != '_' && Character != '-' && Character != '.')
        {
            return false;
        }
    }
    return true;
}

bool FSFObserverPreviewSnapshot::HasValidLayout() const
{
    if (Parts.Num() > MaxParts || MeshPaths.Num() > MaxMeshes || Parts.IsEmpty() != MeshPaths.IsEmpty())
    {
        return false;
    }
    int32 PathBytes = 0;
    for (const FString& Path : MeshPaths)
    {
        if (!IsApprovedMeshPath(Path)) return false;
        PathBytes += Path.Len();
    }
    if (PathBytes > MaxTotalMeshPathBytes) return false;

    int32 SplineCount = 0;
    for (const FSFObserverMeshPose& Part : Parts)
    {
        if (!MeshPaths.IsValidIndex(Part.MeshIndex) || Part.MaterialState >= 3
            || Part.Location.ContainsNaN() || Part.Rotation.ContainsNaN()
            || Part.ScaleHundredths.ContainsNaN() || Part.ScaleHundredths.GetAbsMax() > 10000.0)
        {
            return false;
        }
        if (Part.Spline.IsSet() && (++SplineCount > MaxSplineParts || !Part.Spline->IsValid())) return false;
    }
    return true;
}

bool FSFObserverPreviewSnapshot::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
    bOutSuccess = false;
    if (Ar.IsSaving() && !HasValidLayout())
    {
        Ar.SetError();
        return true;
    }

    uint32 MeshCount = Ar.IsSaving() ? static_cast<uint32>(MeshPaths.Num()) : 0;
    uint32 PartCount = Ar.IsSaving() ? static_cast<uint32>(Parts.Num()) : 0;
    Ar.SerializeIntPacked(Revision);
    Ar.SerializeInt(MeshCount, MaxMeshes + 1);
    Ar.SerializeInt(PartCount, MaxParts + 1);
    if (Ar.IsError() || MeshCount > MaxMeshes || PartCount > MaxParts)
    {
        Ar.SetError();
        return true;
    }

    if (Ar.IsLoading())
    {
        MeshPaths.SetNum(MeshCount);
        Parts.SetNum(PartCount);
    }
    int32 PathBytes = 0;
    for (FString& Path : MeshPaths)
    {
        uint32 Length = Ar.IsSaving() ? static_cast<uint32>(Path.Len()) : 0;
        Ar.SerializeInt(Length, MaxMeshPathLength + 1);
        PathBytes += Length;
        if (Ar.IsError() || Length > MaxMeshPathLength || PathBytes > MaxTotalMeshPathBytes)
        {
            Ar.SetError();
            return true;
        }
        if (Ar.IsLoading())
        {
            Path.Reset();
            Path.Reserve(Length);
        }
        for (uint32 Index = 0; Index < Length; ++Index)
        {
            uint8 Character = Ar.IsSaving() ? static_cast<uint8>(Path[Index]) : 0;
            Ar.SerializeBits(&Character, 8);
            if (Ar.IsLoading()) Path.AppendChar(static_cast<TCHAR>(Character));
        }
    }

    bool bVectorsValid = true;
    int32 SplineCount = 0;
    for (FSFObserverMeshPose& Part : Parts)
    {
        bool bPositionValid = false;
        bool bScaleValid = false;
        Part.Location.NetSerialize(Ar, Map, bPositionValid);
        Part.Rotation.SerializeCompressedShort(Ar);
        Part.ScaleHundredths.NetSerialize(Ar, Map, bScaleValid);
        uint32 MeshIndex = Part.MeshIndex;
        uint32 State = Part.MaterialState;
        Ar.SerializeInt(MeshIndex, MaxMeshes);
        Ar.SerializeInt(State, 3);
        if (Ar.IsLoading())
        {
            Part.MeshIndex = static_cast<uint8>(MeshIndex);
            Part.MaterialState = static_cast<uint8>(State);
        }
        uint8 HasSpline = Part.Spline.IsSet() ? 1 : 0;
        Ar.SerializeBits(&HasSpline, 1);
        if (Ar.IsLoading())
        {
            Part.Spline.Reset();
            if (HasSpline) Part.Spline.Emplace();
        }
        if (HasSpline)
        {
            if (++SplineCount > MaxSplineParts || Ar.IsError())
            {
                Ar.SetError();
                return true;
            }
            Part.Spline->Serialize(Ar);
        }
        bVectorsValid &= bPositionValid && bScaleValid;
    }
    bOutSuccess = bVectorsValid && !Ar.IsError() && HasValidLayout();
    if (!bOutSuccess) Ar.SetError();
    return true;
}
