"""Run with: python tools/tests/test_sfm_ba_loss.py build_vulkan/spirula[.exe]"""

import argparse
import math
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile


MODEL_FILES = ("cameras.bin", "images.bin", "points3D.bin")


def write_fixtures(model, bal):
    points = [(-1, -1, 4), (1, -1, 4), (-1, 1, 4), (1, 1, 4),
              (-2, 1, 8), (1, 2, 8), (-1, -2, 8), (2, -1, 8)]
    model.mkdir()
    # Two translated views, with one 5 px error and otherwise exact projections.
    (model / "cameras.bin").write_bytes(struct.pack("<QIiQQ4d", 1, 1, 1, 800, 600, 100, 100, 400, 300))
    images = bytearray(struct.pack("<Q", 2))
    observations = []
    for camera, tx in enumerate((0, -1)):
        images += struct.pack("<I7dI", camera + 1, 1, 0, 0, 0, tx, 0, 0, 1)
        images += f"view{camera}.png\0".encode("ascii") + struct.pack("<Q", len(points))
        for point, (x, y, z) in enumerate(points):
            u = 100 * (x + tx) / z + (5 if camera == point == 0 else 0)
            v = 100 * y / z
            images += struct.pack("<2dQ", 400 + u, 300 + v, point + 1)
            observations.append(f"{camera} {point} {u} {v}\n")
    (model / "images.bin").write_bytes(images)
    (model / "points3D.bin").write_bytes(struct.pack("<Q", len(points)) + b"".join(
        struct.pack("<Q3d3BdQ4I", idx + 1, *xyz, 128, 128, 128, 0, 2, 1, idx, 2, idx)
        for idx, xyz in enumerate(points)))
    # BAL uses negative camera-space Z and a centered image origin.
    bal.write_text(f"2 {len(points)} {len(observations)}\n" + "".join(observations)
                   + "0 0 0 0 0 0 100 0 0\n0 0 0 -1 0 0 100 0 0\n"
                   + "".join(f"{x} {y} {-z}\n" for x, y, z in points), encoding="ascii")


def run_cases(exe, root):
    model, bal = root / "model", root / "problem.txt"
    write_fixtures(model, bal)
    env = {key: value for key, value in os.environ.items()
           if not key.startswith(("SS_SFM_", "SSPLAT_SFM_"))}
    env.update(APPDATA=str(root), LOCALAPPDATA=str(root), XDG_CONFIG_HOME=str(root),
               XDG_CACHE_HOME=str(root))
    cases = (
        ("model-default", model, [], "huber", 8),
        ("model-huber", model, ["--loss", "huber"], "huber", 8),
        ("model-scale", model, ["--loss-param", "3"], "huber", 10.5),
        ("model-cauchy-scale", model, ["--loss-param", "3", "--loss", "cauchy"],
         "cauchy", 4.5 * math.log(34 / 9)),
        ("bal-default", bal, [], "trivial", 12.5),
        ("bal-scale", bal, ["--loss-param", "3"], "trivial", 12.5),
        ("bal-huber", bal, ["--loss", "huber"], "huber", 4.5),
    )
    costs = {}
    failures = []
    for name, source, flags, family, expected in cases:
        output = root / (name if source == model else name + ".ply")
        cmd = [str(exe), "--lang", "en", "sfm", "ba", str(source), str(output), "--real", "cpu", *flags]
        result = subprocess.run(cmd, cwd=root, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, encoding="utf-8", errors="replace", timeout=10)
        summary = re.search(r"^real=cpu loss=(\S+) solver=.*\ninitial cost: (\S+)\nfinal cost: (\S+)",
                            result.stdout, re.MULTILINE)
        products = [output / filename for filename in MODEL_FILES] if source == model else [output]
        if result.returncode or not summary or not all(p.is_file() and p.stat().st_size for p in products):
            failures.append(f"{name}: CLI exit {result.returncode}; missing summary or output\n{result.stdout}")
            continue
        actual, initial, final = summary.groups()
        costs[name] = float(initial), float(final)
        print(f"{name}: loss={actual}, initial cost: {initial}, final cost: {final}")
        if actual != family or not math.isclose(float(initial), expected, rel_tol=1e-6):
            failures.append(f"{name}: expected loss={family}, initial cost: {expected:.6e}")
        if not math.isfinite(float(final)):
            failures.append(f"{name}: nonfinite final cost")
    if "model-default" in costs and "model-huber" in costs and costs["model-default"] != costs["model-huber"]:
        failures.append("model: default and explicit Huber costs differ")
    bad_focal = root / "zero-focal.txt"
    bad_focal.write_text(bal.read_text(encoding="ascii").replace(" 100 0 0", " 0 0 0"),
                         encoding="ascii")
    rejection_cases = (
        (model, ["--loss", "unknown"], "Unknown loss"),
        (model, ["--loss-param", "0"], "--loss-param requires a finite positive number"),
        (model, ["--loss-param", "nan"], "--loss-param requires a finite positive number"),
        (model, ["--loss-param", "2pixels"], "--loss-param requires a finite positive number"),
        (bad_focal, [], "Invalid BAL focal length for snavely"),
    )
    for source, flags, expected in rejection_cases:
        output = root / "rejected"
        cmd = [str(exe), "--lang", "en", "sfm", "ba", str(source), str(output), "--real", "cpu", *flags]
        result = subprocess.run(cmd, cwd=root, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, encoding="utf-8", errors="replace", timeout=10)
        if result.returncode != 1 or expected not in result.stdout or output.exists():
            failures.append(f"{source.name} {flags}: expected clean rejection\n{result.stdout}")
    for failure in failures:
        print(f"FAIL: {failure}")
    if not failures:
        print("PASS: sfm ba loss family and scale compose independently")
    return bool(failures)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("spirula", type=Path)
    exe = parser.parse_args().spirula.resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="sfm-ba-loss-", dir=exe.parent) as scratch:
        raise SystemExit(run_cases(exe, Path(scratch)))
