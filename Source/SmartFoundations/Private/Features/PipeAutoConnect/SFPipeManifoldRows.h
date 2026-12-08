// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once

#include "CoreMinimal.h"

class AFGHologram;

namespace SFPipeManifold
{
    struct FRow
    {
        FName BuildingPort;
        TArray<AFGHologram*> Junctions;
    };

    // Rows are returned in connection order. Unknown fittings retain their geometric fallback.
    void AppendRows(FName BuildingPort, const TArray<AFGHologram*>& Junctions, const AFGHologram* Parent,
        const TMap<AFGHologram*, FName>& FactoryPorts, TArray<FRow>& Out);

    bool AreDifferentParallelRows(const FVector& Delta, const FVector& FromNormal, const FVector& ToNormal);
}
