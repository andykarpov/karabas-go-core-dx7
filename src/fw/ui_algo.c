/* ui_algo.c - the picture of a DX7 algorithm (the VOICE screen): Dexed's layout (dx7_algo_tab.h, made by
   tools/mkalgo.py from its AlgoDisplay.cpp, GPL-3) in our cells, in the box 12, 52, 176 x 124.
   Part of karabas-go-core-dx7 (GPL-3). */
#include "ui.h"
#include "ui_algo.h"
#include "dx7_algo_tab.h"

/* ------------------------------------------------------------------ the algorithm (Dexed's picture, our cells) */
#define CW 29
#define CH 30
#define BW 22
#define BH 16
/* its origin: the cells used centred in the box (5 px above for a loop, 5 below for the carriers' bus) */
static void algo_o(int alg, int *ox, int *oy)
{
	int x0 = 9, x1 = 0, y0 = 9, y1 = 0;
	for (int o = 0; o < 6; o++) {
		const int x = dx7_algo_tab[alg][o][0], y = dx7_algo_tab[alg][o][1];
		if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
	}
	*ox = 12 + (176 - ((x1 - x0) * CW + BW)) / 2 - x0 * CW;
	*oy = 52 + 5 + (124 - ((y1 - y0) * CH + BH + 10)) / 2 - y0 * CH;
}

void algo_draw(int alg, int sel, int sw)
{
	gfx_fill(12, 52, 176, 124, C_INSET);
	int ox, oy;
	algo_o(alg, &ox, &oy);
	for (int pass = 0; pass < 2; pass++)
		for (int o = 0; o < 6; o++) {
			const uint8_t *a = dx7_algo_tab[alg][o];
			const int px = ox + a[0] * CW, py = oy + a[1] * CH, cx = px + BW / 2, bot = py + BH, bus = py + BH + 5, nxt = py + CH;
			const int on = (sw >> (5 - o)) & 1;
			if (pass == 0) {   /* the lines first */
				const uint8_t c = on ? C_TEXT : C_OFF;
				switch (a[2]) {
				case 0: gfx_vline(cx, bot, nxt - bot, c); break;
				case 1: gfx_vline(cx, bot, bus - bot + 1, c); gfx_hline(cx, bus, CW + 1, c); break;
				case 2: gfx_vline(cx, bot, bus - bot + 1, c); break;
				case 3: gfx_vline(cx, bot, nxt - bot, c); gfx_hline(cx, bus, CW + 1, c); gfx_vline(cx + CW, bus, nxt - bus, c); break;
				case 4: gfx_vline(cx, bot, nxt - bot, c); gfx_hline(cx - CW, bus, 2 * CW + 1, c);
				        gfx_vline(cx + CW, bus, nxt - bus, c); gfx_vline(cx - CW, bus, nxt - bus, c); break;
				case 6: gfx_vline(cx, bot, bus - bot + 1, c); gfx_hline(cx, bus, 2 * CW + 1, c); break;
				case 7: gfx_vline(cx, bot, bus - bot + 1, c); gfx_hline(cx - CW, bus, CW + 1, c); break;
				}
				if (a[3]) {   /* the feedback loop: from its top round to its output (1..3 on the right, 4 on the left) */
					const int down = a[3] == 2 ? 2 * CH : a[3] == 3 ? CH : 0, ly = py + BH + 3 + down;
					const int sx = a[3] == 4 ? px - 5 : px + BW + 4, l0 = sx < cx ? sx : cx, lw = (sx < cx ? cx - sx : sx - cx) + 1;
					gfx_vline(cx, py - 5, 5, c);
					gfx_hline(l0, py - 5, lw, c);
					gfx_vline(sx, py - 5, ly - py + 6, c);
					gfx_hline(l0, ly, lw, c);
					if (!down) gfx_vline(cx, bot, ly - bot, c);
				}
			} else {
				const int car = a[1] == 3;
				gfx_fill(px, py, BW, BH, !on ? C_PANEL : car ? C_ACC_DK : C_FRAME);
				gfx_rect(px, py, BW, BH, o + 1 == sel ? C_ACCENT : on ? C_FRAME_HI : C_FRAME);
				const char d[2] = { (char)('1' + o), 0 };
				gfx_text(px + 7, py, d, on ? C_TEXT : C_OFF, -1, FONT_B);
			}
		}
}

int algo_hit(int alg, int mx, int my)
{
	int ox, oy;
	algo_o(alg, &ox, &oy);
	for (int o = 0; o < 6; o++) {
		const int px = ox + dx7_algo_tab[alg][o][0] * CW, py = oy + dx7_algo_tab[alg][o][1] * CH;
		if (mx >= px && mx < px + BW && my >= py && my < py + BH) return o + 1;
	}
	return 0;
}

