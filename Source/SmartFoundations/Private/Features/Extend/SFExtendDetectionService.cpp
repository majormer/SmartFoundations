// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Features/Extend/SFExtendDetectionService.h"
#include "Holograms/Logistics/SFWaterPumpChildHologram.h"
#include "Engine/OverlapResult.h"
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
#include "Data/SFBuildableSizeRegistry.h"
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
    // Get the right vector of the building (perpendicular to forward)
    FVector RightVector = BuildingRotation.RotateVector(FVector::RightVector);
    
    // Use Y dimension (width) for perpendicular offset
    float OffsetDistance = BuildingSize.Y;
    
    // Apply direction
    if (Direction == ESFExtendDirection::Left)
    {
        return -RightVector * OffsetDistance;
    }
    else // Right
    {
        return RightVector * OffsetDistance;
    }
}

bool USFExtendDetectionService::IsDirectionValid(ESFExtendDirection Direction, AFGBuildable* TargetBuilding) const
{
    if (!IsValid(TargetBuilding))
    {
        return false;
    }

    // Get building size from registry
    USFBuildableSizeRegistry::Initialize();
    FSFBuildableSizeProfile Profile = USFBuildableSizeRegistry::GetProfile(TargetBuilding->GetClass());
    FVector BuildingSize = Profile.DefaultSize;

    // Calculate target position
    FVector SourceLocation = TargetBuilding->GetActorLocation();
    FRotator SourceRotation = TargetBuilding->GetActorRotation();
    FVector Offset = GetDirectionOffsetForDirection(Direction, BuildingSize, SourceRotation);
    FVector TargetLocation = SourceLocation + Offset;

    // Check for overlapping buildings at target location
    UWorld* World = TargetBuilding->GetWorld();
    if (!World)
    {
        return false;
    }

    // Use a box overlap check with building dimensions.
    // [#385] Same-level wrong-side probe: keep the horizontal extent (catches a machine already
    // beside us in the next cell) but clamp the vertical extent to a thin slab so a manifold
    // stacked a few walls above/below isn't mistaken for the wrong side. Overlap is allowed;
    // this only stops Extend offering a side that's occupied at THIS level.
    FVector HalfExtent = BuildingSize * 0.4f; // horizontal: slightly smaller for tolerance
    HalfExtent.Z = 50.0f;                      // vertical: same level only, ignore stacked neighbours
    
    TArray<FOverlapResult> Overlaps;
    FCollisionQueryParams QueryParams;
    QueryParams.AddIgnoredActor(TargetBuilding);
    
    bool bHasOverlap = World->OverlapMultiByChannel(
        Overlaps,
        TargetLocation,
        SourceRotation.Quaternion(),
        ECC_WorldStatic,
        FCollisionShape::MakeBox(HalfExtent),
        QueryParams
    );

    if (bHasOverlap)
    {
        // Check if any overlaps are buildables (not just terrain)
        for (const FOverlapResult& Overlap : Overlaps)
        {
            if (AFGBuildable* OverlappingBuildable = Cast<AFGBuildable>(Overlap.GetActor()))
            {
                // Found a blocking buildable
                return false;
            }
        }
    }

    return true;
}

TArray<ESFExtendDirection> USFExtendDetectionService::GetValidDirections(AFGBuildable* TargetBuilding) const
{
    TArray<ESFExtendDirection> ValidDirections;

    if (IsDirectionValid(ESFExtendDirection::Right, TargetBuilding))
    {
        ValidDirections.Add(ESFExtendDirection::Right);
    }

    if (IsDirectionValid(ESFExtendDirection::Left, TargetBuilding))
    {
        ValidDirections.Add(ESFExtendDirection::Left);
    }

    return ValidDirections;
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
