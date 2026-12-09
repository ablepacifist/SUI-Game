r"""Bake the generated collision proxies, Saved/proxies.json, into the ship JSONs as a "collisionBoxes" key.

Pairs with gen_collision_proxies.py. Format-preserving: appends/refreshes one clean tab-indented block at the
end of each ship object, so the git diff is just the added boxes. Idempotent.

Run with plain Python, editor not required:  python -I Tools\ue\inject_proxies.py
"""
import json
import os
import re

DATA = r"E:\Unreal\SUIGame\Content\SUI\Data"
PROXIES = r"E:\Unreal\SUIGame\Saved\proxies.json"
SHIPS = os.path.join(DATA, "ships")

# Hand-authored hulls that must never be overwritten by a generated proxy: the Dreadnought's five boxes are laid out
# by hand round its port hangar bay, a deliberate hollow, which a mesh-derived proxy would fill in.
KEEP_HAND_AUTHORED = {"ship.battleship.dreadnought"}

BLOCK_RE = re.compile(r',\n\t"collisionBoxes": \[[\s\S]*?\n\t\]')


def block_for(boxes):
    lines = []
    for b in boxes:
        c, h = b["center"], b["halfExtent"]
        lines.append('\t\t{ "center": { "x": %s, "y": %s, "z": %s }, "halfExtent": { "x": %s, "y": %s, "z": %s } }'
                     % (c["x"], c["y"], c["z"], h["x"], h["y"], h["z"]))
    return '\t"collisionBoxes": [\n' + ',\n'.join(lines) + '\n\t]'


def main():
    with open(PROXIES, encoding="utf-8") as f:
        proxies = json.load(f)

    # map ship id to file
    id_to_file = {}
    for fn in os.listdir(SHIPS):
        if fn.endswith(".json"):
            with open(os.path.join(SHIPS, fn), encoding="utf-8") as f:
                id_to_file[json.load(f).get("id", "")] = os.path.join(SHIPS, fn)

    done = 0
    for sid, boxes in proxies.items():
        if sid in KEEP_HAND_AUTHORED:
            print("  %-32s kept (hand-authored)" % sid)
            continue
        path = id_to_file.get(sid)
        if not path:
            print("  no file for", sid)
            continue
        text = open(path, encoding="utf-8").read().rstrip("\n")
        text = BLOCK_RE.sub("", text)          # drop any previously-injected block, idempotent
        assert text.rstrip().endswith("}"), path
        body = text.rstrip()[:-1].rstrip()      # everything before the final top-level }
        new_text = body + ",\n" + block_for(boxes) + "\n}\n"
        open(path, "w", encoding="utf-8", newline="\n").write(new_text)
        done += 1
        print("  %-32s %d boxes" % (sid, len(boxes)))
    print("injected %d ships" % done)


main()
