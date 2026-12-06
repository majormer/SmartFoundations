// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

// SP/MP DIVERGENCE MAP — Observer Preview
// [MP-CLIENT] Publish captures the local builder's visible holograms. Tick skips standalone worlds.
// [MP-SEAM] Net/SFObserverPreviewRPC.cpp carries snapshots from builder to server and from server to observers.
// [MP-AUTH] Relay assembles each builder's revision; SendPendingFragments selects nearby observers.
// [MP-CLIENT] Receive and UpdateVisual render per-builder copies; Tick and Deinitialize retire them.

#include "Features/ObserverPreview/SFObserverPreviewSubsystem.h"

#include "Algo/Reverse.h"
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
#include "Hologram/FGPipelineHologram.h"
#include "Hologram/FGRailroadTrackHologram.h"
#include "Constants/SFAssetPaths.h"
#include "Core/Net/SFRCO.h"
#include "Data/SFHologramDataRegistry.h"
#include "Holograms/Core/SFFactoryHologram.h"
#include "Subsystem/SFSubsystem.h"

namespace
{
    constexpr double PublishInterval = 0.2;
    constexpr double FragmentSendInterval = 0.025;
    constexpr double MinimumRelayInterval = 0.12;
    constexpr double PreviewLifetime = 1.0;
    constexpr double RevisionRetention = 10.0;
    constexpr double ObservationRange = 6000.0;
    constexpr double BuildRange = 8000.0;
    constexpr double NativePositionTolerance = 10.0;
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
            && FSFObserverPreviewSnapshot::IsApprovedMeshPath(Mesh->GetStaticMesh()->GetPathName());
    }

    bool HasAutoConnectPreview(const AFGHologram& Root)
    {
        static const FName BeltTag(TEXT("SF_BeltAutoConnectChild"));
        static const FName PipeTag(TEXT("SF_PipeAutoConnectChild"));
        static const FName PowerTag(TEXT("SF_PowerAutoConnectChild"));
        static const FName StackableTag(TEXT("SF_StackableChild"));
        return Root.GetHologramChildren().ContainsByPredicate([](const AFGHologram* Child)
        {
            if (!IsValid(Child) || Child->IsHidden() || Child->IsDisabled()) return false;
            const FSFHologramData* Data = USFHologramDataRegistry::GetData(Child);
            return (Data && Data->ChildType == ESFChildHologramType::AutoConnect)
                || Child->ActorHasTag(BeltTag) || Child->ActorHasTag(PipeTag)
                || Child->ActorHasTag(PowerTag) || Child->ActorHasTag(StackableTag);
        });
    }

    FSFObserverSplineShape CaptureSpline(const USplineMeshComponent& Mesh)
    {
        FSFObserverSplineShape Shape;
        Shape.Start = FVector3f(Mesh.GetStartPosition());
        Shape.StartTangent = FVector3f(Mesh.GetStartTangent());
        Shape.End = FVector3f(Mesh.GetEndPosition());
        Shape.EndTangent = FVector3f(Mesh.GetEndTangent());
        Shape.Up = FVector3f(Mesh.GetSplineUpDir());
        Shape.StartScale = FVector2f(Mesh.GetStartScale());
        Shape.EndScale = FVector2f(Mesh.GetEndScale());
        Shape.StartOffset = FVector2f(Mesh.GetStartOffset());
        Shape.EndOffset = FVector2f(Mesh.GetEndOffset());
        Shape.StartRoll = Mesh.GetStartRoll();
        Shape.EndRoll = Mesh.GetEndRoll();
        Shape.BoundaryMin = Mesh.GetBoundaryMin();
        Shape.BoundaryMax = Mesh.GetBoundaryMax();
        Shape.ForwardAxis = static_cast<uint8>(Mesh.GetForwardAxis());
        Shape.bSmoothInterpolation = Mesh.bSmoothInterpRollScale;
        return Shape;
    }

    void ConfigureDisplayMesh(AActor& Visual, UStaticMeshComponent& Mesh)
    {
        Mesh.SetMobility(EComponentMobility::Movable);
        Mesh.SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh.SetGenerateOverlapEvents(false);
        Mesh.SetCanEverAffectNavigation(false);
        Mesh.SetRenderInMainPass(false);
        Mesh.SetRenderInDepthPass(false);
        Mesh.SetCastShadow(false);
        Mesh.SetRenderCustomDepth(true);
        Mesh.SetupAttachment(Visual.GetRootComponent());
        Visual.AddInstanceComponent(&Mesh);
    }

    void UpdateSpline(USplineMeshComponent& Mesh, const FSFObserverSplineShape& Shape)
    {
        Mesh.SetForwardAxis(static_cast<ESplineMeshAxis::Type>(Shape.ForwardAxis), false);
        Mesh.SetSplineUpDir(FVector(Shape.Up), false);
        Mesh.SetStartAndEnd(FVector(Shape.Start), FVector(Shape.StartTangent),
            FVector(Shape.End), FVector(Shape.EndTangent), false);
        Mesh.SetStartScale(FVector2D(Shape.StartScale), false);
        Mesh.SetEndScale(FVector2D(Shape.EndScale), false);
        Mesh.SetStartOffset(FVector2D(Shape.StartOffset), false);
        Mesh.SetEndOffset(FVector2D(Shape.EndOffset), false);
        Mesh.SetStartRoll(Shape.StartRoll, false);
        Mesh.SetEndRoll(Shape.EndRoll, false);
        Mesh.SetBoundaryMin(Shape.BoundaryMin, false);
        Mesh.SetBoundaryMax(Shape.BoundaryMax, false);
        Mesh.bSmoothInterpRollScale = Shape.bSmoothInterpolation;
        Mesh.UpdateMesh();
    }

    const TArray<float>& GetWirePrimitiveData(const UStaticMeshComponent& Mesh, const FString& Path)
    {
        static const TArray<float> Empty;
        return Path == SFAssetPaths::PowerLinePreviewMesh && !Mesh.IsA<USplineMeshComponent>()
            ? Mesh.GetCustomPrimitiveData().Data : Empty;
    }

    bool AppendPose(FSFObserverPreviewSnapshot& Snapshot, const FString& Path,
        const FTransform& Transform, EHologramMaterialState State, const TArray<float>& WirePrimitiveData)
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
        Part.WirePrimitiveData = WirePrimitiveData;
        return true;
    }

    void CaptureMeshes(AFGHologram* Root, const USFSubsystem& Smart, FSFObserverPreviewSnapshot& Snapshot)
    {
        TArray<AFGHologram*, TInlineAllocator<32>> Pending;
        TSet<AFGHologram*> Queued;
        const auto QueueHologram = [&](AFGHologram* Hologram)
        {
            if (!IsValid(Hologram) || Hologram->IsHidden() || Hologram->IsDisabled() || Queued.Contains(Hologram)) return true;
            if (Queued.Num() >= MaxScannedHolograms) return false;
            Queued.Add(Hologram);
            Pending.Add(Hologram);
            return true;
        };

        QueueHologram(Root);
        if (!Smart.VisitDetachedBuildPreviews(Root, QueueHologram)) return;

        Algo::Reverse(Pending);
        while (!Pending.IsEmpty())
        {
            AFGHologram* Hologram = Pending.Pop(EAllowShrinking::No);
            const TInlineComponentArray<UStaticMeshComponent*> Meshes(Hologram);
            for (const UStaticMeshComponent* Mesh : Meshes)
            {
                if (!IsVisibleMesh(Mesh)) continue;
                const FString Path = Mesh->GetStaticMesh()->GetPathName();
                const auto State = Hologram->GetHologramMaterialState();
                const auto& WirePrimitiveData = GetWirePrimitiveData(*Mesh, Path);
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
                            && !AppendPose(Snapshot, Path, Transform, State, WirePrimitiveData))
                        {
                            Snapshot = {};
                            return;
                        }
                    }
                }
                else if (!AppendPose(Snapshot, Path, Mesh->GetComponentTransform(), State, WirePrimitiveData))
                {
                    Snapshot = {};
                    return;
                }
                else if (const auto* Spline = Cast<USplineMeshComponent>(Mesh))
                {
                    Snapshot.Parts.Last().Spline = CaptureSpline(*Spline);
                }
            }

            for (AFGHologram* Child : Hologram->GetHologramChildren())
            {
                if (!QueueHologram(Child))
                {
                    Snapshot = {};
                    return;
                }
            }
        }
        if (!Snapshot.HasValidLayout()) Snapshot = {};
    }

    bool BelongsToBuilder(const AFGHologram* Hologram, const APawn* BuilderPawn)
    {
        for (int32 Depth = 0; IsValid(Hologram) && Depth < MaxScannedHolograms; ++Depth)
        {
            if (const auto* Instigator = Hologram->GetConstructionInstigator())
                return Instigator == BuilderPawn;
            Hologram = Hologram->GetParentHologram();
        }
        return false;
    }

    bool MatchesNativeTransform(const FSFObserverMeshPose& Part, const FTransform& Transform)
    {
        // The native preview and Smart snapshot use independently quantized poses.
        constexpr double AngleTolerance = 1.5;
        return Part.Location.Equals(Transform.GetLocation(), NativePositionTolerance)
            && Part.Rotation.Equals(Transform.Rotator(), AngleTolerance)
            && (Part.ScaleHundredths * 0.01).Equals(Transform.GetScale3D(), 0.01);
    }

    bool MatchesNativePose(const FSFObserverMeshPose& Part, const FTransform& Transform,
        const TOptional<FSFObserverSplineShape>& Spline, bool bNativeRail)
    {
        if (Part.Spline.IsSet() != Spline.IsSet() || !MatchesNativeTransform(Part, Transform))
        {
            return false;
        }
        if (!Spline.IsSet()) return true;
        const auto& NativeShape = Spline.GetValue();
        const auto& SmartShape = Part.Spline.GetValue();
        const FTransform SmartTransform(Part.Rotation, Part.Location, Part.ScaleHundredths * 0.01);
        if (NativeShape.ForwardAxis != SmartShape.ForwardAxis
            || !SmartTransform.TransformPosition(FVector(SmartShape.Start))
                .Equals(Transform.TransformPosition(FVector(NativeShape.Start)), NativePositionTolerance))
        {
            return false;
        }
        if (SmartTransform.TransformPosition(FVector(SmartShape.End))
            .Equals(Transform.TransformPosition(FVector(NativeShape.End)), NativePositionTolerance))
        {
            return true;
        }
        // The native tracker can draw its own initial span length while Walking
        // supplies the real route. Replace the matching rail start and direction.
        return bNativeRail
            && FVector::DotProduct(
                SmartTransform.TransformVector(FVector(SmartShape.StartTangent)).GetSafeNormal(),
                Transform.TransformVector(FVector(NativeShape.StartTangent)).GetSafeNormal()) > 0.99;
    }

    FVector SampleSplinePosition(const FSFObserverSplineShape& Shape, const FTransform& Transform, float Alpha)
    {
        const FVector3f Position = FMath::CubicInterp(Shape.Start, Shape.StartTangent,
            Shape.End, Shape.EndTangent, Alpha);
        return Transform.TransformPosition(FVector(Position));
    }

    bool IsPipelineSplineCovered(const FSFObserverPreviewSnapshot& Snapshot, int32 MeshIndex,
        const FTransform& Transform, const FSFObserverSplineShape& Native)
    {
        // Blueprint pipes and Hypertubes can cut the same route into different
        // mesh lengths. Compare points along the span to the shared route.
        constexpr int32 NativeSubdivisions = 4;
        constexpr int32 SmartSubdivisions = 8;
        constexpr double ToleranceSquared = NativePositionTolerance * NativePositionTolerance;
        FVector NativePoints[NativeSubdivisions + 1];
        bool Covered[NativeSubdivisions + 1] = {};
        int32 Remaining = NativeSubdivisions + 1;
        for (int32 I = 0; I <= NativeSubdivisions; ++I)
        {
            NativePoints[I] = SampleSplinePosition(Native, Transform, static_cast<float>(I) / NativeSubdivisions);
        }

        for (const FSFObserverMeshPose& Part : Snapshot.Parts)
        {
            if (Part.MeshIndex != MeshIndex || !Part.Spline.IsSet()
                || Part.Spline->ForwardAxis != Native.ForwardAxis || !MatchesNativeTransform(Part, Transform))
            {
                continue;
            }
            const auto& Shape = Part.Spline.GetValue();
            const FTransform PartTransform(Part.Rotation, Part.Location, Part.ScaleHundredths * 0.01);
            FVector Start = SampleSplinePosition(Shape, PartTransform, 0.0f);
            for (int32 Step = 1; Step <= SmartSubdivisions; ++Step)
            {
                const FVector End = SampleSplinePosition(Shape, PartTransform, static_cast<float>(Step) / SmartSubdivisions);
                for (int32 I = 0; I <= NativeSubdivisions; ++I)
                {
                    if (!Covered[I] && FMath::PointDistToSegmentSquared(NativePoints[I], Start, End) <= ToleranceSquared)
                    {
                        Covered[I] = true;
                        if (--Remaining == 0) return true;
                    }
                }
                Start = End;
            }
        }
        return false;
    }

    bool ReplacesNativeMesh(const FSFObserverPreviewSnapshot& Snapshot, const UStaticMeshComponent& Mesh)
    {
        const FString MeshPath = Mesh.GetStaticMesh()->GetPathName();
        const int32 Index = Snapshot.MeshPaths.Find(MeshPath);
        if (Index == INDEX_NONE)
        {
            // A remote Vehicle Path starts with a short native marker. Its local
            // builder replaces that marker with splines anchored to the hologram.
            static constexpr const TCHAR* VehicleMarker =
                TEXT("/Game/FactoryGame/Buildable/Vehicle/VehiclePath/Meshes/SM_VehicleVisualization_Universal_Holo.SM_VehicleVisualization_Universal_Holo");
            static constexpr const TCHAR* VehicleSpan =
                TEXT("/Game/FactoryGame/Buildable/Vehicle/VehiclePath/Meshes/SM_VehicleVisualization_Universal.SM_VehicleVisualization_Universal");
            if (MeshPath != VehicleMarker || !Mesh.GetOwner()) return false;
            const int32 SpanIndex = Snapshot.MeshPaths.Find(VehicleSpan);
            if (SpanIndex == INDEX_NONE) return false;
            const FVector Anchor = Mesh.GetOwner()->GetActorLocation();
            return Snapshot.Parts.ContainsByPredicate([SpanIndex, &Anchor](const FSFObserverMeshPose& Part)
            {
                return Part.MeshIndex == SpanIndex && Part.Spline.IsSet()
                    && Part.Location.Equals(Anchor, NativePositionTolerance);
            });
        }
        TOptional<FSFObserverSplineShape> Spline;
        if (const auto* NativeSpline = Cast<USplineMeshComponent>(&Mesh))
            Spline = CaptureSpline(*NativeSpline);
        const bool bNativeRail = Mesh.GetOwner() && Mesh.GetOwner()->IsA<AFGRailroadTrackHologram>();
        const auto Matches = [&](const FTransform& Transform)
        {
            return Snapshot.Parts.ContainsByPredicate([&](const FSFObserverMeshPose& Part)
            {
                return Part.MeshIndex == Index && MatchesNativePose(Part, Transform, Spline, bNativeRail);
            });
        };
        if (const auto* Instances = Cast<UInstancedStaticMeshComponent>(&Mesh))
        {
            const int32 Count = Instances->GetInstanceCount();
            if (Count <= 0 || Count > FSFObserverPreviewSnapshot::MaxParts) return false;
            for (int32 Instance = 0; Instance < Count; ++Instance)
            {
                FTransform Transform;
                if (!Instances->GetInstanceTransform(Instance, Transform, true) || !Matches(Transform)) return false;
            }
            return true;
        }
        const FTransform& Transform = Mesh.GetComponentTransform();
        return Matches(Transform) || (Spline.IsSet() && Mesh.GetOwner() && Mesh.GetOwner()->IsA<AFGPipelineHologram>()
            && IsPipelineSplineCovered(Snapshot, Index, Transform, Spline.GetValue()));
    }

    void QueueFragments(const FSFObserverPreviewSnapshot& Snapshot, TArray<FSFObserverPreviewSnapshot>& Outgoing)
    {
        Outgoing = Snapshot.Split();
        Algo::Reverse(Outgoing);
    }

    bool CanRelayPreview(const USFSubsystem* Smart, AFGPlayerController* Builder, const FVector& Origin,
        const FSFObserverPreviewSnapshot& Snapshot)
    {
        if (Snapshot.Parts.IsEmpty()) return true;
        if (!Smart || !Smart->IsSmartEnabledForPlayer(Builder) || !GetBuildState(Builder)) return false;
        return !Snapshot.Parts.ContainsByPredicate([&Origin](const FSFObserverMeshPose& Part)
        {
            return Part.Location.ContainsNaN() || Part.Rotation.ContainsNaN() || Part.MaterialState >= 3
                || FVector::DistSquared(Origin, Part.Location) > FMath::Square(BuildRange);
        });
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
    if (Now < NextPublish)
    {
        SendPendingFragments(Now);
        return;
    }
    NextPublish = Now + PublishInterval;

    for (auto It = PendingMeshes.CreateIterator(); It; ++It)
    {
        if (!It.Value()->IsLoadingInProgress()) It.RemoveCurrent();
    }
    for (auto It = Observed.CreateIterator(); It; ++It)
    {
        It.Value().Assembly.Expire(Now);
        if (Now >= It.Value().ExpiresAt)
        {
            UpdateVisual(It.Value(), {});
            // Keep cleared revisions through the lifetime of in-flight snapshots.
            if (Now >= It.Value().ExpiresAt + RevisionRetention) It.RemoveCurrent();
        }
    }
    for (auto It = RelayStates.CreateIterator(); It; ++It)
    {
        if (!It.Key().IsValid()) It.RemoveCurrent();
        else It.Value().Assembly.Expire(Now);
    }

    if (GetWorld()->GetNetMode() != NM_DedicatedServer) Publish();
    SendPendingFragments(Now);
}

