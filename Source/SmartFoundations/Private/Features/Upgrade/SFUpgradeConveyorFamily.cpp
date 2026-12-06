// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "Features/Upgrade/SFUpgradeConveyorFamily.h"
#include "Buildables/FGBuildableConveyorBelt.h"
#include "Buildables/FGBuildableConveyorLift.h"
#include "UObject/TopLevelAssetPath.h"
#include "Constants/SFAssetPaths.h"

namespace
{
    using FClassPaths = TStaticArray<FTopLevelAssetPath, 6>;

    FClassPaths MakeClassPaths(bool bLift)
    {
        FClassPaths Paths;
        for (int32 Index = 0; Index < Paths.Num(); ++Index)
        {
            Paths[Index] = FTopLevelAssetPath(SFAssetPaths::ConveyorBuildClassPath(bLift, Index + 1));
        }
        return Paths;
    }

    const FClassPaths& PathsFor(ESFUpgradeFamily Family)
    {
        static const FClassPaths Belts = MakeClassPaths(/*bLift*/ false);
        static const FClassPaths Lifts = MakeClassPaths(/*bLift*/ true);
        check(Family == ESFUpgradeFamily::Belt || Family == ESFUpgradeFamily::Lift);
        return Family == ESFUpgradeFamily::Belt ? Belts : Lifts;
    }
}

SFUpgradeConveyorFamily::FRecognition SFUpgradeConveyorFamily::Recognize(const UClass* Class)
{
    if (!Class) return {};
    ESFUpgradeFamily Family;
    if (Class->IsChildOf(AFGBuildableConveyorBelt::StaticClass())) Family = ESFUpgradeFamily::Belt;
    else if (Class->IsChildOf(AFGBuildableConveyorLift::StaticClass())) Family = ESFUpgradeFamily::Lift;
    else return {};

    const FTopLevelAssetPath Actual(Class); // Nested or transient non-asset classes cannot match a stock path.
    const FClassPaths& Paths = PathsFor(Family);
    for (int32 Index = 0; Index < Paths.Num(); ++Index)
    {
        if (Paths[Index] == Actual) return {Family, Index + 1};
    }
    return {Family, 0};
}

TSubclassOf<AFGBuildable> SFUpgradeConveyorFamily::GetBuildableClass(ESFUpgradeFamily Family, int32 Tier)
{
    if (Family != ESFUpgradeFamily::Belt && Family != ESFUpgradeFamily::Lift) return nullptr;
    const FClassPaths& Paths = PathsFor(Family);
    if (Tier < 1 || Tier > Paths.Num()) return nullptr;
    return LoadClass<AFGBuildable>(nullptr, *Paths[Tier - 1].ToString());
}
