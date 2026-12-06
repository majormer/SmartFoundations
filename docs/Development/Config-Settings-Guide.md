# Adding / Changing a Smart! Config Setting

A practical runbook for the Mods → Smart! configuration menu. Following the order below
keeps the five active sync points in lockstep and avoids the two classic failure modes:

- **Empty config on cook** — a purely Blueprint-authored config tree gets stripped during
  cooking, so the shipped asset is empty and every setting falls back to its default. The
  C++ archetype (`USmartFoundationsModConfiguration`) exists specifically to prevent this:
  it builds the section tree as default sub-objects so the cooked Blueprint serializes
  against a real archetype.
- **Silent fallback to defaults** — if a leaf key drifts between the constructor, the nested
  mirror struct, and the copy-down, `FillConfigurationStruct` can't match it and that
  setting reads its zero/default value with no error.

## The five active sync points

Every setting (a "leaf key", e.g. `bShowHUD`) must appear, spelled identically, in all of:

| # | File | What to add |
|---|------|-------------|
| A | `Source/SmartFoundations/Private/Config/SmartFoundationsModConfiguration.cpp` | `Section->SectionProperties.Add(TEXT("Key"), CreateXProperty(TEXT("Key"), DisplayName, Tooltip, Default));` in the right section block |
| B | `Source/SmartFoundations/Public/Config/Smart_ConfigStruct.h` → nested `FSmart_<Section>ConfigSection` | mirror field with matching type |
| C | `Smart_ConfigStruct.h` → `GetActiveConfig()` | copy-down line `ConfigStruct.Key = Sections.<Section>.Key;` |
| D | `Smart_ConfigStruct.h` → flat `FSmart_ConfigStruct` | flat field (consumers read this) |
| E | `Smart_Config` Blueprint (editor) | re-skinned `BP_ConfigProperty*` for the same key — gives the menu its widget |

CI runs `python scripts/ci/check_mod_settings.py` for points A–D. It checks the section, key,
native type, and destination field of each assignment, including clamped settings.
The Editor automation test `SmartFoundations.Config.AssetParity` loads the actual Blueprint
and compares its sections, property types and reset values with the C++ archetype.

The legacy `Smart_ConfigStruct` user-defined Blueprint struct is not the runtime mirror.
`GetActiveConfig()` passes the native `FSmart_ConfigStruct_Sections::StaticStruct()` to SML and
copies into native `FSmart_ConfigStruct`. The legacy asset has no package referencers or source
loads in the current tree. Do not mutate it merely to add an unused sixth sync point; if a new
consumer deliberately uses it, that consumer must explicitly own its schema synchronization.

> Field-name rule: the leaf key name must be **identical** across A–E. Section keys
> (`BeltAutoConnect`, `HUD`, …) likewise must match between `CreateSection`,
> `RootSection->SectionProperties.Add`, and the `FSmart_ConfigStruct_Sections` field name.

## Step-by-step: add one setting

1. **Pick the section** (e.g. HUD) and a leaf key + type (bool / int32 / float).
2. **A — constructor**: add the `SectionProperties.Add(TEXT("Key"), Create…Property(…))` line
   to that section's block. Add a `LOCTEXT` display name + tooltip.
3. **B — nested sub-struct**: add the field to `FSmart_<Section>ConfigSection`.
4. **D — flat struct**: add the field to `FSmart_ConfigStruct` (this is what gameplay code reads).
5. **C — copy-down**: add `ConfigStruct.Key = Sections.<Section>.Key;` in `GetActiveConfig()`.
6. **Run the static check** (no cook needed):
   ```
   python scripts/ci/check_mod_settings.py
   ```
   Fix any DRIFT before going further.
7. **E — authored menu.** Build the Editor target with the new native setting. In the
   Unreal Editor Output Log, run [add_config_setting.py](../../scripts/add_config_setting.py)
   with its full path, the section, the new key, and an existing menu entry to use as its widget.
   For example, for a new `bMyToggle` Boolean in Building Behavior, enter the following,
   substituting your path and compiled key.

   ```text
   py /path/to/SmartFoundations/scripts/add_config_setting.py BuildingBehavior bMyToggle --like BuildingBehavior.bPlayerRelativeControls
   ```

   Headless Editors accept the same script and arguments after `-run=pythonscript -script="..."`.
   The command saves one entry in `Smart_Config`. Its default and labels come from the
   compiled setting. For a float spin box with 0.1–8 m bounds, use
   `--like BuildingBehavior.StepsIncrement`. For a belt-tier dropdown, use
   `--like BeltAutoConnect.BeltLevelToBuilding`. The template supplies the bounds and enum.
   Review those choices for the new feature. For a custom control or a new section, edit
   the instanced objects in the Blueprint and save the asset. Compiling the Blueprint
   during instance editing can erase the saved section tree.
8. **Localize the labels and tooltips.** Gather the changed source and assets. Check that
   the new identities appear in the manifest, translate the new entries and compile.
   Run `python scripts/localization/verify_all.py --scope repository --compiled --report localization.json`
   to check the resulting catalogs and compiled resources. See the
   [localization guide](Localization.md#gather-reconcile-and-compile) for the gather and release commands.
9. **Verify the saved asset.** Reopen the Editor and run `SmartFoundations.Config.AssetParity`.
10. **Cook once** and verify in-game (see checklist).

Removing a setting: delete it from A–E (and the localization keys) and re-run the static check.

## Verifying in the editor (editor-side, point E)

With the editor open:

- `get_class_defaults /SmartFoundations/SmartFoundations/Config/Smart_Config.Smart_Config`
  — confirms the Blueprint CDO carries the section tree.
- `validate_mod SmartFoundations` — confirms config/settings assets are present and loadable.
- Check every expected section and leaf is non-null, correctly named, and has the expected
  default and widget type. Compare against the pre-edit asset; size alone is not a schema check.

## One-cook verification checklist

Start the newly packaged mod in a disposable installation with an empty SML configuration
directory. After SML writes `FactoryGame/Configs/SmartFoundations.cfg`, compare the
result with the source for that exact build:

```
python scripts/ci/check_mod_settings.py --fresh-packaged-config PATH/TO/SmartFoundations.cfg
```

Use a fresh file for this comparison because player preferences intentionally override
defaults. The packaged check covers serialized keys and default values. Inspect the
actual menu for widget layout and interaction.

To avoid burning multiple cooks, confirm all of this in a single in-game pass:

- [ ] Section header renders a clean single title (no empty `" (Title)"` / no duplication).
- [ ] Every property is listed under its section.
- [ ] Tooltips show on hover; dropdowns/sliders work (e.g. Belt Routing Mode, HUD Theme, HUD Scale).
- [ ] The new setting's default matches what you set in the constructor.
- [ ] Changing it takes effect at its next use without reloading the world. Reload flags remain false.

## Section-header binding note (resolved)

SML's `BP_ConfigPropertySection` widget composes its title as `"{HeaderText} ({DisplayName})"`.
An empty `HeaderText` yields a blank label (it does **not** fall back to `DisplayName`). The
working configuration is **`HeaderText` = the title, `DisplayName` = empty**, which renders a
clean single title. Keep that pattern when adding new sections.
