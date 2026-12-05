# f4_common.py - the drawing of the Ф4 UI sketches as the core will draw them: 640 x 480, a palette index a pixel,
# the core's own fonts (src/fw/font/ter*.h: Terminus 8x16, 8x16 bold, 6x12; ASCII 32..126 only), the primitives
# of src/fw/gfx.h (fill, hline, vline, rect, text) and the few new ones the sketches need (marked NEW).
# Part of karabas-go-core-dx7 (GPL-3). Run the sketch scripts from this folder: python3 f4_style.py etc.
import os
import re
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
FONTS = os.path.join(HERE, '..', '..', 'src', 'fw', 'font')
W, H = 640, 480

# the palette: 0..6 = the core's pal[] now (src/fw/main.c), 7.. new
PAL = [
    ('BG',       0x101418), ('PANEL',    0x1e252c), ('TEXT',     0xd8dee4), ('DIM',      0x7c8894),
    ('ACCENT',   0xf0a030), ('FRAME',    0x3a4652), ('OK',       0x60c060), ('HOVER',    0x28313a),
    ('INSET',    0x0c0f12), ('ACC_DK',   0x8a5c1c), ('HOT',      0xe05040), ('FRAME_HI', 0x5a6874),
    ('SEL',      0x2c3742), ('OK_DK',    0x1f3320), ('OFF',      0x4a545e), ('BLUE',     0x5aa0d8),
]
C = {n: i for i, (n, _) in enumerate(PAL)}


def _font(name, h):
    src = open(os.path.join(FONTS, name)).read()
    body = src[src.index('= {') + 3:]
    rows = [int(x, 16) for x in re.findall(r'0x([0-9a-fA-F]{2})', body)]
    return [rows[i * h:(i + 1) * h] for i in range(95)]


FONT_N, FONT_B, FONT_S = 0, 1, 2
FONT = {FONT_N: (_font('ter16.h', 16), 8, 16), FONT_B: (_font('ter16b.h', 16), 8, 16), FONT_S: (_font('ter12.h', 12), 6, 12)}


class Canvas:
    def __init__(self, w=W, h=H, bg='BG'):
        self.w, self.h = w, h
        self.im = Image.new('P', (w, h), C[bg])
        flat = []
        for _, rgb in PAL:
            flat += [rgb >> 16, rgb >> 8 & 255, rgb & 255]
        flat += [255, 0, 255] * (256 - len(PAL))
        self.im.putpalette(flat)
        self.px = self.im.load()

    def put(self, x, y, c):
        if 0 <= x < self.w and 0 <= y < self.h:
            self.px[x, y] = C[c] if isinstance(c, str) else c

    # gfx.h
    def fill(self, x, y, w, h, c):
        for j in range(y, y + h):
            for i in range(x, x + w):
                self.put(i, j, c)

    def hline(self, x, y, w, c): self.fill(x, y, w, 1, c)
    def vline(self, x, y, h, c): self.fill(x, y, 1, h, c)

    def rect(self, x, y, w, h, c):
        self.hline(x, y, w, c); self.hline(x, y + h - 1, w, c)
        self.vline(x, y, h, c); self.vline(x + w - 1, y, h, c)

    def text(self, x, y, s, fg, bg=None, font=FONT_N):
        glyphs, gw, gh = FONT[font]
        for ch in s:
            g = glyphs[ord(ch) - 32] if 32 <= ord(ch) < 127 else glyphs[ord('?') - 32]
            for r in range(gh):
                for b in range(gw):
                    if g[r] & (0x80 >> b): self.put(x + b, y + r, fg)
                    elif bg is not None: self.put(x + b, y + r, bg)
            x += gw
        return x

    # NEW: a line (Bresenham), for the envelope graphs / the algorithm picture later; a triangle (a drop-down mark)
    def line(self, x0, y0, x1, y1, c):
        dx, dy = abs(x1 - x0), -abs(y1 - y0)
        sx, sy = (1 if x0 < x1 else -1), (1 if y0 < y1 else -1)
        e = dx + dy
        while True:
            self.put(x0, y0, c)
            if x0 == x1 and y0 == y1: break
            e2 = 2 * e
            if e2 >= dy: e += dy; x0 += sx
            if e2 <= dx: e += dx; y0 += sy

    def tri_down(self, x, y, n, c):   # n rows: widths 2n-1 .. 1
        for r in range(n): self.hline(x + r, y + r, 2 * (n - r) - 1, c)

    def save(self, name):
        p = os.path.join(HERE, name + '.png')
        self.im.save(p)
        self.im.resize((self.w * 2, self.h * 2), Image.NEAREST).save(os.path.join(HERE, name + '-x2.png'))
        print(p)


