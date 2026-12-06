// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Features/Arrows/SFArrowModule_StaticMesh.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "TimerManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFArrowDeferredDetachTest, "SmartFoundations.Arrows.DeferredDetach",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFArrowDeferredDetachTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    FSFArrowModule_StaticMesh Arrows;
    // Initialize normally schedules an async asset load. Hold that input unavailable
    // to exercise the genuine deferred path regardless of cached meshes or NullRHI.
    Arrows.bInitialized = true;
    for (int32 Index = 0; Index < 2; ++Index)
    {
        AActor* Owner = World->SpawnActor<AActor>();
        if (!TestNotNull(TEXT("Preview owner"), Owner)) return false;
        USceneComponent* Target = NewObject<USceneComponent>(Owner);
        Owner->SetRootComponent(Target);
        Target->RegisterComponent();
        Arrows.AttachToHologram(Target);
        const FTimerHandle Timeout = Arrows.DeferredAttachTimerHandle;
        TestTrue(TEXT("Unready geometry defers this target"), Arrows.PendingAttachTarget.Get() == Target);
        TestTrue(TEXT("Target owns a timeout"), World->GetTimerManager().TimerExists(Timeout));
        Arrows.DetachFromHologram();
        TestFalse(TEXT("Detach discards the pending owner"), Arrows.PendingAttachTarget.IsValid());
        TestFalse(TEXT("Detach cancels its original timeout"), World->GetTimerManager().TimerExists(Timeout));
        Arrows.CompleteDeferredAttachment();
        TestFalse(TEXT("Late completion leaves the old target detached"), Arrows.IsAttachedToHologram());
    }
    Arrows.Cleanup();
    TestFalse(TEXT("Teardown clears any outstanding target"), Arrows.PendingAttachTarget.IsValid());
    return true;
}
#endif
