# SmartFoundations — Architecture Map

A 10-minute orientation for maintainers and contributors. Smart! is a Satisfactory 1.2
build-gun enhancement mod built with UE 5.6.1-CSS and Satisfactory Mod Loader 3.12. This
describes *how the code is organized and how the pieces talk* — not every detail. For the
rules governing new and relocated code, see the [code organization policy](Development/CodeOrganization.md).

## Big picture

The build gun spawns **holograms** (placement previews). Smart! subclasses the vanilla
holograms to add grid scaling, auto-connect, and Extend, and centralizes shared state and
feature logic in a world **subsystem** that the holograms and UI talk to.

```
Player build gun
   │ spawns
   ▼
Smart hologram (ASFFactoryHologram / ASFConveyorBeltHologram / ASFPipelineHologram / ASFWireHologram …)
   │ uses ──────────────► USFSubsystem (facade: shared state + feature services)
   ▼                          ├── scaling, spacing, and grid transforms
child holograms (grid)        ├── belt, pipe, power, and hypertube auto-connect
                              ├── Extend, Restore, Upgrade, and Smart Walking
Smart Panel / Upgrade Panel ──┤
(UI/) ────────────────────────┘   HUD, input, recipes, chain actors, and data registries
```

## Source layout (`Source/SmartFoundations/`)

UE split: `Public/` (headers other code includes) and `Private/` (implementations). By area:

- **`Subsystem/`** — `USFSubsystem`, the central facade and owner, plus shared hologram,
   validation, position, input, and performance helpers.
- **[`Features/<Feature>/`](../Source/SmartFoundations/Private/Features)** contains each feature’s
   implementation and its local tests. Look here for placement modes, connection families,
   Dismantle, Camera, Arrows and Observer Preview.
- **`Holograms/`** — shared hologram behavior and adapters for vanilla hologram families.
   Smart! extends several branches of the vanilla hierarchy rather than routing every adapter
   through one Smart! base class. Grid placement uses parent and child holograms.
- **`Services/`** — cross-feature runtime services for grid state/transforms/spawning, HUD,
   hints, recipes, chain actors, and diagnostics.
- **`Data/`** — shared registries and hologram data. Building-size profiles are maintained in
   `Content/Data/BuildableSizes.csv` and generated into
   `Private/Data/SFBuildableSizeRegistry_Data.cpp` by `scripts/gen_size_registry.py`.
- **`Core/Net/`** — shared authority helpers and `SFRCO`, the active remote-call object used by
   shipped multiplayer paths.
- **`Input/`, `Logging/`, `Config/`, `Module/`** — input registration and transform state,
   runtime-filtered logging, configuration types, and game-instance startup.
- **`UI/`, `HUD/`** — the Smart Panel, Upgrade panel, shared widgets, and runtime HUD.
- **`Shared/`, `Constants/`** — code shared by multiple features and header-only constants.

## Runtime model & conventions

- **Facade + services.** `USFSubsystem::Get(World)` is the runtime entry point. The subsystem
   explicitly owns and initializes feature services and shared state; holograms and UI reach
   those capabilities through the subsystem (for example, `GetExtendService()`).
- **Hologram + child-hologram pattern.** A Smart hologram represents the "parent"; grid copies are spawned as child holograms. Affordability/validity (red/cyan) is derived from vanilla **construct disqualifiers**, not `SetPlacementMaterialState` — see the Extend affordability fix in the changelog.
- **Authority and replication.** World mutations run through server-authoritative paths.
   `SFRCO` carries explicit client-to-server requests, while vanilla construction messages and
   replicated state cover placement paths. Multiplayer support shipped in v32.0.0.
- **Naming and logging.** C++ types use the `SF`/`USF`/`ASF`/`FSF` prefix; assets use
   `Smart_`/`SF`. For a UE feature category, use the native console command, for example
   `Log LogSmartExtend Verbose`. Calls to `SF_LOG_*` use the separate
   [Smart! registry](../Source/SmartFoundations/Private/Logging/SFLogRegistry.cpp).
   Use `Log LogSmartFoundations Verbose` to see registry command output, then `SF.Log.List`
   to list its categories. To persist an override, copy the relevant section and keys
   from the [example](../Config/SmartFoundationsLogging.ini) to the active Game.ini before startup.
   `SF.Log.ResetToConfig` restores the defaults and reapplies the cached Game.ini overrides.
- **Access to private engine members** is granted via SML AccessTransformers (`Config/AccessTransformers.ini`), not engine edits.
- **Localization.** `.po` → `.archive` → `.locres` via
   `scripts/compile_localization.ps1`; localization audit and export helpers live in `scripts/`.

