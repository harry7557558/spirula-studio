"""Contact sheet of every rendered theme, for review.

Per row: the icon at 256, 64, 32 and 16 px, the banner as rendered, and
the banner as the home screen shows it -- faded into the panel colour
from 22% of its height down (GuiApp::draw_home_banner).
"""

import glob
import os

import numpy as np
from PIL import Image, ImageDraw

from . import OUT_DIR

PANEL = np.array([0.059, 0.071, 0.102]) * 255


def gui_fade(ban):
    a = np.asarray(ban.convert("RGB"), np.float32)
    h = a.shape[0]
    y = (np.arange(h) + 0.5) / h
    w = np.where(y < 0.22, 0.0,
                 np.where(y < 0.62, 0.62 * (y - 0.22) / 0.40,
                          0.62 + 0.38 * (y - 0.62) / 0.38))
    a = a * (1 - w[:, None, None]) + PANEL * w[:, None, None]
    return Image.fromarray(a.clip(0, 255).astype(np.uint8))


def build(src, names=None):
    """The sheet of the icons and banners in `src`, into OUT_DIR."""
    icons = sorted(glob.glob(os.path.join(src, "*_icon.png")))
    if names:
        icons = [i for i in icons if os.path.basename(i)[:-9] in names]
    ban_w, ban_h = 600, 180
    row_h = 256 + 24
    width = 20 + 256 + 12 + 64 + 12 + 32 + 12 + 16 + 20 + 2 * (ban_w + 12) + 8
    sheet = Image.new("RGB", (width, 20 + row_h * len(icons)), (128, 128, 128))
    d = ImageDraw.Draw(sheet)
    for i, path in enumerate(icons):
        name = os.path.basename(path)[:-9]
        y = 20 + i * row_h
        icon = Image.open(path).convert("RGBA")
        x = 20
        for s in (256, 64, 32, 16):
            sm = icon.resize((s, s), Image.LANCZOS)
            sheet.paste(sm, (x, y), sm)
            x += s + 12
        d.text((20, y + 258), name, fill=(255, 255, 255))
        ban_path = glob.glob(os.path.join(src, f"{name}_banner.*"))[0]
        kb = (os.path.getsize(path) // 1024, os.path.getsize(ban_path) // 1024)
        d.text((150, y + 258), "%d + %d KB" % kb, fill=(255, 255, 255))
        ban = Image.open(ban_path).convert("RGB")
        ban = ban.resize((ban_w, ban_h), Image.LANCZOS)
        sheet.paste(ban, (x + 8, y))
        sheet.paste(gui_fade(ban), (x + 8 + ban_w + 12, y))
    out = os.path.join(OUT_DIR, "_sheet.png")
    sheet.save(out)
    return out
