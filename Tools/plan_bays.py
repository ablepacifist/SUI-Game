r"""Plan each carrier's hangar bay as a ROOM behind a DOOR, fitted inside the ship's real, voxelised, hull.

For each carrier: the door is centred on the model's own hangar point - its .alo hangar bone, mirrored into the game frame
on the chosen side. The room is grown inward from the skin, symmetric about the door, as big as fits with walls at least SKIN
thick, up to caps. The door is sized for the largest squadron's launch lanes. Prints the plan. With --write it updates
the ship JSONs - hangarBay, drops stale 'openings' - and the layout hangar hardpoint.
  python -I Tools\plan_bays.py <dir holding a "vox" subfolder of voxel_hull outputs> [--write]
Each door's place and size is in SPEC below, from the models' hangar markers and lit openings.
"""
import sys, os, json, math
import numpy as np

SP = sys.argv[1]
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "convert"))
import shipjson
import hull_cover as me

DATA = r"E:\Unreal\SUIGame\Content\SUI\Data"
SKIN = 2.0          # metres of hull kept round the room - deck, roof, walls
DOOR_H, DOOR_W = 13.0, 17.0      # wanted door half-size along the "craft height" / "craft width" axes
DOOR_H_MIN, DOOR_W_MIN = 12.0, 16.0
DEPTH_MIN, DEPTH_WANT = 26.0, 110.0  # room depth along the door's inward axis
DECK = 90.0         # extra room beyond the door along the long axis, each side
ROOM_HALF_HEIGHT = 30.0  # side-door rooms grow up to this half height

# id: open axis, sign, door centre in ship-local metres as {axis: value} for the two door axes
SPEC = {
    # belly doors at each model's own hangar marker, the Venator's on its lit ventral hangar
    "ship.carrier.venator":       (2, -1, {0: 2.5, 1: 0.0}, {0: 22.0, 1: 16.0}),  # centred on its lit ventral hangar
    "ship.battleship.isd":        (2, -1, {0: 86.09, 1: 0.0}, None),
    "ship.battleship.isd2":       (2, -1, {0: 86.82, 1: 0.0}, None),
    "ship.cruiser.interdictor":   (2, -1, {0: 57.88, 1: 0.0}, None),
    "ship.frigate.acclamator":    (2, -1, {0: 24.12, 1: 0.0}, None),
    "ship.cruiser.mc80b":         (2, -1, {0: 20.27, 1: 0.0}, None),
    # side doors on the models' lit side hangars - one long, low door over each lit strip
    "ship.battleship.mc90":       (1, -1, {0: 203.5, 2: -6.1}, {0: 49.5, 2: 5.0}),
    "ship.frigate.mc40a":         (1, -1, {0: 23.5, 2: 0.0}, {0: 34.0, 2: 6.0}),
    "ship.frigate.victory":       (1, -1, {0: 78.0, 2: 0.0}, {0: 34.0, 2: 4.5}),  # its model's slot runs right through
    # no hangar marker on the Nebulon-B: a side door in its forward hull, its keel is too thin for a belly door
    "ship.frigate.nebulon_b":     (1, -1, {0: 100.0, 2: 22.0}, {0: 34.0, 2: 7.3}),
    # no hangar marker on the Dreadnought: a side door low on its port flank, level with the bay floor
    "ship.battleship.dreadnought": (1, -1, {0: 48.0, 2: -24.0}, None),
}
OPTS = {"ship.frigate.victory": {"open_far": True}, "ship.frigate.nebulon_b": {"depth_min": 20.0}}
SPEC_OVERRIDE = json.load(open(os.path.join(SP, "bay_spec_override.json"))) if os.path.exists(os.path.join(SP, "bay_spec_override.json")) else {}

def erode(a, n):
    for _ in range(n):
        b = a.copy()
        for ax in range(3):
            b &= me.shift(a, ax, 1); b &= me.shift(a, ax, -1)
        a = b
    return a

