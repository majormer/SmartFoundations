// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Features/ObserverPreview/SFObserverPreviewSnapshot.h"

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
    for (int32 Index = 0; Index < FSFObserverPreviewSnapshot::MaxSplineParts; ++Index)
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
    bool bSuccess = false;
    FBitWriter Writer(32768, false);
    Source.NetSerialize(Writer, nullptr, bSuccess);
    TestTrue(TEXT("Maximum part count serializes within a 4 KiB budget"), bSuccess && Writer.GetNumBytes() <= 4096);
    FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
    FSFObserverPreviewSnapshot Copy;
    Copy.NetSerialize(Reader, nullptr, bSuccess);
    if (!TestTrue(TEXT("Largest snapshot decodes"), bSuccess)
        || !TestEqual(TEXT("Every pose is present"), Copy.Parts.Num(), Source.Parts.Num()))
    {
        return false;
    }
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
    }
    Source.Parts[FSFObserverPreviewSnapshot::MaxSplineParts].Spline.Emplace();
    TestFalse(TEXT("An extra spline is rejected before serialization"), Source.HasValidLayout());
    Source.Parts[FSFObserverPreviewSnapshot::MaxSplineParts].Spline.Reset();
    Source.Parts[0].Spline->ForwardAxis = 3;
    TestFalse(TEXT("An invalid spline axis is rejected"), Source.HasValidLayout());
    Source.Parts[0].Spline->ForwardAxis = 1;
    const uint8 FirstMesh = Source.Parts[0].MeshIndex;
    Source.Parts[0].MeshIndex = FSFObserverPreviewSnapshot::MaxMeshes;
    TestFalse(TEXT("An unknown mesh index is rejected"), Source.HasValidLayout());
    Source.Parts[0].MeshIndex = FirstMesh;
    TestFalse(TEXT("Non-buildable assets are rejected"), FSFObserverPreviewSnapshot::IsApprovedMeshPath(TEXT("/Game/FactoryGame/Map/SomeMesh.SomeMesh")));
    Source.Parts.AddDefaulted();
    FBitWriter Oversize(8192, false);
    Source.NetSerialize(Oversize, nullptr, bSuccess);
    TestFalse(TEXT("Oversized snapshots are rejected before serialization"), bSuccess);
    TestFalse(TEXT("An older snapshot cannot undo a clear"), FSFObserverPreviewSnapshot::IsNewer(10, 11));
    TestFalse(TEXT("A duplicate snapshot is ignored"), FSFObserverPreviewSnapshot::IsNewer(11, 11));
    TestTrue(TEXT("The next revision is accepted"), FSFObserverPreviewSnapshot::IsNewer(12, 11));
    TestTrue(TEXT("Wraparound skips revision zero"), FSFObserverPreviewSnapshot::IsNewer(1, MAX_uint32));
    return true;
}
#endif
