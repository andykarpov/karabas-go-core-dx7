#!/usr/bin/env python3
"""UI sketches of the DX7 core for approval (docs/PLAN.md "Интерфейс"): 640 x 480, 8-bit palette, the Terminus
fonts of the firmware (src/fw/font/*.h), the 32 x 32 hardware cursor. Writes docs/ui/<name>.png (1:1) and
<name>_x2.png (2x, for viewing).  usage: sketch_ui.py [outdir]"""
import os, re, sys
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
W, H = 640, 480

PAL = [
    0x101418,  # 0 bg
    0x1e252c,  # 1 panel
    0x2a333d,  # 2 panel hi (hover / active tab)
    0x3a4652,  # 3 frame
    0xd8dee4,  # 4 text
    0x7c8894,  # 5 dim text
    0xf0a030,  # 6 accent
    0x7a5418,  # 7 accent dark
    0x60c060,  # 8 green (note on, meter)
    0xe05050,  # 9 red (clip, mute)
    0x4a90d0,  # 10 blue (selection)
    0x0e2a24,  # 11 display bg
    0x7fe0c0,  # 12 display text
    0x000000,  # 13 black
    0xffffff,  # 14 white
    0xd0c040,  # 15 yellow (meter top)
]
BG, PANEL, HI, FRAME, TEXT, DIM, ACC, ACCD, GREEN, RED, BLUE, LCDBG, LCD, BLACK, WHITE, YEL = range(16)


def load_font(name):
    s = open(os.path.join(ROOT, 'fw', 'font', name + '.h')).read()
    w = int(re.search(r'_W (\d+)', s).group(1)); h = int(re.search(r'_H (\d+)', s).group(1))
    rows = [[int(x, 0) for x in g.split(',') if x.strip()] for g in re.findall(r'\{([0-9a-fx, ]+)\}', s)]
    return w, h, rows


FONTS = {'n': load_font('ter16'), 'b': load_font('ter16b'), 's': load_font('ter12')}


class Canvas:
    def __init__(self):
        self.px = bytearray(W * H)

    def fill(self, x, y, w, h, c):
        for j in range(max(0, y), min(H, y + h)):
            a = j * W
            for i in range(max(0, x), min(W, x + w)):
                self.px[a + i] = c

    def rect(self, x, y, w, h, c):
        self.fill(x, y, w, 1, c); self.fill(x, y + h - 1, w, 1, c)
        self.fill(x, y, 1, h, c); self.fill(x + w - 1, y, 1, h, c)

    def dot(self, x, y, c):
        if 0 <= x < W and 0 <= y < H: self.px[y * W + x] = c

    def line(self, x0, y0, x1, y1, c):
        dx, dy = abs(x1 - x0), -abs(y1 - y0)
        sx, sy = (1 if x0 < x1 else -1), (1 if y0 < y1 else -1)
        e = dx + dy
        while True:
            self.dot(x0, y0, c)
            if x0 == x1 and y0 == y1: break
            e2 = 2 * e
            if e2 >= dy: e += dy; x0 += sx
            if e2 <= dx: e += dx; y0 += sy

    def text(self, x, y, s, fg, bg=None, f='s'):
        w, h, rows = FONTS[f]
        for ch in s:
            g = rows[ord(ch) - 32] if 32 <= ord(ch) <= 126 else rows[ord('?') - 32]
            for j in range(h):
                for i in range(w):
                    if (g[j] << i) & 0x80: self.dot(x + i, y + j, fg)
                    elif bg is not None: self.dot(x + i, y + j, bg)
            x += w
        return x

    def tw(self, s, f='s'):
        return len(s) * FONTS[f][0]

    def cursor(self, x, y):
        a = ["B", "BB", "BWB", "BWWB", "BWWWB", "BWWWWB", "BWWWWWB", "BWWWWWWB", "BWWWWWWWB", "BWWWWWWWWB",
             "BWWWWWBBBB", "BWWBWWB", "BWB BWWB", "BB  BWWB", "B    BWWB", "     BWWB", "      BB"]
        for j, r in enumerate(a):
            for i, ch in enumerate(r):
                if ch == 'B': self.dot(x + i, y + j, BLACK)
                elif ch == 'W': self.dot(x + i, y + j, WHITE)

    def save(self, path):
        im = Image.frombytes('P', (W, H), bytes(self.px))
        pal = []
        for c in PAL + [0] * (256 - len(PAL)): pal += [(c >> 16) & 255, (c >> 8) & 255, c & 255]
        im.putpalette(pal)
        im.save(path + '.png')
        im.resize((W * 2, H * 2), Image.NEAREST).save(path + '_x2.png')


