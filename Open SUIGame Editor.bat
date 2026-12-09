@echo off
rem Opens THIS project, E:\Unreal\SUIGame, in Unreal Editor 5.8. Double-click it.
rem Double-clicking SUIGame.uproject does nothing on this PC, and opening it from the Epic launcher can make a copy.
set "UE-LocalDataCachePath=E:\Unreal\Cache\DDC"
start "" "E:\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" "%~dp0SUIGame.uproject"
