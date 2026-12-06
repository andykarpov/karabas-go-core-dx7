# f4_voice.py - the VOICE screen (the voice editor of the selected TG): the algorithm picture, the 6 operators, the
# selected operator's envelope (its 4 points dragged with the mouse) and keyboard scaling, the LFO, the pitch EG.
# The values: a factory voice read from upstream/tangnano-dx7 (only to fill the sketch; not stored here).
# Part of karabas-go-core-dx7 (GPL-3).
import glob
from f4_common import *

ROM = sorted(glob.glob(os.path.join(HERE, '..', '..', 'upstream', 'tangnano-dx7', 'dx7', 'data', 'sysexNew', '00000_*.syx')))
VN = 10   # E.PIANO 1
p = open(ROM[0], 'rb').read()[6 + VN * 128:6 + VN * 128 + 128]
OPS = []   # OPS[0] = OP1
for o in range(6):
    b = p[(5 - o) * 17:(5 - o) * 17 + 17]
    OPS.append(dict(r=list(b[0:4]), l=list(b[4:8]), bp=b[8], ld=b[9], rd=b[10], lc=b[11] & 3, rc=b[11] >> 2 & 3,
                    rs=b[12] & 7, det=(b[12] >> 3) - 7, ams=b[13] & 3, kvs=b[13] >> 2, ol=b[14], fixed=b[15] & 1,
                    fc=b[15] >> 1, ff=b[16]))
ALG, FB, OKS = p[110] + 1, p[111] & 7, p[111] >> 3 & 1
LFS, LFD, PMD, AMD, LKS, LFW, PMS = p[112], p[113], p[114], p[115], p[116] & 1, p[116] >> 1 & 7, p[116] >> 4
TRN, NAME = p[117], p[118:128].decode('ascii')
PR, PL = list(p[102:106]), list(p[106:110])
SELOP = 6
CURVE = ['-LIN', '-EXP', '+EXP', '+LIN']
WAVE = ['tri', 'saw dn', 'saw up', 'square', 'sine', 's/hold']

cv = Canvas()
topbar(cv, 1, '002 Split Piano')
cv.fill(0, 24, W, H - 24, 'PANEL')


def panel(x, y, w, h, title=None):
    cv.fill(x, y, w, h, 'BG'); cv.rect(x, y, w, h, 'FRAME')
    if title: cv.text(x + 8, y + 3, title, 'ACCENT', None, FONT_B)


