// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.

#if WITH_DEV_AUTOMATION_TESTS
#include "Subsystem/SFSubsystem.h"
#include "Subsystem/SFHologramHelperService.h"
#include "Shared/SFSupportGridFrame.h"
#include "Subsystem/SFHologramDataService.h"
#include "Features/Scaling/SFGridCoordComponent.h"
#include "Features/Restore/SFRestoreTypes.h"
#include "Features/Upgrade/SFUpgradeExecutionService.h"
#include "Features/AutoConnect/SFAutoConnectOrchestrator.h"
#include "Features/AutoConnect/SFAutoConnectService.h"
#include "Holograms/Adapters/SFGenericAdapter.h"
#include "Input/SFInputRegistry.h"
#include "Input/FGEnhancedInputComponent.h"
#include "Input/FGInputMappingContext.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "Engine/LocalPlayer.h"
#include "InputAction.h"
#include "InputKeyEventArgs.h"
#include "UserSettings/EnhancedInputUserSettings.h"
#include "UI/SmartSettingsFormWidget.h"
#include "UI/SFInterfaceCapabilities.h"
#include "Hologram/FGConveyorLiftHologram.h"
#include "Hologram/FGConveyorBeltHologram.h"
#include "UObject/UnrealType.h"
#include "Components/SpinBox.h"
#include "Components/Button.h"
#include "Components/CheckBox.h"
#include "Components/SceneComponent.h"
#include "Hologram/FGBuildableHologram.h"
#include "Config/SmartFoundationsModConfiguration.h"
#include "Configuration/Properties/ConfigPropertySection.h"
#include "Configuration/RawFileFormat/Json/JsonRawFormatConverter.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Reflection/BlueprintReflectionLibrary.h"
#include "Serialization/JsonSerializer.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Buildables/FGBuildable.h"
#include "FGRecipe.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeExit.h"
#include "SFLogMacros.h"
#include "Tests/SFBuildHintTestFixture.h"