void USFObserverPreviewSubsystem::Deinitialize()
{
    for (auto& Entry : Observed) UpdateVisual(Entry.Value, {});
    Observed.Empty();
    RelayStates.Empty();
    OutgoingPublish.Reset();
    PendingMeshes.Empty();
    Super::Deinitialize();
}

void USFObserverPreviewSubsystem::Publish()
{
    auto* Controller = Cast<AFGPlayerController>(GetWorld()->GetFirstPlayerController());
    auto* Smart = USFSubsystem::Get(this);
    if (!Controller || !Controller->IsLocalController() || !Smart) return;
    if (!Controller->GetRemoteCallObjectOfClass<USFRCO>()) return;

    const auto* State = GetBuildState(Controller);
    auto* Root = State ? State->GetHologram() : nullptr;
    FSFObserverPreviewSnapshot Snapshot;
    // The local build gun already identifies which preview belongs to this controller.
    if (IsValid(Root)
        && Smart->IsSmartEnabledForPlayer(Controller)
        && (Smart->IsExtendModeActive() || Smart->IsRestoredExtendModeActive()
            || Smart->IsWalkModeActive() || Smart->GetGridCounters() != FIntVector(1, 1, 1)
            || HasAutoConnectPreview(*Root)))
    {
        CaptureMeshes(Root, *Smart, Snapshot);
    }
    if (Snapshot.Parts.IsEmpty())
    {
        if (ClearUpdates == 0) return;
        --ClearUpdates;
    }
    else
    {
        // Finish the in-flight frame before starting a newer layout. A clear
        // replaces the pending frame immediately.
        if (!OutgoingPublish.IsEmpty()) return;
        // A dropped empty packet is also covered by the receiver's expiry.
        ClearUpdates = 3;
    }
    if (++PublishRevision == 0) ++PublishRevision;
    Snapshot.Revision = PublishRevision;
    QueueFragments(Snapshot, OutgoingPublish);
}

