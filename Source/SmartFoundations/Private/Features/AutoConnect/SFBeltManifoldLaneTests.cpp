// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Buildables/FGBuildable.h"
#include "Engine/World.h"
#include "Features/AutoConnect/Preview/BeltPreviewHelper.h"
#include "Features/AutoConnect/SFAutoConnectOrchestrator.h"
#include "Features/AutoConnect/SFAutoConnectService.h"
#include "Holograms/Core/SFFactoryHologram.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Subsystem/SFSubsystem.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFBeltManifoldLaneTest, "SmartFoundations.AutoConnect.BeltManifoldLanes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFBeltManifoldLaneTest::RunTest(const FString&)
{
    auto* Splitter = LoadClass<AFGBuildable>(nullptr, TEXT("/Game/FactoryGame/Buildable/Factory/CA_Splitter/Build_ConveyorAttachmentSplitter.Build_ConveyorAttachmentSplitter_C"));
    auto* Merger = LoadClass<AFGBuildable>(nullptr, TEXT("/Game/FactoryGame/Buildable/Factory/CA_Merger/Build_ConveyorAttachmentMerger.Build_ConveyorAttachmentMerger_C"));
    auto* Build = FindFProperty<FClassProperty>(AFGHologram::StaticClass(), TEXT("mBuildClass"));
    auto* Children = FindFProperty<FArrayProperty>(AFGHologram::StaticClass(), TEXT("mChildren"));
    auto* ChildType = Children ? CastField<FObjectPropertyBase>(Children->Inner) : nullptr;
    if (!TestNotNull(TEXT("Vanilla splitter"), Splitter) || !TestNotNull(TEXT("Vanilla merger"), Merger)
        || !TestNotNull(TEXT("Hologram build class"), Build) || !TestNotNull(TEXT("Native child membership"), ChildType)) return false;

    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Disposable world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Smart = NewObject<USFSubsystem>(World);
    Smart->AutoConnectRuntimeSettings.BeltTierMain = 1;

    auto Spawn = [&](const FTransform& Pose)
    {
        auto* Holo = World->SpawnActor<ASFFactoryHologram>();
        if (!Holo->GetRootComponent())
        {
            auto* Root = NewObject<USceneComponent>(Holo);
            Holo->AddInstanceComponent(Root);
            Holo->SetRootComponent(Root);
            Root->RegisterComponent();
        }
        Holo->SetActorTransform(Pose);
        return Holo;
    };
    auto Port = [](AFGHologram* Holo, EFactoryConnectionDirection Direction, double Yaw)
    {
        auto* Connector = NewObject<UFGFactoryConnectionComponent>(Holo);
        Holo->AddInstanceComponent(Connector);
        Connector->SetupAttachment(Holo->GetRootComponent());
        Connector->SetDirection(Direction);
        const FRotator Facing(0, Yaw, 0);
        Connector->SetRelativeLocationAndRotation(Facing.Vector() * 60, Facing);
        Connector->RegisterComponent();
        return Connector;
    };

    struct FMember
    {
        AFGHologram* Holo;
        UFGFactoryConnectionComponent* Output;
        UFGFactoryConnectionComponent* Input;
    };
    enum class ERow { Forward, Reverse, MissingInput, BeyondLookahead, TwoLevels };
    const TArray<FTransform> Frames = {
        FTransform::Identity,
        FTransform(FRotator::ZeroRotator, FVector(73, -127, 49)),
        FTransform(FRotator(0, 90, 0), FVector(73, -127, 49)),
        FTransform(FRotator(0, 180, 0), FVector(73, -127, 49)),
        FTransform(FRotator(0, 270, 0), FVector(73, -127, 49)),
        FTransform(FRotator(0, 37, 0), FVector(73, -127, 49))
    };
    for (const FTransform& Frame : Frames)
    for (UClass* Class : {Splitter, Merger})
    for (ERow Row : {ERow::Forward, ERow::Reverse, ERow::MissingInput, ERow::BeyondLookahead, ERow::TwoLevels})
    {
        auto* Service = NewObject<USFAutoConnectService>(Smart);
        Service->Init(Smart);
        AFGHologram* Parent = Spawn(Frame);
        auto* Orchestrator = NewObject<USFAutoConnectOrchestrator>(Service);
        Orchestrator->Initialize(Parent, Service);
        TArray<FMember> Members;
        const int32 Count = Row == ERow::BeyondLookahead ? 5 : 4;
        for (int32 Cell = 0; Cell < Count; ++Cell)
        {
            const FTransform Local(FRotator(0, Row == ERow::Reverse ? 180 : 0, 0),
                FVector(800 * Cell, 0, Row == ERow::TwoLevels && Cell % 2 ? 250 : 0));
            auto* Holo = Spawn(Local * Frame);
            Build->SetObjectPropertyValue_InContainer(Holo, Class);
            const bool bEmpty = Row == ERow::BeyondLookahead && Cell > 0 && Cell < Count - 1;
            const bool bInput = !bEmpty && (Row != ERow::MissingInput || Cell != 1);
            auto* Output = bEmpty ? nullptr : Port(Holo, EFactoryConnectionDirection::FCD_OUTPUT, 0);
            auto* Input = bInput ? Port(Holo, EFactoryConnectionDirection::FCD_INPUT, 180) : nullptr;
            // Include side ports. Only the middle splitter output or the back merger input belongs to the lane.
            if ((Class == Splitter && Output) || (Class == Merger && Input))
                Port(Holo, Class == Splitter ? EFactoryConnectionDirection::FCD_OUTPUT : EFactoryConnectionDirection::FCD_INPUT, 90);
            Members.Add({Holo, Output, Input});
        }

        // Capture the real orchestrator's handoff without a dependency on rendering or spline spawning.
        // Every possible port pair is available for reuse; none has been selected or reserved yet.
        FScriptArrayHelper NativeChildren(Children, Children->ContainerPtrToValuePtr<void>(Parent));
        for (int32 Cell = Count - 1; Cell >= 0; --Cell)
        {
            const auto& Member = Members[Cell];
            ChildType->SetObjectPropertyValue(NativeChildren.GetRawPtr(NativeChildren.AddValue()), Member.Holo);
            TArray<TSharedPtr<FBeltPreviewHelper>> Available;
            for (const auto& Other : Members)
                if (Member.Holo != Other.Holo && Member.Output && Other.Input)
                {
                    auto Helper = MakeShared<FBeltPreviewHelper>(World, 1, nullptr);
                    Helper->UpdatePreview(Member.Output, Other.Input);
                    Available.Add(Helper);
                }
            Service->StoreManifoldBeltPreviews(Member.Holo, Available);
        }

        Orchestrator->EvaluateGrid(false);
        TArray<FIntPoint> Expected;
        int32 ExpectedBlocked = 0;
        switch (Row)
        {
            case ERow::Forward: Expected = {{0,1}, {1,2}, {2,3}}; break;
            case ERow::Reverse: Expected = {{1,0}, {2,1}, {3,2}}; break;
            case ERow::MissingInput: Expected = {{0,2}, {1,3}}; ExpectedBlocked = 1; break;
            case ERow::BeyondLookahead: ExpectedBlocked = 1; break;
            case ERow::TwoLevels: Expected = {{0,2}, {1,3}}; break;
        }
        const FString Label = FString::Printf(TEXT("%s pose %s at %s, row %d"), *Class->GetName(),
            *Frame.Rotator().ToString(), *Frame.GetLocation().ToString(), int32(Row));
        int32 Selected = 0;
        for (int32 Cell = 0; Cell < Count; ++Cell)
        {
            const auto* Pairs = Service->GetConnectorPairs(Members[Cell].Holo);
            if (!Pairs) continue;
            Selected += Pairs->Num();
            for (const auto& Pair : *Pairs)
                TestTrue(Label + TEXT(" selected and stored exact output/input on source"),
                    Expected.ContainsByPredicate([&](FIntPoint Edge)
                    {
                        return Edge.X == Cell && Pair.Key == Members[Cell].Output && Pair.Value == Members[Edge.Y].Input;
                    }));
        }
        TestEqual(Label + TEXT(" number of links"), Selected, Expected.Num());
        TestEqual(Label + TEXT(" blocked same-level sources"), Service->GetSkipSummary().BeltLanesBlocked, ExpectedBlocked);
    }
    return true;
}
#endif
