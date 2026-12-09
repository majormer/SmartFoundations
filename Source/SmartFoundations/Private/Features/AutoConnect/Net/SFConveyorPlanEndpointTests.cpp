// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "SmartFoundations.h"
#include "Misc/AutomationTest.h"
#include "Buildables/FGBuildableConveyorBelt.h"
#include "FGFactoryConnectionComponent.h"
#include "FGRecipe.h"
#include "Resources/FGItemDescriptor.h"
#include "Features/Scaling/SFScalingSpec.h"
#include "Features/AutoConnect/Net/SFConveyorBeltPlan.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFConveyorPlanEndpointRolesTest, "SmartFoundations.AutoConnect.ConveyorPlanEndpointRoles",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFConveyorPlanEndpointRolesTest::RunTest(const FString& Parameters)
{
    // Published Scaling requests contain this reflected struct at both ends of a belt.
    UScriptStruct* Endpoint = FSFConveyorPlanEndpoint::StaticStruct();
    TestEqual(TEXT("Released endpoint type remains addressable"), Endpoint->GetPathName(),
        FString(TEXT("/Script/SmartFoundations.SFConveyorPlanEndpoint")));
    for (const FName Field : {FName(TEXT("ConveyorFrom")), FName(TEXT("ConveyorTo"))})
    {
        const auto* Property = FindFProperty<FStructProperty>(FSFConduitPlanEntry::StaticStruct(), Field);
        TestTrue(*FString::Printf(TEXT("%s retains the shared endpoint type"), *Field.ToString()),
            Property && Property->Struct == Endpoint);
    }

    FSFConduitPlanEntry Entry;
    Entry.Kind = ESFConduitPlanKind::StackableBelt;
    Entry.bExactConveyorEndpoints = true;
    Entry.BuildClass = AFGBuildableConveyorBelt::StaticClass();
    Entry.Recipe = UFGRecipe::StaticClass();
    Entry.SplinePoints.SetNum(2);
    Entry.SplinePoints[1].Location = FVector(500, 0, 0);
    FItemAmount Cost; Cost.ItemClass = UFGItemDescriptor::StaticClass(); Cost.Amount = 3;
    Entry.Cost.Add(Cost);
    Entry.ConveyorFrom.bPresent = true;
    Entry.ConveyorFrom.BuildClass = AFGBuildableConveyorBelt::StaticClass();
    Entry.ConveyorFrom.PortName = TEXT("SnapOnly0");
    Entry.ConveyorFrom.Direction = static_cast<int32>(EFactoryConnectionDirection::FCD_SNAP_ONLY);
    Entry.ConveyorTo = Entry.ConveyorFrom;
    Entry.ConveyorTo.OwnerPose.SetLocation(FVector(500, 0, 0));
    TestTrue(TEXT("Support route preserves bounded native positioning anchors"), Entry.HasBoundedConveyorIntent());
    Entry.Kind = ESFConduitPlanKind::Belt;
    TestFalse(TEXT("Positioning anchors cannot stand in for ordinary factory transfer peers"), Entry.HasBoundedConveyorIntent());
    Entry.Kind = ESFConduitPlanKind::StackableBelt;
    Entry.ConveyorFrom.Direction = static_cast<int32>(EFactoryConnectionDirection::FCD_ANY);
    TestFalse(TEXT("Unresolved flow is not a positioning anchor"), Entry.HasBoundedConveyorIntent());
    Entry.ConveyorFrom.Direction = static_cast<int32>(EFactoryConnectionDirection::FCD_SNAP_ONLY);
    Entry.ConveyorFrom.BuildClass = nullptr;
    TestFalse(TEXT("A selected anchor still requires an exact owner identity"), Entry.HasBoundedConveyorIntent());
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFMixedConveyorQuoteTest, "SmartFoundations.AutoConnect.MixedConveyorQuote",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFMixedConveyorQuoteTest::RunTest(const FString& Parameters)
{
    auto Material = [](int32 Amount)
    {
        FItemAmount Item;
        Item.ItemClass = UFGItemDescriptor::StaticClass();
        Item.Amount = Amount;
        return Item;
    };
    FSFScalingSpec Spec;
    Spec.ConduitPlan.AddDefaulted_GetRef().Cost = {Material(40)};
    for (const int32 LiftCount : {3, 2})
    {
        Spec.LiftRoutes.SetNum(LiftCount);
        for (auto& Lift : Spec.LiftRoutes) Lift.Cost = {Material(8)};
        const int32 Expected = 40 + 8 * LiftCount;
        Spec.ConduitPlanCost = {Material(Expected)};
        TestTrue(TEXT("Whole grid accepts its displayed quote"), FSFConveyorBeltPlan::MatchesPreviewQuote(Spec, {}));
        Spec.ConduitPlanCost = {Material(40)};
        TestFalse(TEXT("Belt-only quote omits the lifts"), FSFConveyorBeltPlan::MatchesPreviewQuote(Spec, {}));
        Spec.ConduitPlanCost = {Material(Expected + 8)};
        TestFalse(TEXT("A repeated lift charge is rejected"), FSFConveyorBeltPlan::MatchesPreviewQuote(Spec, {}));
    }
    Spec.BlueprintLiftSeams.AddDefaulted_GetRef().Cost = {Material(1)};
    Spec.BlueprintVehicleSeams.AddDefaulted_GetRef().Cost = {Material(2)};
    Spec.BlueprintRailCost = {Material(3)};
    Spec.ConduitPlanCost = {Material(66)};
    TestTrue(TEXT("Seams and power spans contribute once"), FSFConveyorBeltPlan::MatchesPreviewQuote(Spec, {Material(4)}));
    Spec.LiftRoutes[0].Cost = {Material(-1), Material(9)};
    TestFalse(TEXT("A negative route cost cannot cancel a positive charge"), FSFConveyorBeltPlan::MatchesPreviewQuote(Spec, {Material(4)}));
    Spec.LiftRoutes[0].Cost = {Material(MAX_int32)};
    TestFalse(TEXT("An unrepresentable quote is refused"), FSFConveyorBeltPlan::MatchesPreviewQuote(Spec, {}));
    return true;
}
#endif
