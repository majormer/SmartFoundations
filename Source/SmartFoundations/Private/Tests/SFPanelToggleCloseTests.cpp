// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "UI/SmartSettingsFormWidget.h"
#include "UI/SmartUpgradePanel.h"
#include "UI/SFWalkPanelWidget.h"
#include "Input/SFPanelInput.h"
#include "Subsystem/SFSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Engine/World.h"
#include "Engine/Engine.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "UI/SFInterfaceTaskStrip.h"
#include "Components/Button.h"
#include "Hologram/FGHologram.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFPanelToggleCloseTest,
    "SmartFoundations.Interface.PanelToggleClose",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFPanelToggleCloseTest::RunTest(const FString& Parameters)
{
    auto* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
    FSlateApplication::Get().ClearKeyboardFocus();
    const FKeyEvent Toggle(EKeys::K, FModifierKeysState(), 0, false, 0, 0);
    const FKeyEvent Repeat(EKeys::K, FModifierKeysState(), 0, true, 0, 0);
    const FKeyEvent Escape(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0);
    TestTrue(TEXT("Default Panel key resolves without a player mapping fixture"), SFPanelInput::IsToggleKey(nullptr, Toggle));
    TestFalse(TEXT("Holding the toggle cannot repeatedly close a panel"), SFPanelInput::IsToggleKey(nullptr, Repeat));

    auto* Smart = NewObject<USFSubsystem>(World);
    Smart->ActiveHologram = World->SpawnActor<AFGHologram>();
    auto* Modal = NewObject<USmartSettingsFormWidget>(World);
    Modal->Initialize();
    const auto LiveModal = Modal->TakeWidget();
    Smart->SettingsFormWidget = Modal;
    Modal->SetVisibility(ESlateVisibility::Visible);
    auto* Tasks = NewObject<USFInterfaceTaskStrip>(World);
    Tasks->Initialize(Smart, 0);
    auto* Column = Cast<UPanelWidget>(Tasks->GetChildAt(0));
    auto* Scaling = Column ? Cast<UButton>(Column->GetChildAt(0)) : nullptr;
    if (TestNotNull(TEXT("Scaling task button"), Scaling))
    {
        TestTrue(TEXT("Current grid offers Scaling"), Scaling->GetIsEnabled());
        Modal->bWaitingForConfirmation = true;
        FText Reason;
        TestFalse(TEXT("A click sees a newly opened confirmation before tabs redraw"), Smart->CanNavigateInterfaceTask(0, &Reason));
        Tasks->SetActiveTask(0);
        TestTrue(TEXT("The disabled tab gives the same reason as the rejected click"),
            !Scaling->GetIsEnabled() && !Reason.IsEmpty() && Reason.EqualTo(Scaling->GetToolTipText()));
        Modal->PendingPanelPreset = MakeShared<const FSFRestorePreset>();
        Tasks->SetActiveTask(0);
        TestTrue(TEXT("A pending preset takes priority over confirmation"),
            !Scaling->GetIsEnabled() && !Scaling->GetToolTipText().IsEmpty() && !Reason.EqualTo(Scaling->GetToolTipText()));
        Modal->SetVisibility(ESlateVisibility::Collapsed);
        Tasks->SetActiveTask(0);
        TestTrue(TEXT("A hidden modal releases the tab"), Scaling->GetIsEnabled());
        Smart->ActiveHologram.Reset();
        TestFalse(TEXT("Losing the grid rejects a click on a previously enabled tab"), Smart->CanNavigateInterfaceTask(0));
    }
    for (int32 CloseMethod = 0; CloseMethod < 3; ++CloseMethod)
    {
        auto* Panel = NewObject<USmartSettingsFormWidget>(World);
        Panel->PendingPanelPreset = MakeShared<const FSFRestorePreset>();
        if (CloseMethod == 0)
            TestTrue(TEXT("Scaling/Restore/Extend receives toggle in UI preview"), Panel->NativeOnPreviewKeyDown(FGeometry(), Toggle).IsEventHandled());
        else if (CloseMethod == 1)
            TestTrue(TEXT("Escape closes through the same cancellation path"), Panel->NativeOnKeyDown(FGeometry(), Escape).IsEventHandled());
        else Panel->OnCloseButtonClicked();
        TestFalse(TEXT("All close methods cancel the pending handoff"), Panel->PendingPanelPreset.IsValid());
    }
    auto* Upgrade = NewObject<USmartUpgradePanel>(World);
    TestTrue(TEXT("Upgrade receives toggle in UI preview"), Upgrade->NativeOnPreviewKeyDown(FGeometry(), Toggle).IsEventHandled());
    auto* Walk = NewObject<USFWalkPanelWidget>(World);
    Walk->CachedSubsystem = NewObject<USFSubsystem>(World);
    TestTrue(TEXT("Walking receives toggle in UI preview"), Walk->NativeOnPreviewKeyDown(FGeometry(), Toggle).IsEventHandled());
    GEngine->DestroyWorldContext(World);
    World->DestroyWorld(false);
    return true;
}
#endif
