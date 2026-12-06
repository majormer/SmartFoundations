// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once
#include "CoreMinimal.h"

namespace SFBlueprintSeamWorld
{
// Seam hooks are process-wide. A service may retire only its own world's actors
// and keys whose actors have already gone away. A repeated shutdown has no world.
template<typename Actor, typename State, typename Release>
void Retire(TMap<TWeakObjectPtr<Actor>, State>& States, const UWorld* World, Release&& BeforeRemove)
{
    if (!World) return;
    for (auto It = States.CreateIterator(); It; ++It)
    {
        Actor* Owner = It.Key().Get();
        if (Owner && Owner->GetWorld() != World) continue;
        BeforeRemove(Owner, It.Value());
        It.RemoveCurrent();
    }
}

template<typename Actor, typename State>
void Retire(TMap<TWeakObjectPtr<Actor>, State>& States, const UWorld* World)
{
    Retire(States, World, [](Actor*, State&) {});
}
}
