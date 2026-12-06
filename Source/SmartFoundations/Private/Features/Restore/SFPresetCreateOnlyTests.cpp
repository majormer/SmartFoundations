// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Features/Restore/SFPresetFileFixture.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFPresetCreateOnlyTest, "SmartFoundations.Restore.PresetWrite.CreateOnly",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSFPresetCreateOnlyTest::RunTest(const FString&)
{
    auto* Service = NewObject<USFRestoreService>();
    FSFPresetFileFixture Files(*Service);
    if (!TestTrue(TEXT("Isolated empty preset directory"), Files.bReady)) return false;

    FSFRestorePreset Original;
    Original.Name = TEXT("Test grid");
    Original.Description = TEXT("Keep the original");
    if (!TestTrue(TEXT("Create a new grid"), Service->SavePreset(Original))) return false;
    TArray<uint8> OriginalBytes;
    if (!TestTrue(TEXT("Read the created grid"), Files.Read(Original.Name, OriginalBytes))) return false;

    FSFRestorePreset Other = Original;
    Other.Description = TEXT("Different contents");
    TestFalse(TEXT("A second ordinary save cannot replace a grid"), Service->SavePreset(Other));
    TestTrue(TEXT("Duplicate keeps every original byte"), Files.Matches(Original.Name, OriginalBytes));

    Other.Name = TEXT("Test_grid");
    TestFalse(TEXT("Names mapping to the same filename cannot overwrite"), Service->SavePreset(Other));
    TestTrue(TEXT("Sanitized collision keeps original bytes"), Files.Matches(Original.Name, OriginalBytes));

    Other.Name = TEXT("TEST GRID");
    TestFalse(TEXT("A case-only variant cannot take the occupied name"), Service->SavePreset(Other));
    TestTrue(TEXT("Case collision keeps original bytes"), Files.Matches(Original.Name, OriginalBytes));

    Other.Name = Original.Name;
    Other.ExtendCloneTopology.ChildHolograms.AddDefaulted();
    Other.NormalizeKind();
    TestFalse(TEXT("A module cannot take the name of a grid"), Service->SavePreset(Other));
    TestTrue(TEXT("Cross-kind collision keeps original bytes"), Files.Matches(Original.Name, OriginalBytes));

    Other.Name = TEXT("Unreadable");
    const TArray<uint8> Malformed = {0x7b, 0xff, 0x00, 0x31};
    if (!TestTrue(TEXT("Seed malformed fixture"), FFileHelper::SaveArrayToFile(Malformed, *Files.Path(Other.Name)))) return false;
    TestFalse(TEXT("Unreadable existing data still occupies the name"), Service->SavePreset(Other));
    TestTrue(TEXT("No rewrite or repair of unreadable bytes"), Files.Matches(Other.Name, Malformed));
    return true;
}
#endif
