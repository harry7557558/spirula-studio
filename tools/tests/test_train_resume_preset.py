"""Run with: python tools/tests/test_train_resume_preset.py build_vulkan/spirula[.exe]"""

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import zlib


def tiny_dataset(data):
    # Four 32px pinhole views from the checkpoint drill.
    def chunk(kind, payload):
        return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", zlib.crc32(kind + payload))

    (data / "images").mkdir(parents=True)
    frames = []
    for i in range(4):
        pixels = b"".join(b"\0" + b"".join(bytes((x * 7, y * 7, 120 + i)) for x in range(32)) for y in range(32))
        name = f"images/{i}.png"
        (data / name).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 32, 32, 8, 2, 0, 0, 0))
                                  + chunk(b"IDAT", zlib.compress(pixels)) + chunk(b"IEND", b""))
        frames.append(dict(file_path=name, transform_matrix=[[1, 0, 0, i * .1], [0, 1, 0, (i % 2) * .1],
                                                              [0, 0, 1, 2], [0, 0, 0, 1]]))
    (data / "transforms.json").write_text(json.dumps(dict(camera_model="PINHOLE", w=32, h=32, fl_x=27, fl_y=27,
                                                          cx=16, cy=16, frames=frames)), encoding="utf-8")


def check(exe, root):
    env = dict(os.environ, APPDATA=str(root), LOCALAPPDATA=str(root), TMP=str(root), TEMP=str(root),
               XDG_CONFIG_HOME=str(root), XDG_CACHE_HOME=str(root))

    def train(*args):
        proc = subprocess.run([exe, "--lang", "en", "train", *args], cwd=root, env=env, timeout=60,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8", errors="replace")
        if proc.returncode:
            raise RuntimeError(proc.stdout)

    data = root / "data"
    tiny_dataset(data)
    train("hdr", "--data", str(data), "--output-dir-prefix", str(root), "--output-dir-name", "seed",
          "--num-iterations", "2", "--steps-per-save", "1", "--save-full-checkpoint", "1",
          "--save-only-latest-checkpoint", "0", "--cap-max", "1024", "--sh-degree", "0", "--ssim-lambda", "0.25",
          "--disable-viewer", "1", "--keep-viewer-alive", "0", "--eval-lpips", "0")
    seed = root / "seed"
    config = json.loads((seed / "config.json").read_text(encoding="utf-8"))
    assert config["preset"] == "hdr" and config["ssim_lambda"] == .25
    for case, saved, positional, overrides, expected, ssim in (
        ("implicit", "hdr", [], [], "hdr", .25),
        ("override", "hdr", ["3dgs"], [], "3dgs", .25),
        ("reapply", "hdr", ["hdr"], [], "hdr", .1),
        ("explicit", "hdr", ["hdr"], ["--ssim-lambda", "0.2"], "hdr", .2),
        ("legacy", None, [], [], "3dgs", .25),
        ("label", 'Studio "HDR"', [], [], 'Studio "HDR"', .25),
    ):
        run = root / case
        run.mkdir()
        for product in ("seed_step-000000001.tar", "seed_step-000000001.ply"):
            shutil.copyfile(seed / product, run / product)
        cfg_path = run / "config.json"
        fields = config.copy()
        if saved is None:
            del fields["preset"]
        else:
            fields["preset"] = saved
        cfg_path.write_text(json.dumps(fields), encoding="utf-8")
        # The CLI appends when two runs start in the same second.
        shutil.rmtree(data / "logs")
        train(*positional, "--resume", str(run), "--disable-viewer", "1", *overrides)
        record = json.loads((run / "run.json").read_text(encoding="utf-8"))
        assert (record["status"], record["start_step"], record["final_step"]) == ("completed", 1, 2), record
        restored = json.loads(cfg_path.read_text(encoding="utf-8"))
        log = Path(record["log"]).read_text(encoding="utf-8")
        log_preset, = re.findall(r"^\s*preset = (.*)$", log, re.MULTILINE)
        actual = (log_preset, restored["preset"], record["preset"])
        print(f"{case}: log/config.json/run.json={actual}; ssim_lambda={restored['ssim_lambda']}; "
              f"steps=1->2; device={record['device']}", flush=True)
        assert actual == (expected,) * 3, f"{case}: expected {expected!r} in all three records"
        assert restored["ssim_lambda"] == ssim, restored["ssim_lambda"]
        changed_fields = {key for key, value in config.items() if restored[key] != value}
        assert not changed_fields - {"preset", "resume", "output_dir_prefix", "output_dir_name", "ssim_lambda"}, changed_fields


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("spirula", type=Path)
    exe = parser.parse_args().spirula.resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="train-resume-preset-", dir=exe.parent) as scratch:
        check(exe, Path(scratch))
