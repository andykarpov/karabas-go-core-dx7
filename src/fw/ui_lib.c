/* ui_lib.c - the LIBRARY screen (docs/sketches/f4-library.png): the voice banks on the SD (MiniDexed's
   /sysex/voice/NNNNNN_name.syx; else /dx7 or the root) and the MIDI bulk dump; a bank's 32 voices; a voice or the
   bank to a TG, copy / paste, drag a voice onto a slot (move; with Ctrl: copy), save / save as / new / delete,
   send to the PC (USB MIDI). The screen keeps its own copy of the bank: browsing changes no TG.
   Part of karabas-go-core-dx7 (GPL-3). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "ui_screens.h"
#include "dx7_app.h"

static uint8_t data[4104];
static int lb = -2;                  /* the bank shown (-1: a new one, not saved) */
static int ok, mod, lv, lfirst, lsel, pend_b, drag_from = -1;
static int target;                   /* the TG voices go to */
static char names[32][11];
static uint8_t clip[156];
static int clip_ok;
static char clip_from[24], clip_name[11];

static void unpack(int v, uint8_t p[156]) { if (dx7_bank_unpack(data, 4104, v, p) < 0) memcpy(p, dx7_init_voice, 156); }

static void names_make(void)
{
	for (int v = 0; v < 32; v++) {
		uint8_t p[156];
		unpack(v, p);
		ui_name(p, names[v]);
	}
}

static void open_bank(int b)
{
	lb = b; mod = 0;
	ok = b >= 0 && bank_read(b, data) == 0;
	if (!ok) memset(data, 0, sizeof data);
	names_make();
}

static void new_bank(void)
{
	memset(data, 0, sizeof data);
	data[0] = 0xF0; data[1] = 0x43; data[3] = 0x09; data[4] = 0x20; data[4103] = 0xF7;
	for (int v = 0; v < 32; v++) dx7_voice_pack(dx7_init_voice, data + 6 + v * 128);
	lb = -1; ok = 1; mod = 1; lv = 0;
	names_make();
}

static const char *bank_item(int i) { return ui_bank_short(i); }
static const char *fmt_tg(int v) { static char b[8]; snprintf(b, sizeof b, "TG%d", v); return b; }

void lib_paint(void)
{
	gfx_text(8, 30, "BANKS", C_ACCENT, -1, FONT_B);
	gfx_text(56, 32, nb ? bdir : "-", C_DIM, -1, FONT_S);
	for (int c = 0; c < 2; c++) { gfx_fill(172 + c * 160, 50, 156, 16 * 16 + 2, C_INSET); gfx_rect(172 + c * 160, 50, 156, 16 * 16 + 2, C_FRAME); }
	gfx_fill(172, 316, 316, 40, C_BG); gfx_rect(172, 316, 316, 40, C_FRAME);
	gfx_text(180, 320, "copied", C_DIM, -1, FONT_S);
	gfx_text(180, 338, "file", C_DIM, -1, FONT_S);
	gfx_text(172, 366, "drag a voice onto a slot: move; with Ctrl: copy", C_DIM, -1, FONT_S);
	gfx_text(496, 30, "VOICE", C_ACCENT, -1, FONT_B);
	gfx_text(496, 52, "to", C_DIM, -1, FONT_S);
	gfx_text(496, 146, "BANK", C_ACCENT, -1, FONT_B);
	gfx_text(496, 312, "delete: asks first", C_DIM, -1, FONT_S);
}

static void bank_switch(void) { open_bank(pend_b); }
static void do_delete(void)
{
	if (bank_delete(lb) == 0) { banks_rescan(); open_bank(nb ? 0 : -1); lsel = 0; }
}

