// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once
#include "CoreMinimal.h"
class AFGHologram;
class AFGPassthroughHologram;
/** Replays native floor-hole placement and copies only its validated mounting context. */
class FSFNativeFloorHolePlacement
{
public:
    static bool SupportsBuildClass(FName BuildClass);
    /** Conservative preview. A hit still requires the full native check at build time. */
    static bool HasPotentialMount(AFGHologram* Root, AFGHologram* Child, float Thickness);
    static bool Validate(AFGHologram* Root, AFGHologram* Child,
        const FTransform& Pose, float ExpectedThickness, FString& Reason, bool* bMissingMount = nullptr);
private:
    static bool ReplayLiftHoleNudge(AFGPassthroughHologram* Native, const FTransform& Pose,
        bool bAllowFineLateralNudge, FString& Detail);
};
