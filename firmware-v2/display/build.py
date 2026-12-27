#!/usr/bin/env python3
"""Draws the pictures for the 5" display and the tables the firmware needs.

    pip install pillow && python3 display/build.py

Writes display/pictures/*.png (import them in the Nextion Editor in this
order), display/layout.json (for the configurator) and core/dash_layout.h.
"""
import json
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
W, H = 800, 480


def rgb565(c):
    r, g, b = c
    return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3


def exact(hex_color):
    """The colour as the display shows it, so that fills and pictures match."""
    v = rgb565(tuple(int(hex_color[i:i + 2], 16) for i in (1, 3, 5)))
    r, g, b = v >> 11, v >> 5 & 63, v & 31
    return (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)


BLACK = exact('#000000')
CELL = exact('#0c0e10')
LINE = exact('#3c4246')
LABEL = exact('#9aa2a8')
OFF = exact('#181c1f')
GREEN, RED, YELLOW = exact('#2fd35a'), exact('#ff2a2a'), exact('#ffd21f')
PURPLE, CYAN, BLUE, WHITE = exact('#c25bff'), exact('#2ec4c9'), exact('#3a8dff'), exact('#ffffff')

# Text colour and background. The order is the enum Ink in dash_layout.h.
INKS = {
    'White': (WHITE, CELL), 'Green': (GREEN, CELL), 'Yellow': (YELLOW, CELL), 'Red': (RED, CELL),
    'Purple': (PURPLE, CELL), 'Dim': (exact('#5c6469'), CELL),
    'OnGreen': (BLACK, GREEN), 'OnYellow': (BLACK, YELLOW), 'OnRed': (WHITE, RED), 'OnBlue': (BLACK, BLUE),
}
DIGITS = '0123456789'
# name: weight, height of a capital letter, characters, inks
FONTS = {
    'Medium': (700, 25, DIGITS + 'ABCDEFGHIJKLMNOPQRSTUVWXYZ:.-+% ', list(INKS)),
    'Large': (700, 44, DIGITS + '.-+ON ', ['White', 'Green', 'Red', 'Dim', 'OnGreen', 'OnRed', 'OnBlue']),
    'Huge': (800, 104, DIGITS + '.- ', ['White']),
    'Gear': (800, 168, '12345678RN-', ['White', 'Dim']),
}


def text(id, x, y, w, h, label='', font='Medium', align='center'):
    return dict(id=id, x=x, y=y, w=w, h=h, label=label, font=font, align=align)


def bar(id, x, y, w, h, kind, segments, colors, label=''):
    """colors: list of (first segment, colour)."""
    return dict(id=id, x=x, y=y, w=w, h=h, kind=kind, segments=segments, colors=colors, label=label)


SOC = bar('Battery', 8, 8, 36, 420, 'up', 20, [(0, RED), (4, CYAN)])
MGUK = bar('Mguk', 756, 8, 36, 420, 'up', 20, [(0, RED), (10, GREEN)])
REVS = bar('Revs', 8, 438, 784, 34, 'right', 40, [(0, GREEN), (24, RED), (34, PURPLE)])

