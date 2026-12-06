# Contributing to Smart!

Thank you for your interest in contributing to Smart! Contributions are welcome and help make the mod better for everyone in the Satisfactory community.

## What You Can Contribute

- Bug fixes and crash reports
- Performance improvements
- New building support (hologram adapters, size registry entries)
- Localization and translation updates
- Documentation corrections or additions
- Feature suggestions via GitHub Issues

## Before You Submit a Pull Request

1. **Open an issue first** for anything beyond a small, obvious fix. This avoids wasted effort if a proposed change conflicts with the project direction.
2. **Follow the project's established conventions** and nearby code. Start with the public [architecture map](docs/ARCHITECTURE.md) and [code organization policy](docs/Development/CodeOrganization.md), and use Epic's C++ coding standard for naming and formatting.
3. **Do not add build outputs** (`Binaries/`, `Intermediate/`, `Saved/`) or IDE-specific files to your branch.
4. **Test your changes** locally using Alpakit before submitting.
5. **Keep pull requests focused.** One change per PR makes review faster and merge conflicts smaller.

For a change that protects stored data, see the [Restore preset writer](Source/SmartFoundations/Private/Features/Restore/SFRestoreService_PresetWrite.cpp). `SavePreset` creates a new entry. To update one, capture its revision with `GetPresetOverwriteToken`, ask the player, then pass that revision to `ReplaceConfirmedPreset` on Yes. If the file changed in the meantime, the caller must obtain fresh confirmation. The [writer tests](Source/SmartFoundations/Private/Features/Restore/SFPresetReplacementTests.cpp) check the original bytes after a failed write, and the [Panel tests](Source/SmartFoundations/Private/UI/SFInterfaceWorkflowTests.cpp) exercise the actual confirmation callbacks.

For a HUD change that describes placement, find the function that decides what will build.
For example, the wall-floodlight indicator uses the same row check as construction and the
power quote. Its regression reads the actual HUD text for wall and pole lights, positive and
negative row directions, and an explicit player override.
[Row eligibility](Source/SmartFoundations/Private/Holograms/Core/SFScalingSpecExpansion.cpp) ·
[HUD regression](Source/SmartFoundations/Private/Services/SFHudDaisyChainTests.cpp)

For a configurable gameplay feature, start with [Adding a configurable control](docs/Development/Controls-InteractionModel.md#adding-a-configurable-control).
It traces a saved preference, a rebound key, the wheel and the authored Smart Panel to the feature's decision and its tests.

### World-grid alignment checks

For changes to placement, guides, previews, connections, or copies of building settings, repeat the same layout at world yaws of 0°, 90°, 180°, and 270°. Add two separate comparisons. Translate the layout by a measured offset that the native snap grid cannot absorb, then rotate the layout by a supported non-cardinal angle. Use the same surface, settings, and relative positions for each comparison.

Record the actual position and yaw after snapping. If the game snaps a test back onto the world grid, record that outcome and use a supported offset fixture for the off-grid check. Start with a known-good control and change one input at a time. For multiplayer previews, capture the builder and observer at the same stage, including cancellation and placement. For placed objects, verify positions, connections or copied settings as applicable, and the material charge.

For player-relative controls, turn the player while keeping the layout fixed. For directional
connections, reverse the target port while keeping the player and source fixed. Include one
supported layout that combines translation with rotation. If the behavior changes, record
the first failing case and its passing neighbor in a linked issue.

## Contribution License Agreement

By submitting a contribution to this repository (pull request, patch, documentation update, translation, or any other material), you agree that:

- Your contribution is original work that you have the right to license.
- You grant the copyright holder (Finalomega) a perpetual, worldwide, irrevocable, royalty-free license to use, reproduce, modify, distribute, sublicense, and relicense your contribution as part of Smart!, including under any future license terms the maintainer may adopt.
- You retain copyright in your own contribution.

This is necessary to allow Smart! to evolve — including future licensing changes, packaging decisions, or commercial arrangements — without requiring sign-off from every past contributor.

## Code Review and Acceptance

Pull requests are reviewed by the project maintainer. A PR may be declined even if it is technically correct if it:

- Conflicts with the planned roadmap or architecture
- Introduces scope or complexity beyond what the feature warrants
- Duplicates work already in progress
- Does not follow project conventions

Maintainer feedback will explain the reason in all cases.

## Reporting Bugs

Use the [GitHub Issues tracker](https://github.com/majormer/SmartFoundations/issues). Please include:

- Satisfactory version and SML version
- Smart! version
- Steps to reproduce
- Whether it occurs in a new save or an existing save
- Log excerpts from `FactoryGame/Saved/Logs/FactoryGame.log` if applicable

### When we need more information

If we cannot reproduce a bug, we post what we tested, ask for the specific evidence needed to continue, and mark the issue `awaiting-repro`. The notice starts a 14-day response window. A reply from the reporter or new information that helps reproduce the bug pauses closure while we review it.

After 14 days without a response or new evidence, we close the issue as unable to reproduce. If the bug recurs, add the requested details to the closed issue and we can reopen it.

## Security and Crash Reports

For crashes or issues that could affect save integrity, please follow the process in [SECURITY.md](SECURITY.md).

## Community

Discussion and informal feedback happen in the [Smart! Discord](https://discord.gg/SgXY4CwXYw).
