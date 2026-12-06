/* ui_main.c - the frame of the DX7 core's screens (ui_screens.h): the top bar (the tabs, the performance, the MIDI
   dot, the status for a few seconds), the switch of screens, the dialogs (Load performance, a question, a name),
   the bench's mouse script. Part of karabas-go-core-dx7 (GPL-3). */
#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "ui_screens.h"
#include "dx7_app.h"

int ui_scr = SCR_PERF;
static int repaint = 1, dlg, dlg_paint;
static unsigned midi_seen;
static uint32_t midi_on_until, status_until;
static char status_shown[64];

void ui_want_repaint(void) { repaint = 1; }
void ui_goto(int scr) { if (scr == SCR_LIB && ui_scr != SCR_LIB) lib_enter(cur_tg); ui_scr = scr; repaint = 1; ui.focus = 0; }

const char *ui_bank_short(int b)
{
	static char s[64];
	if (b < 0) return "init";
	if (b >= nb) return "midi";
	const char *n = strrchr(bname[b], '/');
	n = n ? n + 1 : bname[b];
	if (bnum[b] >= 0) { const char *u = strchr(n, '_'); if (u) n = u + 1; }
	snprintf(s, sizeof s, "%s", n);
	char *d = strrchr(s, '.');
	if (d) *d = 0;
	return s;
}

void ui_name(const uint8_t *p, char out[11])
{
	char n[11];
	dx7_voice_name(p, n);
	int k = 0;
	for (int i = 0; n[i]; i++) if (n[i] != ' ' || (k && out[k - 1] != ' ')) out[k++] = n[i];
	while (k && out[k - 1] == ' ') k--;
	out[k] = 0;
}

/* ------------------------------------------------------------------ the top bar */
static const char *const tab_names[3] = { "PERFORMANCE", "VOICE", "LIBRARY" };

static void topbar_run(void)
{
	int s = ui_scr;
	if (ui_tabs(10, 72, 4, tab_names, 3, &s)) ui_goto(s);
	ui.bg = C_BG;
	char b[64];
	/* the loaded performance: its bank (not the flat /performance), its number and name */
	if (cur_pb < 0) strcpy(b, "-");
	else if (pbank[cur_pb].num) snprintf(b, sizeof b, "%s / %03d %s", pbank[cur_pb].name, cur_pnum, cur_pname);
	else snprintf(b, sizeof b, "%03d %s", cur_pnum, cur_pname);
	ui_rtext(20, 464, 4, 168, b, C_TEXT, FONT_N);
	const uint32_t now = (uint32_t)kg_time_us();
	const unsigned mb = app_midi_bytes();
	if (mb != midi_seen) { midi_seen = mb; midi_on_until = now + 150000; }
	ui_dot(22, 426, 10, (int32_t)(midi_on_until - now) > 0);
	ui_text(23, 436, 7, 24, "MIDI", C_DIM, FONT_S);
	/* the status: a few seconds after it changed */
	if (strcmp(status, status_shown)) { strcpy(status_shown, status); status_until = now + 4000000; }
	ui_text(21, 326, 7, 96, (int32_t)(status_until - now) > 0 ? status_shown : "", C_DIM, FONT_S);
}

/* ------------------------------------------------------------------ the dialogs */
static void (*confirm_yes)(void);
static void (*name_done)(const char *);
static char dlg_text[64], dlg_title[40], dlg_name[40];
static int dl_sel, dl_first, dl_bank, dl_bfirst;

void ui_dialog(int kind) { dlg = kind; dlg_paint = 1; ui.modal = kind != DLG_NONE; ui.focus = 0; if (!kind) repaint = 1; }
void ui_confirm(const char *text, void (*yes)(void)) { snprintf(dlg_text, sizeof dlg_text, "%s", text); confirm_yes = yes; ui_dialog(DLG_CONFIRM); }
void ui_ask_name(const char *title, const char *init, void (*done)(const char *))
{
	snprintf(dlg_title, sizeof dlg_title, "%s", title);
	snprintf(dlg_name, sizeof dlg_name, "%s", init);
	name_done = done;
	ui_dialog(DLG_NAME);
}

