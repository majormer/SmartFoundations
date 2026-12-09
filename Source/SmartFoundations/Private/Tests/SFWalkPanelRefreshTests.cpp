// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#include "UI/SFWalkPanelWidget.h"
#include "Components/SpinBox.h"
#include "Blueprint/WidgetTree.h"
#include "Features/Walk/SFWalkService.h"
#include "Subsystem/SFSubsystem.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Hologram/FGRailroadTrackHologram.h"
#include "Hologram/FGVehiclePathSegmentHologram.h"
#include "Components/SplineComponent.h"
#include "UObject/UnrealType.h"
#include "Misc/AutomationTest.h"
#include "Widgets/SOverlay.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
    USpinBox* FindAdvanceEditor(UWidgetTree& Tree, int32 Segment)
    {
        USpinBox* Found = nullptr;
        Tree.ForEachWidget([&](UWidget* Widget)
        {
            if (USpinBox* Spin = Cast<USpinBox>(Widget))
            {
                for (UObject* Listener : Spin->OnValueChanged.GetAllObjects())
                {
                    auto* Binding = Cast<USFWalkCellBinding>(Listener);
                    if (Binding && Binding->SegmentIndex == Segment && Binding->FieldId == 0) Found = Spin;
                }
            }
        });
        return Found;
    }

    UButton* FindBoundButton(USFWalkPanelWidget& Panel, FName Handler)
    {
        UButton* Found = nullptr;
        Panel.WidgetTree->ForEachWidget([&](UWidget* Widget)
        {
            if (UButton* Button = Cast<UButton>(Widget); Button && Button->OnClicked.Contains(&Panel, Handler))
                Found = Button;
        });
        return Found;
    }

    void VerifyDraftReopen(FAutomationTestBase& Test, USFWalkPanelWidget& Panel, USFSubsystem& Subsystem, USFWalkService& Walk)
    {
        if (!Test.TestTrue(TEXT("Walking panel is registered with the viewport"), Panel.IsInViewport())) return;
        const auto Before = Walk.GetSegmentViews();
        const int32 Active = Before.IndexOfByPredicate([](const FSFWalkSegmentView& View) { return View.bActive; });
        if (!Test.TestTrue(TEXT("Active segment follows its neighbor"), Active > 0)) return;
        const FTransform Head = Walk.GetHeadFrame();
        const float NewAdvanceM = Before[Active].Advance / 100.f + 4.f;
        USpinBox* Editor = FindAdvanceEditor(*Panel.WidgetTree, Active);
        UButton* Close = FindBoundButton(Panel, TEXT("OnClose"));
        if (!Test.TestNotNull(TEXT("Active row has a bound advance editor"), Editor) ||
            !Test.TestNotNull(TEXT("Panel has a bound Close button"), Close)) return;

        Editor->SetValue(NewAdvanceM);
        Close->OnClicked.Broadcast();
        Test.TestTrue(TEXT("Close hides the viewport panel and keeps Walking active"),
            Panel.GetVisibility() == ESlateVisibility::Collapsed && Panel.IsInViewport() && Walk.IsActive());
        Test.TestTrue(TEXT("Hiding a staged edit leaves the route where it was"), Walk.GetHeadFrame().Equals(Head));
        Subsystem.OnToggleSettingsForm();
        Test.TestTrue(TEXT("The ordinary panel action reopens the same Walking panel"),
            Subsystem.IsWalkPanelVisible() && Panel.GetVisibility() == ESlateVisibility::Visible);
        USpinBox* Reopened = FindAdvanceEditor(*Panel.WidgetTree, Active);
        UButton* Apply = FindBoundButton(Panel, TEXT("OnApply"));
        if (!Test.TestNotNull(TEXT("Reopened row has a bound advance editor"), Reopened) ||
            !Test.TestNotNull(TEXT("Reopened panel has a bound Apply button"), Apply)) return;
        Test.TestTrue(TEXT("Reopening rebuilds the row controls"), Reopened != Editor);
        Test.TestEqual(TEXT("Reopened row displays the deferred metres"), Reopened->GetValue(), NewAdvanceM);
        Test.TestEqual(TEXT("Reopening has not committed the distance"), Walk.GetSegmentViews()[Active].Advance, Before[Active].Advance);
        Test.TestTrue(TEXT("Reopening preserves the world-space head frame"), Walk.GetHeadFrame().Equals(Head));

        Apply->OnClicked.Broadcast();
        const auto After = Walk.GetSegmentViews();
        Test.TestEqual(TEXT("Apply commits the edited row in centimetres"), After[Active].Advance, NewAdvanceM * 100.f);
        Test.TestTrue(TEXT("Apply preserves the active segment"), After[Active].bActive);
        const auto& Neighbor = After[Active - 1];
        const auto& Previous = Before[Active - 1];
        Test.TestTrue(TEXT("Apply preserves the preceding segment and its exit heading"),
            Neighbor.Advance == Previous.Advance && Neighbor.TurnDegrees == Previous.TurnDegrees &&
            Neighbor.Rise == Previous.Rise && Neighbor.Shift == Previous.Shift && Neighbor.ExitHeadingDeg == Previous.ExitHeadingDeg);
        // A straight Walking leg advances along negative local X; its own heading does not turn.
        const FVector Expected = Head.GetLocation() - Head.GetUnitAxis(EAxis::X) * 400.;
        Test.TestTrue(TEXT("The four added metres follow the rotated active frame"),
            Walk.GetHeadFrame().GetLocation().Equals(Expected, .1) && Walk.GetHeadFrame().GetRotation().Equals(Head.GetRotation(), .001));
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFWalkPanelRefreshTest,
    "SmartFoundations.Walking.PanelRefreshPreservesEdits",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFWalkPanelRefreshTest::RunTest(const FString& Parameters)
{
    auto* Panel = NewObject<USFWalkPanelWidget>();
    Panel->bApplyImmediately = false;
    // Use real UMG/Slate controls: attaching a lazily built spin box synchronizes
    // its value and broadcasts OnValueChanged even though the player did not edit it.
    auto* Advance = Panel->MakeEditCell(0, 0, 43.f, 1.f, 100.f, 1.f);
    Advance->TakeWidget();
    TestTrue(TEXT("Initial Slate synchronization cannot stage an edit"), Panel->PendingEdits.IsEmpty());
    TestEqual(TEXT("Initial rail advance is retained"), Advance->GetValue(), 43.f);

    Panel->bSuppressLiveEdit = true;
    auto* Turn = Panel->MakeEditCell(1, 1, 90.f, -270.f, 270.f, 5.f);
    TestTrue(TEXT("Nested cell initialization preserves the table rebuild guard"), Panel->bSuppressLiveEdit);
    Turn->OnValueChanged.Broadcast(0.f);
    Panel->CellBindings.Last()->OnCommitted(0.f, ETextCommit::OnCleared);
    TestTrue(TEXT("Rebuild callbacks cannot stage straight/default route values"), Panel->PendingEdits.IsEmpty());
    Panel->bSuppressLiveEdit = false;

    Turn->SetValue(45.f);
    const float* Draft = Panel->PendingEdits.Find(FIntPoint(1, 1));
    TestTrue(TEXT("A real current-cell edit still stages its turn"), Draft && *Draft == 45.f);
    auto* Retired = Panel->CellBindings.Last().Get();
    Panel->CellBindings.Reset();
    Retired->OnChanged(0.f);
    Retired->OnCommitted(0.f, ETextCommit::OnUserMovedFocus);
    Draft = Panel->PendingEdits.Find(FIntPoint(1, 1));
    TestTrue(TEXT("Retired cells cannot overwrite retained edits after Apply rebuilds the table"), Draft && *Draft == 45.f);

    // Exercise actual Apply -> reroute -> Refresh, including native Slate construction,
    // for every shared Walking family. Native SDK routing bodies are stubs: this
    // verifies the authored model and controls, not Shipping spline construction.
    for (const auto Type : {ESFWalkConveyanceType::Belt, ESFWalkConveyanceType::Pipe,
        ESFWalkConveyanceType::Hypertube, ESFWalkConveyanceType::Railroad, ESFWalkConveyanceType::VehiclePath})
    {
        const bool bExerciseReopen = Type == ESFWalkConveyanceType::Belt;
        const auto WorldType = bExerciseReopen ? EWorldType::GamePreview : EWorldType::EditorPreview;
        auto* World = UWorld::CreateWorld(WorldType, false);
        auto& Context = GEngine->CreateNewWorldContext(WorldType);
        Context.SetCurrentWorld(World);
        auto* Subsystem = NewObject<USFSubsystem>(World);
        auto* Walk = NewObject<USFWalkService>(Subsystem);
        Subsystem->WalkService = Walk;
        Walk->bActive = true;
        Walk->ConveyanceType = Type;
        Walk->ActiveIndex = 7;
        if (bExerciseReopen) Walk->OriginFrame = FTransform(FRotator(0, 37, 0), FVector(1234, -5678, 913));
        for (int32 Index = 0; Index < 8; ++Index)
        {
            FSFWalkSegment Segment;
            Segment.Advance = 2400.f + Index * 100.f;
            Segment.TurnDegrees = Index % 2 ? 15.f : -10.f;
            if (bExerciseReopen && Index == Walk->ActiveIndex) Segment.TurnDegrees = 0.f;
            Segment.Rise = Index * 50.f;
            Segment.Shift = -Index * 25.f;
            AFGHologram* NativeSpan = nullptr;
            if (Type == ESFWalkConveyanceType::Railroad)
            {
                auto* Track = World->SpawnActor<AFGRailroadTrackHologram>();
                auto* SplineProperty = FindFProperty<FObjectPropertyBase>(Track->GetClass(), TEXT("mSplineComponent"));
                SplineProperty->SetObjectPropertyValue_InContainer(Track, NewObject<USplineComponent>(Track));
                FindFProperty<FFloatProperty>(Track->GetClass(), TEXT("mMaxLength"))->SetPropertyValue_InContainer(Track, 10000.f);
                NativeSpan = Track;
            }
            else if (Type == ESFWalkConveyanceType::VehiclePath)
            {
                auto* Path = World->SpawnActor<AFGVehiclePathSegmentHologram>();
                FindFProperty<FFloatProperty>(Path->GetClass(), TEXT("mMaxPathLength"))->SetPropertyValue_InContainer(Path, 10000.f);
                NativeSpan = Path;
            }
            if (NativeSpan)
            {
                Segment.Spans.Add(NativeSpan);
                if (Index == 0) Walk->SeedHologram = NativeSpan;
            }
            Walk->Segments.Add(Segment);
        }
        auto* RoutePanel = NewObject<USFWalkPanelWidget>(World);
        RoutePanel->CachedSubsystem = Subsystem;
        RoutePanel->WidgetTree = NewObject<UWidgetTree>(RoutePanel);
        RoutePanel->SegmentListBox = NewObject<UVerticalBox>(RoutePanel);
        RoutePanel->WidgetTree->RootWidget = RoutePanel->SegmentListBox;
        const auto Before = Walk->GetSegmentViews();
        for (int32 Pass = 0; Pass < 2; ++Pass)
        {
            RoutePanel->OnApply();
            RoutePanel->SegmentListBox->TakeWidget();
            const auto After = Walk->GetSegmentViews();
            TestEqual(TEXT("Apply retains all eight segments"), After.Num(), Before.Num());
            TestEqual(TEXT("Apply rebuilds four editors per segment"), RoutePanel->CellBindings.Num(), 32);
            for (int32 Index = 0; Index < Before.Num(); ++Index)
            {
                TestEqual(TEXT("Apply retains authored advance"), After[Index].Advance, Before[Index].Advance);
                TestEqual(TEXT("Apply retains authored turn"), After[Index].TurnDegrees, Before[Index].TurnDegrees);
                TestEqual(TEXT("Apply retains authored rise"), After[Index].Rise, Before[Index].Rise);
                TestEqual(TEXT("Apply retains authored shift"), After[Index].Shift, Before[Index].Shift);
                TestEqual(TEXT("Apply retains derived exit heading"), After[Index].ExitHeadingDeg, Before[Index].ExitHeadingDeg);
            }
        }
        RoutePanel->bApplyImmediately = false;
        RoutePanel->ApplyCellEditLive(3, 1, 40.f);
        RoutePanel->OnApply();
        TestEqual(TEXT("Staged Apply commits the chosen turn"), Walk->GetSegmentViews()[3].TurnDegrees, 40.f);
        TestTrue(TEXT("Staged Apply consumes pending edits"), RoutePanel->PendingEdits.IsEmpty());
        TestEqual(TEXT("Staged Apply preserves another segment"), Walk->GetSegmentViews()[4].TurnDegrees, Before[4].TurnDegrees);
        if (bExerciseReopen)
        {
            // Keep the viewport overlay alive without creating an OS window or opening a map.
            TSharedRef<SOverlay> Overlay = SNew(SOverlay);
            Context.GameViewport = NewObject<UGameViewportClient>(GEngine);
            Context.GameViewport->SetViewportOverlayWidget(nullptr, Overlay);
            Subsystem->WalkPanelWidget = RoutePanel;
            Subsystem->bWalkModeActive = true;
            RoutePanel->AddToViewport(100);
            VerifyDraftReopen(*this, *RoutePanel, *Subsystem, *Walk);
            RoutePanel->RemoveFromParent();
        }
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    }
    return true;
}
#endif
