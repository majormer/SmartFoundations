// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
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
            // Value on the native archetype is the constructor default. The loaded asset
            // holds the authored reset value, including SML's migration of older defaults.
            if (const auto* Bool = Cast<UConfigPropertyBool>(Property))
                TestEqual(Path + TEXT(" default"), Bool->DefaultValue, CastChecked<UConfigPropertyBool>(Leaf.Value)->Value);
            else if (const auto* Integer = Cast<UConfigPropertyInteger>(Property))
                TestEqual(Path + TEXT(" default"), Integer->DefaultValue, CastChecked<UConfigPropertyInteger>(Leaf.Value)->Value);
            else if (const auto* Float = Cast<UConfigPropertyFloat>(Property))
                TestEqual(Path + TEXT(" default"), Float->DefaultValue, CastChecked<UConfigPropertyFloat>(Leaf.Value)->Value);
            else
                AddError(Path + TEXT(": add default comparison for this setting type"));
        }
    }
    return !HasAnyErrors();
}
#endif
