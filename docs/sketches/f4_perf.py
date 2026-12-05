# f4_perf.py - the Performance screen: B strips (a mixer: a TG a column; the user's choice 2026-12-05 of A rows /
# B strips). The same bottom: the selected TG's pitch bend / controllers, the reverb, the performance's load / save.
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
    cv.text(12, y0 + 26, 'controller  range', 'DIM', None, FONT_S)
    for k, lab in enumerate(('pitch', 'amp', 'bias')):
        cv.text(170 + k * 32 - tw(lab, FONT_S) // 2, y0 + 26, lab, 'DIM', None, FONT_S)
    for i, (nm, r, t) in enumerate((('wheel', 99, 1), ('foot', 99, 0), ('breath', 99, 2), ('aftertouch', 60, 3))):
        y = y0 + 42 + i * 20
        cv.text(12, y + 1, nm, 'TEXT', None, FONT_S)
        bar(cv, 76, y, 56, r, 99, 'h' if i == 3 else 'n', str(r))
        for k in range(3):
            cv.fill(164 + k * 32, y + 1, 12, 12, 'INSET'); cv.rect(164 + k * 32, y + 1, 12, 12, 'FRAME_HI')
            if t >> k & 1: cv.fill(167 + k * 32, y + 4, 6, 6, 'ACCENT')
    # what the core does not do yet: shown grey (kept in the performance file as read)
    cv.vline(262, y0 + 24, H - y0 - 32, 'FRAME')
    cv.text(270, y0 + 26, 'not yet', 'OFF', None, FONT_S)
    for i, (nm, s) in enumerate((('cutoff', '99'), ('reson', '0'), ('porta', '0'))):
        y = y0 + 42 + i * 20
        cv.text(270, y + 1, nm, 'OFF', None, FONT_S)
        field(cv, 316, y - 1, 34, s, 'd', FONT_S)
    toggle(cv, 270, y0 + 42 + 3 * 20 - 2, 'mono', False, 'd')
    toggle(cv, 330, y0 + 42 + 3 * 20 - 2, 'gl', False, 'd')
    # the reverb and the performance
    x0 = 402
    cv.fill(x0, y0, 234, H - y0 - 4, 'BG'); cv.rect(x0, y0, 234, H - y0 - 4, 'FRAME')
    cv.text(x0 + 8, y0 + 4, 'REVERB', 'ACCENT', None, FONT_B)
    toggle(cv, x0 + 70, y0 + 4, 'On', True)
    toggle(cv, x0 + 140, y0 + 4, 'Comp', True, 'd')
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
