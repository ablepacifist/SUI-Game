# Opens the SUIGame project in the Unreal editor, builds first if the DLLs are out of date.
# Keep Unreal's derived-data and shader cache on drive E, off the system drive.
${env:UE-LocalDataCachePath} = "E:\Unreal\Cache\DDC"
$EngineDir = if ($env:SUI_UE_ROOT) { $env:SUI_UE_ROOT } else { "E:\Epic Games\UE_5.8" }
$Project = (Resolve-Path (Join-Path $PSScriptRoot "..\SUIGame.uproject")).Path
Start-Process -FilePath "$EngineDir\Engine\Binaries\Win64\UnrealEditor.exe" -ArgumentList "`"$Project`""
