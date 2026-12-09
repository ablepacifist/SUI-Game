"""Pixel statistics of a screenshot, for the rendered checks, Tools/check_visuals.ps1.

    python -I Tools/shot_stats.py Saved/Shots/battle.png
prints JSON: outline-green and outline-red pixel counts, bright, glowing, pixels, and the mean brightness.
Needs Pillow, pip install pillow.
"""
import json
import sys

from PIL import Image


def stats(path):
    im = Image.open(path).convert("RGB")
    green = red = bright = 0
    total = 0.0
    pixels = im.get_flattened_data() if hasattr(im, "get_flattened_data") else im.getdata()
    for r, g, b in pixels:
        if g > 150 and g > r * 2 and g > b * 1.6:
            green += 1
        if r > 180 and r > g * 2.5 and r > b * 2.5:
            red += 1
        if r + g + b > 690:
            bright += 1
        total += r + g + b
    n = im.width * im.height
    return {"green": green, "red": red, "bright": bright, "mean": round(total / (3 * n), 2), "size": [im.width, im.height]}


if __name__ == "__main__":
    print(json.dumps(stats(sys.argv[1])))
