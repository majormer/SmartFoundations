// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "Holograms/Core/SFBuildableChildHologram.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Features/Scaling/Holograms/SFFloodlightPreviewHologram.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFSelectedPreviewMeshesTest, "SmartFoundations.Scaling.SelectedPreviewMeshes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFSelectedPreviewMeshesTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Isolated preview world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	auto* Source = World->SpawnActor<ASFBuildableChildHologram>();
	auto* Cell = World->SpawnActor<ASFFloodlightPreviewHologram>();
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Source"), Source) || !TestNotNull(TEXT("Scaling cell"), Cell)
		|| !TestNotNull(TEXT("Mesh"), Cube)) return false;

	for (AActor* Actor : TArray<AActor*>{Source, Cell})
	{
		if (!Actor->GetRootComponent())
		{
			auto* Root = NewObject<USceneComponent>(Actor);
			Actor->SetRootComponent(Root);
			Actor->AddInstanceComponent(Root);
			Root->RegisterComponent();
		}
	}
	auto AddMesh = [Cube](AActor* Owner)
	{
		auto* Mesh = NewObject<UStaticMeshComponent>(Owner);
		Mesh->SetupAttachment(Owner->GetRootComponent());
		Mesh->SetStaticMesh(Cube);
		Owner->AddInstanceComponent(Mesh);
		Mesh->RegisterComponent();
		return Mesh;
	};
	auto* Body = AddMesh(Source);
	auto* Head = AddMesh(Source);
	auto* Default = AddMesh(Cell);
	TArray<UStaticMeshComponent*> Selected{Body, Head};
	TArray<TObjectPtr<UStaticMeshComponent>> Copies;
	Head->SetMaterial(0, UMaterial::GetDefaultMaterial(MD_Surface));
	for (double Yaw : {0., 90., 180., 270., 37.})
	{
		const FTransform SourcePose(FRotator(0., Yaw, 0.), FVector(15.25, -237.75, 387.));
		const FTransform CellPose(FRotator(0., Yaw + 90., 0.), FVector(940.5, 147.25, -20.));
		const FTransform LocalHead(FRotator(17., -23., Yaw / 6.), FVector(23., -84., 255.));
		Source->SetActorTransform(SourcePose);
		Cell->SetActorTransform(CellPose);
		Head->SetRelativeTransform(LocalHead);
		Cell->SyncSelectedMeshPreviews(*Source, Selected, Copies);
		if (!TestEqual(TEXT("Each selected mesh has one copy"), Copies.Num(), 2)) return false;
		TestFalse(TEXT("Default mesh is hidden"), Default->IsVisible());
		TestTrue(TEXT("Default mesh is hidden in game"), Default->bHiddenInGame);
		TestTrue(TEXT("Head pose uses the copy's origin and direction"),
			Copies[1]->GetComponentTransform().Equals(LocalHead * CellPose, 0.01));
		TestTrue(TEXT("Mesh asset"), Copies[1]->GetStaticMesh() == Cube);
		TestEqual(TEXT("Material follows the selected mesh"), Copies[1]->GetMaterial(0), Head->GetMaterial(0));
		TestEqual(TEXT("Preview has no collision"), Copies[1]->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		TestTrue(TEXT("Native hologram mesh tag"), Copies[1]->ComponentTags.Contains(Cell->HOLOGRAM_MESH_TAG));
	}
	UStaticMeshComponent* OldHead = Copies[1];
	Selected.Pop();
	Cell->SyncSelectedMeshPreviews(*Source, Selected, Copies);
	TestFalse(TEXT("Deselected head is hidden"), OldHead->IsVisible());
	TestTrue(TEXT("Deselected head stays hidden in game"), OldHead->bHiddenInGame);
	Selected.Add(Head);
	Head->SetVisibility(true);
	Head->SetHiddenInGame(false);
	Cell->SyncSelectedMeshPreviews(*Source, Selected, Copies);
	TestTrue(TEXT("Re-selected head reuses the same component"), OldHead == Copies[1]);
	TestTrue(TEXT("Re-selected head is visible"), OldHead->IsVisible() && !OldHead->bHiddenInGame);
	Cell->ApplyPreviewMeshMaterialState(Copies, EHologramMaterialState::HMS_ERROR);
	TestTrue(TEXT("Placement material enables the stencil"), OldHead->bRenderCustomDepth);
	TestEqual(TEXT("Uses native stencil for the placement state"), OldHead->CustomDepthStencilValue,
		static_cast<int32>(Cell->GetStencilForHologramMaterialState(EHologramMaterialState::HMS_ERROR)));
	Cell->Destroy();
	TestFalse(TEXT("Destroying the preview unregisters its mesh"), OldHead->IsRegistered());
	return true;
}
#endif
