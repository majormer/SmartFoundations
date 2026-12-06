// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Buildables/FGBuildable.h"
#include "Data/SFBuildableSizeRegistry.h"
#include "Engine/Blueprint.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Features/Scaling/SFScalingFootprint.h"
#include "Hologram/FGFactoryHologram.h"
#include "Holograms/Core/SFScalingSpecExpansion.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Subsystem/SFPositionCalculator.h"
#include "Subsystem/SFSubsystem.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFUnprofiledFactoryPitch,
    "SmartFoundations.Scaling.UnprofiledFactoryPitch",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFUnprofiledFactoryPitch::RunTest(const FString& Parameters)
{
    // The released Industrial Evolution Mk.2 Assembler and Refinery inherit their
    // vanilla parent's clearance. A transient child exercises that same unprofiled path.
    UClass* Assembler = LoadClass<AFGBuildable>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/AssemblerMk1/Build_AssemblerMk1.Build_AssemblerMk1_C"));
    UClass* Refinery = LoadClass<AFGBuildable>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/OilRefinery/Build_OilRefinery.Build_OilRefinery_C"));
    UClass* Coal = LoadClass<AFGBuildable>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/GeneratorCoal/Build_GeneratorCoal.Build_GeneratorCoal_C"));
    if (!TestNotNull(TEXT("Assembler parent"), Assembler) || !TestNotNull(TEXT("Refinery parent"), Refinery)
        || !TestNotNull(TEXT("Coal generator parent"), Coal)) return false;

    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Scratch game world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    USFSubsystem* Smart = USFSubsystem::Get(World);
    FClassProperty* BuildProperty = FindFProperty<FClassProperty>(AFGHologram::StaticClass(), TEXT("mBuildClass"));
    if (!TestNotNull(TEXT("World owns Smart subsystem"), Smart) || !TestNotNull(TEXT("Hologram build class"), BuildProperty)) return false;

    auto MakeChild = [](UClass* Parent) -> UClass*
    {
        const FName Name = MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(),
            *FString::Printf(TEXT("TestUnprofiled_%s"), *Parent->GetName()));
        UBlueprint* Child = FKismetEditorUtilities::CreateBlueprint(Parent, GetTransientPackage(), Name, BPTYPE_Normal);
        return Child ? Child->GeneratedClass.Get() : nullptr;
    };
    UClass* Rectangular = MakeChild(Assembler);
    UClass* Wide = MakeChild(Refinery);
    UClass* Generator = MakeChild(Coal);
    if (!TestNotNull(TEXT("Transient rectangular class"), Rectangular) || !TestNotNull(TEXT("Transient wide class"), Wide)
        || !TestNotNull(TEXT("Transient generator class"), Generator)) return false;
    FSFPositionCalculator Calculator;
    for (UClass* BuildClass : {Assembler, Rectangular, Wide, Generator})
    {
        const bool bKnown = BuildClass == Assembler;
        TestEqual(TEXT("Only the vanilla control has a profile"), USFBuildableSizeRegistry::HasProfile(BuildClass), bKnown);
        FVector Measured;
        FString Source;
        if (!TestTrue(TEXT("Build class exposes physical dimensions"),
            USFBuildableSizeRegistry::GetSizeWithFallback(BuildClass, Measured, Source))) return false;
        if ((BuildClass == Wide || BuildClass == Generator)
            && !TestTrue(TEXT("Wide control exceeds the old 20 m ceiling"), Measured.Y > 2000.0)) return false;
        if (BuildClass == Rectangular && !TestTrue(TEXT("Rectangular control has distinct pitches"), !FMath::IsNearlyEqual(Measured.X, Measured.Y))) return false;
        // A remote parent has no cached preview. Supply the pitch captured by the published client.
        AFGFactoryHologram* RemoteParent = World->SpawnActor<AFGFactoryHologram>();
        if (!TestNotNull(TEXT("Independent construction parent"), RemoteParent)) return false;
        BuildProperty->SetObjectPropertyValue_InContainer(RemoteParent, BuildClass);
        const FVector OldPitch = USFBuildableSizeRegistry::GetDefaultSize();
        const FVector AuthorityPitch = SFScalingFootprint::MeasureUnprofiledFactory(RemoteParent).Get(OldPitch);
        TestTrue(TEXT("Independent factory measurement leaves registered classes to their existing policy"),
            AuthorityPitch.Equals(bKnown ? OldPitch : Measured, 0.1));
        RemoteParent->Destroy();
        auto CheckPose = [&](const FVector& Origin, float Yaw)
        {
            AFGFactoryHologram* Hologram = World->SpawnActor<AFGFactoryHologram>();
            if (!TestNotNull(TEXT("Factory hologram"), Hologram)) return false;
            BuildProperty->SetObjectPropertyValue_InContainer(Hologram, BuildClass);
            const FRotator Rotation(0, Yaw, 0);
            Hologram->SetActorLocationAndRotation(Origin, Rotation);
            Smart->RegisterActiveHologram(Hologram);
            FSFScalingSpec Spec;
            if (!TestTrue(TEXT("Capture construction specification"), SFScalingSpecExpansion::CaptureScalingSpec(Hologram, Spec))) return false;
            const FVector PreviewSize = Smart->GetCachedBuildingSize();
            const FString Label = FString::Printf(TEXT("%s at %s, %.0f degrees"), *BuildClass->GetName(), *Origin.ToCompactString(), Yaw);
            if (!bKnown)
                TestTrue(Label + TEXT(" preview retains the measured local pitch"), PreviewSize.Equals(Measured, 0.1));
            for (FIntVector Cell : {FIntVector(1,0,0), FIntVector(0,1,0)})
            {
                const FVector Preview = Calculator.CalculateChildPosition(Cell.X, Cell.Y, Cell.Z, Origin, Rotation, PreviewSize, Spec.Counters);
                const FVector Placement = Calculator.CalculateChildPosition(Cell.X, Cell.Y, Cell.Z, Origin, Rotation, Spec.ItemSize, Spec.Counters);
                TestTrue(Label + TEXT(" construction position matches the preview ") + Cell.ToString(),
                    Preview.Equals(Placement, 0.1));
            }
            Smart->UnregisterActiveHologram(Hologram);
            Hologram->Destroy();
            return true;
        };
        for (float Yaw : {0.f, 90.f, 180.f, 270.f, 37.f})
        {
            if (!CheckPose(FVector(2400, -5600, 0), Yaw) || !CheckPose(FVector(2361.25, -5380.5, 148.75), Yaw)) return false;
        }
    }
    return true;
}
#endif