# ------------------------------------------------------------------ shared widgets

def header(c, active, right):
    c.fill(0, 0, W, 22, PANEL)
    c.fill(0, 22, W, 1, FRAME)
    c.text(8, 3, "DX7 x8", ACC, f='b')
    x = 72
    for t in ("Performance", "Voice", "Library", "Setup"):
        w = c.tw(t, 'n') + 16
        if t == active:
            c.fill(x, 0, w, 22, HI); c.fill(x, 20, w, 2, ACC)
            c.text(x + 8, 3, t, TEXT, f='n')
        else:
            c.text(x + 8, 3, t, DIM, f='n')
        x += w
    c.text(W - 8 - c.tw(right), 5, right, DIM)


def hslider(c, x, y, w, frac, label=None, val=None, centre=False):
    if label: c.text(x, y, label, DIM)
    yy = y + (13 if label else 0)
    c.fill(x, yy + 2, w, 4, BG); c.rect(x, yy + 2, w, 4, FRAME)
    k = x + int(frac * (w - 5))
    if centre:
        m = x + (w - 5) // 2
        c.fill(min(m, k) + 2, yy + 3, abs(k - m) + 1, 2, ACC)
        c.fill(m + 2, yy, 1, 8, DIM)
    else:
        c.fill(x + 1, yy + 3, k - x + 1, 2, ACC)
    c.fill(k, yy, 5, 8, TEXT)
    if val is not None: c.text(x + w - c.tw(val), y, val, TEXT)


