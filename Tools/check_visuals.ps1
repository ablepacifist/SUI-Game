# Rendered checks: plays the planet02 AI-vs-AI battle offscreen and checks the pictures.
#   .\Tools\check_visuals.ps1            - about 2 minutes. The editor may stay open
# From behind the Republic fleet: the scene is lit, not black, effects glow, friendly ships have green outlines.
# The same with outlines switched off, console command sui.Outlines 0: no outline colour at all.
# From behind the Separatist fleet: enemy ships have red outlines.
# Screenshots stay in Saved\Shots\check_*.png for a look. Exit code 1 if any check fails.
$ErrorActionPreference = "Stop"
$Root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$Shot = Join-Path $PSScriptRoot "shot.ps1"
$Stats = Join-Path $PSScriptRoot "shot_stats.py"

function Measure-Shot([string]$Name, [string]$Extra) {
    & $Shot -Name $Name -Seconds 25 -Extra $Extra | Out-Null
    $png = Join-Path $Root "Saved\Shots\$Name.png"
    if (-not (Test-Path $png)) { throw "No screenshot for $Name (see Saved\Shots\$Name.log)." }
    $json = & python -I $Stats $png
    return $json | ConvertFrom-Json
}

$failures = 0
function Check([string]$What, [bool]$Ok, [string]$Detail) {
    if ($Ok) { Write-Host "[Pass] $What ($Detail)" } else { Write-Host "[Fail] $What ($Detail)"; $script:failures++ }
}

$on = Measure-Shot "check_republic" ""
Check "Scene is lit, not black" ($on.mean -gt 3) "mean brightness $($on.mean)"
Check "Effects and highlights glow" ($on.bright -gt 20) "$($on.bright) bright pixels"
Check "Friendly ships have green outlines" ($on.green -gt 300) "$($on.green) green pixels"
Check "No red outlines on our side's view of our fleet" ($on.red -lt $on.green / 10) "$($on.red) red pixels"

$off = Measure-Shot "check_outlines_off" '-ExecCmds="sui.Outlines 0"'
Check "Outlines off: no outline colour" (($off.green + $off.red) -lt 20) "$($off.green) green, $($off.red) red"

$enemy = Measure-Shot "check_separatist" "-SuiViewFrom=faction.separatist"
Check "Enemy ships have red outlines" ($enemy.red -gt 300) "$($enemy.red) red pixels"

if ($failures -gt 0) { Write-Host "$failures check(s) failed."; exit 1 }
Write-Host "All rendered checks passed."
