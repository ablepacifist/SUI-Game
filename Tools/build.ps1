# Builds SUIGame from the command line, no editor needed.
#   .\Tools\build.ps1                    editor target, Development, what the editor and tests use
#   .\Tools\build.ps1 -Target SUIGame    standalone game target
# Close the editor first, or turn off Live Coding: UBT refuses to build while Live Coding holds the DLLs.
param(
    [string]$Target = "SUIGameEditor",
    [string]$Config = "Development"
)
$ErrorActionPreference = "Stop"
$EngineDir = if ($env:SUI_UE_ROOT) { $env:SUI_UE_ROOT } else { "E:\Epic Games\UE_5.8" }
$Project = (Resolve-Path (Join-Path $PSScriptRoot "..\SUIGame.uproject")).Path

$editors = Get-Process UnrealEditor -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowTitle -ne "" }
if ($editors) {
    Write-Host "NOTE: an Unreal Editor window is open. It keeps running the code it loaded at start-up:" -ForegroundColor Yellow
    Write-Host "      close it and open SUIGame.uproject again to use what this build makes." -ForegroundColor Yellow
}
& "$EngineDir\Engine\Build\BatchFiles\Build.bat" $Target Win64 $Config "-Project=$Project" -WaitMutex -NoHotReloadFromIDE
exit $LASTEXITCODE
