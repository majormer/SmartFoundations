<#
.SYNOPSIS
    Exercise the real Invoke-SmartTests entry point with a disposable Editor stand-in.
.DESCRIPTION
    Two known LatchedTransform tests provide a small scoped fixture. Use -FullSuite
    to exercise the workflow's named suite and minimum count instead. The stand-in only
    copies synthetic Editor output into the requested report directory and exits with
    the fixture's requested process code. No game, engine installation or saves are used.
    The first argument can point at a checkout of an earlier runner for comparison.
#>
[CmdletBinding()]
param(
    [string]$Runner = (Join-Path (Split-Path -Parent $PSScriptRoot) "Invoke-SmartTests.ps1"),
    [string]$EvidenceDir = (Join-Path ([IO.Path]::GetTempPath()) ("smart-ci-gate-" + [guid]::NewGuid().ToString("N"))),
    [switch]$FullSuite
)

$ErrorActionPreference = "Stop"
$PSNativeCommandUseErrorActionPreference = $false  # The negative fixtures intentionally exit unsuccessfully.
$Runner = (Resolve-Path -LiteralPath $Runner).Path
if (Test-Path -LiteralPath $EvidenceDir) { throw "Provide a new evidence directory: $EvidenceDir" }
$project = Join-Path $EvidenceDir "test project"
$engine = Join-Path $EvidenceDir "test engine"
$bin = Join-Path $engine "Engine/Binaries/Win64"
$null = New-Item -ItemType Directory -Path $project, $bin -Force
Set-Content -LiteralPath (Join-Path $project ".sfci-workspace") -Value "Synthetic CI gate fixture"
Set-Content -LiteralPath (Join-Path $project "FactoryGame.uproject") -Value "{}"

# A real child process lets the production runner observe a real nonzero ExitCode.
$sourcePath = Join-Path $EvidenceDir "EditorStandIn.cs"
@'
using System;
using System.IO;

class EditorStandIn
{
    static string Option(string[] args, string name)
    {
        foreach (string arg in args)
            if (arg.StartsWith(name, StringComparison.OrdinalIgnoreCase))
                return arg.Substring(name.Length);
        throw new ArgumentException("Missing " + name);
    }

    static int Main(string[] args)
    {
        string fixture = Path.GetDirectoryName(args[0]);
        string output = Option(args, "-ReportExportPath=");
        File.Copy(Path.Combine(fixture, "synthetic-report.json"), Path.Combine(output, "index.json"));
        File.Copy(Path.Combine(fixture, "synthetic-editor.log"), Option(args, "-abslog="));
        return Int32.Parse(File.ReadAllText(Path.Combine(fixture, "editor-exit.txt")));
    }
}
'@ | Set-Content -LiteralPath $sourcePath -Encoding utf8
$compiler = Join-Path ([Environment]::GetFolderPath("Windows")) "Microsoft.NET/Framework64/v4.0.30319/csc.exe"
$exe = Join-Path $bin "UnrealEditor-Cmd.exe"
& $compiler /nologo /target:exe "/out:$exe" $sourcePath
if ($LASTEXITCODE -ne 0) { throw "Could not compile the Editor stand-in" }