static void window(int x, int y, int w, int h, const char *title)
{
	gfx_fill(x + 4, y + 4, w, h, C_INSET);   /* the shadow: no alpha in the video, a solid one */
	gfx_fill(x, y, w, h, C_PANEL); gfx_rect(x, y, w, h, C_FRAME_HI);
	gfx_fill(x + 1, y + 1, w - 2, 20, C_FRAME);
	gfx_text(x + 8, y + 3, title, C_TEXT, -1, FONT_B);
	gfx_text(x + w - 18, y + 3, "x", C_DIM, -1, FONT_B);
}

static const char *perf_item(int i)
{
	static char s[48];
	snprintf(s, sizeof s, "%06d %s", perf[i].num, perf[i].name);
	return s;
}

static const char *pbank_item(int i)
{
	static char s[32];
	if (!pbank[i].num) return "performance";
	snprintf(s, sizeof s, "%03d %s", pbank[i].num, pbank[i].name);
	return s;
}

/* the Load dialog shows bank b: its performances, the loaded one selected */
static void dl_show(int b)
{
	dl_bank = b;
	perf_list(b);
	dl_sel = cur_p < 0 ? 0 : cur_p;
	dl_first = dl_sel > 7 ? dl_sel - 7 : 0;
}

static int close_box(int x, int y, int w)
{
	ui_area(UI_DLG + 99, x + w - 22, y + 1, 21, 20, 0);
	return ui_clicked(UI_DLG + 99);
}

static void dialog_run(void)
{
	ui.bg = C_PANEL;
	if (dlg_paint) ui_forget(UI_DLG, UI_IDS);   /* a new window: its widgets draw on it */
	if (dlg == DLG_LOAD_PERF) {
		/* Ф6-2: the banks on the left, the performances of the bank on the right (docs/sketches/f6-load.png) */
		const int x = 60, y = 72, w = 520, h = 330, rows = 15;
		if (dlg_paint) {
			window(x, y, w, h, "Load performance");
			gfx_text(x + 8, y + 28, "banks", C_DIM, -1, FONT_S);
			gfx_text(x + 8, y + h - 26, "Enter / double click: load;  Save as: into the bank", C_DIM, -1, FONT_S);
			dl_show(cur_pb >= 0 ? cur_pb : pdef);
			dl_bfirst = dl_bank > 7 ? dl_bank - 7 : 0;
		}
		const int ob = dl_bank;
		ui_list(UI_DLG + 50, x + 8, y + 44, 168, rows, npb, pbank_item, &dl_bank, &dl_bfirst, 0);
		if (ui.key == 0x100 + 0x4F && dl_bank < npb - 1) { dl_bank++; if (dl_bank >= dl_bfirst + rows) dl_bfirst++; }
		else if (ui.key == 0x100 + 0x50 && dl_bank > 0) { dl_bank--; if (dl_bank < dl_bfirst) dl_bfirst--; }
		if (dl_bank != ob) dl_show(dl_bank);
		char d[64];
		if (pbank[dl_bank].num) snprintf(d, sizeof d, "/performance/%03d_%s   %d", pbank[dl_bank].num, pbank[dl_bank].name, np);
		else snprintf(d, sizeof d, "/performance   %d", np);
		ui_text(UI_DLG + 70, x + 184, y + 28, w - 192, d, C_DIM, FONT_S);
		const int r = ui_list(UI_DLG, x + 184, y + 44, w - 192, rows, np, perf_item, &dl_sel, &dl_first, 0);
		if (ui_button(UI_DLG + 20, x + w - 160, y + h - 28, 72, "Load", !np) || r == 2 || (ui.key == 0x100 + 0x28 && np)) {
			ui_dialog(DLG_NONE);
			perf_load(dl_sel);
		} else if (ui_button(UI_DLG + 21, x + w - 80, y + h - 28, 72, "Cancel", 0) || close_box(x, y, w) || ui.key == 0x100 + 0x29) {
			ui_dialog(DLG_NONE);
			perf_list(cur_pb >= 0 ? cur_pb : pdef);   /* perf[] of the loaded one again */
		}
		else if (ui.key == 0x100 + 0x51 && dl_sel < np - 1) { dl_sel++; if (dl_sel >= dl_first + rows) dl_first++; }
		else if (ui.key == 0x100 + 0x52 && dl_sel > 0) { dl_sel--; if (dl_sel < dl_first) dl_first--; }
	} else if (dlg == DLG_CONFIRM) {
		const int x = 170, y = 180, w = 300, h = 100;
		if (dlg_paint) { window(x, y, w, h, "Sure?"); gfx_text(x + 12, y + 34, dlg_text, C_TEXT, -1, FONT_N); }
		if (ui_button(UI_DLG + 20, x + w - 160, y + h - 28, 72, "Yes", 0) || ui.key == 0x100 + 0x28) {
			ui_dialog(DLG_NONE);
			if (confirm_yes) confirm_yes();
		} else if (ui_button(UI_DLG + 21, x + w - 80, y + h - 28, 72, "No", 0) || close_box(x, y, w) || ui.key == 0x100 + 0x29)
			ui_dialog(DLG_NONE);
	} else if (dlg == DLG_NAME) {
		const int x = 170, y = 170, w = 300, h = 110;
		if (dlg_paint) { window(x, y, w, h, dlg_title); gfx_text(x + 12, y + 34, "name", C_DIM, -1, FONT_S); ui.focus = UI_DLG + 1; }
		const int e = ui_edit(UI_DLG + 1, x + 48, y + 30, w - 60, dlg_name, 33);
		if (ui_button(UI_DLG + 20, x + w - 160, y + h - 28, 72, "OK", !dlg_name[0]) || (e == 2 && dlg_name[0])) {
			ui_dialog(DLG_NONE);
			if (name_done) name_done(dlg_name);
		} else if (ui_button(UI_DLG + 21, x + w - 80, y + h - 28, 72, "Cancel", 0) || close_box(x, y, w) || ui.key == 0x100 + 0x29)
			ui_dialog(DLG_NONE);
	}
	dlg_paint = 0;
}

