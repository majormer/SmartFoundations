// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Features/ObserverPreview/SFObserverPreviewSnapshot.h"
#include "Misc/PackageName.h"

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

    return !Parts.ContainsByPredicate([this](const FSFObserverMeshPose& Part)
    {
        return !MeshPaths.IsValidIndex(Part.MeshIndex) || Part.MaterialState >= 3
            || Part.Location.ContainsNaN() || Part.Rotation.ContainsNaN()
            || Part.ScaleHundredths.ContainsNaN() || Part.ScaleHundredths.GetAbsMax() > 10000.0;
    });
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
        bVectorsValid &= bPositionValid && bScaleValid;
    }
    bOutSuccess = bVectorsValid && !Ar.IsError() && HasValidLayout();
    if (!bOutSuccess) Ar.SetError();
    return true;
}
