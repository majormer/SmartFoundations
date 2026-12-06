// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Buildables/FGBuildableManufacturerVariablePower.h"
#include "Buildables/FGBuildablePipelineJunction.h"
#include "Components/BoxComponent.h"
#include "Data/SFBuildableSizeRegistry.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Features/Extend/SFExtendService.h"
#include "Holograms/Core/SFFactoryHologram.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Subsystem/SFSubsystem.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFExtendUnregisteredFootprintTest,
    "SmartFoundations.Extend.Direction.UnregisteredFootprint",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFExtendUnregisteredFootprintTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated preview world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    USFSubsystem* Smart = NewObject<USFSubsystem>(World);
    auto* Extend = NewObject<USFExtendService>(Smart);
    Extend->Initialize(Smart);
    // A concrete native Manufacturer outside the registry exercises the same fallback as an unlisted mod.
    auto* Source = World->SpawnActor<AFGBuildableManufacturerVariablePower>();
    auto* Junction = World->SpawnActor<AFGBuildablePipelineJunction>();
    auto* Preview = World->SpawnActor<ASFFactoryHologram>();
    auto* Live = FindFProperty<FBoolProperty>(Extend->GetClass(), TEXT("bHasValidTarget"));
    if (!TestNotNull(TEXT("Unprofiled Manufacturer"), Source) || !TestNotNull(TEXT("Foreign pipe junction"), Junction)
        || !TestNotNull(TEXT("Extend preview"), Preview) || !TestNotNull(TEXT("Active preview flag"), Live)
        || !TestFalse(TEXT("Manufacturer uses the unregistered fallback"), USFBuildableSizeRegistry::HasProfile(Source->GetClass())))
        return false;
    auto SetFixtureBounds = [](AFGBuildable* Building, const FVector& Extent)
    {
        TArray<UPrimitiveComponent*> Original;
        Building->GetComponents(Original);
        for (UPrimitiveComponent* Component : Original) Component->UnregisterComponent();
        auto* Box = NewObject<UBoxComponent>(Building);
        Box->SetBoxExtent(Extent);
        Box->SetMobility(EComponentMobility::Movable);
        Box->SetCollisionObjectType(ECC_WorldStatic);
        Box->SetCollisionResponseToAllChannels(ECR_Block);
        Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Building->AddInstanceComponent(Box);
        Building->SetRootComponent(Box);
        Box->RegisterComponent();
    };
    SetFixtureBounds(Source, FVector(400, 1200, 100));
    SetFixtureBounds(Junction, FVector(10));
    if (!TestNotNull(TEXT("Movable hologram root"), Preview->GetRootComponent())) return false;
    Extend->SetServerCommitSourceBuilding(Source);
    Live->SetPropertyValue_InContainer(Extend, true);
    const FVector Origin(137, -83, 3027);
    const FVector Away = Origin + FVector(0, 0, 10000);
    for (double Yaw : {0., 90., 180., 270., 37.})
    for (auto Side : {ESFExtendDirection::Right, ESFExtendDirection::Left})
    {
        const FRotator Rotation(0, Yaw, 0);
        Source->SetActorLocationAndRotation(Origin, Rotation);
        Junction->SetActorLocation(Away);
        FSFCounterState State = Smart->GetCounterState();
        State.GridCounters.X = Side == ESFExtendDirection::Right ? 1 : -1;
        Smart->UpdateCounterState(State);
        Extend->GetDetectionService()->SetExtendDirection(Side);
        Extend->RefreshExtension(Preview);
        const FVector PlacedCell = Preview->GetActorLocation();
        const FVector Axis = Rotation.Vector() * State.GridCounters.X;
        const FString Label = FString::Printf(TEXT("yaw %.0f, chain %d"), Yaw, State.GridCounters.X);
        if (!TestTrue(Label + TEXT(" live preview advances on the selected side"),
                FVector::DotProduct(PlacedCell - Origin, Axis) > 1.0)) return false;
        Junction->SetActorLocation(PlacedCell);
        TestFalse(Label + TEXT(" refuses an obstacle in its actual preview"), Extend->IsDirectionValid(Side));
        Junction->SetActorLocation(PlacedCell + Axis * 1600);
        TestTrue(Label + TEXT(" allows an obstacle beyond the preview"), Extend->IsDirectionValid(Side));
        Junction->SetActorLocation(PlacedCell + Rotation.RotateVector(FVector(0, 1000, 0)));
        TestFalse(Label + TEXT(" checks the actual 24m wide body"), Extend->IsDirectionValid(Side));
    }

    // A junction can be physically in the destination but already belong to the source's manifold.
    Source->SetActorRotation(FRotator::ZeroRotator);
    Extend->RefreshExtension(Preview);
    Junction->SetActorLocation(Preview->GetActorLocation());
    FSFExtendTopology Topology;
    Topology.bIsValid = true;
    Topology.SourceBuilding = Source;
    Topology.PipeOutputChains.AddDefaulted_GetRef().Junction = Junction;
    Extend->GetTopologyService()->InjectTopology(Topology);
    TestTrue(TEXT("The source's own junction is excluded from occupancy"), Extend->IsDirectionValid(ESFExtendDirection::Left));
    Topology.SourceBuilding = Junction;
    Extend->GetTopologyService()->InjectTopology(Topology);
    TestFalse(TEXT("A different source cannot exempt its junction from occupancy"),
        Extend->GetDetectionService()->IsDirectionValid(ESFExtendDirection::Left, Source));
    return true;
}
#endif
