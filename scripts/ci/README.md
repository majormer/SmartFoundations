# Smart! CI

GitHub Actions builds every shipping target and runs the automation tests on a **self-hosted
runner** on the maintainer's machine. Hosted runners can't do this job: a build needs the CSS
Unreal engine and a full Satisfactory mod project.

Workflow: [`.github/workflows/ci.yml`](../../.github/workflows/ci.yml)

- **Triggers:** pushes to this repository (any branch; docs-only changes are skipped) and manual
  runs from the Actions tab.
- **Steps:** sync the CI workspace to the commit, verify the gate on one good and three broken Editor reports, build all targets, run all
  `SmartFoundations.*` automation tests, upload logs and the test report as an artifact.
- **Gate:** every build must succeed and the Editor must exit successfully. Each expected test
  must have exactly one passing result. Discovery, individual results and summary counts must
  agree. The workflow also requires at least 40 successes.

## Scripts

| Script | Purpose |
|---|---|
| `New-CIWorkspace.ps1` | Create or refresh the isolated CI project copy. |
| `Invoke-SmartBuild.ps1` | Build all targets in a CI workspace. |
| `Invoke-SmartTests.ps1` | Run the automation tests headless and gate on the report. |
| `expected-automation-tests.txt` | Reviewed test names independent of Editor discovery. Update alongside added, removed or renamed automation tests. |
| `Test-SmartAutomationReport.ps1` | Evaluate an exported report and the Editor process exit code using the same gate as CI. |
| `tests/Test-AutomationGate.ps1 -FullSuite` | Check the production runner with an Editor stand-in, including report isolation and rejection of incomplete runs. |
| `SmartCI.psm1` | Shared helpers. |

Before building, CI uses the CSS engine's bundled Python to compare the canonical
building-size CSV with its generated C++, verify Mod Settings wiring, and check
that literal input action and context paths resolve to files with the correct casing. The same
commands work from the repository root with a local Python installation:

```powershell
python scripts/gen_size_registry.py --check
python scripts/ci/check_mod_settings.py
python scripts/ci/check_input_assets.py
python -B -m unittest discover -s scripts/ci/tests
```

The build and Editor runners require the `.sfci-workspace` marker. Run them locally the same way
the workflow does:

```powershell
.\scripts\ci\Invoke-SmartBuild.ps1 -ProjectRoot $env:SF_CI_ROOT
.\scripts\ci\Invoke-SmartTests.ps1 -ProjectRoot $env:SF_CI_ROOT
```

Each local test run prints its own report directory. To pick a destination, pass
`-ReportDir` with a new or empty directory. Completed runs retain their reports across retries.

The expected test list starts with the 142 native tests declared in `v35.1.7`. Keep it under
review alongside changes to test declarations. For a focused run, `-Filter SmartFoundations.Input.LatchedTransform`
selects just those expected tests. The gate also supports Unreal's substring, `StartsWith:`, anchor
and `+` name filters. For a configured Unreal group or a different suite, pass `-ExpectedTestsPath`
with the exact expected names for that run. The workflow uses the checked-in list.

## Why a separate workspace

Smart! only builds inside a full mod project at `Mods/GameFeatures/SmartFoundations`. Building in
the maintainer's tree would overwrite their binaries and collide with their editor. The CI
workspace mirrors the engine-side project (Source, Content, Config, Plugins, SML; about 14 GB
before build outputs) and holds its own clone of this repository. Refresh it with
`New-CIWorkspace.ps1` after changing SML, the FactoryGame headers, or project plugins.

The first build in a fresh workspace compiles the game module and every project plugin for all
targets, which takes a long time. Later runs are incremental.

## One-time runner setup

Do these yourself; they register a machine with GitHub and install a Windows service.

1. **Create the workspace:** provide `-DevRoot` and `-CiRoot` to `.\scripts\ci\New-CIWorkspace.ps1`, or set `FACTORYGAME_PROJECT_ROOT` and `SF_CI_ROOT`. Optional `-ExcludeDirectories` (or semicolon-separated `SF_CI_EXCLUDED_DIRECTORIES`) omits local development directories.
2. **Choose the runner's account.** A standard (non-admin) local account is safest. It needs:
   - read access to the engine (`C:\Program Files\Unreal Engine - CSS`)
   - full access to the chosen CI workspace
   - `LINUX_MULTIARCH_ROOT` set in its environment (for the Linux server target)
   - Git on its PATH, and PowerShell 7 (`pwsh`)
3. **Install the runner:** GitHub > repository Settings > Actions > Runners > New self-hosted
   runner > Windows x64. Follow the download and `config.cmd` steps shown there, adding:
   - `--labels smart-ci` (the workflow targets `self-hosted, Windows, X64, smart-ci`)
   - `--runasservice` and `--windowslogonaccount` / `--windowslogonpassword` for the account above
   - a short install folder such as `C:\actions-runner`
   **If Windows passwordless sign-in is on** ("only allow Windows Hello sign-in for Microsoft
   accounts"), Windows rejects password logons for services and `config.cmd --runasservice` fails
   with *Invalid windows credentials entered* (the runner still registers). Don't install a
   service: run `run.cmd` in your own session instead, started by a scheduled task at sign-in
   ("run only when user is logged on", normal privileges, no password). The maintainer's machine
   uses this setup; the task is named *Smart CI Runner*.
4. **Lock down the repository** (Settings > Actions > General):
   - Fork pull request workflows: *Require approval for all outside collaborators*
   - Workflow permissions: *Read repository contents*
5. **Required:** set the repository variable `SF_CI_ROOT` to the isolated workspace path. Keep machine-specific paths in runner configuration, not in the workflow.

## Security

The repository is public and the runner executes code on this PC. The workflow therefore has no
`pull_request` or `pull_request_target` trigger: only pushes to this repository and manual runs
can start it, so a fork's pull request can never run on the runner. Keep it that way. To test a
contributor's change, review it, then push it to a branch here yourself.

## Pausing CI

Stop the runner service while you need the machine's full CPU (Services > "GitHub Actions
Runner ..."). Builds also queue behind your own UBT runs automatically (`-WaitMutex`), and the
scripts refuse to start if an editor is already running on the CI workspace.
