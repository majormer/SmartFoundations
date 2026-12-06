// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Features/AutoConnect/SFAutoConnectService.h"
#include "Features/Restore/SFRestoreTypes.h"
#include "Holograms/Logistics/SFPipelineJunctionChildHologram.h"
#include "InputActionValue.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Subsystem/SFSubsystem.h"
#include "UI/SmartSettingsFormWidget.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFPipeControlUnlocksTest, "SmartFoundations.AutoConnect.PipeControlUnlocks",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFPipeControlUnlocksTest::RunTest(const FString& Parameters)
{
    auto* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Smart = NewObject<USFSubsystem>(World);
    using ESetting = USFSubsystem::EAutoConnectSetting;
    TestEqual(TEXT("Without player unlock data the existing tier query offers Mk1"), Smart->GetHighestUnlockedPipeTier(nullptr), 1);
    TestFalse(TEXT("Without player unlock data the existing style query hides Clean"), Smart->AreCleanPipesUnlocked(nullptr));
    UClass* PanelClass = LoadClass<USmartSettingsFormWidget>(nullptr,
        TEXT("/SmartFoundations/SmartFoundations/UI/Smart_SettingsForm_Widget.Smart_SettingsForm_Widget_C"));
    if (!TestNotNull(TEXT("Authored Smart Panel"), PanelClass)) return false;
    auto* Panel = NewObject<USmartSettingsFormWidget>(World, PanelClass);
    Panel->Initialize();
    Panel->CachedSubsystem = Smart;
    Panel->NativeConstruct();
    if (!TestNotNull(TEXT("Junction main tier"), Panel->PipeTierMainComboBox.Get())
        || !TestNotNull(TEXT("Junction building tier"), Panel->PipeTierToBuildingComboBox.Get())
        || !TestNotNull(TEXT("Junction pipe style"), Panel->PipeIndicatorCheckBox.Get())
        || !TestNotNull(TEXT("Junction style row"), Panel->PipeIndicatorRow.Get())) return false;
    Panel->PipeTierMainComboBox->TakeWidget();
    Panel->PipeTierToBuildingComboBox->TakeWidget();

    // Both global defaults and a preset imported from another world can request a locked option.
    Smart->CachedConfig.PipeLevelMain = 2;
    Smart->CachedConfig.PipeLevelToBuilding = 1;
    Smart->CachedConfig.PipeIndicator = false;
    Smart->bConfigLoaded = true;
    Smart->AutoConnectRuntimeSettings.InitFromConfig(Smart->GetCachedConfig());
    const auto& Runtime = Smart->GetAutoConnectRuntimeSettings();
    TestTrue(TEXT("Global defaults retain their stored tier and style"),
        Runtime.PipeTierMain == 2 && Runtime.PipeTierToBuilding == 1 && !Runtime.bPipeIndicator);
    FSFRestoreAutoConnectState Saved;
    Saved.PipeTierMain = 2;
    Saved.PipeTierToBuilding = 2;
    Saved.bPipeIndicator = false;
    Smart->SetAutoConnectRuntimeSettingsFromPreset(Saved);
    Panel->PopulatePipeTierComboBoxes();
    Panel->UpdatePipeAutoConnectControls();
    TestTrue(TEXT("Displaying controls preserves the imported preferences"),
        Runtime.PipeTierMain == 2 && Runtime.PipeTierToBuilding == 2 && !Runtime.bPipeIndicator);

    auto* Junction = World->SpawnActor<ASFPipelineJunctionChildHologram>();
    if (!TestNotNull(TEXT("Junction for settings navigation"), Junction)) return false;
    Smart->AutoConnectService = NewObject<USFAutoConnectService>(Smart);
    Smart->bAutoConnectSettingsModeActive = true;
    const FInputActionValue Press(1.f);
    for (const int32 HighestTier : {1, 2})
    {
        for (const bool CleanUnlocked : {false, true})
        {
            if (HighestTier == 2) Smart->HighestPipeTierForTest = 2;
            else Smart->HighestPipeTierForTest.Reset(); // Normal no-controller fallback
            if (CleanUnlocked) Smart->CleanPipesUnlockedForTest = true;
            else Smart->CleanPipesUnlockedForTest.Reset();
            const FString Label = FString::Printf(TEXT("Mk%d / clean %d: "), HighestTier, CleanUnlocked);
            Smart->SetAutoConnectPipeIndicator(true);
            Panel->PopulatePipeTierComboBoxes();
            Panel->UpdatePipeAutoConnectControls();
            TestEqual(Label + TEXT("Panel only lists Auto and unlocked tiers"),
                Panel->PipeTierMainComboBox->GetOptionCount(), HighestTier + 1);
            TestEqual(Label + TEXT("Panel offers Clean exactly when researched"),
                Panel->PipeIndicatorRow->GetVisibility() == ESlateVisibility::Visible, CleanUnlocked);
            const FString Mk1 = Panel->PipeTierMainComboBox->GetOptionAtIndex(1);
            Panel->PipeTierMainComboBox->OnSelectionChanged.Broadcast(Mk1, ESelectInfo::OnMouseClick);
            Panel->PipeTierToBuildingComboBox->OnSelectionChanged.Broadcast(Mk1, ESelectInfo::OnMouseClick);
            TestEqual(Label + TEXT("Panel writes Mk1 for the main row"), Runtime.PipeTierMain, 1);
            TestEqual(Label + TEXT("Panel writes Mk1 for the building row"), Runtime.PipeTierToBuilding, 1);

            Smart->CurrentAutoConnectSetting = ESetting::PipeTierMain;
            Smart->OnValueIncreased(Press);
            Smart->CurrentAutoConnectSetting = ESetting::PipeTierToBuilding;
            Smart->OnMouseWheelChanged(Press);
            Panel->UpdatePipeAutoConnectControls();
            TestEqual(Label + TEXT("World key respects the main tier limit"), Runtime.PipeTierMain, HighestTier);
            TestEqual(Label + TEXT("Wheel respects the building tier limit"), Runtime.PipeTierToBuilding, HighestTier);
            TestEqual(Label + TEXT("Panel and main shortcut agree"), Panel->PipeTierMainComboBox->GetSelectedIndex(), Runtime.PipeTierMain);
            TestEqual(Label + TEXT("Panel and building shortcut agree"), Panel->PipeTierToBuildingComboBox->GetSelectedIndex(), Runtime.PipeTierToBuilding);
            Smart->OnValueDecreased(Press);
            Smart->OnValueDecreased(Press);
            TestEqual(Label + TEXT("Auto remains selectable"), Runtime.PipeTierToBuilding, 0);

            Smart->ActiveHologram = Junction;
            Smart->CurrentAutoConnectSetting = ESetting::PipeTierToBuilding;
            Smart->CycleAutoConnectSetting();
            const auto ExpectedNext = CleanUnlocked ? ESetting::PipeIndicator : ESetting::PipeRoutingMode;
            TestTrue(Label + TEXT("Junction navigation exposes only editable style"), Smart->CurrentAutoConnectSetting == ExpectedNext);
            Smart->ActiveHologram.Reset();
            // A style already selected when unlocks change must still obey the current options.
            Smart->CurrentAutoConnectSetting = ESetting::PipeIndicator;
            Smart->OnValueIncreased(Press);
            TestEqual(Label + TEXT("Shortcut applies only an unlocked Clean style"), Runtime.bPipeIndicator, !CleanUnlocked);
            Panel->UpdatePipeAutoConnectControls();
            TestEqual(Label + TEXT("Panel and world style agree"), Panel->PipeIndicatorCheckBox->IsChecked(), Runtime.bPipeIndicator);
            if (CleanUnlocked)
            {
                Panel->PipeIndicatorCheckBox->OnCheckStateChanged.Broadcast(true);
                TestTrue(Label + TEXT("Panel can restore standard indicators"), Runtime.bPipeIndicator);
            }
        }
    }
    TestTrue(TEXT("Per-build inputs preserve the persistent defaults"),
        Smart->GetCachedConfig().PipeLevelMain == 2 && Smart->GetCachedConfig().PipeLevelToBuilding == 1
        && !Smart->GetCachedConfig().PipeIndicator);
    return true;
}
#endif
