// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Features/Arrows/SFArrowModule_StaticMesh.h"
#include "Hologram/FGHologram.h"
#include "Misc/AutomationTest.h"
#include "Subsystem/SFSubsystem.h"
#include "Tests/SFBuildHintTestFixture.h"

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

    FSFBuildHintTestFixture Hints;
    if (!Hints.Open(Test, Smart)) return;
    const auto Keys = Hints.ReadKeys();
    Test.TestTrue(TEXT("Water Extend HUD preserves the existing row"), Keys.Contains(TEXT("NativeRow")));
    Test.TestTrue(TEXT("Water Extend HUD offers scale X"), Keys.Contains(TEXT("Hint_ScaleX")));
    Test.TestTrue(TEXT("Water Extend HUD offers scale Y"), Keys.Contains(TEXT("Hint_ScaleY")));
    Test.TestFalse(TEXT("Water Extend HUD omits scale Z"), Keys.Contains(TEXT("Hint_ScaleZ")));
}
#endif
