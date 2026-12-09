# Runs SUI automation tests headless and prints a summary.
#   .\Tools\test.ps1                      all SUI. tests, no rendering -nullrhi
#   .\Tools\test.ps1 -Filter SUI.Sim      only tests whose path starts with SUI.Sim
#   .\Tools\test.ps1 -Render              with an offscreen renderer, screenshot checks
# Exit code 0 = all passed. The full report lands in Saved\TestReport\index.json and the log in Saved\TestReport\test.log.
param(
    [string]$Filter = "SUI.",
    [switch]$Render
)
$ErrorActionPreference = "Stop"
# Keep Unreal's derived-data and shader cache on drive E, off the system drive.
${env:UE-LocalDataCachePath} = "E:\Unreal\Cache\DDC"
$EngineDir = if ($env:SUI_UE_ROOT) { $env:SUI_UE_ROOT } else { "E:\Epic Games\UE_5.8" }
$ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$Project = Join-Path $ProjectRoot "SUIGame.uproject"
$ReportDir = Join-Path $ProjectRoot "Saved\TestReport"
$LogFile = Join-Path $ReportDir "test.log"

if (Test-Path $ReportDir) { Remove-Item -Recurse -Force $ReportDir }
New-Item -ItemType Directory -Force $ReportDir | Out-Null

$argList = @(
    "`"$Project`"",
    "-ExecCmds=`"Automation RunTests $Filter;Quit`"",
    "-TestExit=`"Automation Test Queue Empty`"",
    "-ReportExportPath=`"$ReportDir`"",
    "-unattended", "-nopause", "-nosplash", "-NoSound", "-NoSourceControl",
    "-log", "-abslog=`"$LogFile`""
)
if ($Render) { $argList += "-RenderOffscreen" } else { $argList += "-nullrhi" }

$exe = "$EngineDir\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$proc = Start-Process -FilePath $exe -ArgumentList $argList -NoNewWindow -PassThru -Wait
$index = Join-Path $ReportDir "index.json"
if (-not (Test-Path $index)) {
    Write-Host "No test report was written (editor exit code $($proc.ExitCode)). Last log lines:"
    if (Test-Path $LogFile) { Get-Content $LogFile -Tail 40 }
    exit 2
}

# index.json may carry a BOM. Strip it before parsing.
$json = [System.IO.File]::ReadAllText($index).TrimStart([char]0xFEFF) | ConvertFrom-Json
$failed = 0
foreach ($t in $json.tests) {
    $state = $t.state
    if ($state -ne "Success") { $failed++ }
    Write-Host ("[{0}] {1}" -f $state, $t.fullTestPath)
    if ($state -ne "Success") {
        foreach ($e in $t.entries) {
            if ($e.event.type -ne "Info") { Write-Host ("      {0}: {1}" -f $e.event.type, $e.event.message) }
        }
    }
}
$total = @($json.tests).Count
Write-Host ("{0} tests: {1} passed, {2} failed" -f $total, ($total - $failed), $failed)
if ($total -eq 0) { Write-Host "No tests matched '$Filter'."; exit 3 }
if ($failed -gt 0) { exit 1 }
exit 0