/* ------------------------------------------------------------------ the frame */
void ui_start(void) { ui_goto(SCR_PERF); }

void ui_run(void)
{
	/* the keys of every screen (not while a name is typed) */
	if (!ui.focus && !dlg) {
		if (ui.key == 0x100 + 0x2B) { ui_goto((ui_scr + 1) % 3); ui.key = 0; }                    /* Tab */
		else if (ui.key >= '1' && ui.key <= '8') { if (ui_scr == SCR_PERF) perf_select(ui.key - '1'); else cur_tg = ui.key - '1'; ui.key = 0; }
	}
	const uint64_t t0 = kg_time_us();
	const int was = repaint;
	if (repaint) {
		repaint = 0;
		ui_repaint();
		gfx_fill(0, 0, SCR_W, 24, C_BG);
		gfx_text(8, 4, "DX7 x8", C_ACCENT, -1, FONT_B);
		gfx_fill(0, 24, SCR_W, SCR_H - 24, C_PANEL);
		if (ui_scr == SCR_PERF) perf_paint(); else if (ui_scr == SCR_VOICE) voice_paint(); else lib_paint();
		if (dlg) dlg_paint = 1;
	}
	topbar_run();
	if (dlg) { dialog_run(); return; }
	if (ui_scr == SCR_PERF) perf_run(); else if (ui_scr == SCR_VOICE) voice_run(); else lib_run();
	if (was && kg_bench()) printf("ui: screen %d painted in %lu us\n", ui_scr, (unsigned long)(kg_time_us() - t0));
}