def tw(s, font=FONT_N): return len(s) * FONT[font][1]


# ------------------------------------------------------------------ the widgets (state: n normal, h hover, a active, d disabled)
def field(cv, x, y, w, s, st='n', font=FONT_N, align='r'):
    """a value: wheel / drag up-down changes it, a click on a list value opens the list"""
    h = 18 if font != FONT_S else 14
    border = {'n': 'FRAME', 'h': 'FRAME_HI', 'a': 'ACCENT', 'd': 'FRAME'}[st]
    fg = {'n': 'TEXT', 'h': 'TEXT', 'a': 'ACCENT', 'd': 'OFF'}[st]
    cv.fill(x, y, w, h, 'INSET'); cv.rect(x, y, w, h, border)
    fh = FONT[font][2]
    tx = x + w - 3 - tw(s, font) if align == 'r' else x + 3 if align == 'l' else x + (w - tw(s, font)) // 2
    cv.text(tx, y + (h - fh) // 2, s, fg, None, font)


def bar(cv, x, y, w, v, vmax, st='n', label=None, center=False, h=14):
    """a slider: drag along it / the wheel; the number after it (label)"""
    border = {'n': 'FRAME', 'h': 'FRAME_HI', 'a': 'ACCENT', 'd': 'FRAME'}[st]
    fillc = {'n': 'ACC_DK', 'h': 'ACC_DK', 'a': 'ACCENT', 'd': 'OFF'}[st]
    edge = {'n': 'ACCENT', 'h': 'ACCENT', 'a': 'TEXT', 'd': 'DIM'}[st]
    cv.fill(x, y, w, h, 'INSET'); cv.rect(x, y, w, h, border)
    iw = w - 2
    if center:
        mid = x + 1 + iw // 2
        p = x + 1 + (iw - 1) * v // vmax
        a, b = min(mid, p), max(mid, p)
        cv.fill(a, y + 1, b - a + 1, h - 2, fillc)
        cv.vline(mid, y + 1, h - 2, 'DIM')
        cv.vline(p, y + 1, h - 2, edge)
    else:
        p = (iw - 1) * v // vmax
        if p > 0: cv.fill(x + 1, y + 1, p, h - 2, fillc)
        cv.vline(x + 1 + p, y + 1, h - 2, edge)
    if label is not None:
        fg = {'n': 'TEXT', 'h': 'TEXT', 'a': 'ACCENT', 'd': 'OFF'}[st]
        cv.text(x + w + 3, y + (h - 12) // 2, label, fg, None, FONT_S)   # the number after the slider


def vfader(cv, x, y, h, v, vmax, st='n', w=12):
    border = {'n': 'FRAME', 'h': 'FRAME_HI', 'a': 'ACCENT', 'd': 'FRAME'}[st]
    fillc = {'n': 'ACC_DK', 'h': 'ACC_DK', 'a': 'ACCENT', 'd': 'OFF'}[st]
    cv.fill(x, y, w, h, 'INSET'); cv.rect(x, y, w, h, border)
    p = (h - 2) * v // vmax
    cv.fill(x + 1, y + h - 1 - p, w - 2, p, fillc)
    cv.hline(x + 1, y + h - 1 - p, w - 2, 'ACCENT' if st != 'a' else 'TEXT')


def button(cv, x, y, w, s, st='n', h=18):
    bgc = {'n': 'FRAME', 'h': 'FRAME_HI', 'a': 'ACCENT', 'd': 'PANEL'}[st]
    fg = {'n': 'TEXT', 'h': 'TEXT', 'a': 'BG', 'd': 'OFF'}[st]
    cv.fill(x, y, w, h, bgc)
    if st == 'd': cv.rect(x, y, w, h, 'FRAME')
    cv.text(x + (w - tw(s)) // 2, y + (h - 16) // 2, s, fg)


def toggle(cv, x, y, s, on, st='n'):
    """a check box: 12 x 12, on = the accent square inside; the label after it"""
    border = {'n': 'FRAME_HI', 'h': 'TEXT', 'a': 'ACCENT', 'd': 'FRAME'}[st]
    cv.fill(x, y + 2, 12, 12, 'INSET'); cv.rect(x, y + 2, 12, 12, border)
    if on: cv.fill(x + 3, y + 5, 6, 6, 'ACCENT' if st != 'd' else 'OFF')
    return cv.text(x + 16, y, s, 'TEXT' if st != 'd' else 'OFF')


def dot(cv, x, y, on, c='OK'):
    cv.fill(x, y, 6, 6, c if on else 'OK_DK')


def meter_h(cv, x, y, n, lit, seg=3, gap=1, h=6):
    """a level meter: n segments, the last two orange / red"""
    for i in range(n):
        c = ('HOT' if i == n - 1 else 'ACCENT' if i >= n - 3 else 'OK') if i < lit else ('OK_DK' if i < n - 3 else 'INSET')
        cv.fill(x + i * (seg + gap), y, seg, h, c)


def meter_v(cv, x, y, n, lit, seg=3, gap=1, w=6):
    for i in range(n):
        c = ('HOT' if i == n - 1 else 'ACCENT' if i >= n - 3 else 'OK') if i < lit else ('OK_DK' if i < n - 3 else 'INSET')
        cv.fill(x, y + (n - 1 - i) * (seg + gap), w, seg, c)


def tabs(cv, x, y, names, cur, hover=None, h=20):
    """the screen switcher: the current tab joins the panel below (PANEL, a 2 px accent line on top)"""
    for i, s in enumerate(names):
        w = tw(s, FONT_B) + 20
        if i == cur:
            cv.fill(x, y, w, h, 'PANEL'); cv.hline(x, y, w, 'ACCENT'); cv.hline(x, y + 1, w, 'ACCENT')
            cv.text(x + 10, y + 3, s, 'TEXT', None, FONT_B)
        else:
            cv.fill(x, y + 2, w, h - 2, 'HOVER' if i == hover else 'BG')
            cv.text(x + 10, y + 3, s, 'TEXT' if i == hover else 'DIM', None, FONT_B)
        x += w + 2
    return x


NOTE = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B']


def note(n):   # Yamaha's numbering (DX7 / TX816): MIDI 60 = C3, 0 = C-2
    return NOTE[n % 12] + str(n // 12 - 2)


def topbar(cv, cur, perf='001 Default', midi=True):
    cv.fill(0, 0, W, 24, 'BG')
    cv.text(8, 4, 'DX7 x8', 'ACCENT', None, FONT_B)
    tabs(cv, 72, 4, ['PERFORMANCE', 'VOICE', 'LIBRARY'], cur)
    x = W - 8 - tw(perf)
    cv.text(x, 4, perf, 'TEXT')
    cv.text(x - 6 - tw('MIDI', FONT_S), 7, 'MIDI', 'DIM', None, FONT_S)
    dot(cv, x - 16 - tw('MIDI', FONT_S), 10, midi)


# ROM1A (the factory names: they are shown by the core from the user's own files; only the names are used here)
ROM1A = ['BRASS   1', 'BRASS   2', 'BRASS   3', 'STRINGS 1', 'STRINGS 2', 'STRINGS 3', 'ORCHESTRA', 'PIANO   1',
         'PIANO   2', 'PIANO   3', 'E.PIANO 1', 'GUITAR  1', 'GUITAR  2', 'SYN-LEAD 1', 'BASS    1', 'BASS    2',
         'E.ORGAN 1', 'PIPES   1', 'HARPSICH 1', 'CLAV    1', 'VIBE    1', 'MARIMBA', 'KOTO', 'FLUTE   1',
         'ORCH-CHIME', 'TUB BELLS', 'STEEL DRUM', 'TIMPANI', 'REFS WHISL', 'VOICE   1', 'TRAIN', 'TAKE OFF']

# the sample performance of the sketches: (voice, bank, ch 0 off / 1..16 / 17 omni, lo, hi, shift, vol, pan, det, send, sounding)
TGS = [
    (14, 'rom1a', 1, 0, 47, 12, 110, 64, 0, 10, 2),
    (10, 'rom1a', 1, 48, 127, 0, 100, 40, 0, 35, 5),
    (3, 'rom1a', 1, 48, 127, 0, 70, 88, 7, 60, 5),
    (0, 'rom1a', 2, 0, 127, 0, 96, 64, -3, 25, 0),
    (21, 'rom1a', 3, 0, 127, 0, 90, 20, 0, 40, 1),
    (23, 'rom1a', 4, 60, 127, 12, 85, 100, 0, 50, 0),
    (18, 'rom1a', 0, 0, 127, 0, 100, 64, 0, 20, 0),
    (25, 'rom1a', 17, 0, 127, 0, 80, 64, 0, 70, 0),
]


def chs(c): return 'off' if c == 0 else 'omni' if c > 16 else str(c)
def sgn(v): return ('+' if v > 0 else '') + str(v)
