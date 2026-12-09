# Runs the balancing scenario matrix headless, through the automation runner, and writes
# Saved\Balance\balance_latest.csv + .md, then prints the report.
#   .\Tools\balance.ps1
# No rendering -nullrhi. Quits cleanly when the test queue is empty, same mechanism as test.ps1.
$ErrorActionPreference = "Stop"
# Keep Unreal's derived-data and shader cache on drive E, off the system drive.
${env:UE-LocalDataCachePath} = "E:\Unreal\Cache\DDC"
$EngineDir = if ($env:SUI_UE_ROOT) { $env:SUI_UE_ROOT } else { "E:\Epic Games\UE_5.8" }
$ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$Project = Join-Path $ProjectRoot "SUIGame.uproject"
$BalanceDir = Join-Path $ProjectRoot "Saved\Balance"
$Log = Join-Path $ProjectRoot "Saved\Logs\balance.log"
New-Item -ItemType Directory -Force $BalanceDir | Out-Null

$argList = @(
    "`"$Project`"",
    "-ExecCmds=`"Automation RunTests SUI.Balance.WriteReport;Quit`"",
    "-TestExit=`"Automation Test Queue Empty`"",
    "-unattended", "-nopause", "-nosplash", "-NoSound", "-NoSourceControl", "-nullrhi",
    "-log", "-abslog=`"$Log`""
)
$exe = "$EngineDir\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$proc = Start-Process -FilePath $exe -ArgumentList $argList -NoNewWindow -PassThru -Wait

$md = Join-Path $BalanceDir "balance_latest.md"
if (Test-Path $md) {
    Write-Host "Balance report: $md"
    Write-Host ""
    Get-Content $md
} else {
    Write-Host "No report written (editor exit code $($proc.ExitCode)). Last log lines:"
    if (Test-Path $Log) { Get-Content $Log -Tail 30 }
}