## Build & dev workflow

- **Package/deploy:** use Alpakit for content changes and release packages. Close the running
   game before deployment because it locks the mod DLL.
- **C++ iteration:** build the appropriate Shipping target and deploy its DLL/PDB when no
   content changed. Client/server networking changes require matching client and server builds.
- **Tooling:** `scripts/` contains localization, size-registry generation, configuration parity,
   and smoke-test helpers.

## Where to start reading

### A preview appears, but the build click places nothing

Trace the same click on the builder and the authority. Record the actor class, operation
and first refusal. A local preview can be correct while the authority refuses a request
before construction.

| Observation | Where to look |
| --- | --- |
| A local build click or a dedicated client request reaches Smart! | Find `InternalConstructHologram` and `Server_ConstructHologram_Implementation` in the [native hook registration](../Source/SmartFoundations/Private/Core/Net/SFGameInstanceModule_SpecHooks.cpp). Follow the active operation. Walking, Scaling and Extend have separate staged inputs. |
| Extend or Restore refuses the request before payment | In the [Extend native input owner](../Source/SmartFoundations/Private/Features/Extend/Net/SFExtendService_NativeInput.cpp), follow `QueueRemoteBuildInput` for a remote builder, then `PrepareRemoteNativeInput`, `ValidateCapturedConstructionPlan` and `PrepareOwnedNativePayment` as applicable. Record the first failed check and the actual inventory and depot counts. |
| A building appears but the result or charge is wrong | At the hook, find `MarkOwnedNativeConstructionInvoked`, the native call, and `ObserveOwnedNativePayment`. Follow `FinishOwnedNativeInputDispatch` in the [Extend owner](../Source/SmartFoundations/Private/Features/Extend/Net/SFExtendService_NativeInput.cpp) and the [construction coordinator](../Source/SmartFoundations/Private/Core/Construction/SFConstructionOperationCoordinator.cpp) for settlement. Keep the same request identity when investigating a retry or quarantine. |
| The placed object is a native Blueprint | Follow the separate `AFGBlueprintHologram::Construct` hook in the [registration file](../Source/SmartFoundations/Private/Core/Net/SFGameInstanceModule_SpecHooks.cpp). For dismantle grouping, compare with the [native Blueprint group tests](../Source/SmartFoundations/Private/Features/Dismantle/Net/SFBlueprintGroupRegistrationTests.cpp). |

For a refusal, capture the material balance before and after the click. For a successful
retry, compare the quoted cost with the charge and inspect the placed connections.
The [authority isolation tests](../Source/SmartFoundations/Private/Features/Extend/Net/SFExtendAuthorityScopeTests.cpp)
and [operation registry tests](../Source/SmartFoundations/Private/Core/Construction/SFConstructionOperationRegistryTests.cpp)
give independent examples of builder state and request identity.

### A nearby player sees only the base hologram

Start with the [Observer Preview divergence map](../Source/SmartFoundations/Private/Features/ObserverPreview/SFObserverPreviewSubsystem.cpp).
On the builder, `Publish` captures the grid. If only detached Walking spans are missing,
check [which actors the build owner supplies](../Source/SmartFoundations/Private/Features/Walk/SFWalkDetachedPreviewTests.cpp).
On the server, `Relay` assembles a revision for that builder and `SendPendingFragments` selects nearby observers.
On the observer, `Receive` assembles the frame and `UpdateVisual` creates or clears its visual copy.
For a partial or lingering frame, start with the [fragment and expiry tests](../Source/SmartFoundations/Private/Features/ObserverPreview/SFObserverPreviewSnapshotTests.cpp).
To verify the visible result, compare the builder and observer during an update, a build and a cancellation.

### Other entry points

- A feature → its `Features/<Feature>/` folder and, when available, its `docs/Features/` reference.
- Placement behavior → the relevant `Holograms/` subclass.
- Panel/HUD → `UI/` + `HUD/`.
- For a player-triggered radar scan, follow [the diagnostic input](../Source/SmartFoundations/Private/Subsystem/SFSubsystem_Input.cpp) into [Radar Pulse](../Source/SmartFoundations/Private/Services/RadarPulse/SFRadarPulseService.cpp). Extend owns its own [before-and-after build snapshots](../Source/SmartFoundations/Private/Features/Extend/SFExtendDiagnosticsService.cpp).
- Networking → `Core/Net/`, then any feature-local `Net/` folder and `[MP-*]` divergence map.
- Ownership and lifecycle → `Subsystem/SFSubsystem.h` and its concern-named implementation files.
