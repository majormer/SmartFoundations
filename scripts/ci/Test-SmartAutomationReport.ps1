[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$ReportDir,
    [Parameter(Mandatory)][int]$EditorExitCode,
    [string]$Filter = "SmartFoundations",
    [ValidateRange(1, [int]::MaxValue)][int]$MinimumTests = 1,
    [string]$ExpectedTestsPath
)

$ErrorActionPreference = "Stop"
Import-Module (Join-Path $PSScriptRoot "SmartCI.psm1") -Force

# Match Unreal's Automation RunTests name filters. Named groups are configured in
# engine settings, so their expected names must be supplied by the caller.
function Select-ExpectedTestNames([string[]]$Names, [string]$TestFilter) {
    $comparison = [StringComparison]::OrdinalIgnoreCase
    $terms = foreach ($value in $TestFilter.Split('+', [StringSplitOptions]::RemoveEmptyEntries)) {
        $term = $value.Trim()
        if ($term.StartsWith("Group:", $comparison)) {
            throw "Supply -ExpectedTestsPath with the selected names for a named Unreal group."
        }
        if ($term.StartsWith("StartsWith:", $comparison)) {
            $prefix = $term.Substring("StartsWith:".Length).TrimStart().TrimEnd('.') + "."
            $Names.Where({ $_.StartsWith($prefix, $comparison) })
        } else {
            $start = $term.StartsWith('^')
            $end = $term.EndsWith('$')
            if ($start) { $term = $term.Substring(1) }
            if ($end) { $term = $term.Substring(0, $term.Length - 1) }
            if ($start -or $end) {
                $Names.Where({ (!$start -or $_.StartsWith($term, $comparison)) -and
                                (!$end -or $_.EndsWith($term, $comparison)) })
            } else {
                $Names.Where({ $_.IndexOf($term, $comparison) -ge 0 })
            }
        }
    }
    $terms | Sort-Object -Unique
}

function Test-ReportCount($Count) {
    return ($Count -is [long] -or $Count -is [int]) -and $Count -ge 0 -and $Count -le [int]::MaxValue
}

try {
    if ($EditorExitCode -ne 0) {
        Write-Host "::error::Editor exited with code $EditorExitCode."
        Write-StepSummary -Lines @("Editor exited with code $EditorExitCode.", "")
    }
    $manifest = if ($ExpectedTestsPath) { $ExpectedTestsPath } else { Join-Path $PSScriptRoot "expected-automation-tests.txt" }
    $names = @(Get-Content -LiteralPath $manifest | ForEach-Object { $_.Trim() } | Where-Object { $_ })
    if (@($names | Sort-Object -Unique).Count -ne $names.Count) { throw "Duplicate test name in '$manifest'." }
    $expected = if ($ExpectedTestsPath) { $names } else { Select-ExpectedTestNames $names $Filter }
    if (!$expected) { throw "No reviewed expected tests for filter '$Filter'." }

    $index = Join-Path $ReportDir "index.json"
    $report = Get-Content -LiteralPath $index -Raw | ConvertFrom-Json
    foreach ($key in "succeeded", "succeededWithWarnings", "failed", "notRun", "inProcess") {
        if (!(Test-ReportCount $report.$key)) { throw "Missing or invalid report count '$key'." }
    }
    if ($report.tests -isnot [array]) { throw "Missing or invalid individual test results." }

    $editorLog = Join-Path $ReportDir "editor.log"
    $discovery = Select-String -LiteralPath $editorLog -Pattern "Found (\d+) automation tests based on" | Select-Object -Last 1
    if (!$discovery) { throw "Editor log has no automation discovery count." }
    $discovered = [int]$discovery.Matches[0].Groups[1].Value
    $passed = $report.succeeded + $report.succeededWithWarnings
    Write-StepSummary -Lines @(
        "### Automation tests ($Filter)", "",
        "| Passed | With warnings | Failed | Not run | In progress | Discovered |",
        "|---|---|---|---|---|---|",
        "| $($report.succeeded) | $($report.succeededWithWarnings) | $($report.failed) | $($report.notRun) | $($report.inProcess) | $discovered |", ""
    )

    $problems = [Collections.Generic.List[string]]::new()
    $actual = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    $withWarnings = 0
    foreach ($row in $report.tests) {
        $name = $row.fullTestPath
        if ($name -isnot [string] -or [string]::IsNullOrWhiteSpace($name)) {
            $problems.Add("Result is missing fullTestPath.")
            continue
        }
        if (!$actual.Add($name)) { $problems.Add("Duplicate test result: $name.") }
        if ($row.state -cne "Success") {
            $errors = @($row.entries | Where-Object { $_.event.type -eq "Error" } | ForEach-Object { $_.event.message }) -join " / "
            $problems.Add("Test '$name' has state '$($row.state)'. $errors")
        }
        if (!(Test-ReportCount $row.warnings) -or !(Test-ReportCount $row.errors)) {
            $problems.Add("Test '$name' has missing or invalid warning/error counts.")
        } elseif ($row.errors -gt 0) {
            $problems.Add("Test '$name' reports $($row.errors) error(s).")
        } elseif ($row.warnings -gt 0 -and $row.state -ceq "Success") {
            $withWarnings++
        }
    }
    foreach ($name in $expected) {
        if (!$actual.Contains($name)) { $problems.Add("Missing expected test: $name.") }
    }
    foreach ($name in $actual) {
        if ($name -cnotin $expected) { $problems.Add("Unlisted test: $name. Review the expected test list.") }
    }
    if ($report.failed -or $report.notRun -or $report.inProcess) { $problems.Add("Summary includes failed or unfinished tests.") }
    if ($passed -lt $MinimumTests) { $problems.Add("Only $passed passed (minimum $MinimumTests).") }
    if ($passed -ne $report.tests.Count -or $passed -ne $discovered -or $withWarnings -ne $report.succeededWithWarnings) {
        $problems.Add("Summary, individual results and discovery disagree (passed $passed, rows $($report.tests.Count), discovered $discovered, rows with warnings $withWarnings).")
    }
    if ($problems.Count) {
        Write-StepSummary -Lines (@("#### Automation failures", "") + @($problems | ForEach-Object { "- $_" }))
        throw ($problems -join [Environment]::NewLine)
    }
    if ($EditorExitCode -ne 0) { exit 1 }
    Write-Host "Automation gate passed: $passed/$discovered reviewed tests."
    exit 0
} catch {
    Write-Host "::error::Automation gate failed: $($_.Exception.Message)"
    exit 1
}
