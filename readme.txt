SUIGame notes

Engine is UE 5.8 in E:\Epic Games\UE_5.8. Open the project with "Open SUIGame Editor.bat",
double clicking the .uproject doesn't work on this machine. The DDC is on E:\Unreal\Cache\DDC.

Build and test with the editor closed:
  Tools\build.ps1              compile
  Tools\test.ps1               headless tests, -Filter SUI.Interior for a subset

Code:
  SUICore          ids, clock, random, commands and events
  SUIData          definitions loaded from the json in Content/SUI/Data
  SUISim           the simulation: units, physics, weapons, AI, interiors, ground fights
  SUIPresentation  actors, effects and sound that draw the sim
  SUIControl       player controller, camera, orders, flying and walking around
  SUIUI            Slate HUD and the start/results screens
  SUIGame          game mode and sandboxes, which play on the battle map
  SUITests         automation tests, all under SUI.*
  Core <- Data <- Sim <- Presentation/Control <- UI <- Game

Sim rules
  - fixed 30 Hz tick, commands are the only input, seeded random. Same result on every machine.
  - SUISim doesn't use the Engine module, a test checks this.
  - no global up. Near a planet ask the space frame for the local up.
  - nothing passes through anything. Route around hulls instead of turning collision off.

Data
  Content/SUI/Data          all game data, one json file per definition
  visualsets/               which mesh each ship uses: greybox = boxes, swhero = real models
  Hulls are boxes fitted to the models: Tools/convert/voxel_hull.py then hull_cover.py.
  Hangar bays come from Tools/plan_bays.py, turret positions from Tools/sync_turret_hardpoints.py.
  The ship material M_SUI_Ship hides the hull inside each bay so the bay can be seen into. Tools/ue/add_hangar_cut.py added that.
  Tools/ue has the editor import scripts. Tools/ue/oneoff are fixups that were run once, kept for reference.

Assets
  Thrawn's Revenge 3.3 .alo models     E:\installs\ThrawnsRevenge33\ThrawnsRevenge33\Data\Art\Models
  Battlefront II extracted assets      E:\installs\BF2 Assets
  converted ships, pilots, weapons     Content/ThirdParty/SW
  Fab / marketplace packs              Content/<pack>: Mega_City, Spaceship_Kit, MuzzleFlash3D and others
  ship id to model file                Tools/convert/ship_models.txt
  Blender for conversions              E:\Tools\Blender\blender.exe, Alamo add-on in E:\Tools\AlamoPlugin

Console commands I use a lot
  sui.Sandbox possession 2     boarding sandbox, Dreadnought with an interior
  sui.Sandbox possession 4     carrier landing practice
  sui.Sandbox possession 5     planetary shield practice, no enemy fleet
  sui.Interior.Goto <room>     jump to a room while aboard
  sui.Hangar.Launch <ship>     launch the flight parked on that ship's deck
  sui.Perf or F3               performance readout
