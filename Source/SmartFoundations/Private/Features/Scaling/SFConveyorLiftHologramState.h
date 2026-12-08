// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#pragma once
#include "CoreMinimal.h"
class AFGHologram;
class AFGBuildableBlueprintDesigner;
class ASFConveyorLiftPreviewHologram;
struct FSFScalingSpec;
struct FNetConstructionID;

namespace SFConveyorLiftHologramState
{
    void InstallPreviewSnapHook();
    bool IsHandled(const AFGHologram* Root);
    void Sync(AFGHologram* Parent, AFGHologram* Child);
    bool TryGetDimensions(AFGHologram* Root, FVector& OutDimensions);
    bool HasProxyGrid(AFGHologram* Root);
    bool MatchesSelectedPassthroughs(AFGHologram* Root, AFGHologram* Cell, const FTransform& Pose);
    void ReplayFloorFacing(double BodyYaw, TFunctionRef<double(int32)> PlaceFirstEnd);
    bool CanReplayFloorPlacement(AFGHologram* Root, const FHitResult& Hit);
    bool CanReplayFloorOwner(AActor* Floor, AFGBuildableBlueprintDesigner* Designer, const FVector& Normal);
    bool ValidatePreview(ASFConveyorLiftPreviewHologram* Preview, bool& bSpacingOffGrid);
    void ReleasePreview(ASFConveyorLiftPreviewHologram* Preview);
    bool Prepare(AFGHologram* Root, const FSFScalingSpec* Spec = nullptr);
    AFGHologram* FindPreparedCell(AFGHologram* Preview);
    bool ClaimPreparedCell(AFGHologram* Cell, const FNetConstructionID& Id);
    void RecordNativeConfiguration(const AFGHologram* Cell, AActor* Built);
    void ObservePreparedCell(AFGHologram* Cell, AActor* Built);
    bool IsRequestActive();
    class FRequestScope
    {
    public:
        FRequestScope();
        ~FRequestScope();
        FRequestScope(const FRequestScope&) = delete;
        FRequestScope& operator=(const FRequestScope&) = delete;
    private:
        bool bOwnsRequest = false;
    };
}
