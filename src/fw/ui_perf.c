/* ui_perf.c - the PERFORMANCE screen (docs/sketches/f4-perf-b-strips.png): 8 strips of a mixer (TG1..TG8: the voice,
   channel, note range, shift, detune, pan, reverb send, volume, its voices sounding); below the selected TG's pitch
   bend and controllers (and, grey, what the core does not do yet), the reverb, the performance's name, Load / Save /
   Save as. Part of karabas-go-core-dx7 (GPL-3). */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "ui_screens.h"
#include "dx7_app.h"

#define SW 80
#define ID(t, k) (100 + (t) * 24 + (k))   /* the strips' ids: 100 .. 291 */
static char pname[40];
static int pname_p = -2;

/* the channel as one value: 0 off, 1..16, 17 omni */
static int ch_get(const app_tg_t *a) { return a->off ? 0 : a->channel < 0 ? 17 : a->channel + 1; }
static void ch_set(app_tg_t *a, int v) { a->off = v == 0; a->channel = v == 17 || v == 0 ? -1 : v - 1; }
static const char *fmt_ch(int v) { return v == 0 ? "off" : v == 17 ? "omni" : ui_fmt_d(v); }

/* a strip's background and labels; its widgets draw again */
static void strip_paint(int t)
{
	const int x = t * SW;
	gfx_fill(x + 1, 26, SW - 2, 306, t == cur_tg ? C_SEL : C_BG);
	if (t == cur_tg) gfx_hline(x + 1, 26, SW - 2, C_ACCENT);
	static const char *const lab[5] = { "ch", "lo", "hi", "shift", "det" };
	for (int i = 0; i < 5; i++) gfx_text(x + 6, 79 + i * 16, lab[i], C_DIM, -1, FONT_S);
	gfx_text(x + 6, 170, "pan", C_DIM, -1, FONT_S);
	gfx_text(x + 6, 198, "reverb", C_DIM, -1, FONT_S);
	ui_forget(ID(t, 0), ID(t + 1, 0));
}

/* another TG selected: only the two strips again (a whole screen takes ~4 frames); done at the start of the next
   perf_run, so that no strip is half drawn in the old colours */
static int want_tg = -1;
void perf_select(int t) { want_tg = t; }
static void select_now(void)
{
	const int t = want_tg, old = cur_tg;
	want_tg = -1;
	if (t < 0 || t == old) return;
	cur_tg = t;
	strip_paint(old);
	strip_paint(t);
}

void perf_paint(void)
{
	for (int t = 0; t < NTG; t++) strip_paint(t);
	/* the selected TG */
	const int y0 = 336;
	gfx_fill(4, y0, 392, SCR_H - y0 - 4, C_BG); gfx_rect(4, y0, 392, SCR_H - y0 - 4, C_FRAME);
	gfx_text(140, y0 + 6, "pitch bend", C_DIM, -1, FONT_S);
	gfx_text(238, y0 + 6, "range", C_DIM, -1, FONT_S);
	gfx_text(306, y0 + 6, "step", C_DIM, -1, FONT_S);
	gfx_text(12, y0 + 26, "controller  range", C_DIM, -1, FONT_S);
	static const char *const tl[3] = { "pitch", "amp", "bias" };
	for (int k = 0; k < 3; k++) gfx_text(170 + k * 32 - (int)strlen(tl[k]) * 3, y0 + 26, tl[k], C_DIM, -1, FONT_S);
	static const char *const cn[4] = { "wheel", "foot", "breath", "aftertouch" };
	for (int i = 0; i < 4; i++) gfx_text(12, y0 + 43 + i * 20, cn[i], C_TEXT, -1, FONT_S);
	gfx_vline(262, y0 + 24, SCR_H - y0 - 32, C_FRAME);
	gfx_text(270, y0 + 26, "filter: not yet", C_OFF, -1, FONT_S);
	static const char *const ny[3] = { "cutoff", "reson", "porta" };
	for (int i = 0; i < 3; i++) gfx_text(270, y0 + 43 + i * 20, ny[i], i < 2 ? C_OFF : C_TEXT, -1, FONT_S);
	/* the reverb, the performance */
	const int x0 = 402;
	gfx_fill(x0, y0, 234, SCR_H - y0 - 4, C_BG); gfx_rect(x0, y0, 234, SCR_H - y0 - 4, C_FRAME);
	gfx_text(x0 + 8, y0 + 4, "REVERB", C_ACCENT, -1, FONT_B);
	static const char *const rn[3] = { "size", "high damp", "level" };
	for (int i = 0; i < 3; i++) gfx_text(x0 + 8, y0 + 27 + i * 18, rn[i], C_DIM, -1, FONT_S);
	gfx_text(x0 + 8, SCR_H - 30 - 25, "name", C_DIM, -1, FONT_S);
}

