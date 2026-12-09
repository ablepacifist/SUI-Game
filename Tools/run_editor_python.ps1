# Runs an editor Python script headless against SUIGame, the editor must be closed.
#   .\Tools\run_editor_python.ps1 Tools\ue\build_materials.py
param([Parameter(Mandatory = $true)][string]$Script)
$ErrorActionPreference = "Stop"
# Keep Unreal's derived-data and shader cache on drive E, off the system drive.
${env:UE-LocalDataCachePath} = "E:\Unreal\Cache\DDC"
$EngineDir = if ($env:SUI_UE_ROOT) { $env:SUI_UE_ROOT } else { "E:\Epic Games\UE_5.8" }
$ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$Project = Join-Path $ProjectRoot "SUIGame.uproject"
$ScriptPath = (Resolve-Path $Script).Path
$Log = Join-Path $ProjectRoot "Saved\python.log"
$exe = "$EngineDir\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$argList = @("`"$Project`"", "-run=pythonscript", "-script=`"$ScriptPath`"", "-unattended", "-nosplash", "-nopause", "-NoSound", "-abslog=`"$Log`"")
$proc = Start-Process -FilePath $exe -ArgumentList $argList -NoNewWindow -PassThru -Wait
Select-String -Path $Log -Pattern "SUI:|Error|LogPython" | Select-Object -Last 40 | ForEach-Object { $_.Line }
exit $proc.ExitCode