PAGES = [
    dict(name='race', texts=[
        text('LapTime', 52, 8, 228, 56), text('Laps', 284, 8, 232, 56), text('Delta', 520, 8, 228, 56),
        text('Speed', 52, 68, 228, 92, 'KM/H', 'Large'), text('Rpm', 52, 164, 112, 68, 'RPM'),
        text('BrakeBias', 168, 164, 112, 68, 'BBAL'),
        text('Soc', 52, 236, 112, 68, 'SOC'), text('Position', 168, 236, 112, 68, 'POS'),
        text('TyreFL', 52, 308, 112, 58), text('TyreFR', 168, 308, 112, 58),
        text('TyreRL', 52, 370, 112, 58), text('TyreRR', 168, 370, 112, 58),
        text('Gear', 284, 68, 232, 236, '', 'Gear'), text('Mode', 284, 308, 232, 58),
        text('Compound', 284, 370, 114, 58, 'TYRE'), text('Drs', 402, 370, 114, 58, 'WING'),
        text('Last', 520, 68, 228, 56, 'LAST'), text('Best', 520, 128, 228, 56, 'BEST'),
        text('Fuel', 520, 188, 112, 56, 'FUEL'), text('FuelLaps', 636, 188, 112, 56, 'LAPS'),
        text('Gain', 520, 248, 112, 56, 'FFB'), text('Torque', 636, 248, 112, 56, 'NM'),
        text('Tc', 520, 308, 112, 120, 'TC', 'Large'), text('Abs', 636, 308, 112, 120, 'ABS', 'Large'),
    ], bars=[SOC, MGUK, REVS]),
    dict(name='car', texts=[
        text('LapTime', 52, 8, 228, 56), text('Mode', 284, 8, 232, 56), text('Delta', 520, 8, 228, 56),
        text('TyreFL', 52, 68, 160, 100, 'FL', 'Large'), text('TyreFR', 588, 68, 160, 100, 'FR', 'Large'),
        text('TyreRL', 52, 252, 160, 100, 'RL', 'Large'), text('TyreRR', 588, 252, 160, 100, 'RR', 'Large'),
        text('Compound', 52, 172, 160, 76, 'TYRE'), text('BrakeBias', 588, 172, 160, 76, 'BBAL'),
        text('Speed', 52, 356, 114, 72, 'KM/H'), text('GearSmall', 170, 356, 114, 72, 'GEAR'),
        text('Soc', 288, 356, 110, 72, 'SOC'), text('LatG', 402, 356, 110, 72, 'G LAT'),
        text('Fuel', 516, 356, 114, 72, 'FUEL'), text('FuelLaps', 634, 356, 114, 72, 'LAPS'),
    ], bars=[SOC, MGUK, REVS]),
    dict(name='pedals', texts=[
        text('Clutch', 8, 356, 172, 72, 'CLUTCH', 'Large'), text('Brake', 184, 356, 172, 72, 'BRAKE', 'Large'),
        text('Throttle', 360, 356, 172, 72, 'THR', 'Large'),
        text('GearSmall', 540, 8, 252, 100, 'GEAR', 'Large'), text('Speed', 540, 112, 252, 100, 'KM/H', 'Large'),
        text('Abs', 540, 216, 124, 100, 'ABS', 'Large'), text('Tc', 668, 216, 124, 100, 'TC', 'Large'),
        text('Angle', 540, 320, 252, 108, 'STEER', 'Large'),
    ], bars=[
        bar('Clutch', 8, 8, 172, 340, 'up', 20, [(0, BLUE)]),
        bar('Brake', 184, 8, 172, 340, 'up', 20, [(0, RED)]),
        bar('Throttle', 360, 8, 172, 340, 'up', 20, [(0, GREEN)]),
        bar('Steer', 8, 438, 784, 34, 'right', 40, [(0, YELLOW)]),
    ]),
    dict(name='force', texts=[
        text('TorqueHuge', 8, 8, 516, 212, 'NM', 'Huge'),
        text('State', 528, 8, 264, 104, 'BASE'), text('Fault', 528, 116, 264, 104, 'CHECK'),
        text('Gain', 8, 324, 193, 148, 'FFB', 'Large'), text('Limit', 205, 324, 193, 148, 'MAX NM', 'Large'),
        text('Range', 402, 324, 193, 148, 'RANGE', 'Large'), text('Angle', 599, 324, 193, 148, 'STEER', 'Large'),
    ], bars=[bar('Torque', 8, 232, 784, 80, 'right', 40,
                 [(0, RED), (4, YELLOW), (10, GREEN), (30, YELLOW), (36, RED)])]),
]


def font_for(weight, cap):
    path = str(HERE / f'fonts/SairaSemiCondensed-{weight}.ttf')
    size = cap
    while True:
        f = ImageFont.truetype(path, size)
        box = f.getbbox('H', anchor='ls')
        if -box[1] >= cap:
            return f
        size += 1


def segment(b, i):
    n = b['segments']
    if b['kind'] == 'right':
        x0, x1 = b['x'] + i * b['w'] // n, b['x'] + (i + 1) * b['w'] // n
        return x0, b['y'], x1 - x0, b['h']
    y0, y1 = b['y'] + b['h'] - (i + 1) * b['h'] // n, b['y'] + b['h'] - i * b['h'] // n
    return b['x'], y0, b['w'], y1 - y0