namespace
{
// Final geometry hides a batch that was started twice. Count the native positioning or
// empty-grid cleanup entries in the exact call that commits a layout.
int32 CountGridRefreshes(TFunctionRef<void()> Edit)
{
    FStringOutputDevice Trace;
    const ELogVerbosity::Type PreviousVerbosity = LogSmartGrid.GetVerbosity();
    GLog->FlushThreadedLogs();
    GLog->AddOutputDevice(&Trace);
    LogSmartGrid.SetVerbosity(ELogVerbosity::VeryVerbose);
    Edit();
    LogSmartGrid.SetVerbosity(PreviousVerbosity);
    GLog->FlushThreadedLogs();
    GLog->RemoveOutputDevice(&Trace);
    const int32 Positioned = Trace.ReplaceInline(TEXT("UpdateChildPositions: Called with "), TEXT(""), ESearchCase::CaseSensitive);
    return Positioned + Trace.ReplaceInline(TEXT("UpdateChildPositions: No children"), TEXT(""), ESearchCase::CaseSensitive);
}

// Read a fresh file through the same SML property deserialization and struct reflection
// used by UConfigManager. The live Settings tree and player configuration are never edited.
bool ReadSavedIncrements(FAutomationTestBase& Test, FSmart_ConfigStruct& Config)
{
    const FString Directory = FPaths::AutomationTransientDir();
    if (!Test.TestTrue(TEXT("Automation preference directory"), IFileManager::Get().MakeDirectory(*Directory, true))) return false;
    const FString File = FPaths::CreateTempFilename(*Directory, TEXT("SmartSpacing"), TEXT(".cfg"));
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*File); };
    if (!Test.TestTrue(TEXT("Write isolated Mod Settings values"), FFileHelper::SaveStringToFile(
        TEXT("{\"BuildingBehavior\":{\"SpacingIncrement\":1.2,\"StepsIncrement\":0.7}}"), *File))) return false;
    FString DiskJson;
    TSharedPtr<FJsonObject> Saved;
    if (!Test.TestTrue(TEXT("Read serialized Mod Settings"), FFileHelper::LoadFileToString(DiskJson, *File)
        && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(DiskJson), Saved) && Saved.IsValid())) return false;

    const auto* Class = LoadClass<USmartFoundationsModConfiguration>(nullptr,
        TEXT("/SmartFoundations/SmartFoundations/Config/Smart_Config.Smart_Config_C"));
    if (!Test.TestNotNull(TEXT("Published Mod Settings Blueprint"), Class)) return false;
    auto* Instance = NewObject<USmartFoundationsModConfiguration>(GetTransientPackage(), Class, NAME_None, RF_Transient);
    auto* Values = Instance->RootSection.Get();
    if (!Test.TestTrue(TEXT("Independent authored property tree"), Values && Values->IsIn(Instance))) return false;
    auto* Building = Cast<UConfigPropertySection>(Values->SectionProperties.FindRef(TEXT("BuildingBehavior")));
    if (!Test.TestTrue(TEXT("Independent instance of the Building Behavior section"), Building && Building->IsIn(Instance))) return false;
    for (const TCHAR* Name : {TEXT("SpacingIncrement"), TEXT("StepsIncrement")})
    {
        const UConfigProperty* Leaf = Building->SectionProperties.FindRef(Name);
        if (!Test.TestTrue(Name, Leaf && Leaf->IsIn(Instance))) return false;
    }
    Values->Deserialize(FJsonRawFormatConverter::ConvertToRawFormat(Values, MakeShared<FJsonValueObject>(Saved)));
    FSmart_ConfigStruct_Sections Sections{};
    const FReflectedObject Fields = UBlueprintReflectionLibrary::ReflectStruct({Sections.StaticStruct(), &Sections});
    Values->FillConfigStructSelf(Fields);
    Fields.CopyWrappedStruct(Sections);
    Config = FSmart_ConfigStruct::FromSections(Sections);
    return true;
}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFScalingSpacingControlsTest, "SmartFoundations.Scaling.SpacingControls",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFScalingSpacingControlsTest::RunTest(const FString& Parameters)
{
    if (!TestNotNull(TEXT("Engine"), GEngine)) return false;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    USFSubsystem* Smart = NewObject<USFSubsystem>(World);
    ON_SCOPE_EXIT
    {
        Smart->GetRecipeManagementService()->Cleanup();
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    APlayerController* Player = World->SpawnActor<APlayerController>();
    if (!TestNotNull(TEXT("Local input controller"), Player)) return false;
    if (!World->GetFirstPlayerController()) World->AddController(Player);
    if (!TestTrue(TEXT("Isolated controller supplies local facing"), World->GetFirstPlayerController() == Player)) return false;
    auto* RemotePlayer = World->SpawnActor<APlayerController>();
    auto* RemotePawn = World->SpawnActor<APawn>();
    if (!TestNotNull(TEXT("Remote controller"), RemotePlayer) || !TestNotNull(TEXT("Remote pawn"), RemotePawn)) return false;
    RemotePlayer->Possess(RemotePawn);
    FSFScalingSpec Remote;
    Remote.bValid = true;
    Remote.BuildClass = AFGBuildable::StaticClass();
    Remote.Counters.GridCounters = FIntVector(-3, 1, 1);
    Remote.Counters.SpacingX = -75;
    Smart->StageScalingSpecForPlayer(RemotePlayer, Remote);
    auto SpawnPreview = [World]()
    {
        auto* Actor = World->SpawnActor<AFGHologram>();
        if (Actor && !Actor->GetRootComponent())
        {
            auto* Root = NewObject<USceneComponent>(Actor);
            Actor->SetRootComponent(Root);
            Root->RegisterComponent();
        }
        return Actor;
    };
    AFGHologram* Parent = SpawnPreview();
    AFGHologram* Child = SpawnPreview();
    AFGHologram* OtherParent = SpawnPreview();
    if (!TestNotNull(TEXT("Parent"), Parent) || !TestNotNull(TEXT("Child"), Child)
        || !TestNotNull(TEXT("Unrelated parent"), OtherParent)) return false;
    Smart->GetHologramHelper()->Initialize(World);
    FSFCounterState Initial;
    Initial.GridCounters = FIntVector(2, 1, 1);
    Smart->UpdateCounterState(Initial);
    Smart->ActiveHologram = Parent;
    Smart->CurrentAdapter = MakeShared<FSFGenericAdapter>(Parent, TEXT("SpacingFixture"));
    Smart->CachedBuildingSize = FVector(800, 400, 100);
    USFGridCoordComponent::AssignCell(Child, FIntVector(1, 0, 0));
    Child->Tags.Add(TEXT("SF_GridChild"));
    Parent->AddChild(Child, Child->GetFName());
    if (!Parent->GetHologramChildren().Contains(Child))
    {
        // The distributed Editor SDK stubs AFGHologram::AddChild. Seed the same existing
        // native membership a game-created grid has, before exercising Smart's update.
        auto* Children = FindFProperty<FArrayProperty>(AFGHologram::StaticClass(), TEXT("mChildren"));
        auto* ChildType = Children ? CastField<FObjectPropertyBase>(Children->Inner) : nullptr;
        if (!TestNotNull(TEXT("Native hologram children"), ChildType)) return false;
        FScriptArrayHelper NativeChildren(Children, Children->ContainerPtrToValuePtr<void>(Parent));
        ChildType->SetObjectPropertyValue(NativeChildren.GetRawPtr(NativeChildren.AddValue()), Child);
    }
    Smart->GetHologramHelper()->SpawnedChildren.Add(Child);
    Smart->AutoConnectService = NewObject<USFAutoConnectService>(Smart);
    Smart->AutoConnectService->Init(Smart);
    auto* Other = Smart->GetOrCreateOrchestrator(OtherParent);
    if (!TestNotNull(TEXT("Independent parent connection owner"), Other)) return false;
    Other->EvaluateGrid(false);
    if (!TestTrue(TEXT("Independent belt evaluation in its normal cooldown"), Other->IsEvaluating())) return false;

    auto* Input = NewObject<UFGEnhancedInputComponent>(Player);
    Player->InputComponent = Input;
    Player->PlayerInput = NewObject<UEnhancedPlayerInput>(Player);
    Player->InitInputSystem();
    auto* LocalPlayer = NewObject<ULocalPlayer>(GEngine);
    LocalPlayer->PlayerController = Player;
    Player->Player = LocalPlayer;
    auto* InputSubsystem = NewObject<UEnhancedInputLocalPlayerSubsystem>(LocalPlayer);
    USFInputRegistry::BindInputActionsToSubsystem(Smart, Input);
    UFGInputMappingContext* Authored = USFInputRegistry::GetSmartInputMappingContext();
    if (!TestNotNull(TEXT("Authored build-gun input mapping"), Authored)) return false;
    auto FindMapping = [&](FName Name)
    {
        return Authored->GetMappings().FindByPredicate([Name](const FEnhancedActionKeyMapping& Mapping)
        {
            return Mapping.Action && Mapping.Action->GetFName() == Name;
        });
    };
    const auto* Mode = FindMapping(TEXT("IA_Smart_Spacing_Mode"));
    const auto* Stagger = FindMapping(TEXT("IA_Smart_Stagger_Mode"));
    const auto* Increase = FindMapping(TEXT("IA_Smart_IncreaseValue"));
    const auto* Decrease = FindMapping(TEXT("IA_Smart_DecreaseValue"));
    const auto* Wheel = FindMapping(TEXT("IA_Smart_MouseWheel"));
    const auto* Cycle = FindMapping(TEXT("IA_Smart_CycleAxis"));
    if (!TestNotNull(TEXT("Spacing hold mapping"), Mode) || !TestNotNull(TEXT("Increase mapping"), Increase)
        || !TestNotNull(TEXT("Decrease mapping"), Decrease) || !TestNotNull(TEXT("Wheel mapping"), Wheel)
        || !TestNotNull(TEXT("Cycle Axis mapping"), Cycle) || !TestNotNull(TEXT("Stagger hold mapping"), Stagger)) return false;
    // The default local-player initialization loads saved settings. Give this transient player
    // its own settings so rebuilding the real input mappings never opens a player's saved profile.
    auto* Settings = NewObject<UEnhancedInputUserSettings>(LocalPlayer);
    auto* SettingsProperty = FindFProperty<FObjectPropertyBase>(InputSubsystem->GetClass(), TEXT("UserSettings"));
    if (!TestNotNull(TEXT("Local player input settings property"), SettingsProperty)) return false;
    SettingsProperty->SetObjectPropertyValue_InContainer(InputSubsystem, Settings);
    FPlayerMappableKeyProfileCreationArgs NewProfile;
    NewProfile.ProfileType = UEnhancedPlayerMappableKeyProfile::StaticClass();
    NewProfile.ProfileStringIdentifier = TEXT("SpacingFixture");
    NewProfile.bSetAsCurrentProfile = true;
    auto* Profile = Settings->CreateNewKeyProfile(NewProfile);
    if (!TestNotNull(TEXT("Transient user key profile"), Profile)
        || !TestTrue(TEXT("Authored context can register in user settings"), Settings->RegisterInputMappingContext(Authored))) return false;
    if (!TestTrue(TEXT("Increase has a player-remappable settings entry"), Increase->IsPlayerMappable())) return false;
    FMapPlayerKeyArgs Remap;
    Remap.MappingName = Increase->GetMappingName();
    Remap.Slot = EPlayerMappableKeySlot::First;
    Remap.NewKey = EKeys::F11;
    FGameplayTagContainer Failures;
    Settings->MapPlayerKey(Remap, Failures);
    if (!TestTrue(TEXT("User profile accepted the alternative key"), Failures.IsEmpty())) return false;
    FModifyContextOptions Rebuild;
    Rebuild.bForceImmediately = true;
    Rebuild.bIgnoreAllPressedKeysUntilRelease = false;
    InputSubsystem->AddMappingContext(Authored, 10, Rebuild);
    auto SendKey = [&](FKey Key, EInputEvent Event, float Value)
    {
        Player->InputKey(FInputKeyEventArgs::CreateSimulated(Key, Event, Value));
        Player->PlayerTick(1.f / 60.f);
    };
    auto Tap = [&](FKey Key)
    {
        SendKey(Key, IE_Pressed, 1.f);
        SendKey(Key, IE_Released, 0.f);
    };
    auto Scroll = [&](float Delta)
    {
        SendKey(Wheel->Key, IE_Axis, Delta);
        SendKey(Wheel->Key, IE_Axis, 0.f);
    };

    const FVector Origin(783.75, -196.5, 423.25);
    auto CheckChild = [&](const FString& Label, int32 Spacing)
    {
        auto* Children = Smart->GetHologramHelper();
        for (int32 Frame = 0; Frame < 4 && Children->IsProgressiveBatchActive(); ++Frame)
            Children->TickProgressiveBatchReposition(1.f / 60.f);
        TestFalse(*FString::Printf(TEXT("%s: work drained"), *Label), Children->IsProgressiveBatchActive());
        TestEqual(*FString::Printf(TEXT("%s: spacing cm"), *Label), Smart->GetCounterState().SpacingX, Spacing);
        TestEqual(*FString::Printf(TEXT("%s: preview cell count"), *Label), Children->GetSpawnedChildren().Num() + 1, 2);
        const FVector Expected = Origin - Parent->GetActorForwardVector() * (800.0 + Spacing);
        TestTrue(*FString::Printf(TEXT("%s: child at %s, got %s"), *Label, *Expected.ToString(),
            *Child->GetActorLocation().ToString()), Child->GetActorLocation().Equals(Expected, .15));
        TestTrue(*FString::Printf(TEXT("%s: child rotation follows parent"), *Label),
            Child->GetActorRotation().Equals(Parent->GetActorRotation(), .1));
        TestTrue(*FString::Printf(TEXT("%s: unrelated belt cooldown preserved"), *Label), Other->IsEvaluating());
    };

    if (!ReadSavedIncrements(*this, Smart->CachedConfig)) return false;
    Smart->RefreshScrollIncrements();
    TestEqual(TEXT("Independent saved step-height increment in centimeters"), Smart->CachedScrollIncrements.StepsCm, 70);
    FSFCounterState PublicEdit = Initial;
    FSFCounterState ResolvedEdit = Initial;
    const auto PublicResult = Smart->GridStateService->DispatchValueAdjust(PublicEdit, 1, -1,
        false, true, false, true, false, Smart->CachedScrollIncrements);
    const auto ResolvedResult = Smart->GridStateService->DispatchScalingAdjustment(ResolvedEdit, 1, -1,
        ESFLatchedTransformMode::Spacing, false, Smart->CachedScrollIncrements);
    TestTrue(TEXT("Public dispatch preserves its original mixed-hold result and default axis"),
        PublicResult == ResolvedResult && PublicEdit.Equals(ResolvedEdit) && PublicEdit.SpacingX != Initial.SpacingX);
    Smart->PlayerRelativeControlsForTest = false;
    const float Yaws[] = {0.f, 90.f, 180.f, 270.f, 37.f};
    SendKey(Mode->Key, IE_Pressed, 1.f);
    if (!TestTrue(TEXT("Holding the mapped key activates Spacing"), Smart->IsSpacingModeActive())) return false;
    FSFCounterState AxisSelection = Initial;
    const FIntVector OriginalGaps(30, -40, 80);
    AxisSelection.SpacingX = OriginalGaps.X;
    AxisSelection.SpacingY = OriginalGaps.Y;
    AxisSelection.SpacingZ = OriginalGaps.Z;
    Smart->UpdateCounterState(AxisSelection);
    TestTrue(TEXT("Classic spacing starts on X"), Smart->GetCounterState().SpacingAxis == ESFScaleAxis::X);
    for (ESFScaleAxis ExpectedAxis : { ESFScaleAxis::Y, ESFScaleAxis::Z, ESFScaleAxis::X })
    {
        Tap(Cycle->Key);
        const FSFCounterState& Current = Smart->GetCounterState();
        TestTrue(TEXT("Classic spacing cycles X, Y, Z, X"), Current.SpacingAxis == ExpectedAxis);
        TestTrue(TEXT("Choosing a spacing axis preserves all gaps"), FIntVector(Current.SpacingX, Current.SpacingY, Current.SpacingZ) == OriginalGaps);
    }
    for (float Yaw : Yaws)
    {
        Parent->SetActorLocationAndRotation(Origin, FRotator(0, Yaw, 0));
        Player->SetControlRotation(FRotator(0, Yaw + 90.f, 0));
        Smart->UpdateCounterState(Initial);
        Tap(EKeys::F11);
        CheckChild(FString::Printf(TEXT("Building-relative remapped key at %.0f degrees"), Yaw), 120);
        Scroll(2.f);
        CheckChild(TEXT("Two wheel notches"), 360);
        Tap(Decrease->Key);
        CheckChild(TEXT("Decrease key"), 240);
    }
    Tap(Increase->Key);
    CheckChild(TEXT("The original increase key no longer moves the child"), 240);

    Smart->PlayerRelativeControlsForTest = true;
    Player->SetControlRotation(Parent->GetActorRotation());
    Smart->UpdateCounterState(Initial);
    Tap(EKeys::F11);
    CheckChild(TEXT("Forward when facing the parent's forward vector"), -120);
    Player->SetControlRotation(Parent->GetActorRotation() + FRotator(0, 180, 0));
    Scroll(1.f);
    CheckChild(TEXT("Wheel resolves the new opposite facing"), 0);
    Player->SetControlRotation(Parent->GetActorRotation() + FRotator(0, 90, 0));
    Tap(EKeys::F11);
    TestEqual(TEXT("Forward resolves to building Y when looking across the row"), Smart->GetCounterState().SpacingY, -120);
    CheckChild(TEXT("Changing Y leaves the X-only row in place"), 0);

    // Compare the same input with and without the lower-priority Stagger key held.
    const FSFCounterState BeforeOverlap = Smart->GetCounterState();
    const auto BeforeRoles = Smart->PlayerRelativeSlots;
    auto PrepareOverlap = [&]()
    {
        Smart->PlayerRelativeSlots = BeforeRoles;
        Smart->UpdateCounterState(Initial);
    };
    PrepareOverlap();
    Tap(Cycle->Key);
    const auto SpacingRole = Smart->GetSpacingRole();
    int32 ExpectedArrowSign;
    const auto ExpectedArrow = Smart->GetEffectiveArrowAxisInput(&ExpectedArrowSign);
    Scroll(1.f);
    const FSFCounterState SpacingOnly = Smart->GetCounterState();
    PrepareOverlap();
    SendKey(Stagger->Key, IE_Pressed, 1.f);
    TestTrue(TEXT("Spacing and Stagger are both held"), Smart->IsSpacingModeActive() && Smart->IsStaggerModeActive());
    FSFBuildHintTestFixture BuildHints;
    if (!BuildHints.Open(*this, Smart)) return false;
    const auto MixedHints = BuildHints.ReadKeys();
    TestTrue(TEXT("Vanilla hint bar advertises Spacing's cycle key"),
        MixedHints.Contains(TEXT("Hint_CycleMode")) && !MixedHints.Contains(TEXT("Hint_StaggerFamily")));
    Tap(Cycle->Key);
    int32 ActualArrowSign;
    TestTrue(TEXT("Cycle advances the same Spacing target while Stagger is held"), Smart->GetSpacingRole() == SpacingRole);
    TestTrue(TEXT("Cycle leaves the lower-priority Stagger family alone"), Smart->GetCounterState().StaggerAxis == Initial.StaggerAxis);
    TestTrue(TEXT("Mixed holds show the Spacing arrow and direction"),
        Smart->GetEffectiveArrowAxisInput(&ActualArrowSign) == ExpectedArrow && ActualArrowSign == ExpectedArrowSign);
    Scroll(1.f);
    TestTrue(TEXT("Mixed holds produce the same grid edit as Spacing alone"), Smart->GetCounterState().Equals(SpacingOnly));
    SendKey(Mode->Key, IE_Released, 0.f);
    TestTrue(TEXT("Releasing Spacing hands adjustment back to Stagger"),
        Smart->GetEffectiveScalingAdjustment() == ESFLatchedTransformMode::Stagger);
    const auto StaggerHints = BuildHints.ReadKeys();
    TestTrue(TEXT("Vanilla hint bar changes to Stack / Flat on Spacing release"),
        StaggerHints.Contains(TEXT("Hint_StaggerFamily")) && !StaggerHints.Contains(TEXT("Hint_CycleMode")));
    const auto ReleasedFamily = Smart->GetCounterState().StaggerAxis;
    Tap(Cycle->Key);
    TestTrue(TEXT("Cycle changes the Stagger family after Spacing releases"), Smart->GetCounterState().StaggerAxis != ReleasedFamily);
    SendKey(Mode->Key, IE_Pressed, 1.f);
    const auto RestoredHints = BuildHints.ReadKeys();
    TestTrue(TEXT("Vanilla hint bar returns to Spacing without re-pressing Stagger"),
        RestoredHints.Contains(TEXT("Hint_CycleMode")) && !RestoredHints.Contains(TEXT("Hint_StaggerFamily")));
    PrepareOverlap();
    Tap(Cycle->Key);
    Scroll(1.f);
    TestTrue(TEXT("Pressing Spacing second produces the same Spacing edit"), Smart->GetCounterState().Equals(SpacingOnly));
    SendKey(Stagger->Key, IE_Released, 0.f);
    Smart->PlayerRelativeSlots = BeforeRoles;
    Smart->UpdateCounterState(BeforeOverlap);

    Settings->UnMapPlayerKey(Remap, Failures);
    if (!TestTrue(TEXT("User profile accepted the unbind"), Failures.IsEmpty())) return false;
    InputSubsystem->RequestRebuildControlMappings(Rebuild);
    Tap(EKeys::F11);
    TestEqual(TEXT("Unbound F11 preserves the selected Y gap"), Smart->GetCounterState().SpacingY, -120);
    CheckChild(TEXT("Unbound F11 preserves the preview"), 0);

    UClass* PanelClass = LoadClass<USmartSettingsFormWidget>(nullptr,
        TEXT("/SmartFoundations/SmartFoundations/UI/Smart_SettingsForm_Widget.Smart_SettingsForm_Widget_C"));
    if (!TestNotNull(TEXT("Authored Smart Panel"), PanelClass)) return false;
    auto OpenPanel = [&]()
    {
        auto* Widget = NewObject<USmartSettingsFormWidget>(World, PanelClass);
        Widget->Initialize();
        Widget->CachedSubsystem = Smart;
        Widget->PlacementContext = Parent;
        Widget->NativeConstruct();
        Widget->PopulateCounterInputsFromState(Smart->GetCounterState());
        Widget->CacheCurrentStateAsApplied();
        return Widget;
    };
    auto* Panel = OpenPanel();
    if (!TestNotNull(TEXT("Authored X spacing field"), Panel->SpacingXInput.Get())
        || !TestNotNull(TEXT("Authored Apply button"), Panel->ApplyBtn.Get())
        || !TestNotNull(TEXT("Authored Apply Immediately checkbox"), Panel->ApplyImmediatelyCheckBox.Get())) return false;
    auto EditMeters = [&](float Meters)
    {
        Panel->SpacingXInput->SetValue(Meters);
        // A user's commit notifies its authored field through this same UMG delegate.
        Panel->SpacingXInput->OnValueChanged.Broadcast(Meters);
    };
    // Staging and discarding fields must not restart an already-positioned grid.
    if (!TestNotNull(TEXT("Authored Close button"), Panel->CloseButton.Get())) return false;
    const FSFCounterState BeforePanel = Smart->GetCounterState();
    for (float Yaw : {0.f, 37.f})
    {
        Parent->SetActorLocationAndRotation(Origin, FRotator(0, Yaw, 0));
        Smart->UpdateCounterState(BeforePanel);
        CheckChild(TEXT("Panel starts with the applied row"), 0);
        Panel->ApplyImmediatelyCheckBox->OnCheckStateChanged.Broadcast(false);
        auto Apply = [&] { Panel->ApplyBtn->OnClicked.Broadcast(); };
        TestEqual(TEXT("Applying unchanged fields leaves the positioned row alone"), CountGridRefreshes(Apply), 0);
        TestEqual(TEXT("A draft alone does not position children"), CountGridRefreshes([&] { EditMeters(1.2f); }), 0);
        TestEqual(TEXT("A genuine spacing edit positions children once"), CountGridRefreshes(Apply), 1);
        CheckChild(TEXT("A genuine Panel edit moves the previewed child"), 120);
        TestEqual(TEXT("Repeated Apply leaves the applied row alone"), CountGridRefreshes(Apply), 0);
        EditMeters(3.6f);
        TestEqual(TEXT("Closing discards an unapplied edit without positioning children"),
            CountGridRefreshes([&] { Panel->CloseButton->OnClicked.Broadcast(); }), 0);
        CheckChild(TEXT("Discard preserves the applied row"), 120);

        TestEqual(TEXT("A deliberate same-state resync still positions children"),
            CountGridRefreshes([&] { Smart->UpdateCounterState(Smart->GetCounterState()); }), 1);
        CheckChild(TEXT("Explicit resync reaches the same child"), 120);
        Smart->UpdateCounterState(BeforePanel);
        Panel = OpenPanel();
    }
    Panel->PlacementContext = OtherParent;
    TestEqual(TEXT("An Apply from an old Panel retains its explicit refresh"),
        CountGridRefreshes([&] { Panel->ApplyBtn->OnClicked.Broadcast(); }), 1);
    TestEqual(TEXT("Closing a stale Panel never restores into the active row"),
        CountGridRefreshes([&] { Panel->CloseButton->OnClicked.Broadcast(); }), 0);
    Panel = OpenPanel();
    FSFCounterState PreciseEdit = BeforePanel;
    PreciseEdit.RotationZ = 1.e-10f;
    TestTrue(TEXT("A tiny rotation is within the ordinary comparison tolerance"), BeforePanel.Equals(PreciseEdit));
    TestEqual(TEXT("A real rotation edit inside tolerance still commits"),
        CountGridRefreshes([&] { Smart->ApplyPlacementEdit(PreciseEdit); }), 1);
    TestTrue(TEXT("The exact small rotation reaches placement state"), Smart->GetCounterState().RotationZ == PreciseEdit.RotationZ);
    PreciseEdit.SpacingAxis = ESFScaleAxis::Z;
    TestEqual(TEXT("Changing the selected axis alone still commits"),
        CountGridRefreshes([&] { Smart->ApplyPlacementEdit(PreciseEdit); }), 1);
    ++PreciseEdit.ValidChildCount;
    TestEqual(TEXT("A different validation count still commits"),
        CountGridRefreshes([&] { Smart->ApplyPlacementEdit(PreciseEdit); }), 1);
    Smart->bWalkModeActive = true;
    TestEqual(TEXT("An equal edit in Walking retains its refresh"),
        CountGridRefreshes([&] { Smart->ApplyPlacementEdit(PreciseEdit); }), 1);
    Smart->bWalkModeActive = false;
    Smart->UpdateCounterState(BeforePanel);
    Panel->ApplyImmediatelyCheckBox->OnCheckStateChanged.Broadcast(false);
    EditMeters(3.6f);
    CheckChild(TEXT("Panel draft"), 0);
    Panel->ApplyBtn->OnClicked.Broadcast();
    CheckChild(TEXT("Panel Apply on the building X axis while facing sideways"), 360);
    EditMeters(8.4f);
    Panel->RevertToLastAppliedState();
    CheckChild(TEXT("Cancel a draft after Apply"), 360);
    Panel->ApplyImmediatelyCheckBox->OnCheckStateChanged.Broadcast(true);
    EditMeters(-1.2f);
    CheckChild(TEXT("Apply Immediately accepts signed meters"), -120);
    TestEqual(TEXT("Per-build edits preserve the persistent increment"), Smart->CachedConfig.SpacingIncrement, 1.2f);
    TestEqual(TEXT("Applying X preserves the other axis"), Smart->GetCounterState().SpacingY, -120);
    FSFScalingSpec RemoteAfter;
    TestTrue(TEXT("Remote instigator consumes its own unchanged dimensions and spacing"),
        Smart->ConsumeScalingSpecForInstigator(RemotePawn, Remote.BuildClass, RemoteAfter)
        && RemoteAfter.Counters.Equals(Remote.Counters));
    CheckChild(TEXT("Consuming remote spec preserves local preview"), -120);

    // A genuine count edit takes the other branch and evicts the now out-of-bounds child.
    Panel->ApplyImmediatelyCheckBox->OnCheckStateChanged.Broadcast(false);
    if (!TestNotNull(TEXT("Authored X count field"), Panel->GridXInput.Get())
        || !TestNotNull(TEXT("Authored X direction toggle"), Panel->GridXDirToggle.Get())
        || !TestNotNull(TEXT("Authored close button"), Panel->CloseButton.Get())) return false;
    USFHologramDataService::StoreRecipe(Parent, UFGRecipe::StaticClass());
    Panel->GridXDirToggle->OnClicked.Broadcast();
    TestEqual(TEXT("One reversed row edit starts one positioning batch"),
        CountGridRefreshes([&] { Panel->ApplyBtn->OnClicked.Broadcast(); }), 1);
    auto* Helper = Smart->GetHologramHelper();
    TestTrue(TEXT("Reversed row has a pending position update"), Helper->IsProgressiveBatchActive());
    TestTrue(TEXT("The retained child inherits the parent's recipe during regeneration"),
        USFHologramDataService::GetStoredRecipe(Child).Get() == UFGRecipe::StaticClass());
    Helper->TickProgressiveBatchReposition(1.f / 60.f);
    TestTrue(TEXT("The same child reaches the opposite side of the rotated parent"),
        Child->GetActorLocation().Equals(Origin + Parent->GetActorForwardVector() * (800.0 - 120.0), .15));
    Panel->GridXDirToggle->OnClicked.Broadcast();
    Panel->GridXInput->SetValue(1);
    TestEqual(TEXT("One Panel count edit cleans up the empty grid once"),
        CountGridRefreshes([&] { Panel->ApplyBtn->OnClicked.Broadcast(); }), 1);
    TestTrue(TEXT("Applied dimension reached the grid"), Smart->GetCounterState().GridCounters == FIntVector(1, 1, 1));
    TestEqual(TEXT("One-cell grid contains only its parent"), Smart->GetHologramHelper()->GetSpawnedChildren().Num(), 0);
    // Loading another large preset changes both axes. With live Slate fields the first
    // SetValue can temporarily display a one-cell grid while the other axis is pending.
    if (!TestNotNull(TEXT("Authored Y count field"), Panel->GridYInput.Get())) return false;
    const auto LiveGridX = Panel->GridXInput->TakeWidget();
    const auto LiveGridY = Panel->GridYInput->TakeWidget();
    const FSFCounterState BeforePreset = Smart->GetCounterState();
    FSFRestorePreset LargePreset;
    LargePreset.CaptureFlags.bGrid = true;
    LargePreset.CaptureFlags.bSpacing = true;
    LargePreset.GridCounters = FIntVector(600, 1, 1);
    LargePreset.SpacingX = 250;
    Panel->ApplyImmediatelyCheckBox->OnCheckStateChanged.Broadcast(true);
    Panel->PopulateSmartPanelFromPreset(LargePreset);
    TestFalse(TEXT("The first large preset suspends Apply Immediately"), Panel->bApplyImmediately);
    LargePreset.GridCounters = FIntVector(1, 600, 1);
    LargePreset.SpacingX = 650;
    TestEqual(TEXT("Loading the second large preset never refreshes a partial live layout"),
        CountGridRefreshes([&] { Panel->PopulateSmartPanelFromPreset(LargePreset); }), 0);
    TestTrue(TEXT("The complete second preset stays in the Panel"),
        Panel->ReadPanelCounterState().GridCounters == LargePreset.GridCounters
        && Panel->ReadPanelCounterState().SpacingX == LargePreset.SpacingX);
    TestTrue(TEXT("The applied preview survives staging both presets"), Smart->GetCounterState().Equals(BeforePreset));
    TestFalse(TEXT("The final large draft still suspends Apply Immediately"), Panel->bApplyImmediately);
    LargePreset.GridCounters = FIntVector(1, 1, 1);
    LargePreset.SpacingX = BeforePreset.SpacingX;
    Panel->PopulateSmartPanelFromPreset(LargePreset);
    TestTrue(TEXT("A later small preset restores the user's Apply Immediately preference"), Panel->bApplyImmediately);
    Panel->ApplyImmediatelyCheckBox->OnCheckStateChanged.Broadcast(false);
    EditMeters(4.8f);
    Panel->CloseButton->OnClicked.Broadcast();
    TestEqual(TEXT("Closing discards the unfinished edit"), Smart->GetCounterState().SpacingX, -120);

    // Vanilla Zoop reduces the Smart grid to its parent and returns before the ordinary
    // child positioning callback. Both the stored counters and cleanup must see that override.
    auto* Zoop = World->SpawnActor<AFGBuildableHologram>();
    if (!TestNotNull(TEXT("Zoop parent"), Zoop)) return false;
    Zoop->SetZoopAmount(FIntVector(1, 0, 0));
    if (Zoop->GetZoopInstanceTransforms().IsEmpty())
    {
        // The distributed Editor SDK stubs SetZoopAmount. Seed the transient native
        // transforms that the game populates before Smart's regeneration sees them.
        const_cast<TArray<FTransform>&>(Zoop->GetZoopInstanceTransforms()).Add(FTransform::Identity);
    }
    Smart->ActiveHologram = Zoop;
    FSFCounterState Attempt = Smart->GetCounterState();
    Attempt.GridCounters = FIntVector(-3, 1, 1);
    TestEqual(TEXT("Native Zoop early return cleans up once"),
        CountGridRefreshes([&] { Smart->ApplyPlacementEdit(Attempt); }), 1);
    TestTrue(TEXT("Native Zoop reduction updates both public views of the grid"),
        Smart->GetGridCounters() == FIntVector(1, 1, 1) && Smart->GetCounterState().GridCounters == FIntVector(1, 1, 1));
    TestTrue(TEXT("Native Zoop cleanup preserves the unrelated parent's pending evaluation"), Other->IsEvaluating());

    // Use the same axis input that the player uses. The distributed Editor stubs the
    // native lock setter, but Smart's ownership of auto-hold is observable in both builds.
    Smart->ActiveHologram = Parent;
    FSFCounterState HoldState;
    Smart->UpdateCounterState(HoldState);
    Smart->ApplyAxisScaling(ESFScaleAxis::Y, -1, TEXT("Auto-hold negative row"));
    TestEqual(TEXT("First reverse step makes a two-cell row"), Smart->GetCounterState().GridCounters.Y, -2);
    TestTrue(TEXT("Negative row acquires auto-hold"), Smart->bAutoHoldActive);
    Smart->ApplyAxisScaling(ESFScaleAxis::Y, 1, TEXT("Auto-hold single cell"));
    TestEqual(TEXT("Reverse row returns to one cell"), Smart->GetCounterState().GridCounters.Y, 1);
    TestTrue(TEXT("Holding Spacing preserves auto-hold on a single cell"), Smart->bAutoHoldActive);
    SendKey(Mode->Key, IE_Released, 0.f);
    TestFalse(TEXT("Releasing the mapped key ends Spacing"), Smart->IsSpacingModeActive());
    Smart->ApplyAxisScaling(ESFScaleAxis::Y, 1, TEXT("Auto-hold forward row"));
    Smart->ApplyAxisScaling(ESFScaleAxis::Y, -1, TEXT("Auto-hold single cell after spacing"));
    TestFalse(TEXT("Single cell releases auto-hold ownership"), Smart->bAutoHoldActive);

    // An ordinary lift offers both Scaling and optional tier replacement. A belt goes
    // straight to its native Upgrade task. Optional eligibility must not suppress Scaling.
    auto* Lift = World->SpawnActor<AFGConveyorLiftHologram>();
    auto* Belt = World->SpawnActor<AFGConveyorBeltHologram>();
    auto* BuildClass = FindFProperty<FClassProperty>(AFGHologram::StaticClass(), TEXT("mBuildClass"));
    auto* Upgrade = NewObject<USFUpgradeExecutionService>(World);
    Upgrade->Initialize(Smart);
    UClass* LiftMk1 = Upgrade->GetBuildableClass(ESFUpgradeFamily::Lift, 1);
    if (!TestNotNull(TEXT("Ordinary lift preview"), Lift) || !TestNotNull(TEXT("Belt preview"), Belt)
        || !TestNotNull(TEXT("Hologram's build class"), BuildClass) || !TestNotNull(TEXT("Mk.1 lift"), LiftMk1)) return false;
    BuildClass->SetObjectPropertyValue_InContainer(Lift, LiftMk1);
    Smart->ActiveHologram = Lift;
    const FSFInterfaceCapabilities LiftTasks = Smart->GetInterfaceCapabilities();
    TestTrue(TEXT("Lift Scaling and optional Upgrade are both available"),
        LiftTasks.DefaultTask == 0 && LiftTasks.Tasks[0].bAvailable && LiftTasks.Tasks[2].bAvailable);
    Smart->ActiveHologram = Belt;
    const FSFInterfaceCapabilities BeltTasks = Smart->GetInterfaceCapabilities();
    TestTrue(TEXT("Native belt Upgrade retains priority over Scaling"),
        BeltTasks.DefaultTask == 2 && !BeltTasks.Tasks[0].bAvailable && BeltTasks.Tasks[2].bAvailable);

    const auto* RecipeMode = FindMapping(TEXT("IA_Smart_RecipeMode"));
    auto* Constructor = LoadClass<AFGBuildable>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/ConstructorMk1/Build_ConstructorMk1.Build_ConstructorMk1_C"));
    auto* Splitter = LoadClass<AFGBuildable>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/CA_Splitter/Build_ConveyorAttachmentSplitter.Build_ConveyorAttachmentSplitter_C"));
    auto* WallSupport = LoadClass<AFGBuildable>(nullptr,
        TEXT("/Game/FactoryGame/Buildable/Factory/PipelineSupportWall/Build_PipelineSupportWall.Build_PipelineSupportWall_C"));
    if (!TestNotNull(TEXT("Recipe/Auto-Connect key"), RecipeMode) || !TestNotNull(TEXT("Constructor"), Constructor)
        || !TestNotNull(TEXT("Conveyor Splitter"), Splitter) || !TestNotNull(TEXT("Pipe wall support"), WallSupport)) return false;

    Smart->ActiveHologram = Parent;
    Smart->TryReleaseHologramLock();
    for (auto* Type : {Constructor, Splitter})
    {
        BuildClass->SetObjectPropertyValue_InContainer(Parent, Type);
        for (const float Yaw : {0.f, 37.f})
        {
            Parent->SetActorLocationAndRotation(Yaw == 0.f ? FVector::ZeroVector : Origin, FRotator(0.f, Yaw, 0.f));
            for (const bool bPlayerLocked : {false, true})
            {
                const FString Case = FString::Printf(TEXT("%s yaw %.0f player lock %d: "), *Type->GetName(), Yaw, bPlayerLocked);
                // The Starter Project stubs LockHologramPosition. Seed its native bit
                // with the existing widget-free helper and observe Smart's own lock decisions.
                Smart->GetHologramHelper()->RestoreChildLock(Parent, bPlayerLocked);
                TestFalse(Case + TEXT("idle wheel belongs to the build gun"), Smart->ShouldSuppressBuildGunScroll(Parent));
                SendKey(RecipeMode->Key, IE_Pressed, 1.f);
                TestEqual(Case + TEXT("factory Recipe mode"), Smart->IsRecipeModeActive(), Type == Constructor);
                TestEqual(Case + TEXT("splitter Auto-Connect mode"), Smart->IsAutoConnectSettingsModeActive(), Type == Splitter);
                TestEqual(Case + TEXT("Smart acquires only a free lock"), Smart->bLockedByModifier, !bPlayerLocked);
                TestTrue(Case + TEXT("U owns the wheel"), Smart->ShouldSuppressBuildGunScroll(Parent));
                Tap(Mode->Key);
                TestEqual(Case + TEXT("releasing Spacing preserves the lock owner"), Smart->bLockedByModifier, !bPlayerLocked);
                TestTrue(Case + TEXT("U still owns the wheel after Spacing releases"), Smart->ShouldSuppressBuildGunScroll(Parent));
                TestFalse(Case + TEXT("another hologram keeps its wheel"), Smart->ShouldSuppressBuildGunScroll(OtherParent));
                SendKey(RecipeMode->Key, IE_Released, 0.f);
                TestFalse(Case + TEXT("final release clears Smart ownership"), Smart->bLockedByModifier);
                TestFalse(Case + TEXT("final release returns wheel to build gun"), Smart->ShouldSuppressBuildGunScroll(Parent));
                if (bPlayerLocked) TestTrue(Case + TEXT("player lock survives release"), Parent->IsHologramLocked());
            }
        }
    }
    Smart->GetHologramHelper()->RestoreChildLock(Parent, false);
    BuildClass->SetObjectPropertyValue_InContainer(Parent, WallSupport);
    SendKey(Mode->Key, IE_Pressed, 1.f);
    {
        SFSupportGridFrame::FScopedNativeRotation NativeRotation(Parent);
        TestFalse(TEXT("Explicit wall-support rotation keeps its native route"), Smart->ShouldSuppressBuildGunScroll(Parent));
    }
    TestTrue(TEXT("Ordinary wall-support Spacing owns its wheel"), Smart->ShouldSuppressBuildGunScroll(Parent));
    SendKey(Mode->Key, IE_Released, 0.f);
    return true;
}
#endif