def eg_points(r, l, x, y, w, h, sus=0.22):
    """the DX7 envelope as a line: L4 -> L1 (R1) -> L2 (R2) -> L3 (R3), held (key down), -> L4 (R4); a segment's
    length ~ (100 - rate) x the level step (a sketch of the timing, not the exact one)"""
    segs, prev = [], l[3]
    for i in range(4):
        segs.append((100 - r[i]) * (abs(l[i] - prev) + 8)); prev = l[i]
    tot = sum(segs)
    hold = int(w * sus)
    k = (w - hold - 1) / tot
    pts, cx = [(x, y + h - 1 - l[3] * (h - 1) // 99)], x
    for i in range(4):
        cx += segs[i] * k
        pts.append((int(cx) + (hold if i == 3 else 0), y + h - 1 - l[i] * (h - 1) // 99))
        if i == 2:
            pts.append((int(cx) + hold, pts[-1][1]))
    return pts


def eg_draw(r, l, x, y, w, h, big=False, sel=None):
    cv.fill(x, y, w, h, 'INSET')
    if big:
        for g in (25, 50, 75): cv.hline(x, y + h - 1 - g * (h - 1) // 99, w, 'HOVER')
    pts = eg_points(r, l, x + (4 if big else 1), y + (4 if big else 1), w - (8 if big else 2), h - (8 if big else 2))
    for a, b in zip(pts, pts[1:]): cv.line(a[0], a[1], b[0], b[1], 'ACCENT' if big else 'ACC_DK' if not sel else 'ACCENT')
    if big:
        # the key off moment, the 4 points (1..3 and the end = L4)
        ko = pts[4][0]
        for yy in range(y + 2, y + h - 2, 4): cv.put(ko, yy, 'DIM')
        cv.text(ko - 3 - tw('key off', FONT_S), y + 2, 'key off', 'DIM', None, FONT_S)
        for i, (px_, py_) in enumerate((pts[1], pts[2], pts[3], pts[5])):
            c = 'TEXT' if i == 1 else 'ACCENT'
            cv.fill(px_ - 2, py_ - 2, 5, 5, c)
            cv.text(px_ + 4, py_ - 13 if py_ > y + 16 else py_ + 3, str(i + 1), 'DIM', None, FONT_S)


def freq(o):
    if o['fixed']: return '%dHz' % int(10 ** (o['fc'] & 3) * 10 ** (o['ff'] / 100))
    c = 0.5 if o['fc'] == 0 else o['fc']
    return '%.2f' % (c * (1 + o['ff'] / 100))


# --- the voice line
cv.text(204, 30, 'TG2', 'ACCENT', None, FONT_B)
field(cv, 236, 28, 88, NAME, 'n', FONT_N, 'l')
cv.text(330, 32, 'rom1a 11', 'DIM', None, FONT_S)
button(cv, 434, 28, 48, 'Init'); button(cv, 486, 28, 54, 'Store'); button(cv, 544, 28, 92, 'Send USB')

# --- the operators
HD = [(204, 'OP'), (226, 'MODE'), (274, 'FREQ'), (328, 'DET'), (362, 'LEVEL'), (440, 'VEL'), (466, 'AMS'), (492, 'RS'),
      (518, 'ENVELOPE'), (596, 'SCALE')]
for x, s in HD: cv.text(x, 52, s, 'DIM', None, FONT_S)
for i in range(6):
    o = OPS[i]
    y = 66 + i * 24
    sel = i + 1 == SELOP
    if sel: cv.fill(200, y - 2, 436, 24, 'SEL')
    cv.text(206, y + 1, str(i + 1), 'ACCENT' if sel else 'TEXT', None, FONT_B)
    field(cv, 226, y, 44, 'fixed' if o['fixed'] else 'ratio', 'n', FONT_S, 'c')
    field(cv, 274, y, 50, freq(o), 'n', FONT_N)
    field(cv, 328, y, 30, sgn(o['det']), 'n', FONT_S)
    bar(cv, 362, y + 2, 56, o['ol'], 99, 'n', str(o['ol']))
    field(cv, 440, y, 22, str(o['kvs']), 'n', FONT_S)
    field(cv, 466, y, 22, str(o['ams']), 'n', FONT_S)
    field(cv, 492, y, 22, str(o['rs']), 'n', FONT_S)
    eg_draw(o['r'], o['l'], 518, y, 74, 20, sel=sel)
    # the scaling: a line, the break point a tick
    cv.fill(596, y, 40, 20, 'INSET')
    bx = 596 + 2 + o['bp'] * 36 // 99
    cv.line(598, y + 10 + o['ld'] * 9 // 99, bx, y + 10, 'BLUE'); cv.line(bx, y + 10, 633, y + 10 + o['rd'] * 9 // 99, 'BLUE')
    cv.vline(bx, y + 2, 16, 'DIM')

# --- the selected operator's envelope
o = OPS[SELOP - 1]
panel(200, 214, 436, 158, 'OP%d ENVELOPE' % SELOP)
cv.text(340, 218, 'drag the points; the wheel over a number', 'DIM', None, FONT_S)
eg_draw(o['r'], o['l'], 208, 236, 420, 100, big=True)
cv.text(208, 344, 'rate', 'DIM', None, FONT_S)
cv.text(420, 344, 'level', 'DIM', None, FONT_S)
for k in range(4):
    field(cv, 240 + k * 40, 342, 34, str(o['r'][k]), 'a' if k == 1 else 'n', FONT_S)
    field(cv, 456 + k * 40, 342, 34, str(o['l'][k]), 'n', FONT_S)

# --- its keyboard scaling
panel(200, 376, 436, 100, 'OP%d KEY SCALING' % SELOP)
gx, gy, gw, gh = 208, 398, 220, 70
cv.fill(gx, gy, gw, gh, 'INSET')
for c in range(0, 100, 12): cv.vline(gx + 2 + c * (gw - 4) // 99, gy + gh - 4, 3, 'FRAME_HI')
bx = gx + 2 + o['bp'] * (gw - 4) // 99
cv.hline(gx, gy + gh // 2, gw, 'HOVER')
cv.line(gx + 2, gy + gh // 2 + o['ld'] * (gh // 2 - 4) // 99, bx, gy + gh // 2, 'BLUE')
cv.line(bx, gy + gh // 2, gx + gw - 3, gy + gh // 2 + o['rd'] * (gh // 2 - 4) // 99, 'BLUE')
cv.vline(bx, gy + 2, gh - 4, 'DIM'); cv.fill(bx - 2, gy + gh // 2 - 2, 5, 5, 'TEXT')
for i, (lab, s) in enumerate((('break', note(o['bp'] + 21)), ('L depth', str(o['ld'])), ('R depth', str(o['rd'])))):
    cv.text(440, 400 + i * 22, lab, 'DIM', None, FONT_S); field(cv, 486, 398 + i * 22, 40, s, 'n', FONT_S)
for i, (lab, s) in enumerate((('L curve', CURVE[o['lc']]), ('R curve', CURVE[o['rc']]))):
    cv.text(536, 400 + i * 22, lab, 'DIM', None, FONT_S); field(cv, 584, 398 + i * 22, 44, s, 'n', FONT_S, 'c')

# --- the algorithm (5 here: 2 -> 1, 4 -> 3, 6 -> 5, 6 feeds back; drawn from a table of the 32 in the code)
panel(4, 28, 192, 206, 'ALGORITHM')
field(cv, 154, 30, 34, str(ALG), 'n', FONT_N)
BW, BH = 24, 18
pos = {1: (30, 130), 2: (30, 82), 3: (86, 130), 4: (86, 82), 5: (142, 130), 6: (142, 82)}
cv.fill(12, 52, 176, 124, 'INSET')
for m, c in ((2, 1), (4, 3), (6, 5)):
    x, y = pos[m]
    cv.vline(x + BW // 2, y + BH, pos[c][1] - y - BH, 'TEXT')
cv.hline(42, 162, 113, 'TEXT')
for c in (1, 3, 5): cv.vline(pos[c][0] + BW // 2, pos[c][1] + BH, 162 - pos[c][1] - BH, 'TEXT')
cv.vline(98, 162, 8, 'TEXT')
x, y = pos[6]   # the feedback loop
cv.vline(x + BW // 2, y + BH, 6, 'TEXT')
cv.hline(x + BW // 2, y + BH + 5, BW // 2 + 6, 'TEXT'); cv.vline(x + BW + 6, y - 8, BH + 14, 'TEXT')
cv.hline(x + BW // 2, y - 8, BW // 2 + 7, 'TEXT'); cv.vline(x + BW // 2, y - 8, 8, 'TEXT')
for n, (x, y) in pos.items():
    car = n in (1, 3, 5)
    cv.fill(x, y, BW, BH, 'ACC_DK' if car else 'FRAME')
    cv.rect(x, y, BW, BH, 'ACCENT' if n == SELOP else 'FRAME_HI')
    cv.text(x + 8, y + 1, str(n), 'TEXT', None, FONT_B)
cv.text(12, 182, 'feedback', 'DIM', None, FONT_S); field(cv, 66, 180, 28, str(FB), 'n', FONT_S)
toggle(cv, 108, 179, 'key sync', OKS == 1)
cv.text(12, 206, 'transpose', 'DIM', None, FONT_S); field(cv, 72, 204, 40, note(TRN + 36), 'n', FONT_S)

# --- the LFO and the pitch EG
panel(4, 238, 192, 238, 'LFO')
field(cv, 128, 240, 60, WAVE[LFW], 'n', FONT_S, 'c')
for i, (lab, v) in enumerate((('speed', LFS), ('delay', LFD), ('pitch', PMD), ('amp', AMD))):
    y = 262 + i * 18
    cv.text(12, y + 1, lab, 'DIM', None, FONT_S); bar(cv, 52, y, 110, v, 99, 'n', str(v))
toggle(cv, 12, 334, 'key sync', LKS == 1)
cv.text(100, 336, 'pitch sens', 'DIM', None, FONT_S); field(cv, 164, 334, 24, str(PMS), 'n', FONT_S)
cv.hline(5, 356, 190, 'FRAME')
cv.text(12, 360, 'PITCH EG', 'ACCENT', None, FONT_B)
cv.fill(12, 380, 176, 50, 'INSET'); cv.hline(12, 405, 176, 'HOVER')
pts = eg_points(PR, PL, 14, 382, 172, 46)
for a, b in zip(pts, pts[1:]): cv.line(a[0], a[1], b[0], b[1], 'BLUE')
for i, (lab, vals) in enumerate((('rate', PR), ('level', PL))):
    y = 436 + i * 18
    cv.text(12, y + 1, lab, 'DIM', None, FONT_S)
    for k in range(4): field(cv, 48 + k * 36, y, 32, str(vals[k]), 'n', FONT_S)

cv.save('f4-voice')
