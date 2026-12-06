// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once

#include "HUD/SFHUDTypes.h"

namespace SFGridArc
{
    inline float RadiusFromPitch(float Pitch, float DegreesPerCell)
    {
        const float Radians = FMath::Abs(FMath::DegreesToRadians(DegreesPerCell));
        return Radians > KINDA_SMALL_NUMBER ? Pitch / Radians : 0.0f;
    }

    inline float ScalingPitch(const FSFCounterState& State, const FVector& Size)
    {
        return State.RotationAxis == ESFScaleAxis::Y
            ? Size.Y + State.SpacingY : Size.X + State.SpacingX;
    }

    // Extend and saved modules use the chain pitch for both progression axes.
    inline float ExtendChainPitch(const FSFCounterState& State, const FVector& Size)
    {
        return FMath::Max(1.0f, static_cast<float>(Size.X + State.SpacingX));
    }
}
