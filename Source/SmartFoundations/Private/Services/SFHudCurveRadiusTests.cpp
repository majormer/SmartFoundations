// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS

#include "Buildables/FGBuildable.h"
#include "Data/SFBuildableSizeRegistry.h"
#include "Engine/World.h"
#include "Features/Extend/SFExtendCloneTopology.h"
#include "Features/Extend/SFExtendControlFrame.h"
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
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    USFSubsystem* Smart = NewObject<USFSubsystem>(World);
    FSFPositionCalculator Calculator;
    for (ESFScaleAxis Axis : {ESFScaleAxis::X, ESFScaleAxis::Y})
    for (int32 Gap : {0, 200, -200, -1000})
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
    FSFCounterState Straight = Smart->GetCounterState();
    Straight.RotationZ = 0;
    Smart->UpdateCounterState(Straight);
    TestFalse(TEXT("A straight row has no curve radius"), Smart->GetHudService()->BuildCounterDisplayLines().Key.Contains(TEXT("R=")));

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
    auto* Source = World->SpawnActor<AFGBuildable>(Factory);
    if (!TestNotNull(TEXT("Source Constructor"), Source)) return false;
    Active->SetObjectPropertyValue_InContainer(Smart, Parent);
    BuildClass->SetObjectPropertyValue_InContainer(Parent, Factory);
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
    const FVector Size = USFBuildableSizeRegistry::GetProfile(Factory).DefaultSize;
    const auto Row = CalculateExtendCellPlacement(FRotator(0, 37, 0), Size, Size.Y, Curved, 0, 1);
    const double RowRadius = Row.WorldOffset.Size2D() / (200.0 * FMath::Sin(FMath::DegreesToRadians(5.0)));
    const FString Expected = FString::Printf(TEXT("R=%.1fm"), RowRadius);
    TestTrue(TEXT("Live Extend displays its own row radius"), Smart->GetHudService()->BuildCounterDisplayLines().Key.Contains(Expected));
    Live->SetPropertyValue_InContainer(Extend, false);
    FSFCloneTopology Topology;
    Topology.ParentBuildClass = Factory->GetName();
    Extend->ReplayRestoreCloneTopology(Parent, Topology);
    TestTrue(TEXT("Restore owns the module preview"), Extend->OwnsRestoredPreview(Parent));
    TestTrue(TEXT("A restored module displays its replay radius"), Smart->GetHudService()->BuildCounterDisplayLines().Key.Contains(Expected));
    Active->SetObjectPropertyValue_InContainer(Smart, nullptr);
    TestFalse(TEXT("An unequipped restored module has no preview radius"), Smart->GetHudService()->BuildCounterDisplayLines().Key.Contains(TEXT("R=")));
    Extend->Shutdown();
    return true;
}
#endif
