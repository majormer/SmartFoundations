# Verify the actual guard with representative Windows Editor process records.
[CmdletBinding()]
param([string]$ModulePath = (Join-Path (Split-Path -Parent $PSScriptRoot) 'SmartCI.psm1'))

$ErrorActionPreference = 'Stop'
$module = Import-Module -Name $ModulePath -Force -PassThru
& $module {
    $root = 'C:\Smart Build\SF654'
    $cases = @(
        @{ Name = 'sibling';     Command = '"C:\UE\UnrealEditor-Cmd.exe" "C:\Smart Build\SF654Trials\FactoryGame.uproject"'; Busy = $false }
        @{ Name = 'space suffix';Command = 'UnrealEditor.exe "C:\Smart Build\SF654 Copies\FactoryGame.uproject"'; Busy = $false }
        @{ Name = 'same';        Command = 'UnrealEditor.exe "C:\Smart Build\SF654\FactoryGame.uproject"'; Busy = $true }
        @{ Name = 'forward';     Command = 'UnrealEditor-Cmd.exe -project="C:/SMART BUILD/sf654/FactoryGame.uproject"'; Busy = $true }
        @{ Name = 'unrelated';   Command = 'UnrealEditor.exe D:\Other\FactoryGame.uproject'; Busy = $false }
        @{ Name = 'unavailable'; Command = $null; Busy = $false }
    )
    function Get-CimInstance { param($Filter, $ErrorAction) $processRecord }
    foreach ($case in $cases) {
        $processRecord = [pscustomobject]@{ ProcessId = 46108; CommandLine = $case.Command }
        $busy = $false
        try { Assert-NoCIEditorRunning -ProjectRoot $root }
        catch {
            if ($_.Exception.Message -notlike '*PID 46108*') { throw }
            $busy = $true
        }
        if ($busy -ne $case.Busy) { throw "$($case.Name): expected busy=$($case.Busy), got $busy" }
        Write-Output "$($case.Name) passed"
    }
}
