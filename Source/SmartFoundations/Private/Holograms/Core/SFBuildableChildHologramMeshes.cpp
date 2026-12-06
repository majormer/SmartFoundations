// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "Holograms/Core/SFBuildableChildHologram.h"
#include "Components/StaticMeshComponent.h"

void ASFBuildableChildHologram::SyncSelectedMeshPreviews(const AFGHologram& Source,
	TConstArrayView<UStaticMeshComponent*> Selected, TArray<TObjectPtr<UStaticMeshComponent>>& Copies)
{
	// These families replace the default geometry on the first successful source selection.
	if (Copies.IsEmpty() && !Selected.IsEmpty())
	{
		TArray<UStaticMeshComponent*> Defaults;
		GetComponents(Defaults);
		for (UStaticMeshComponent* Mesh : Defaults)
		{
			Mesh->SetVisibility(false);
			Mesh->SetHiddenInGame(true);
		}
	}
	while (Copies.Num() < Selected.Num())
	{
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(this);
		Mesh->SetupAttachment(GetRootComponent());
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetComponentTickEnabled(false);
		Mesh->ComponentTags.AddUnique(HOLOGRAM_MESH_TAG);
		AddInstanceComponent(Mesh);
		Mesh->RegisterComponent();
		Copies.Add(Mesh);
	}
	for (int32 Index = 0; Index < Copies.Num(); ++Index)
	{
		UStaticMeshComponent* Copy = Copies[Index];
		if (!Selected.IsValidIndex(Index))
		{
			Copy->SetVisibility(false);
			Copy->SetHiddenInGame(true);
			continue;
		}
		UStaticMeshComponent* Mesh = Selected[Index];
		if (Copy->GetStaticMesh() != Mesh->GetStaticMesh())
			Copy->SetStaticMesh(Mesh->GetStaticMesh());
		const FTransform LocalPose = Mesh->GetComponentTransform().GetRelativeTransform(Source.GetActorTransform());
		if (!Copy->GetRelativeTransform().Equals(LocalPose, 0.01f))
			Copy->SetRelativeTransform(LocalPose);
		for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
		{
			if (Copy->GetMaterial(Slot) != Mesh->GetMaterial(Slot))
				Copy->SetMaterial(Slot, Mesh->GetMaterial(Slot));
		}
		Copy->SetVisibility(Mesh->IsVisible());
		Copy->SetHiddenInGame(Mesh->bHiddenInGame);
	}
}

void ASFBuildableChildHologram::ApplyPreviewMeshMaterialState(TConstArrayView<TObjectPtr<UStaticMeshComponent>> Copies,
	EHologramMaterialState MaterialState) const
{
	const uint8 Stencil = GetStencilForHologramMaterialState(MaterialState);
	for (UStaticMeshComponent* Copy : Copies)
	{
		if (Copy && (!Copy->bRenderCustomDepth || Copy->CustomDepthStencilValue != Stencil))
		{
			Copy->SetRenderCustomDepth(true);
			Copy->SetCustomDepthStencilValue(Stencil);
			Copy->SetCustomDepthStencilWriteMask(ERendererStencilMask::ERSM_Default);
		}
	}
}
