# Runs the game offscreen, no window, takes a screenshot after N seconds and quits. For headless visual checks.
#   .\Tools\shot.ps1 -Name battle -Seconds 25                 AI vs AI on planet02
#   .\Tools\shot.ps1 -Name flat -Map map.orbit.planet01 -Player   player vs the AI on the flat map
# The PNG lands in Saved\Shots\<Name>.png. The log in Saved\Shots\<Name>.log.
param(
    [string]$Name = "battle",
    [float]$Seconds = 20,
    [string]$Map = "map.orbit.planet02",
    [switch]$Player,
    [int]$ResX = 1600,
    [int]$ResY = 900,
    [string]$Extra = ""
)
$ErrorActionPreference = "Stop"
# Keep Unreal's derived-data and shader cache on drive E, off the system drive.
${env:UE-LocalDataCachePath} = "E:\Unreal\Cache\DDC"
$EngineDir = if ($env:SUI_UE_ROOT) { $env:SUI_UE_ROOT } else { "E:\Epic Games\UE_5.8" }
$ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$Project = Join-Path $ProjectRoot "SUIGame.uproject"
$ShotDir = Join-Path $ProjectRoot "Saved\Shots"
New-Item -ItemType Directory -Force $ShotDir | Out-Null
$Png = Join-Path $ShotDir "$Name.png"
$Log = Join-Path $ShotDir "$Name.log"
if (Test-Path $Png) { Remove-Item $Png }

$argList = @("`"$Project`"", "/Engine/Maps/Entry", "-game", "-RenderOffscreen", "-ResX=$ResX", "-ResY=$ResY", "-windowed",
    "-SuiMap=$Map", "-SuiAutoShot=$Seconds,$Png", "-unattended", "-nosplash", "-NoSound", "-log", "-abslog=`"$Log`"")
if (-not $Player) { $argList += "-SuiWatch" }
if ($Extra) { $argList += $Extra }
$exe = "$EngineDir\Engine\Binaries\Win64\UnrealEditor.exe"
$proc = Start-Process -FilePath $exe -ArgumentList $argList -PassThru -Wait
if (Test-Path $Png) { Write-Host "Screenshot: $Png" } else { Write-Host "No screenshot (exit $($proc.ExitCode)). Last log lines:"; Get-Content $Log -Tail 30 }
