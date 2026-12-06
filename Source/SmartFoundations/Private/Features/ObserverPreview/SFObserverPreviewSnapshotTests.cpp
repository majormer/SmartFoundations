// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Features/ObserverPreview/SFObserverPreviewSnapshot.h"
#include "Constants/SFAssetPaths.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFObserverPreviewSnapshotTest,
    "SmartFoundations.ObserverPreview.BoundedSnapshots",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFObserverPreviewSnapshotTest::RunTest(const FString& Parameters)
{
    FSFObserverPreviewSnapshot Source;
    Source.Revision = 11;
    Source.MeshPaths.Add(TEXT("/Game/FactoryGame/Buildable/Factory/CA_Splitter/Mesh/SM_Splitter_01.SM_Splitter_01"));
    Source.MeshPaths.Add(TEXT("/Game/FactoryGame/Buildable/Test/Mesh/SM_Second.SM_Second"));
    for (int32 Index = 0; Index < FSFObserverPreviewSnapshot::MaxParts; ++Index)
    {
        auto& Part = Source.Parts.AddDefaulted_GetRef();
        Part.Location = FVector(-162000.0 + Index * 400.0, 302000.0, 7000.0);
        Part.Rotation = FRotator(0.0, -30.0 + Index, 0.0);
        Part.MaterialState = Index % 3;
        Part.MeshIndex = Index % Source.MeshPaths.Num();
        Part.ScaleHundredths = FVector(100.0, 150.0, 75.0);
    }
    for (int32 Index = 0; Index < 36; ++Index)
    {
        auto& Shape = Source.Parts[Index].Spline.Emplace();
        Shape.Start = FVector3f(25.0f, 0.0f, 20.0f);
        Shape.End = FVector3f(225.0f, 75.0f, 20.0f);
        Shape.StartTangent = FVector3f(180.0f, 0.0f, 0.0f);
        Shape.EndTangent = FVector3f(50.0f, 120.0f, 0.0f);
        Shape.EndRoll = 0.5f;
        Shape.EndScale = FVector2f(0.75f, 1.0f);
        Shape.StartOffset = FVector2f(5.0f, 20.0f);
        Shape.BoundaryMin = -25.0f;
        Shape.BoundaryMax = 50.0f;
        Shape.ForwardAxis = 1;
        Shape.bSmoothInterpolation = true;
    }
    // The three-Refinery layout also carries three separately shaped power lines.
    const int32 WireMeshIndex = Source.MeshPaths.Add(SFAssetPaths::PowerLinePreviewMesh);
    for (int32 Index = 36; Index < 39; ++Index)
    {
        auto& Part = Source.Parts[Index];
        Part.MeshIndex = static_cast<uint8>(WireMeshIndex);
        Part.WirePrimitiveData.Init(0.0f, 15);
        Part.WirePrimitiveData[11] = 8.95f * (Index - 35);
        Part.WirePrimitiveData[14] = -48.0f;
    }
    auto RefineryFrame = Source;
    RefineryFrame.Parts.SetNum(3 * 26);
    if (!TestTrue(TEXT("Three Refinery copies fit into bounded fragments"), RefineryFrame.Split().Num() > 1))
    {
        return false;
    }

    const auto Fragments = Source.Split();
    TArray<FSFObserverPreviewSnapshot> Decoded;
    for (auto Fragment : Fragments)
    {
        bool bSuccess = false;
        FBitWriter Writer(32768, false);
        Fragment.NetSerialize(Writer, nullptr, bSuccess);
        if (!TestTrue(TEXT("Each fragment remains within the 4 KiB budget"), bSuccess && Writer.GetNumBytes() <= 4096))
        {
            return false;
        }
        FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
        auto& Message = Decoded.AddDefaulted_GetRef();
        Message.NetSerialize(Reader, nullptr, bSuccess);
        if (!TestTrue(TEXT("Each fragment decodes"), bSuccess)) return false;
    }
    FSFObserverPreviewSnapshot Copy;
    FSFObserverPreviewAssembly Assembly;
    for (int32 Index = Decoded.Num() - 1; Index >= 0; --Index)
    {
        const bool bComplete = Assembly.Add(Decoded[Index], 0, 1.0, Copy);
        TestEqual(TEXT("Only a complete revision is ready to render"), bComplete, Index == 0);
        TestFalse(TEXT("A duplicate part cannot advance assembly"), Assembly.Add(Decoded[Index], 0, 1.1, Copy));
    }
    if (!TestEqual(TEXT("Every pose is present"), Copy.Parts.Num(), Source.Parts.Num())) return false;
    TestEqual(TEXT("Revision survives"), Copy.Revision, Source.Revision);
    TestTrue(TEXT("Mesh table survives"), Copy.MeshPaths == Source.MeshPaths);
    for (int32 Index = 0; Index < Source.Parts.Num(); ++Index)
    {
        TestTrue(TEXT("Position is within one millimeter"), Copy.Parts[Index].Location.Equals(Source.Parts[Index].Location, 0.1));
        TestTrue(TEXT("Rotation is preserved"), Copy.Parts[Index].Rotation.Equals(Source.Parts[Index].Rotation, 0.01));
        TestEqual(TEXT("Placement state is preserved"), Copy.Parts[Index].MaterialState, Source.Parts[Index].MaterialState);
        TestEqual(TEXT("Mesh index survives"), Copy.Parts[Index].MeshIndex, Source.Parts[Index].MeshIndex);
        TestTrue(TEXT("Nonuniform scale survives"), Copy.Parts[Index].ScaleHundredths.Equals(Source.Parts[Index].ScaleHundredths, 0.1));
        TestTrue(TEXT("Curve presence and deformation survive"), Copy.Parts[Index].Spline == Source.Parts[Index].Spline);
        TestTrue(TEXT("Each cable retains its individual primitive data"),
            Copy.Parts[Index].WirePrimitiveData == Source.Parts[Index].WirePrimitiveData);
    }
    auto AllCurved = Source;
    for (auto& Part : AllCurved.Parts)
    {
        Part.WirePrimitiveData.Reset();
        Part.Spline = Source.Parts[0].Spline;
    }
    const auto CurvedFragments = AllCurved.Split();
    if (!TestEqual(TEXT("Every curved part fits across the bounded fragment count"),
        CurvedFragments.Num(), FSFObserverPreviewSnapshot::MaxFragments)) return false;

    // The sender drains at most one fragment per tick. A 20 Hz client delivers the last of 12
    // after 0.55 s even with no loss. Check the resulting geometry as well as completion.
    for (int32 TicksPerSecond : {40, 20})
    {
        FSFObserverPreviewAssembly Paced;
        FSFObserverPreviewSnapshot Result;
        for (int32 Index = 0; Index < CurvedFragments.Num(); ++Index)
        {
            const bool bComplete = Paced.Add(CurvedFragments[Index], 0, double(Index) / TicksPerSecond, Result);
            TestEqual(FString::Printf(TEXT("%d Hz tick %d publishes only the complete frame"), TicksPerSecond, Index),
                bComplete, Index == CurvedFragments.Num() - 1);
        }
        TestTrue(FString::Printf(TEXT("%d Hz preserves every curved part"), TicksPerSecond),
            Result.Parts == AllCurved.Parts && Result.MeshPaths == AllCurved.MeshPaths);
    }

    FSFObserverPreviewAssembly Stalled;
    FSFObserverPreviewSnapshot Unused;
    Stalled.Add(CurvedFragments[0], 0, 5.0, Unused);
    Stalled.Add(CurvedFragments[0], 0, 5.4, Unused);
    Stalled.Expire(5.6);
    TestEqual(TEXT("Duplicate traffic cannot keep stalled geometry alive"), Stalled.GetPendingRevision(), 0u);
    Stalled.Add(CurvedFragments[1], 0, 5.7, Unused);
    TestEqual(TEXT("A late fragment cannot restart the expired frame"), Stalled.GetPendingRevision(), 0u);

    auto LargestMessage = Fragments.Last();
    LargestMessage.Revision = MAX_uint32;
    LargestMessage.MeshPaths.Reset();
    const FString Prefix(TEXT("/Game/FactoryGame/Buildable/Test/"));
    const FString Suffix(TEXT(".Mesh"));
    int32 RemainingPathBytes = FSFObserverPreviewSnapshot::MaxTotalMeshPathBytes;
    for (int32 Index = 0; Index < FSFObserverPreviewSnapshot::MaxMeshes; ++Index)
    {
        const FString Name = FString::Printf(TEXT("Asset%02d"), Index);
        const int32 PathLength = FMath::Min(FSFObserverPreviewSnapshot::MaxMeshPathLength,
            RemainingPathBytes - (FSFObserverPreviewSnapshot::MaxMeshes - 1 - Index) * 46);
        LargestMessage.MeshPaths.Add(Prefix + Name + FString::ChrN(PathLength - Prefix.Len() - Name.Len() - Suffix.Len(), 'A') + Suffix);
        RemainingPathBytes -= PathLength;
    }
    LargestMessage.Parts.SetNum(FSFObserverPreviewSnapshot::MaxPartsPerFragment);
    for (int32 Index = 0; Index < LargestMessage.Parts.Num(); ++Index)
    {
        auto& Part = LargestMessage.Parts[Index];
        Part.Location = FVector(900000.0, -900000.0, 900000.0);
        Part.Rotation = FRotator(170.0, -160.0, 150.0);
        Part.ScaleHundredths = FVector(10000.0);
        Part.MeshIndex = Index % LargestMessage.MeshPaths.Num();
        Part.Spline.Reset();
        Part.WirePrimitiveData.Reset();
        if (Index < FSFObserverPreviewSnapshot::MaxDeformedPartsPerFragment) Part.Spline = Source.Parts[0].Spline;
    }
    bool bLargestSuccess = false;
    FBitWriter LargestWriter(32768, false);
    LargestMessage.NetSerialize(LargestWriter, nullptr, bLargestSuccess);
    TestTrue(TEXT("The largest allowed fragment fits the wire budget"), bLargestSuccess && LargestWriter.GetNumBytes() <= 4096);

    LargestMessage.MeshPaths[0] = SFAssetPaths::PowerLinePreviewMesh;
    for (int32 Index = 0; Index < FSFObserverPreviewSnapshot::MaxDeformedPartsPerFragment; ++Index)
    {
        auto& Part = LargestMessage.Parts[Index];
        Part.MeshIndex = 0;
        Part.Spline.Reset();
        Part.WirePrimitiveData.Init(35.0f, FSFObserverPreviewSnapshot::MaxWirePrimitiveValues);
    }
    FBitWriter WireWriter(32768, false);
    LargestMessage.NetSerialize(WireWriter, nullptr, bLargestSuccess);
    TestTrue(TEXT("The largest cable data fits the same fragment budget"), bLargestSuccess && WireWriter.GetNumBytes() <= 4096);

    FSFObserverPreviewSnapshot Clear;
    Clear.Revision = 12;
    FSFObserverPreviewAssembly Pending;
    TestFalse(TEXT("A missing fragment leaves the frame pending"), Pending.Add(Decoded[0], 0, 2.0, Copy));
    TestTrue(TEXT("A newer clear applies immediately"), Pending.Add(Clear, 0, 2.1, Copy));
    TestTrue(TEXT("The clear contains no preview"), Copy.Parts.IsEmpty());
    TestFalse(TEXT("A late fragment cannot restore a cleared preview"), Pending.Add(Decoded.Last(), 12, 2.2, Copy));

    FSFObserverPreviewAssembly Expired;
    TestFalse(TEXT("Only one fragment arrived"), Expired.Add(Decoded[0], 0, 3.0, Copy));
    Expired.Expire(3.6);
    TestFalse(TEXT("A timed-out revision cannot begin again"), Expired.Add(Decoded.Last(), 0, 3.7, Copy));
    Source.Parts[0].Spline->ForwardAxis = 3;
    TestFalse(TEXT("An invalid spline axis is rejected"), Source.HasValidLayout());
    Source.Parts[0].Spline->ForwardAxis = 1;
    const uint8 FirstMesh = Source.Parts[0].MeshIndex;
    Source.Parts[0].MeshIndex = FSFObserverPreviewSnapshot::MaxMeshes;
    TestFalse(TEXT("An unknown mesh index is rejected"), Source.HasValidLayout());
    Source.Parts[0].MeshIndex = FirstMesh;
    TestFalse(TEXT("Non-buildable assets are rejected"), FSFObserverPreviewSnapshot::IsApprovedMeshPath(TEXT("/Game/FactoryGame/Map/SomeMesh.SomeMesh")));
    Source.Parts.AddDefaulted();
    TestTrue(TEXT("Oversized frames are discarded before fragment construction"), Source.Split().IsEmpty());
    TestFalse(TEXT("An older snapshot cannot undo a clear"), FSFObserverPreviewSnapshot::IsNewer(10, 11));
    TestFalse(TEXT("A duplicate snapshot is ignored"), FSFObserverPreviewSnapshot::IsNewer(11, 11));
    TestTrue(TEXT("The next revision is accepted"), FSFObserverPreviewSnapshot::IsNewer(12, 11));
    TestTrue(TEXT("Wraparound skips revision zero"), FSFObserverPreviewSnapshot::IsNewer(1, MAX_uint32));
    return true;
}
#endif