def plan(sid, oa, sign, door, door_size=None):
    opts = OPTS.get(sid, {})
    depth_min = opts.get("depth_min", DEPTH_MIN)
    g = np.load(os.path.join(SP, "vox", sid + ".json.npz"))
    S = g["solid"]; mn = g["mn"]; res = float(g["res"][0])
    skin_c = max(1, int(math.ceil(SKIN / res)))
    E = erode(S, skin_c)
    tang = [a for a in (0, 1, 2) if a != oa]
    # the "craft height" door axis: ship X for a belly/top door - craft stand nose-out, their up along the bow. Ship Z
    # for a side or bow/stern door. The other door axis takes the craft's width.
    h_axis = 0 if oa == 2 else 2
    w_axis = [a for a in tang if a != h_axis][0]
    def cell(axis, metres): return int(math.floor((metres - mn[axis]) / res))
    def metres(axis, c): return mn[axis] + c * res
    inward = -sign
    def surface_at(c, half=None):
        """outermost solid along the open direction over the door rectangle at c, None if no hull at its centre."""
        sl = [slice(None)] * 3
        for a in tang:
            k = cell(a, c[a])
            if k < 0 or k >= S.shape[a]: return None
            sl[a] = k
        if not S[tuple(sl)].any(): return None
        if half:
            for a in tang:
                sl[a] = slice(max(0, cell(a, c[a] - half[a])), min(S.shape[a], cell(a, c[a] + half[a]) + 1))
        sub = S[tuple(sl)]
        other = tuple(i for i in range(3) if i != oa)
        prof = sub.any(axis=tuple(range(1, 3))) if oa == 0 else (sub.any(axis=(0, 2)) if oa == 1 else sub.any(axis=(0, 1)))
        idx = np.where(prof)[0]
        return metres(oa, idx.min()) if sign < 0 else metres(oa, idx.max() + 1)
    wall_c = max(1, int(round(1.5 / res)))   # walls, deck and roof at least this many solid cells thick
    def box_ok(cen_t, half_t, surface, d0, d1):
        """The room's WALLS - a shell round it, wall_c cells thick - must be solid hull, except where the door's shaft
        runs out through the open side. What is inside the room does not matter -- it is carved out anyway."""
        lo = [0, 0, 0]; hi = [0, 0, 0]
        for a in tang:
            lo[a] = cell(a, cen_t[a] - half_t[a]); hi[a] = cell(a, cen_t[a] + half_t[a] - 1e-6)
        za = surface + inward * d0; zb = surface + inward * d1
        lo[oa] = cell(oa, min(za, zb)); hi[oa] = cell(oa, max(za, zb) - 1e-6)
        olo = [l - wall_c for l in lo]; ohi = [h + wall_c for h in hi]
        if min(olo) < 0 or any(ohi[a] >= S.shape[a] for a in range(3)): return False
        shell = S[olo[0]:ohi[0] + 1, olo[1]:ohi[1] + 1, olo[2]:ohi[2] + 1].copy()
        shell[wall_c:wall_c + hi[0] - lo[0] + 1, wall_c:wall_c + hi[1] - lo[1] + 1, wall_c:wall_c + hi[2] - lo[2] + 1] = True  # the room itself
        # the door's shaft through the open-side wall - the door rectangle, here the room's own door-axis span at its centre
        door_rect = door_size if door_size else {h_axis: DOOR_H_MIN, w_axis: DOOR_W_MIN}
        sl = [slice(None)] * 3
        for a in tang:
            sl[a] = slice(max(0, cell(a, door[a] - door_rect[a]) - olo[a]), min(shell.shape[a], cell(a, door[a] + door_rect[a]) - olo[a] + 1))
        sl[oa] = slice(0, wall_c) if (sign < 0) == (oa >= 0) and sign < 0 else slice(shell.shape[oa] - wall_c, shell.shape[oa])
        shell[tuple(sl)] = True
        if opts.get("open_far"):  # the model's own slot runs out the far side: that wall may be open
            far = [slice(None)] * 3
            far[oa] = slice(shell.shape[oa] - wall_c, shell.shape[oa]) if sign < 0 else slice(0, wall_c)
            shell[tuple(far)] = True
        return bool(shell.all())
    found = None
    mins_list = [(door_size[h_axis], door_size[w_axis])] if door_size else [(DOOR_H_MIN, DOOR_W_MIN), (9.0, 14.0), (8.0, 12.0)]
    for mins in mins_list:
        base = {h_axis: mins[0], w_axis: mins[1]}
        for r in (np.arange(0, 0.5, 1.0) if door_size else np.arange(0, 61, res)):
            for ang in range(0, 360, 10 if r > 0 else 360):
                c = dict(door)
                c[h_axis] = door[h_axis] + r * math.cos(math.radians(ang))
                c[w_axis] = door[w_axis] + r * math.sin(math.radians(ang))
                surface = surface_at(c, base)
                if surface is None: continue
                for d0 in np.arange(SKIN + res, SKIN + (60.0 if oa != 2 else 25.0), res):
                    if box_ok(c, base, surface, d0, d0 + depth_min):
                        found = (c, base, surface, d0); break
                if found: break
            if found: break
        if found: break
    if found is None: return None, "no room fits within 60 m of the hangar point"
    cen, half, surface, d0 = found
    # the room as lo/hi per door axis. It grows each way on its own, asymmetric, the door stays where it was found
    lo = {a: cen[a] - half[a] for a in tang}; hi = {a: cen[a] + half[a] for a in tang}
    def ok_lohi(lo_, hi_, dd):
        c = {a: (lo_[a] + hi_[a]) * 0.5 for a in tang}; h = {a: (hi_[a] - lo_[a]) * 0.5 for a in tang}
        return box_ok(c, h, surface, d0, d0 + dd)
    depth = depth_min
    dh = door_size[h_axis] if door_size else DOOR_H   # caps measured from THIS door, so a big door still gets its deck
    dw = door_size[w_axis] if door_size else DOOR_W
    total = {h_axis: 2 * (dh + DECK), w_axis: 2 * (dw + 8.0)} if oa == 2 else {h_axis: 2 * max(dh, ROOM_HALF_HEIGHT), w_axis: 2 * (dw + DECK)}
    grew = True  # floor space first, a deck to land on, then height
    while grew:
        grew = False
        for a in (h_axis, w_axis):
            for side in (-1, 1):
                if hi[a] - lo[a] + res > total[a]: continue
                lo2, hi2 = dict(lo), dict(hi)
                if side < 0: lo2[a] -= res
                else: hi2[a] += res
                if ok_lohi(lo2, hi2, depth): lo, hi = lo2, hi2; grew = True
    while depth + res <= DEPTH_WANT and ok_lohi(lo, hi, depth + res): depth += res
    # the door: as big as wanted, but inside the room
    door_half = {}
    if door_size:
        door_half = {h_axis: door_size[h_axis], w_axis: door_size[w_axis]}
    else:
        for a, want in ((h_axis, DOOR_H), (w_axis, DOOR_W)):
            door_half[a] = min(want, cen[a] - lo[a], hi[a] - cen[a])
        if oa != 2: door_half[h_axis] = min(cen[h_axis] - lo[h_axis], hi[h_axis] - cen[h_axis]) - 0.5  # side door: full height
    center = [0.0, 0.0, 0.0]; hext = [0.0, 0.0, 0.0]; mouth = [0.0, 0.0, 0.0]; offset = [0.0, 0.0, 0.0]
    for a in tang:
        center[a] = (lo[a] + hi[a]) * 0.5; hext[a] = (hi[a] - lo[a]) * 0.5; mouth[a] = door_half[a]; offset[a] = cen[a] - center[a]
    center[oa] = surface + inward * (d0 + depth * 0.5); hext[oa] = depth * 0.5
    total_depth = d0 + depth
    return {"center": center, "half": hext, "open": [sign if a == oa else 0 for a in range(3)], "mouth": mouth, "offset": offset,
            "door": [cen.get(a, 0.0) for a in range(3)],
            "surface": surface, "depth": total_depth, "shift": math.dist([cen[a] for a in tang], [door[a] for a in tang]),
            "h_axis": h_axis, "w_axis": w_axis}, None

