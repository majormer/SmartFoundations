// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Blueprint/UserWidget.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Features/Arrows/SFArrowModule_StaticMesh.h"
#include "Hologram/FGHologram.h"
#include "Misc/AutomationTest.h"
#include "Services/SFHintBarService.h"
#include "Subsystem/SFSubsystem.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

void VerifyWaterExtractorExtendDisplays(FAutomationTestBase& Test, USFSubsystem* Smart)
{
    auto* Preview = Smart->GetActiveHologram();
    if (!Test.TestNotNull(TEXT("Water Extend preview for feedback"), Preview)
        || !Test.TestTrue(TEXT("Live Extend for feedback"), Smart->IsExtendModeActive())) return;
    UWorld* World = Preview->GetWorld();
    {
        // Read visibility on the actual components written by UpdateArrows. Mesh
        // streaming and rendering are independent of these flags under null RHI.
        FSFArrowModule_StaticMesh Arrows;
        auto* Owner = World->SpawnActor<AActor>();
        if (!Test.TestNotNull(TEXT("Isolated arrow owner"), Owner)
            || !Test.TestTrue(TEXT("Initialize arrow components"), Arrows.Initialize(World, Owner, Smart))) return;
        Arrows.UpdateArrows(World, Preview->GetActorTransform(), ELastAxisInput::None, true);
        for (const TCHAR* Part : {TEXT("Arrow"), TEXT("Shaft"), TEXT("Label")})
        {
            for (const TCHAR* Axis : {TEXT("X"), TEXT("Y"), TEXT("Z")})
            {
                const FString Name = FString::Printf(TEXT("Smart%s%s"), Part, Axis);
                auto* Component = FindObjectFast<USceneComponent>(Owner, FName(*Name));
                if (Test.TestNotNull(Name, Component))
                    Test.TestEqual(FString::Printf(TEXT("Water Extend %s visibility"), *Name),
                        Component->IsVisible(), FCString::Strcmp(Axis, TEXT("Z")) != 0);
            }
        }
    }

    UClass* Class = LoadClass<UUserWidget>(nullptr,
        TEXT("/Game/FactoryGame/Interface/UI/InGame/BuildMenu/Widget_BuildMode.Widget_BuildMode_C"));
    if (!Test.TestNotNull(TEXT("Vanilla build-mode hint widget"), Class)) return;
    // The service discovers the live HUD globally. Protect a user's open PIE HUD
    // when someone runs this automation outside the private Editor fixture.
    for (TObjectIterator<UUserWidget> It; It; ++It)
    {
        if (It->IsA(Class) && It->GetName().StartsWith(TEXT("Widget_BuildMode")) && !It->IsTemplate())
        {
            Test.AddError(TEXT("Run Water Extractor hint verification in an Editor without an active build-mode HUD."));
            return;
        }
    }
    auto* Hud = NewObject<UUserWidget>(World, Class, TEXT("Widget_BuildMode_WaterExtendTest"));
    Hud->Initialize();
    auto* RowsProperty = FindFProperty<FArrayProperty>(Class, TEXT("mCachedKeybinds"));
    auto* RowType = RowsProperty ? CastField<FStructProperty>(RowsProperty->Inner) : nullptr;
    if (!Test.TestNotNull(TEXT("Authored hint row type"), RowType)) return;
    FTextProperty* Action = nullptr;
    for (TFieldIterator<FTextProperty> It(RowType->Struct); It; ++It)
        if (It->GetName().StartsWith(TEXT("Action_"))) Action = *It;
    if (!Test.TestNotNull(TEXT("Authored hint action field"), Action)) return;

    // Vanilla populates its own rows first. Give the transient widget that same
    // discovery priority over designer archetypes and verify the row survives.
    FScriptArrayHelper Rows(RowsProperty, RowsProperty->ContainerPtrToValuePtr<void>(Hud));
    const FText NativeRow = NSLOCTEXT("WaterExtendTest", "NativeRow", "Existing build control");
    Action->SetPropertyValue_InContainer(Rows.GetRawPtr(Rows.AddValue()), NativeRow);
    auto* Hints = NewObject<USFHintBarService>(Smart);
    Hints->Initialize(Smart);
    Hints->OnHologramRegistered();
    TSet<FString> Keys;
    for (int32 Index = 0; Index < Rows.Num(); ++Index)
    {
        const FText& Text = Action->GetPropertyValue_InContainer(Rows.GetRawPtr(Index));
        const TOptional<FString> Key = FTextInspector::GetKey(Text);
        if (Key.IsSet()) Keys.Add(Key.GetValue());
    }
    Hints->Shutdown();
    Hud->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
    Hud->MarkAsGarbage();
    Test.TestTrue(TEXT("Water Extend HUD preserves the existing row"), Keys.Contains(TEXT("NativeRow")));
    Test.TestTrue(TEXT("Water Extend HUD offers scale X"), Keys.Contains(TEXT("Hint_ScaleX")));
    Test.TestTrue(TEXT("Water Extend HUD offers scale Y"), Keys.Contains(TEXT("Hint_ScaleY")));
    Test.TestFalse(TEXT("Water Extend HUD omits scale Z"), Keys.Contains(TEXT("Hint_ScaleZ")));
}
#endif
