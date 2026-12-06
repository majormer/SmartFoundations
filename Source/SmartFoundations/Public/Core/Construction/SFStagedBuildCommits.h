// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once
#include "CoreMinimal.h"

class APlayerController;

/** Per-player Extend/Walk intents owned by the world subsystem. Readers inspect
 * the same record that construction consumes, without copying preview topology. */
template<typename SpecType>
class TSFStagedBuildCommits
{
public:
    void Stage(APlayerController* Player, const SpecType& Spec, bool Enabled, double Now)
    {
        if (!Player) return;
        if (Enabled && Spec.bValid) Entries.Add(Player, FEntry{Spec, Now});
        else Clear(Player);
    }

    bool Peek(APlayerController* Player, const UClass* BuildClass, double Now, SpecType* Out = nullptr) const
    {
        if (!Player || !BuildClass) return false;
        const FEntry* Entry = Entries.Find(Player);
        // Preview refreshes keep this live. A lost clear must not claim a later build.
        if (!Entry || Entry->Spec.BuildClass != BuildClass || Now - Entry->StagedAt > 10.0) return false;
        if (Out) *Out = Entry->Spec;
        return true;
    }

    bool Consume(APlayerController* Player, const UClass* BuildClass, double Now, SpecType& Out)
    {
        if (!Peek(Player, BuildClass, Now, &Out)) return false;
        Clear(Player);
        return true;
    }

    void Clear(APlayerController* Player) { Entries.Remove(Player); }

private:
    struct FEntry
    {
        SpecType Spec;
        double StagedAt;
    };
    TMap<TWeakObjectPtr<APlayerController>, FEntry> Entries;
};
