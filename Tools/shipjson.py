"""Read/write ship JSON files in the project's tab-indented style, with each collision box on one line."""
import json

def load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)

def dumps(obj):
    boxes = obj.get("collisionBoxes")
    if boxes is None:
        return json.dumps(obj, indent="\t", ensure_ascii=False) + "\n"
    marker = "__SUI_BOXES__"
    tmp = dict(obj)
    tmp["collisionBoxes"] = marker
    text = json.dumps(tmp, indent="\t", ensure_ascii=False)
    lines = ",\n".join("\t\t" + json.dumps(b, separators=(", ", ": ")) for b in boxes)
    return text.replace('"%s"' % marker, "[\n" + lines + "\n\t]") + "\n"

def save(path, obj):
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(dumps(obj))
