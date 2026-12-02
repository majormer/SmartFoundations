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

    for (const FSFObserverMeshPose& Part : Parts)
    {
        if (!MeshPaths.IsValidIndex(Part.MeshIndex) || Part.MaterialState >= 3
            || Part.Location.ContainsNaN() || Part.Rotation.ContainsNaN()
            || Part.ScaleHundredths.ContainsNaN() || Part.ScaleHundredths.GetAbsMax() > 10000.0
            || (Part.Spline.IsSet() && !Part.Spline->IsValid()))
        {
            return false;
        }
    }
    return true;
}

bool FSFObserverPreviewSnapshot::HasValidFragment() const
{
    if (Revision == 0 || FragmentCount == 0 || FragmentCount > MaxFragments || FragmentIndex >= FragmentCount
        || (Parts.IsEmpty() && FragmentCount != 1) || Parts.Num() > MaxPartsPerFragment || !HasValidLayout())
    {
        return false;
    }
    int32 Splines = 0;
    for (const auto& Part : Parts)
    {
        if (Part.Spline.IsSet() && ++Splines > MaxSplinePartsPerFragment) return false;
    }
    return true;
}

TArray<FSFObserverPreviewSnapshot> FSFObserverPreviewSnapshot::Split() const
{
    if (Revision == 0 || !HasValidLayout()) return {};
    TArray<FSFObserverPreviewSnapshot> Messages;
    Messages.AddDefaulted();
    int32 Splines = 0;
    for (const auto& Part : Parts)
    {
        const bool bCurve = Part.Spline.IsSet();
        if (Messages.Last().Parts.Num() == MaxPartsPerFragment || (bCurve && Splines == MaxSplinePartsPerFragment))
        {
            Messages.AddDefaulted();
            Splines = 0;
        }

        auto& Fragment = Messages.Last();
        auto& LocalPart = Fragment.Parts.Add_GetRef(Part);
        LocalPart.MeshIndex = static_cast<uint8>(Fragment.MeshPaths.AddUnique(MeshPaths[Part.MeshIndex]));
        if (bCurve) ++Splines;
    }
    if (Messages.Num() > MaxFragments) return {};
    for (int32 Index = 0; Index < Messages.Num(); ++Index)
    {
        auto& Message = Messages[Index];
        Message.Revision = Revision;
        Message.FragmentIndex = static_cast<uint8>(Index);
        Message.FragmentCount = static_cast<uint8>(Messages.Num());
    }
    return Messages;
}

bool FSFObserverPreviewSnapshot::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
    bOutSuccess = false;
    if (Ar.IsSaving() && !HasValidFragment())
    {
        Ar.SetError();
        return true;
    }

    uint32 Index = FragmentIndex;
    uint32 Count = FragmentCount;
    uint32 MeshCount = Ar.IsSaving() ? static_cast<uint32>(MeshPaths.Num()) : 0;
    uint32 PartCount = Ar.IsSaving() ? static_cast<uint32>(Parts.Num()) : 0;
    Ar.SerializeIntPacked(Revision);
    Ar.SerializeInt(Index, MaxFragments);
    Ar.SerializeInt(Count, MaxFragments + 1);
    Ar.SerializeInt(MeshCount, MaxMeshes + 1);
    Ar.SerializeInt(PartCount, MaxPartsPerFragment + 1);
    if (Ar.IsError() || Revision == 0 || Count == 0 || Count > MaxFragments || Index >= Count
        || MeshCount > MaxMeshes || PartCount > MaxPartsPerFragment || (PartCount == 0 && Count != 1))
    {
        Ar.SetError();
        return true;
    }

    if (Ar.IsLoading())
    {
        FragmentIndex = static_cast<uint8>(Index);
        FragmentCount = static_cast<uint8>(Count);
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
        for (uint32 CharacterIndex = 0; CharacterIndex < Length; ++CharacterIndex)
        {
            uint8 Character = Ar.IsSaving() ? static_cast<uint8>(Path[CharacterIndex]) : 0;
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
            if (++SplineCount > MaxSplinePartsPerFragment || Ar.IsError())
            {
                Ar.SetError();
                return true;
            }
            Part.Spline->Serialize(Ar);
        }
        bVectorsValid &= bPositionValid && bScaleValid;
    }
    bOutSuccess = bVectorsValid && !Ar.IsError() && HasValidFragment();
    if (!bOutSuccess) Ar.SetError();
    return true;
}

bool FSFObserverPreviewAssembly::Add(const FSFObserverPreviewSnapshot& Fragment, uint32 AppliedRevision, double Now,
    FSFObserverPreviewSnapshot& Complete)
{
    using FSnapshot = FSFObserverPreviewSnapshot;
    Expire(Now);
    if (!Fragment.HasValidFragment() || !FSnapshot::IsNewer(Fragment.Revision, AppliedRevision)) return false;
    if (Fragment.Revision != GetPendingRevision())
    {
        if (!FSnapshot::IsNewer(Fragment.Revision, NewestRevision)) return false;
        Reset();
        NewestRevision = Fragment.Revision;
        Deadline = Now + 0.5;
        Fragments.SetNum(Fragment.FragmentCount);
    }
    if (Fragment.FragmentCount != Fragments.Num() || Fragments[Fragment.FragmentIndex].IsSet()) return false;
    PartsReceived += Fragment.Parts.Num();
    if (PartsReceived > FSnapshot::MaxParts)
    {
        Reset();
        return false;
    }
    Fragments[Fragment.FragmentIndex] = Fragment;
    if (++Received != Fragments.Num()) return false;

    Complete = {};
    Complete.Revision = NewestRevision;
    for (const auto& Entry : Fragments)
    {
        for (const auto& Part : Entry->Parts)
        {
            auto& Out = Complete.Parts.Add_GetRef(Part);
            Out.MeshIndex = static_cast<uint8>(Complete.MeshPaths.AddUnique(Entry->MeshPaths[Part.MeshIndex]));
        }
    }
    Reset();
    return Complete.HasValidLayout();
}

void FSFObserverPreviewAssembly::Expire(double Now)
{
    if (!Fragments.IsEmpty() && Now >= Deadline) Reset();
}

void FSFObserverPreviewAssembly::Reset()
{
    Deadline = 0;
    Received = 0;
    PartsReceived = 0;
    Fragments.Reset();
}