def button(c, x, y, w, t, on=False, hover=False):
    c.fill(x, y, w, 16, ACCD if on else (HI if hover else PANEL)); c.rect(x, y, w, 16, ACC if on else FRAME)
    c.text(x + (w - c.tw(t)) // 2, y + 2, t, WHITE if on else TEXT)


def status(c, s):
    c.fill(0, H - 16, W, 16, PANEL); c.fill(0, H - 17, W, 1, FRAME)
    c.text(6, H - 14, s, DIM)


# ------------------------------------------------------------------ 1. Performance

def performance():
    c = Canvas(); c.fill(0, 0, W, H, BG)
    header(c, "Performance", "Voices 23/128  CPU 41%")
    # the performance line
    c.fill(0, 23, W, 22, BG)
    c.fill(6, 26, 300, 17, LCDBG); c.rect(6, 26, 300, 17, FRAME)
    c.text(12, 27, "P012 TX816 SPLIT PIANO/STR", LCD, f='n')
    button(c, 314, 27, 20, "<"); button(c, 338, 27, 20, ">")
    button(c, 366, 27, 42, "Save"); button(c, 412, 27, 42, "Init")
    c.text(470, 29, "Midi", DIM); c.fill(500, 31, 7, 7, GREEN)
    c.text(514, 29, "Ch 1  C3 vel 92", TEXT)
    names = ["E.PIANO 1", "STRINGS 1", "BASS 1", "BRASS 1", "MARIMBA", "TUB BELLS", "SYN-LEAD 1", "-- INIT --"]
    banks = ["rom1a 11", "rom1a 28", "rom1a 15", "rom1a  1", "rom1a 22", "rom1a 26", "rom1b  3", "rom1a 32"]
    chans = [1, 1, 2, 3, 4, 5, 6, 16]
    lo = ["C-2", "C4", "C-2", "C-2", "C-2", "C-2", "C-2", "C-2"]
    hi = ["B3", "G8", "G8", "G8", "G8", "G8", "G8", "G8"]
    vol = [0.78, 0.62, 0.85, 0.7, 0.55, 0.5, 0.66, 0.0]
    pan = [0.5, 0.5, 0.5, 0.35, 0.65, 0.3, 0.7, 0.5]
    rev = [0.3, 0.6, 0.0, 0.25, 0.4, 0.5, 0.2, 0.0]
    lvl = [0.7, 0.45, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0]
    for i in range(8):
        x, y, w = 4 + i * 79, 50, 76
        sel = i == 0
        c.fill(x, y, w, 344, HI if sel else PANEL); c.rect(x, y, w, 344, ACC if sel else FRAME)
        c.text(x + 4, y + 2, "TG%d" % (i + 1), ACC if sel else TEXT, f='b')
        c.fill(x + w - 12, y + 6, 7, 7, GREEN if lvl[i] > 0 else BG); c.rect(x + w - 12, y + 6, 7, 7, FRAME)
        c.fill(x + 3, y + 20, w - 6, 28, LCDBG); c.rect(x + 3, y + 20, w - 6, 28, FRAME)
        c.text(x + 6, y + 22, names[i], LCD); c.text(x + 6, y + 34, banks[i], DIM)
        rows = [("Ch", "%d" % chans[i]), ("Lo", lo[i]), ("Hi", hi[i]), ("Trns", "+12" if i == 2 else "0"),
                ("Det", "-3" if i == 1 else "0"), ("Poly", "mono" if i == 2 else "poly")]
        for j, (a, b) in enumerate(rows):
            yy = y + 54 + j * 14
            c.text(x + 5, yy, a, DIM); c.text(x + w - 5 - c.tw(b), yy, b, TEXT)
        hslider(c, x + 5, y + 140, w - 10, pan[i], "Pan", "C" if pan[i] == 0.5 else ("L%d" % round((0.5 - pan[i]) * 126) if pan[i] < 0.5 else "R%d" % round((pan[i] - 0.5) * 126)), centre=True)
        hslider(c, x + 5, y + 166, w - 10, rev[i], "Rev", "%d" % round(rev[i] * 99))
        # the fader and the meter
        fy, fh = y + 196, 120
        c.fill(x + 22, fy, 4, fh, BG); c.rect(x + 22, fy, 4, fh, FRAME)
        ky = fy + int((1 - vol[i]) * (fh - 8))
        c.fill(x + 14, ky, 20, 8, TEXT); c.fill(x + 15, ky + 3, 18, 2, BG)
        c.fill(x + 44, fy, 8, fh, BG); c.rect(x + 44, fy, 8, fh, FRAME)
        lh = int(lvl[i] * (fh - 2))
        for k in range(lh):
            yy = fy + fh - 2 - k
            c.fill(x + 45, yy, 6, 1, RED if k > fh * 0.9 else YEL if k > fh * 0.7 else GREEN)
        c.text(x + 5, fy + fh + 4, "%3d" % round(vol[i] * 127), TEXT)
        button(c, x + 30, fy + fh + 4, 18, "M", on=(i == 7)); button(c, x + 52, fy + fh + 4, 18, "S")
    # the reverb and the master
    y = 400
    c.fill(4, y, W - 8, 60, PANEL); c.rect(4, y, W - 8, 60, FRAME)
    c.text(10, y + 3, "Reverb", ACC, f='b')
    for i, (t, f, v) in enumerate((("Size", 0.7, "70"), ("Damp", 0.5, "50"), ("Lowpass", 0.8, "80"), ("Diffusion", 0.65, "65"), ("Level", 0.45, "45"))):
        hslider(c, 10 + i * 96, y + 22, 86, f, t, v)
    c.fill(492, y + 4, 1, 52, FRAME)
    c.text(500, y + 3, "Master", ACC, f='b')
    hslider(c, 500, y + 22, 128, 0.8, "Volume", "100")
    status(c, "SD: /DX7/PERF/P012.ini   Left: change  Wheel: fine  Right: menu  Double click a voice: Voice editor")
    c.cursor(x := 4 + 0 * 79 + 20, 50 + 196 + int((1 - 0.78) * 112) + 4)
    return c


# ------------------------------------------------------------------ 2. Voice editor

ALG5 = {'carriers': [1, 3, 5], 'mods': [(2, 1), (4, 3), (6, 5)], 'fb': 6}


def algorithm(c, x, y):
    c.fill(x, y, 150, 150, LCDBG); c.rect(x, y, 150, 150, FRAME)
    c.text(x + 4, y + 2, "ALG 5", LCD)
    pos = {1: (x + 20, y + 110), 2: (x + 20, y + 70), 3: (x + 62, y + 110), 4: (x + 62, y + 70), 5: (x + 104, y + 110), 6: (x + 104, y + 70)}
    for a, b in ALG5['mods']:
        (ax, ay), (bx, by) = pos[a], pos[b]
        c.line(ax + 13, ay + 16, bx + 13, by, LCD)
    for k in ALG5['carriers']:
        px, py = pos[k]; c.line(px + 13, py + 16, px + 13, y + 138, LCD)
    c.line(pos[1][0] + 13, y + 138, pos[5][0] + 13, y + 138, LCD)
    fx, fy = pos[6]  # feedback loop
    c.line(fx + 13, fy, fx + 13, fy - 8, LCD); c.line(fx + 13, fy - 8, fx + 32, fy - 8, LCD)
    c.line(fx + 32, fy - 8, fx + 32, fy + 22, LCD); c.line(fx + 32, fy + 22, fx + 13, fy + 22, LCD)
    for k, (px, py) in pos.items():
        car = k in ALG5['carriers']
        c.fill(px, py, 27, 16, LCD if car else LCDBG); c.rect(px, py, 27, 16, LCD)
        c.text(px + 10, py + 2, str(k), LCDBG if car else LCD)


def eg_graph(c, x, y, w, h, rates, levels, big=False, sel=None):
    c.fill(x, y, w, h, BG); c.rect(x, y, w, h, FRAME)
    if big:
        for k in (0.25, 0.5, 0.75): c.fill(x + 1, y + int(h * k), w - 2, 1, PANEL)
    pts, t = [(x + 2, y + h - 2)], x + 2
    seg = (w - 4) * 0.8 / 3
    for i in range(3):
        t += max(2, int(seg * (1 - rates[i] / 99) + 3))
        pts.append((t, y + h - 2 - int(levels[i] / 99 * (h - 4))))
    pts.append((x + int((w - 4) * 0.82), pts[-1][1]))   # the sustain to the key off
    pts.append((x + w - 3, y + h - 2 - int(levels[3] / 99 * (h - 4))))
    for a, b in zip(pts, pts[1:]): c.line(a[0], a[1], b[0], b[1], ACC)
    if big:
        c.fill(pts[3][0], y + 1, 1, h - 2, FRAME)
        c.text(pts[3][0] + 3, y + 2, "key off", DIM)
        for k, p in enumerate(pts[1:4] + pts[5:]):
            col = WHITE if k == sel else ACC
            c.fill(p[0] - 3, p[1] - 3, 7, 7, col); c.rect(p[0] - 3, p[1] - 3, 7, 7, BLACK)
    return pts


def voice():
    c = Canvas(); c.fill(0, 0, W, H, BG)
    header(c, "Voice", "TG1  rom1a 11")
    c.fill(6, 26, 220, 17, LCDBG); c.rect(6, 26, 220, 17, FRAME)
    c.text(12, 27, "E.PIANO 1", LCD, f='n')
    for i, t in enumerate(("TG1", "Compare", "Store", "Init", "Undo")):
        button(c, 234 + i * 64, 27, 58, t, on=(i == 0))
    c.text(560, 29, "SysEx", DIM); c.fill(598, 31, 7, 7, BG); c.rect(598, 31, 7, 7, FRAME)
    algorithm(c, 6, 50)
    # common
    x0 = 164
    c.fill(x0, 50, 470, 150, PANEL); c.rect(x0, 50, 470, 150, FRAME)
    common = [("Algorithm", 0.13, "5"), ("Feedback", 6 / 7, "6"), ("Transpose", 0.5, "C3"), ("Osc key sync", 1, "on")]
    for i, (t, f, v) in enumerate(common): hslider(c, x0 + 8, 56 + i * 30, 140, f, t, v)
    c.text(x0 + 164, 54, "LFO", ACC, f='b')
    lfo = [("Wave", 0.0, "triangle"), ("Speed", 34 / 99, "34"), ("Delay", 33 / 99, "33"), ("PMD", 0.0, "0"), ("AMD", 0.0, "0"), ("Sync", 0, "off")]
    for i, (t, f, v) in enumerate(lfo): hslider(c, x0 + 164 + (i // 3) * 150, 72 + (i % 3) * 30, 140, f, t, v)
    c.text(x0 + 8, 176, "Pitch EG", ACC, f='b')
    eg_graph(c, x0 + 80, 172, 160, 24, [94, 67, 95], [50, 50, 50, 50])
    c.text(x0 + 250, 178, "R 94 67 95 60  L 50 50 50 50", DIM)
    # the operators
    y0 = 206
    for t, x in (("OP", 8), ("on", 36), ("mode", 66), ("freq", 118), ("fine", 160), ("det", 192), ("level", 232),
                 ("vel", 290), ("ams", 320), ("rsc", 350), ("key scale", 394), ("EG", 470)):
        c.text(x, y0, t, DIM)
    ops = [  # coarse, fine, det, level, vel, ams, rs
        (1, 0, 3, 99, 2, 0, 3), (14, 0, 0, 58, 7, 0, 3), (1, 0, 0, 99, 2, 0, 3),
        (1, 0, 0, 89, 6, 0, 3), (1, 0, -2, 99, 0, 0, 3), (1, 0, 2, 79, 6, 0, 3)]
    egs = [([96, 25, 25, 67], [99, 75, 0, 0]), ([95, 50, 35, 78], [99, 75, 0, 0]), ([95, 20, 20, 50], [99, 95, 0, 0]),
           ([95, 29, 20, 50], [99, 95, 0, 0]), ([95, 20, 20, 50], [99, 95, 0, 0]), ([95, 29, 20, 50], [99, 95, 0, 0])]
    for k in range(6):
        y = y0 + 16 + k * 22
        sel = k == 1
        c.fill(4, y - 2, W - 8, 21, HI if sel else PANEL)
        if sel: c.rect(4, y - 2, W - 8, 21, ACC)
        co, fi, de, le, ve, am, rs = ops[k]
        c.text(10, y + 2, "%d" % (k + 1), ACC if sel else TEXT, f='s')
        button(c, 34, y, 22, "on", on=True)
        c.text(66, y + 2, "ratio", TEXT)
        c.text(112, y + 2, "%5.2f" % (co * (1 + fi / 100)) if co else " 0.50", TEXT)
        c.text(166, y + 2, "%3d" % fi, TEXT); c.text(196, y + 2, "%+d" % de, TEXT)
        c.fill(232, y + 4, 36, 6, BG); c.fill(232, y + 4, int(36 * le / 99), 6, ACC); c.text(272, y + 2, "%2d" % le, TEXT)
        c.text(296, y + 2, "%d" % ve, TEXT); c.text(326, y + 2, "%d" % am, TEXT); c.text(356, y + 2, "%d" % rs, TEXT)
        c.text(394, y + 2, "A3 -LN +EX", DIM)
        eg_graph(c, 470, y - 1, 160, 19, egs[k][0], egs[k][1])
    # the envelope of the selected operator, large
    y = y0 + 16 + 6 * 22 + 4
    c.text(10, y, "OP2 envelope", ACC, f='b')
    c.text(130, y + 2, "drag a point: rate (x) and level (y)   R 95 50 35 78   L 99 75 0 0", DIM)
    pts = eg_graph(c, 6, y + 18, W - 12, H - 20 - (y + 18), egs[1][0], egs[1][1], big=True, sel=1)
    status(c, "Left drag: change  Wheel: fine  Right: copy / paste operator  Ctrl+click: all operators")
    c.cursor(pts[2][0] + 2, pts[2][1] + 2)
    return c


# ------------------------------------------------------------------ 3. Library

def library():
    c = Canvas(); c.fill(0, 0, W, H, BG)
    header(c, "Library", "SD2: 14.2 GB free")
    # the files
    c.fill(4, 28, 190, 430, PANEL); c.rect(4, 28, 190, 430, FRAME)
    c.text(10, 31, "/DX7/BANKS", ACC, f='b')
    files = ["..", "[FACTORY]", "[USER]", "rom1a.syx", "rom1b.syx", "rom2a.syx", "rom2b.syx", "rom3a.syx",
             "rom3b.syx", "rom4a.syx", "rom4b.syx", "brass.syx", "e-piano.syx", "pads_01.syx", "my_bank.syx"]
    for i, f in enumerate(files):
        y = 52 + i * 15
        if i == 3: c.fill(6, y - 1, 186, 14, BLUE)
        c.text(12, y, f, WHITE if i == 3 else (ACC if f.startswith('[') or f == '..' else TEXT))
    c.fill(186, 52, 4, 400, BG); c.fill(186, 52, 4, 120, FRAME)
    # the bank
    x0 = 198
    c.fill(x0, 28, 272, 430, PANEL); c.rect(x0, 28, 272, 430, FRAME)
    c.text(x0 + 6, 31, "rom1a.syx  32 voices", ACC, f='b')
    vn = ["BRASS   1", "BRASS   2", "BRASS   3", "STRINGS 1", "STRINGS 2", "STRINGS 3", "ORCHESTRA", "PIANO   1",
          "PIANO   2", "PIANO   3", "E.PIANO 1", "GUITAR  1", "GUITAR  2", "SYN-LEAD 1", "BASS    1", "BASS    2",
          "E.ORGAN 1", "PIPES   1", "HARPSICH 1", "CLAV    1", "VIBE    1", "MARIMBA", "KOTO", "FLUTE   1",
          "ORCH-CHIME", "TUB BELLS", "STEEL DRUM", "TIMPANI", "REFS WHISL", "VOICE   1", "TRAIN", "TAKE OFF"]
    for i, n in enumerate(vn):
        col, r = i // 16, i % 16
        x, y = x0 + 6 + col * 132, 52 + r * 24
        sel = i == 10
        c.fill(x, y, 128, 21, BLUE if sel else BG); c.rect(x, y, 128, 21, ACC if i == 21 else FRAME)
        c.text(x + 4, y + 4, "%2d" % (i + 1), WHITE if sel else DIM)
        c.text(x + 24, y + 4, n, WHITE if sel else TEXT)
    # the target
    x1 = 474
    c.fill(x1, 28, 162, 430, PANEL); c.rect(x1, 28, 162, 430, FRAME)
    c.text(x1 + 6, 31, "Voice 11", ACC, f='b')
    c.fill(x1 + 6, 50, 150, 17, LCDBG); c.rect(x1 + 6, 50, 150, 17, FRAME)
    c.text(x1 + 10, 51, "E.PIANO 1", LCD, f='n')
    c.text(x1 + 6, 74, "ALG 5  FB 6", DIM)
    c.text(x1 + 6, 94, "Load to TG", DIM)
    for i in range(8):
        button(c, x1 + 6 + (i % 4) * 38, 110 + (i // 4) * 20, 34, "%d" % (i + 1), on=(i == 0))
    for i, t in enumerate(("Play C3", "Copy", "Paste", "Rename", "Save bank", "Send SysEx")):
        button(c, x1 + 6, 162 + i * 22, 150, t, hover=(i == 0))
    c.text(x1 + 6, 300, "Performances", ACC, f='b')
    perfs = ["P001 TX816 INIT", "P002 PIANO LAYER", "P012 SPLIT PIANO", "P013 BRASS+STR", "P020 BELLS 8x"]
    for i, p in enumerate(perfs):
        y = 320 + i * 15
        if i == 2: c.fill(x1 + 4, y - 1, 154, 14, BLUE)
        c.text(x1 + 8, y, p[:24], WHITE if i == 2 else TEXT)
    button(c, x1 + 6, 400, 72, "Load"); button(c, x1 + 84, 400, 72, "Save")
    button(c, x1 + 6, 422, 150, "Import .ini (MiniDexed)")
    status(c, "Drag a voice onto a TG number or another slot (copy).  Double click: load to the selected TG")
    c.cursor(x0 + 6 + 140 + 30, 52 + 10 * 24 + 10)
    return c


# ------------------------------------------------------------------ the cursor, 8x

def cursor_sheet():
    c = Canvas(); c.fill(0, 0, W, H, BG)
    c.text(8, 8, "Hardware cursor 32 x 32 (2 bits: transparent / black / white / inverse), hot spot 0,0", TEXT, f='n')
    t = Canvas(); t.fill(0, 0, 32, 32, PANEL); t.cursor(0, 0)
    for j in range(32):
        for i in range(32):
            v = t.px[j * W + i]
            c.fill(40 + i * 8, 40 + j * 8, 7, 7, v)
    c.rect(39, 39, 257, 257, FRAME)
    c.text(320, 60, "arrow (shown)", TEXT)
    c.text(320, 80, "planned: hand (drag), I-beam (rename),", DIM)
    c.text(320, 94, "  resize <-> (EG points), wait", DIM)
    return c


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(ROOT), 'docs', 'ui')
    os.makedirs(out, exist_ok=True)
    for name, fn in (("1_performance", performance), ("2_voice", voice), ("3_library", library), ("4_cursor", cursor_sheet)):
        fn().save(os.path.join(out, name))
        print(os.path.join(out, name + ".png"))


if __name__ == '__main__':
    main()
