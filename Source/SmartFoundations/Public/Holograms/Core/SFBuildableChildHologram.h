// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#pragma once

#include "CoreMinimal.h"
#include "Hologram/FGBuildableHologram.h"
#include "Data/SFHologramDataRegistry.h"
#include "SFBuildableChildHologram.generated.h"

class UStaticMeshComponent;

/**
 * Generic Smart! child hologram for buildings with special placement requirements.
 * Used for building types whose CheckValidPlacement() override would fail on children
 * (e.g., ceiling lights require ceiling snap, wall floodlights require wall snap).
 *
 * Follows the deferred-construction spawn pattern:
 * 1. SpawnActor with bDeferConstruction
 * 2. SetBuildClass + SetRecipe (triggers mesh/visual creation)
 * 3. FinishSpawning
 * 4. AddChild to parent
 * 5. DisableValidation + MarkAsChild via USFHologramDataService
 * 6. Disable collisions and tick post-spawn
 *
 * Issue #200: Created for ceiling lights, wall floodlights, and any future
 * building type whose children can't satisfy parent's placement constraints.
 */
UCLASS()
class SMARTFOUNDATIONS_API ASFBuildableChildHologram : public AFGBuildableHologram
{
	GENERATED_BODY()

public:
	ASFBuildableChildHologram();

	/** Spawn a fixed-buildable proxy with native meshes, connectors and recipe cost.
	 * NAME_None leaves it standalone (Walking); a name attaches it to the scaling parent. */
	static ASFBuildableChildHologram* SpawnPreview(AFGHologram* Seed, const FTransform& Pose,
		ESFChildHologramType ChildType, FName ChildName = NAME_None,
		TSubclassOf<ASFBuildableChildHologram> PreviewClass = nullptr);

	/** Always-valid placement — children are positioned by Smart!, not vanilla snapping */
	virtual void CheckValidPlacement() override;

	/** Skip clearance checks — children don't need independent clearance validation */
	virtual void CheckClearance() override;

	/** Block parent from repositioning this child — Smart! handles positioning via SetActorLocation */
	virtual void SetHologramLocationAndRotation(const FHitResult& hitResult) override;
	virtual bool ShouldActorBeConsideredForGuidelines(AActor* Actor) const override;

	/** Delegate to vanilla buildable construction using mBuildClass */
	virtual AActor* Construct(TArray<AActor*>& out_children, FNetConstructionID constructionID) override;

	/** Cleanup data structure on destruction */
	virtual void Destroyed() override;

	/** Public setter for build class (mBuildClass is protected on AFGBuildableHologram) */
	void SetChildBuildClass(UClass* InBuildClass) { mBuildClass = InBuildClass; }

public:
	/** [#497] Block vanilla's locked-parent nudge cascade — it bypasses SetHologramLocationAndRotation
	 *  and dragged every extend child to world origin each tick (see the .cpp override). */
	virtual void SetHologramNudgeLocation() override;

protected:
	/** Mirror the native family's selected meshes onto this cell, reusing its existing copies. */
	void SyncSelectedMeshPreviews(const AFGHologram& Source, TConstArrayView<UStaticMeshComponent*> Selected,
		TArray<TObjectPtr<UStaticMeshComponent>>& Copies);
	void ApplyPreviewMeshMaterialState(TConstArrayView<TObjectPtr<UStaticMeshComponent>> Copies,
		EHologramMaterialState MaterialState) const;

	friend class FSFSelectedPreviewMeshesTest;
};