static void save_as(const char *name)
{
	int num = 1;
	for (int i = 0; i < nb; i++) if (bnum[i] >= num) num = bnum[i] + 1;
	char file[64], nm[40];
	int k = 0;
	for (const char *c = name; *c && k < 32; c++)
		if (*c == ' ') nm[k++] = '_';
		else if (*c > 32 && *c < 127 && !strchr("/\\:*?\"<>|.", *c)) nm[k++] = *c;
	nm[k] = 0;
	if (!k) strcpy(nm, "bank");
	if (nb && bnum[0] < 0) snprintf(file, sizeof file, "%s.syx", nm);   /* /dx7: no numbers */
	else snprintf(file, sizeof file, "%06d_%s.syx", num, nm);
	if (bank_write(file, data)) return;
	banks_rescan();
	for (int i = 0; i < nb; i++) if (!strcmp(bname[i], file)) { lb = i; lsel = i; }
	mod = 0;
}

/* voice k onto slot j: move (the ones between shift) or copy */
static void drop(int k, int j, int copy)
{
	uint8_t t[128];
	uint8_t *d = data + 6;
	memcpy(t, d + k * 128, 128);
	if (!copy) {
		if (k < j) memmove(d + k * 128, d + (k + 1) * 128, (size_t)(j - k) * 128);
		else memmove(d + (j + 1) * 128, d + j * 128, (size_t)(k - j) * 128);
	}
	memcpy(d + j * 128, t, 128);
	mod = 1; lv = j;
	names_make();
	snprintf(status, sizeof status, "%s %d -> %d", copy ? "copied" : "moved", k + 1, j + 1);
}

static int slot_at(int mx, int my)
{
	if (my < 51 || my >= 51 + 16 * 16) return -1;
	const int c = mx >= 172 && mx < 328 ? 0 : mx >= 332 && mx < 488 ? 1 : -1;
	return c < 0 ? -1 : c * 16 + (my - 51) / 16;
}

static void to_tg(int k)
{
	uint8_t p[156];
	unpack(k, p);
	if (lb >= 0 && !mod) app_voice(target, lb, k); else app_patch(target, p);   /* not saved: the voice itself */
	snprintf(status, sizeof status, "TG%d: %s", target + 1, names[k]);
}

/* the screen is entered for TG t: its bank and voice (unless the bank shown has changes) */
void lib_enter(int t)
{
	target = t;
	if (mod) return;
	const int b = sel[t].b;
	open_bank(b >= 0 && b <= nb && (b < nb || app_midi_bank()) ? b : nb ? 0 : -1);
	lsel = lb < 0 ? 0 : lb; lv = sel[t].v;
	if (lsel < lfirst || lsel >= lfirst + 22) lfirst = lsel > 10 ? lsel - 10 : 0;
}

