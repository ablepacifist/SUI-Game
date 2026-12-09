#!/usr/bin/env python3
"""Generate ship and hardpoint layout JSON for the Thrawn's Revenge roster.

Writes new definition files only, under the existing factions. Capital ships get TR's shields and hull x4, shields
about equal to hull, as in TR. Fighters keep playable values, and loadouts map TR's weapon mix onto our weapons.
The numbers are a starting point to tune with Tools/balance.ps1.

  python -I Tools/tr/generate_roster.py          # writes to Content/SUI/Data/{ships,layouts}
"""
import json
import os

REP = "faction.republic"      # the New Republic / Rebel line here
SEP = "faction.separatist"    # the Imperial line here

# kind to our weapon id
WEAPON_ID = {
    "turbolaser": "weapon.turbolaser.heavy",
    "antifighter": "weapon.flak.burst",
    "ion": "weapon.ion.cannon",
    "torpedo": "weapon.torpedo.launcher",
    "missile": "weapon.missile.concussion",
    "pointdefense": "weapon.laser.pointdefense",
    "lightlaser": "weapon.laser.light",
}

# kind to (yawMin, yawMax, pitchMin, pitchMax, z_offset). All mounts point +X. Wide yaw = broad traverse so guns
# bear in a duel. Torpedoes/missiles and fighter guns fire forward.
ARC = {
    "turbolaser": (-150, 150, -45, 85, 0.12),
    "antifighter": (-160, 160, -60, 85, 0.12),
    "ion": (-150, 150, -45, 85, 0.12),
    "pointdefense": (-170, 170, -60, 85, 0.12),
    "torpedo": (-45, 45, -30, 40, 0.0),
    "missile": (-60, 60, -30, 60, 0.0),
    "lightlaser": (-20, 20, -20, 20, 0.0),
}

# class to dims + motion + armour + visualKey + abilities + slot health
CLASS = {
    "Fighter":     dict(L=12, W=10, H=4, armor="Light",   spd=120, acc=60, turn=120, roll=180, vis="fighter_dagger",         ab=[],                                                   hp=50),
    "Interceptor": dict(L=11, W=9,  H=4, armor="Light",   spd=140, acc=70, turn=140, roll=200, vis="fighter_dagger",         ab=[],                                                   hp=45),
    "Bomber":      dict(L=16, W=12, H=5, armor="Light",   spd=95,  acc=40, turn=80,  roll=120, vis="bomber_broadsword",      ab=[],                                                   hp=60),
    "Corvette":    dict(L=200,W=40, H=25,armor="Medium",  spd=80,  acc=25, turn=30,  roll=60,  vis="corvette_crusader",      ab=["boost_engines"],                                    hp=150),
    "Frigate":     dict(L=350,W=70, H=45,armor="Heavy",   spd=65,  acc=18, turn=18,  roll=40,  vis="frigate_lancer",         ab=["power_to_shields", "boost_engines"],                hp=225),
    "Cruiser":     dict(L=600,W=120,H=70,armor="Capital", spd=50,  acc=16, turn=12,  roll=35,  vis="battleship_dreadnought", ab=["power_to_shields", "overcharge_weapons"],           hp=320),
    "Battleship":  dict(L=900,W=210,H=110,armor="Capital",spd=48,  acc=14, turn=9,   roll=30,  vis="battleship_dreadnought", ab=["power_to_shields", "overcharge_weapons", "ion_cannon_shot"], hp=400),
}

# id suffix, display name, class, faction, hull, shields, loadout{kind:count}
ROSTER = [
    # Imperial line, Separatists
    ("tie",            "TIE Fighter",         "Fighter",     SEP, 180, 60,   {"lightlaser": 2}),
    ("tie_interceptor","TIE Interceptor",     "Interceptor", SEP, 160, 50,   {"lightlaser": 2}),
    ("tie_bomber",     "TIE Bomber",          "Bomber",      SEP, 260, 80,   {"torpedo": 1, "lightlaser": 1}),
    ("lancer_aa",      "Lancer AA Frigate",   "Frigate",     SEP, 3600, 3600,{"antifighter": 6, "pointdefense": 2}),
    ("carrack",        "Carrack Cruiser",     "Corvette",    SEP, 5600, 5600,{"turbolaser": 2, "ion": 2, "pointdefense": 2}),
    ("acclamator",     "Acclamator Assault",  "Frigate",     SEP, 8800, 7200,{"turbolaser": 4, "torpedo": 2, "pointdefense": 2}),
    ("victory",        "Victory Destroyer",   "Frigate",     SEP, 14400,12800,{"turbolaser": 6, "torpedo": 4, "pointdefense": 3}),
    ("interdictor",    "Interdictor Cruiser", "Cruiser",     SEP, 8400, 9600,{"turbolaser": 4, "pointdefense": 2}),
    ("isd",            "Imperial Star Destroyer","Battleship",SEP,32400,32000,{"turbolaser": 11, "ion": 6, "pointdefense": 4}),
    ("isd2",           "Star Destroyer II",   "Battleship",  SEP, 32640,34000,{"turbolaser": 14, "ion": 2, "pointdefense": 4}),
    # New Republic / Rebel line, Republic
    ("awing",          "A-Wing",              "Interceptor", REP, 140, 50,   {"lightlaser": 1, "missile": 1}),
    ("xwing",          "X-Wing",              "Fighter",     REP, 200, 70,   {"lightlaser": 2, "torpedo": 1}),
    ("ywing",          "Y-Wing",              "Bomber",      REP, 280, 90,   {"lightlaser": 1, "ion": 1, "torpedo": 2}),
    ("bwing",          "B-Wing",              "Bomber",      REP, 300, 120,  {"lightlaser": 2, "ion": 1, "torpedo": 2}),
    ("cr90",           "Corellian Corvette",  "Corvette",    REP, 2000, 2000,{"antifighter": 4, "pointdefense": 2}),
    ("nebulon_b",      "Nebulon-B Frigate",   "Frigate",     REP, 4000, 3200,{"turbolaser": 2, "antifighter": 2, "pointdefense": 2}),
    ("mc30c",          "MC30c Torpedo Cruiser","Corvette",   REP, 4800, 6000,{"turbolaser": 2, "torpedo": 3, "missile": 2}),
    ("mc40a",          "MC40a Light Cruiser", "Frigate",     REP, 7140, 10000,{"turbolaser": 2, "ion": 2, "missile": 2, "pointdefense": 2}),
    ("mc80b",          "MC80B Cruiser",       "Cruiser",     REP, 23520,28000,{"turbolaser": 8, "ion": 4, "pointdefense": 4}),
    ("mc90",           "MC90 Star Cruiser",   "Battleship",  REP, 30000,36000,{"turbolaser": 8, "ion": 3, "torpedo": 2, "pointdefense": 4}),
]

