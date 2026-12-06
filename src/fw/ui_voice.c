/* ui_voice.c - the VOICE screen (docs/sketches/f4-voice.png): the voice of the selected TG: the algorithm picture
   (Dexed's, dx7_algo_tab.h), the 6 operators, the selected one's envelope (its 4 points dragged: up / down the
   level, left / right the rate) and keyboard scaling, the LFO, the pitch EG; Init / Store (into its bank's slot) /
   Send USB. An edit goes to the TG at most once a frame and sounds from its next note (as a SysEx parameter).
   Part of karabas-go-core-dx7 (GPL-3). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "ui_screens.h"
#include "dx7_app.h"
#include "ui_algo.h"

#define OPB(o) ((6 - (o)) * 21)    /* OP o (1..6) in the patch (VCED: OP6 first) */
static uint8_t ed[156], seen[156];
static int ed_tg = -1, dirty, posted, selop = 1, drag_pt = -1, drag_r0, fop;
static char vname[12];

static int clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }

/* a patch byte through a value widget */
#define NUM(id, x, y, w, ofs, lo, hi, fmt, font) do { int v_ = ed[ofs]; if (ui_num(id, x, y, w, &v_, lo, hi, fmt, font, 0)) { ed[ofs] = (uint8_t)v_; dirty = 1; } } while (0)
#define SLD(id, x, y, w, ofs, hi) do { int v_ = ed[ofs]; if (ui_slider(id, x, y, w, 14, &v_, 0, hi, 0, 0, 0)) { ed[ofs] = (uint8_t)v_; dirty = 1; } } while (0)

static const char *fmt_mode(int v) { return v ? "fixed" : "ratio"; }
static const char *fmt_det(int v) { return ui_fmt_sgn(v - 7); }
static const char *fmt_trn(int v) { return ui_fmt_note(v + 36); }   /* 24 = C3 */
static const char *fmt_bp(int v) { return ui_fmt_note(v + 21); }    /* 0 = A-1 */
static const char *fmt_curve(int v) { static const char *const c[4] = { "-LIN", "-EXP", "+EXP", "+LIN" }; return c[v & 3]; }
static const char *fmt_wave(int v) { static const char *const w[6] = { "tri", "saw dn", "saw up", "square", "sine", "s/hold" }; return w[v % 6]; }

/* the frequency of OP fop from its coarse c and fine f */
static const char *freq(int c, int f)
{
	static char b[12];
	if (ed[OPB(fop) + 17]) {   /* fixed: 10 ^ (coarse & 3) x 10 ^ (fine / 100) Hz */
		const float hz = powf(10.0f, (float)(c & 3) + f / 100.0f);
		snprintf(b, sizeof b, hz < 10.0f ? "%.2fHz" : hz < 100.0f ? "%.1fHz" : "%.0fHz", (double)hz);
	} else {
		const int r = (c ? c * 100 : 50) * (100 + f) / 100;   /* x 100 */
		snprintf(b, sizeof b, "%d.%02d", r / 100, r % 100);
	}
	return b;
}
static const char *fmt_fc(int v) { return freq(v, ed[OPB(fop) + 19]); }
static const char *fmt_ff(int v) { return freq(ed[OPB(fop) + 18], v); }

/* ------------------------------------------------------------------ the envelope as a line (the sketch's): L4 ->
   L1 (R1) -> L2 (R2) -> L3 (R3), held (the key down), -> L4 (R4); a segment's length ~ (100 - rate) x the step */
static void eg_pts(const uint8_t *r, const uint8_t *l, int x, int y, int w, int h, int px[6], int py[6])
{
	int seg[4], prev = l[3], tot = 0;
	for (int i = 0; i < 4; i++) { seg[i] = (100 - r[i]) * (abs(l[i] - prev) + 8); prev = l[i]; tot += seg[i]; }
	const int hold = w * 22 / 100, span = w - hold - 1;
	int acc = 0, n = 0;
#define LY(v) (y + h - 1 - (v) * (h - 1) / 99)
	px[n] = x; py[n++] = LY(l[3]);
	for (int i = 0; i < 4; i++) {
		acc += seg[i];
		const int cx = x + (tot ? acc * span / tot : 0);
		px[n] = cx + (i == 3 ? hold : 0); py[n++] = LY(l[i]);
		if (i == 2) { px[n] = cx + hold; py[n++] = LY(l[2]); }
	}
#undef LY
}

