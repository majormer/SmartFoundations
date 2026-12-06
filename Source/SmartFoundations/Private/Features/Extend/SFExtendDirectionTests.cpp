// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Buildables/FGBuildableFactory.h"
#include "Components/BoxComponent.h"
#include "Data/SFBuildableSizeRegistry.h"
#include "Engine/World.h"
#include "Features/Extend/SFExtendControlFrame.h"
#include "Features/Extend/SFExtendService.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Subsystem/SFSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFExtendDirectionTest, "SmartFoundations.Extend.Direction.OccupiedCell",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFExtendDirectionTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    USFSubsystem* Smart = NewObject<USFSubsystem>(World);
    auto* Extend = NewObject<USFExtendService>(Smart);
    Extend->Initialize(Smart);
    auto* Detection = Extend->GetDetectionService();
    auto* Factory = LoadClass<AFGBuildableFactory>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/AssemblerMk1/Build_AssemblerMk1.Build_AssemblerMk1_C"));
    if (!TestNotNull(TEXT("Assembler"), Factory)) return false;
    const FVector Size = USFBuildableSizeRegistry::GetProfile(Factory).DefaultSize;
    TestTrue(TEXT("The test uses a rectangular building"), Size.X != Size.Y);
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto SpawnFactory = [&]()
    {
        auto* Building = World->SpawnActor<AFGBuildableFactory>(Factory, FTransform::Identity, Spawn);
        if (!Building) return Building;
        TArray<UPrimitiveComponent*> Components;
        Building->GetComponents<UPrimitiveComponent>(Components);
        for (UPrimitiveComponent* Component : Components)
            Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        auto* Box = NewObject<UBoxComponent>(Building);
        Box->SetBoxExtent(FVector(10));
        Box->SetMobility(EComponentMobility::Movable);
        Box->SetCollisionObjectType(ECC_WorldStatic);
        Box->SetCollisionResponseToAllChannels(ECR_Block);
        Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Building->AddInstanceComponent(Box);
        Building->SetRootComponent(Box);
        Box->RegisterComponent();
        return Building;
    };
    auto* Source = SpawnFactory();
    auto* Obstacle = SpawnFactory();
    if (!TestNotNull(TEXT("Source"), Source) || !TestNotNull(TEXT("Neighbor"), Obstacle)) return false;
    Extend->SetServerCommitSourceBuilding(Source);
    for (FVector Origin : {FVector(0, 0, 3000), FVector(137, -83, 3027)})
    for (double Yaw : {0., 90., 180., 270., 37.})
    for (auto Side : {ESFExtendDirection::Right, ESFExtendDirection::Left})
    {
        const FRotator Rotation(0, Yaw, 0);
        Source->SetActorLocationAndRotation(Origin, Rotation);
        Detection->SetExtendDirection(Side);
        FSFCounterState State;
        State.GridCounters.X = Side == ESFExtendDirection::Right ? 1 : -1;
        const FVector Cell = CalculateExtendCellPlacement(Rotation, Size, Size.Y, State, 1, 0).WorldOffset;
        const FString Label = FString::Printf(TEXT("%s yaw %.0f origin %s"),
            Side == ESFExtendDirection::Right ? TEXT("right") : TEXT("left"), Yaw, *Origin.ToCompactString());
        TestTrue(Label + TEXT(" main offset matches placement"), Extend->GetDirectionOffset(Size, Rotation).Equals(Cell, 0.01));
        TestTrue(Label + TEXT(" detector offset matches placement"), Detection->GetDirectionOffset(Size, Rotation).Equals(Cell, 0.01));
        Obstacle->SetActorLocation(Origin + Cell);
        TestFalse(Label + TEXT(" main refuses occupied cell"), Extend->IsDirectionValid(Side));
        TestFalse(Label + TEXT(" detector refuses occupied cell"), Detection->IsDirectionValid(Side, Source));
        Obstacle->SetActorLocation(Origin + Cell + FVector(0, 0, 800));
        TestTrue(Label + TEXT(" main allows a neighbor one floor up"), Extend->IsDirectionValid(Side));
        TestTrue(Label + TEXT(" detector allows a neighbor one floor up"), Detection->IsDirectionValid(Side, Source));
    }
    return true;
}
#endif
