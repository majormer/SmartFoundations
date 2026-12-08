// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Construction/SFPipePassthroughLink.h"
#include "Buildables/FGBuildablePassthrough.h"
#include "Buildables/FGBuildablePipeline.h"
#include "Engine/World.h"
#include "FGPipeConnectionComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFPipePassthroughRegistrationTest,
    "SmartFoundations.Construction.PipePassthrough.SavedEnds",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFPipePassthroughRegistrationTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Private world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Pipe = World->SpawnActor<AFGBuildablePipeline>();
    auto* First = World->SpawnActor<AFGBuildablePassthrough>();
    auto* Second = World->SpawnActor<AFGBuildablePassthrough>();
    if (!Pipe || !First || !Second) return false;
    auto* End0 = NewObject<UFGPipeConnectionComponent>(Pipe);
    auto* End1 = NewObject<UFGPipeConnectionComponent>(Pipe);
    auto* Top = FindFProperty<FObjectPropertyBase>(First->GetClass(), TEXT("mTopSnappedConnection"));
    auto* Bottom = FindFProperty<FObjectPropertyBase>(First->GetClass(), TEXT("mBottomSnappedConnection"));
    auto* Port0 = FindFProperty<FObjectPropertyBase>(Pipe->GetClass(), TEXT("mConnection0"));
    auto* Port1 = FindFProperty<FObjectPropertyBase>(Pipe->GetClass(), TEXT("mConnection1"));
    if (!TestTrue(TEXT("Native save fields present"), Top && Bottom && Port0 && Port1)) return false;
    Port0->SetObjectPropertyValue_InContainer(Pipe, End0);
    Port1->SetObjectPropertyValue_InContainer(Pipe, End1);
    // This is the one-sided state in an affected save. The Editor SDK
    // stubs the native face setters, so seed the actual serialized fields.
    Top->SetObjectPropertyValue_InContainer(First, End0);
    Bottom->SetObjectPropertyValue_InContainer(Second, End1);
    SFPipePassthroughLink::RestoreSavedEnds(Second);
    SFPipePassthroughLink::RestoreSavedEnds(First);
    SFPipePassthroughLink::RestoreSavedEnds(First);
    auto Ends = Pipe->GetSnappedPassthroughs();
    if (!TestEqual(TEXT("Two native pipe end slots"), Ends.Num(), 2)) return false;
    TestTrue(TEXT("Pipe end zero knows its top-face hole"), Ends[0] == First);
    TestTrue(TEXT("Pipe end one retains its separate bottom-face hole"), Ends[1] == Second);
    TestFalse(TEXT("A second port cannot displace an occupied face"),
        SFPipePassthroughLink::TryRegister(First, true, End1));
    TestFalse(TEXT("An end cannot claim the opposite face too"),
        SFPipePassthroughLink::TryRegister(First, false, End0));
    TestFalse(TEXT("A conflicting saved hole cannot steal the first end"),
        SFPipePassthroughLink::TryRegister(Second, true, End0));
    Ends = Pipe->GetSnappedPassthroughs();
    TestTrue(TEXT("Both original links survive rejection"), Ends[0] == First && Ends[1] == Second);
    return true;
}
#endif
