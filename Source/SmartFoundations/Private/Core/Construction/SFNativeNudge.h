// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once
#include "Equipment/FGBuildGunBuild.h"
#include "Hologram/FGHologram.h"

namespace SFNativeNudge
{
    /** Ask the locked hologram to accept the move, then preserve the selected precision. */
    inline bool TryAddExactOffset(AFGHologram* Hologram, const FVector& WorldDelta)
    {
        const FVector Expected = Hologram->GetNudgeOffset() + WorldDelta;
        if (Expected.ContainsNaN() || Hologram->AddNudgeOffset(WorldDelta) != ENudgeFailReason::NFR_Success)
            return false;
        // Native addition may quantize a successful move to the current input increment.
        Hologram->SetNudgeOffset(Expected);
        Hologram->SetHologramNudgeLocation();
        return Hologram->GetNudgeOffset().Equals(Expected, 0.1);
    }
}
