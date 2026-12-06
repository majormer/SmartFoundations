// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once

#include "Subsystem/SFSubsystem.h"

namespace SFPipeTierSettings
{
    using ESetting = USFSubsystem::EAutoConnectSetting;

    // Scaling pipe supports and floor holes exposes one tier in both the Panel and the world controls.
    inline constexpr ESetting SupportControl = ESetting::PipeTierToBuilding;

    template <typename TSettings>
    auto& Value(TSettings& Settings, ESetting Setting)
    {
        check(Setting == ESetting::PipeTierMain || Setting == ESetting::PipeTierToBuilding);
        return Setting == ESetting::PipeTierMain ? Settings.PipeTierMain : Settings.PipeTierToBuilding;
    }

    inline int32 GetSupportTier(const USFSubsystem::FAutoConnectRuntimeSettings& Settings)
    {
        return Value(Settings, SupportControl);
    }
}
