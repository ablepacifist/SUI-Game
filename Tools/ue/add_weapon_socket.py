"""Create a 'WeaponGrip' socket on the pilot skeletons so the gun can be positioned in the editor by hand.
Sets the socket's PREVIEW mesh to the matching blaster, so opening the Skeleton editor shows the gun on the hand
and the socket only needs dragging and rotating. Runtime code in ASuiBattleView::UpdateCrewFigure attaches the real gun here.
Run with the editor CLOSED:  Tools/run_editor_python.ps1 Tools/ue/add_weapon_socket.py
"""
import unreal

JOBS = [
    ("/Game/ThirdParty/SW/Pilots/XWingPilot/SK_XWingPilot_Skeleton.SK_XWingPilot_Skeleton",
     "/Game/ThirdParty/SW/Weapons/SM_DC17.SM_DC17", 1.3),
    ("/Game/ThirdParty/SW/Pilots/TIEPilot/SK_TIEPilot_Skeleton.SK_TIEPilot_Skeleton",
     "/Game/ThirdParty/SW/Weapons/SM_E11.SM_E11", 8.0),
]
SOCKET = "WeaponGrip"
BONE = "RightHand"

for skel_path, gun_path, scale in JOBS:
    skel = unreal.load_object(None, skel_path)
    if not skel:
        print("MISSING skeleton", skel_path); continue
    gun = unreal.load_object(None, gun_path)
    sockets = list(skel.get_editor_property("sockets"))
    # Remove any existing WeaponGrip so re-runs don't stack duplicates.
    sockets = [s for s in sockets if str(s.get_editor_property("socket_name")) != SOCKET]
    sock = unreal.SkeletalMeshSocket(skel)
    sock.set_editor_property("socket_name", SOCKET)
    sock.set_editor_property("bone_name", BONE)
    sock.set_editor_property("relative_location", unreal.Vector(0.0, 0.0, 0.0))
    sock.set_editor_property("relative_rotation", unreal.Rotator(0.0, 0.0, -90.0))  # roll,pitch,yaw
    sock.set_editor_property("relative_scale", unreal.Vector(scale, scale, scale))
    if gun:
        sock.set_editor_property("preview_static_mesh", gun)
    sockets.append(sock)
    skel.set_editor_property("sockets", sockets)
    unreal.EditorAssetLibrary.save_loaded_asset(skel)
    names = [str(s.get_editor_property("socket_name")) for s in skel.get_editor_property("sockets")]
    print("OK", skel_path, "-> sockets now:", names)
print("DONE")
