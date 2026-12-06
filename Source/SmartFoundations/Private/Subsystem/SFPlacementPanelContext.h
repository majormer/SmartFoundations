// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once

class USFSubsystem;

/** Native target selection. An optional Upgrade task can coexist with Scaling. */
struct FSFPlacementPanelContext
{
    explicit FSFPlacementPanelContext(const USFSubsystem& Subsystem);

    bool bRouteOnly;
    bool bNativeUpgrade;
    bool bScaling;
};