/* ------------------------------------------------------------------ the bench: a mouse script (frames from 100) */
static const struct { uint16_t f; int16_t x, y; uint8_t b; int8_t w; const char *shot; } script[] = {
	{ 100, 320, 240, 0, 0, "ui-perf" },
	/* TG2's fader: press, drag up, release */
	{ 102, 107, 300, 1, 0, 0 }, { 103, 107, 250, 1, 0, 0 }, { 104, 107, 250, 0, 0, 0 },
	/* the wheel over TG3's pan (3 steps left), over TG1's ch */
	{ 106, 190, 188, 0, -3, 0 }, { 107, 60, 85, 0, 1, 0 },
	/* select TG5 (its header) */
	{ 109, 340, 34, 1, 0, 0 }, { 110, 340, 34, 0, 0, "ui-perf-tg5" },
	/* Load: the dialog, then Cancel */
	{ 112, 440, 456, 1, 0, 0 }, { 113, 440, 456, 0, 0, 0 }, { 115, 300, 200, 0, 0, "ui-load" },
	{ 117, 536, 384, 1, 0, 0 }, { 118, 536, 384, 0, 0, 0 },   /* Cancel (the Load dialog of Ф6-2) */
	/* the VOICE and LIBRARY tabs */
	{ 122, 230, 12, 1, 0, 0 }, { 123, 230, 12, 0, 0, 0 }, { 126, 320, 240, 0, 0, "ui-voice" },
	{ 128, 300, 12, 1, 0, 0 }, { 129, 300, 12, 0, 0, 0 }, { 132, 320, 240, 0, 0, "ui-library" },
	/* LIBRARY: voice 5 selected, dragged onto slot 8 (a move), copied; voice 1, paste; Save as (the dialog), OK */
	{ 140, 250, 123, 1, 0, 0 }, { 141, 250, 123, 0, 0, 0 },
	{ 143, 250, 123, 1, 0, 0 }, { 144, 250, 171, 1, 0, 0 }, { 145, 250, 171, 0, 0, 0 }, { 147, 600, 400, 0, 0, "ui-lib-moved" },
	{ 149, 530, 103, 1, 0, 0 }, { 150, 530, 103, 0, 0, 0 },
	{ 152, 250, 59, 1, 0, 0 }, { 153, 250, 59, 0, 0, 0 },
	{ 155, 600, 103, 1, 0, 0 }, { 156, 600, 103, 0, 0, 0 }, { 158, 600, 400, 0, 0, "ui-lib-pasted" },
	{ 160, 566, 221, 1, 0, 0 }, { 161, 566, 221, 0, 0, 0 }, { 163, 600, 400, 0, 0, "ui-lib-saveas" },
	{ 165, 346, 261, 1, 0, 0 }, { 166, 346, 261, 0, 0, 0 }, { 169, 600, 400, 0, 0, "ui-lib-saved" },
	{ 172, 120, 12, 1, 0, 0 }, { 173, 120, 12, 0, 0, 0 }, { 176, 320, 240, 0, 0, "ui-perf-end" },
	/* VOICE of TG2 (its header first), OP6 selected; the algorithm + 1 (the wheel); a drag of OP6's point 2 */
	{ 177, 100, 34, 1, 0, 0 }, { 178, 100, 34, 0, 0, 0 },
	{ 179, 230, 12, 1, 0, 0 }, { 180, 230, 12, 0, 0, 0 },
	{ 182, 210, 194, 1, 0, 0 }, { 183, 210, 194, 0, 0, 0 }, { 185, 600, 460, 0, 0, "ui-voice-op6" },
	{ 187, 170, 38, 0, 1, 0 }, { 189, 600, 460, 0, 0, "ui-voice-alg6" },
	/* PERFORMANCE, Save as: the name typed (ui_bench_key), Enter */
	{ 190, 120, 12, 1, 0, 0 }, { 191, 120, 12, 0, 0, 0 },
	{ 193, 590, 459, 1, 0, 0 }, { 194, 590, 459, 0, 0, 0 }, { 202, 600, 300, 0, 0, "ui-saveas-typed" },
};

/* the bench's keys (0x100 + usage: Enter 0x28, Backspace 0x2A, Tab 0x2B) */
int ui_bench_key(uint32_t frame)
{
	static const struct { uint16_t f; int k; } keys[] = {
		{ 196, 0x12A }, { 197, 0x12A }, { 198, 0x12A }, { 199, 0x12A }, { 200, 0x12A }, { 201, 'X' }, { 203, 0x128 },
		{ 206, 0x12B }, { 208, '3' },
	};
	for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; i++) if (keys[i].f == frame) return keys[i].k;
	return 0;
}

void ui_bench_input(uint32_t frame, kg_mouse_t *m)
{
	static kg_mouse_t cur = { 320, 240, 0, 0 };
	static const char *shot;
	if (shot) { kg_shot(shot); shot = 0; }   /* a frame after its input: drawn */
	cur.wheel = 0;
	for (unsigned i = 0; i < sizeof script / sizeof script[0]; i++)
		if (script[i].f == frame) { cur.x = script[i].x; cur.y = script[i].y; cur.buttons = script[i].b; cur.wheel = script[i].w; shot = script[i].shot; }
	if (frame >= 100) *m = cur;
}
