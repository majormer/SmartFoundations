// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Buildables/FGBuildablePassthrough.h"
#include "Buildables/FGBuildablePipeline.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Features/AutoConnect/SFAutoConnectService.h"
#include "FGPipeConnectionComponent.h"
#include "Holograms/Logistics/SFPipelineJunctionChildHologram.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeExit.h"
#include "SmartFoundations.h"
#include "Subsystem/SFSubsystem.h"
#include "TimerManager.h"
#include "UObject/UnrealType.h"

namespace
{
    AFGBuildablePipeline* MakePipe(UWorld* World, const FVector& Start, const FVector& End, FName Name = NAME_None)
    {
        FActorSpawnParameters Spawn;
        Spawn.Name = Name;
        auto* Pipe = World->SpawnActor<AFGBuildablePipeline>(Spawn);
        if (!Pipe) return nullptr;
        // The Editor SDK creates both native components, but its cache population is stubbed.
        auto* Ports = FindFProperty<FArrayProperty>(Pipe->GetClass(), TEXT("mPipeConnections"));
        if (!Ports) return nullptr;
        FScriptArrayHelper Array(Ports, Ports->ContainerPtrToValuePtr<void>(Pipe));
        Array.Resize(2);
        auto* Entry = CastFieldChecked<FObjectPropertyBase>(Ports->Inner);
        for (int32 Index = 0; Index < 2; ++Index)
        {
            auto* Connection = Index == 0 ? Pipe->GetConnection0() : Pipe->GetConnection1();
            Connection->SetMobility(EComponentMobility::Movable);
            Connection->SetWorldLocation(Index == 0 ? Start : End);
            Entry->SetObjectPropertyValue(Array.GetRawPtr(Index), Connection);
        }
        return Pipe;
    }

    AFGBuildable* MakeTarget(UWorld* World, const FVector& Location, bool bFloorHole)
    {
        AFGBuildable* Actor = bFloorHole ? static_cast<AFGBuildable*>(World->SpawnActor<AFGBuildablePassthrough>())
            : static_cast<AFGBuildable*>(World->SpawnActor<AFGBuildablePipeline>());
        if (!Actor) return nullptr;
        auto* Port = NewObject<UFGPipeConnectionComponent>(Actor, TEXT("TestPort"));
        Actor->AddInstanceComponent(Port);
        Port->RegisterComponent();
        Port->SetWorldLocation(Location);
        return Actor;
    }

    TArray<FString> TickWiring(UWorld* World)
    {
        // The Editor SDK's virtual SetConnection has an empty body. Observe the real selected
        // peer immediately after each call; this cannot establish a lasting network or fluid flow.
        FStringOutputDevice Trace;
        Trace.SetAutoEmitLineTerminator(true);
        const auto Prior = LogSmartFoundations.GetVerbosity();
        GLog->FlushThreadedLogs();
        GLog->AddOutputDevice(&Trace);
        LogSmartFoundations.SetVerbosity(ELogVerbosity::VeryVerbose);
        World->GetTimerManager().Tick(0.1f);
        LogSmartFoundations.SetVerbosity(Prior);
        GLog->FlushThreadedLogs();
        GLog->RemoveOutputDevice(&Trace);
        TArray<FString> Lines;
        Trace.ParseIntoArrayLines(Lines);
        return Lines;
    }