CLASS_ID = {"Fighter": "fighter", "Interceptor": "interceptor", "Bomber": "bomber",
            "Corvette": "corvette", "Frigate": "frigate", "Cruiser": "cruiser", "Battleship": "battleship"}

# Side-gunned ships that keep a broadside on their target - opt in to circling. Everyone else holds nose-on.
BROADSIDE = {"victory", "acclamator", "mc80b", "mc30c"}


def generate():
    root = os.path.join(os.path.dirname(__file__), "..", "..", "Content", "SUI", "Data")
    ships_dir = os.path.abspath(os.path.join(root, "ships"))
    layouts_dir = os.path.abspath(os.path.join(root, "layouts"))
    n = 0
    for suffix, name, cls, faction, hull, shields, loadout in ROSTER:
        c = CLASS[cls]
        ship_id = "ship.%s.%s" % (CLASS_ID[cls], suffix)
        layout_id = "layout.tr_%s" % suffix

        # Flatten the loadout into ordered weapon slots.
        slots_spec = []
        for kind in ("turbolaser", "ion", "antifighter", "missile", "torpedo", "pointdefense", "lightlaser"):
            for _ in range(loadout.get(kind, 0)):
                slots_spec.append(kind)
        total = max(1, len(slots_spec))

        slots = []
        counters = {}
        for i, kind in enumerate(slots_spec):
            counters[kind] = counters.get(kind, 0) + 1
            ymn, ymx, pmn, pmx, zoff = ARC[kind]
            x = 0.0 if total == 1 else (-0.3 + 0.6 * i / (total - 1))
            slots.append({
                "slotId": "%s_%02d" % (kind, counters[kind]),
                "type": "Weapon",
                "normalizedPosition": {"x": round(x, 4), "y": 0.0, "z": zoff},
                "mountForward": {"x": 1, "y": 0, "z": 0},
                "yawMin": ymn, "yawMax": ymx, "pitchMin": pmn, "pitchMax": pmx,
                "baseHealth": c["hp"], "armorType": c["armor"],
                "defaultWeapon": WEAPON_ID[kind],
            })

        layout = {"type": "HardpointLayout", "id": layout_id,
                  "displayName": "%s Layout" % name, "slots": slots}

        ship = {
            "type": "Ship", "id": ship_id, "displayName": name,
            "shipClass": cls, "factionId": faction,
            "lengthMeters": c["L"], "widthMeters": c["W"], "heightMeters": c["H"],
            "baseHull": hull, "baseShields": shields, "shieldRegenRate": round(shields / 50.0, 1),
            "armorType": c["armor"],
            "maxSpeed": c["spd"], "acceleration": c["acc"], "turnRateDeg": c["turn"], "rollRateDeg": c["roll"],
            "hardpointLayout": layout_id,
            "hangarCapacity": 0, "launchIntervalSeconds": 5, "hangarSquadronIds": [], "hangarReserves": -1,
            "populationCost": 0, "abilityIds": c["ab"], "visualKey": c["vis"],
        }
        if suffix in BROADSIDE:
            ship["prefersBroadside"] = True

        with open(os.path.join(ships_dir, ship_id + ".json"), "w", encoding="utf-8") as f:
            json.dump(ship, f, indent="\t")
            f.write("\n")
        with open(os.path.join(layouts_dir, layout_id + ".json"), "w", encoding="utf-8") as f:
            json.dump(layout, f, indent="\t")
            f.write("\n")
        n += 1
    print("generated %d ships + layouts into %s and %s" % (n, ships_dir, layouts_dir))


if __name__ == "__main__":
    generate()
