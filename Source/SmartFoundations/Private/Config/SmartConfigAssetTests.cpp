// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Config/Smart_ConfigStruct.h"
#include "Config/SmartFoundationsModConfiguration.h"
#include "Configuration/Properties/ConfigPropertyBool.h"
#include "Configuration/Properties/ConfigPropertyFloat.h"
#include "Configuration/Properties/ConfigPropertyInteger.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFConfigAssetParity, "SmartFoundations.Config.AssetParity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFConfigAssetParity::RunTest(const FString& Parameters)
{
    const auto* Class = LoadClass<USmartFoundationsModConfiguration>(nullptr,
        TEXT("/SmartFoundations/SmartFoundations/Config/Smart_Config.Smart_Config_C"));
    if (!TestNotNull(TEXT("Load the Mod Settings Blueprint"), Class)) return false;
    const auto* Asset = Class->GetDefaultObject<USmartFoundationsModConfiguration>();
    const auto* Native = GetDefault<USmartFoundationsModConfiguration>();
    if (!TestNotNull(TEXT("Blueprint root section"), Asset->RootSection.Get())) return false;

    const auto& NativeSections = Native->RootSection->SectionProperties;
    const auto& AssetSections = Asset->RootSection->SectionProperties;
    TestEqual(TEXT("Same section count"), AssetSections.Num(), NativeSections.Num());
    for (const auto& Section : NativeSections)
    {
        const auto* Expected = CastChecked<UConfigPropertySection>(Section.Value);
        const auto* Actual = Cast<UConfigPropertySection>(AssetSections.FindRef(Section.Key));
        if (!TestNotNull(Section.Key, Actual)) continue;
        TestEqual(Section.Key + TEXT(" leaf count"), Actual->SectionProperties.Num(), Expected->SectionProperties.Num());
        for (const auto& Leaf : Expected->SectionProperties)
        {
            const FString Path = Section.Key + TEXT(".") + Leaf.Key;
            const auto* Property = Actual->SectionProperties.FindRef(Leaf.Key).Get();
            if (!TestNotNull(Path, Property)) continue;
            if (!TestTrue(Path + TEXT(" value type"), Property->IsA(Leaf.Value->GetClass()))) continue;
            TestTrue(Path + TEXT(" settings widget"),
                Property->GetClass()->IsFunctionImplementedInScript(GET_FUNCTION_NAME_CHECKED(UConfigProperty, CreateEditorWidget)));
            // Compare reset values, including SML's migration of older Blueprint defaults.
            if (const auto* Bool = Cast<UConfigPropertyBool>(Property))
                TestEqual(Path + TEXT(" default"), Bool->DefaultValue, CastChecked<UConfigPropertyBool>(Leaf.Value)->DefaultValue);
            else if (const auto* Integer = Cast<UConfigPropertyInteger>(Property))
                TestEqual(Path + TEXT(" default"), Integer->DefaultValue, CastChecked<UConfigPropertyInteger>(Leaf.Value)->DefaultValue);
            else if (const auto* Float = Cast<UConfigPropertyFloat>(Property))
                TestEqual(Path + TEXT(" default"), Float->DefaultValue, CastChecked<UConfigPropertyFloat>(Leaf.Value)->DefaultValue);
            else
                AddError(Path + TEXT(": add default comparison for this setting type"));
        }
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFConfigShippedFallbacks, "SmartFoundations.Config.ShippedFallbacks",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFConfigShippedFallbacks::RunTest(const FString& Parameters)
{
    // #661: both published 35.1.7 Windows packages ship these three defaults.
    const FSmart_ConfigStruct BeforeInitialization{};
    const auto WithoutManager = FSmart_ConfigStruct::GetActiveConfig(nullptr);
    for (const auto* Snapshot : { &BeforeInitialization, &WithoutManager })
    {
        TestTrue(TEXT("Stackable belt auto-connect enabled"), Snapshot->bStackableBeltEnabled);
        TestEqual(TEXT("One power connection reserved"), Snapshot->PowerConnectReserved, 1);
        TestTrue(TEXT("Extend power enabled"), Snapshot->bExtendPowerEnabled);
    }
    FSmart_ConfigStruct_Sections PlayerSettings{};
    PlayerSettings.BeltAutoConnect.bStackableBeltEnabled = false;
    PlayerSettings.PowerAutoConnect.PowerConnectReserved = 3;
    PlayerSettings.BuildingBehavior.bExtendPowerEnabled = false;
    const auto Applied = FSmart_ConfigStruct::FromSections(PlayerSettings);
    TestFalse(TEXT("Explicit stackable belt preference wins"), Applied.bStackableBeltEnabled);
    TestEqual(TEXT("Explicit reserved capacity wins"), Applied.PowerConnectReserved, 3);
    TestFalse(TEXT("Explicit Extend power preference wins"), Applied.bExtendPowerEnabled);
    return !HasAnyErrors();
}
#endif