void USFObserverPreviewSubsystem::Relay(AFGPlayerController* Builder, const FSFObserverPreviewSnapshot& Fragment)
{
    if (!IsValid(Builder) || !Builder->HasAuthority() || Builder->GetWorld() != GetWorld()
        || GetWorld()->GetNetMode() == NM_Standalone || !Fragment.HasValidFragment())
    {
        return;
    }
    APawn* Pawn = Builder->GetPawn();
    if (!Pawn) return;

    FRelayState& RelayState = RelayStates.FindOrAdd(Builder);
    const double Now = FPlatformTime::Seconds();
    if (!FSFObserverPreviewSnapshot::IsNewer(Fragment.Revision, RelayState.Revision)) return;
    RelayState.Assembly.Expire(Now);
    const uint32 Pending = RelayState.Assembly.GetPendingRevision();
    if (Fragment.Revision != Pending)
    {
        if (Now < RelayState.NextUpdate || !FSFObserverPreviewSnapshot::IsNewer(Fragment.Revision, Pending)) return;
        RelayState.NextUpdate = Now + MinimumRelayInterval;
    }
    FSFObserverPreviewSnapshot Snapshot;
    if (!RelayState.Assembly.Add(Fragment, RelayState.Revision, Now, Snapshot)) return;
    const FVector Origin = Pawn->GetActorLocation();
    if (!CanRelayPreview(USFSubsystem::Get(this), Builder, Origin, Snapshot)) return;
    // Use an ID scoped to this world and controller. The native PlayerId can be zero for a remote builder.
    if (RelayState.PreviewId == 0)
    {
        if (NextBuilderPreviewId == MAX_int32) return;
        RelayState.PreviewId = ++NextBuilderPreviewId;
    }
    RelayState.Revision = Snapshot.Revision;
    if (Snapshot.Parts.IsEmpty() || RelayState.Outgoing.IsEmpty())
    {
        QueueFragments(Snapshot, RelayState.Outgoing);
    }
}

