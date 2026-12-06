// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS

#include "Buildables/FGBuildableLightSource.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Holograms/Core/SFFactoryHologram.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Services/SFHudService.h"
#include "Subsystem/SFSubsystem.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFHudDaisyChainTest, "SmartFoundations.HUD.ScaleDaisyChainIndicator",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFHudDaisyChainTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated preview world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    USFSubsystem* Subsystem = NewObject<USFSubsystem>(World);
    ASFFactoryHologram* Hologram = World->SpawnActor<ASFFactoryHologram>();
    FClassProperty* BuildClass = FindFProperty<FClassProperty>(AFGHologram::StaticClass(), TEXT("mBuildClass"));
    UClass* Wall = LoadClass<AFGBuildableLightSource>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/Floodlight/Build_FloodlightWall.Build_FloodlightWall_C"));
    UClass* Pole = LoadClass<AFGBuildableLightSource>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/Floodlight/Build_FloodlightPole.Build_FloodlightPole_C"));
    if (!TestNotNull(TEXT("Hologram"), Hologram) || !TestNotNull(TEXT("Native build class field"), BuildClass)
        || !TestNotNull(TEXT("Wall floodlight asset"), Wall) || !TestNotNull(TEXT("Pole floodlight asset"), Pole))
    {
        return false;
    }
    if (!Hologram->GetRootComponent())
    {
        USceneComponent* Root = NewObject<USceneComponent>(Hologram);
        Hologram->SetRootComponent(Root);
        Root->RegisterComponent();
    }
    Subsystem->ActiveHologram = Hologram;
    Subsystem->CachedConfig.bPowerAutoConnectEnabled = true;
    Subsystem->CachedConfig.bScaleDaisyChainPower = true;
    Subsystem->AutoConnectRuntimeSettings.bScaleDaisyChainPower = true;

    const FText Format = NSLOCTEXT("SmartFoundations", "HUD_ScaleDaisyChain", "Power Chain: {0}");
    const FString OnLine = FText::Format(Format, FText::FromString(TEXT("ON"))).ToString();
    const FString OffLine = FText::Format(Format, FText::FromString(TEXT("OFF"))).ToString();
    const auto CheckRow = [&](UClass* Light, FIntVector Grid, bool bExpectOn, bool bExpectOff)
    {
        BuildClass->SetObjectPropertyValue_InContainer(Hologram, Light);
        FSFCounterState State = Subsystem->GetCounterState();
        State.GridCounters = Grid;
        Subsystem->GridStateService->UpdateCounterState(State);

        TArray<FString> Lines;
        Subsystem->GetHudService()->BuildCounterDisplayLines().Key.ParseIntoArrayLines(Lines);
        const FString Context = FString::Printf(TEXT("%s at %s yaw %.0f grid %s"),
            *Light->GetName(), *Hologram->GetActorLocation().ToCompactString(),
            Hologram->GetActorRotation().Yaw, *Grid.ToString());
        TestTrue(Context + TEXT(" renders a HUD"), !Lines.IsEmpty());
        TestEqual(Context + TEXT(" shows Power Chain ON"), Lines.Contains(OnLine), bExpectOn);
        TestEqual(Context + TEXT(" shows Power Chain OFF"), Lines.Contains(OffLine), bExpectOff);
    };
    struct FPose { FVector Origin; double Yaw; };
    const FVector OnGrid(800, 1600, 400);
    const FVector OffGrid = OnGrid + FVector(137, -83, 27);
    const FPose Poses[] = {{OnGrid, 0}, {OnGrid, 90}, {OnGrid, 180}, {OnGrid, 270},
        {OffGrid, 0}, {OffGrid, 37}};
    for (const FPose& Pose : Poses)
    {
        const FRotator Rotation(0, Pose.Yaw, 0);
        Hologram->SetActorLocationAndRotation(Pose.Origin, Rotation);
        TestTrue(TEXT("Hologram uses fixture location"), Hologram->GetActorLocation().Equals(Pose.Origin));
        TestTrue(TEXT("Hologram uses fixture direction"), Hologram->GetActorQuat().Equals(Rotation.Quaternion()));
        for (const int32 Count : {2, -2})
        {
            CheckRow(Wall, FIntVector(1, Count, 1), true, false);
            CheckRow(Wall, FIntVector(Count, 1, 1), false, false);
            CheckRow(Pole, FIntVector(Count, 1, 1), true, false);
            CheckRow(Pole, FIntVector(1, Count, 1), false, false);
        }
    }
    CheckRow(Wall, FIntVector(1, 1, 1), false, false);
    Subsystem->AutoConnectRuntimeSettings.bScaleDaisyChainPower = false;
    CheckRow(Wall, FIntVector(1, 1, 1), false, true);
    CheckRow(Wall, FIntVector(1, 2, 1), false, true);
    CheckRow(Pole, FIntVector(2, 1, 1), false, true);
    return true;
}
#endif