def lanes_ok(p, craft, count):
    L, W, H = craft
    hH = p["mouth"][p["h_axis"]]; hW = p["mouth"][p["w_axis"]]
    sH = hH - H / 2 - 2; sW = hW - W / 2 - 2
    if sH < 0 or sW < 0: return 0
    nH = 1 + int(math.floor(2 * sH / (H + 3))); nW = 1 + int(math.floor(2 * sW / (W + 3)))
    room = p["depth"] - 4 - L / 2 - (L / 2 + 4)
    if room < 0: return 0
    rows = 1 + int(math.floor(room / (L + 6)))
    return nH * nW * rows

def main():
    write = "--write" in sys.argv
    ships = {}
    for f in os.listdir(os.path.join(DATA, "ships")):
        d = json.load(open(os.path.join(DATA, "ships", f), encoding="utf-8")); ships[d["id"]] = (f, d)
    squads = {}
    for f in os.listdir(os.path.join(DATA, "squadrons")):
        d = json.load(open(os.path.join(DATA, "squadrons", f), encoding="utf-8")); squads[d["id"]] = d
    for sid, (oa, sign, door, door_size) in SPEC.items():
        p, err = plan(sid, oa, sign, door, door_size)
        if err: print("%-30s FAILED: %s" % (sid, err)); continue
        f, d = ships[sid]
        checks = []
        for q in d.get("hangarSquadronIds", []):
            c = ships[squads[q]["craftDefinition"]][1]
            n = lanes_ok(p, (c["lengthMeters"], c["widthMeters"], c["heightMeters"]), squads[q]["squadronSize"])
            checks.append("%s %d/%d%s" % (q.split(".")[-1], n, squads[q]["squadronSize"], "" if n >= squads[q]["squadronSize"] else " !!"))
        sh = lanes_ok(p, (30, 18, 10), 1)
        print("%-30s door %s (moved %.1f m) room c %s half %s depth %.0f | door half %s off %s | surf %.1f | %s | shuttle %s" % (
            sid, [round(v, 1) for v in p["door"]], p["shift"], [round(v, 1) for v in p["center"]], [round(v, 1) for v in p["half"]], p["depth"],
            [round(v, 1) for v in p["mouth"]], [round(v, 1) for v in p["offset"]], p["surface"], ", ".join(checks), "ok" if sh else "no"))
        if write:
            d["hangarBay"] = {"center": {k: round(v, 2) for k, v in zip("xyz", p["center"])},
                              "halfExtent": {k: round(v, 2) for k, v in zip("xyz", p["half"])},
                              "open": {k: int(v) for k, v in zip("xyz", p["open"])},
                              "mouthHalfExtent": {k: round(v, 2) for k, v in zip("xyz", p["mouth"])},
                              "mouthOffset": {k: round(v, 2) for k, v in zip("xyz", p["offset"])}}
            d.pop("openings", None)
            shipjson.save(os.path.join(DATA, "ships", f), d)
            # the layout's hangar hardpoint goes to the door, facing out, normalised by length on every axis
            lay_path = None
            for lf in os.listdir(os.path.join(DATA, "layouts")):
                ld = json.load(open(os.path.join(DATA, "layouts", lf), encoding="utf-8"))
                if ld["id"] == d.get("hardpointLayout"): lay_path = os.path.join(DATA, "layouts", lf); lay = ld; break
            mouth_c = [p["center"][a] + p["offset"][a] for a in range(3)]; mouth_c[oa] = p["surface"]
            Lm = float(d["lengthMeters"])
            found = False
            for slot in lay["slots"]:
                if slot.get("type") == "Hangar":
                    slot["normalizedPosition"] = {k: round(v / Lm, 5) for k, v in zip("xyz", mouth_c)}
                    slot["mountForward"] = {k: float(v) for k, v in zip("xyz", p["open"])}
                    found = True
            if not found: print("   (no hangar slot in %s)" % d.get("hardpointLayout"))
            with open(lay_path, "w", encoding="utf-8", newline="\n") as fo:
                fo.write(json.dumps(lay, indent="\t", ensure_ascii=False) + "\n")

main()
