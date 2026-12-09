#!/usr/bin/env python3
"""Extract a balancing baseline from the Thrawn's Revenge - EaW: FoC - mod data.

The mod XML is downloaded, untrusted data: this script only READS the paths passed to it, and should be run
isolated:  python -I Tools/tr/extract_tr.py "<TR>\\Data\\XML" tr_extract.csv

It parses the space units, resolving the <Variant_Of_Existing_Type> template inheritance, and the weapon hardpoints,
and writes one row per deployable ship: class, affiliation, shields, hull, shield refresh, speed, and the loadout
, count of each weapon type and the longest weapon range. Per-shot damage lives on the projectile defs and is not
pulled here -- this table is for reviewing TR's shield/hull/regen proportions and loadout patterns before we seed
our own roster. Nothing is executed from the mod folder.
"""
import os
import re
import sys
import glob

CATEGORY_BY_FILE = {
    "capitals": "capital", "frigates": "frigate", "corvettes": "corvette",
    "fighters": "fighter", "transports": "transport", "stations": "station",
}

WEAPON_KINDS = ["LASER", "ION_CANNON", "TORPEDO", "MISSILE", "MASS_DRIVER"]


def tag(block, name):
    m = re.search(r"<%s>\s*([^<]*?)\s*</%s>" % (name, name), block, re.S)
    return m.group(1).strip() if m else None


def num(block, name):
    v = tag(block, name)
    if v is None:
        return None
    m = re.match(r"[-+]?[0-9]*\.?[0-9]+", v)
    return float(m.group(0)) if m else None


def category_of(path):
    base = os.path.basename(path).lower()
    for key, cat in CATEGORY_BY_FILE.items():
        if key in base:
            return cat
    return None


def parse_units(xml_dir):
    """name to dict(shields, hull, refresh, speed, affil, parent, hardpoints[list], category)."""
    units = {}
    for path in glob.glob(os.path.join(xml_dir, "Units", "*.xml")):
        cat = category_of(path)
        try:
            text = open(path, "r", encoding="utf-8", errors="replace").read()
        except OSError:
            continue
        for name, block in re.findall(r'<SpaceUnit\s+Name="([^"]+)"\s*>(.*?)</SpaceUnit>', text, re.S):
            hp_text = tag(block, "HardPoints") or ""
            hardpoints = [h.strip() for h in re.split(r"[,\s]+", hp_text) if h.strip()]
            rec = {
                "shields": num(block, "Shield_Points"),
                "hull": num(block, "Tactical_Health"),
                "refresh": num(block, "Shield_Refresh_Rate"),
                "speed": num(block, "Max_Speed"),
                "affil": (tag(block, "Affiliation") or "").strip(),
                "parent": tag(block, "Variant_Of_Existing_Type"),
                "hardpoints": hardpoints,
                "category": cat,
            }
            # A name may appear more than once, patches. Keep the richer record.
            prev = units.get(name)
            if prev is None or (rec["shields"] and not prev["shields"]):
                units[name] = rec
    return units


def resolve(name, units, seen=None):
    """Fill missing stats / hardpoints from the Variant_Of parent chain."""
    seen = seen or set()
    rec = units.get(name)
    if rec is None or name in seen:
        return rec
    seen.add(name)
    parent = resolve(rec["parent"], units, seen) if rec.get("parent") else None
    if parent:
        for key in ("shields", "hull", "refresh", "speed"):
            if rec.get(key) is None:
                rec[key] = parent.get(key)
        if not rec["hardpoints"]:
            rec["hardpoints"] = parent["hardpoints"]
        if not rec["affil"]:
            rec["affil"] = parent["affil"]
        if rec["category"] is None:
            rec["category"] = parent["category"]
    return rec


def parse_hardpoints(xml_dir):
    """hardpoint name to dict(kind, range)."""
    hps = {}
    for path in glob.glob(os.path.join(xml_dir, "Hardpoints", "*.xml")):
        try:
            text = open(path, "r", encoding="utf-8", errors="replace").read()
        except OSError:
            continue
        for name, block in re.findall(r'<HardPoint\s+Name="([^"]+)"\s*>(.*?)</HardPoint>', text, re.S):
            t = tag(block, "Type") or ""
            kind = None
            for k in WEAPON_KINDS:
                if ("WEAPON_" + k) in t:
                    kind = k
                    break
            if kind is None:
                continue
            hps[name] = {"kind": kind, "range": num(block, "Fire_Range_Distance") or 0.0}
    return hps


def main():
    if len(sys.argv) < 3:
        print("usage: extract_tr.py <TR Data/XML dir> <out.csv>", file=sys.stderr)
        return 2
    xml_dir, out_csv = sys.argv[1], sys.argv[2]
    units = parse_units(xml_dir)
    hps = parse_hardpoints(xml_dir)

    rows = []
    for name in sorted(units):
        if name.startswith("Template_"):
            continue
        rec = resolve(name, units)
        if not rec or not rec.get("shields") or not rec.get("hardpoints"):
            continue
        counts = {k: 0 for k in WEAPON_KINDS}
        max_range = 0.0
        armed = False
        for hp in rec["hardpoints"]:
            w = hps.get(hp)
            if not w:
                continue
            counts[w["kind"]] += 1
            max_range = max(max_range, w["range"])
            armed = True
        if not armed:
            continue
        rows.append((rec.get("category") or "", name, rec["affil"], rec["shields"], rec["hull"],
                     rec["refresh"], rec["speed"], counts, max_range))

    os.makedirs(os.path.dirname(out_csv) or ".", exist_ok=True)
    with open(out_csv, "w", encoding="utf-8", newline="") as f:
        f.write("category,name,affiliation,shields,hull,shield_refresh,max_speed,"
                + ",".join(w.lower() for w in WEAPON_KINDS) + ",max_range\n")
        for cat, name, affil, sh, hull, refr, spd, counts, rng in rows:
            f.write("%s,%s,%s,%s,%s,%s,%s,%s,%.0f\n" % (
                cat, name, affil.replace(",", ";"), _n(sh), _n(hull), _n(refr), _n(spd),
                ",".join(str(counts[k]) for k in WEAPON_KINDS), rng))
    print("wrote %d ships to %s" % (len(rows), out_csv))
    return 0


def _n(x):
    if x is None:
        return ""
    return ("%.0f" % x) if float(x).is_integer() else ("%g" % x)


if __name__ == "__main__":
    sys.exit(main())
