// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#pragma once

#include "CoreMinimal.h"
#include "UObject/NoExportTypes.h"
#include "SFExtendWiringService.generated.h"

class AActor;
class AFGBuildable;
class AFGBuildableFactory;
class AFGBuildableConveyorBase;
class AFGBuildablePipeline;
class UFGPipeConnectionComponentBase;
class USFSubsystem;
class USFExtendService;

/** Applies post-build Extend connections using the actors recorded by USFExtendService. */
UCLASS()
class SMARTFOUNDATIONS_API USFExtendWiringService : public UObject
{
    GENERATED_BODY()

public:
    USFExtendWiringService();

    /** Initialize with owning subsystem and extend service references */
    void Initialize(USFSubsystem* InSubsystem, USFExtendService* InExtendService);

    /** Shutdown service */
    void Shutdown();

    // ==================== Service Status ====================

    /** Check if service is ready for wiring operations */
    UFUNCTION(BlueprintCallable, Category = "Smart|Extend|Wiring")
    bool IsReady() const { return ExtendService != nullptr; }

    // ==================== E-chain wiring (slice E2a) ====================
    // Moved from USFExtendService; operate on its shared registry maps via ExtendService->.

    /** Clear all connection wiring tracking maps */
    void ClearConnectionWiringMaps();

    /** Compatibility notification. The owning construction operation applies the captured graph. */
    void ConnectAllChainElements(AFGBuildableFactory* NewFactory);

    // ==================== Manifold connections (slice E2 unit G) ====================
    void WireManifoldPipe(AFGBuildablePipeline* BuiltPipe, UFGPipeConnectionComponentBase* SourceConnector, int32 CloneChainId);
    bool CreateManifoldPipe(UFGPipeConnectionComponentBase* FromConnector, UFGPipeConnectionComponentBase* ToConnector);
    AFGBuildableFactory* GetSourceFactory() const;

    // ==================== JSON-based post-build wiring (slice E2 unit I) ====================
    int32 GenerateAndExecuteWiring(AFGBuildableFactory* NewFactory);
    void RegisterJsonBuiltActor(const FString& CloneId, AActor* BuiltActor);
    AFGBuildable* GetBuiltActorByCloneId(const FString& CloneId) const;
    AFGBuildable* GetSourceBuildableByName(const FString& ActorName) const;

    // ==================== Built-child registration + wiring (slice E2 unit F) ====================
    bool HasPendingPostBuildWiring() const;
    void RegisterBuiltConveyor(int32 ChainId, int32 ChainIndex, AFGBuildableConveyorBase* BuiltConveyor, bool bIsInputChain);
    AFGBuildableConveyorBase* GetBuiltConveyor(int32 ChainId, int32 ChainIndex) const;
    void RegisterBuiltDistributor(int32 ChainId, AFGBuildable* BuiltDistributor);
    AFGBuildable* GetBuiltDistributor(int32 ChainId) const;
    FName GetDistributorConnectorName(int32 ChainId) const;
    void SetDistributorConnectorName(int32 ChainId, FName ConnectorName);
    void RegisterBuiltJunction(int32 ChainId, AFGBuildable* BuiltJunction);
    void RegisterBuiltPipe(int32 ChainId, int32 ChainIndex, AFGBuildablePipeline* BuiltPipe, bool bIsInputChain);
    int32 CopyDistributorConfigurations();
    void WireBuiltChildConnections(AFGBuildableFactory* NewFactory);

private:
    /** Owning subsystem */
    UPROPERTY()
    TWeakObjectPtr<USFSubsystem> Subsystem;

    /** Owns the shared construction and connection records. */
    UPROPERTY()
    TObjectPtr<USFExtendService> ExtendService = nullptr;
};
