"""The file format of each shipped icon and banner (assets/artwork/).

An icon is a PNG: it needs its alpha, and an 8-bit palette blotched the
smooth gradients. A banner is a JPEG: a tenth of the PNG's size, and its
loss falls on path-tracing noise first. Full chroma (4:4:4), because 4:2:0
smeared the thin saturated lines of neon and armillary. Error against the
render is no guide here -- the render is noisy -- so the quality was set by
eye on the lossless masters, which render() keeps in out/ for redoing it.
"""

import glob
import os

JPEG_QUALITY = 85


def save(im, stem, banner):
    """Write `im` to stem + .jpg or .png and remove any other extension;
    returns a line for the log."""
    path = stem + (".jpg" if banner else ".png")
    for old in glob.glob(glob.escape(stem) + ".*"):
        if old != path:
            os.remove(old)
    if banner:
        im.convert("RGB").save(path, quality=JPEG_QUALITY, subsampling=0, optimize=True)
    else:
        im.save(path, optimize=True)
    return f"{os.path.basename(path)}: {os.path.getsize(path) // 1024} KB"
