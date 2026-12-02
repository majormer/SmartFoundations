// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#pragma once

#include "CoreMinimal.h"
#include "Hologram/FGConveyorAttachmentHologram.h"
#include "Data/SFHologramDataRegistry.h"
#include "Features/Extend/SFExtendCloneTopology.h"
#include "SFConveyorAttachmentChildHologram.generated.h"

/**
 * Custom conveyor attachment (splitter/merger) hologram that can skip validation.
 * Used by EXTEND feature to spawn child splitters/mergers that don't fail
 * "Surface is too uneven" checks when floating in the air.
 */
UCLASS()
class SMARTFOUNDATIONS_API ASFConveyorAttachmentChildHologram : public AFGConveyorAttachmentHologram
{
    GENERATED_BODY()
    
public:
    ASFConveyorAttachmentChildHologram();
    
    // Override validation to check data structure flags
    virtual void CheckValidPlacement() override;

    // #497 drift-proof: the clone topology owns the transform — block vanilla parent propagation
    // from repositioning this child every frame (same contract as the other *ChildHologram classes).
    virtual void SetHologramLocationAndRotation(const FHitResult& hitResult) override;

    void RefreshAlignmentGuides(const AFGBuildableHologram& Parent);

    // Override Construct to register built distributor for EXTEND wiring
    virtual AActor* Construct(TArray<AActor*>& out_children, FNetConstructionID constructionID) override;
    void SetCapturedDistributorSettings(const FSFCapturedDistributorSettings& Values);
    virtual void ConfigureComponents(class AFGBuildable* Buildable) const override;
    
    // Cleanup data structure on destruction
    virtual void Destroyed() override;
    
protected:
    UPROPERTY()
    FSFCapturedDistributorSettings CapturedDistributorSettings;
    // Check if we should skip validation based on data structure
    bool ShouldSkipValidation() const;

private:
    UPROPERTY(Transient)
    TArray<FFGHologramGuidelineData> AlignmentGuides;
    FTransform AlignmentGuideTransform;
    double NextAlignmentGuideRefresh = 0.0;
    bool bAlignmentGuideRefreshActive = false;

public:
	/** [#497] Block vanilla's locked-parent nudge cascade — it bypasses SetHologramLocationAndRotation
	 *  and dragged every extend child to world origin each tick (see the .cpp override). */
	virtual void SetHologramNudgeLocation() override;

};