void USFObserverPreviewSubsystem::SendPendingFragments(double Now)
{
    if (Now < NextFragmentSend) return;
    NextFragmentSend = Now + FragmentSendInterval;
    if (!OutgoingPublish.IsEmpty())
    {
        auto* Controller = Cast<AFGPlayerController>(GetWorld()->GetFirstPlayerController());
        auto* RCO = Controller && Controller->IsLocalController() ? Controller->GetRemoteCallObjectOfClass<USFRCO>() : nullptr;
        if (RCO)
        {
            const auto Fragment = OutgoingPublish.Pop(EAllowShrinking::No);
            RCO->Server_SubmitObserverPreview(Fragment);
        }
        else
        {
            OutgoingPublish.Reset();
        }
    }

    for (auto& Entry : RelayStates)
    {
        auto& State = Entry.Value;
        if (State.Outgoing.IsEmpty()) continue;
        auto* Builder = Entry.Key.Get();
        APawn* Pawn = Builder ? Builder->GetPawn() : nullptr;
        if (!Pawn)
        {
            State.Outgoing.Reset();
            continue;
        }
        const FVector Origin = Pawn->GetActorLocation();
        // A player may move or holster the build gun while the frame drains.
        if (!CanRelayPreview(USFSubsystem::Get(this), Builder, Origin, State.Outgoing.Last()))
        {
            State.Outgoing.Reset();
            continue;
        }
        const auto Fragment = State.Outgoing.Pop(EAllowShrinking::No);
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
                RCO->Client_ReceiveObserverPreview(State.PreviewId, Pawn, Fragment);
                ++Sent;
            }
        }
    }
}

