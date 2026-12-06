// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#if WITH_DEV_AUTOMATION_TESTS
#include "Features/Walk/SFWalkService.h"
#include "Subsystem/SFSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Hologram/FGRailroadTrackHologram.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFWalkDetachedPreviewTest,
    "SmartFoundations.Walking.DetachedPreviewOwnership",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFWalkDetachedPreviewTest::RunTest(const FString& Parameters)
{
    auto* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
    auto* Smart = NewObject<USFSubsystem>(World);
    auto* Seed = World->SpawnActor<AFGRailroadTrackHologram>();
    auto* OtherSeed = World->SpawnActor<AFGRailroadTrackHologram>();
    auto* Origin = World->SpawnActor<AFGRailroadTrackHologram>();
    auto* Support = World->SpawnActor<AFGRailroadTrackHologram>();
    auto* Span = World->SpawnActor<AFGRailroadTrackHologram>();

    TArray<AFGHologram*> Seen;
    const auto Collect = [&Seen](AFGHologram* Preview)
    {
        Seen.Add(Preview);
        return true;
    };
    TestTrue(TEXT("A world without Walking completes an empty visit"), Smart->VisitDetachedBuildPreviews(Seed, Collect));
    TestTrue(TEXT("There are no detached previews before initialization"), Seen.IsEmpty());

    auto* Walk = NewObject<USFWalkService>(Smart);
    Smart->WalkService = Walk;
    Walk->SeedHologram = Seed;
    Walk->OriginHolograms.Add(Origin);
    auto& Segment = Walk->Segments.AddDefaulted_GetRef();
    Segment.Holograms.Add(Support);
    Segment.Spans.Add(Span);
    Smart->VisitDetachedBuildPreviews(Seed, Collect);
    TestTrue(TEXT("An inactive producer contributes nothing"), Seen.IsEmpty());

    Walk->bActive = true;
    Smart->VisitDetachedBuildPreviews(OtherSeed, Collect);
    Smart->VisitDetachedBuildPreviews(nullptr, Collect);
    TestTrue(TEXT("An unrelated or absent root cannot see the route"), Seen.IsEmpty());
    TestTrue(TEXT("The active owner can visit the whole route"), Smart->VisitDetachedBuildPreviews(Seed, Collect));
    TestTrue(TEXT("The owner supplies origin, support and span in order"), Seen == TArray<AFGHologram*>({Origin, Support, Span}));
    Seen.Reset();
    const bool bCompleted = Smart->VisitDetachedBuildPreviews(Seed, [&Seen](AFGHologram* Preview)
    {
        Seen.Add(Preview);
        return Seen.Num() < 2;
    });
    TestFalse(TEXT("The observer can stop when its capture budget is reached"), bCompleted);
    TestTrue(TEXT("A stopped capture never visits the span"), Seen == TArray<AFGHologram*>({Origin, Support}));

    Walk->ExitWalk(false);
    Seen.Reset();
    Smart->VisitDetachedBuildPreviews(Seed, Collect);
    TestTrue(TEXT("Cancel withdraws the detached preview"), Seen.IsEmpty());
    TestTrue(TEXT("Cancel preserves the native build-gun seed"), IsValid(Seed));
    TestTrue(TEXT("Cancel preserves the unrelated root"), IsValid(OtherSeed));
    GEngine->DestroyWorldContext(World);
    World->DestroyWorld(false);
    return true;
}
#endif
