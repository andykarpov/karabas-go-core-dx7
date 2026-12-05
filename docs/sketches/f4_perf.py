# f4_perf.py - the Performance screen, two layouts for the choice: A rows (a TG a row), B strips (a mixer: a TG a
# column). The same bottom: the selected TG's pitch bend / controllers, the reverb, the performance's load / save.
# Part of karabas-go-core-dx7 (GPL-3).
from f4_common import *

SEL = 1   # TG2 selected


def rng(cv, x, y, w, lo, hi, on):
    """the note range over the 128 notes: a 4 px line, the keys of the TG lit"""
    cv.fill(x, y, w, 4, 'INSET')
    a, b = x + lo * (w - 1) // 127, x + hi * (w - 1) // 127
    cv.fill(a, y, b - a + 1, 4, 'BLUE' if on else 'OFF')
    for c in range(0, 128, 12): cv.put(x + c * (w - 1) // 127, y + 4, 'FRAME_HI')   # the Cs


def bottom(cv, y0):
    v, bank, ch, lo, hi, sh, vol, pan, det, send, n = TGS[SEL]
    # the selected TG's controllers
    cv.fill(4, y0, 392, H - y0 - 4, 'BG'); cv.rect(4, y0, 392, H - y0 - 4, 'FRAME')
    cv.text(12, y0 + 4, 'TG%d' % (SEL + 1), 'ACCENT', None, FONT_B)
    cv.text(48, y0 + 4, ROM1A[v], 'TEXT')
    cv.text(140, y0 + 6, 'pitch bend', 'DIM', None, FONT_S)
    field(cv, 206, y0 + 3, 28, '2', 'n', FONT_S); cv.text(238, y0 + 6, 'range', 'DIM', None, FONT_S)
    field(cv, 274, y0 + 3, 28, '0', 'n', FONT_S); cv.text(306, y0 + 6, 'step', 'DIM', None, FONT_S)
    cv.text(12, y0 + 26, 'controller   range', 'DIM', None, FONT_S)
    cv.text(196, y0 + 26, 'pitch  amp  EG bias', 'DIM', None, FONT_S)
    for i, (nm, r, t) in enumerate((('wheel', 99, 1), ('foot', 99, 0), ('breath', 99, 2), ('aftertouch', 60, 3))):
        y = y0 + 42 + i * 20
        cv.text(12, y + 1, nm, 'TEXT', None, FONT_S)
        bar(cv, 92, y, 80, r, 99, 'h' if i == 3 else 'n', str(r))
        for k in range(3):
            cv.fill(206 + k * 42, y + 1, 12, 12, 'INSET'); cv.rect(206 + k * 42, y + 1, 12, 12, 'FRAME_HI')
            if t >> k & 1: cv.fill(209 + k * 42, y + 4, 6, 6, 'ACCENT')
    # the reverb and the performance
    x0 = 402
    cv.fill(x0, y0, 234, H - y0 - 4, 'BG'); cv.rect(x0, y0, 234, H - y0 - 4, 'FRAME')
    cv.text(x0 + 8, y0 + 4, 'REVERB', 'ACCENT', None, FONT_B)
    toggle(cv, x0 + 70, y0 + 4, 'On', True)
    for i, (nm, val) in enumerate((('size', 70), ('high damp', 50), ('level', 99))):
        y = y0 + 26 + i * 18
        cv.text(x0 + 8, y + 1, nm, 'DIM', None, FONT_S)
        bar(cv, x0 + 74, y, 120, val, 99, 'n', str(val))
    y = H - 4 - 26
    cv.text(x0 + 8, y - 25, 'name', 'DIM', None, FONT_S)
    field(cv, x0 + 40, y - 28, 186, 'Split Piano', 'n', FONT_N, 'l')
    button(cv, x0 + 8, y, 64, 'Load')
    button(cv, x0 + 78, y, 64, 'Save')
    button(cv, x0 + 148, y, 78, 'Save as')


# ------------------------------------------------------------------ A: rows
cv = Canvas()
topbar(cv, 0, '002 Split Piano')
cv.fill(0, 24, W, H - 24, 'PANEL')
HD = [(6, 'TG'), (34, 'VOICE'), (172, 'CH'), (218, 'KEYS'), (316, 'SHIFT'), (358, 'VOLUME'), (438, 'PAN'), (504, 'DET'),
      (542, 'REVERB'), (606, 'PLAY')]
for x, s in HD: cv.text(x, 28, s, 'DIM', None, FONT_S)
RH, Y0 = 36, 42
for t, (v, bank, ch, lo, hi, sh, vol, pan, det, send, n) in enumerate(TGS):
    y = Y0 + t * RH
    on = ch != 0
    st = 'n' if on else 'd'
    if t == SEL: cv.fill(0, y, W, RH - 1, 'SEL')
    cv.hline(0, y + RH - 1, W, 'BG')
    cv.text(10, y + 3, str(t + 1), 'ACCENT' if t == SEL else 'TEXT' if on else 'OFF', None, FONT_B)
    dot(cv, 10, y + 24, n > 0)
    # the voice: a click opens the bank's list; the wheel steps the voice
    cv.text(34, y + 3, ROM1A[v], 'TEXT' if on else 'OFF')
    cv.tri_down(156, y + 9, 4, 'DIM')
    cv.text(34, y + 21, '%s  %02d' % (bank, v + 1), 'DIM' if on else 'OFF', None, FONT_S)
    field(cv, 172, y + 3, 40, chs(ch), 'a' if t == SEL and False else st)
    field(cv, 218, y + 3, 44, note(lo), st, FONT_S)
    field(cv, 266, y + 3, 44, note(hi), st, FONT_S)
    rng(cv, 218, y + 21, 92, lo, hi, on)
    field(cv, 316, y + 3, 36, sgn(sh), st, FONT_S)
    bar(cv, 358, y + 3, 54, vol, 127, 'a' if t == SEL else st, str(vol))
    p = pan - 64
    bar(cv, 438, y + 3, 40, pan, 127, st, 'C' if p == 0 else ('L' if p < 0 else 'R') + str(abs(p)), center=True)
    field(cv, 504, y + 3, 32, sgn(det), st, FONT_S)
    bar(cv, 542, y + 3, 40, send, 99, st, str(send))
    meter_h(cv, 606, y + 6, 8, [0, 3, 6, 0, 2, 0, 0, 0][t], seg=3, gap=1, h=8)
    cv.text(606, y + 20, '%d/16' % n, 'DIM' if on else 'OFF', None, FONT_S)
bottom(cv, Y0 + 8 * RH + 4)
cv.save('f4-perf-a-rows')

# ------------------------------------------------------------------ B: strips
cv = Canvas()
topbar(cv, 0, '002 Split Piano')
cv.fill(0, 24, W, H - 24, 'PANEL')
SW = 80
for t, (v, bank, ch, lo, hi, sh, vol, pan, det, send, n) in enumerate(TGS):
    x = t * SW
    on = ch != 0
    st = 'n' if on else 'd'
    cv.fill(x + 1, 26, SW - 2, 306, 'SEL' if t == SEL else 'BG')
    if t == SEL: cv.hline(x + 1, 26, SW - 2, 'ACCENT')
    cv.text(x + 6, 29, 'TG%d' % (t + 1), 'ACCENT' if t == SEL else 'TEXT' if on else 'OFF', None, FONT_B)
    dot(cv, x + SW - 14, 34, n > 0)
    cv.text(x + 6, 48, ROM1A[v][:10].replace('   ', ' ').replace('  ', ' '), 'TEXT' if on else 'OFF', None, FONT_S)
    cv.text(x + 6, 60, '%s %02d' % (bank, v + 1), 'DIM' if on else 'OFF', None, FONT_S)
    y = 78
    for lab, s in (('ch', chs(ch)), ('lo', note(lo)), ('hi', note(hi)), ('shift', sgn(sh)), ('det', sgn(det))):
        cv.text(x + 6, y + 1, lab, 'DIM', None, FONT_S)
        field(cv, x + 40, y, 34, s, st, FONT_S)
        y += 16
    rng(cv, x + 6, y + 2, 68, lo, hi, on)
    y += 12
    cv.text(x + 6, y, 'pan', 'DIM', None, FONT_S)
    p = pan - 64
    bar(cv, x + 6, y + 13, 46, pan, 127, st, 'C' if p == 0 else ('L' if p < 0 else 'R') + str(abs(p)), center=True, h=10)
    y += 28
    cv.text(x + 6, y, 'reverb', 'DIM', None, FONT_S)
    bar(cv, x + 6, y + 13, 46, send, 99, st, str(send), h=10)
    y += 30
    vfader(cv, x + 20, y, 96, vol, 127, 'a' if t == SEL else st, w=14)
    meter_v(cv, x + 40, y, 16, [0, 7, 12, 0, 4, 0, 0, 0][t], seg=5, gap=1, w=6)
    cv.text(x + 50, y + 84, str(vol), 'TEXT' if on else 'OFF', None, FONT_S)
    cv.text(x + 50, y, '%d' % n, 'DIM' if on else 'OFF', None, FONT_S)
bottom(cv, 336)
cv.save('f4-perf-b-strips')
