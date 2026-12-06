// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Features/Restore/SFPresetFileFixture.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFPresetReplacementTest, "SmartFoundations.Restore.PresetWrite.ConfirmedReplacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSFPresetReplacementTest::RunTest(const FString&)
{
    auto* Service = NewObject<USFRestoreService>();
    FSFPresetFileFixture Files(*Service);
    if (!TestTrue(TEXT("Isolated empty preset directory"), Files.bReady)) return false;
    FSFRestorePreset Draft;
    Draft.Name = TEXT("Legacy");
    Draft.Description = TEXT("First confirmed revision");
    Draft.RotationZ = 37.f;
    Draft.RotationAxis = ESFScaleAxis::Y;
    Draft.SpacingX = 75;
    Draft.SpacingY = -125;
    const FString Path = Files.Path(Draft.Name);
    const FString Legacy = TEXT("{\"version\":1,\"name\":\"Legacy\",\"buildingClassName\":\"\",\"createdAt\":\"2020-01-01T00:00:00Z\"}");
    if (!TestTrue(TEXT("Seed former supported schema"), FFileHelper::SaveStringToFile(Legacy, *Path))) return false;
    TArray<uint8> LegacyBytes;
    if (!TestTrue(TEXT("Read original bytes"), Files.Read(Draft.Name, LegacyBytes))) return false;
    FString Token;
    if (!TestTrue(TEXT("Legacy grid qualifies for explicit replacement"), Service->GetPresetOverwriteToken(Draft, Token))) return false;
    TestTrue(TEXT("Reading for confirmation preserves old-format bytes"), Files.Matches(Draft.Name, LegacyBytes));
    TestFalse(TEXT("Empty confirmation cannot overwrite"), Service->ReplaceConfirmedPreset(Draft, FString()));

    auto& Platform = FPlatformFileManager::Get().GetPlatformFile();
    if (!TestTrue(TEXT("Lock fixture read-only"), Platform.SetReadOnly(*Path, true))) return false;
    const bool bOverwroteReadOnly = Service->ReplaceConfirmedPreset(Draft, Token);
    Platform.SetReadOnly(*Path, false);
    TestFalse(TEXT("A read-only destination rejects the write"), bOverwroteReadOnly);
    TestTrue(TEXT("Write refusal retains original file bytes"), Files.Matches(Draft.Name, LegacyBytes));

#if PLATFORM_WINDOWS
    {
        // The original is readable, but this reader denies deletion. The final replacement
        // must fail after the candidate data has been written to its sibling temp file.
        TUniquePtr<IFileHandle> Held(Platform.OpenRead(*Path));
        if (!TestTrue(TEXT("Open fixture without delete sharing"), Held.IsValid())) return false;
        TestFalse(TEXT("A blocked final replacement fails"), Service->ReplaceConfirmedPreset(Draft, Token));
    }
    TestTrue(TEXT("Failed final replacement retains the original bytes"), Files.Matches(Draft.Name, LegacyBytes));
    TArray<FString> Entries;
    IFileManager::Get().FindFiles(Entries, *FPaths::Combine(Files.Directory, TEXT("*")), true, false);
    TestEqual(TEXT("Failed final replacement leaves only the original file"), Entries.Num(), 1);
#endif

    if (!TestTrue(TEXT("Explicit confirmation replaces the matching revision"), Service->ReplaceConfirmedPreset(Draft, Token))) return false;
    bool bFound = false;
    const auto Reloaded = Service->LoadPreset(Draft.Name, bFound);
    TestTrue(TEXT("Confirmed replacement reloads"), bFound);
    TestEqual(TEXT("Reloaded content is the confirmed draft"), Reloaded.Description, Draft.Description);
    TestEqual(TEXT("Non-cardinal rotation survives replacement"), Reloaded.RotationZ, Draft.RotationZ);
    TestTrue(TEXT("Rotation uses the selected building axis"), Reloaded.RotationAxis == Draft.RotationAxis);
    TestEqual(TEXT("Positive local X spacing survives replacement"), Reloaded.SpacingX, Draft.SpacingX);
    TestEqual(TEXT("Negative local Y spacing survives replacement"), Reloaded.SpacingY, Draft.SpacingY);
    TestEqual(TEXT("Replacement preserves the old creation timestamp"), Reloaded.CreatedAt, FString(TEXT("2020-01-01T00:00:00Z")));
    TArray<uint8> NewBytes;
    if (!TestTrue(TEXT("Read replacement bytes"), Files.Read(Draft.Name, NewBytes))) return false;
    Draft.Description = TEXT("A stale writer");
    TestFalse(TEXT("Old confirmation cannot replace the newer revision"), Service->ReplaceConfirmedPreset(Draft, Token));
    TestTrue(TEXT("Stale revision keeps the new bytes"), Files.Matches(Draft.Name, NewBytes));

    Draft.ExtendCloneTopology.ChildHolograms.AddDefaulted();
    Draft.NormalizeKind();
    FString WrongKind;
    TestFalse(TEXT("Module cannot authorize replacement of an exact-name grid"), Service->GetPresetOverwriteToken(Draft, WrongKind));
    Draft.ExtendCloneTopology = FSFCloneTopology();
    Draft.NormalizeKind();
    Draft.Name = TEXT("Future");
    for (const double Version : {SF_RESTORE_PRESET_VERSION + 1.0, SF_RESTORE_PRESET_VERSION + 0.5})
    {
        const FString Future = FString::Printf(TEXT("{\"name\":\"Future\",\"buildingClassName\":\"\",\"version\":%.1f}"), Version);
        if (!TestTrue(TEXT("Seed future data"), FFileHelper::SaveStringToFile(Future, *Files.Path(Draft.Name)))) return false;
        TArray<uint8> FutureBytes;
        if (!TestTrue(TEXT("Read future schema bytes"), Files.Read(Draft.Name, FutureBytes))) return false;
        FString FutureToken;
        TestFalse(TEXT("Unsupported future file cannot authorize replacement"), Service->GetPresetOverwriteToken(Draft, FutureToken));
        TestFalse(TEXT("Unsupported future file still occupies the name"), Service->SavePreset(Draft));
        TestTrue(TEXT("Future data remains intact"), Files.Matches(Draft.Name, FutureBytes));
    }
    return true;
}
#endif
