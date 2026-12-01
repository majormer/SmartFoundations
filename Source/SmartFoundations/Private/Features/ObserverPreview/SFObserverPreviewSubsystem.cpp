// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Features/ObserverPreview/SFObserverPreviewSubsystem.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Equipment/FGBuildGun.h"
#include "Equipment/FGBuildGunBuild.h"
#include "FGCharacterPlayer.h"
#include "FGPlayerController.h"
#include "Hologram/FGHologram.h"
#include "Core/Net/SFRCO.h"
#include "Holograms/Core/SFFactoryHologram.h"
#include "Subsystem/SFSubsystem.h"

namespace
{
    constexpr double PublishInterval = 0.2;
    constexpr double MinimumRelayInterval = 0.12;
    constexpr double PreviewLifetime = 1.0;
    constexpr double RevisionRetention = 10.0;
    constexpr double ObservationRange = 6000.0;
    constexpr double BuildRange = 8000.0;
    constexpr int32 MaxActivePreviews = 16;
    constexpr int32 MaxScannedHolograms = 128;
    UFGBuildGunStateBuild* GetBuildState(const AFGPlayerController* Controller)
    {
        const auto* Character = Controller ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr;
        const auto* Gun = Character ? Character->GetBuildGun() : nullptr;
        // The build gun's state is the native signal shared with remote controllers.
        // The character equipment query is not the authority's build-mode contract.
        return Gun
            ? Cast<UFGBuildGunStateBuild>(Gun->GetCurrentState())
            : nullptr;
    }

    bool IsVisibleMesh(const UStaticMeshComponent* Mesh)
    {
        return IsValid(Mesh) && Mesh->GetStaticMesh() && Mesh->IsVisible() && !Mesh->bHiddenInGame
            && !Mesh->IsA<USplineMeshComponent>()
            && FSFObserverPreviewSnapshot::IsApprovedMeshPath(Mesh->GetStaticMesh()->GetPathName());
    }

    bool AppendPose(FSFObserverPreviewSnapshot& Snapshot, const FString& Path,
        const FTransform& Transform, EHologramMaterialState State)
    {
        if (Snapshot.Parts.Num() >= FSFObserverPreviewSnapshot::MaxParts) return false;
        int32 MeshIndex = Snapshot.MeshPaths.Find(Path);
        if (MeshIndex == INDEX_NONE)
        {
            if (Snapshot.MeshPaths.Num() >= FSFObserverPreviewSnapshot::MaxMeshes) return false;
            MeshIndex = Snapshot.MeshPaths.Add(Path);
        }
        FSFObserverMeshPose& Part = Snapshot.Parts.AddDefaulted_GetRef();
        Part.Location = Transform.GetLocation();
        Part.Rotation = Transform.Rotator();
        Part.ScaleHundredths = Transform.GetScale3D() * 100.0;
        Part.MeshIndex = static_cast<uint8>(MeshIndex);
        Part.MaterialState = static_cast<uint8>(State);
        return true;
    }

    void CaptureMeshes(AFGHologram* Root, FSFObserverPreviewSnapshot& Snapshot)
    {
        TArray<AFGHologram*, TInlineAllocator<32>> Pending;
        TSet<AFGHologram*> Visited;
        Pending.Add(Root);
        while (!Pending.IsEmpty())
        {
            AFGHologram* Hologram = Pending.Pop(EAllowShrinking::No);
            if (!IsValid(Hologram) || Hologram->IsHidden() || Hologram->IsDisabled() || Visited.Contains(Hologram)) continue;
            Visited.Add(Hologram);

            if (Visited.Num() > MaxScannedHolograms)
            {
                Snapshot = {};
                return;
            }

            const TInlineComponentArray<UStaticMeshComponent*> Meshes(Hologram);
            for (const UStaticMeshComponent* Mesh : Meshes)
            {
                if (!IsVisibleMesh(Mesh)) continue;
                const FString Path = Mesh->GetStaticMesh()->GetPathName();
                const auto State = Hologram->GetHologramMaterialState();
                if (const auto* Instances = Cast<UInstancedStaticMeshComponent>(Mesh))
                {
                    if (Instances->GetInstanceCount() > FSFObserverPreviewSnapshot::MaxParts - Snapshot.Parts.Num())
                    {
                        Snapshot = {};
                        return;
                    }
                    for (int32 Index = 0; Index < Instances->GetInstanceCount(); ++Index)
                    {
                        FTransform Transform;
                        if (Instances->GetInstanceTransform(Index, Transform, true)
                            && !AppendPose(Snapshot, Path, Transform, State))
                        {
                            Snapshot = {};
                            return;
                        }
                    }
                }
                else if (!AppendPose(Snapshot, Path, Mesh->GetComponentTransform(), State))
                {
                    Snapshot = {};
                    return;
                }
            }

            const auto& Children = Hologram->GetHologramChildren();
            if (Pending.Num() + Children.Num() > MaxScannedHolograms)
            {
                Snapshot = {};
                return;
            }
            Pending.Append(Children);
        }
        if (!Snapshot.HasValidLayout()) Snapshot = {};
    }

