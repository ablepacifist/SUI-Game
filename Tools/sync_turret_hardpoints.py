r"""Make each big ship's REAL guns the turrets drawn on its model.

Every ship model has its own turrets, turretMounts and turretMountNormals in visualsets/visualset.swhero.json. This
rewrites the weapon slots of each big ship's hardpoint layout so the simulation's guns are those turrets:

  * one weapon slot per visible turret, at the turret's place on the hull, its height snapped onto the ship's solid
    hull boxes, so the gun sits on the hull the physics knows;
  * each gun is mounted on the hull surface there, mountUp = the surface direction, and can turn all the way round and
    elevate from ARC_PITCH_MIN below its own base to ARC_PITCH_MAX above it -- so a turret on the top covers the sky
    above the deck, one on the belly covers below, one on a sloping side covers that side;
  * the ship keeps its weapon MIX, the order of weapon types in the layout. A ship with more weapons than turrets
    keeps them all, extra weapons share turrets in turn. A ship with fewer weapons than turrets gets a gun on every
    turret, repeating its mix.

Homing launchers - torpedoes, concussion missiles - are NOT turrets on the model -- they keep their original
forward-firing layout slots. Only direct-fire guns - turbolasers, ion cannons, point-defence, flak - go on the model's
turret mounts. Small craft keep their fixed forward guns. Non-weapon slots - shield generators, engines, sensors,
hangars - are left exactly as they are.

Safe to run again, it rebuilds from the same lists. Run it after moving, adding or removing turrets by hand:
    python -I Tools\sync_turret_hardpoints.py
"""
import json
import math
import os

DATA = r"E:\Unreal\SUIGame\Content\SUI\Data"
SMALL = ("ship.fighter.", "ship.bomber.", "ship.interceptor.", "ship.transport.")
ARC_PITCH_MIN = -30.0   # degrees below the turret's own base plane - hulls curve away, so a turret sees a little below it
ARC_PITCH_MAX = 85.0
MIN_UP_Z = 0.35         # a mount whose surface direction leans further over than this is drawn standing upright. Same here


def load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def homing_weapons():
    """Weapon ids whose projectile is homing - torpedoes, missiles: forward launchers, not turrets."""
    wdir = os.path.join(DATA, "weapons")
    pdir = os.path.join(DATA, "projectiles")
    out = set()
    for fn in os.listdir(wdir):
        if not fn.endswith(".json"):
            continue
        w = load(os.path.join(wdir, fn))
        proj = w.get("projectile", "")
        pf = os.path.join(pdir, proj + ".json") if proj else ""
        if pf and os.path.exists(pf) and load(pf).get("isHoming"):
            out.add(w.get("id", ""))
    return out


def norm(v):
    m = math.sqrt(sum(c * c for c in v))
    return tuple(c / m for c in v) if m > 1e-9 else (0.0, 0.0, 0.0)


def hull_top(boxes, x, y, fallback):
    """Height of the top of the solid hull over - x, y: where a turret drawn there stands."""
    best = None
    for b in boxes:
        c, h = b["center"], b["halfExtent"]
        if abs(x - c["x"]) <= h["x"] and abs(y - c["y"]) <= h["y"]:
            top = c["z"] + h["z"]
            if best is None or top > best:
                best = top
    return fallback if best is None else best


def r6(v):
    return round(v, 6) + 0.0


def main():
    HOMING = homing_weapons()
    vs = load(os.path.join(DATA, "visualsets", "visualset.swhero.json"))
    by_key = {e["visualKey"]: e for e in vs["entries"]}
    ships = [load(os.path.join(DATA, "ships", f)) for f in sorted(os.listdir(os.path.join(DATA, "ships"))) if f.endswith(".json")]
    done = set()
    for ship in ships:
        sid = ship.get("id", "")
        if any(sid.startswith(p) for p in SMALL):
            continue
        entry = by_key.get(ship.get("visualKey", ""))
        mounts = entry.get("turretMounts", []) if entry else []
        if not mounts:
            continue
        normals = entry.get("turretMountNormals", [])
        layout_id = ship.get("hardpointLayout", "")
        if not layout_id or layout_id in done:
            continue
        path = os.path.join(DATA, "layouts", layout_id + ".json")
        if not os.path.exists(path):
            continue
        done.add(layout_id)
        layout = load(path)
        slots = layout["slots"]
        weapon_slots = [s for s in slots if s.get("type") == "Weapon"]
        if not weapon_slots:
            continue
        # Homing launchers stay as their original forward-firing slots. Only direct-fire guns become model turrets.
        launcher_slots = [s for s in weapon_slots if s.get("defaultWeapon", "") in HOMING]
        turret_slots = [s for s in weapon_slots if s.get("defaultWeapon", "") not in HOMING]
        if not turret_slots:
            continue  # an all-launcher ship, none today: leave its layout alone
        mix = [s.get("defaultWeapon", "") for s in turret_slots]
        template = turret_slots[0]
        length = float(ship.get("lengthMeters", 100.0))
        boxes = ship.get("collisionBoxes", [])
        count = max(len(mounts), len(mix))

        new_weapons = []
        for k in range(count):
            mi = k % len(mounts)
            m = mounts[mi]
            n = normals[mi] if mi < len(normals) else {"x": 0.0, "y": 0.0, "z": 1.0}
            up = norm((n.get("x", 0.0), n.get("y", 0.0), n.get("z", 1.0)))
            if up[2] < MIN_UP_Z:
                up = (0.0, 0.0, 1.0)
            # forward along the hull: the ship's bow laid onto the surface the turret stands on
            d = up[0]
            fwd = norm((1.0 - up[0] * d, -up[1] * d, -up[2] * d))
            if fwd == (0.0, 0.0, 0.0):
                fwd = (0.0, 0.0, 1.0)
            z = hull_top(boxes, m["x"], m["y"], m["z"])
            new_weapons.append({
                "slotId": "turret_%02d" % (k + 1),
                "type": "Weapon",
                "normalizedPosition": {"x": r6(m["x"] / length), "y": r6(m["y"] / length), "z": r6(z / length)},
                "mountForward": {"x": r6(fwd[0]), "y": r6(fwd[1]), "z": r6(fwd[2])},
                "mountUp": {"x": r6(up[0]), "y": r6(up[1]), "z": r6(up[2])},
                "yawMin": -180,
                "yawMax": 180,
                "pitchMin": ARC_PITCH_MIN,
                "pitchMax": ARC_PITCH_MAX,
                "baseHealth": template.get("baseHealth", 500),
                "armorType": template.get("armorType", "Medium"),
                "defaultWeapon": mix[k % len(mix)],
            })

        # turrets first, their order is the order of the drawn turrets, then the kept forward launchers, then the rest
        layout["slots"] = new_weapons + launcher_slots + [s for s in slots if s.get("type") != "Weapon"]
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            json.dump(layout, f, indent="\t")
            f.write("\n")
        kinds = {}
        for w in new_weapons:
            kinds[w["defaultWeapon"]] = kinds.get(w["defaultWeapon"], 0) + 1
        if launcher_slots:
            for ls in launcher_slots:
                kinds[ls.get("defaultWeapon", "")] = kinds.get(ls.get("defaultWeapon", ""), 0) + 1
        print("  %-30s %2d turrets on the model -> %2d guns + %d forward launcher(s)  [%s]" % (
            sid, len(mounts), len(new_weapons), len(launcher_slots),
            ", ".join("%d %s" % (v, k.replace("weapon.", "")) for k, v in sorted(kinds.items()))))
    print("synced %d layouts" % len(done))


main()
