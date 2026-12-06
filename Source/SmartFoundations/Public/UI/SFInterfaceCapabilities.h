// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once
#include "CoreMinimal.h"

/** Presentation capabilities derived from existing family/native eligibility. */
struct FSFInterfaceTaskCapability
{
    int32 Task = 0;
    FText Label;
    bool bSupported = false;
    bool bAvailable = false;
    bool bVisible = true;
    FText Reason;
};

struct FSFInterfaceCapabilities
{
    TArray<FSFInterfaceTaskCapability> Tasks;
    int32 DefaultTask = 0;

    bool CanNavigate(int32 Task, const FText& BlockReason, FText* Reason = nullptr) const
    {
        if (!BlockReason.IsEmpty())
        {
            if (Reason) *Reason = BlockReason;
            return false;
        }
        if (!Tasks.IsValidIndex(Task)) return false;
        const auto& Capability = Tasks[Task];
        if (Reason) *Reason = Capability.bAvailable && Task != 0 && Task != 3 ? FText::GetEmpty() : Capability.Reason;
        return Capability.bAvailable && Capability.bVisible;
    }
};
