#!/usr/bin/env python3
"""Draws what the display would show, from the commands the firmware sends.

    cmake --build build --target dash_preview
    mkdir -p /tmp/dash && build/dash_preview /tmp/dash
    python3 display/preview.py /tmp/dash
"""
import sys
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve().parent


def draw(stream, pictures):
    screen = Image.new('RGB', (800, 480))
    for line in stream.split(b'\xff\xff\xff'):
        name, _, rest = line.decode('ascii').partition(' ')
        if not rest:
            continue
        v = [int(n) for n in rest.split(',')]
        if name == 'pic':
            screen.paste(pictures[v[2]], (v[0], v[1]))
        elif name == 'picq':
            x, y, w, h, n = v
            screen.paste(pictures[n].crop((x, y, x + w, y + h)), (x, y))
        elif name == 'xpic':
            x, y, w, h, sx, sy, n = v
            screen.paste(pictures[n].crop((sx, sy, sx + w, sy + h)), (x, y))
        elif name == 'fill':
            x, y, w, h, c = v
            r, g, b = c >> 11, c >> 5 & 63, c & 31
            screen.paste((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2), (x, y, x + w, y + h))
        else:
            raise ValueError(name)
    return screen


def main():
    pictures = [Image.open(p).convert('RGB') for p in sorted((HERE / 'pictures').glob('*.png'))]
    out = HERE / 'preview'
    out.mkdir(exist_ok=True)
    for f in sorted(Path(sys.argv[1]).glob('*.nextion')):
        draw(f.read_bytes(), pictures).save(out / (f.stem + '.png'))


main()
