// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Subsystem/SFHologramDataService.h"
#include "SmartFoundations.h"
#include "Hologram/FGHologram.h"
#include "Components/BoxComponent.h"   // [#497] DisableClearanceDetector
#include "Logging/LogMacros.h"

EHologramMaterialState USFHologramDataService::GetRawPlacementMaterialState(const AFGHologram* Hologram)
{
    if (!Hologram)
    {
        return EHologramMaterialState::HMS_OK;
    }
    // Cached reflection: mPlacementMaterialState is a protected replicated UPROPERTY with no
    // non-aggregating public getter (see header comment for why the vanilla getter is O(children)).
    static FProperty* StateProp = AFGHologram::StaticClass()->FindPropertyByName(TEXT("mPlacementMaterialState"));
    if (StateProp)
    {
        return *StateProp->ContainerPtrToValuePtr<EHologramMaterialState>(Hologram);
    }
    return EHologramMaterialState::HMS_OK;
}

void USFHologramDataService::DisableClearanceDetector(AFGHologram* Hologram)
{
    if (!Hologram)
    {
        return;
    }
    if (UBoxComponent* Detector = Hologram->GetClearanceDetector())
    {
        Detector->SetGenerateOverlapEvents(false);
        Detector->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
}

FSFHologramData* USFHologramDataService::GetOrCreateData(AFGHologram* Hologram) {
    if (!Hologram) return nullptr;
    
    // Try to get existing data
    FSFHologramData* Data = USFHologramDataRegistry::GetData(Hologram);
    
    // Create if doesn't exist
    if (!Data) {
        Data = USFHologramDataRegistry::AttachData(Hologram);
    }
    
    return Data;
}

void USFHologramDataService::DisableValidation(AFGHologram* Hologram) {
    if (FSFHologramData* Data = GetOrCreateData(Hologram)) {
        Data->bNeedToCheckPlacement = false;
        Data->bIgnoreLocationUpdates = true;
        
        UE_LOG(LogSmartFoundations, VeryVerbose, TEXT("DisableValidation: Disabled validation for %s"), 
            *Hologram->GetName());
    }
}

void USFHologramDataService::EnableValidation(AFGHologram* Hologram) {
    if (FSFHologramData* Data = GetOrCreateData(Hologram)) {
        Data->bNeedToCheckPlacement = true;
        Data->bIgnoreLocationUpdates = false;
    }
}

void USFHologramDataService::MarkAsChild(AFGHologram* ChildHologram, AFGHologram* ParentHologram, ESFChildHologramType ChildType) {
    if (FSFHologramData* Data = GetOrCreateData(ChildHologram)) {
        Data->bIsChildHologram = true;
        Data->ParentHologram = ParentHologram;
        Data->ChildType = ChildType;

        UE_LOG(LogSmartFoundations, VeryVerbose, TEXT("MarkAsChild: Marked %s as child of %s (type: %d)"),
            *ChildHologram->GetName(), *ParentHologram->GetName(), (int32)ChildType);
    }
}

void USFHologramDataService::StoreRecipe(AFGHologram* Hologram, TSubclassOf<UFGRecipe> Recipe) {
    if (FSFHologramData* Data = GetOrCreateData(Hologram)) {
        Data->StoredRecipe = Recipe;
        
        UE_LOG(LogSmartFoundations, VeryVerbose, TEXT("StoreRecipe: Stored recipe %s in hologram %s"), 
            *GetNameSafe(Recipe.Get()), *Hologram->GetName());
    }
}

TSubclassOf<UFGRecipe> USFHologramDataService::GetStoredRecipe(AFGHologram* Hologram) {
    if (FSFHologramData* Data = USFHologramDataRegistry::GetData(Hologram)) {
        return Data->StoredRecipe;
    }
    return nullptr;
}

void USFHologramDataService::OnHologramDestroyed(AFGHologram* Hologram) {
    USFHologramDataRegistry::ClearData(Hologram);
}