def car(d, cx, top):
    """A generic single-seater seen from above, for the car page."""
    body, dark = exact('#23282c'), exact('#141719')
    def poly(points, fill=body):
        full = [(cx + x, top + y) for x, y in points] + [(cx - x, top + y) for x, y in reversed(points)]
        d.polygon(full, fill=fill, outline=LINE)
    for y, w, h in ((40, 26, 56), (196, 32, 62)):
        for side in (-1, 1):
            x = cx + side * 92
            d.rounded_rectangle((x - w // 2, top + y, x + w // 2, top + y + h), 6, fill=dark, outline=LINE)
            d.line((cx + side * 14, top + y + h // 2, x - side * w // 2, top + y + h // 2 - 8), fill=LINE, width=3)
            d.line((cx + side * 14, top + y + h // 2 + 14, x - side * w // 2, top + y + h // 2 + 6), fill=LINE, width=3)
    poly([(0, 2), (100, 14), (102, 26), (0, 20)])
    poly([(7, 6), (14, 60), (20, 96), (52, 112), (56, 160), (34, 206), (12, 258), (0, 262)])
    poly([(0, 260), (74, 260), (74, 276), (0, 276)])
    d.ellipse((cx - 13, top + 108, cx + 13, top + 144), fill=dark, outline=RED, width=2)
    d.line((cx, top + 96, cx, top + 112), fill=RED, width=3)


def background(page, lit):
    im = Image.new('RGB', (W, H), BLACK)
    d = ImageDraw.Draw(im)
    small = font_for(600, 11)
    if page['name'] == 'car':
        car(d, 400, 70)
    for t in page['texts']:
        d.rectangle((t['x'], t['y'], t['x'] + t['w'] - 1, t['y'] + t['h'] - 1), fill=CELL, outline=LINE)
        if t['label']:
            d.text((t['x'] + 7, t['y'] + t['h'] - 7), t['label'], font=small, fill=LABEL, anchor='ls')
    for b in page['bars']:
        for i in range(b['segments']):
            x, y, w, h = segment(b, i)
            color = [c for first, c in b['colors'] if i >= first][-1]
            d.rectangle((x + 1, y + 1, x + w - 2, y + h - 2), fill=color if lit else OFF)
    return im


def label_room(t):
    # Large cells keep their label visible under the number.
    return 19 if t['label'] and t['h'] >= 56 else 0


def text_box(t):
    return t['x'] + 2, t['y'] + 2, t['w'] - 4, t['h'] - 4 - label_room(t)


class Sheets:
    """Glyphs in every colour, packed into full-screen pictures."""

    def __init__(self):
        self.pages, self.x, self.y, self.row = [], W, H, 0

    def place(self, w, h):
        if self.x + w > W:
            self.x, self.y, self.row = 0, self.y + self.row, 0
        if not self.pages or self.y + h > H:
            self.pages.append(Image.new('RGB', (W, H), BLACK))
            self.x = self.y = self.row = 0
        spot = (len(self.pages) - 1, self.x, self.y)
        self.x += w
        self.row = max(self.row, h)
        return spot


def main():
    out = HERE / 'pictures'
    out.mkdir(exist_ok=True)
    for old in out.glob('*.png'):
        old.unlink()
    pictures = []

    def save(im, name):
        im.save(out / f'{len(pictures):02d}_{name}.png')
        pictures.append(name)

    for p in PAGES:
        save(background(p, False), p['name'] + '_off')
        save(background(p, True), p['name'] + '_on')

    sheets, first_sheet, glyphs, fonts = Sheets(), len(pictures), [], {}
    for name, (weight, cap, chars, inks) in FONTS.items():
        f = font_for(weight, cap)
        digit = max(round(f.getlength(c)) for c in DIGITS)
        height = cap + 4
        widths = {c: digit if c in DIGITS else max(2, round(f.getlength(c))) for c in chars}
        fonts[name] = dict(height=height, chars=chars, widths=widths, inks=inks, first=len(glyphs))
        for ink in inks:
            color, back = INKS[ink]
            for c in chars:
                w = widths[c]
                sheet, x, y = sheets.place(w, height)
                glyph = Image.new('RGB', (w, height), back)
                ImageDraw.Draw(glyph).text((w / 2, height - 2), c, font=f, fill=color, anchor='ms')
                sheets.pages[sheet].paste(glyph, (x, y))
                glyphs.append((first_sheet + sheet, x, y, w))
    for im in sheets.pages:
        save(im, 'glyphs')

    ids = list(dict.fromkeys(t['id'] for p in PAGES for t in p['texts']))
    bar_ids = list(dict.fromkeys(b['id'] for p in PAGES for b in p['bars']))
    h = ['// Generated by display/build.py. Do not edit.', '#pragma once', '#include <cstdint>', '',
         'namespace srp::layout {', '',
         'enum class Ink : uint8_t { ' + ', '.join(INKS) + ' };',
         'enum class TextId : uint8_t {\n  ' + ',\n  '.join(ids) + ',\n};',
         'enum class BarId : uint8_t { ' + ', '.join(bar_ids) + ' };', '',
         'struct Glyph { uint8_t picture; uint16_t x, y; uint8_t w; };',
         'struct Font {', '  const char* chars;', '  uint8_t height;', '  uint16_t first;',
         '  int8_t ink_row[%d];  // -1 = not available' % len(INKS), '};',
         '// The box is the area the text may cover.',
         'struct Text { uint8_t page; TextId id; uint8_t font; uint16_t x, y, w, h; };',
         'struct Bar { uint8_t page; BarId id; bool vertical; uint8_t segments; uint16_t x, y, w, h; };', '',
         '// Background of the inks that fill their box, 0 = the picture shows through.',
         'constexpr uint16_t INK_FILL[] = {' +
         ', '.join('0' if back == CELL else str(rgb565(back)) for _, back in INKS.values()) + '};', '',
         'constexpr Font FONTS[] = {']
    for f in fonts.values():
        rows = [f['inks'].index(i) if i in f['inks'] else -1 for i in INKS]
        h.append('    {"%s", %d, %d, {%s}},' % (f['chars'], f['height'], f['first'], ', '.join(map(str, rows))))
    h += ['};', '', 'constexpr Text TEXTS[] = {']
    order = list(fonts)
    for n, p in enumerate(PAGES):
        for t in p['texts']:
            h.append('    {%d, TextId::%s, %d, %d, %d, %d, %d},' % (n, t['id'], order.index(t['font']), *text_box(t)))
    h += ['};', '', 'constexpr Bar BARS[] = {']
    for n, p in enumerate(PAGES):
        for b in p['bars']:
            h.append('    {%d, BarId::%s, %s, %d, %d, %d, %d, %d},' % (
                n, b['id'], 'true' if b['kind'] == 'up' else 'false', b['segments'], b['x'], b['y'], b['w'], b['h']))
    h += ['};', '', 'constexpr Glyph GLYPHS[] = {']
    line = '   '
    for g in glyphs:
        item = ' {%d,%d,%d,%d},' % g
        if len(line) + len(item) > 100:
            h.append(line)
            line = '   '
        line += item
    h += [line, '};', '', '}  // namespace srp::layout', '']
    (HERE.parent / 'core/dash_layout.h').write_text('\n'.join(h))

    hexed = lambda c: '#%02x%02x%02x' % c
    (HERE / 'layout.json').write_text(json.dumps(dict(
        width=W, height=H, font='Saira Semi Condensed',
        inks={k: dict(text=hexed(a), background=hexed(b)) for k, (a, b) in INKS.items()},
        fonts={k: dict(weight=v[0], cap_height=v[1]) for k, v in FONTS.items()},
        pictures=[f'{n:02d}_{p}.png' for n, p in enumerate(pictures)],
        pages=[dict(name=p['name'],
                    texts=[{**{k: t[k] for k in ('id', 'label', 'font')}, 'cell': [t[k] for k in 'xywh'],
                            'box': list(text_box(t))} for t in p['texts']],
                    bars=[dict(id=b['id'], cell=[b[k] for k in 'xywh'], direction=b['kind'], segments=b['segments'],
                               colors=[[i, hexed(c)] for i, c in b['colors']]) for b in p['bars']])
               for p in PAGES]), indent=1) + '\n')
    print(len(pictures), 'pictures,', len(glyphs), 'glyphs')


main()
