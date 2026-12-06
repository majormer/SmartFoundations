// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "Features/PipeAutoConnect/SFPipeAutoConnectManager.h"
#include "Features/AutoConnect/SFAutoConnectService.h"
#include "Holograms/Logistics/SFPipelineJunctionChildHologram.h"
#include "Holograms/Logistics/SFPipelineHologram.h"
#include "Subsystem/SFSubsystem.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "UObject/UnrealType.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFPipeEmptySearchCleanupTest, "SmartFoundations.PipeAutoConnect.EmptySearchCleanup",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFPipeEmptySearchCleanupTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated empty world"), World)) return false;
    ASFPipelineJunctionChildHologram* Junction = World->SpawnActor<ASFPipelineJunctionChildHologram>();
    ASFPipelineJunctionChildHologram* ControlJunction = World->SpawnActor<ASFPipelineJunctionChildHologram>();
    ASFPipelineHologram* A = World->SpawnActor<ASFPipelineHologram>();
    ASFPipelineHologram* B = World->SpawnActor<ASFPipelineHologram>();
    ASFPipelineHologram* Control = World->SpawnActor<ASFPipelineHologram>();
    // The editor SDK's AddChild is a stub. Seed its native list explicitly so cleanup
    // must remove real entries; no construction or physical connection is simulated.
    FArrayProperty* Property = FindFProperty<FArrayProperty>(AFGHologram::StaticClass(), TEXT("mChildren"));
    FScriptArrayHelper Children(Property, Property->ContainerPtrToValuePtr<void>(Junction));
    auto AddChild = [&](AFGHologram* Child)
    {
        const int32 Index = Children.AddValue();
        CastFieldChecked<FObjectPropertyBase>(Property->Inner)->SetObjectPropertyValue(Children.GetRawPtr(Index), Child);
    };
    AddChild(A); AddChild(B);
    FSFPipeAutoConnectManager Manager;
    Manager.Initialize(NewObject<USFSubsystem>(World), NewObject<USFAutoConnectService>(World));
    Manager.BuildingPipeChildren.Add(Junction, A);
    Manager.BuildingPipeChildrenB.Add(Junction, B);
    Manager.BuildingPipeChildren.Add(ControlJunction, Control);
    Manager.ProcessPipeJunctions(Junction);
    TestFalse(TEXT("Empty search clears side A's old pipe"), Manager.BuildingPipeChildren.Contains(Junction));
    TestFalse(TEXT("Empty search clears side B's old pipe"), Manager.BuildingPipeChildrenB.Contains(Junction));
    TestEqual(TEXT("Both stale pipes removed from construction children"), Junction->GetHologramChildren().Num(), 0);
    TestTrue(TEXT("Side A preview retired"), A->IsActorBeingDestroyed());
    TestTrue(TEXT("Side B preview retired"), B->IsActorBeingDestroyed());
    TestTrue(TEXT("Another junction's preview survives"), Manager.BuildingPipeChildren.FindRef(ControlJunction).Get() == Control);
    TestFalse(TEXT("Unrelated preview is not retired"), Control->IsActorBeingDestroyed());
    Manager.BuildingPipeChildren.Empty(); Manager.BuildingPipeChildrenB.Empty();
    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFPipeJunctionGridLifetimeTest, "SmartFoundations.PipeAutoConnect.JunctionGridLifetime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFPipeJunctionGridLifetimeTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated preview world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    const FVector Origin(937, -1571, 283);
    const FRotator Facing(0, 37, 0);
    auto SpawnJunction = [&](int32 Cell)
    {
        auto* Junction = World->SpawnActor<ASFPipelineJunctionChildHologram>();
        if (!Junction->GetRootComponent())
        {
            auto* Root = NewObject<USceneComponent>(Junction);
            Junction->SetRootComponent(Root);
            Root->RegisterComponent();
        }
        Junction->SetActorLocationAndRotation(Origin + Facing.Vector() * (400.0 * Cell), Facing);
        return Junction;
    };
    auto* Parent = SpawnJunction(0);
    auto* Middle = SpawnJunction(1);
    auto* Last = SpawnJunction(2);
    // Native AddChild is stubbed in the Starter Project. Supply its normal child list
    // and run the real discovery, steady-frame check, port search and cleanup each time.
    auto* Property = FindFProperty<FArrayProperty>(AFGHologram::StaticClass(), TEXT("mChildren"));
    if (!TestNotNull(TEXT("Native child list"), Property)) return false;
    FScriptArrayHelper Children(Property, Property->ContainerPtrToValuePtr<void>(Parent));
    auto* Entry = CastFieldChecked<FObjectPropertyBase>(Property->Inner);
    Entry->SetObjectPropertyValue(Children.GetRawPtr(Children.AddValue()), Middle);
    Entry->SetObjectPropertyValue(Children.GetRawPtr(Children.AddValue()), Last);
    FSFPipeAutoConnectManager Manager;
    Manager.Initialize(NewObject<USFSubsystem>(World), NewObject<USFAutoConnectService>(World));
    Manager.ProcessAllJunctions(Parent);
    TestEqual(TEXT("All three unconnected junctions were evaluated"), Manager.LastJunctionTransforms.Num(), 3);
    TestTrue(TEXT("Empty world has no building pipes"), Manager.GetBuildingPipeChildren().IsEmpty());
    Manager.ProcessAllJunctions(Parent);
    TestEqual(TEXT("Steady evaluation preserves the three cells"), Manager.LastJunctionTransforms.Num(), 3);

    // Supply a previously routed child on the middle cell. With no current factory in
    // range, turning this cell must retire that child from the native construction list.
    auto* StalePipe = World->SpawnActor<ASFPipelineHologram>();
    FScriptArrayHelper MiddleChildren(Property, Property->ContainerPtrToValuePtr<void>(Middle));
    Entry->SetObjectPropertyValue(MiddleChildren.GetRawPtr(MiddleChildren.AddValue()), StalePipe);
    Manager.BuildingPipeChildren.Add(Middle, StalePipe);
    Middle->SetActorRotation(FRotator(0, 127, 0));
    Manager.ProcessAllJunctions(Parent);
    const FTransform* SeenMiddle = Manager.LastJunctionTransforms.Find(Middle);
    TestTrue(TEXT("Turning only the middle junction updates its routing transform"),
        SeenMiddle && SeenMiddle->GetRotation().Equals(Middle->GetActorQuat()));
    TestTrue(TEXT("Turning out of range retires the old interior pipe preview"), StalePipe->IsActorBeingDestroyed());
    TestEqual(TEXT("The stale pipe leaves the middle cell's construction children"), MiddleChildren.Num(), 0);

    auto* Replacement = SpawnJunction(1);
    Entry->SetObjectPropertyValue(Children.GetRawPtr(0), Replacement);
    Manager.ProcessAllJunctions(Parent);
    TestTrue(TEXT("A replacement at the same interior position is evaluated"), Manager.LastJunctionTransforms.Contains(Replacement));
    TestFalse(TEXT("Replacing an unconnected cell retires its transform"), Manager.LastJunctionTransforms.Contains(Middle));

    Children.RemoveValues(0);
    Manager.ProcessAllJunctions(Parent);
    TestTrue(TEXT("The parent and remaining junction retain their entries"),
        Manager.LastJunctionTransforms.Contains(Parent) && Manager.LastJunctionTransforms.Contains(Last));
    TestEqual(TEXT("Shrinking an unconnected grid retains only current junctions"), Manager.LastJunctionTransforms.Num(), 2);
    return true;
}
#endif
