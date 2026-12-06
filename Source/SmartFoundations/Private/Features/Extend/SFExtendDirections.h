// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once

#include "CoreMinimal.h"

class AFGBuildable;
class USFExtendService;
enum class ESFExtendDirection : uint8;

namespace SFExtendDirections
{
    FVector Offset(ESFExtendDirection Direction, const FVector& Size, const FRotator& Rotation);
    bool IsOpen(ESFExtendDirection Direction, AFGBuildable* SourceBuilding, const USFExtendService* Service);
    TArray<ESFExtendDirection> OpenSides(AFGBuildable* SourceBuilding, const USFExtendService* Service);
}
