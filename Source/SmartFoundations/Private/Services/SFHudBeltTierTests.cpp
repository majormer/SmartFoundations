// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Buildables/FGBuildable.h"
#include "Engine/World.h"
#include "Features/AutoConnect/SFAutoConnectService.h"
#include "Holograms/Core/SFFactoryHologram.h"
#include "Internationalization/TextLocalizationManager.h"
#include "Internationalization/TextLocalizationResource.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Services/SFHudService.h"
#include "Subsystem/SFSubsystem.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFHudBeltTierTest, "SmartFoundations.HUD.LocalizedBeltTierRows",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFHudBeltTierTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Isolated preview world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    USFSubsystem* Smart = NewObject<USFSubsystem>(World);
    ASFFactoryHologram* Hologram = World->SpawnActor<ASFFactoryHologram>();
    FClassProperty* Build = FindFProperty<FClassProperty>(AFGHologram::StaticClass(), TEXT("mBuildClass"));
    FWeakObjectProperty* Active = FindFProperty<FWeakObjectProperty>(USFSubsystem::StaticClass(), TEXT("ActiveHologram"));
    FObjectProperty* Service = FindFProperty<FObjectProperty>(USFSubsystem::StaticClass(), TEXT("AutoConnectService"));
    UClass* Splitter = LoadClass<AFGBuildable>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/CA_Splitter/Build_ConveyorAttachmentSplitter.Build_ConveyorAttachmentSplitter_C"));
    UClass* Support = LoadClass<AFGBuildable>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/ConveyorPoleStackable/Build_ConveyorPoleStackable.Build_ConveyorPoleStackable_C"));
    FString LocalizationRoot;
    const bool bMounted = FPackageName::TryConvertLongPackageNameToFilename(
        FStringView(TEXT("/SmartFoundations/Localization/SmartFoundations")), LocalizationRoot);
    if (!TestNotNull(TEXT("Hologram"), Hologram) || !TestNotNull(TEXT("Build class"), Build)
        || !TestNotNull(TEXT("Active hologram property"), Active) || !TestNotNull(TEXT("Auto-Connect service property"), Service)
        || !TestNotNull(TEXT("Splitter asset"), Splitter) || !TestNotNull(TEXT("Belt support asset"), Support)
        || !TestTrue(TEXT("Mounted Smart! content"), bMounted)) return false;
    Active->SetObjectPropertyValue_InContainer(Smart, Hologram);
    Service->SetObjectPropertyValue_InContainer(Smart, NewObject<USFAutoConnectService>(Smart));
    Smart->CachedConfig.BeltLevelMain = 0;
    Smart->CachedConfig.BeltLevelToBuilding = 0;
    Smart->bConfigLoaded = true;
    Smart->AutoConnectRuntimeSettings.InitFromConfig(Smart->GetCachedConfig());

    // Exercise the shipped rows without changing the Editor language or other targets.
    FTextLocalizationManager& Localization = FTextLocalizationManager::Get();
    Localization.WaitForAsyncTasks();
    const TSet<FTextKey> HudKeys = {
        TEXT("HUD_Settings"), TEXT("HUD_SettingsActive"), TEXT("HUD_SettingsCurrent"), TEXT("ACSetting_Summary"),
        TEXT("ACSetting_BeltTierMain"), TEXT("ACSetting_BeltTierToBuilding"), TEXT("ACSetting_StackableBeltTier"),
        TEXT("SignSupportValue_Auto")};
    FTextLocalizationResource Original;
    ON_SCOPE_EXIT
    {
        Localization.UpdateFromLocalizationResource(Original);
        for (const auto& Row : Original.Entries)
        {
            FString RestoredId;
            Localization.GetLocResID(Row.Key.GetNamespace(), Row.Key.GetKey(), RestoredId);
            const auto Text = Localization.FindDisplayString(Row.Key.GetNamespace(), Row.Key.GetKey());
            TestTrue(TEXT("Original HUD wording restored"), Text.IsValid() && *Text == *Row.Value.LocalizedString);
            TestEqual(TEXT("Original HUD resource restored"), RestoredId, Row.Value.LocResID.ToString());
        }
    };
    using ESetting = USFSubsystem::EAutoConnectSetting;
    for (const FString Language : {FString(TEXT("en")), FString(TEXT("de"))})
    {
        const FString Resource = LocalizationRoot / Language / TEXT("SmartFoundations.locres");
        FTextLocalizationResource Rows;
        if (!TestTrue(Language + TEXT(" compiled translations load"), Rows.LoadFromFile(Resource, 0))) return false;
        for (auto It = Rows.Entries.CreateIterator(); It; ++It)
        {
            const FTextId& Id = It.Key();
            if (Id.GetNamespace() != TEXT("SmartFoundations") || !HudKeys.Contains(Id.GetKey()))
            {
                It.RemoveCurrent();
                continue;
            }
            if (Language == TEXT("en"))
            {
                FString Origin;
                Localization.GetLocResID(Id.GetNamespace(), Id.GetKey(), Origin);
                const auto Saved = Localization.FindDisplayString(Id.GetNamespace(), Id.GetKey());
                if (!TestTrue(TEXT("Original Smart HUD label is loaded"), Saved.IsValid())) return false;
                Original.AddEntry(Id.GetNamespace(), Id.GetKey(), It.Value().SourceStringHash,
                    Saved.ToSharedRef(), 0, FTextKey(Origin));
            }
        }
        if (!TestEqual(Language + TEXT(" has every HUD label"), Rows.Entries.Num(), HudKeys.Num())) return false;
        Localization.UpdateFromLocalizationResource(Rows);
        const FText Row = NSLOCTEXT("SmartFoundations", "HUD_Settings", "Settings: {0}");
        const FString Prefix = FText::Format(Row, FText::GetEmpty()).ToString();
        TestEqual(Language + TEXT(" compiled language is active"), Prefix,
            Language == TEXT("de") ? FString(TEXT("Einstellungen: ")) : FString(TEXT("Settings: ")));
        Build->SetObjectPropertyValue_InContainer(Hologram, Splitter);
        Smart->SetAutoConnectBeltTierMain(2);
        Smart->SetAutoConnectBeltTierToBuilding(3);
        const auto SettingText = [&](ESetting Setting)
        {
            Smart->CurrentAutoConnectSetting = Setting;
            return Prefix + Smart->GetAutoConnectSettingDisplayString();
        };
        const auto CheckRows = [&](const TCHAR* Context, ESetting Setting, bool bActive, const TArray<FString>& Expected)
        {
            Smart->CurrentAutoConnectSetting = Setting;
            Smart->bAutoConnectSettingsModeActive = bActive;
            TArray<FString> Lines;
            Smart->GetHudService()->BuildCounterDisplayLines().Key.ParseIntoArrayLines(Lines);
            const FString Actual = FString::Join(Lines.FilterByPredicate([&](const FString& Line)
                { return Line.StartsWith(Prefix); }), TEXT(" | "));
            const FString Name = Language + TEXT(" ") + Context;
            AddInfo(Name + TEXT(" => ") + Actual);
            TestEqual(Name, Actual, FString::Join(Expected, TEXT(" | ")));
        };
        const FString Main = SettingText(ESetting::BeltTierMain);
        const FString ToBuilding = SettingText(ESetting::BeltTierToBuilding);
        CheckRows(TEXT("splitter passive"), ESetting::BeltTierMain, false, {Main, ToBuilding});
        CheckRows(TEXT("splitter main selected"), ESetting::BeltTierMain, true, {Main + TEXT("*"), ToBuilding});
        CheckRows(TEXT("splitter building selected"), ESetting::BeltTierToBuilding, true, {Main, ToBuilding + TEXT("*")});
        Smart->SetAutoConnectBeltTierMain(0);
        const FString DefaultMain = SettingText(ESetting::BeltTierMain);
        CheckRows(TEXT("splitter default selected"), ESetting::BeltTierMain, true, {ToBuilding, DefaultMain + TEXT("*")});
        CheckRows(TEXT("splitter default passive"), ESetting::BeltTierMain, false, {ToBuilding});

        Build->SetObjectPropertyValue_InContainer(Hologram, Support);
        Smart->SetAutoConnectBeltTierToBuilding(0);
        Smart->SetAutoConnectBeltTierMain(2);
        const FString SupportTier = SettingText(ESetting::StackableBeltTier);
        CheckRows(TEXT("support tier selected"), ESetting::StackableBeltTier, true, {SupportTier + TEXT("*")});
        CheckRows(TEXT("support tier passive"), ESetting::StackableBeltTier, false, {SupportTier});
        TestEqual(Language + TEXT("panel tier override preserved"), Smart->GetAutoConnectRuntimeSettings().BeltTierMain, 2);
        TestEqual(Language + TEXT("global tier untouched"), Smart->GetCachedConfig().BeltLevelMain, 0);
    }
    return true;
}
#endif
