// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Buildables/FGBuildableWaterPump.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Features/Extend/SFExtendService.h"
#include "Holograms/Adapters/ISFHologramAdapter.h"
#include "Holograms/Core/SFFactoryHologram.h"
#include "Holograms/Logistics/SFWaterPumpChildHologram.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Subsystem/SFSubsystem.h"
#include "UI/SmartSettingsFormWidget.h"
#include "UObject/UnrealType.h"

void VerifyWaterExtractorExtendDisplays(FAutomationTestBase& Test, USFSubsystem* Smart);

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFWaterExtractorControlAxesTest, "SmartFoundations.Extend.WaterExtractorControlAxes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFWaterExtractorControlAxesTest::RunTest(const FString& Parameters)
{
    UClass* WaterClass = LoadClass<AFGBuildableWaterPump>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/WaterPump/Build_WaterPump.Build_WaterPump_C"));
    UClass* FactoryClass = LoadClass<AFGBuildable>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/ConstructorMk1/Build_ConstructorMk1.Build_ConstructorMk1_C"));
    UClass* PanelClass = LoadClass<USmartSettingsFormWidget>(nullptr,
        TEXT("/SmartFoundations/SmartFoundations/UI/Smart_SettingsForm_Widget.Smart_SettingsForm_Widget_C"));
    if (!TestNotNull(TEXT("Native water extractor"), WaterClass) || !TestNotNull(TEXT("Constructor"), FactoryClass)
        || !TestNotNull(TEXT("Authored Panel"), PanelClass)) return false;

    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    USFSubsystem* Smart = NewObject<USFSubsystem>(World);
    ON_SCOPE_EXIT
    {
        Smart->GetRecipeManagementService()->Cleanup();
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };

    // The Editor SDK has no live build gun. Seed the post-selection service flag;
    // register each real Extend root through the usual subsystem adapter selection.
    auto* Extend = NewObject<USFExtendService>(Smart);
    auto* ExtendProperty = FindFProperty<FObjectPropertyBase>(Smart->GetClass(), TEXT("ExtendService"));
    auto* Live = FindFProperty<FBoolProperty>(Extend->GetClass(), TEXT("bHasValidTarget"));
    auto* Water = World->SpawnActor<ASFWaterPumpChildHologram>();
    Water->SetChildBuildClass(WaterClass);
    auto* Factory = World->SpawnActor<ASFFactoryHologram>();
    auto* BuildClass = FindFProperty<FObjectPropertyBase>(AFGHologram::StaticClass(), TEXT("mBuildClass"));
    if (!TestNotNull(TEXT("Extend service slot"), ExtendProperty) || !TestNotNull(TEXT("Live Extend state"), Live)
        || !TestNotNull(TEXT("Native build class slot"), BuildClass)) return false;
    ExtendProperty->SetObjectPropertyValue_InContainer(Smart, Extend);
    BuildClass->SetObjectPropertyValue_InContainer(Factory, FactoryClass);
    ON_SCOPE_EXIT
    {
        Water->SetChildBuildClass(nullptr);
        BuildClass->SetObjectPropertyValue_InContainer(Factory, nullptr);
    };

    auto* Panel = NewObject<USmartSettingsFormWidget>(World, PanelClass);
    Panel->Initialize();
    Panel->PopulateFromCounterState(Smart);
    const auto PanelSlate = Panel->TakeWidget();
    auto* X = Cast<USpinBox>(Panel->GetWidgetFromName(TEXT("GridXInput")));
    auto* Z = Cast<USpinBox>(Panel->GetWidgetFromName(TEXT("GridZInput")));
    auto* Direction = Cast<UButton>(Panel->GetWidgetFromName(TEXT("GridZDirToggle")));
    auto* Apply = Cast<UButton>(Panel->GetWidgetFromName(TEXT("ApplyBtn")));
    if (!TestNotNull(TEXT("X input"), X) || !TestNotNull(TEXT("Z input"), Z)
        || !TestNotNull(TEXT("Z direction"), Direction) || !TestNotNull(TEXT("Apply"), Apply)) return false;
    TestTrue(TEXT("An unbound draft allows Z"), Z->GetIsEnabled());

    auto Check = [&](AFGHologram* Preview, bool bLive, bool bVertical, const FString& Label)
    {
        Live->SetPropertyValue_InContainer(Extend, false);
        Smart->RegisterActiveHologram(Preview);
        Live->SetPropertyValue_InContainer(Extend, bLive);
        if (!TestTrue(Label + TEXT(" registered active preview"), Smart->GetActiveHologram() == Preview)
            || !TestTrue(Label + TEXT(" has native adapter"), Smart->GetCurrentAdapter().IsValid())) return;
        TestEqual(Label + TEXT(" adapter supports Z"), Smart->GetCurrentAdapter()->SupportsScalingAxis(ESFScaleAxis::Z), bVertical);
        Smart->UpdateCounterState(FSFCounterState());
        Smart->OnScaleZChanged(FInputActionValue(1.f));
        TestEqual(Label + TEXT(" input Z"), Smart->GetCounterState().GridCounters.Z, bVertical ? 2 : 1);
        if (bLive)
        {
            Smart->OnScaleXChanged(FInputActionValue(1.f));
            TestEqual(Label + TEXT(" input X"), Smart->GetCounterState().GridCounters.X, 2);
        }
        Panel->PopulateFromCounterState(Smart);
        Panel->ShowExtendPanel(bLive);
        TestTrue(Label + TEXT(" X count enabled"), X->GetIsEnabled());
        TestEqual(Label + TEXT(" Z count enabled"), Z->GetIsEnabled(), bVertical);
        TestEqual(Label + TEXT(" Z direction enabled"), Direction->GetIsEnabled(), bVertical);
        // A staged preset can write a disabled field programmatically. The actual
        // authored Apply binding must accept a horizontal edit and reject illegal layers.
        X->SetValue(3.f);
        Z->SetValue(4.f);
        Apply->OnClicked.Broadcast();
        TestEqual(Label + TEXT(" applied X"), Smart->GetCounterState().GridCounters.X, 3);
        TestEqual(Label + TEXT(" applied Z"), Smart->GetCounterState().GridCounters.Z, bVertical ? 4 : 1);
        AddInfo(FString::Printf(TEXT("%s: X enabled=%d, Z enabled=%d, applied X=%d Z=%d"), *Label,
            X->GetIsEnabled(), Z->GetIsEnabled(), Smart->GetCounterState().GridCounters.X, Smart->GetCounterState().GridCounters.Z));
    };

    Check(Water, false, false, TEXT("Ordinary extractor"));
    Check(Water, true, false, TEXT("Extend extractor"));
    VerifyWaterExtractorExtendDisplays(*this, Smart);
    Check(Factory, true, true, TEXT("Extend constructor"));
    return true;
}
#endif
