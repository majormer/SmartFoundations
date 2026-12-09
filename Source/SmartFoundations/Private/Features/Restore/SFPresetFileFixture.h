// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Features/Restore/SFRestoreService.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

/** Give one service an empty directory for the duration of a native persistence test. */
struct FSFPresetFileFixture
{
    explicit FSFPresetFileFixture(USFRestoreService& InService)
        : Service(InService)
        , Directory(FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("SmartPresetTests"), FGuid::NewGuid().ToString()))
        , Override(Service.PresetsDirOverride, Directory)
    {
        bReady = Service.GetPresetsDir() == Directory && !IFileManager::Get().DirectoryExists(*Directory)
            && IFileManager::Get().MakeDirectory(*Directory, true);
    }

    ~FSFPresetFileFixture()
    {
        if (bReady)
        {
            IFileManager::Get().DeleteDirectory(*Directory, false, true);
        }
    }

    FString Path(const FString& Name) const { return Service.GetPresetFilePath(Name); }

    bool Read(const FString& Name, TArray<uint8>& Bytes) const
    {
        return bReady && FFileHelper::LoadFileToArray(Bytes, *Path(Name));
    }

    bool Matches(const FString& Name, const TArray<uint8>& Expected) const
    {
        TArray<uint8> Actual;
        return Read(Name, Actual) && Actual == Expected;
    }

    USFRestoreService& Service;
    const FString Directory;
    TGuardValue<FString> Override;
    bool bReady = false;
};
#endif