static void rng(int id, int x, int y, int w, int lo, int hi, int on)
{
	if (!ui_changed(id, (uint32_t)(lo | hi << 8 | on << 16) * 2)) return;
	gfx_fill(x, y, w, 5, (uint8_t)ui.bg);
	gfx_fill(x, y, w, 4, C_INSET);
	if (hi >= lo) {
		const int a = x + lo * (w - 1) / 127, b = x + hi * (w - 1) / 127;
		gfx_fill(a, y, b - a + 1, 4, on ? C_BLUE : C_OFF);
	}
	for (int c = 0; c < 128; c += 12) gfx_fill(x + c * (w - 1) / 127, y + 4, 1, 1, C_FRAME_HI);   /* the Cs */
}

static void save_as_done(const char *name) { perf_save_as(name); pname_p = -2; }

void perf_run(void)
{
	select_now();
	static float lvl[NTG];
	uint16_t pk[NTG];
	app_levels(pk);
	for (int t = 0; t < NTG; t++) {
		const int x = t * SW;
		app_tg_t *a = &app_tg[t];
		const int on = !a->off, dis = !on;
		int ch = 0;
		ui.bg = t == cur_tg ? C_SEL : C_BG;
		/* the header selects the TG; the voice: a click opens the library for this TG, the wheel steps it */
		char b[24];
		snprintf(b, sizeof b, "TG%d", t + 1);
		ui_area(ID(t, 0), x + 1, 26, SW - 2, 20, 0);
		if (ui_clicked(ID(t, 0))) perf_select(t);
		ui_text(ID(t, 0), x + 6, 29, 40, b, t == cur_tg ? C_ACCENT : on ? C_TEXT : C_OFF, FONT_B);
		ui_dot(ID(t, 1), x + SW - 14, 34, dx7_tg_active(&tgs[t]) > 0);
		const int st = ui_area(ID(t, 2), x + 1, 46, SW - 2, 26, 0);
		if (st == ST_H && ui.wheel) {
			const int v = sel[t].v - ui.wheel;
			app_voice(t, sel[t].b, (v + 32) & 31);
		}
		if (ui_clicked(ID(t, 2))) { cur_tg = t; ui_goto(SCR_LIB); return; }
		char nm[11];
		ui_name(tgs[t].patch, nm);
		ui_text(ID(t, 2), x + 6, 48, SW - 8, nm, st == ST_H ? C_ACCENT : on ? C_TEXT : C_OFF, FONT_S);
		snprintf(b, sizeof b, "%.8s %02d", ui_bank_short(sel[t].b), sel[t].v + 1);
		ui_text(ID(t, 3), x + 6, 60, SW - 8, b, on ? C_DIM : C_OFF, FONT_S);
		/* the values */
		int c = ch_get(a);
		if (ui_num(ID(t, 4), x + 40, 78, 34, &c, 0, 17, fmt_ch, FONT_S, 0)) { ch_set(a, c); ch = 1; }
		ch |= ui_num(ID(t, 5), x + 40, 94, 34, &a->lo, 0, 127, ui_fmt_note, FONT_S, dis);
		ch |= ui_num(ID(t, 6), x + 40, 110, 34, &a->hi, 0, 127, ui_fmt_note, FONT_S, dis);
		ch |= ui_num(ID(t, 7), x + 40, 126, 34, &a->shift, -24, 24, ui_fmt_sgn, FONT_S, dis);
		ch |= ui_num(ID(t, 8), x + 40, 142, 34, &a->tune, -99, 99, ui_fmt_sgn, FONT_S, dis);
		rng(ID(t, 9), x + 6, 160, 68, a->lo, a->hi, on);
		ch |= ui_slider(ID(t, 10), x + 6, 183, 46, 10, &a->pan, 0, 127, ui_fmt_pan, 1, dis);
		ch |= ui_slider(ID(t, 11), x + 6, 211, 46, 10, &a->send, 0, 99, 0, 0, dis);
		ch |= ui_fader(ID(t, 12), x + 20, 228, 14, 96, &a->vol, 0, 127, dis);
		/* the meter: the TG's level (3 dB a segment, -48..0 dBFS), falling 18 dB/s; the number: its keys down */
		const float db = pk[t] ? 20.0f * log10f(pk[t] / 32767.0f) : -99.0f;
		const float sg = db >= 0.0f ? 16.0f : 16.0f + db / 3.0f;
		if (sg > lvl[t]) lvl[t] = sg; else if ((lvl[t] -= 0.1f) < 0.0f) lvl[t] = 0.0f;
		ui_meter_v(ID(t, 13), x + 40, 228, 16, (int)(lvl[t] + 0.5f), 5, 1, 6);
		const int n = dx7_tg_active(&tgs[t]);
		ui_text(ID(t, 14), x + 50, 228, 24, ui_fmt_d(n), on ? C_DIM : C_OFF, FONT_S);
		ui_text(ID(t, 15), x + 50, 312, 24, ui_fmt_d(a->vol), on ? C_TEXT : C_OFF, FONT_S);
		if (ch) app_tg_changed(t);
	}

	/* the selected TG: pitch bend, the controllers */
	const int t = cur_tg, y0 = 336;
	app_tg_t *a = &app_tg[t];
	int ch = 0;
	ui.bg = C_BG;
	char b[24];
	snprintf(b, sizeof b, "TG%d", t + 1);
	ui_text(300, 12, y0 + 4, 32, b, C_ACCENT, FONT_B);
	char nm[11];
	dx7_voice_name(tgs[t].patch, nm);
	ui_text(301, 48, y0 + 4, 84, nm, C_TEXT, FONT_N);
	ch |= ui_num(302, 206, y0 + 3, 28, &a->br, 0, 12, 0, FONT_S, 0);
	ch |= ui_num(303, 274, y0 + 3, 28, &a->bs, 0, 12, 0, FONT_S, 0);
	for (int i = 0; i < 4; i++) {
		const int y = y0 + 42 + i * 20;
		dx7_fmmod_t *m = &a->m[i];
		ch |= ui_slider(310 + i * 4, 76, y, 56, 14, &m->range, 0, 99, 0, 0, 0);
		ch |= ui_box(311 + i * 4, 164, y + 1, &m->pitch, 0);
		ch |= ui_box(312 + i * 4, 196, y + 1, &m->amp, 0);
		ch |= ui_box(313 + i * 4, 228, y + 1, &m->eg, 0);
	}
	/* Ф6: the portamento time (0 = off), the mono mode, the glissando */
	ch |= ui_num(332, 316, y0 + 81, 34, &a->porta, 0, 99, 0, FONT_S, 0);
	ch |= ui_check(333, 270, y0 + 100, "mono", &a->mono, 0);
	ch |= ui_check(334, 330, y0 + 100, "gl", &a->gliss, 0);
	if (ch) app_tg_changed(t);
	/* not yet: as the performance has them */
	dx7_perf_tg_t *g = &cur_perf.tg[t];
	ui_num(330, 316, y0 + 41, 34, &g->cutoff, 0, 99, 0, FONT_S, 1);
	ui_num(331, 316, y0 + 61, 34, &g->resonance, 0, 99, 0, FONT_S, 1);

	/* the reverb */
	const int x0 = 402;
	int rc = 0;
	rc |= ui_check(340, x0 + 70, y0 + 4, "On", &cur_perf.rv_enable, 0);
	ui_check(341, x0 + 140, y0 + 4, "Comp", &cur_perf.compressor, 1);
	rc |= ui_slider(342, x0 + 74, y0 + 26, 120, 14, &cur_perf.rv_size, 0, 99, 0, 0, 0);
	rc |= ui_slider(343, x0 + 74, y0 + 44, 120, 14, &cur_perf.rv_highdamp, 0, 99, 0, 0, 0);
	rc |= ui_slider(344, x0 + 74, y0 + 62, 120, 14, &cur_perf.rv_level, 0, 99, 0, 0, 0);
	if (rc) app_reverb();
	/* the performance */
	/* the name of the loaded one (its bank and number: the key) */
	const int pkey = cur_pb < 0 ? -1 : cur_pb << 20 | cur_pnum;
	if (pname_p != pkey) { pname_p = pkey; snprintf(pname, sizeof pname, "%s", cur_pb >= 0 ? cur_pname : "DX7x8"); }
	const int y = SCR_H - 4 - 26;
	ui_edit(350, x0 + 40, y - 28, 186, pname, 33);
	if (ui_button(351, x0 + 8, y, 64, "Load", !npb)) ui_dialog(DLG_LOAD_PERF);
	if (ui_button(352, x0 + 78, y, 64, "Save", 0)) {
		/* a new name in the field: a new file, as Save as */
		if (cur_pb < 0 || strcmp(pname, cur_pname)) perf_save_as(pname); else perf_save_over();
		pname_p = -2;
	}
	if (ui_button(353, x0 + 148, y, 78, "Save as", 0)) ui_ask_name("Save as", pname, save_as_done);
}