    int32 CountAttempts(const TArray<FString>& Lines, AFGBuildablePipeline* Pipe, int32 End, AFGBuildable* Target)
    {
        const FString SourceName = FString::Printf(TEXT("Wired %s.Conn%d "), *Pipe->GetName(), End);
        return Lines.FilterByPredicate([&](const FString& Line)
        {
            return Line.Contains(SourceName) && Line.Contains(Target->GetName() + TEXT(".TestPort"));
        }).Num();
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFDeferredPipeWiringTest, "SmartFoundations.AutoConnect.DeferredPipeWiring",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFDeferredPipeWiringTest::RunTest(const FString& Parameters)
{
    for (const double Yaw : {0., 90., 180., 270., 37.})
    {
        auto* A = UWorld::CreateWorld(EWorldType::EditorPreview, false);
        auto* B = UWorld::CreateWorld(EWorldType::EditorPreview, false);
        GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(A);
        GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(B);
        ON_SCOPE_EXIT {
            GEngine->DestroyWorldContext(B); B->DestroyWorld(false);
            GEngine->DestroyWorldContext(A); A->DestroyWorld(false);
        };
        const FTransform Frame(FRotator(0, Yaw, 0), Yaw == 37. ? FVector(917, -1253, 239) : FVector(800, -1200, 400));
        auto Pos = [&](double X, double Y, double Z) { return Frame.TransformPosition(FVector(X, Y, Z)); };
        auto* SmartA = NewObject<USFSubsystem>(A);
        auto* SmartB = NewObject<USFSubsystem>(B);
        auto* Active = FindFProperty<FWeakObjectProperty>(USFSubsystem::StaticClass(), TEXT("ActiveHologram"));
        auto* Service = FindFProperty<FObjectProperty>(USFSubsystem::StaticClass(), TEXT("AutoConnectService"));
        if (!TestNotNull(TEXT("Active hologram property"), Active) || !TestNotNull(TEXT("Auto-Connect service property"), Service)) return false;
        Active->SetObjectPropertyValue_InContainer(SmartA, A->SpawnActor<ASFPipelineJunctionChildHologram>());
        Service->SetObjectPropertyValue_InContainer(SmartA, NewObject<USFAutoConnectService>(SmartA));

        auto* Explicit = MakePipe(A, Pos(0, 0, 0), Pos(800, 0, 0));
        auto* TagOnly = MakePipe(A, Pos(0, 1600, 0), Pos(800, 1600, 0));
        auto* OffAxis = MakePipe(A, Pos(0, 3200, 0), Pos(800, 3200, 0));
        auto* OtherWorld = MakePipe(B, Pos(0, 0, 0), Pos(800, 0, 0), TEXT("PipeInSecondWorld"));
        if (!TestTrue(TEXT("All four pipes have native cached endpoints"), Explicit && TagOnly && OffAxis && OtherWorld)) return false;
        auto* ExplicitFloor = MakeTarget(A, Pos(0, 0, -200), true);
        auto* ExplicitOrdinary = MakeTarget(A, Pos(850, 0, 0), false);
        auto* TaggedFloor = MakeTarget(A, Pos(0, 1600, -200), true);
        auto* TaggedOrdinary = MakeTarget(A, Pos(850, 1600, 0), false);
        auto* OffAxisFloor = MakeTarget(A, Pos(20, 3200, -200), true);
        auto* FarOrdinary = MakeTarget(A, Pos(800, 3200, -200), false);
        auto* BFloor = MakeTarget(B, Pos(0, 0, -200), true);
        auto* BOrdinary = MakeTarget(B, Pos(850, 0, 0), false);
        if (!TestTrue(TEXT("Native target actors exist in each world"), ExplicitFloor && ExplicitOrdinary
            && TaggedFloor && TaggedOrdinary && OffAxisFloor && FarOrdinary && BFloor && BOrdinary)) return false;
        SmartA->RegisterPipeForDeferredWiring(Explicit);
        SmartA->RegisterPipeForDeferredWiring(Explicit);
        TagOnly->Tags.Add(TEXT("SF_PipeAutoConnectChild"));
        SmartA->OnActorSpawned(TagOnly);
        SmartA->RegisterPipeForDeferredWiring(OffAxis);
        SmartB->RegisterPipeForDeferredWiring(OtherWorld);

        const auto ATick = TickWiring(A);
        const auto BTick = TickWiring(B);
        const FString Pose = FString::Printf(TEXT("yaw %.0f "), Yaw);
        TestEqual(Pose + TEXT("repeated explicit registration wires the floor hole once"),
            CountAttempts(ATick, Explicit, 0, ExplicitFloor), 1);
        TestEqual(Pose + TEXT("repeated explicit registration wires the regular peer once"),
            CountAttempts(ATick, Explicit, 1, ExplicitOrdinary), 1);
        TestEqual(Pose + TEXT("tagged spawn resolves the same floor-hole gap"),
            CountAttempts(ATick, TagOnly, 0, TaggedFloor), 1);
        TestEqual(Pose + TEXT("tagged spawn resolves an ordinary nearby port"),
            CountAttempts(ATick, TagOnly, 1, TaggedOrdinary), 1);
        TestEqual(Pose + TEXT("vertically offset floor hole requires planar alignment"),
            CountAttempts(ATick, OffAxis, 0, OffAxisFloor), 0);
        TestEqual(Pose + TEXT("ordinary ports cannot use the floor-hole allowance"),
            CountAttempts(ATick, OffAxis, 1, FarOrdinary), 0);
        TestEqual(Pose + TEXT("second world processes its own pending floor hole"),
            CountAttempts(BTick, OtherWorld, 0, BFloor), 1);
        TestEqual(Pose + TEXT("second world processes its own regular peer"),
            CountAttempts(BTick, OtherWorld, 1, BOrdinary), 1);
    }
    return true;
}
#endif