void lib_run(void)
{
	if (lb == -2) lib_enter(cur_tg);
	if (lb >= 0) lsel = lb;   /* a switch refused (the changes kept): the list shows the bank again */
	ui.bg = C_PANEL;
	/* the banks (and the MIDI bulk dump, last) */
	const int n = nb + (app_midi_bank() ? 1 : 0);
	int s = lsel;
	const int r = ui_list(500, 4, 50, 160, 22, n, bank_item, &s, &lfirst, 0);
	if (r && s != lb) {
		lsel = s;
		if (mod) { pend_b = s; ui_confirm("Drop the changes?", bank_switch); return; }
		open_bank(s);
	}
	char b[64];
	snprintf(b, sizeof b, "%d banks", nb);
	ui_text(530, 8, 410, 120, b, C_DIM, FONT_S);

	/* the bank's voices */
	snprintf(b, sizeof b, "%s%s", lb < 0 ? "new" : ui_bank_short(lb), mod ? " *" : "");
	ui_text(531, 172, 30, 96, b, C_ACCENT, FONT_B);
	snprintf(b, sizeof b, "32 voices   double click: to TG%d", target + 1);
	ui_text(532, 270, 32, 216, ok ? b : "not a bank", C_DIM, FONT_S);
	const int over = slot_at(ui.mx, ui.my);
	for (int k = 0; k < 32; k++) {
		const int x = 172 + (k / 16) * 160, y = 51 + (k % 16) * 16;
		const int st = ui_area(550 + k, x + 1, y, 154, 16, !ok);
		if (ui_pressed(550 + k)) {
			if (ui.dbl && lv == k) to_tg(k);
			lv = k; drag_from = k;
		}
		const int look = k == lv ? 2 : (st == ST_H || (drag_from >= 0 && over == k)) ? 1 : 0;
		if (ui_changed(550 + k, ui_hashs(ui_hashi(0, look), names[k]))) {
			gfx_fill(x + 1, y, 154, 16, look == 2 ? C_ACC_DK : look == 1 ? C_HOVER : C_INSET);
			snprintf(b, sizeof b, "%02d ", k + 1);
			gfx_text(gfx_text(x + 4, y, b, look == 2 ? C_TEXT : C_DIM, -1, FONT_N), y, names[k], C_TEXT, -1, FONT_N);
		}
	}
	if (drag_from >= 0) {   /* a drag: released over another slot = a drop */
		if (over >= 0 && over != drag_from) ui_cursor(CUR_DRAG);
		if (!(ui.btn & 1)) {
			if (over >= 0 && over != drag_from) drop(drag_from, over, ui.ctrl);
			drag_from = -1;
		}
	}

	/* the copy buffer, the file */
	ui.bg = C_BG;
	ui_text(533, 228, 318, 84, clip_ok ? clip_name : "-", C_TEXT, FONT_N);
	ui_text(534, 312, 320, 170, clip_ok ? clip_from : "", C_DIM, FONT_S);
	if (lb >= 0 && lb < nb) { const char *f = strrchr(bname[lb], '/'); snprintf(b, sizeof b, "%s  4104 bytes", f ? f + 1 : bname[lb]); }
	else snprintf(b, sizeof b, lb < 0 ? "not saved" : "the MIDI bulk dump");
	ui_text(535, 228, 338, 254, b, C_DIM, FONT_S);

	/* the actions */
	ui.bg = C_PANEL;
	int t1 = target + 1;
	if (ui_num(600, 516, 50, 40, &t1, 1, NTG, fmt_tg, FONT_S, 0)) target = t1 - 1;
	uint8_t p[156];
	unpack(lv, p);
	const int ch = app_channel_of(target), file = lb >= 0 && lb < nb;
	if (ui_button(601, 496, 72, 140, "Load to TG", !ok)) to_tg(lv);
	if (ui_button(602, 496, 94, 68, "Copy", !ok)) {
		memcpy(clip, p, 156); clip_ok = 1; ui_name(p, clip_name);
		snprintf(clip_from, sizeof clip_from, "(%.12s %02d)", lb < 0 ? "new" : ui_bank_short(lb), lv + 1);
	}
	if (ui_button(603, 568, 94, 68, "Paste", !ok || !clip_ok)) { dx7_voice_pack(clip, data + 6 + lv * 128); mod = 1; names_make(); }
	if (ui_button(604, 496, 116, 140, "Send USB", !ok)) send_patch(p, ch);
	if (ui_button(605, 496, 168, 140, "Bank to TG", !ok || !file || mod)) {
		app_voice(target, lb, sel[target].v);
		snprintf(status, sizeof status, "TG%d: bank %s", target + 1, ui_bank_short(lb));
	}
	if (ui_button(606, 496, 190, 140, "Save", !ok || !mod)) {
		if (file) {
			char f[64];
			snprintf(f, sizeof f, "%s", bname[lb]);
			if (bank_write(f, data) == 0) { mod = 0; banks_rescan(); for (int i = 0; i < nb; i++) if (!strcmp(bname[i], f)) lb = lsel = i; }
		} else ui_ask_name("Save bank as", "my bank", save_as);
	}
	if (ui_button(607, 496, 212, 140, "Save as", !ok)) ui_ask_name("Save bank as", lb >= 0 ? ui_bank_short(lb) : "my bank", save_as);
	if (ui_button(608, 496, 234, 140, "New (32 INIT)", 0)) { if (mod) ui_confirm("Drop the changes?", new_bank); else new_bank(); }
	if (ui_button(609, 496, 256, 140, "Send USB", !ok)) send_bank_data(data, ch);
	if (ui_button(610, 496, 288, 140, "Delete", !file)) {
		static char q[48];
		snprintf(q, sizeof q, "Delete %.24s?", ui_bank_short(lb));
		ui_confirm(q, do_delete);
	}
}
