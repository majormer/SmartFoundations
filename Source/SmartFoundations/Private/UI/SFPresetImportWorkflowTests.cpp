// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Features/Restore/SFPresetFileFixture.h"
#include "UI/SmartSettingsFormWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/SizeBox.h"
#include "Misc/AutomationTest.h"
#include "Subsystem/SFSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFPresetImportWorkflowTest, "SmartFoundations.Interface.PresetImportConfirmation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSFPresetImportWorkflowTest::RunTest(const FString&)
{
    auto* Subsystem = NewObject<USFSubsystem>();
    auto* Service = Subsystem->GetRestoreService();
    if (!TestNotNull(TEXT("Panel restore service"), Service)) return false;
    FSFPresetFileFixture Files(*Service);
    if (!TestTrue(TEXT("Isolated empty preset directory"), Files.bReady)) return false;
    auto* Panel = NewObject<USmartSettingsFormWidget>();
    Panel->WidgetTree = NewObject<UWidgetTree>(Panel);
    Panel->CachedSubsystem = Subsystem;
    Panel->ModuleNameInput = NewObject<UEditableTextBox>(Panel);
    Panel->ModuleNameInput->SetText(FText::FromString(TEXT("Module")));
    Panel->ImportPresetCode(TEXT("not a shared preset"));
    Panel->OnImportFromExtendClicked();
    TestEqual(TEXT("Invalid clipboard code and unavailable Extend capture create no files"), Service->GetPresetNames().Num(), 0);

    // Both successful import paths hand the fully decoded/captured payload to RequestPresetSave.
    // The headless Starter Project's recipe manager cannot validate live game unlocks.
    FSFRestorePreset Module;
    Module.Name = TEXT("Module");
    auto& Child = Module.ExtendCloneTopology.ChildHolograms.AddDefaulted_GetRef();
    Child.HologramId = TEXT("fixture_child");
    Module.NormalizeKind();
    Panel->RequestPresetSave(Module);
    TArray<uint8> Original;
    if (!TestTrue(TEXT("Newly captured module is saved without a dialog"), Files.Read(Module.Name, Original))) return false;
    TestEqual(TEXT("Successful module save selects the Modules tab"), Panel->ActiveRestoreTabIndex, 1);
    Panel->ConfirmationSizeBox = NewObject<USizeBox>(Panel);
    Panel->ConfirmationMessage = NewObject<UTextBlock>(Panel);
    Panel->ConfirmYesButton = NewObject<UButton>(Panel);
    Panel->ConfirmNoButton = NewObject<UButton>(Panel);

    FSFRestorePreset Grid;
    Grid.Name = Module.Name;
    Panel->RequestPresetSave(Grid);
    TestFalse(TEXT("Grid import cannot offer to replace a module"), Panel->HasPendingConfirmation());
    TestTrue(TEXT("Cross-kind import keeps the library entry"), Files.Matches(Module.Name, Original));

    Module.Description = TEXT("Captured replacement");
    Panel->RequestPresetSave(Module);
    TestTrue(TEXT("An existing module requires confirmation"), Panel->HasPendingConfirmation());
    TestTrue(TEXT("Opening the prompt does not change the stored module"), Files.Matches(Module.Name, Original));
    Panel->OnConfirmNoClicked();
    TestTrue(TEXT("Declined import leaves the stored module intact"), Files.Matches(Module.Name, Original));
    Panel->RequestPresetSave(Module);
    Panel->OnConfirmYesClicked();
    bool bFound = false;
    const FSFRestorePreset Saved = Service->LoadPreset(Module.Name, bFound);
    TestTrue(TEXT("Confirmed module remains a module after reload"), bFound && Saved.IsModule());
    TestEqual(TEXT("Confirmed module contents"), Saved.Description, Module.Description);
    return true;
}
#endif
