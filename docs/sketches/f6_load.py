# f6_load.py - Ф6-2: MiniDexed's performance banks (SD:/performance/NNN_Name/NNNNNN_Name.ini) in the Load dialog:
# the banks on the left (the flat /performance first, as the core had it), the performances of the bank on the right;
# the top bar: the bank and the performance. Save as: a new file at the end of the bank shown.
# Part of karabas-go-core-dx7 (GPL-3). Run f4_perf.py first (the dialog is drawn over its picture).
from f4_common import *
from PIL import Image


def lst(cv, x, y, w, rows, items, sel=None, hover=None, first=0, total=None):
    """a list of rows of 16 px with its scroll bar (f4_lib.py)"""
    h = rows * 16 + 2
    cv.fill(x, y, w, h, 'INSET'); cv.rect(x, y, w, h, 'FRAME')
    for i in range(rows):
        k = first + i
        if k >= len(items): break
        yy = y + 1 + i * 16
        if k == sel: cv.fill(x + 1, yy, w - 11, 16, 'ACC_DK')
        elif k == hover: cv.fill(x + 1, yy, w - 11, 16, 'HOVER')
        cv.text(x + 4, yy, items[k][:(w - 18) // 8], 'TEXT')
    total = total or len(items)
    cv.fill(x + w - 10, y + 1, 9, h - 2, 'BG')
    th = max(8, (h - 4) * min(rows, total) // total)
    cv.fill(x + w - 9, y + 2 + (h - 4 - th) * first // max(1, total - rows), 7, th, 'FRAME_HI')


base = Image.open(os.path.join(HERE, 'f4-perf-b-strips.png'))
cv = Canvas()
cv.im.paste(base); cv.px = cv.im.load()
# the top bar: the bank, then the performance
cv.fill(W - 220, 0, 220, 24, 'BG')
perf = 'Seed / 002 Concert D'
x = W - 8 - tw(perf)
cv.text(x, 4, perf, 'TEXT')
cv.text(x - 6 - tw('MIDI', FONT_S), 7, 'MIDI', 'DIM', None, FONT_S)
dot(cv, x - 16 - tw('MIDI', FONT_S), 10, True)

x, y, w, h = 60, 72, 520, 330
cv.fill(x + 4, y + 4, w, h, 'INSET')
cv.fill(x, y, w, h, 'PANEL'); cv.rect(x, y, w, h, 'FRAME_HI')
cv.fill(x + 1, y + 1, w - 2, 20, 'FRAME')
cv.text(x + 8, y + 3, 'Load performance', 'TEXT', None, FONT_B)
cv.text(x + w - 18, y + 3, 'x', 'DIM', None, FONT_B)
# the banks
cv.text(x + 8, y + 28, 'banks', 'DIM', None, FONT_S)
BANKS = ['performance', '001 Seed', '002 Greenhouse', '003 Oasis', '128 Laboratory']
lst(cv, x + 8, y + 44, 168, 15, BANKS, sel=1, hover=3)
# the performances of the bank
cv.text(x + 184, y + 28, '/performance/001_Seed   121', 'DIM', None, FONT_S)
PERFS = ['000001 Default', '000002 Concert D', '000003 Upright', '000004 Rock Piano', '000005 Cinematic',
         '000006 Piano + Pad', '000007 Imperial 290', '000008 Modern Grand', '000009 SimpleM.CP-70',
         "000010 Phil's CP-70", '000011 mDx-Ballade', "000012 Legend'83", '000013 Seventy-One', '000014 70s E.Piano',
         '000015 Rhodes']
lst(cv, x + 184, y + 44, w - 192, 15, PERFS, sel=1, hover=5, total=122)
cv.text(x + 8, y + h - 26, 'Enter / double click: load;  Save as: into the bank', 'DIM', None, FONT_S)
button(cv, x + w - 160, y + h - 28, 72, 'Load')
button(cv, x + w - 80, y + h - 28, 72, 'Cancel')
cv.save('f6-load')
