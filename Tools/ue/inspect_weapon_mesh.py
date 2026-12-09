import unreal

for path in ["/Game/ThirdParty/SW/Weapons/SM_DC17.SM_DC17",
             "/Game/ThirdParty/SW/Weapons/SM_E11.SM_E11"]:
    m = unreal.load_object(None, path)
    if not m:
        print("MISSING", path); continue
    # Local bounding box relative to the mesh pivot, origin.
    bb = m.get_bounding_box()  # unreal.Box with min/max in local space
    mn, mx = bb.min, bb.max
    center = unreal.Vector((mn.x+mx.x)/2.0, (mn.y+mx.y)/2.0, (mn.z+mx.z)/2.0)
    size = unreal.Vector(mx.x-mn.x, mx.y-mn.y, mx.z-mn.z)
    print("=====", path)
    print("  min   = (%.2f, %.2f, %.2f) cm" % (mn.x, mn.y, mn.z))
    print("  max   = (%.2f, %.2f, %.2f) cm" % (mx.x, mx.y, mx.z))
    print("  size  = (%.2f, %.2f, %.2f) cm" % (size.x, size.y, size.z))
    print("  center= (%.2f, %.2f, %.2f) cm  (offset of bbox center from PIVOT/origin)" % (center.x, center.y, center.z))
    print("  => longest axis (barrel) is %s" % (max([('X',size.x),('Y',size.y),('Z',size.z)], key=lambda t:t[1])[0]))
