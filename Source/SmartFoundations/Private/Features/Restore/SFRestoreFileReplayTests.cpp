// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Features/Restore/SFPresetFileFixture.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFRestoreFileReplay, "SmartFoundations.Restore.SavedFileReplay",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFRestoreFileReplay::RunTest(const FString&)
{
    USFRestoreService* Service = NewObject<USFRestoreService>();
    FSFPresetFileFixture Files(*Service);
    if (!TestTrue(TEXT("Isolated preset folder"), Files.bReady)) return false;

    // v2 added named topology ports, v3 made "no production recipe" explicit,
    // and v4 added paint. Use wire fields rather than serializing today's defaults as the input.
    for (int32 Version = 1; Version <= 4; ++Version)
    {
        const FString Name = FString::Printf(TEXT("Replay%d"), Version);
        FString Data = FString::Printf(TEXT("{\"name\":\"%s\",\"version\":%d,\"buildingClassName\":\"Recipe_SmelterBasicMk1_C\",")
            TEXT("\"spacing\":{\"x\":75,\"y\":-125},\"rotationZ\":37"), *Name, Version);
        if (Version >= 3) Data += TEXT(",\"rotationAxis\":\"y\",\"hasProductionRecipe\":false");
        if (Version >= 2)
        {
            Data += TEXT(",\"extendCloneTopology\":{\"childHolograms\":[{\"hologramId\":\"belt_segment_1\",")
                TEXT("\"cloneConnections\":{\"conveyorAny0\":{\"target\":\"distributor_0\",\"connector\":\"Output2\"},")
                TEXT("\"conveyorAny1\":{\"target\":\"lift_segment_1\",\"connector\":\"ConveyorAny0\"}}");
            if (Version == 4) Data += TEXT(",\"customization\":{\"swatchClass\":\"/Game/SmartTest/Swatch\"}");
            Data += TEXT("}]}");
        }
        Data += TEXT("}");
        if (!TestTrue(Name + TEXT(" written"), FFileHelper::SaveStringToFile(Data, *Files.Path(Name)))) return false;
        TArray<uint8> Original;
        if (!TestTrue(Name + TEXT(" readable"), Files.Read(Name, Original))) return false;

        auto Check = [&](const FSFRestorePreset& Preset)
        {
            TestEqual(Name + TEXT(" keeps local X spacing"), Preset.SpacingX, 75);
            TestEqual(Name + TEXT(" keeps signed Y spacing"), Preset.SpacingY, -125);
            TestEqual(Name + TEXT(" keeps noncardinal yaw"), Preset.RotationZ, 37.f);
            TestTrue(Name + TEXT(" preserves rotation axis"), Preset.RotationAxis == (Version >= 3 ? ESFScaleAxis::Y : ESFScaleAxis::X));
            TestEqual(Name + TEXT(" empty recipe carries its original semantics"), Preset.CaptureFlags.bRecipe, Version >= 3);
            TestFalse(Name + TEXT(" no assigned production recipe"), Preset.bHasProductionRecipe);
            TestEqual(Name + TEXT(" grid or module derived from topology"), Preset.IsModule(), Version >= 2);
            if (Version >= 2 && TestEqual(Name + TEXT(" one module child"), Preset.ExtendCloneTopology.ChildHolograms.Num(), 1))
            {
                const auto& Child = Preset.ExtendCloneTopology.ChildHolograms[0];
                TestEqual(Name + TEXT(" child identity"), Child.HologramId, FString(TEXT("belt_segment_1")));
                TestEqual(Name + TEXT(" source owner"), Child.CloneConnections.ConveyorAny0.Target, FString(TEXT("distributor_0")));
                TestEqual(Name + TEXT(" source socket"), Child.CloneConnections.ConveyorAny0.Connector, FString(TEXT("Output2")));
                TestEqual(Name + TEXT(" destination owner"), Child.CloneConnections.ConveyorAny1.Target, FString(TEXT("lift_segment_1")));
                TestEqual(Name + TEXT(" destination socket"), Child.CloneConnections.ConveyorAny1.Connector, FString(TEXT("ConveyorAny0")));
                TestEqual(Name + TEXT(" appearance was explicitly captured"), Child.Customization.bCaptured, Version == 4);
                if (Version == 4) TestEqual(Name + TEXT(" swatch path"), Child.Customization.SwatchClass, FString(TEXT("/Game/SmartTest/Swatch")));
            }
        };
        bool bFound = false;
        const FSFRestorePreset Loaded = Service->LoadPreset(Name, bFound);
        if (!TestTrue(Name + TEXT(" loads from disk"), bFound)) return false;
        Check(Loaded);

        const FString Code = Service->ExportToString(Loaded);
        FString SharedJson;
        if (!TestTrue(Name + TEXT(" uses the original sharing envelope"), Code.StartsWith(TEXT("SR1:")))
            || !TestTrue(Name + TEXT(" shareable JSON decodes"), FBase64::Decode(Code.Mid(4), SharedJson))) return false;
        const FString Shared = Name + TEXT("_shared");
        if (!TestTrue(Name + TEXT(" isolated copy written"), FFileHelper::SaveStringToFile(SharedJson, *Files.Path(Shared)))) return false;
        const FSFRestorePreset Reloaded = Service->LoadPreset(Shared, bFound);
        if (!TestTrue(Name + TEXT(" exported payload reloads"), bFound)) return false;
        Check(Reloaded);
        TestTrue(Name + TEXT(" original bytes survived both reads and export"), Files.Matches(Name, Original));
    }
    return true;
}
#endif
