// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Buildables/FGBuildable.h"
#include "Components/ComboBoxString.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Features/AutoConnect/SFAutoConnectService.h"
#include "Features/PipeAutoConnect/SFPipeAutoConnectManager.h"
#include "Features/Scaling/SFGridCoordComponent.h"
#include "Features/Walk/SFWalkConveyance.h"
#include "Features/Walk/SFWalkService.h"
#include "GameFramework/Pawn.h"
#include "Hologram/FGPassthroughHologram.h"
#include "InputActionValue.h"
#include "Holograms/Logistics/SFPipelineHologram.h"
#include "Holograms/Logistics/SFPipelineJunctionChildHologram.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Subsystem/SFHologramHelperService.h"
#include "Subsystem/SFSubsystem.h"
#include "UI/SmartSettingsFormWidget.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFSupportPipeTierTest, "SmartFoundations.AutoConnect.SupportPipeTier",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFSupportPipeTierTest::RunTest(const FString&)
{
    auto* SupportClass = LoadClass<AFGBuildable>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/PipelineSupport/Build_PipeSupportStackable.Build_PipeSupportStackable_C"));
    auto* JunctionClass = LoadClass<AFGBuildable>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/PipeJunction/Build_PipelineJunction_Cross.Build_PipelineJunction_Cross_C"));
    auto* PanelClass = LoadClass<USmartSettingsFormWidget>(nullptr,
        TEXT("/SmartFoundations/SmartFoundations/UI/Smart_SettingsForm_Widget.Smart_SettingsForm_Widget_C"));
    if (!TestNotNull(TEXT("Stackable support"), SupportClass) || !TestNotNull(TEXT("Junction"), JunctionClass)
        || !TestNotNull(TEXT("Authored Smart Panel"), PanelClass)) return false;

    auto* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    auto* Smart = NewObject<USFSubsystem>(World);
    auto* Service = NewObject<USFAutoConnectService>(Smart);
    Smart->AutoConnectService = Service;
    Service->Init(Smart);
    Smart->AutoConnectRuntimeSettings.bEnabled = true;
    Smart->SetAutoConnectPipeEnabled(true);
    Smart->SetAutoConnectPipeIndicator(true);

    auto* Build = FindFProperty<FObjectPropertyBase>(AFGHologram::StaticClass(), TEXT("mBuildClass"));
    auto* Parent = World->SpawnActor<AFGHologram>();
    auto* Child = World->SpawnActor<AFGHologram>();
    auto* Pawn = World->SpawnActor<APawn>();
    auto* Junction = World->SpawnActor<ASFPipelineJunctionChildHologram>();
    if (!TestNotNull(TEXT("Build class field"), Build) || !TestNotNull(TEXT("Parent support"), Parent)
        || !TestNotNull(TEXT("Next support"), Child) || !TestNotNull(TEXT("Construction pawn"), Pawn)
        || !TestNotNull(TEXT("Junction hologram"), Junction)) return false;
    Build->SetObjectPropertyValue_InContainer(Junction, JunctionClass);
    for (auto* Support : {Parent, Child})
    {
        Build->SetObjectPropertyValue_InContainer(Support, SupportClass);
        Support->SetConstructionInstigator(Pawn);
        if (!Support->GetRootComponent())
        {
            auto* Root = NewObject<USceneComponent>(Support);
            Support->SetRootComponent(Root);
            Root->RegisterComponent();
        }
    }
    FSFCounterState Counters;
    Counters.GridCounters = FIntVector(2, 1, 1);
    Smart->UpdateCounterState(Counters);
    USFGridCoordComponent::AssignCell(Child, FIntVector(1, 0, 0));
    Child->Tags.Add(TEXT("SF_GridChild"));
    Parent->AddChild(Child, Child->GetFName());
    if (!Parent->GetHologramChildren().Contains(Child))
    {
        // The distributed Editor SDK stubs AddChild. Seed its native membership before resyncing the grid.
        auto* Children = FindFProperty<FArrayProperty>(AFGHologram::StaticClass(), TEXT("mChildren"));
        auto* Inner = Children ? CastField<FObjectPropertyBase>(Children->Inner) : nullptr;
        if (!TestNotNull(TEXT("Native child array"), Inner)) return false;
        FScriptArrayHelper Array(Children, Children->ContainerPtrToValuePtr<void>(Parent));
        Inner->SetObjectPropertyValue(Array.GetRawPtr(Array.AddValue()), Child);
    }
    auto* Grid = Smart->GetHologramHelper();
    Grid->Initialize(World);
    float Height = 0;
    Grid->RegenerateChildHologramGrid(Parent, Counters.GridCounters, nullptr, nullptr, nullptr, Height, []{});
    if (!TestTrue(TEXT("Support grid includes the second cell"), Grid->GetSpawnedChildren().Contains(Child))) return false;

    auto* Panel = NewObject<USmartSettingsFormWidget>(World, PanelClass);
    Panel->Initialize();
    const auto Slate = Panel->TakeWidget();
    auto* Main = Cast<UComboBoxString>(Panel->GetWidgetFromName(TEXT("PipeTierMainComboBox")));
    auto* ToBuilding = Cast<UComboBoxString>(Panel->GetWidgetFromName(TEXT("PipeTierToBuildingComboBox")));
    auto* MainRow = Panel->GetWidgetFromName(TEXT("PipeTierMainRow"));
    auto* BuildingRow = Panel->GetWidgetFromName(TEXT("PipeTierToBuildingRow"));
    if (!TestNotNull(TEXT("Main tier dropdown"), Main) || !TestNotNull(TEXT("Building tier dropdown"), ToBuilding)
        || !TestNotNull(TEXT("Main tier row"), MainRow) || !TestNotNull(TEXT("Building tier row"), BuildingRow)) return false;

    auto MakePort = [](AFGHologram* Owner)
    {
        auto* Port = NewObject<UFGPipeConnectionComponent>(Owner);
        Owner->AddInstanceComponent(Port);
        Port->SetupAttachment(Owner->GetRootComponent());
        Port->RegisterComponent();
        return Port;
    };
    auto* FromPort = MakePort(Parent);
    auto* ToPort = MakePort(Child);
    FSFPipeAutoConnectManager Pipes;
    Pipes.Initialize(Smart, Service);
    auto* Walk = NewObject<USFWalkPipeConveyance>(Smart);
    Walk->SetSubsystem(Smart);
    auto Pick = [](UComboBoxString* Combo, int32 Tier)
    {
        Combo->SetSelectedIndex(Tier);
        Combo->OnSelectionChanged.Broadcast(Combo->GetOptionAtIndex(Tier), ESelectInfo::OnMouseClick);
    };
    auto CheckChild = [&](const FString& Label, int32 ExpectedTier)
    {
        ASFPipelineHologram* Span = nullptr;
        int32 Count = 0;
        for (TActorIterator<ASFPipelineHologram> It(World); It; ++It)
        {
            if (!It->IsActorBeingDestroyed() && It->ActorHasTag(TEXT("SF_StackableChild"))) { Span = *It; ++Count; }
        }
        if (!TestEqual(Label + TEXT("one support pipe child"), Count, 1)) return;
        UClass* ExpectedClass = Smart->GetPipeClassForTier(ExpectedTier, true, nullptr);
        AddInfo(Label + FString::Printf(TEXT("child %s; expected %s"), *GetNameSafe(Span->GetBuildClass()), *GetNameSafe(ExpectedClass)));
        TestEqual(Label + TEXT("created support pipe build class"), Span->GetBuildClass().Get(), ExpectedClass);
    };
    auto Check = [&](int32 MainTier, int32 BuildingTier, bool bFallback, int32 Yaw)
    {
        const FString Label = FString::Printf(TEXT("Main %d, building %d, fallback %d, yaw %d: "), MainTier, BuildingTier, bFallback, Yaw);
        Smart->HighestPipeTierForTest = 2;
        Smart->ActiveHologram = Junction;
        Panel->PopulateFromCounterState(Smart);
        TestEqual(Label + TEXT("junction exposes Main"), MainRow->GetVisibility(), ESlateVisibility::Visible);
        TestEqual(Label + TEXT("junction exposes To Building"), BuildingRow->GetVisibility(), ESlateVisibility::Visible);
        if (!TestEqual(Label + TEXT("junction offers Auto, Mk1, Mk2"), Main->GetOptionCount(), 3)) return;
        Pick(Main, MainTier);
        if (bFallback) Smart->HighestPipeTierForTest.Reset();
        Smart->ActiveHologram = Parent;
        Panel->PopulateFromCounterState(Smart);
        TestEqual(Label + TEXT("support hides Main"), MainRow->GetVisibility(), ESlateVisibility::Collapsed);
        TestEqual(Label + TEXT("support exposes To Building"), BuildingRow->GetVisibility(), ESlateVisibility::Visible);
        if (!TestTrue(Label + TEXT("visible tier can be selected"), ToBuilding->GetOptionCount() > BuildingTier)) return;
        Pick(ToBuilding, BuildingTier);
        Panel->PopulateFromCounterState(Smart);
        TestEqual(Label + TEXT("visible selection"), ToBuilding->GetSelectedIndex(), BuildingTier);
        TestEqual(Label + TEXT("junction preference survives"), Smart->GetAutoConnectRuntimeSettings().PipeTierMain, MainTier);
        TestEqual(Label + TEXT("support preference applied"), Smart->GetAutoConnectRuntimeSettings().PipeTierToBuilding, BuildingTier);
        const FTransform Frame(FRotator(0, Yaw, 0), FVector(83, -127, 55));
        Parent->SetActorTransform(Frame);
        Child->SetActorLocationAndRotation(Frame.TransformPosition(FVector(800, 0, 0)), Frame.Rotator());
        Service->ProcessStackablePipelineSupports(Parent);
        const int32 ExpectedSupport = BuildingTier ? BuildingTier : (bFallback ? 1 : 2);
        CheckChild(Label, ExpectedSupport);
        const int32 ExpectedMain = MainTier ? MainTier : (bFallback ? 1 : 2);
        for (bool bManifold : {false, true})
        {
            auto* JunctionChild = Pipes.SpawnPipeChild(Junction, FromPort, ToPort, bManifold);
            if (!TestNotNull(Label + TEXT("junction creates its own pipe"), JunctionChild)) return;
            TestEqual(Label + (bManifold ? TEXT("junction manifold uses Main") : TEXT("junction branch uses To Building")),
                JunctionChild->GetBuildClass().Get(), Smart->GetPipeClassForTier(bManifold ? ExpectedMain : ExpectedSupport, true, nullptr));
            JunctionChild->Destroy();
        }
        AFGHologram* Walked = Walk->LinkOrUpdate(nullptr, Parent, Child, Parent);
        if (TestNotNull(Label + TEXT("Walking creates its own span"), Walked))
        {
            TestEqual(Label + TEXT("Walking uses Main"), Walked->GetBuildClass().Get(), Smart->GetPipeClassForTier(ExpectedMain, true, nullptr));
            Walked->Destroy();
        }
    };
    Check(2, 1, false, 0);
    Check(1, 2, false, 90);
    Check(2, 0, true, 180);
    Check(0, 1, false, 270);
    Check(1, 0, false, 37);
    // Operate the same U, Num0, value-key and wheel handlers as the in-world HUD.
    using ESetting = USFSubsystem::EAutoConnectSetting;
    auto* RegularClass = LoadClass<AFGBuildable>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/PipelineSupport/Build_PipelineSupport.Build_PipelineSupport_C"));
    auto* WallClass = LoadClass<AFGBuildable>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/PipelineSupportWall/Build_PipelineSupportWall.Build_PipelineSupportWall_C"));
    auto* PipePanel = Panel->GetWidgetFromName(TEXT("PipeAutoConnectContainer"));
    if (!TestNotNull(TEXT("Regular support"), RegularClass) || !TestNotNull(TEXT("Wall support"), WallClass)
        || !TestNotNull(TEXT("Pipe Panel"), PipePanel)) return false;
    Smart->HighestPipeTierForTest = 2;
    for (auto* Type : {SupportClass, WallClass, RegularClass})
    {
        const FString Label = Type->GetName() + TEXT(": ");
        Build->SetObjectPropertyValue_InContainer(Parent, Type);
        Build->SetObjectPropertyValue_InContainer(Child, Type);
        const FIntVector Cell = Type == WallClass ? FIntVector(0, 1, 0) : FIntVector(1, 0, 0);
        Counters.GridCounters = FIntVector(1, 1, 1) + Cell;
        Smart->UpdateCounterState(Counters);
        USFGridCoordComponent::AssignCell(Child, Cell);
        Grid->RegenerateChildHologramGrid(Parent, Counters.GridCounters, nullptr, nullptr, nullptr, Height, []{});
        Child->SetActorLocation(Parent->GetActorTransform().TransformPosition(FVector(Cell) * 800));
        Smart->ActiveHologram = Parent;
        Smart->SetAutoConnectPipeTierMain(1);
        Smart->SetAutoConnectPipeTierToBuilding(1);
        Smart->CurrentAutoConnectSetting = ESetting::Enabled;
        Smart->OnRecipeModeChanged(FInputActionValue(true));
        Smart->OnCycleAxis();
        TestTrue(Label + TEXT("shortcut selects To Building"), Smart->CurrentAutoConnectSetting == ESetting::PipeTierToBuilding);
        TestEqual(Label + TEXT("HUD shows the selected building tier"), Smart->GetAutoConnectSettingDisplayString(),
            Smart->GetAutoConnectSettingDisplayString(ESetting::PipeTierToBuilding));
        auto VerifyInput = [&](const FString& Input, int32 ExpectedTier)
        {
            Panel->PopulateFromCounterState(Smart);
            TestEqual(Input + TEXT("support controls visible"), PipePanel->GetVisibility(), ESlateVisibility::Visible);
            TestEqual(Input + TEXT("Main still Mk1"), Smart->GetAutoConnectRuntimeSettings().PipeTierMain, 1);
            TestEqual(Input + TEXT("Panel reflects shortcut"), ToBuilding->GetSelectedIndex(), ExpectedTier);
            CheckChild(Input, ExpectedTier);
        };
        Smart->OnValueIncreased(FInputActionValue(1.f));
        VerifyInput(Label + TEXT("value key: "), 2);
        Smart->OnMouseWheelChanged(FInputActionValue(-1.f));
        VerifyInput(Label + TEXT("wheel: "), 1);
        Smart->CurrentAutoConnectSetting = ESetting::PipeTierMain; // Retained from a junction.
        Smart->OnRecipeModeChanged(FInputActionValue(true));
        TestTrue(Label + TEXT("reopening shortcuts selects a visible tier"), Smart->CurrentAutoConnectSetting == ESetting::PipeTierToBuilding);
        Smart->OnRecipeModeChanged(FInputActionValue(false));
    }
    auto* HoleClass = LoadClass<AFGBuildable>(nullptr, TEXT("/Game/FactoryGame/Buildable/Factory/FoundationPassthrough/Build_FoundationPassthrough_Pipe.Build_FoundationPassthrough_Pipe_C"));
    auto* Hole = World->SpawnActor<AFGPassthroughHologram>();
    if (!TestNotNull(TEXT("Pipe floor hole"), HoleClass) || !TestNotNull(TEXT("Floor-hole hologram"), Hole)) return false;
    Build->SetObjectPropertyValue_InContainer(Hole, HoleClass);
    if (!TestTrue(TEXT("Floor hole uses its own placement path"), Service->IsPassthroughPipeHologram(Hole) && !Service->IsPipeSupportHologram(Hole))) return false;
    Smart->ActiveHologram = Hole;
    Smart->CurrentAutoConnectSetting = ESetting::Enabled;
    Smart->OnRecipeModeChanged(FInputActionValue(true));
    Smart->OnCycleAxis();
    TestTrue(TEXT("Floor-hole shortcut uses To Building"), Smart->CurrentAutoConnectSetting == ESetting::PipeTierToBuilding);
    Panel->PopulateFromCounterState(Smart);
    TestEqual(TEXT("Floor-hole Panel shows its To Building row"), BuildingRow->GetVisibility(), ESlateVisibility::Visible);
    TestEqual(TEXT("Floor-hole Panel hides Main"), MainRow->GetVisibility(), ESlateVisibility::Collapsed);
    Smart->OnRecipeModeChanged(FInputActionValue(false));

    // Walking lays a main pipe even when the selected building is a support.
    Smart->ActiveHologram = Parent;
    auto* WalkService = NewObject<USFWalkService>(Smart);
    WalkService->Initialize(Smart);
    Smart->WalkService = WalkService;
    WalkService->bActive = true;
    WalkService->ConveyanceType = ESFWalkConveyanceType::Pipe;
    Smart->CurrentAutoConnectSetting = ESetting::Enabled;
    Smart->OnRecipeModeChanged(FInputActionValue(true));
    TestTrue(TEXT("Walking seeds its Main shortcut"), Smart->CurrentAutoConnectSetting == ESetting::PipeTierMain);
    Smart->OnCycleAxis();
    TestTrue(TEXT("Walking advances beyond its Main tier"), Smart->CurrentAutoConnectSetting == ESetting::PipeRoutingMode);
    Smart->OnCycleAxis();
    TestTrue(TEXT("Walking returns to its Main tier"), Smart->CurrentAutoConnectSetting == ESetting::PipeTierMain);
    Smart->OnValueIncreased(FInputActionValue(1.f));
    TestEqual(TEXT("Walking shortcut changes Main"), Smart->GetAutoConnectRuntimeSettings().PipeTierMain, 2);
    TestEqual(TEXT("Walking shortcut preserves the support tier"), Smart->GetAutoConnectRuntimeSettings().PipeTierToBuilding, 1);
    Smart->CurrentAutoConnectSetting = ESetting::PipeTierToBuilding; // Retained from Scaling.
    Smart->OnRecipeModeChanged(FInputActionValue(true));
    TestTrue(TEXT("Walking reopens on its own Main control"), Smart->CurrentAutoConnectSetting == ESetting::PipeTierMain);
    return true;
}
#endif
