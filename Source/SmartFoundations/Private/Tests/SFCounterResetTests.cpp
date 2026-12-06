// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "Subsystem/SFSubsystem.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFExpandedGridTest,
    "SmartFoundations.Controls.ExpandedGrid",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSFExpandedGridTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    USFSubsystem* Subsystem = NewObject<USFSubsystem>(World);

    FSFCounterState State;
    State.SpacingX = 120;
    for (int32 X = -2; X <= 2; ++X)
    {
        for (int32 Y = -2; Y <= 2; ++Y)
        {
            for (int32 Z = -2; Z <= 2; ++Z)
            {
                State.GridCounters = FIntVector(X, Y, Z);
                Subsystem->UpdateCounterState(State);
                const bool bExpected = X == -2 || X == 2 || Y == -2 || Y == 2 || Z == -2 || Z == 2;
                TestEqual(*State.GridCounters.ToString(), Subsystem->IsSmartScalingActive(), bExpected);
            }
        }
    }

    // A signed singleton with a spacing override is displayable without being an expanded grid.
    State.GridCounters = FIntVector(-1, 0, 1);
    Subsystem->UpdateCounterState(State);
    TestTrue(TEXT("HUD retains non-default values"), Subsystem->GetCounterState().HasAnyNonDefaultValues());
    TestFalse(TEXT("Singleton does not claim scaling"), Subsystem->IsSmartScalingActive());
    FSFCounterState Draft = State;
    Draft.GridCounters.Z = -2;
    TestTrue(TEXT("A reversed draft can qualify before Apply"), Draft.HasExpandedGrid());
    TestFalse(TEXT("Checking the draft leaves the applied grid alone"), Subsystem->IsSmartScalingActive());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFCounterResetMirrorTest,
    "SmartFoundations.Controls.CounterResetMirror",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSFCounterResetMirrorTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated world"), World)) return false;
    USFSubsystem* Subsystem = NewObject<USFSubsystem>(World);
    FSFCounterState Expanded;
    Expanded.GridCounters = FIntVector(6, 5, 1);
    Subsystem->UpdateCounterState(Expanded);
    TestEqual(TEXT("Legacy reader sees expanded grid"), Subsystem->GetGridCounters(), Expanded.GridCounters);
    Subsystem->ResetCounters();
    TestEqual(TEXT("Authoritative state resets"), Subsystem->GetCounterState().GridCounters, FIntVector(1, 1, 1));
    TestEqual(TEXT("Camera and other legacy readers reset too"), Subsystem->GetGridCounters(), FIntVector(1, 1, 1));

    // The startup/fallback branch must have the same reset contract.
    FObjectPropertyBase* Service = FindFProperty<FObjectPropertyBase>(USFSubsystem::StaticClass(), TEXT("GridStateService"));
    if (!TestNotNull(TEXT("Grid service property"), Service)) { World->DestroyWorld(false); return false; }
    Service->SetObjectPropertyValue_InContainer(Subsystem, nullptr);
    Subsystem->UpdateCounterState(Expanded);
    Subsystem->ResetCounters();
    TestEqual(TEXT("Fallback authoritative state resets"), Subsystem->GetCounterState().GridCounters, FIntVector(1, 1, 1));
    TestEqual(TEXT("Fallback legacy reader resets"), Subsystem->GetGridCounters(), FIntVector(1, 1, 1));
    World->DestroyWorld(false);
    return true;
}
#endif
