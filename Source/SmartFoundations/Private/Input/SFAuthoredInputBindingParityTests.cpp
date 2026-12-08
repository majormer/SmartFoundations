// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "EnhancedPlayerInput.h"
#include "GameFramework/PlayerController.h"
#include "Input/FGEnhancedInputComponent.h"
#include "Input/FGInputMappingContext.h"
#include "Input/SFInputRegistry.h"
#include "InputAction.h"
#include "InputModifiers.h"
#include "Internationalization/TextLocalizationResource.h"
#include "Internationalization/TextNamespaceUtil.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Subsystem/SFSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFAuthoredInputBindingParityTest, "SmartFoundations.Input.AuthoredBindingParity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFAuthoredInputBindingParityTest::RunTest(const FString& Parameters)
{
    auto* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated input world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    auto* Smart = NewObject<USFSubsystem>(World);
    auto* Input = NewObject<UFGEnhancedInputComponent>();
    USFInputRegistry::BindInputActionsToSubsystem(Smart, Input);
    TSet<const UInputAction*> Registered;
    for (const auto& Binding : Input->GetActionEventBindings())
    {
        if (const UInputAction* Action = Binding->GetAction()) Registered.Add(Action);
    }
    TSet<const UInputAction*> Mapped;
    const UFGInputMappingContext* Build = USFInputRegistry::GetSmartInputMappingContext();
    const UFGInputMappingContext* Session = USFInputRegistry::GetSmartSessionMappingContext();
    if (!TestNotNull(TEXT("Build context"), Build) || !TestNotNull(TEXT("Session context"), Session)) return false;
    for (const UFGInputMappingContext* Context : {Build, Session})
    {
        TestFalse(Context->GetName() + TEXT(" has default mappings"), Context->GetMappings().IsEmpty());
        for (const FEnhancedActionKeyMapping& Mapping : Context->GetMappings())
        {
            if (!TestNotNull(Context->GetName() + TEXT(" mapped action"), Mapping.Action.Get())) continue;
            TestTrue(Mapping.Action->GetName() + TEXT(" has a valid default key"), Mapping.Key.IsValid());
            Mapped.Add(Mapping.Action.Get());
        }
    }
    for (const UInputAction* Action : Mapped)
    {
        TestTrue(Action->GetName() + TEXT(" has a native Build/Session binding"), Registered.Contains(Action));
    }
    // Num8/5 use Increase/Decrease. The direct X callback remains available without a default key.
    auto* LegacyScaleX = LoadObject<UInputAction>(nullptr, TEXT("/SmartFoundations/SmartFoundations/Input/Actions/IA_Smart_ScaleX.IA_Smart_ScaleX"));
    if (!TestNotNull(TEXT("Direct Scale X compatibility action"), LegacyScaleX)) return false;
    TestTrue(TEXT("Direct Scale X retains its compatibility binding"), Registered.Contains(LegacyScaleX));
    for (const UInputAction* Action : Registered)
    {
        if (Action != LegacyScaleX)
            TestTrue(Action->GetName() + TEXT(" has an authored Build/Session mapping"), Mapped.Contains(Action));
    }

    // Layout has a separate local-player owner. Camera.OptionalProviderLifecycle covers its handoff.
    const auto* Layout = LoadObject<UFGInputMappingContext>(nullptr,
        TEXT("/SmartFoundations/SmartFoundations/Input/Contexts/MC_Smart_Layout.MC_Smart_Layout"));
    const auto* Edit = LoadObject<UInputAction>(nullptr,
        TEXT("/SmartFoundations/SmartFoundations/Input/Actions/IA_Smart_EditLayout.IA_Smart_EditLayout"));
    if (!TestNotNull(TEXT("Layout context"), Layout) || !TestNotNull(TEXT("Layout edit action"), Edit)) return false;
    TestTrue(TEXT("Layout owns a valid edit key"), Layout->GetMappings().ContainsByPredicate([Edit](const FEnhancedActionKeyMapping& Mapping)
    {
        return Mapping.Action == Edit && Mapping.Key.IsValid();
    }));
    TestFalse(TEXT("Build and Session do not register the layout editor"), Registered.Contains(Edit));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFPublishedMappingIdsTest, "SmartFoundations.Input.PublishedMappingIds",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFPublishedMappingIdsTest::RunTest(const FString& Parameters)
{
    const auto* Build = USFInputRegistry::GetSmartInputMappingContext();
    const auto* Session = USFInputRegistry::GetSmartSessionMappingContext();
    const auto* Layout = LoadObject<UFGInputMappingContext>(nullptr,
        TEXT("/SmartFoundations/SmartFoundations/Input/Contexts/MC_Smart_Layout.MC_Smart_Layout"));
    if (!TestNotNull(TEXT("Build context"), Build) || !TestNotNull(TEXT("Session context"), Session)
        || !TestNotNull(TEXT("Layout context"), Layout)) return false;

    // Enhanced Input saves player overrides by these 35.1.7 IDs. Labels, default keys
    // and new mappings may change without invalidating a player's saved bindings.
    struct FReleasedControl
    {
        const UFGInputMappingContext* Context;
        const TCHAR* SavedId;
        const TCHAR* Action;
        int32 Direction = 0;
    };
    const FReleasedControl Released[] = {
        {Build, TEXT("SmartFoundations.ScaleX"), TEXT("IA_Smart_Modifier_ScaleX")},
        {Build, TEXT("SmartFoundations.ScaleY"), TEXT("IA_Smart_Modifier_ScaleY")},
        {Build, TEXT("SmartFoundations.Spacing"), TEXT("IA_Smart_Spacing_Mode")},
        {Build, TEXT("SmartFoundations.Steps"), TEXT("IA_Smart_Steps_Mode")},
        {Build, TEXT("SmartFoundations.Stagger"), TEXT("IA_Smart_Stagger_Mode")},
        {Build, TEXT("SmartFoundations.Settings"), TEXT("IA_Smart_RecipeMode")},
        {Build, TEXT("GridRight"), TEXT("IA_Smart_ScaleY"), 1},
        {Build, TEXT("GridLeft"), TEXT("IA_Smart_ScaleY"), -1},
        {Build, TEXT("GridUp"), TEXT("IA_Smart_ScaleZ"), 1},
        {Build, TEXT("GridDown"), TEXT("IA_Smart_ScaleZ"), -1},
        {Build, TEXT("CycleAxis"), TEXT("IA_Smart_CycleAxis")},
        {Build, TEXT("IncreaseValue"), TEXT("IA_Smart_IncreaseValue")},
        {Build, TEXT("DecreaseValue"), TEXT("IA_Smart_DecreaseValue")},
        {Build, TEXT("ToggleArrows"), TEXT("IA_Smart_ToggleArrows")},
        {Build, TEXT("ToggleSettings"), TEXT("IA_Smart_ToggleSettingsForm")},
        {Build, TEXT("Smart_Rotation_Mode"), TEXT("IA_Smart_Rotation_Mode")},
        {Session, TEXT("ToggleSmartSession"), TEXT("IA_Smart_ToggleSession")},
        {Layout, TEXT("Smart.EditLayout"), TEXT("IA_Smart_EditLayout")},
    };

    auto* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated input world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Controller = World->SpawnActor<APlayerController>();
    if (!TestNotNull(TEXT("Input controller"), Controller)) return false;
    auto* PlayerInput = NewObject<UEnhancedPlayerInput>(Controller);
    for (const FReleasedControl& Control : Released)
    {
        const FName SavedId(Control.SavedId);
        const FString Description = Control.Context->GetName() + TEXT(" saved binding ") + Control.SavedId;
        const FString ActionPath = FString::Printf(TEXT("/SmartFoundations/SmartFoundations/Input/Actions/%s.%s"),
            Control.Action, Control.Action);
        bool bFound = false;
        for (const FEnhancedActionKeyMapping& Row : Control.Context->GetMappings())
        {
            if (!Row.IsPlayerMappable() || Row.GetMappingName() != SavedId) continue;
            bFound = true;
            TestEqual(Description + TEXT(" action"), GetPathNameSafe(Row.Action.Get()), ActionPath);
            if (Control.Direction && !Row.Key.IsGamepadKey())
            {
                // Opposite buttons can share one action. Exercise the modifiers so switching
                // their saved IDs cannot quietly reverse someone's horizontal or vertical keys.
                FInputActionValue Press(1.0f);
                for (const UInputModifier* Modifier : Row.Modifiers)
                {
                    if (Modifier) Press = Modifier->ModifyRaw(PlayerInput, Press, 0.0f);
                }
                TestEqual(Description + TEXT(" signed press"), FMath::Sign(Press.Get<float>()), float(Control.Direction));
            }
        }
        TestTrue(Description + TEXT(" remains player-mappable"), bFound);
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFEffectiveControlLabelsTest, "SmartFoundations.Input.LocalizedControlLabels",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFEffectiveControlLabelsTest::RunTest(const FString& Parameters)
{
    FString Folder;
    if (!FPackageName::TryConvertLongPackageNameToFilename(
        FStringView(TEXT("/SmartFoundations/Localization/SmartFoundations")), Folder)) return false;
    FTextLocalizationResource German;
    if (!TestTrue(TEXT("Shipped German catalog loads"), German.LoadFromFile(Folder / TEXT("de/SmartFoundations.locres"), 0))) return false;
    auto CheckText = [&](const FString& Field, const FText& Text)
    {
        const FString Namespace = TextNamespaceUtil::StripPackageNamespace(FTextInspector::GetNamespace(Text).Get(FString()));
        const FString Key = FTextInspector::GetKey(Text).Get(FString());
        const FTextId Id(*Namespace, *Key);
        TestTrue(Field + TEXT(" resolves to a compiled label"), !Key.IsEmpty() && German.Entries.Contains(Id));
    };
    const auto* Layout = LoadObject<UFGInputMappingContext>(nullptr,
        TEXT("/SmartFoundations/SmartFoundations/Input/Contexts/MC_Smart_Layout.MC_Smart_Layout"));
    const UFGInputMappingContext* Contexts[] = {
        USFInputRegistry::GetSmartInputMappingContext(), USFInputRegistry::GetSmartSessionMappingContext(), Layout};
    for (const auto* Context : Contexts)
    {
        if (!TestNotNull(TEXT("Shipped remap context"), Context)) return false;
        CheckText(Context->GetName(), Context->mDisplayName);
        for (const auto& Mapping : Context->GetMappings())
        {
            if (!Mapping.IsPlayerMappable()) continue;
            // These accessors apply any context override, just as the Controls menu does.
            const FString Row = Mapping.GetMappingName().ToString();
            CheckText(Row + TEXT(" name"), Mapping.GetDisplayName());
            CheckText(Row + TEXT(" category"), Mapping.GetDisplayCategory());
        }
    }
    return true;
}
#endif