    bool IsPoseRepresented(const FSFObserverMeshPose& Part, const FTransform& Transform)
    {
        return Part.Location.Equals(Transform.GetLocation(), 2.0)
            && Part.Rotation.Equals(Transform.Rotator(), 0.5)
            && (Part.ScaleHundredths * 0.01).Equals(Transform.GetScale3D(), 0.005);
    }
}

bool USFObserverPreviewSubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const
{
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId USFObserverPreviewSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(USFObserverPreviewSubsystem, STATGROUP_Tickables);
}

void USFObserverPreviewSubsystem::Tick(float DeltaTime)
{
    if (GetWorld()->GetNetMode() == NM_Standalone) return;
    const double Now = FPlatformTime::Seconds();
    if (Now < NextPublish) return;
    NextPublish = Now + PublishInterval;

    for (auto It = PendingMeshes.CreateIterator(); It; ++It)
    {
        if (!It.Value()->IsLoadingInProgress()) It.RemoveCurrent();
    }
    for (auto It = Observed.CreateIterator(); It; ++It)
    {
        if (Now >= It.Value().ExpiresAt)
        {
            UpdateVisual(It.Value(), {});
            // Keep cleared revisions through the lifetime of in-flight snapshots.
            if (Now >= It.Value().ExpiresAt + RevisionRetention) It.RemoveCurrent();
        }
    }
    for (auto It = RelayStates.CreateIterator(); It; ++It)
        if (!It.Key().IsValid()) It.RemoveCurrent();

    if (GetWorld()->GetNetMode() != NM_DedicatedServer) Publish();
}

void USFObserverPreviewSubsystem::Deinitialize()
{
    for (auto& Entry : Observed) UpdateVisual(Entry.Value, {});
    Observed.Empty();
    RelayStates.Empty();
    PendingMeshes.Empty();
    Super::Deinitialize();
}

void USFObserverPreviewSubsystem::Publish()
{
    auto* Controller = Cast<AFGPlayerController>(GetWorld()->GetFirstPlayerController());
    auto* Smart = USFSubsystem::Get(this);
    if (!Controller || !Controller->IsLocalController() || !Smart) return;
    auto* RCO = Controller->GetRemoteCallObjectOfClass<USFRCO>();
    if (!RCO) return;

    const auto* State = GetBuildState(Controller);
    auto* Root = State ? State->GetHologram() : nullptr;
    FSFObserverPreviewSnapshot Snapshot;
    // The local build gun already identifies which preview belongs to this controller.
    if (IsValid(Root)
        && Smart->IsSmartEnabledForPlayer(Controller)
        && (Smart->IsExtendModeActive() || Smart->IsRestoredExtendModeActive()
            || Smart->IsWalkModeActive() || Smart->GetGridCounters() != FIntVector(1, 1, 1)))
    {
        CaptureMeshes(Root, Snapshot);
    }
    if (Snapshot.Parts.IsEmpty())
    {
        if (ClearUpdates == 0) return;
        --ClearUpdates;
    }
    else
    {
        // A dropped empty packet is also covered by the receiver's expiry.
        ClearUpdates = 3;
    }
    if (++PublishRevision == 0) ++PublishRevision;
    Snapshot.Revision = PublishRevision;
    RCO->Server_SubmitObserverPreview(Snapshot);
}