void USFObserverPreviewSubsystem::Receive(int32 BuilderPreviewId, APawn* BuilderPawn, const FSFObserverPreviewSnapshot& Fragment)
{
    if (BuilderPreviewId <= 0 || GetWorld()->GetNetMode() == NM_DedicatedServer
        || !Fragment.HasValidFragment())
    {
        return;
    }
    const double Now = FPlatformTime::Seconds();
    FObservedPreview& Preview = Observed.FindOrAdd(BuilderPreviewId);
    if (Preview.ExpiresAt == 0) Preview.ExpiresAt = Now;

    FSFObserverPreviewSnapshot Snapshot;
    if (!Preview.Assembly.Add(Fragment, Preview.Revision, Now, Snapshot)) return;
    Preview.Revision = Snapshot.Revision;
    Preview.ExpiresAt = Now + PreviewLifetime;
    if (!Snapshot.Parts.IsEmpty() && !Preview.Visual.IsValid())
    {
        int32 Active = 0;
        for (const auto& Entry : Observed) Active += Entry.Value.Visual.IsValid();
        if (Active >= MaxActivePreviews) return;
    }
    UpdateVisual(Preview, Snapshot);
    if (!Snapshot.Parts.IsEmpty()) UpdateNativeRendering(Preview, BuilderPawn, Snapshot);
}

