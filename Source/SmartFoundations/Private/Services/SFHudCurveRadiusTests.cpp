// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Services/SFHudService.h"
#include "Subsystem/SFPositionCalculator.h"
#include "Subsystem/SFSubsystem.h"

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
    for (int32 Gap : {0, 200, -200})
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
    return true;
}
#endif
