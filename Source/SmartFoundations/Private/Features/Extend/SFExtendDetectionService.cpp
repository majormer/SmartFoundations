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
#include "UObject/TopLevelAssetPath.h"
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

namespace
{
    bool MatchesHologramBuildClass(const AFGBuildable* Building, const AFGHologram* Hologram)
    {
        return IsValid(Building) && IsValid(Hologram) && Hologram->GetBuildClass()
            && Building->IsA(Hologram->GetBuildClass());
    }
}

bool USFExtendDetectionService::SupportsSource(const AFGBuildable* Building)
{
    if (!IsValid(Building)) return false;
    if (Building->IsA<AFGBuildableResourceExtractorBase>())
        return ASFWaterPumpChildHologram::IsVanillaWaterExtractor(Building->GetClass());
    if (Building->IsA<AFGBuildableManufacturer>() || Building->IsA<AFGBuildableGenerator>()) return true;

    // The shipped Gift Tree is a simple producer. Its exception belongs to this asset alone.
    static const FTopLevelAssetPath GiftTree(TEXT("/Game/FactoryGame/Buildable/Factory/Holiday/Build_TreeGiftProducer/Build_TreeGiftProducer.Build_TreeGiftProducer_C"));
    return FTopLevelAssetPath(Building->GetClass()) == GiftTree;
}

ESFExtendSourceMatch USFExtendDetectionService::MatchSource(const AFGBuildable* Building, const AFGHologram* Hologram)
{
    if (!MatchesHologramBuildClass(Building, Hologram)) return ESFExtendSourceMatch::WrongBuildClass;
    return SupportsSource(Building) ? ESFExtendSourceMatch::Eligible : ESFExtendSourceMatch::IneligibleBuilding;
}

bool USFExtendDetectionService::IsValidExtendTarget(AFGBuildable* Building) const
{
    return SupportsSource(Building);
}

bool USFExtendDetectionService::DoesTypeMatch(AFGBuildable* Building, AFGHologram* Hologram) const
{
    return MatchesHologramBuildClass(Building, Hologram);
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