void USFObserverPreviewSubsystem::Relay(AFGPlayerController* Builder, const FSFObserverPreviewSnapshot& Snapshot)
{
    if (!IsValid(Builder) || !Builder->HasAuthority() || Builder->GetWorld() != GetWorld()
        || GetWorld()->GetNetMode() == NM_Standalone || !Snapshot.HasValidLayout())
    {
        return;
    }
    APawn* Pawn = Builder->GetPawn();
    if (!Pawn) return;

    FRelayState& RelayState = RelayStates.FindOrAdd(Builder);
    const double Now = FPlatformTime::Seconds();
    if (Now < RelayState.NextUpdate || !FSFObserverPreviewSnapshot::IsNewer(Snapshot.Revision, RelayState.Revision)) return;
    RelayState.NextUpdate = Now + MinimumRelayInterval;

    const FVector Origin = Pawn->GetActorLocation();
    if (!Snapshot.Parts.IsEmpty())
    {
        const auto* Smart = USFSubsystem::Get(this);
        if (!Smart || !Smart->IsSmartEnabledForPlayer(Builder) || !GetBuildState(Builder)) return;
        for (const auto& Part : Snapshot.Parts)
        {
            if (Part.Location.ContainsNaN() || Part.Rotation.ContainsNaN() || Part.MaterialState >= 3
                || FVector::DistSquared(Origin, Part.Location) > FMath::Square(BuildRange))
            {
                return;
            }
        }
    }
    // Use an ID scoped to this world and controller. The native PlayerId can be zero for a remote builder.
    if (RelayState.PreviewId == 0)
    {
        if (NextBuilderPreviewId == MAX_int32) return;
        RelayState.PreviewId = ++NextBuilderPreviewId;
    }
    RelayState.Revision = Snapshot.Revision;
    int32 Sent = 0;
    for (auto It = GetWorld()->GetPlayerControllerIterator(); It && Sent < MaxActivePreviews; ++It)
    {
        auto* Observer = Cast<AFGPlayerController>(It->Get());
        if (!Observer || Observer == Builder || !Observer->GetPawn()
            || FVector::DistSquared(Origin, Observer->GetPawn()->GetActorLocation()) > FMath::Square(ObservationRange))
        {
            continue;
        }
        if (auto* RCO = Observer->GetRemoteCallObjectOfClass<USFRCO>())
        {
            RCO->Client_ReceiveObserverPreview(RelayState.PreviewId, Snapshot);
            ++Sent;
        }
    }
}

void USFObserverPreviewSubsystem::Receive(int32 BuilderPreviewId, const FSFObserverPreviewSnapshot& Snapshot)
{
    if (BuilderPreviewId <= 0 || GetWorld()->GetNetMode() == NM_DedicatedServer
        || !Snapshot.HasValidLayout())
    {
        return;
    }
    FObservedPreview& Preview = Observed.FindOrAdd(BuilderPreviewId);
    if (!FSFObserverPreviewSnapshot::IsNewer(Snapshot.Revision, Preview.Revision)) return;
    Preview.Revision = Snapshot.Revision;
    Preview.ExpiresAt = FPlatformTime::Seconds() + PreviewLifetime;

    FSFObserverPreviewSnapshot Visible = Snapshot;
    if (!Visible.Parts.IsEmpty())
    {
        for (TActorIterator<AFGHologram> It(GetWorld()); It && !Visible.Parts.IsEmpty(); ++It)
        {
            if (It->IsHidden() || It->IsDisabled()) continue;
            const TInlineComponentArray<UStaticMeshComponent*> Meshes(*It);
            for (const UStaticMeshComponent* Mesh : Meshes)
            {
                if (!IsVisibleMesh(Mesh)) continue;
                const int32 Index = Visible.MeshPaths.Find(Mesh->GetStaticMesh()->GetPathName());
                if (Index == INDEX_NONE) continue;
                auto RemovePose = [&Visible, Index](const FTransform& Transform)
                {
                    Visible.Parts.RemoveAll([Index, &Transform](const FSFObserverMeshPose& Part)
                    {
                        return Part.MeshIndex == Index && IsPoseRepresented(Part, Transform);
                    });
                };
                if (const auto* Instances = Cast<UInstancedStaticMeshComponent>(Mesh))
                {
                    for (int32 Instance = 0; Instance < Instances->GetInstanceCount() && !Visible.Parts.IsEmpty(); ++Instance)
                    {
                        FTransform Transform;
                        if (Instances->GetInstanceTransform(Instance, Transform, true)) RemovePose(Transform);
                    }
                }
                else
                {
                    RemovePose(Mesh->GetComponentTransform());
                }
            }
        }
    }

    if (!Visible.Parts.IsEmpty() && !Preview.Visual.IsValid())
    {
        int32 Active = 0;
        for (const auto& Entry : Observed) Active += Entry.Value.Visual.IsValid();
        if (Active >= MaxActivePreviews) return;
    }
    UpdateVisual(Preview, Visible);
}

