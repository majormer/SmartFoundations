// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#include "Holograms/Logistics/SFConveyorBeltHologram.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Features/Extend/SFExtendConveyorGuides.h"

void ASFConveyorBeltHologram::RefreshAlignmentGuides(const AFGBuildableHologram& Parent)
{
    const int32 PointCount = mSplineComponent ? mSplineComponent->GetNumberOfSplinePoints() : 0;
    if (PointCount < 2 || IsHidden() || Parent.IsHidden()
        || GetHideGuidelineVisuals() || Parent.GetHideGuidelineVisuals())
    {
        if (bAlignmentGuidesActive)
        {
            ClearGuidelineVisuals();
            AlignmentGuides.Reset();
            bAlignmentGuidesActive = false;
        }
        return;
    }

    const int32 Last = PointCount - 1;
    const FTransform Start(
        (-mSplineComponent->GetDirectionAtSplinePoint(0, ESplineCoordinateSpace::World)).Rotation(),
        mSplineComponent->GetLocationAtSplinePoint(0, ESplineCoordinateSpace::World));
    const FTransform End(
        mSplineComponent->GetDirectionAtSplinePoint(Last, ESplineCoordinateSpace::World).Rotation(),
        mSplineComponent->GetLocationAtSplinePoint(Last, ESplineCoordinateSpace::World));

    constexpr float AlignmentToleranceCm = 1.0f;
    constexpr double RefreshInterval = 0.125;
    const double Now = FPlatformTime::Seconds();
    if (!bAlignmentGuidesActive || Now >= NextAlignmentGuideRefresh
        || !AlignmentGuidePoses[0].Equals(Start, 0.01) || !AlignmentGuidePoses[1].Equals(End, 0.01))
    {
        AlignmentGuidePoses[0] = Start;
        AlignmentGuidePoses[1] = End;
        AlignmentGuides.Reset();

        for (int32 Index = 0; Index < UE_ARRAY_COUNT(AlignmentGuideEndpoints); ++Index)
        {
            if (!AlignmentGuideEndpoints[Index])
            {
                AlignmentGuideEndpoints[Index] = NewObject<UFGFactoryConnectionComponent>(GetTransientPackage(), NAME_None, RF_Transient);
                AlignmentGuideEndpoints[Index]->SetDirection(Index == 0
                    ? EFactoryConnectionDirection::FCD_INPUT : EFactoryConnectionDirection::FCD_OUTPUT);
            }
            UFGFactoryConnectionComponent* Port = AlignmentGuideEndpoints[Index];
            Port->SetWorldTransform(AlignmentGuidePoses[Index]);
            SFExtendConveyorGuides::GatherAt(*this, Port->GetComponentLocation(), MakeArrayView(&Port, 1),
                AlignmentToleranceCm, AlignmentGuides);
        }

        // A coincident connector only yields a zero-length marker. The belt
        // preview already describes its endpoints, so keep real alignment lines.
        AlignmentGuides.RemoveAll([](const FFGHologramGuidelineData& Guide)
        {
            const auto* StartPort = Cast<USceneComponent>(Guide.mGuidelineStartObject.Get());
            const auto* EndPort = Cast<USceneComponent>(Guide.mGuidelineEndObject.Get());
            return !StartPort || !EndPort
                || StartPort->GetComponentLocation().Equals(EndPort->GetComponentLocation(), 0.01);
        });
        UpdateGuidelineVisuals(AlignmentGuides);
        NextAlignmentGuideRefresh = Now + RefreshInterval;
        bAlignmentGuidesActive = true;
        return;
    }

    if (!AlignmentGuides.IsEmpty() && (!mInstancedGuidelineMeshComponent
        || mInstancedGuidelineMeshComponent->GetInstanceCount() == 0 || !mInstancedGuidelineMeshComponent->IsVisible()))
    {
        UpdateGuidelineVisuals(AlignmentGuides);
    }
}
