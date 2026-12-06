// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Subsystem/SFHologramDataService.h"
#include "SmartFoundations.h"
#include "Engine/World.h"
#include "FGRecipe.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFStoredHologramRecipeTest, "SmartFoundations.HologramData.StoredRecipe",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFStoredHologramRecipeTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Isolated recipe world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    AFGHologram* Child = World->SpawnActor<AFGHologram>();
    if (!TestNotNull(TEXT("Recipe child hologram"), Child)) return false;
    ON_SCOPE_EXIT { USFHologramDataService::OnHologramDestroyed(Child); };

    LOG_SCOPE_VERBOSITY_OVERRIDE(LogSmartFoundations, ELogVerbosity::VeryVerbose);
    USFHologramDataService::StoreRecipe(Child, UFGRecipe::StaticClass());
    TestEqual(TEXT("The child retains a supplied recipe"), USFHologramDataService::GetStoredRecipe(Child).Get(), UFGRecipe::StaticClass());
    USFHologramDataService::StoreRecipe(Child, nullptr);
    TestNull(TEXT("The child clears its previous recipe"), USFHologramDataService::GetStoredRecipe(Child).Get());
    return true;
}
#endif