UStaticMesh* USFObserverPreviewSubsystem::ResolveMesh(const FString& Path)
{
    if (!FSFObserverPreviewSnapshot::IsApprovedMeshPath(Path)) return nullptr;
    const FSoftObjectPath ObjectPath(Path);
    if (auto* Loaded = Cast<UStaticMesh>(ObjectPath.ResolveObject()))
    {
        PendingMeshes.Remove(Path);
        return Loaded;
    }

    if (PendingMeshes.Contains(Path) || PendingMeshes.Num() >= FSFObserverPreviewSnapshot::MaxMeshes) return nullptr;
    const auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    const FAssetData Asset = Registry.GetAssetByObjectPath(ObjectPath);
    if (Asset.IsValid() && Asset.AssetClassPath == UStaticMesh::StaticClass()->GetClassPathName())
    {
        auto Handle = UAssetManager::GetStreamableManager().RequestAsyncLoad(ObjectPath);
        if (Handle.IsValid()) PendingMeshes.Add(Path, MoveTemp(Handle));
    }
    return nullptr;
}

void USFObserverPreviewSubsystem::UpdateVisual(FObservedPreview& Preview, const FSFObserverPreviewSnapshot& Snapshot)
{
    if (Preview.Visual.IsValid() && Preview.Visible.Parts == Snapshot.Parts
        && Preview.Visible.MeshPaths == Snapshot.MeshPaths
        && Preview.bAllMeshesResolved)
    {
        return;
    }
    if (Snapshot.Parts.IsEmpty())
    {
        if (AActor* Visual = Preview.Visual.Get()) Visual->Destroy();
        Preview.Visual.Reset();
        Preview.Visible = {};
        Preview.bAllMeshesResolved = false;
        Preview.Batches.Reset();
        return;
    }

    AActor* Visual = Preview.Visual.Get();
    if (!Visual)
    {
        FActorSpawnParameters Parameters;
        Parameters.ObjectFlags |= RF_Transient;
        Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        Visual = GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), Snapshot.Parts[0].Location, FRotator::ZeroRotator, Parameters);
        if (!Visual) return;
        Visual->Tags.Add(TEXT("SF_ObserverPreview"));
        Visual->SetActorEnableCollision(false);
        Visual->SetCanBeDamaged(false);
        auto* Root = NewObject<USceneComponent>(Visual);
        Root->SetMobility(EComponentMobility::Movable);
        Visual->SetRootComponent(Root);
        Visual->AddInstanceComponent(Root);
        Root->RegisterComponent();
        Root->SetWorldLocation(Snapshot.Parts[0].Location);
        Preview.Visual = Visual;
    }
    for (const auto& Entry : Preview.Batches)
    {
        if (auto* Instances = Entry.Value.Get()) Instances->ClearInstances();
    }

    TArray<UStaticMesh*, TInlineAllocator<FSFObserverPreviewSnapshot::MaxMeshes>> Meshes;
    for (const auto& Path : Snapshot.MeshPaths) Meshes.Add(ResolveMesh(Path));
    Preview.bAllMeshesResolved = !Meshes.Contains(nullptr);
    TSet<FString> ActiveBatches;
    for (const auto& Part : Snapshot.Parts)
    {
        UStaticMesh* Mesh = Meshes[Part.MeshIndex];
        if (!Mesh) continue;
        const FString Key = Snapshot.MeshPaths[Part.MeshIndex] + FString::Printf(TEXT(":%d"), Part.MaterialState);
        ActiveBatches.Add(Key);
        auto& Batch = Preview.Batches.FindOrAdd(Key);
        UInstancedStaticMeshComponent* Instances = Batch.Get();
        if (!Instances)
        {
            Instances = NewObject<UInstancedStaticMeshComponent>(Visual);
            Instances->SetStaticMesh(Mesh);
            Instances->SetMobility(EComponentMobility::Movable);
            Instances->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Instances->SetGenerateOverlapEvents(false);
            Instances->SetCanEverAffectNavigation(false);
            Instances->SetRenderInMainPass(false);
            Instances->SetRenderInDepthPass(false);
            Instances->SetCastShadow(false);
            Instances->SetRenderCustomDepth(true);
            Instances->SetCustomDepthStencilValue(ASFFactoryHologram::GetPreviewStencil(static_cast<EHologramMaterialState>(Part.MaterialState)));
            Instances->SetupAttachment(Visual->GetRootComponent());
            Visual->AddInstanceComponent(Instances);
            Instances->RegisterComponent();
            Batch = Instances;
        }
        Instances->AddInstance(FTransform(Part.Rotation, Part.Location, Part.ScaleHundredths * 0.01), true);
    }
    for (auto It = Preview.Batches.CreateIterator(); It; ++It)
    {
        if (!ActiveBatches.Contains(It.Key()))
        {
            if (auto* Instances = It.Value().Get()) Instances->DestroyComponent();
            It.RemoveCurrent();
        }
    }
    Preview.Visible = Snapshot;
}
