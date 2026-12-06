# f4_style.py - the Ф4 style sheet: the palette, the fonts, the screen frame (the top bar, tabs, panels), the mouse
# cursors, the widgets in their states (normal / hover / active / disabled). Part of karabas-go-core-dx7 (GPL-3).
from f4_common import *

cv = Canvas()
topbar(cv, 0)
cv.fill(0, 24, W, H - 24, 'PANEL')


def head(x, y, s):
    cv.text(x, y, s, 'ACCENT', None, FONT_B)


# --- the palette
head(8, 30, 'Palette')
for i, (n, rgb) in enumerate(PAL):
    x, y = 8 + (i % 4) * 78, 50 + (i // 4) * 26
    cv.fill(x, y, 16, 16, i); cv.rect(x, y, 16, 16, 'FRAME')
    cv.text(x + 20, y, n, 'TEXT', None, FONT_S)
    cv.text(x + 20, y + 10, '%06X' % rgb, 'DIM', None, FONT_S)

# --- the fonts
head(330, 30, 'Fonts (Terminus)')
cv.text(330, 50, 'BRASS 1  8x16 values', 'TEXT')
cv.text(330, 68, 'TG1  8x16 bold heads', 'TEXT', None, FONT_B)
cv.text(330, 88, 'rom1a 01  6x12 labels, small', 'TEXT', None, FONT_S)
cv.text(330, 102, 'ASCII only: no Cyrillic, no arrows', 'DIM', None, FONT_S)

# --- the cursors (2 bits: transparent / black / white / inverse), drawn x1 and x3
head(330, 122, 'Cursors: x1 and x3')
CUR = {
    'arrow': ["B", "BB", "BWB", "BWWB", "BWWWB", "BWWWWB", "BWWWWWB", "BWWWWWWB", "BWWWWWWWB", "BWWWWWWWWB",
              "BWWWWWBBBB", "BWWBWWB", "BWB BWWB", "BB  BWWB", "B    BWWB", "     BWWB", "      BB"],
    'drag': ["    B", "   BWB", "  BWWWB", " BWWWWWB", "BBBBWBBBB", "   BWB", "   BWB", "   BWB", "   BWB", "   BWB",
             "BBBBWBBBB", " BWWWWWB", "  BWWWB", "   BWB", "    B"],
    'busy': ["BBBBBBBBB", "BWWWWWWWB", " BWWWWWB", " BWWWWWB", "  BWWWB", "   BWB", "   BWB", "  BWBWB", " BWWBWWB",
             " BWBBBWB", "BWBBBBBWB", "BBBBBBBBB"],
    'text': ["BBB BBB", "   B", "   B", "   B", "   B", "   B", "   B", "   B", "   B", "   B", "   B", "   B",
             "BBB BBB"],
}
x = 330
for name, rows in CUR.items():
    for z, ox in ((1, 0), (3, 16)):
        for j, r in enumerate(rows):
            for i, ch in enumerate(r):
                if ch != ' ':
                    cv.fill(x + ox + i * z, 142 + j * z, z, z, 'INSET' if ch == 'B' else 'TEXT')
    cv.text(x, 200, name, 'DIM', None, FONT_S)
    x += 76
cv.text(330, 214, 'drag: over a value / slider (up-down', 'DIM', None, FONT_S)
cv.text(330, 226, 'or the wheel); busy: SD; text: names', 'DIM', None, FONT_S)

# --- the widgets in their states
head(8, 160, 'Widgets')
ST = [('n', 'normal'), ('h', 'hover'), ('a', 'active'), ('d', 'disabled')]
for k, (st, s) in enumerate(ST):
    cv.text(104 + k * 56, 182, s, 'DIM', None, FONT_S)
rows = [
    ('value', lambda x, y, st: field(cv, x, y, 48, 'omni', st)),
    ('value S', lambda x, y, st: field(cv, x, y, 48, '+12', st, FONT_S)),
    ('slider', lambda x, y, st: bar(cv, x, y, 32, 100, 127, st, '100')),
    ('pan', lambda x, y, st: bar(cv, x, y, 32, 40, 127, st, 'L24', center=True)),
    ('button', lambda x, y, st: button(cv, x, y, 50, 'Save', st)),
    ('check', lambda x, y, st: toggle(cv, x, y, 'On', True, st)),
]
for j, (name, f) in enumerate(rows):
    y = 198 + j * 24
    cv.text(8, y + 2, name, 'TEXT', None, FONT_S)
    for k, (st, _) in enumerate(ST):
        f(104 + k * 56, y, st)

# tabs
y = 350
head(8, y, 'Tabs')
cv.fill(8, y + 20, 300, 24, 'BG')
tabs(cv, 12, y + 24, ['PERFORMANCE', 'VOICE', 'LIBRARY'], 0, hover=2)
cv.text(8, y + 48, 'current / normal / hover', 'DIM', None, FONT_S)

# indicators
head(8, 418, 'Notes, level')
dot(cv, 8, 442, True); cv.text(18, 438, 'note on', 'DIM', None, FONT_S)
dot(cv, 72, 442, False); cv.text(82, 438, 'off', 'DIM', None, FONT_S)
meter_h(cv, 120, 442, 16, 11)
cv.text(186, 438, '', 'DIM', None, FONT_S)
cv.text(8, 456, 'voices 5/16, level: 16 segments', 'DIM', None, FONT_S)

# --- a list with its scroll bar (the library, the bank's voices)
head(330, 246, 'List')
lx, ly, lw, rh = 330, 266, 200, 16
cv.fill(lx, ly, lw, rh * 8 + 2, 'INSET'); cv.rect(lx, ly, lw, rh * 8 + 2, 'FRAME')
for i in range(8):
    y = ly + 1 + i * rh
    st = 'sel' if i == 2 else 'hover' if i == 5 else ''
    if st == 'sel': cv.fill(lx + 1, y, lw - 11, rh, 'ACC_DK')
    if st == 'hover': cv.fill(lx + 1, y, lw - 11, rh, 'HOVER')
    cv.text(lx + 4, y, '%02d' % (i + 1), 'DIM' if st != 'sel' else 'TEXT')
    cv.text(lx + 28, y, ROM1A[i], 'TEXT')
# the scroll bar: 8 px, the thumb = the shown part
cv.fill(lx + lw - 10, ly + 1, 9, rh * 8, 'BG')
cv.fill(lx + lw - 9, ly + 2, 7, rh * 8 * 8 // 32, 'FRAME_HI')
cv.text(lx, ly + rh * 8 + 6, 'selected / hover; the bar: 8 of 32', 'DIM', None, FONT_S)

# a file row of the dialog
head(330, 424, 'File rows')
cv.fill(330, 444, 300, 32, 'INSET')
cv.text(334, 444, '[performance]', 'BLUE')
cv.text(334, 460, '000002_Split Piano.ini', 'TEXT'); cv.text(600, 462, '4K', 'DIM', None, FONT_S)

cv.save('f4-style')