$filter = "SmartFoundations.Input.LatchedTransform"
$names = @("$filter.DecideInput", "$filter.Transition")
$minimumTests = 1
if ($FullSuite) {
    $filter = "SmartFoundations"
    $minimumTests = 40
    $names = @(Get-Content -LiteralPath (Join-Path (Split-Path -Parent $PSScriptRoot) "expected-automation-tests.txt"))
    if ($names.Count -le $minimumTests) { throw "The full fixture needs to exceed the workflow's minimum test count." }
}
$missingOne = @($names | Select-Object -SkipLast 1)
$cases = @(
    @{ Name = "clean";        Expected = 0; EditorExit = 0;  Count = $names.Count;      Details = $names }
    @{ Name = "missing-test"; Expected = 1; EditorExit = 0;  Count = $missingOne.Count; Details = $missingOne }
    @{ Name = "incomplete";   Expected = 1; EditorExit = 0;  Count = $names.Count;      Details = @() }
    @{ Name = "editor-error"; Expected = 1; EditorExit = 17; Count = $names.Count;      Details = $names }
    @{ Name = "occupied-output"; Expected = 1; EditorExit = 0; Count = $names.Count;    Details = $names }
)
$receipts = foreach ($case in $cases) {
    $details = @(foreach ($name in $case.Details) {
        @{ fullTestPath = $name; state = "Success"; warnings = 0; errors = 0; entries = @() }
    })
    $report = @{
        succeeded = $case.Count; succeededWithWarnings = 0; failed = 0
        notRun = 0; inProcess = 0; tests = $details
    }
    $report | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $project "synthetic-report.json")
    "Found $($case.Count) automation tests based on '$filter'" | Set-Content -LiteralPath (Join-Path $project "synthetic-editor.log")
    Set-Content -LiteralPath (Join-Path $project "editor-exit.txt") -Value $case.EditorExit

    $caseDir = Join-Path $EvidenceDir $case.Name
    $null = New-Item -ItemType Directory -Path $caseDir
    $reportDir = Join-Path $caseDir "report"
    if ($case.Name -in "clean", "occupied-output") {
        $null = New-Item -ItemType Directory -Path $reportDir
    }
    if ($case.Name -eq "occupied-output") {
        # Simulate a prior report and an unrelated file in a disposable directory.
        foreach ($file in "index.json", "keep.txt") {
            [IO.File]::WriteAllText((Join-Path $reportDir $file), "original $file")
        }
    }
    $previousSummary = $env:GITHUB_STEP_SUMMARY
    try {
        $env:GITHUB_STEP_SUMMARY = Join-Path $caseDir "synthetic-step-summary.md"
        $output = & (Join-Path $PSHOME "pwsh.exe") -NoProfile -File $Runner -ProjectRoot $project -EngineRoot $engine -Filter $filter -ReportDir $reportDir -MinimumTests $minimumTests 2>&1
        $code = $LASTEXITCODE
    } finally {
        $env:GITHUB_STEP_SUMMARY = $previousSummary
    }
    $output | Set-Content -LiteralPath (Join-Path $caseDir "runner.log")
    if ($case.Name -eq "occupied-output") {
        foreach ($file in "index.json", "keep.txt") {
            $existing = Join-Path $reportDir $file
            if (!(Test-Path -LiteralPath $existing) -or [IO.File]::ReadAllText($existing) -cne "original $file") {
                throw "Runner overwrote or removed $file from an occupied output directory."
            }
        }
        if (Test-Path -LiteralPath (Join-Path $reportDir "editor.log")) {
            throw "Runner started the Editor against an occupied output directory."
        }
    }
    [pscustomobject]@{ Case = $case.Name; Expected = $case.Expected; Actual = $code; EditorExit = $case.EditorExit; Reported = $case.Count; DetailRows = $details.Count }
}
$defaultRoot = (New-Item -ItemType Directory -Path (Join-Path $EvidenceDir "default runs")).FullName
Copy-Item -LiteralPath (Join-Path $EvidenceDir "clean/report/index.json") -Destination (Join-Path $project "synthetic-report.json")
Copy-Item -LiteralPath (Join-Path $EvidenceDir "clean/report/editor.log") -Destination (Join-Path $project "synthetic-editor.log")
Set-Content -LiteralPath (Join-Path $project "editor-exit.txt") -Value 0
$previousTemp = $env:TEMP
$previousSummary = $env:GITHUB_STEP_SUMMARY
try {
    $env:TEMP = $defaultRoot
    $env:GITHUB_STEP_SUMMARY = Join-Path $defaultRoot "step-summary.md"
    foreach ($run in 1..2) {
        $output = & (Join-Path $PSHOME "pwsh.exe") -NoProfile -File $Runner -ProjectRoot $project -EngineRoot $engine -Filter $filter -MinimumTests $minimumTests 2>&1
        $code = $LASTEXITCODE
        $output | Set-Content -LiteralPath (Join-Path $defaultRoot "runner-$run.log")
        if ($code -ne 0) { throw "Default run $run exited with $code." }
    }
} finally {
    $env:TEMP = $previousTemp
    $env:GITHUB_STEP_SUMMARY = $previousSummary
}
$reports = @(Get-ChildItem -LiteralPath $defaultRoot -Filter "index.json" -Recurse -File)
if ($reports.Count -ne 2) { throw "Expected two independent default reports, found $($reports.Count)." }
$receipts | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $EvidenceDir "verdicts.json")
$receipts | Format-Table
Write-Host "Evidence: $EvidenceDir"
if ($receipts.Where({ $_.Expected -ne $_.Actual }).Count) { exit 1 }
exit 0
