// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS

#include "Buildables/FGBuildable.h"
#include "Data/SFBuildableSizeRegistry.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Features/Extend/SFExtendCloneTopology.h"
#include "Features/Extend/SFExtendControlFrame.h"
#include "Features/Extend/SFExtendRestoreReplayService.h"
#include "Features/Extend/SFExtendService.h"
#include "Holograms/Core/SFFactoryHologram.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Services/SFHudService.h"
#include "Subsystem/SFPositionCalculator.h"
#include "Subsystem/SFSubsystem.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFHudCurveRadiusTest, "SmartFoundations.HUD.CurveRadius",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFHudCurveRadiusTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Preview world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    USFSubsystem* Smart = NewObject<USFSubsystem>(World);
    UClass* Factory = LoadClass<AFGBuildable>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/ConstructorMk1/Build_ConstructorMk1.Build_ConstructorMk1_C"));
    auto* Parent = World->SpawnActor<ASFFactoryHologram>();
    auto* Extend = NewObject<USFExtendService>(Smart);
    auto* Live = FindFProperty<FBoolProperty>(Extend->GetClass(), TEXT("bHasValidTarget"));
    auto* Active = FindFProperty<FWeakObjectProperty>(Smart->GetClass(), TEXT("ActiveHologram"));
    auto* Service = FindFProperty<FObjectPropertyBase>(Smart->GetClass(), TEXT("ExtendService"));
    auto* BuildClass = FindFProperty<FClassProperty>(AFGHologram::StaticClass(), TEXT("mBuildClass"));
    if (!TestNotNull(TEXT("Constructor asset"), Factory) || !TestNotNull(TEXT("Factory hologram"), Parent)
        || !TestNotNull(TEXT("Live Extend flag"), Live) || !TestNotNull(TEXT("Active hologram field"), Active)
        || !TestNotNull(TEXT("Extend service field"), Service) || !TestNotNull(TEXT("Build class field"), BuildClass))
        return false;
    BuildClass->SetObjectPropertyValue_InContainer(Parent, Factory);
    Smart->RegisterActiveHologram(Parent);
    const FVector Size = USFBuildableSizeRegistry::GetProfile(Factory).DefaultSize;
    if (!TestFalse(TEXT("Rectangular Constructor footprint"), FMath::IsNearlyEqual(Size.X, Size.Y))
        || !TestTrue(TEXT("Scaling uses the registered footprint"), Smart->GetCachedBuildingSize().Equals(Size))) return false;
    FSFPositionCalculator Calculator;
    for (ESFScaleAxis Axis : {ESFScaleAxis::X, ESFScaleAxis::Y})
    for (int32 Gap : {0, 200, -200, -1200})
    for (float Turn : {10.f, -10.f})
    {
        FSFCounterState State = Smart->GetCounterState();
        State.GridCounters = FIntVector(3, 3, 1);
        State.RotationAxis = Axis;
        State.RotationZ = Turn;
        State.SpacingX = Axis == ESFScaleAxis::X ? Gap : 0;
        State.SpacingY = Axis == ESFScaleAxis::Y ? Gap : 0;
        Smart->UpdateCounterState(State);
        const FString Hud = Smart->GetHudService()->BuildCounterDisplayLines().Key;
        for (const FVector Origin : {FVector::ZeroVector, FVector(137, -83, 27)})
        for (double Yaw : {0., 90., 180., 270., 37.})
        {
            const FVector Placed = Calculator.CalculateChildPosition(
                Axis == ESFScaleAxis::X ? 1 : 0, Axis == ESFScaleAxis::Y ? 1 : 0, 0,
                Origin, FRotator(0, Yaw, 0), Smart->GetCachedBuildingSize(), State);
            // Recover the radius from one placed chord, independently of the placement formula.
            const double RadiusMeters = FVector::Dist(Origin, Placed)
                / (200.0 * FMath::Sin(FMath::DegreesToRadians(FMath::Abs(Turn) * 0.5)));
            const FString Expected = FString::Printf(TEXT("R=%.1fm"), RadiusMeters);
            TestTrue(FString::Printf(TEXT("%s axis, gap %d, turn %.0f, origin %s, yaw %.0f displays %s"),
                Axis == ESFScaleAxis::X ? TEXT("X") : TEXT("Y"), Gap, Turn,
                *Origin.ToCompactString(), Yaw, *Expected), Hud.Contains(Expected));
        }
    }
    FSFCounterState Staggered = Smart->GetCounterState();
    Staggered.GridCounters = FIntVector(1, 1, 1);
    Staggered.SpacingX = Staggered.SpacingY = 0;
    Staggered.RotationZ = 10;
    for (ESFScaleAxis Axis : {ESFScaleAxis::X, ESFScaleAxis::Y})
    {
        Staggered.RotationAxis = Axis;
        Staggered.StaggerX = Axis == ESFScaleAxis::X ? 100 : 0;
        Staggered.StaggerY = Axis == ESFScaleAxis::Y ? 100 : 0;
        Smart->UpdateCounterState(Staggered);
        const FString Hud = Smart->GetHudService()->BuildCounterDisplayLines().Key;
        TestTrue(TEXT("Stagger along the curve reports only its angle"), Hud.Contains(TEXT("10.0")) && !Hud.Contains(TEXT("R=")));
        Swap(Staggered.StaggerX, Staggered.StaggerY);
        Smart->UpdateCounterState(Staggered);
        TestTrue(TEXT("Transverse stagger preserves the base-row radius"), Smart->GetHudService()->BuildCounterDisplayLines().Key.Contains(TEXT("R=")));
    }
    BuildClass->SetObjectPropertyValue_InContainer(Parent, nullptr);
    TestFalse(TEXT("An unconfigured hologram has no radius"), Smart->GetHudService()->BuildCounterDisplayLines().Key.Contains(TEXT("R=")));
    BuildClass->SetObjectPropertyValue_InContainer(Parent, Factory);
    FSFCounterState Straight = Smart->GetCounterState();
    Straight.StaggerX = Straight.StaggerY = 0;
    Straight.RotationZ = 0;
    Smart->UpdateCounterState(Straight);
    TestFalse(TEXT("A straight row has no curve radius"), Smart->GetHudService()->BuildCounterDisplayLines().Key.Contains(TEXT("R=")));

    auto* Source = World->SpawnActor<AFGBuildable>(Factory);
    if (!TestNotNull(TEXT("Source Constructor"), Source)) return false;
    Active->SetObjectPropertyValue_InContainer(Smart, Parent);
    Service->SetObjectPropertyValue_InContainer(Smart, Extend);
    Extend->Initialize(Smart);
    Extend->SetServerCommitSourceBuilding(Source);
    Live->SetPropertyValue_InContainer(Extend, true);

    FSFCounterState Curved = Smart->GetCounterState();
    Curved.GridCounters = FIntVector(1, 1, 1);
    Curved.RotationAxis = ESFScaleAxis::Y;
    Curved.RotationZ = 10;
    Curved.SpacingX = 100;
    Curved.SpacingY = 375;
    Smart->UpdateCounterState(Curved);
    const auto Row = CalculateExtendCellPlacement(FRotator(0, 37, 0), Size, Size.Y, Curved, 0, 1);
    const double RowRadius = Row.WorldOffset.Size2D() / (200.0 * FMath::Sin(FMath::DegreesToRadians(5.0)));
    const FString Expected = FString::Printf(TEXT("R=%.1fm"), RowRadius);
    TestTrue(TEXT("Live Extend displays its own row radius"), Smart->GetHudService()->BuildCounterDisplayLines().Key.Contains(Expected));
    Live->SetPropertyValue_InContainer(Extend, false);
    FSFCloneTopology Topology;
    Topology.ParentBuildClass = Factory->GetName();
    auto* BeltClass = LoadClass<AFGBuildable>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/ConveyorBeltMk1/Build_ConveyorBeltMk1.Build_ConveyorBeltMk1_C"));
    if (!TestNotNull(TEXT("Saved module's Mk.1 belt"), BeltClass)) return false;
    FSFCloneHologram& Belt = Topology.ChildHolograms.AddDefaulted_GetRef();
    Belt.Role = TEXT("belt_segment");
    Belt.HologramId = TEXT("belt_segment_0");
    Belt.BuildClass = BeltClass->GetName();
    Belt.bHasSplineData = true;
    Belt.SplineData.Length = 400;
    for (float X : {0.f, 400.f})
    {
        FSFSplinePoint& Point = Belt.SplineData.Points.AddDefaulted_GetRef();
        Point.Local = Point.World = FSFVec3(X, 0, 0);
        Point.ArriveTangent = Point.LeaveTangent = FSFVec3(400, 0, 0);
    }
    Parent->SetActorLocationAndRotation(FVector(137, -83, 27), FRotator(15, 37, -5));
    if (!TestTrue(TEXT("Restore replays the saved module's belt"), Extend->ReplayRestoreCloneTopology(Parent, Topology))
        || !TestTrue(TEXT("Restore owns the replayed module"), Extend->OwnsRestoredPreview(Parent))) return false;

    Curved.StepsX = 50;
    Curved.StepsY = -25;
    for (ESFScaleAxis Axis : {ESFScaleAxis::X, ESFScaleAxis::Y})
    for (int32 ChainSign : {-1, 1})
    for (int32 RowSign : {-1, 1})
    for (float Turn : {-10.f, 10.f})
    {
        Curved.RotationAxis = Axis;
        Curved.GridCounters = FIntVector(ChainSign, RowSign, 1);
        Curved.RotationZ = Turn;
        Smart->UpdateCounterState(Curved);
        const FString Hud = Smart->GetHudService()->BuildCounterDisplayLines().Key;
        // Measure successive chords from the replay entry point, including its one-cell chain offset.
        TArray<double> Radii;
        FVector Previous = FVector::ZeroVector;
        for (int32 Step = 1; Step <= 3; ++Step)
        {
            const auto Cell = CalculateRestoredScaledClonePlacement(Parent, &Topology, Curved,
                Axis == ESFScaleAxis::X ? Step : 0, Axis == ESFScaleAxis::Y ? Step : 0);
            const double Rise = Axis == ESFScaleAxis::X ? Curved.StepsX : Curved.StepsY;
            const FVector Chord = Cell.WorldOffset - Previous - FVector(0, 0, Rise);
            Radii.Add(Chord.Size() / (200.0 * FMath::Sin(FMath::DegreesToRadians(5.0))));
            Previous = Cell.WorldOffset;
        }
        const bool bCircular = FMath::IsNearlyEqual(Radii[0], Radii[1], 0.001)
            && FMath::IsNearlyEqual(Radii[0], Radii[2], 0.001);
        const FString Label = FString::Printf(TEXT("Restore axis %s, chain %d, rows %d, turn %.0f"),
            Axis == ESFScaleAxis::X ? TEXT("X") : TEXT("Y"), ChainSign, RowSign, Turn);
        TestEqual(Label + TEXT(" replay has equal chords"), bCircular, Axis == ESFScaleAxis::X || RowSign < 0);
        if (bCircular)
            TestTrue(Label + TEXT(" reports replay radius"), Hud.Contains(FString::Printf(TEXT("R=%.1fm"), Radii[0])));
        else
            TestTrue(Label + TEXT(" reports angle only for unequal chords"), Hud.Contains(TEXT("10.0")) && !Hud.Contains(TEXT("R=")));
    }
    // Older restore records may omit the class, in which case replay supplies its default footprint.
    Topology.ParentBuildClass.Empty();
    BuildClass->SetObjectPropertyValue_InContainer(Parent, nullptr);
    Curved.RotationAxis = ESFScaleAxis::X;
    Smart->UpdateCounterState(Curved);
    if (!TestTrue(TEXT("Classless saved module replays"), Extend->ReplayRestoreCloneTopology(Parent, Topology))) return false;
    const auto LegacyCell = CalculateRestoredScaledClonePlacement(Parent, &Topology, Curved, 1, 0);
    const double LegacyRadius = (LegacyCell.WorldOffset - FVector(0, 0, Curved.StepsX)).Size()
        / (200.0 * FMath::Sin(FMath::DegreesToRadians(5.0)));
    TestTrue(TEXT("Classless restore uses the placement fallback footprint"),
        Smart->GetHudService()->BuildCounterDisplayLines().Key.Contains(FString::Printf(TEXT("R=%.1fm"), LegacyRadius)));
    Active->SetObjectPropertyValue_InContainer(Smart, nullptr);
    TestFalse(TEXT("An unequipped restored module has no preview radius"), Smart->GetHudService()->BuildCounterDisplayLines().Key.Contains(TEXT("R=")));
    Extend->Shutdown();
    return true;
}
#endif
