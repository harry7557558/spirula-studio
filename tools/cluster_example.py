#!/usr/bin/env python3
"""Make a small, synthetic COLMAP scene and a short cluster job in a new directory."""

import argparse
import json
from pathlib import Path
from struct import pack
import zlib


def chunk(kind, data):
    return pack('>I', len(data)) + kind + data + pack('>I', zlib.crc32(kind + data))


def image(view):
    rows = bytearray()
    for y in range(256):
        rows.append(0)
        for x in range(256):
            u = x - 3 * view
            bright = ((u // 16) ^ (y // 16)) & 1
            rows.extend((40 + bright * 130, (u + 64) % 256, y))
    header = pack('>IIBBBBB', 256, 256, 8, 2, 0, 0, 0)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', header) +
            chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))


def generate(root):
    root.mkdir()
    images = root / 'scene' / 'images'
    sparse = root / 'scene' / 'sparse' / '0'
    images.mkdir(parents=True)
    sparse.mkdir(parents=True)
    (sparse / 'cameras.txt').write_text('1 PINHOLE 256 256 240 240 128 128\n', encoding='ascii')
    with (sparse / 'images.txt').open('w', encoding='ascii') as poses:
        for i in range(12):
            name = f'view-{i:02}.png'
            (images / name).write_bytes(image(i))
            poses.write(f'{i + 1} 1 0 0 0 {i * 0.03:.2f} 0 0 1 {name}\n\n')
    with (sparse / 'points3D.txt').open('w', encoding='ascii') as points:
        for i in range(1024):
            x, y = i % 32 - 16, i // 32 - 16
            z = 2.4 + ((x * y) % 13) * 0.01
            points.write(f'{i + 1} {x * 0.05:.2f} {y * 0.05:.2f} {z:.2f} 150 100 75 0\n')
    config = {'num_iterations': 32, 'sampling_seed': 47, 'eval_lpips': False}
    job = {'dataset': 'scene', 'output': 'results', 'runs': [{'id': 'example', 'config': config}]}
    (root / 'job.json').write_text(json.dumps(job, indent=2) + '\n', encoding='ascii')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path, help='new directory; must not already exist')
    generate(parser.parse_args().directory)
