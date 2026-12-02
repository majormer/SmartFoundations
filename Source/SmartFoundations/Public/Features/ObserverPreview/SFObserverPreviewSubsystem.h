// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#pragma once

#include "CoreMinimal.h"
#include "Features/ObserverPreview/SFObserverPreviewSnapshot.h"
#include "Subsystems/WorldSubsystem.h"
#include "SFObserverPreviewSubsystem.generated.h"

class AFGPlayerController;
class APawn;
class UInstancedStaticMeshComponent;
class USplineMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;
struct FStreamableHandle;

UCLASS()
class USFObserverPreviewSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
    void Tick(float DeltaTime) override;
    TStatId GetStatId() const override;
    void Deinitialize() override;

    void Relay(AFGPlayerController* Builder, const FSFObserverPreviewSnapshot& Fragment);
    void Receive(int32 BuilderPreviewId, APawn* BuilderPawn, const FSFObserverPreviewSnapshot& Fragment);

private:
    struct FRelayState
    {
        int32 PreviewId = 0;
        uint32 Revision = 0;
        double NextUpdate = 0;
        FSFObserverPreviewAssembly Assembly;
        TArray<FSFObserverPreviewSnapshot> Outgoing;
    };
    struct FNativeRenderFlags
    {
        bool bMainPass;
        bool bDepthPass;
        bool bCustomDepth;
    };
    struct FObservedPreview
    {
        uint32 Revision = 0;
        double ExpiresAt = 0;
        FSFObserverPreviewAssembly Assembly;
        FSFObserverPreviewSnapshot Visible;
        bool bAllMeshesResolved = false;
        TWeakObjectPtr<AActor> Visual;
        TMap<TWeakObjectPtr<UStaticMeshComponent>, FNativeRenderFlags> ReplacedNativeMeshes;
        TMap<FString, TWeakObjectPtr<UInstancedStaticMeshComponent>> Batches;
        TArray<TWeakObjectPtr<USplineMeshComponent>> SplineMeshes;
        TArray<TWeakObjectPtr<UStaticMeshComponent>> WireMeshes;
    };

    void Publish();
    void SendPendingFragments(double Now);
    void UpdateVisual(FObservedPreview& Preview, const FSFObserverPreviewSnapshot& Snapshot);
    void UpdateNativeRendering(FObservedPreview& Preview, const APawn* BuilderPawn,
        const FSFObserverPreviewSnapshot& Snapshot);
    UStaticMesh* ResolveMesh(const FString& Path);
    TMap<FString, TSharedPtr<FStreamableHandle>> PendingMeshes;

    TMap<TWeakObjectPtr<AFGPlayerController>, FRelayState> RelayStates;
    TMap<int32, FObservedPreview> Observed;
    TArray<FSFObserverPreviewSnapshot> OutgoingPublish;
    int32 NextBuilderPreviewId = 0;
    uint32 PublishRevision = 0;
    double NextPublish = 0;
    double NextFragmentSend = 0;
    int32 ClearUpdates = 0;
};
