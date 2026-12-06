// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Features/Upgrade/SFUpgradeExecutionService.h"
#include "Features/Upgrade/SFUpgradeTraversalService.h"
#include "Subsystem/SFSubsystem.h"
#include "Buildables/FGBuildableConveyorBelt.h"
#include "Buildables/FGBuildableConveyorLift.h"
#include "Buildables/FGBuildableWire.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "Components/SceneComponent.h"
#include "FGFactoryConnectionComponent.h"
#include "FGRecipe.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFUpgradeConveyorRecognitionTest,
    "SmartFoundations.Upgrade.ConveyorRecognition", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFUpgradeConveyorRecognitionTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    USFSubsystem* Subsystem = NewObject<USFSubsystem>(World);
    auto* Audit = NewObject<USFUpgradeAuditService>(World);
    auto* Traversal = NewObject<USFUpgradeTraversalService>(World);
    auto* Execute = NewObject<USFUpgradeExecutionService>(World);
    Audit->Initialize(Subsystem);
    Execute->Initialize(Subsystem);

    UClass* Belt2 = nullptr;
    UClass* Lift3 = nullptr;
    for (const ESFUpgradeFamily Family : {ESFUpgradeFamily::Belt, ESFUpgradeFamily::Lift})
    {
        for (int32 Tier = 1; Tier <= 6; ++Tier)
        {
            UClass* Class = Execute->GetBuildableClass(Family, Tier);
            if (!TestNotNull(FString::Printf(TEXT("Vanilla replacement class family %d tier %d"), int32(Family), Tier), Class))
                return false;
            AFGBuildable* CDO = Class->GetDefaultObject<AFGBuildable>();
            TestEqual(TEXT("Radius/Map vanilla family"), Audit->GetUpgradeFamily(CDO), Family);
            TestEqual(TEXT("Network/execute vanilla family"), Traversal->GetUpgradeFamily(CDO), Family);
            TestEqual(TEXT("Radius/Map vanilla tier"), Audit->GetBuildableTier(CDO), Tier);
            TestEqual(TEXT("Network/execute vanilla tier"), Traversal->GetBuildableTier(CDO), Tier);
            if (Family == ESFUpgradeFamily::Belt && Tier == 2) Belt2 = Class;
            if (Family == ESFUpgradeFamily::Lift && Tier == 3) Lift3 = Class;
        }
    }

    // A real derived Blueprint in a scratch package has the SAME short class name as a vanilla belt.
    // Its state and recipe are unknown, even though the Blueprint inherits the vanilla Mk.2 class.
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/SmartUpgradeFixture_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    Package->SetFlags(RF_Transient);
    UBlueprint* ModBelt = FKismetEditorUtilities::CreateBlueprint(Belt2, Package, TEXT("Build_ConveyorBeltMk2"), BPTYPE_Normal);
    if (!TestNotNull(TEXT("Derived Blueprint"), ModBelt) || !TestNotNull(TEXT("Generated class"), ModBelt->GeneratedClass.Get())) return false;
    FActorSpawnParameters Spawn;
    Spawn.bDeferConstruction = true;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto SpawnAt = [&](UClass* Class, FVector Location)
    {
        return World->SpawnActor<AFGBuildable>(Class, Location, FRotator(0, 90, 0), Spawn);
    };
    AFGBuildable* Unknown = SpawnAt(ModBelt->GeneratedClass, FVector(113, -179, 47));
    AFGBuildable* Belt = SpawnAt(Belt2, FVector(113, -379, 47));
    AFGBuildable* Lift = SpawnAt(Lift3, FVector(113, 21, 47));
    if (!TestNotNull(TEXT("Unknown actor"), Unknown) || !TestNotNull(TEXT("Vanilla belt"), Belt) || !TestNotNull(TEXT("Vanilla lift"), Lift)) return false;
    TestEqual(TEXT("Same short name fixture"), Unknown->GetClass()->GetFName(), Belt->GetClass()->GetFName());
    TestTrue(TEXT("Genuine derived class"), Unknown->GetClass()->IsChildOf(Belt2));
    TestEqual(TEXT("Audit declines unregistered conveyor family"), Audit->GetUpgradeFamily(Unknown), ESFUpgradeFamily::None);
    TestEqual(TEXT("Execution declines unregistered conveyor family"), Traversal->GetUpgradeFamily(Unknown), ESFUpgradeFamily::None);
    TestEqual(TEXT("Audit does not guess mod tier"), Audit->GetBuildableTier(Unknown), 0);
    TestEqual(TEXT("Execution does not guess mod tier"), Traversal->GetBuildableTier(Unknown), 0);
    TestEqual(TEXT("Audit does not infer Mk.1 from an unnumbered belt"), Audit->GetBuildableTier(GetMutableDefault<AFGBuildableConveyorBelt>()), 0);
    TestEqual(TEXT("Wire remains a network anchor"), Traversal->GetUpgradeFamily(GetMutableDefault<AFGBuildableWire>()), ESFUpgradeFamily::PowerPole);
    TestEqual(TEXT("Wire is never an audit replacement"), Audit->GetUpgradeFamily(GetMutableDefault<AFGBuildableWire>()), ESFUpgradeFamily::None);

    FSFUpgradeAuditParams Scan;
    Scan.IncludeFamilies = {ESFUpgradeFamily::Belt, ESFUpgradeFamily::Lift};
    TestTrue(TEXT("Map audit starts"), Audit->StartAudit(Scan));
    Audit->Tick(0.f);
    TestEqual(TEXT("Map counts only two replaceable actors"), Audit->GetLastResult().TotalScanned, 2);

    // Preview-world conveyors have no running spline/length. Radius must also honor those native
    // readiness checks. Use real in/out poles as the independent positive and range control.
    UClass* Pole1 = Execute->GetBuildableClass(ESFUpgradeFamily::PowerPole, 1);
    if (!TestNotNull(TEXT("Vanilla radius control class"), Pole1)) return false;
    const FVector Center(113, -179, 47);
    for (const FVector Location : {Center, Center + FVector(0, 2000, 0)})
    {
        AFGBuildable* Pole = SpawnAt(Pole1, Location);
        if (!TestNotNull(TEXT("Radius control actor"), Pole)) return false;
        if (!Pole->GetRootComponent())
        {
            auto* Root = NewObject<USceneComponent>(Pole);
            Pole->SetRootComponent(Root);
            Root->RegisterComponent();
        }
        Pole->GetRootComponent()->SetWorldLocationAndRotation(Location, FRotator(0, 90, 0));
    }
    Scan.Origin = Center;
    Scan.Radius = 500.f;
    Scan.IncludeFamilies.Add(ESFUpgradeFamily::PowerPole);
    TestTrue(TEXT("Radius audit starts"), Audit->StartAudit(Scan));
    Audit->Tick(0.f);
    TestEqual(TEXT("Only the near valid pole appears in Radius"), Audit->GetLastResult().TotalScanned, 1);
    const auto* Poles = Audit->GetLastResult().GetFamilyResult(ESFUpgradeFamily::PowerPole);
    if (!TestNotNull(TEXT("Pole control results"), Poles)) return false;
    TestEqual(TEXT("Positive radius result is the pole"), Poles->TotalCount, 1);

    Execute->CurrentParams.Family = ESFUpgradeFamily::Belt;
    Execute->CurrentParams.SourceTier = 2;
    Execute->CurrentParams.TargetTier = 4;
    Execute->GatherUpgradeTargets();
    TestEqual(TEXT("Entire-map execution queues only one Mk.2"), Execute->PendingUpgrades.Num(), 1);
    TestTrue(TEXT("Vanilla Mk.2 positively selected"), Execute->PendingUpgrades.Contains(Belt));
    TestFalse(TEXT("Unknown actor excluded from map execution"), Execute->PendingUpgrades.Contains(Unknown));
    Execute->PendingUpgrades.Reset();
    Execute->CurrentParams.bUseSpecificBuildables = true;
    Execute->CurrentParams.SpecificBuildables = {Unknown, Belt};
    Execute->GatherUpgradeTargets();
    TestEqual(TEXT("An explicit request also queues only the vanilla belt"), Execute->PendingUpgrades.Num(), 1);
    TestFalse(TEXT("Explicitly requested unknown is never queued for payment or replacement"), Execute->PendingUpgrades.Contains(Unknown));

    Execute->PendingUpgrades.Reset();
    Execute->CurrentParams.SpecificBuildables = {Unknown};
    Execute->GatherUpgradeTargets();
    TestTrue(TEXT("Unknown-only request has no authorized replacements"), Execute->PendingUpgrades.IsEmpty());
    TestFalse(TEXT("Unknown-only request gives a reason"), Execute->WorkingResult.ErrorMessage.IsEmpty());

    TestNull(TEXT("A caller-supplied fallback recipe cannot authorize an unknown conveyor"),
        Execute->GetTargetRecipeForBuildable(Unknown, UFGRecipe::StaticClass()).Get());

    FSFTraversalResult Disconnected = Traversal->TraverseNetwork(Unknown, {}, nullptr);
    TestEqual(TEXT("Isolated unknown is never replaceable"), Disconnected.TotalCount, 0);
    TestFalse(TEXT("Isolated unsupported anchor explains the refusal"), Disconnected.ErrorMessage.IsEmpty());

    // Set the isolated actors' actual connector properties. The SDK connection setter is a stub.
    auto* InSlot = FindFProperty<FObjectPropertyBase>(AFGBuildableConveyorBase::StaticClass(), TEXT("mConnection0"));
    auto* OutSlot = FindFProperty<FObjectPropertyBase>(AFGBuildableConveyorBase::StaticClass(), TEXT("mConnection1"));
    auto* Peer = FindFProperty<FObjectPropertyBase>(UFGFactoryConnectionComponent::StaticClass(), TEXT("mConnectedComponent"));
    if (!TestNotNull(TEXT("Input slot"), InSlot) || !TestNotNull(TEXT("Output slot"), OutSlot) || !TestNotNull(TEXT("Connected peer"), Peer)) return false;
    auto Connect = [&](AFGBuildable* From, AFGBuildable* To)
    {
        auto* Output = NewObject<UFGFactoryConnectionComponent>(From);
        auto* Input = NewObject<UFGFactoryConnectionComponent>(To);
        OutSlot->SetObjectPropertyValue_InContainer(From, Output);
        InSlot->SetObjectPropertyValue_InContainer(To, Input);
        Peer->SetObjectPropertyValue_InContainer(Output, Input);
        Peer->SetObjectPropertyValue_InContainer(Input, Output);
    };
    Connect(Belt, Unknown);
    Connect(Unknown, Lift);
    for (AFGBuildable* Anchor : {Belt, Unknown, Lift})
    {
        const FSFTraversalResult Network = Traversal->TraverseNetwork(Anchor, {}, nullptr);
        TestTrue(TEXT("Network traverses the connected belt and lift"), Network.IsValid());
        TestEqual(TEXT("Unknown is a bridge, never a replacement"), Network.TotalCount, 2);
        TestEqual(TEXT("Only the vanilla Mk.2 counts"), Network.CountByTier.FindRef(2), 1);
        TestEqual(TEXT("Vanilla Mk.3 counts across the bridge"), Network.CountByTier.FindRef(3), 1);
    }
    // The same connected layout must remain recognizable off-grid at every cardinal heading.
    for (const int32 Yaw : {0, 90, 180, 270, 37})
    {
        const FRotator Facing(0, Yaw, 0);
        int32 Position = 0;
        for (AFGBuildable* Actor : {Belt, Unknown, Lift})
        {
            USceneComponent* Root = Actor->GetRootComponent();
            if (!Root)
            {
                Root = NewObject<USceneComponent>(Actor);
                Actor->SetRootComponent(Root);
                Root->RegisterComponent();
            }
            Root->SetMobility(EComponentMobility::Movable);
            const FVector Location = Center + Facing.RotateVector(FVector(215 * Position++, 0, 0));
            Root->SetWorldLocationAndRotation(Location, Facing);
            TestTrue(TEXT("Fixture really has the requested off-grid pose"), Actor->GetActorLocation().Equals(Location)
                && Actor->GetActorRotation().Equals(Facing));
        }
        const auto Rotated = Traversal->TraverseNetwork(Belt, {}, nullptr);
        TestTrue(FString::Printf(TEXT("Supported belt/lift reachable across the rotated modded belt at %d degrees"), Yaw),
            Rotated.IsValid() && Rotated.TotalCount == 2 && Rotated.CountByTier.FindRef(2) == 1 && Rotated.CountByTier.FindRef(3) == 1);
    }
    FSFTraversalConfig Limited;
    Limited.MaxTraversalCount = 1;
    const FSFTraversalResult Bounded = Traversal->TraverseNetwork(Unknown, Limited, nullptr);
    TestTrue(TEXT("A traversal-only conveyor consumes the bounded walk budget"), Bounded.bHitMaxLimit);
    TestEqual(TEXT("Bounded walk never adds the unknown anchor as a replacement"), Bounded.TotalCount, 0);
    return true;
}
#endif
