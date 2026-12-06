// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Input/FGEnhancedInputComponent.h"
#include "Input/FGInputMappingContext.h"
#include "Input/SFInputRegistry.h"
#include "InputAction.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Subsystem/SFSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFAuthoredInputBindingParityTest, "SmartFoundations.Input.AuthoredBindingParity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFAuthoredInputBindingParityTest::RunTest(const FString& Parameters)
{
    auto* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated input world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    auto* Smart = NewObject<USFSubsystem>(World);
    auto* Input = NewObject<UFGEnhancedInputComponent>();
    USFInputRegistry::BindInputActionsToSubsystem(Smart, Input);
    TSet<const UInputAction*> Registered;
    for (const auto& Binding : Input->GetActionEventBindings())
    {
        if (const UInputAction* Action = Binding->GetAction()) Registered.Add(Action);
    }
    TSet<const UInputAction*> Mapped;
    const UFGInputMappingContext* Build = USFInputRegistry::GetSmartInputMappingContext();
    const UFGInputMappingContext* Session = USFInputRegistry::GetSmartSessionMappingContext();
    if (!TestNotNull(TEXT("Build context"), Build) || !TestNotNull(TEXT("Session context"), Session)) return false;
    for (const UFGInputMappingContext* Context : {Build, Session})
    {
        TestFalse(Context->GetName() + TEXT(" has default mappings"), Context->GetMappings().IsEmpty());
        for (const FEnhancedActionKeyMapping& Mapping : Context->GetMappings())
        {
            if (!TestNotNull(Context->GetName() + TEXT(" mapped action"), Mapping.Action.Get())) continue;
            TestTrue(Mapping.Action->GetName() + TEXT(" has a valid default key"), Mapping.Key.IsValid());
            Mapped.Add(Mapping.Action.Get());
        }
    }
    for (const UInputAction* Action : Mapped)
    {
        TestTrue(Action->GetName() + TEXT(" has a native Build/Session binding"), Registered.Contains(Action));
    }
    // Num8/5 use Increase/Decrease. The direct X callback remains available without a default key.
    auto* LegacyScaleX = LoadObject<UInputAction>(nullptr, TEXT("/SmartFoundations/SmartFoundations/Input/Actions/IA_Smart_ScaleX.IA_Smart_ScaleX"));
    if (!TestNotNull(TEXT("Direct Scale X compatibility action"), LegacyScaleX)) return false;
    TestTrue(TEXT("Direct Scale X retains its compatibility binding"), Registered.Contains(LegacyScaleX));
    for (const UInputAction* Action : Registered)
    {
        if (Action != LegacyScaleX)
            TestTrue(Action->GetName() + TEXT(" has an authored Build/Session mapping"), Mapped.Contains(Action));
    }

    // Layout has a separate local-player owner. Camera.OptionalProviderLifecycle covers its handoff.
    const auto* Layout = LoadObject<UFGInputMappingContext>(nullptr,
        TEXT("/SmartFoundations/SmartFoundations/Input/Contexts/MC_Smart_Layout.MC_Smart_Layout"));
    const auto* Edit = LoadObject<UInputAction>(nullptr,
        TEXT("/SmartFoundations/SmartFoundations/Input/Actions/IA_Smart_EditLayout.IA_Smart_EditLayout"));
    if (!TestNotNull(TEXT("Layout context"), Layout) || !TestNotNull(TEXT("Layout edit action"), Edit)) return false;
    TestTrue(TEXT("Layout owns a valid edit key"), Layout->GetMappings().ContainsByPredicate([Edit](const FEnhancedActionKeyMapping& Mapping)
    {
        return Mapping.Action == Edit && Mapping.Key.IsValid();
    }));
    TestFalse(TEXT("Build and Session do not register the layout editor"), Registered.Contains(Edit));
    return true;
}
#endif
