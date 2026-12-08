// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Blueprint/UserWidget.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Services/SFHintBarService.h"
#include "Subsystem/SFSubsystem.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

class FSFBuildHintTestFixture
{
public:
    bool Open(FAutomationTestBase& Test, USFSubsystem* Smart)
    {
        auto* Class = LoadClass<UUserWidget>(nullptr,
            TEXT("/Game/FactoryGame/Interface/UI/InGame/BuildMenu/Widget_BuildMode.Widget_BuildMode_C"));
        if (!Test.TestNotNull(TEXT("Vanilla build-mode hint widget"), Class)) return false;
        // The service discovers the active vanilla HUD globally.
        for (TObjectIterator<UUserWidget> It; It; ++It)
        {
            if (IsValid(*It) && It->IsA(Class) && It->GetName().StartsWith(TEXT("Widget_BuildMode")) && !It->IsTemplate())
            {
                Test.AddError(FString::Printf(TEXT("A build-mode HUD is already active: %s"), *It->GetPathName()));
                return false;
            }
        }
        Hud = NewObject<UUserWidget>(Smart->GetWorld(), Class, TEXT("Widget_BuildMode_SmartHintTest"));
        Hud->Initialize();
        RowsProperty = FindFProperty<FArrayProperty>(Class, TEXT("mCachedKeybinds"));
        auto* RowType = RowsProperty ? CastField<FStructProperty>(RowsProperty->Inner) : nullptr;
        if (!Test.TestNotNull(TEXT("Authored hint row type"), RowType)) return false;
        for (TFieldIterator<FTextProperty> It(RowType->Struct); It; ++It)
            if (It->GetName().StartsWith(TEXT("Action_"))) Action = *It;
        if (!Test.TestNotNull(TEXT("Authored hint action field"), Action)) return false;
        FScriptArrayHelper Rows(RowsProperty, RowsProperty->ContainerPtrToValuePtr<void>(Hud));
        // The fixture needs a stable identity for the vanilla row without adding mock text to player catalogs.
        const FText NativeRow = FText::ChangeKey(TEXT("WaterExtendTest"), TEXT("NativeRow"),
            FText::FromString(TEXT("Existing build control")));
        Action->SetPropertyValue_InContainer(Rows.GetRawPtr(Rows.AddValue()), NativeRow);
        Hints = NewObject<USFHintBarService>(Smart);
        Hints->Initialize(Smart);
        return true;
    }

    TSet<FString> ReadKeys() const
    {
        Hints->OnHologramRegistered();
        FScriptArrayHelper Rows(RowsProperty, RowsProperty->ContainerPtrToValuePtr<void>(Hud));
        TSet<FString> Keys;
        for (int32 Index = 0; Index < Rows.Num(); ++Index)
        {
            const FText Text = Action->GetPropertyValue_InContainer(Rows.GetRawPtr(Index));
            const auto Key = FTextInspector::GetKey(Text);
            if (Key.IsSet()) Keys.Add(Key.GetValue());
        }
        return Keys;
    }

    ~FSFBuildHintTestFixture()
    {
        if (Hints) Hints->Shutdown();
        if (Hud)
        {
            const FName RetiredName = MakeUniqueObjectName(GetTransientPackage(), Hud->GetClass(), TEXT("RetiredSmartHintTest"));
            Hud->Rename(*RetiredName.ToString(), GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
            Hud->MarkAsGarbage();
        }
    }

private:
    UUserWidget* Hud = nullptr;
    USFHintBarService* Hints = nullptr;
    FArrayProperty* RowsProperty = nullptr;
    FTextProperty* Action = nullptr;
};
#endif
