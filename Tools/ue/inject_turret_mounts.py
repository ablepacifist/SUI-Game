r"""Write per-ship turret mount points into the swhero visual set entries.

Uses the real turret bone positions from each ship's .alo, Saved/turretmounts.json, where the model has them, so the
turrets sit on the model's own gun stations. Models without weapon bones - MC40a, Carrack - fall back to a line along
the top of the ship's collision hull.
Positions are ship-local metres, the frame of the autofit-to-length, mesh-bounds-centred rendered hull, which
equals the collisionBoxes / sim-hardpoint frame. Capped per ship to keep the draw cost sane in a big battle.

Re-extract mounts first with Tools/convert/extract_turret_mounts.py, batch, then run this:
  python -I Tools\ue\inject_turret_mounts.py
"""
import json
import os

DATA = r"E:\Unreal\SUIGame\Content\SUI\Data"
SWHERO = os.path.join(DATA, "visualsets", "visualset.swhero.json")
SHIPS = os.path.join(DATA, "ships")
EXTRACTED = r"E:\Unreal\SUIGame\Saved\turretmounts.json"


def dorsal_mounts(boxes):
    """A tidy dorsal turret line on the collision hull: on substantial boxes, port+starboard pairs where the
    hull is wide, a single centreline turret where it is narrow. Skip the thin bow/antenna boxes."""
    if not boxes:
        return []
    boxes = sorted(boxes, key=lambda b: b["center"]["x"])
    max_hy = max(b["halfExtent"]["y"] for b in boxes)
    out = []
    for b in boxes:
        c, h = b["center"], b["halfExtent"]
        if h["y"] < 0.22 * max_hy:
            continue  # bow tip / antenna
        top_z = c["z"] + h["z"]
        n = 2 if h["x"] > 25 else 1  # long sections get two stations
        for i in range(n):
            x = c["x"] + (0.0 if n == 1 else (-h["x"] * 0.5 + i * h["x"]))
            if h["y"] > 14.0:  # wide: a port + starboard pair
                for sy in (-1.0, 1.0):
                    out.append((round(x, 1), round(sy * h["y"] * 0.5, 1), round(top_z, 1)))
            else:
                out.append((round(x, 1), 0.0, round(top_z, 1)))
    if len(out) > 12:  # keep it readable / cheap: even sample down to 12
        step = len(out) / 12.0
        out = [out[int(i * step)] for i in range(12)]
    return out


def main():
    extracted = {}
    if os.path.exists(EXTRACTED):
        extracted = json.load(open(EXTRACTED, encoding="utf-8"))

    # visualKey to collision boxes to spread turrets over. Use the ship's collision hull. A ship without one gets a
    # single box from its length, width and height.
    SMALL = ("ship.fighter.", "ship.bomber.", "ship.interceptor.", "ship.transport.")
    boxes_by_key = {}
    for fn in os.listdir(SHIPS):
        if not fn.endswith(".json"):
            continue
        ship = json.load(open(os.path.join(SHIPS, fn), encoding="utf-8"))
        vk = ship.get("visualKey")
        if not vk or vk in boxes_by_key or any(ship.get("id", "").startswith(p) for p in SMALL):
            continue
        if ship.get("collisionBoxes"):
            boxes_by_key[vk] = ship["collisionBoxes"]
        else:
            l = float(ship.get("lengthMeters", 100.0))
            w = float(ship.get("widthMeters", l * 0.2))
            h = float(ship.get("heightMeters", l * 0.1))
            boxes_by_key[vk] = [{"center": {"x": 0, "y": 0, "z": 0},
                                 "halfExtent": {"x": l * 0.5, "y": w * 0.5, "z": h * 0.5}}]

    CAP = 16  # most drawn turrets per ship, keeps the draw cost sane with many ships in a battle

    def mdict(p):
        """A mount entry is {x,y,z,nx,ny,nz}, new, or [x,y,z], old. Returns - pos, normal."""
        if isinstance(p, dict):
            pos = (float(p["x"]), float(p["y"]), float(p["z"]))
            nrm = (float(p.get("nx", 0.0)), float(p.get("ny", 0.0)), float(p.get("nz", 1.0)))
            return pos, nrm
        return (float(p[0]), float(p[1]), float(p[2])), (0.0, 0.0, 1.0)

    def cap(items):
        if len(items) <= CAP:
            return items
        step = len(items) / float(CAP)
        return [items[int(i * step)] for i in range(CAP)]

    sh = json.load(open(SWHERO, encoding="utf-8"))
    for e in sh["entries"]:
        vk = e["visualKey"]
        ex = extracted.get(vk) or []
        # Prefer the model's REAL weapon-bone positions - authentic gun stations, same frame as the mesh;
        # only fall back to a dorsal line on the collision hull where the model exposes no weapon bones.
        normals = None
        if ex:
            pairs = cap([mdict(p) for p in ex])
            mounts = [p for p, n in pairs]
            normals = [n for p, n in pairs]
            src = "model"
        elif vk in boxes_by_key:
            mounts = cap(dorsal_mounts(boxes_by_key[vk]))
            src = "hull"
        else:
            mounts = []
            src = "none"
        e["turretMounts"] = [{"x": round(m[0], 2), "y": round(m[1], 2), "z": round(m[2], 2)} for m in mounts]
        if normals:
            e["turretMountNormals"] = [{"x": round(n[0], 3), "y": round(n[1], 3), "z": round(n[2], 3)} for n in normals]
        elif "turretMountNormals" in e:
            del e["turretMountNormals"]
        print("  %-26s %2d mounts (%s)" % (vk, len(mounts), src))

    json.dump(sh, open(SWHERO, "w", encoding="utf-8", newline="\n"), indent="\t", ensure_ascii=False)
    open(SWHERO, "a", encoding="utf-8").write("\n")
    print("wrote", SWHERO)


main()
