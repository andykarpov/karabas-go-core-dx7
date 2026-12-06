#include "gfx.h"
#include "mmio.h"
#include "font/ter16.h"
#include "font/ter16b.h"
#include "font/ter12.h"

#define FB ((volatile uint32_t *)FB_ADDR)

static inline void px(int x, int y, uint8_t c) { FB[y * SCR_W + x] = (uint32_t)c << 24; }

void gfx_fill(int x, int y, int w, int h, uint8_t c)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCR_W) w = SCR_W - x;
    if (y + h > SCR_H) h = SCR_H - y;
    const uint32_t v = (uint32_t)c << 24;
    for (int j = 0; j < h; j++)
    {
        volatile uint32_t *p = &FB[(y + j) * SCR_W + x];
        for (int i = 0; i < w; i++) p[i] = v;
    }
}
void gfx_hline(int x, int y, int w, uint8_t c) { gfx_fill(x, y, w, 1, c); }
void gfx_vline(int x, int y, int h, uint8_t c) { gfx_fill(x, y, 1, h, c); }
void gfx_rect(int x, int y, int w, int h, uint8_t c)
{
    gfx_hline(x, y, w, c); gfx_hline(x, y + h - 1, w, c);
    gfx_vline(x, y, h, c); gfx_vline(x + w - 1, y, h, c);
}
void gfx_line(int x0, int y0, int x1, int y1, uint8_t c)
{
    const int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = -(y1 > y0 ? y1 - y0 : y0 - y1);
    const int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int e = dx + dy;
    for (;;)
    {
        if (x0 >= 0 && x0 < SCR_W && y0 >= 0 && y0 < SCR_H) px(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}
int gfx_font_h(int font) { return font == FONT_S ? FONT_TER12_H : FONT_TER16_H; }
int gfx_text(int x, int y, const char *s, uint8_t fg, int bg, int font)
{
    const int w = font == FONT_S ? FONT_TER12_W : FONT_TER16_W, h = gfx_font_h(font);
    for (; *s; s++, x += w)
    {
        int c = (uint8_t)*s;
        if (c < 32 || c > 126) c = '?';
        const uint8_t *g = font == FONT_S ? font_ter12[c - 32] : font == FONT_B ? font_ter16b[c - 32] : font_ter16[c - 32];
        if (x < 0 || x + w > SCR_W || y < 0 || y + h > SCR_H) continue;
        for (int j = 0; j < h; j++)
            for (int i = 0; i < w; i++)
            {
                if ((g[j] << i) & 0x80) px(x + i, y + j, fg);
                else if (bg >= 0) px(x + i, y + j, (uint8_t)bg);
            }
    }
    return x;
}