static void eg_draw(const uint8_t *r, const uint8_t *l, int x, int y, int w, int h, int c)
{
	int px[6], py[6];
	gfx_fill(x, y, w, h, C_INSET);
	eg_pts(r, l, x + 1, y + 1, w - 2, h - 2, px, py);
	for (int i = 0; i < 5; i++) gfx_line(px[i], py[i], px[i + 1], py[i + 1], (uint8_t)c);
}

/* the scaling: the level offset over the keys (the break point a tick) */
static void ks_draw(int x, int y, int w, int h, int bp, int ld, int rd, int lc, int rc, int big)
{
	gfx_fill(x, y, w, h, C_INSET);
	if (big) { for (int c = 0; c < 100; c += 12) gfx_vline(x + 2 + c * (w - 4) / 99, y + h - 4, 3, C_FRAME_HI); gfx_hline(x, y + h / 2, w, C_HOVER); }
	const int bx = x + 2 + bp * (w - 4) / 99, mid = y + h / 2, amp = h / 2 - (big ? 4 : 1);
	int lx = x + 2, ly = mid;
	for (int xx = x + 2; xx <= x + w - 3; xx++) {
		const int left = xx < bx, d = left ? ld : rd, cv = left ? lc : rc;
		const int span = left ? bx - (x + 2) : (x + w - 3) - bx;
		const int t = span ? (left ? bx - xx : xx - bx) * 256 / span : 0;   /* 0..256 away from the break */
		const int f = (cv == 1 || cv == 2) ? t * t / 256 : t;                /* EXP: a square, LIN: a line */
		const int off = d * amp * f / (99 * 256);
		const int yy = cv < 2 ? mid + off : mid - off;                        /* -: lower, +: higher */
		if (xx > x + 2) gfx_line(lx, ly, xx, yy, C_BLUE);
		lx = xx; ly = yy;
	}
	gfx_vline(bx, y + 2, h - 4, C_DIM);
	if (big) gfx_fill(bx - 2, mid - 2, 5, 5, C_TEXT);
}

/* ------------------------------------------------------------------ the screen */
void voice_paint(void)
{
	static const char *const hd[10] = { "OP", "MODE", "FREQ", "DET", "LEVEL", "VEL", "AMS", "RS", "ENVELOPE", "SCALE" };
	static const int hx[10] = { 204, 226, 274, 328, 362, 440, 466, 492, 518, 596 };
	for (int i = 0; i < 10; i++) gfx_text(hx[i], 52, hd[i], C_DIM, -1, FONT_S);
	gfx_fill(200, 64 + (selop - 1) * 24, 436, 24, C_SEL);
	ui_panel(200, 214, 436, 158, 0);
	ui_panel(200, 376, 436, 100, 0);
	gfx_text(208, 344, "rate", C_DIM, -1, FONT_S);
	gfx_text(420, 344, "level", C_DIM, -1, FONT_S);
	gfx_text(388, 218, "drag the points; wheel over a number", C_DIM, -1, FONT_S);
	static const char *const kl[5] = { "break", "L depth", "R depth", "L curve", "R curve" };
	for (int i = 0; i < 3; i++) gfx_text(440, 400 + i * 22, kl[i], C_DIM, -1, FONT_S);
	for (int i = 0; i < 2; i++) gfx_text(536, 400 + i * 22, kl[3 + i], C_DIM, -1, FONT_S);
	ui_panel(4, 28, 192, 206, "ALGORITHM");
	gfx_text(12, 182, "feedback", C_DIM, -1, FONT_S);
	gfx_text(12, 206, "transpose", C_DIM, -1, FONT_S);
	ui_panel(4, 238, 192, 238, "LFO");
	static const char *const ln[4] = { "speed", "delay", "pitch", "amp" };
	for (int i = 0; i < 4; i++) gfx_text(12, 263 + i * 18, ln[i], C_DIM, -1, FONT_S);
	gfx_text(100, 336, "pitch sens", C_DIM, -1, FONT_S);
	gfx_hline(5, 356, 190, C_FRAME);
	gfx_text(12, 360, "PITCH EG", C_ACCENT, -1, FONT_B);
	gfx_text(12, 437, "rate", C_DIM, -1, FONT_S);
	gfx_text(12, 455, "level", C_DIM, -1, FONT_S);
}

