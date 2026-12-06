// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.
#if WITH_DEV_AUTOMATION_TESTS
#include "Features/Camera/SFCameraIntegrationSubsystem.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Holograms/Core/SFFactoryHologram.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Subsystem/SFSubsystem.h"
#include "UI/SFInterfaceLayoutSubsystem.h"
#include "UObject/UnrealType.h"
#if SF_CAMERA_PROVIDER_AVAILABLE
#include "Features/IModularFeatures.h"
#include "Integration/SmartCameraViewportRegistry.h"

namespace
{
class FCameraTestRegistry final : public ISmartCameraViewportRegistry
{
public:
    explicit FCameraTestRegistry(UWorld* InWorld) : World(InWorld) {}
    UWorld* GetCameraWorld() const override { return World; }
    bool RegisterConsumer(const FString& Name, UObject* Owner, const FText&) override
    {
        Consumer = Owner;
        ++Registrations;
        return Name == TEXT("SmartFoundations");
    }
    bool RegisterView(const FSmartCameraViewId& Id, UObject* Owner, const FSmartCameraViewDefinition& InView) override
    {
        View = InView;
        return Id == FSmartCameraViewId{TEXT("SmartFoundations"), TEXT("build-preview")} && Owner == Consumer;
    }
    bool SetViewFrame(const FSmartCameraViewId&, UObject*, const FSmartCameraTargetFrame& InFrame, AFGHologram* Hologram) override
    {
        Target = Hologram; Frame = InFrame; return true;
    }
    bool DeactivateView(const FSmartCameraViewId&, UObject*) override { Target = nullptr; return true; }
    void UnregisterConsumer(const FString&, UObject*) override { Consumer = nullptr; ++Removals; }
    FSmartCameraViewportSettings GetBuildPreviewDefaults() const override
    {
        FSmartCameraViewportSettings Out; Out.Zoom = 1375; return Out;
    }
    bool ConfigureViewport(int32, UObject*, const FSmartCameraViewportSettings&) override { return false; }
    bool SetViewportTarget(int32, UObject*, const FSmartCameraTargetFrame&) override { return false; }
    bool ClearViewportTarget(int32, UObject*) override { return false; }
    bool ReleaseViewport(int32, UObject*) override { return false; }
    bool GetViewportSettings(int32, FSmartCameraViewportSettings&) const override { return false; }
    bool SetViewPose(const FSmartCameraViewId&, UObject*, const FSmartCameraViewPose&) override { return false; }
    bool RemoveView(const FSmartCameraViewId&, UObject*) override { return false; }
    TArray<FSmartCameraRegisteredView> GetRegisteredViews() const override { return {}; }
    FString GetCurrentSaveIdentifier() const override { return {}; }
    UWorld* World;
    UObject* Consumer = nullptr;
    AFGHologram* Target = nullptr;
    FSmartCameraTargetFrame Frame;
    FSmartCameraViewDefinition View;
    int32 Registrations = 0;
    int32 Removals = 0;
};
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSFCameraOptionalIntegrationTest, "SmartFoundations.Camera.OptionalProviderLifecycle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSFCameraOptionalIntegrationTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT { if (World) { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); } };
    USFSubsystem* Smart = World->GetSubsystem<USFSubsystem>();
    if (!TestNotNull(TEXT("Core Smart subsystem remains available"), Smart)) return false;
    ULocalPlayer* Player = NewObject<ULocalPlayer>(GEngine);
    UGameViewportClient* Viewport = NewObject<UGameViewportClient>(GEngine);
    FObjectProperty* ViewportWorld = FindFProperty<FObjectProperty>(UGameViewportClient::StaticClass(), TEXT("World"));
    if (!TestNotNull(TEXT("Viewport world property"), ViewportWorld)) return false;
    ViewportWorld->SetObjectPropertyValue_InContainer(Viewport, World);
    Player->ViewportClient = Viewport;
    USFInterfaceLayoutSubsystem* Layout = NewObject<USFInterfaceLayoutSubsystem>(Player);
    TestFalse(TEXT("Independent Smart layout starts without a registry"), Layout->HasCamera());
    Layout->RequestEdit();
    TestTrue(TEXT("Independent layout request survives absent Camera"), Layout->bRequested);
    USFCameraIntegrationSubsystem* Camera = World->GetSubsystem<USFCameraIntegrationSubsystem>();
#if SF_CAMERA_PROVIDER_AVAILABLE
    if (!TestNotNull(TEXT("SDK-present game world owns Camera integration"), Camera)) return false;
    IModularFeatures& Features = IModularFeatures::Get();
    const FName Providers = ISmartCameraTargetProvider::GetFeatureName();
    const FName Registries = ISmartCameraViewportRegistry::GetNamedFeatureName();
    auto FindOwner = [&]() -> ISmartCameraTargetProvider*
    {
        for (auto* Provider : Features.GetModularFeatureImplementations<ISmartCameraTargetProvider>(Providers))
            if (Provider->GetOwner() == Smart) return Provider;
        return nullptr;
    };
    auto* Provider = FindOwner();
    if (!TestNotNull(TEXT("Provider registered for this Smart world"), Provider)) return false;
    FCameraTestRegistry Foreign(nullptr);
    FCameraTestRegistry Local(World);
    Features.RegisterModularFeature(Registries, &Foreign);
    ON_SCOPE_EXIT { Features.UnregisterModularFeature(Registries, &Foreign); };
    Camera->Tick(0);
    TestFalse(TEXT("Foreign registry cannot take Smart layout input"), Layout->HasCamera());
    TestEqual(TEXT("Foreign world receives no registration"), Foreign.Registrations, 0);
    Features.RegisterModularFeature(Registries, &Local);
    bool bRegistered = true;
    ON_SCOPE_EXIT { if (bRegistered) Features.UnregisterModularFeature(Registries, &Local); };
    TestTrue(TEXT("Local registry is available to layout"), Layout->HasCamera());
    Camera->Tick(0);
    TestTrue(TEXT("Local registry owns stable consumer"), Local.Consumer == Camera);
    TestEqual(TEXT("Player's zoom setting retained"), Local.View.SuggestedSettings.Zoom, 1375.0f);

