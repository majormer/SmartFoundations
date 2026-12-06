// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once

#include "Features/Upgrade/SFUpgradeAuditService.h"

class AFGBuildable;

namespace SFUpgradeConveyorFamily
{
    struct FRecognition
    {
        ESFUpgradeFamily NetworkFamily = ESFUpgradeFamily::None;
        int32 Tier = 0;

        ESFUpgradeFamily ReplacementFamily() const { return Tier > 0 ? NetworkFamily : ESFUpgradeFamily::None; }
    };

    /** Native ancestry allows a network walk. Only an exact registered source class can be replaced. */
    FRecognition Recognize(const UClass* Class);
    TSubclassOf<AFGBuildable> GetBuildableClass(ESFUpgradeFamily Family, int32 Tier);
}
