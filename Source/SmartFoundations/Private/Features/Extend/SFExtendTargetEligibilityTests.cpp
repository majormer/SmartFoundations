// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Features/Extend/SFExtendService.h"
#include "Features/Extend/SFExtendTopologyService.h"
#include "Buildables/FGBuildable.h"
#include "Engine/Blueprint.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Holograms/Core/SFFactoryHologram.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Subsystem/SFSubsystem.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFExtendTargetEligibilityTest, "SmartFoundations.Extend.TargetEligibility",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFExtendTargetEligibilityTest::RunTest(const FString& Parameters)
{
    auto* Gift = LoadClass<AFGBuildable>(nullptr, TEXT("/Game/FactoryGame/Buildable/Factory/Holiday/Build_TreeGiftProducer/Build_TreeGiftProducer.Build_TreeGiftProducer_C"));
    auto* Miner = LoadClass<AFGBuildable>(nullptr, TEXT("/Game/FactoryGame/Buildable/Factory/MinerMK1/Build_MinerMk1.Build_MinerMk1_C"));
    auto* Assembler = LoadClass<AFGBuildable>(nullptr, TEXT("/Game/FactoryGame/Buildable/Factory/AssemblerMk1/Build_AssemblerMk1.Build_AssemblerMk1_C"));
    auto* Water = LoadClass<AFGBuildable>(nullptr, TEXT("/Game/FactoryGame/Buildable/Factory/WaterPump/Build_WaterPump.Build_WaterPump_C"));
    auto* Generator = LoadClass<AFGBuildable>(nullptr, TEXT("/Game/FactoryGame/Buildable/Factory/GeneratorCoal/Build_GeneratorCoal.Build_GeneratorCoal_C"));
    auto* Decoration = LoadClass<AFGBuildable>(nullptr, TEXT("/Game/FactoryGame/Events/Christmas/Buildings/TreeDecor/Build_XmassTree.Build_XmassTree_C"));
    if (!TestNotNull(TEXT("Coal Generator"), Generator) || !TestNotNull(TEXT("Giant FICSMAS Tree"), Decoration)
        || !TestNotNull(TEXT("Shipped gift tree"), Gift) || !TestNotNull(TEXT("Node-bound miner"), Miner)
        || !TestNotNull(TEXT("Assembler"), Assembler) || !TestNotNull(TEXT("Water Extractor"), Water)) return false;

    const FName PackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/SmartExtendEligibility"));
    UPackage* Package = CreatePackage(*PackageName.ToString());
    UBlueprint* Derived = FKismetEditorUtilities::CreateBlueprint(Gift, Package, TEXT("Build_TreeGiftProducer_Child"), BPTYPE_Normal);
    UBlueprint* Impostor = FKismetEditorUtilities::CreateBlueprint(Miner, Package, TEXT("Build_TreeGiftProducer"), BPTYPE_Normal);
    UBlueprint* DerivedFactory = FKismetEditorUtilities::CreateBlueprint(Assembler, Package, TEXT("Build_TestAssembler"), BPTYPE_Normal);
    if (!TestNotNull(TEXT("Manufacturer descendant"), DerivedFactory)
        || !TestNotNull(TEXT("Generated manufacturer descendant"), DerivedFactory->GeneratedClass.Get())
        || !TestNotNull(TEXT("Seasonal descendant"), Derived) || !TestNotNull(TEXT("Unrelated package namesake"), Impostor)
        || !TestNotNull(TEXT("Generated seasonal descendant"), Derived->GeneratedClass.Get())
        || !TestNotNull(TEXT("Generated namesake miner"), Impostor->GeneratedClass.Get())) return false;

    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    USFSubsystem* Smart = NewObject<USFSubsystem>(World);
    auto* Preview = World->SpawnActor<ASFFactoryHologram>();
    auto* ClassSlot = FindFProperty<FObjectPropertyBase>(AFGHologram::StaticClass(), TEXT("mBuildClass"));
    auto* Live = FindFProperty<FBoolProperty>(USFExtendService::StaticClass(), TEXT("bHasValidTarget"));
    auto* Root = FindFProperty<FWeakObjectProperty>(USFExtendService::StaticClass(), TEXT("CurrentExtendHologram"));
    auto* Target = FindFProperty<FWeakObjectProperty>(USFExtendService::StaticClass(), TEXT("CurrentExtendTarget"));
    auto* Detector = FindFProperty<FObjectPropertyBase>(USFExtendService::StaticClass(), TEXT("DetectionService"));
    if (!TestNotNull(TEXT("Native preview"), Preview) || !TestNotNull(TEXT("Build class slot"), ClassSlot)
        || !TestNotNull(TEXT("Live target state"), Live) || !TestNotNull(TEXT("Live preview slot"), Root)
        || !TestNotNull(TEXT("Live target slot"), Target) || !TestNotNull(TEXT("Detector slot"), Detector)) return false;

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto SpawnSource = [&](UClass* Class, FName Name = NAME_None)
    {
        Spawn.Name = Name;
        return World->SpawnActor<AFGBuildable>(Class, FTransform::Identity, Spawn);
    };
    AFGBuildable* Previous = SpawnSource(Assembler);
    if (!TestNotNull(TEXT("Previous aim target"), Previous)) return false;
    auto Check = [&](const TCHAR* Label, AFGBuildable* Source, UClass* PreviewClass, bool bEligible, bool bMatches)
    {
        if (!TestNotNull(FString(Label) + TEXT(" source"), Source)) return;
        ClassSlot->SetObjectPropertyValue_InContainer(Preview, PreviewClass);
        auto* Extend = NewObject<USFExtendService>(Smart);
        Extend->Initialize(Smart);
        auto* Detection = Extend->GetDetectionService();
        const FString Prefix(Label);
        TestEqual(Prefix + TEXT(" detector eligibility"), Detection->IsValidExtendTarget(Source), bEligible);
        TestEqual(Prefix + TEXT(" detector class match"), Detection->DoesTypeMatch(Source, Preview), bMatches);
        TestEqual(Prefix + TEXT(" Panel source selection"), Extend->CanSelectPanelSource(Source, Preview), bEligible && bMatches);

        // The fixture has no connected machines. An admitted aim reaches native topology walking
        // and records the source; an ineligible aim returns before that point.
        for (bool bHaveDetection : {true, false})
        {
            Detector->SetObjectPropertyValue_InContainer(Extend, bHaveDetection ? Detection : nullptr);
            if (!bHaveDetection)
                TestFalse(Prefix + TEXT(" Panel waits for detection service"), Extend->CanSelectPanelSource(Source, Preview));
            for (bool bActive : {false, true})
            {
                Extend->GetTopologyService()->ClearTopology();
                Live->SetPropertyValue_InContainer(Extend, bActive);
                Root->SetObjectPropertyValue_InContainer(Extend, bActive ? Preview : nullptr);
                Target->SetObjectPropertyValue_InContainer(Extend, bActive ? Previous : nullptr);
                Extend->TryExtendFromBuilding(Source, Preview);
                const bool bReachedTopology = Extend->GetTopologyService()->GetCurrentTopology().SourceBuilding.Get() == Source;
                TestEqual(FString::Printf(TEXT("%s %s aim %s detector"), Label, bActive ? TEXT("active") : TEXT("fresh"),
                    bHaveDetection ? TEXT("with") : TEXT("without")), bReachedTopology, bEligible && bMatches);
            }
        }
        Detector->SetObjectPropertyValue_InContainer(Extend, Detection);
    };

    Check(TEXT("Shipped tree"), SpawnSource(Gift), Gift, true, true);
    Check(TEXT("Renamed shipped tree"), SpawnSource(Gift, TEXT("WinterProduction")), Gift, true, true);
    Check(TEXT("Unqualified derived tree with parent preview"), SpawnSource(Derived->GeneratedClass), Gift, false, true);
    Check(TEXT("Namesake miner"), SpawnSource(Impostor->GeneratedClass), Impostor->GeneratedClass, false, true);
    Check(TEXT("Miner with misleading actor name"), SpawnSource(Miner, TEXT("TreeGiftProducer_TestMiner")), Miner, false, true);
    Check(TEXT("Node-bound miner"), SpawnSource(Miner), Miner, false, true);
    Check(TEXT("Water Extractor"), SpawnSource(Water), Water, true, true);
    Check(TEXT("Assembler"), SpawnSource(Assembler), Assembler, true, true);
    Check(TEXT("Coal Generator"), SpawnSource(Generator), Generator, true, true);
    Check(TEXT("Giant FICSMAS Tree"), SpawnSource(Decoration), Decoration, false, true);
    Check(TEXT("Derived manufacturer with parent preview"), SpawnSource(DerivedFactory->GeneratedClass), Assembler, true, true);
    Check(TEXT("Parent manufacturer with derived preview"), SpawnSource(Assembler), DerivedFactory->GeneratedClass, true, false);
    Check(TEXT("Mismatched preview"), SpawnSource(Assembler), Gift, true, false);
    Check(TEXT("Preview without build class"), SpawnSource(Assembler), nullptr, true, false);
    ClassSlot->SetObjectPropertyValue_InContainer(Preview, nullptr);
    return true;
}
#endif