/* another operator: only the two rows again */
static void row_paint(int o)
{
	gfx_fill(200, 64 + (o - 1) * 24, 436, 24, o == selop ? C_SEL : C_PANEL);
	ui_forget(410 + (o - 1) * 12, 410 + o * 12);
}
static int want_op;
static void sel_op(int o) { if (o) want_op = o; }   /* done at the start of the next frame */
static void sel_now(void)
{
	const int o = want_op, old = selop;
	want_op = 0;
	if (!o || o == old) return;
	selop = o;
	row_paint(old);
	row_paint(o);
}

static void store(void)
{
	const int t = cur_tg, b = sel[t].b, v = sel[t].v;
	static uint8_t d[4104];
	if (b < 0 || b >= nb) { snprintf(status, sizeof status, "no bank file: LIBRARY"); return; }
	if (bank_read(b, d)) return;
	dx7_voice_pack(ed, d + 6 + v * 128);
	char f[64];
	snprintf(f, sizeof f, "%s", bname[b]);
	if (bank_write(f, d) == 0) { banks_rescan(); snprintf(status, sizeof status, "stored: %.10s %02d", ui_bank_short(sel[t].b), v + 1); }
}

void voice_run(void)
{
	const int t = cur_tg;
	sel_now();
	/* the TG's voice: taken again when it changed from outside (MIDI, SysEx, a performance, the library) */
	if (ed_tg != t) { ed_tg = t; memcpy(ed, tgs[t].patch, 156); memcpy(seen, ed, 156); posted = 0; }
	if (memcmp(seen, tgs[t].patch, 156)) {
		memcpy(seen, tgs[t].patch, 156);
		if (!memcmp(seen, ed, 156)) posted = 0;          /* ours arrived */
		else if (!posted && !dirty) memcpy(ed, seen, 156);
	}
	if (posted && !memcmp(tgs[t].patch, ed, 156)) posted = 0;
	if (ui.focus != 400) { dx7_voice_name(ed, vname); for (int k = 9; k >= 0 && vname[k] == ' '; k--) vname[k] = 0; }

	/* the voice line */
	ui.bg = C_PANEL;
	char b[32];
	snprintf(b, sizeof b, "TG%d", t + 1);
	ui_text(401, 204, 30, 30, b, C_ACCENT, FONT_B);
	if (ui_edit(400, 236, 28, 88, vname, 11)) {
		int k = 0;
		for (; vname[k] && k < 10; k++) ed[145 + k] = (uint8_t)vname[k];
		for (; k < 10; k++) ed[145 + k] = ' ';
		dirty = 1;
	}
	snprintf(b, sizeof b, "%.8s %02d", ui_bank_short(sel[t].b), sel[t].v + 1);
	ui_text(402, 330, 32, 96, b, C_DIM, FONT_S);
	if (ui_button(403, 434, 28, 48, "Init", 0)) { memcpy(ed, dx7_init_voice, 156); dirty = 1; }
	if (ui_button(404, 486, 28, 54, "Store", sel[t].b < 0 || sel[t].b >= nb)) store();
	if (ui_button(405, 544, 28, 92, "Send USB", 0)) send_patch(ed, app_channel_of(t));

	/* the operators */
	for (int i = 0; i < 6; i++) {
		const int o = i + 1, ob = OPB(o), y = 66 + i * 24, on = (ed[155] >> (6 - o)) & 1;
		ui.bg = o == selop ? C_SEL : C_PANEL;
		ui_area(410 + i * 12, 200, y - 2, 24, 24, 0);
		if (ui_clicked(410 + i * 12)) sel_op(o);
		ui_text(410 + i * 12, 206, y + 1, 12, ui_fmt_d(o), o == selop ? C_ACCENT : on ? C_TEXT : C_OFF, FONT_B);
		ui.align = 'c';
		NUM(411 + i * 12, 226, y, 44, ob + 17, 0, 1, fmt_mode, FONT_S);
		ui.align = 0;
		/* the frequency: the wheel / a drag steps the coarse, with Ctrl the fine */
		fop = o;
		if (ui.ctrl) NUM(412 + i * 12, 274, y, 50, ob + 19, 0, 99, fmt_ff, FONT_N);
		else NUM(412 + i * 12, 274, y, 50, ob + 18, 0, 31, fmt_fc, FONT_N);
		NUM(413 + i * 12, 328, y, 30, ob + 20, 0, 14, fmt_det, FONT_S);
		{ int v = ed[ob + 16]; if (ui_slider(414 + i * 12, 362, y + 2, 56, 14, &v, 0, 99, 0, 0, 0)) { ed[ob + 16] = (uint8_t)v; dirty = 1; } }
		NUM(415 + i * 12, 440, y, 22, ob + 15, 0, 7, 0, FONT_S);
		NUM(416 + i * 12, 466, y, 22, ob + 14, 0, 3, 0, FONT_S);
		NUM(417 + i * 12, 492, y, 22, ob + 13, 0, 7, 0, FONT_S);
		/* the small envelope and scaling: a click selects the operator */
		ui_area(418 + i * 12, 518, y, 118, 20, 0);
		if (ui_clicked(418 + i * 12)) sel_op(o);
		if (ui_changed(418 + i * 12, ui_hashi(ui_hash(0, ed + ob, 21), (o == selop) | on << 1))) {
			eg_draw(ed + ob, ed + ob + 4, 518, y, 74, 20, o == selop ? C_ACCENT : on ? C_ACC_DK : C_OFF);
			ks_draw(596, y, 40, 20, ed[ob + 8], ed[ob + 9], ed[ob + 10], ed[ob + 11], ed[ob + 12], 0);
		}
	}

	/* the selected operator: its envelope (drag a point: up / down its level, left / right its rate) */
	const int ob = OPB(selop);
	ui.bg = C_BG;
	snprintf(b, sizeof b, "OP%d ENVELOPE", selop);
	ui_text(480, 208, 217, 110, b, C_ACCENT, FONT_B);
	{
		int on = (ed[155] >> (6 - selop)) & 1;
		if (ui_check(481, 324, 216, "on", &on, 0)) { ed[155] = (uint8_t)((ed[155] & ~(1 << (6 - selop))) | on << (6 - selop)); dirty = 1; }
	}
	const int gx = 208, gy = 236, gw = 420, gh = 100;
	int px[6], py[6];
	eg_pts(ed + ob, ed + ob + 4, gx + 4, gy + 4, gw - 8, gh - 8, px, py);
	static const int pti[4] = { 1, 2, 3, 5 };
	const int st = ui_area(482, gx, gy, gw, gh, 0);
	int hov = -1;
	if (st == ST_H || ui_pressed(482))
		for (int k = 0; k < 4; k++) if (abs(ui.mx - px[pti[k]]) <= 6 && abs(ui.my - py[pti[k]]) <= 6) hov = k;
	if (ui_pressed(482)) { drag_pt = hov; if (hov >= 0) drag_r0 = ed[ob + hov]; }
	if (st != ST_A) drag_pt = -1;
	if (hov >= 0 || drag_pt >= 0) ui_cursor(CUR_DRAG);
	if (drag_pt >= 0) {
		const int k = drag_pt;
		const int l = clampi((gy + gh - 5 - ui.my) * 99 / (gh - 9), 0, 99);
		const int r = clampi(drag_r0 - (ui.mx - ui.ax) / 2, 0, 99);
		if (l != ed[ob + 4 + k] || r != ed[ob + k]) { ed[ob + 4 + k] = (uint8_t)l; ed[ob + k] = (uint8_t)r; dirty = 1; }
	}
	const int hl = drag_pt >= 0 ? drag_pt : hov;
	if (ui_changed(482, ui_hashi(ui_hash(0, ed + ob, 8), hl + 8))) {
		eg_pts(ed + ob, ed + ob + 4, gx + 4, gy + 4, gw - 8, gh - 8, px, py);
		gfx_fill(gx, gy, gw, gh, C_INSET);
		for (int g = 25; g < 100; g += 25) gfx_hline(gx, gy + gh - 1 - g * (gh - 1) / 99, gw, C_HOVER);
		for (int i = 0; i < 5; i++) gfx_line(px[i], py[i], px[i + 1], py[i + 1], C_ACCENT);
		for (int yy = gy + 2; yy < gy + gh - 2; yy += 4) gfx_fill(px[4], yy, 1, 1, C_DIM);
		gfx_text(px[4] - 3 - 42, gy + 2, "key off", C_DIM, -1, FONT_S);
		for (int k = 0; k < 4; k++) {
			const int x = px[pti[k]], y = py[pti[k]];
			gfx_fill(x - 2, y - 2, 5, 5, k == hl ? C_TEXT : C_ACCENT);
			const char d[2] = { (char)('1' + k), 0 };
			gfx_text(x + 4, y > gy + 16 ? y - 13 : y + 3, d, C_DIM, -1, FONT_S);
		}
	}
	for (int k = 0; k < 4; k++) {
		NUM(483 + k, 240 + k * 40, 342, 34, ob + k, 0, 99, 0, FONT_S);
		NUM(487 + k, 456 + k * 40, 342, 34, ob + 4 + k, 0, 99, 0, FONT_S);
	}

	/* its keyboard scaling */
	snprintf(b, sizeof b, "OP%d KEY SCALING", selop);
	ui_text(491, 208, 379, 130, b, C_ACCENT, FONT_B);
	if (ui_changed(492, ui_hash(0, ed + ob + 8, 5))) ks_draw(208, 398, 220, 70, ed[ob + 8], ed[ob + 9], ed[ob + 10], ed[ob + 11], ed[ob + 12], 1);
	NUM(493, 486, 398, 40, ob + 8, 0, 99, fmt_bp, FONT_S);
	NUM(494, 486, 420, 40, ob + 9, 0, 99, 0, FONT_S);
	NUM(495, 486, 442, 40, ob + 10, 0, 99, 0, FONT_S);
	ui.align = 'c';
	NUM(496, 584, 398, 44, ob + 11, 0, 3, fmt_curve, FONT_S);
	NUM(497, 584, 420, 44, ob + 12, 0, 3, fmt_curve, FONT_S);
	ui.align = 0;

	/* the algorithm */
	ui.bg = C_BG;
	{ int v = ed[134] + 1; if (ui_num(500, 154, 30, 34, &v, 1, 32, 0, FONT_N, 0)) { ed[134] = (uint8_t)(v - 1); dirty = 1; } }
	ui_area(501, 12, 52, 176, 124, 0);
	if (ui_clicked(501)) sel_op(algo_hit(ed[134] & 31, ui.mx, ui.my));
	if (ui_changed(501, (uint32_t)(ed[134] | selop << 5 | ed[155] << 8) * 2)) algo_draw(ed[134] & 31, selop, ed[155]);
	NUM(502, 66, 180, 28, 135, 0, 7, 0, FONT_S);
	{ int v = ed[136]; if (ui_check(503, 108, 179, "key sync", &v, 0)) { ed[136] = (uint8_t)v; dirty = 1; } }
	NUM(504, 72, 204, 40, 144, 0, 48, fmt_trn, FONT_S);

	/* the LFO, the pitch EG */
	ui.align = 'c';
	NUM(510, 128, 240, 60, 142, 0, 5, fmt_wave, FONT_S);
	ui.align = 0;
	SLD(511, 52, 262, 110, 137, 99);
	SLD(512, 52, 280, 110, 138, 99);
	SLD(513, 52, 298, 110, 139, 99);
	SLD(514, 52, 316, 110, 140, 99);
	{ int v = ed[141]; if (ui_check(515, 12, 334, "key sync", &v, 0)) { ed[141] = (uint8_t)v; dirty = 1; } }
	NUM(516, 164, 334, 24, 143, 0, 7, 0, FONT_S);
	if (ui_changed(517, ui_hash(0, ed + 126, 8))) {
		gfx_fill(12, 380, 176, 50, C_INSET); gfx_hline(12, 405, 176, C_HOVER);
		int qx[6], qy[6];
		eg_pts(ed + 126, ed + 130, 14, 382, 172, 46, qx, qy);
		for (int i = 0; i < 5; i++) gfx_line(qx[i], qy[i], qx[i + 1], qy[i + 1], C_BLUE);
	}
	for (int k = 0; k < 4; k++) {
		NUM(520 + k, 48 + k * 36, 436, 32, 126 + k, 0, 99, 0, FONT_S);
		NUM(524 + k, 48 + k * 36, 454, 32, 130 + k, 0, 99, 0, FONT_S);
	}

	/* to the TG: at most once a frame (post_patch waits for the tick that takes the one before) */
	if (dirty) { app_patch(t, ed); dirty = 0; posted = 1; }
}
