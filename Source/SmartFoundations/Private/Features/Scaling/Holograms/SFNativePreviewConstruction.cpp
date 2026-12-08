// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "Features/Scaling/Holograms/SFNativePreviewConstruction.h"
#include "Subsystem/SFHologramDataService.h"

AActor* SFNativePreviewConstruction::ConstructCell(AFGHologram& Preview, AFGHologram& Parent, FName ChildName,
	void (*SyncSelection)(AFGHologram*, AFGHologram*), TArray<AActor*>& OutChildren, FNetConstructionID ConstructionID)
{
	const FTransform Pose = Preview.GetActorTransform();
	AFGHologram* Native = AFGHologram::SpawnChildHologramFromRecipe(&Preview, ChildName,
		Preview.GetRecipe(), Preview.GetOwner(), Pose.GetLocation(), [&Pose](AFGHologram* Cell)
		{
			Cell->SetActorTransform(Pose);
			Cell->Tags.AddUnique(FName(TEXT("SF_GridChild")));
		});
	if (!IsValid(Native)) return nullptr;
	Native->SetConstructionInstigator(Preview.GetConstructionInstigator());
	USFHologramDataService::MarkAsChild(Native, &Parent, ESFChildHologramType::ScalingGrid);
	SyncSelection(&Parent, Native);
	Native->SetActorTransform(Pose);
	if (Parent.GetBlueprintDesigner()) Native->SetInsideBlueprintDesigner(Parent.GetBlueprintDesigner());
	AActor* Built = Native->Construct(OutChildren, ConstructionID);
	for (AFGHologram* Child : Native->GetHologramChildren())
	{
		if (IsValid(Child)) Child->Destroy();
	}
	if (IsValid(Native)) Native->Destroy();
	return Built;
}