void USFObserverPreviewSubsystem::UpdateNativeRendering(FObservedPreview& Preview, const APawn* BuilderPawn,
    const FSFObserverPreviewSnapshot& Snapshot)
{
    TSet<TWeakObjectPtr<UStaticMeshComponent>> Replaced;
    if (IsValid(BuilderPawn) && Preview.Visual.IsValid() && Preview.bAllMeshesResolved
        && !Snapshot.Parts.IsEmpty())
    {
        for (TActorIterator<AFGHologram> It(GetWorld()); It; ++It)
        {
            if (It->IsHidden() || It->IsDisabled() || !BelongsToBuilder(*It, BuilderPawn)) continue;
            const TInlineComponentArray<UStaticMeshComponent*> Meshes(*It);
            for (UStaticMeshComponent* Mesh : Meshes)
            {
                if (!IsVisibleMesh(Mesh) || !Mesh->IsRegistered() || !ReplacesNativeMesh(Snapshot, *Mesh)) continue;
                Replaced.Add(Mesh);
                if (!Preview.ReplacedNativeMeshes.Contains(Mesh))
                    Preview.ReplacedNativeMeshes.Add(Mesh,
                        {Mesh->bRenderInMainPass != 0, Mesh->bRenderInDepthPass != 0, Mesh->bRenderCustomDepth != 0});
                // These flags affect only rendering. Actor visibility, collision,
                // native state and replication remain owned by the build gun.
                Mesh->SetRenderInMainPass(false);
                Mesh->SetRenderInDepthPass(false);
                Mesh->SetRenderCustomDepth(false);
            }
        }
    }
    for (auto It = Preview.ReplacedNativeMeshes.CreateIterator(); It; ++It)
    {
        if (Replaced.Contains(It.Key())) continue;
        if (auto* Mesh = It.Key().Get())
        {
            Mesh->SetRenderInMainPass(It.Value().bMainPass);
            Mesh->SetRenderInDepthPass(It.Value().bDepthPass);
            Mesh->SetRenderCustomDepth(It.Value().bCustomDepth);
        }
        It.RemoveCurrent();
    }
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
        UpdateNativeRendering(Preview, nullptr, Snapshot);
        if (AActor* Visual = Preview.Visual.Get()) Visual->Destroy();
        Preview.Visual.Reset();
        Preview.Visible = {};
        Preview.bAllMeshesResolved = false;
        Preview.Batches.Reset();
        Preview.SplineMeshes.Reset();
        Preview.WireMeshes.Reset();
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
    int32 SplineCount = 0;
    int32 WireCount = 0;
    for (const auto& Part : Snapshot.Parts)
    {
        UStaticMesh* Mesh = Meshes[Part.MeshIndex];
        if (!Mesh) continue;
        const int32 Stencil = ASFFactoryHologram::GetPreviewStencil(static_cast<EHologramMaterialState>(Part.MaterialState));
        const FTransform Transform(Part.Rotation, Part.Location, Part.ScaleHundredths * 0.01);
        if (Part.Spline.IsSet())
        {
            if (SplineCount == Preview.SplineMeshes.Num()) Preview.SplineMeshes.AddDefaulted();
            auto& Slot = Preview.SplineMeshes[SplineCount++];
            USplineMeshComponent* Spline = Slot.Get();
            if (!Spline)
            {
                Spline = NewObject<USplineMeshComponent>(Visual);
                ConfigureDisplayMesh(*Visual, *Spline);
                Spline->SetbNeverNeedsCookedCollisionData(true);
                Slot = Spline;
            }
            Spline->SetStaticMesh(Mesh);
            Spline->SetWorldTransform(Transform);
            Spline->SetCustomDepthStencilValue(Stencil);
            UpdateSpline(*Spline, Part.Spline.GetValue());
            if (!Spline->IsRegistered()) Spline->RegisterComponent();
            continue;
        }
        if (!Part.WirePrimitiveData.IsEmpty())
        {
            if (WireCount == Preview.WireMeshes.Num()) Preview.WireMeshes.AddDefaulted();
            auto& Slot = Preview.WireMeshes[WireCount++];
            UStaticMeshComponent* Wire = Slot.Get();
            if (!Wire)
            {
                Wire = NewObject<UStaticMeshComponent>(Visual);
                ConfigureDisplayMesh(*Visual, *Wire);
                Slot = Wire;
            }
            Wire->SetStaticMesh(Mesh);
            Wire->SetWorldTransform(Transform);
            Wire->SetCustomDepthStencilValue(Stencil);
            // The native cable material reads per-primitive curve data for this wire.
            if (Wire->GetCustomPrimitiveData().Data.Num() > Part.WirePrimitiveData.Num()) Wire->ResetCustomPrimitiveData();
            Wire->SetCustomPrimitiveDataFloatArray(0, Part.WirePrimitiveData);
            if (!Wire->IsRegistered()) Wire->RegisterComponent();
            continue;
        }
        const FString Key = Snapshot.MeshPaths[Part.MeshIndex] + FString::Printf(TEXT(":%d"), Part.MaterialState);
        ActiveBatches.Add(Key);
        auto& Batch = Preview.Batches.FindOrAdd(Key);
        UInstancedStaticMeshComponent* Instances = Batch.Get();
        if (!Instances)
        {
            Instances = NewObject<UInstancedStaticMeshComponent>(Visual);
            ConfigureDisplayMesh(*Visual, *Instances);
            Instances->SetStaticMesh(Mesh);
            Instances->SetCustomDepthStencilValue(Stencil);
            Instances->RegisterComponent();
            Batch = Instances;
        }
        Instances->AddInstance(Transform, true);
    }
    for (auto It = Preview.Batches.CreateIterator(); It; ++It)
    {
        if (!ActiveBatches.Contains(It.Key()))
        {
            if (auto* Instances = It.Value().Get()) Instances->DestroyComponent();
            It.RemoveCurrent();
        }
    }
    for (int32 Index = SplineCount; Index < Preview.SplineMeshes.Num(); ++Index)
    {
        if (auto* Spline = Preview.SplineMeshes[Index].Get()) Spline->DestroyComponent();
    }
    Preview.SplineMeshes.SetNum(SplineCount);
    for (int32 Index = WireCount; Index < Preview.WireMeshes.Num(); ++Index)
    {
        if (auto* Wire = Preview.WireMeshes[Index].Get()) Wire->DestroyComponent();
    }
    Preview.WireMeshes.SetNum(WireCount);
    Preview.Visible = Snapshot;
}
