"""Alternative icon/banner designs, rendered by tools/make_icon.py --theme.

Each module holds one design: a Camera and a per-pixel `pixel` function
(see common.py). Full renders go to assets/artwork/, which the GUI embeds
(SS_ARTWORK in cmake/SsApps.cmake); previews and the contact sheet go to
tools/icon_themes/out/, which git ignores.
"""

import importlib
import os

THEMES = ["pearls", "quilling", "stairwell", "specimen", "paperweight", "abyss",
          "galaxy", "beach", "armillary", "ribbon", "neon", "engraving", "jetty"]

OUT_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "out")
ART_DIR = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(
    os.path.abspath(__file__)))), "assets", "artwork")


def render(name, preview=False):
    """Render one design; returns the folder it went to."""
    from . import common, encode
    mod = importlib.import_module(f".{name}", __name__)
    os.makedirs(OUT_DIR, exist_ok=True)
    ignore = os.path.join(OUT_DIR, ".gitignore")
    if not os.path.exists(ignore):
        with open(ignore, "w") as f:
            f.write("*\n")
    icon, ban = common.render_theme(mod, preview)
    # lossless masters, for review and for re-encoding without a re-render
    icon.save(os.path.join(OUT_DIR, f"{name}_icon.png"))
    ban.save(os.path.join(OUT_DIR, f"{name}_banner.png"))
    if preview:
        return OUT_DIR
    os.makedirs(ART_DIR, exist_ok=True)
    for im, part in ((icon, "icon"), (ban, "banner")):
        print("  " + encode.save(im, os.path.join(ART_DIR, f"{name}_{part}"), part == "banner"))
    return ART_DIR
