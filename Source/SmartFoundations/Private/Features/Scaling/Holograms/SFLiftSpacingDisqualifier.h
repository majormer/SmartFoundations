// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once

#include "FGConstructDisqualifier.h"
#include "SFLiftSpacingDisqualifier.generated.h"

UCLASS()
class USFLiftSpacingDisqualifier : public UFGConstructDisqualifier
{
    GENERATED_BODY()

public:
    USFLiftSpacingDisqualifier()
    {
        mDisqfualifyingText = NSLOCTEXT("SmartFoundations", "LiftSpacingMustMatchSnapGrid",
            "This lift spacing does not match the floor snap grid. Adjust the spacing.");
    }
};
