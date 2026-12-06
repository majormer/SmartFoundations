# Orphan-code audit, December 2026

Reviewed the 35.1.7 integration branch at `d8e69ee`. The cleanup in `2b8415f` removes 24 unreachable function bodies, one private method declaration with no implementation, one unused static constant, and the old Upgrade result-row widget. The follow-up scan found no further private deletion candidates under the checks below. [Refactor issue](https://github.com/majormer/SmartFoundations/issues/654) · [Cleanup and validation](https://github.com/majormer/SmartFoundations/pull/738)

## Where future fixes belong

| Area | Active implementation |
| --- | --- |
| Upgrade | `USFUpgradeExecutionService::StartUpgrade` submits the ordinary batch through `ExecuteUpgradeTargets`. See the [Upgrade execution guide](../Features/SmartUpgrade/IMPL_SmartUpgrade_CurrentFlow.md) for the separate native conveyor and factory paths. |
| Extend connections | `FSFWiringManifest::ExecuteWiring` builds the belt connection batch and calls the pipe connection helper. The post-construction wiring paths remain in `USFExtendWiringService`. |
| Scaling Blueprint previews | `FSFHologramHelperService::RegenerateChildHologramGrid` stages a Blueprint child's descriptor and contents. |
| Restore preset selection | `OnPresetSelectionChanged` calls `UpdateGridPresetDetails`. Selecting a preset only updates its details pane. Load to Panel stages the preset for editing. |
| Upgrade results | `USmartUpgradePanel::UpdateAuditUI` constructs the result rows in the active container. |

## How the pass checked callers

1. Enumerated definitions, declarations, and member references across 374 C++ source files and 294 headers. Checked same-name methods on different classes, private inline methods, and helper groups whose only callers were other candidates. Reviewed configuration, implicit C++ entry points, Unreal overrides, RPCs, delegate bindings, and dynamic lookups.
2. Inspected the serialized names, imports, exports, and soft paths of all 44 owned Unreal packages. Checked widget parents, class defaults, bound controls, and the code that instantiates the current Upgrade UI. Earlier Editor inspection also found zero referencers for the old row. The other 43 asset blobs survived byte-for-byte. [Earlier Editor inspection](Pre1.2CleanupAudit.md#f022---smart-upgrade-result-row-widget-class-appears-bypassed-by-current-generated-rows)
3. Checked 159 native files in SmartMCP and Smart Camera for consumers outside the Smart module. SmartMCP calls the Camera methods `GetEditor`, `IsEditing`, `PreviewAppearance`, and `GetAppearance`. Inspected the owning type at each call site to disambiguate unrelated methods with the same name.
4. Repeated the native scan after deletion, checked newly disconnected helpers, and compared the survivor list to the released public headers. Translation checks decoded every surviving entry in all 21 compiled languages. The three keys owned exclusively by the retired widget were removed.

## Compatibility decisions

- Keep public Blueprint types `FVector3i` and `ESFGridAxis`. A third-party Blueprint can serialize them without appearing in Smart's package tables.
- Keep the four published Adjust input actions, the `EAutoConnectMode` enum asset, the `Smart_ConfigStruct` struct asset and the commissioned `Smart-Thumb` texture. Their package paths are visible to profiles or other consumers. The controls follow-up tracks actual menu and remap behavior. [Controls follow-up](https://github.com/majormer/SmartFoundations/issues/703)
- Preserve shipped public methods and native object layout. Private storage in an exported class can determine offsets used by a compiled client's inline accessors. A future incompatible SDK revision can revisit those slots together.
- Keep the two intentional native linker anchors. For later candidates, trace compile and link effects alongside runtime callers.

A future pass should repeat this review on the intended commit. Third-party binaries, dynamically constructed paths, and user-created assets can add callers beyond this repository.
