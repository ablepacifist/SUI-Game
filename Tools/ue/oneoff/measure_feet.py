import unreal
sk = unreal.load_asset("/Game/ThirdParty/SW/Pilots/XWingPilot/SK_XWingPilot")
b = sk.get_bounds()  # FBoxSphereBounds in cm
origin = b.box_extent  # note: get_bounds returns struct. Access below
# Use the proper accessors
bs = sk.get_bounds()
org = bs.origin
ext = bs.box_extent
unreal.log("SUI: bounds origin=(%.1f,%.1f,%.1f) extent=(%.1f,%.1f,%.1f) cm" % (org.x,org.y,org.z, ext.x,ext.y,ext.z))
unreal.log("SUI: bounds min Z = %.1f cm (this is what the code treats as the feet)" % (org.z - ext.z))

# Reference-pose bone world Zs: find the lowest bone, true feet, and compare
rk = sk.skeleton.get_reference_pose() if hasattr(sk.skeleton,'get_reference_pose') else None
# Fallback: iterate bone names, get ref transform via SkeletalMesh ref skeleton is not exposed simply;
# use the mesh's imported bounds foot check via socket/bone transform helper
try:
    names = sk.skeleton.get_bone_names() if hasattr(sk.skeleton,'get_bone_names') else []
    lowest = None
    for n in names:
        # component-space ref transform not directly exposed. Skip if unavailable
        pass
    unreal.log("SUI: bone count=%d (ref-pose bone Z not exposed via this API; relying on bounds)" % len(names))
except Exception as e:
    unreal.log("SUI: bone enum failed %s" % e)
