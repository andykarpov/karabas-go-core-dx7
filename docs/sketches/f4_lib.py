# f4_lib.py - the LIBRARY screen (the voice banks on the SD: SD:/sysex/voice/NNNNNN_name.syx, MiniDexed's layout) and
# the file dialog (a performance's Load over the Performance screen: a window with a shadow).
# Part of karabas-go-core-dx7 (GPL-3). Run f4_perf.py first (the dialog is drawn over its picture).
from f4_common import *

BANKS = ['000001_rom1a', '000002_rom1b', '000003_rom2a', '000004_rom2b', '000005_rom3a', '000006_rom3b',
         '000007_rom4a', '000008_rom4b', '000009_my pads', '000010_dexed init', '000011_live set']
SB = 0


def lst(cv, x, y, w, rows, items, sel=None, hover=None, first=0, total=None, num=False):
    """a list of rows of 16 px with its scroll bar"""
    h = rows * 16 + 2
    cv.fill(x, y, w, h, 'INSET'); cv.rect(x, y, w, h, 'FRAME')
    for i in range(rows):
        k = first + i
        if k >= len(items): break
        yy = y + 1 + i * 16
        if k == sel: cv.fill(x + 1, yy, w - 11, 16, 'ACC_DK')
        elif k == hover: cv.fill(x + 1, yy, w - 11, 16, 'HOVER')
        tx = x + 4
        if num: tx = cv.text(tx, yy, '%02d ' % (k + 1), 'TEXT' if k == sel else 'DIM')
        cv.text(tx, yy, items[k][:(w - 14 - (tx - x)) // 8], 'TEXT')
    total = total or len(items)
    cv.fill(x + w - 10, y + 1, 9, h - 2, 'BG')
    th = max(8, (h - 4) * min(rows, total) // total)
    cv.fill(x + w - 9, y + 2 + (h - 4 - th) * first // max(1, total - rows), 7, th, 'FRAME_HI')


# ------------------------------------------------------------------ LIBRARY
cv = Canvas()
topbar(cv, 2, '002 Split Piano')
cv.fill(0, 24, W, H - 24, 'PANEL')
cv.text(8, 30, 'BANKS', 'ACCENT', None, FONT_B)
cv.text(56, 32, '/sysex/voice', 'DIM', None, FONT_S)
lst(cv, 4, 50, 160, 22, [b[7:] for b in BANKS], sel=SB, hover=8)
cv.text(8, 410, '11 banks', 'DIM', None, FONT_S)

cv.text(172, 30, 'rom1a', 'ACCENT', None, FONT_B)
cv.text(220, 32, '32 voices   double click: to TG2', 'DIM', None, FONT_S)
for c in range(2):
    x = 172 + c * 160
    cv.fill(x, 50, 156, 16 * 16 + 2, 'INSET'); cv.rect(x, 50, 156, 16 * 16 + 2, 'FRAME')
    for i in range(16):
        k = c * 16 + i
        y = 51 + i * 16
        if k == 10: cv.fill(x + 1, y, 154, 16, 'ACC_DK')
        if k == 21: cv.fill(x + 1, y, 154, 16, 'HOVER')
        cv.text(cv.text(x + 4, y, '%02d ' % (k + 1), 'TEXT' if k == 10 else 'DIM'), y, ROM1A[k], 'TEXT')
# the copy buffer, the bank's file
cv.fill(172, 316, 316, 40, 'BG'); cv.rect(172, 316, 316, 40, 'FRAME')
cv.text(180, 320, 'copied', 'DIM', None, FONT_S); cv.text(228, 318, 'E.PIANO 1', 'TEXT'); cv.text(312, 320, '(rom1a 11)', 'DIM', None, FONT_S)
cv.text(180, 338, 'file', 'DIM', None, FONT_S); cv.text(228, 338, '000001_rom1a.syx  4104 bytes', 'DIM', None, FONT_S)
cv.text(172, 366, 'drag a voice onto a slot: move; with Ctrl: copy', 'DIM', None, FONT_S)

# the actions
x = 496
cv.text(x, 30, 'VOICE', 'ACCENT', None, FONT_B)
cv.text(x, 52, 'to', 'DIM', None, FONT_S); field(cv, x + 20, 50, 40, 'TG2', 'n', FONT_S, 'c')
button(cv, x, 72, 140, 'Load to TG')
button(cv, x, 94, 68, 'Copy'); button(cv, x + 72, 94, 68, 'Paste', 'h')
button(cv, x, 116, 140, 'Send USB')
cv.text(x, 146, 'BANK', 'ACCENT', None, FONT_B)
button(cv, x, 168, 140, 'Bank to TG')
button(cv, x, 190, 140, 'Save')
button(cv, x, 212, 140, 'Save as')
button(cv, x, 234, 140, 'New (32 INIT)')
button(cv, x, 256, 140, 'Send USB')
button(cv, x, 288, 140, 'Delete', 'd')
cv.text(x, 312, 'delete: asks first', 'DIM', None, FONT_S)
cv.save('f4-library')

# ------------------------------------------------------------------ the dialog: Load performance
from PIL import Image
base = Image.open(os.path.join(HERE, 'f4-perf-b-strips.png'))
cv = Canvas()
cv.im.paste(base); cv.px = cv.im.load()
# under a window the screen is not dimmed (no alpha): only the window and its shadow (4 px, INSET)
x, y, w, h = 140, 92, 360, 300
cv.fill(x + 4, y + 4, w, h, 'INSET')
cv.fill(x, y, w, h, 'PANEL'); cv.rect(x, y, w, h, 'FRAME_HI')
cv.fill(x + 1, y + 1, w - 2, 20, 'FRAME')
cv.text(x + 8, y + 3, 'Load performance', 'TEXT', None, FONT_B)
cv.text(x + w - 18, y + 3, 'x', 'DIM', None, FONT_B)
cv.text(x + 8, y + 28, '/performance', 'DIM', None, FONT_S)
PERFS = ['000001 Default', '000002 Split Piano', '000003 DX7x8', '000004 Strings Pad', '000005 Bass + EP',
         '000006 Bells', '000007 TX816 Brass', '000008 Layers', '000009 Organ', '000010 Choir', '000011 Lead',
         '000012 Kotos', '000013 Live 1', '000014 Live 2']
lst(cv, x + 8, y + 44, w - 16, 13, PERFS, sel=1, hover=4, total=len(PERFS))
cv.text(x + 8, y + h - 26, 'Enter / double click: load', 'DIM', None, FONT_S)
button(cv, x + w - 160, y + h - 28, 72, 'Load')
button(cv, x + w - 80, y + h - 28, 72, 'Cancel')
cv.save('f4-dialog')
