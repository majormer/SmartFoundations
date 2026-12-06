// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Features/Extend/SFExtendDetectionService.h"
#include "Features/Extend/SFExtendDirections.h"
#include "Features/Extend/SFExtendService.h"
#include "Holograms/Logistics/SFWaterPumpChildHologram.h"
#include "SmartFoundations.h"  // For LogSmartExtend
#include "Subsystem/SFSubsystem.h"
#include "Buildables/FGBuildable.h"
#include "Buildables/FGBuildableFactory.h"
#include "FGFactoryConnectionComponent.h"
#include "FGPipeConnectionComponent.h"
#include "Hologram/FGHologram.h"
#include "Equipment/FGBuildGun.h"
#include "Equipment/FGBuildGunBuild.h"
#include "FGCharacterPlayer.h"
#include "Kismet/GameplayStatics.h"
#include "Buildables/FGBuildableGenerator.h"
#include "Buildables/FGBuildableResourceExtractorBase.h"
#include "Buildables/FGBuildableWaterPump.h"
#include "Buildables/FGBuildableManufacturer.h"

USFExtendDetectionService::USFExtendDetectionService()
{
}

void USFExtendDetectionService::Initialize(USFSubsystem* InSubsystem)
{
    Subsystem = InSubsystem;
    UE_LOG(LogSmartExtend, VeryVerbose, TEXT("SFExtendDetectionService initialized"));
}

void USFExtendDetectionService::Shutdown()
{
    Subsystem.Reset();
    UE_LOG(LogSmartExtend, VeryVerbose, TEXT("SFExtendDetectionService shutdown"));
}

// ==================== Target Detection ====================

bool USFExtendDetectionService::IsValidExtendTarget(AFGBuildable* Building) const
{
    if (!IsValid(Building))
    {
        return false;
    }

    // EXCEPTION: Allow FICSMAS Gift Trees (Build_TreeGiftProducer_C)
    // Check this FIRST to ensure it passes regardless of class hierarchy
    if (Building->GetName().Contains(TEXT("TreeGiftProducer")))
    {
         return true;
    }

    // Reject node-bound extractors; vanilla Water Extractors use destination validation.
    // Water Extractors alone use the per-destination water contract below.
    if (ASFWaterPumpChildHologram::IsVanillaWaterExtractor(Building->GetClass())) return true;

    if (Building->IsA(AFGBuildableResourceExtractorBase::StaticClass()))
    {
        return false;
    }

    // Allow power generators/plants (these often have power connections, not belt/pipe connectors)
    if (Building->IsA(AFGBuildableGenerator::StaticClass()))
    {
        return true;
    }

    // Must be a factory building (production machine).
    // NOTE: Intentionally excludes logistics (splitters/mergers/belts/pipes) as EXTEND targets.
    return Building->IsA(AFGBuildableManufacturer::StaticClass());
}

bool USFExtendDetectionService::DoesTypeMatch(AFGBuildable* Building, AFGHologram* Hologram) const
{
    if (!IsValid(Building) || !IsValid(Hologram))
    {
        return false;
    }

    UClass* HologramBuildClass = Hologram->GetBuildClass();
    if (!HologramBuildClass)
    {
        return false;
    }

    return Building->IsA(HologramBuildClass);
}

// ==================== Direction Management ====================

void USFExtendDetectionService::CycleExtendDirection(int32 Delta)
{
    // Only two directions, so any non-zero delta toggles
    if (Delta != 0)
    {
        CurrentDirection = (CurrentDirection == ESFExtendDirection::Right) 
            ? ESFExtendDirection::Left 
            : ESFExtendDirection::Right;
        
        UE_LOG(LogSmartExtend, VeryVerbose, TEXT("🔄 EXTEND: Direction cycled to %s"),
            CurrentDirection == ESFExtendDirection::Right ? TEXT("Right") : TEXT("Left"));
    }
}

FVector USFExtendDetectionService::GetDirectionOffset(const FVector& BuildingSize, const FRotator& BuildingRotation) const
{
    return GetDirectionOffsetForDirection(CurrentDirection, BuildingSize, BuildingRotation);
}

FVector USFExtendDetectionService::GetDirectionOffsetForDirection(ESFExtendDirection Direction, const FVector& BuildingSize, const FRotator& BuildingRotation) const
{
    return SFExtendDirections::Offset(Direction, BuildingSize, BuildingRotation);
}

bool USFExtendDetectionService::IsDirectionValid(ESFExtendDirection Direction, AFGBuildable* TargetBuilding) const
{
    return SFExtendDirections::IsOpen(Direction, TargetBuilding, GetTypedOuter<USFExtendService>());
}

TArray<ESFExtendDirection> USFExtendDetectionService::GetValidDirections(AFGBuildable* TargetBuilding) const
{
    return SFExtendDirections::OpenSides(TargetBuilding, GetTypedOuter<USFExtendService>());
}

bool USFExtendDetectionService::AutoSelectValidDirection(AFGBuildable* TargetBuilding)
{
    TArray<ESFExtendDirection> ValidDirs = GetValidDirections(TargetBuilding);
    
    if (ValidDirs.Num() == 0)
    {
        return false;
    }

    // If current direction is valid, keep it
    if (ValidDirs.Contains(CurrentDirection))
    {
        return true;
    }

    // Otherwise, switch to first valid direction
    CurrentDirection = ValidDirs[0];
    UE_LOG(LogSmartExtend, VeryVerbose, TEXT("🔄 EXTEND: Auto-selected direction %s (other side blocked)"),
        CurrentDirection == ESFExtendDirection::Right ? TEXT("Right") : TEXT("Left"));
    
    return true;
}

// ==================== Build Gun Access ====================

AFGBuildGun* USFExtendDetectionService::GetPlayerBuildGun() const
{
    if (!Subsystem.IsValid())
    {
        return nullptr;
    }

    UWorld* World = Subsystem->GetWorld();
    if (!World)
    {
        return nullptr;
    }

    // Get the local player controller
    APlayerController* PC = UGameplayStatics::GetPlayerController(World, 0);
    if (!PC)
    {
        return nullptr;
    }

    AFGCharacterPlayer* Character = Cast<AFGCharacterPlayer>(PC->GetPawn());
    if (!Character)
    {
        return nullptr;
    }

    return Character->GetBuildGun();
}

UFGBuildGunStateBuild* USFExtendDetectionService::GetBuildGunBuildState(AFGBuildGun* BuildGun) const
{
    if (!BuildGun)
    {
        return nullptr;
    }

    return Cast<UFGBuildGunStateBuild>(BuildGun->GetCurrentState());
}
