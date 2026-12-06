// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Features/Restore/SFRestoreService.h"
#include "SmartFoundations.h"

#include "Dom/JsonObject.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#elif PLATFORM_LINUX
#include <fcntl.h>
#include <stdio.h>
#endif

namespace
{
	const TCHAR* const PresetWriteMutexName = TEXT("SmartFoundations.PresetLibrary");

	bool IsPresetNameOccupied(IPlatformFile& Files, const FString& Path)
	{
		if (Files.FileExists(*Path))
		{
			return true;
		}
		// A library can move between case-sensitive and case-insensitive filesystems.
		// Refuse a case alias on create without changing which file a load or delete identifies.
		const FString Name = FPaths::GetCleanFilename(Path);
		TArray<FString> Siblings;
		IFileManager::Get().FindFiles(Siblings, *FPaths::Combine(FPaths::GetPath(Path), TEXT("*")), true, false);
		return Siblings.ContainsByPredicate([&Name](const FString& Other) { return Other.Equals(Name, ESearchCase::IgnoreCase); });
	}

	// Both names are siblings. UE's generic file-manager Move with Replace deletes the
	// destination before trying the move, which loses the last good preset on failure.
	bool PublishPresetFile(IPlatformFile& Files, const FString& TempPath, const FString& Destination, bool bReplacing)
	{
		const FString From = Files.ConvertToAbsolutePathForExternalAppForWrite(*TempPath);
		const FString To = Files.ConvertToAbsolutePathForExternalAppForWrite(*Destination);
#if PLATFORM_WINDOWS
		if (bReplacing)
		{
			return ::ReplaceFileW(*To, *From, nullptr, 0, nullptr, nullptr) != 0;
		}
		return ::MoveFileW(*From, *To) != 0;
#elif PLATFORM_LINUX
		// An exchange requires an existing destination and leaves its former content
		// in our temporary file for cleanup. A create must never replace another file.
		return ::renameat2(AT_FDCWD, TCHAR_TO_UTF8(*From), AT_FDCWD, TCHAR_TO_UTF8(*To),
			bReplacing ? RENAME_EXCHANGE : RENAME_NOREPLACE) == 0;
#else
		return false;
#endif
	}
}

bool USFRestoreService::ReadOverwriteTarget(const FSFRestorePreset& Preset, FSFRestorePreset& OutExisting, FString& OutToken) const
{
	OutToken.Reset();
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *GetPresetFilePath(Preset.Name), FILEREAD_Silent) || Bytes.IsEmpty())
	{
		return false;
	}

	FString Json;
	FFileHelper::BufferToString(Json, Bytes.GetData(), Bytes.Num());
	TSharedPtr<FJsonObject> Object;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	FString Name;
	if (!FJsonSerializer::Deserialize(Reader, Object) || !Object.IsValid()
		|| !Object->TryGetStringField(TEXT("name"), Name) || !Name.Equals(Preset.Name, ESearchCase::CaseSensitive)
		|| !Object->HasTypedField<EJson::String>(TEXT("buildingClassName")) || !JsonToPreset(Object, OutExisting))
	{
		return false;
	}

	if (OutExisting.IsModule() != Preset.IsModule())
	{
		return false;
	}
	OutToken = FSHA1::HashBuffer(Bytes.GetData(), Bytes.Num()).ToString();
	return true;
}

bool USFRestoreService::GetPresetOverwriteToken(const FSFRestorePreset& Preset, FString& OutToken) const
{
	FSFRestorePreset Normalized = Preset;
	Normalized.NormalizeKind();
	FSFRestorePreset Existing;
	return ReadOverwriteTarget(Normalized, Existing, OutToken);
}

bool USFRestoreService::SavePreset(const FSFRestorePreset& Preset)
{
	return WritePreset(Preset, nullptr);
}

bool USFRestoreService::ReplaceConfirmedPreset(const FSFRestorePreset& Preset, const FString& ExpectedToken)
{
	return !ExpectedToken.IsEmpty() && WritePreset(Preset, &ExpectedToken);
}

bool USFRestoreService::WritePreset(const FSFRestorePreset& Preset, const FString* ExpectedToken)
{
	FSystemWideCriticalSection Lock(PresetWriteMutexName);
	if (!Lock.IsValid() || Preset.Name.TrimStartAndEnd().IsEmpty())
	{
		return false;
	}

	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	const FString FilePath = GetPresetFilePath(Preset.Name);
	FSFRestorePreset ToSave = Preset;
	ToSave.NormalizeKind();
	if (ExpectedToken)
	{
		FSFRestorePreset Existing;
		FString ActualToken;
		if (Files.IsReadOnly(*FilePath) || !ReadOverwriteTarget(ToSave, Existing, ActualToken) ||
			!ActualToken.Equals(*ExpectedToken, ESearchCase::CaseSensitive))
		{
			return false;
		}
		if (!Existing.CreatedAt.IsEmpty())
		{
			ToSave.CreatedAt = Existing.CreatedAt;
		}
		if (ToSave.Description.IsEmpty())
		{
			ToSave.Description = Existing.Description;
		}
	}
	else if (IsPresetNameOccupied(Files, FilePath))
	{
		return false;
	}

	ToSave.Version = SF_RESTORE_PRESET_VERSION;
	ToSave.UpdatedAt = FDateTime::UtcNow().ToIso8601();
	if (ToSave.CreatedAt.IsEmpty())
	{
		ToSave.CreatedAt = ToSave.UpdatedAt;
	}
	const FString Directory = FPaths::GetPath(FilePath);
	if (!Files.CreateDirectoryTree(*Directory))
	{
		return false;
	}
	FString Json;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
	if (!FJsonSerializer::Serialize(PresetToJson(ToSave).ToSharedRef(), Writer))
	{
		return false;
	}

	const FString TempPath = FPaths::CreateTempFilename(*Directory, TEXT("preset-"));
	ON_SCOPE_EXIT { Files.DeleteFile(*TempPath); };
	if (!FFileHelper::SaveStringToFile(Json, *TempPath) || !PublishPresetFile(Files, TempPath, FilePath, ExpectedToken != nullptr))
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning, TEXT("[SmartRestore] Failed to save preset '%s' to %s"), *Preset.Name, *FilePath);
		return false;
	}
	SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log, TEXT("[SmartRestore] Saved preset '%s' to %s"), *Preset.Name, *FilePath);
	return true;
}

bool USFRestoreService::DeletePreset(const FString& Name)
{
	FSystemWideCriticalSection Lock(PresetWriteMutexName);
	if (!Lock.IsValid())
	{
		return false;
	}
	const FString FilePath = GetPresetFilePath(Name);
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	if (!Files.DeleteFile(*FilePath))
	{
		SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Warning, TEXT("[SmartRestore] Failed to delete preset '%s' at %s"), *Name, *FilePath);
		return false;
	}
	SF_RESTORE_DIAGNOSTIC_LOG(LogSmartFoundations, Log, TEXT("[SmartRestore] Deleted preset '%s'"), *Name);
	return true;
}
