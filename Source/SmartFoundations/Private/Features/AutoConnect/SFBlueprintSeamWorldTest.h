// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Features/AutoConnect/SFAutoConnectService.h"
#include "Hologram/FGBlueprintHologram.h"
#include "Misc/AutomationTest.h"
#include "Subsystem/SFSubsystem.h"

// Give each production service its own world. Tests seed a prepared plan directly
// in its real owner so teardown can be tested independently of native routing.
struct FSFBlueprintSeamTestWorld
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    USFAutoConnectService* Service;
    AFGBlueprintHologram* Root;

    FSFBlueprintSeamTestWorld()
    {
        GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
        auto* Subsystem = NewObject<USFSubsystem>(World);
        Service = NewObject<USFAutoConnectService>(Subsystem);
        Service->Init(Subsystem);
        Root = World->SpawnActor<AFGBlueprintHologram>();
    }

    ~FSFBlueprintSeamTestWorld()
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    }
};
