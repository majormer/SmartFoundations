// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "Features/PipeAutoConnect/SFPipeAutoConnectManager.h"
#include "Features/PipeAutoConnect/SFPipeManifoldRows.h"
#include "Features/Scaling/SFGridCoordComponent.h"
#include "Features/AutoConnect/SFAutoConnectService.h"
#include "Holograms/Logistics/SFPipelineJunctionChildHologram.h"
#include "Holograms/Logistics/SFPipelineHologram.h"
#include "Subsystem/SFSubsystem.h"
#include "Components/SceneComponent.h"
#include "FGPipeConnectionComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "UObject/UnrealType.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFPipeManifoldRowsTest, "SmartFoundations.PipeAutoConnect.ManifoldRows",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFPipeManifoldRowsTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Scratch world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    UClass* Tee = LoadClass<AActor>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/PipeJunction/Build_PipelineJunction_T.Build_PipelineJunction_T_C"));
    if (!TestNotNull(TEXT("Vanilla tee"), Tee)) return false;
    auto* BuildClass = FindFProperty<FClassProperty>(AFGHologram::StaticClass(), TEXT("mBuildClass"));
    if (!TestNotNull(TEXT("Hologram build class"), BuildClass)) return false;
    FSFPipeAutoConnectManager Manager;
    auto MakeTee = [&](const FVector& Position, const FRotator& Rotation)
    {
        auto* Junction = World->SpawnActor<ASFPipelineJunctionChildHologram>();
        if (!Junction->GetRootComponent())
        {
            auto* Root = NewObject<USceneComponent>(Junction);
            Junction->SetRootComponent(Root);
            Root->RegisterComponent();
        }
        Junction->SetActorLocationAndRotation(Position, Rotation);
        BuildClass->SetObjectPropertyValue_InContainer(Junction, Tee);
        const FName Names[] = {TEXT("Connection0"), TEXT("Connection1"), TEXT("Connection2")};
        const float LocalYaw[] = {180.f, 0.f, -90.f};
        for (int32 Index = 0; Index < 3; ++Index)
        {
            auto* Port = NewObject<UFGPipeConnectionComponent>(Junction, Names[Index]);
            Junction->AddInstanceComponent(Port);
            Port->SetupAttachment(Junction->GetRootComponent());
            Port->SetRelativeRotation(FRotator(0, LocalYaw[Index], 0));
            Port->RegisterComponent();
        }
        Manager.ParentConnectorNames.Add(Junction, TEXT("Connection2"));
        return Junction;
    };
    for (const double Yaw : {0., 90., 180., 270., 37.})
    {
        const FRotator Rotation(0, Yaw, 0);
        const FVector Origin(937, -1571, 283);
        auto* Source = MakeTee(Origin, Rotation);
        auto Check = [&](const FVector& Offset, bool Expected, const TCHAR* Label)
        {
            auto* Target = MakeTee(Origin + Rotation.RotateVector(Offset), Rotation);
            UFGPipeConnectionComponent* From = nullptr;
            UFGPipeConnectionComponent* To = nullptr;
            Manager.FindBestManifoldConnectorPair(Source, Target, From, To);
            const FString Case = FString::Printf(TEXT("%s at %.0f degrees"), Label, Yaw);
            TestEqual(Case, From != nullptr && To != nullptr, Expected);
            if (Expected && From && To)
            {
                TestEqual(Case + TEXT(" source mouth"), From->GetFName(), FName(TEXT("Connection1")));
                TestEqual(Case + TEXT(" target mouth"), To->GetFName(), FName(TEXT("Connection0")));
            }
        };
        Check(FVector(800, 0, 0), true, TEXT("Straight manifold"));
        Check(FVector(800, 0, 100), true, TEXT("Gently stepped manifold"));
        TArray<AFGHologram*> Grid;
        for (int32 Column = 3; Column >= 0; --Column)
        {
            for (int32 Level = 0; Level < 2; ++Level)
            {
                for (int32 Row = 0; Row < 5; ++Row)
                {
                    const FIntVector Cell(Column, Row, Level);
                    auto* TeeActor = Cell == FIntVector::ZeroValue ? Source :
                        MakeTee(Origin + Rotation.RotateVector(FVector(Column*800, Row*800, Level*1200)), Rotation);
                    if (TeeActor != Source) USFGridCoordComponent::AssignCell(TeeActor, Cell);
                    Grid.Add(TeeActor);
                }
            }
        }
        TArray<SFPipeManifold::FRow> Rows;
        SFPipeManifold::AppendRows(TEXT("Input0"), Grid, Source, Manager.ParentConnectorNames, Rows);
        TestEqual(TEXT("Five rows on each of two floors"), Rows.Num(), 10);
        TSet<UFGPipeConnectionComponent*> Claimed;
        int32 Links = 0;
        for (const auto& Row : Rows)
        {
            TestEqual(TEXT("Four tees in each row"), Row.Junctions.Num(), 4);
            for (int32 Index = 1; Index < Row.Junctions.Num(); ++Index)
            {
                auto* Previous = Row.Junctions[Index-1];
                auto* Next = Row.Junctions[Index];
                const FVector Step = Rotation.UnrotateVector(Next->GetActorLocation()-Previous->GetActorLocation());
                TestTrue(TEXT("Connection goes to the next tee on the same floor and in the same row"), Step.Equals(FVector(800,0,0), .01));
                UFGPipeConnectionComponent *From = nullptr, *To = nullptr;
                Manager.FindBestManifoldConnectorPair(Previous, Next, From, To, Claimed);
                if (!TestNotNull(TEXT("Free source mouth"), From) || !TestNotNull(TEXT("Free target mouth"), To)) continue;
                Claimed.Add(From); Claimed.Add(To); ++Links;
                Manager.FindBestManifoldConnectorPair(Previous, Next, From, To, Claimed);
                TestTrue(TEXT("Used mouths cannot serve a second pipe"), !From && !To);
            }
        }
        TestEqual(TEXT("Three distinct pipes per row"), Links, 30);
        TestEqual(TEXT("Sixty distinct mouths used"), Claimed.Num(), 60);
        auto CheckTaggedRows = [&](bool bVertical)
        {
            const FRotator PortOrientation = bVertical ? FRotator(90, Yaw, 0) : Rotation;
            TArray<AFGHologram*> Members;
            for (int32 Along = 0; Along < 4; ++Along)
                for (int32 Across = 0; Across < 2; ++Across)
                {
                    const FVector Local = bVertical ? FVector(800*Across, 0, 800*Along) :
                        FVector(800*Along, 800*Across + 100*(Along%2), 0);
                    const FIntVector Cell = bVertical ? FIntVector(Across,0,Along) : FIntVector(Along,Across,0);
                    auto* Member = MakeTee(Origin + Rotation.RotateVector(Local), PortOrientation);
                    USFGridCoordComponent::AssignCell(Member, Cell);
                    Members.Add(Member);
                }
            TArray<SFPipeManifold::FRow> Tagged;
            SFPipeManifold::AppendRows(TEXT("Input0"), Members, Members[0], Manager.ParentConnectorNames, Tagged);
            TestEqual(TEXT("Staggered or vertical grid retains both logical rows"), Tagged.Num(), 2);
            for (const auto& Row : Tagged)
            {
                TestEqual(TEXT("Each tagged row keeps four tees"), Row.Junctions.Num(), 4);
                for (int32 Index = 1; Index < Row.Junctions.Num(); ++Index)
                {
                    FIntVector A, B;
                    USFGridCoordComponent::TryGetCell(Row.Junctions[Index-1], A);
                    USFGridCoordComponent::TryGetCell(Row.Junctions[Index], B);
                    TestTrue(TEXT("Adjacent cells remain in their logical row"),
                        B-A == (bVertical ? FIntVector(0,0,1) : FIntVector(1,0,0)));
                    UFGPipeConnectionComponent *From = nullptr, *To = nullptr;
                    Manager.FindBestManifoldConnectorPair(Row.Junctions[Index-1], Row.Junctions[Index], From, To);
                    TestTrue(TEXT("Assigned staggered or vertical mouths can connect"), From && To);
                }
            }
        };
        CheckTaggedRows(false);
        CheckTaggedRows(true);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFPipeEmptySearchCleanupTest, "SmartFoundations.PipeAutoConnect.EmptySearchCleanup",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFPipeEmptySearchCleanupTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated empty world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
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
    auto CheckRow = [&](double Yaw, FVector Origin)
    {
        PushContext(FString::Printf(TEXT("Junction row yaw %.0f at %s"), Yaw, *Origin.ToCompactString()));
        ON_SCOPE_EXIT { PopContext(); };
        const FRotator Facing(0, Yaw, 0);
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
        if (!TestNotNull(TEXT("Native child list"), Property)) return;
        FScriptArrayHelper Children(Property, Property->ContainerPtrToValuePtr<void>(Parent));
        auto* Entry = CastFieldChecked<FObjectPropertyBase>(Property->Inner);
        Entry->SetObjectPropertyValue(Children.GetRawPtr(Children.AddValue()), Middle);
        Entry->SetObjectPropertyValue(Children.GetRawPtr(Children.AddValue()), Last);
        FSFPipeAutoConnectManager Manager;
        Manager.Initialize(NewObject<USFSubsystem>(World), NewObject<USFAutoConnectService>(World));
        auto FindCell = [&](const AFGHologram* Junction)
        {
            return Manager.LastEvaluatedJunctions.FindByPredicate([&](const auto& Entry) { return Entry.Junction.Get() == Junction; });
        };
        Manager.ProcessAllJunctions(Parent);
        TestEqual(TEXT("All three unconnected junctions were evaluated"), Manager.LastEvaluatedJunctions.Num(), 3);
        TestTrue(TEXT("Empty world has no building pipes"), Manager.GetBuildingPipeChildren().IsEmpty());

        // Supply a previously routed child on the middle cell. With no current factory in
        // range, turning this cell must retire that child from the native construction list.
        auto* StalePipe = World->SpawnActor<ASFPipelineHologram>();
        FScriptArrayHelper MiddleChildren(Property, Property->ContainerPtrToValuePtr<void>(Middle));
        Entry->SetObjectPropertyValue(MiddleChildren.GetRawPtr(MiddleChildren.AddValue()), StalePipe);
        Manager.BuildingPipeChildren.Add(Middle, StalePipe);
        Manager.ProcessAllJunctions(Parent);
        TestTrue(TEXT("A steady frame preserves its current pipe child"),
            !StalePipe->IsActorBeingDestroyed() && MiddleChildren.Num() == 1);
        Middle->SetActorRotation(FRotator(0, Yaw + 90, 0));
        Manager.ProcessAllJunctions(Parent);
        const auto* SeenMiddle = FindCell(Middle);
        TestTrue(TEXT("Turning only the middle junction updates its routing transform"),
            SeenMiddle && SeenMiddle->Pose.GetRotation().Equals(Middle->GetActorQuat()));
        TestTrue(TEXT("Turning out of range retires the old interior pipe preview"), StalePipe->IsActorBeingDestroyed());
        TestEqual(TEXT("The stale pipe leaves the middle cell's construction children"), MiddleChildren.Num(), 0);

        auto* Replacement = SpawnJunction(1);
        Replacement->SetActorTransform(Middle->GetActorTransform());
        Entry->SetObjectPropertyValue(Children.GetRawPtr(0), Replacement);
        Manager.ProcessAllJunctions(Parent);
        TestNotNull(TEXT("A replacement with the identical interior pose is evaluated"), FindCell(Replacement));
        TestNull(TEXT("Replacing an unconnected cell retires its transform"), FindCell(Middle));

        Children.RemoveValues(0);
        Manager.ProcessAllJunctions(Parent);
        TestTrue(TEXT("The parent and remaining junction retain their entries"),
            FindCell(Parent) && FindCell(Last));
        TestEqual(TEXT("Shrinking an unconnected grid retains only current junctions"), Manager.LastEvaluatedJunctions.Num(), 2);
    };
    for (double Yaw : { 0.0, 90.0, 180.0, 270.0 }) CheckRow(Yaw, FVector(800, -1600, 400));
    CheckRow(37.0, FVector(937, -1571, 283));
    return true;
}
#endif