    AFGHologram* Hologram = World->SpawnActor<ASFFactoryHologram>();
    FWeakObjectProperty* Active = FindFProperty<FWeakObjectProperty>(USFSubsystem::StaticClass(), TEXT("ActiveHologram"));
    if (!TestNotNull(TEXT("Preview"), Hologram) || !TestNotNull(TEXT("Active hologram property"), Active)) return false;
    if (!Hologram->GetRootComponent())
    {
        auto* Root = NewObject<USceneComponent>(Hologram); Hologram->SetRootComponent(Root); Root->RegisterComponent();
    }
    FSmartCameraTargetFrame Probe;
    TestFalse(TEXT("A valid but inactive hologram is rejected"), Provider->TryGetTargetFrame(Hologram, Probe));
    Active->SetObjectPropertyValue_InContainer(Smart, Hologram);
    for (const double Yaw : {0.0, 90.0, 180.0, 270.0, 37.0})
    {
        const FRotator Rotation(0, Yaw, 0);
        Hologram->SetActorLocationAndRotation(FVector(937, 1517, 427), Rotation);
        Camera->Tick(0);
        TestTrue(TEXT("Frame targets current hologram"), Local.Target == Hologram);
        TestTrue(TEXT("View follows actual hologram direction"), Local.Frame.Forward.Equals(Rotation.Vector()));
        TestTrue(TEXT("Frame uses grid focus"), Local.Frame.Location.Equals(Smart->GetFurthestTopHologramPosition()));
    }
    Active->SetObjectPropertyValue_InContainer(Smart, nullptr);
    Camera->Tick(0);
    TestNull(TEXT("Clearing the preview deactivates the view"), Local.Target);
    Features.UnregisterModularFeature(Registries, &Local); bRegistered = false;
    const int32 LastRegistrations = Local.Registrations;
    Camera->Tick(0);
    TestEqual(TEXT("Removed registry receives no further ticks"), Local.Registrations, LastRegistrations);
    TestFalse(TEXT("Smart layout recovers when Camera leaves"), Layout->HasCamera());
    Features.RegisterModularFeature(Registries, &Local); bRegistered = true;
    Camera->Tick(0);
    World->DestroyWorld(false);
    GEngine->DestroyWorldContext(World);
    World = nullptr;
    TestNull(TEXT("World teardown unregisters its provider"), FindOwner());
    TestEqual(TEXT("World teardown releases its consumer"), Local.Removals, 1);
#else
    TestNull(TEXT("SDK-absent builds create no optional subsystem"), Camera);
#endif
    return true;
}
#endif
