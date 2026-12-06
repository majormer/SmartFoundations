<#
.SYNOPSIS
    Runs Smart!'s automation tests headless and gates on the exported report.

.DESCRIPTION
    Launches UnrealEditor-Cmd with -NullRHI, runs every test under the filter, and reads the
    report's index.json. The Editor must exit successfully. Each reviewed test selected
    by the filter must have exactly one successful result and the summary must agree.
    Build the FactoryEditor target first: Live Coding never updates the on-disk DLLs, so a stale
    editor DLL would silently test old code.

.PARAMETER ProjectRoot
    CI workspace root created by New-CIWorkspace.ps1.

.PARAMETER Filter
    Automation test filter. Every Smart! test is named SmartFoundations.*.

.PARAMETER ReportDir
    New or empty directory for index.json and the Editor log. Each default run gets its own directory.

.PARAMETER MinimumTests
    Guards against a filter or discovery problem that runs zero tests and "passes".

.PARAMETER ExpectedTestsPath
    Optional file with the exact expected names for this invocation, one per line.
    Defaults to selecting names for the filter from the checked-in Smart! manifest.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$ProjectRoot,
    [string]$Filter = "SmartFoundations",
    [string]$ReportDir = (Join-Path $env:TEMP ("smart-ci-tests/" + [guid]::NewGuid().ToString("N"))),
    [ValidateRange(1, [int]::MaxValue)][int]$MinimumTests = 1,
    [string]$EngineRoot,
    [int]$TimeoutMinutes = 30,
    [string]$ExpectedTestsPath
)

$ErrorActionPreference = "Stop"
Import-Module (Join-Path $PSScriptRoot "SmartCI.psm1") -Force

$uproject = Assert-CIWorkspace -ProjectRoot $ProjectRoot
Assert-NoCIEditorRunning -ProjectRoot $ProjectRoot
$engine = Resolve-EngineRoot -EngineRoot $EngineRoot
$editorCmd = Join-Path $engine "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
if (-not (Test-Path $editorCmd)) { throw "UnrealEditor-Cmd.exe not found under engine root '$engine'." }

$ReportDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($ReportDir)
$null = [IO.Directory]::CreateDirectory($ReportDir)
if (Get-ChildItem -LiteralPath $ReportDir -Force | Select-Object -First 1) {
    throw "Report directory already contains files. Choose a new or empty directory: $ReportDir"
}
# Only one runner can claim an empty directory, even if both checked it before either wrote.
$claim = [IO.File]::Open((Join-Path $ReportDir ".smart-ci-run"), [IO.FileMode]::CreateNew)
$claim.Dispose()
$editorLog = Join-Path $ReportDir "editor.log"

# Start-Process joins an argument array without quoting, so build one explicitly quoted string.
$editorArgs = @(
    "`"$uproject`"",
    "-ExecCmds=`"Automation RunTests $Filter`"",
    "-TestExit=`"Automation Test Queue Empty`"",
    "-ReportExportPath=`"$ReportDir`"",
    "-abslog=`"$editorLog`"",
    "-unattended", "-nopause", "-nosplash", "-nullrhi", "-nosound", "-NoLiveCoding"
) -join " "
Write-Host "Running automation tests '$Filter'. Report: $ReportDir"
$proc = Start-Process -FilePath $editorCmd -ArgumentList $editorArgs -PassThru -NoNewWindow
if (-not $proc.WaitForExit($TimeoutMinutes * 60 * 1000)) {
    $proc | Stop-Process -Force
    throw "Automation run exceeded $TimeoutMinutes minutes and was killed. Log: $editorLog"
}

& (Join-Path $PSScriptRoot "Test-SmartAutomationReport.ps1") -ReportDir $ReportDir -EditorExitCode $proc.ExitCode `
    -Filter $Filter -MinimumTests $MinimumTests -ExpectedTestsPath $ExpectedTestsPath
exit $LASTEXITCODE
