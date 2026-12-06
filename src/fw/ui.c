/* ui.c - the UI toolkit of the DX7 core (see ui.h). The drawing follows docs/sketches/f4_common.py 1:1.
   Part of karabas-go-core-dx7 (GPL-3). */
#include <stdio.h>
#include <string.h>
#include "ui.h"

ui_t ui;

static const uint32_t pal[C_N] = { 0x101418, 0x1e252c, 0xd8dee4, 0x7c8894, 0xf0a030, 0x3a4652, 0x60c060, 0x28313a,
                                   0x0c0f12, 0x8a5c1c, 0xe05040, 0x5a6874, 0x2c3742, 0x1f3320, 0x4a545e, 0x5aa0d8 };
static uint32_t cache[UI_IDS];
static int press_edge, release_edge, py, cur_shown = -1, cur_next;

/* ------------------------------------------------------------------ the cursors (2 bits: B black, W white) */
static const char *const cur_img[4][18] = {
	{ "B", "BB", "BWB", "BWWB", "BWWWB", "BWWWWB", "BWWWWWB", "BWWWWWWB", "BWWWWWWWB", "BWWWWWWWWB", "BWWWWWBBBB",
	  "BWWBWWB", "BWB BWWB", "BB  BWWB", "B    BWWB", "     BWWB", "      BB", 0 },
	{ "    B", "   BWB", "  BWWWB", " BWWWWWB", "BBBBWBBBB", "   BWB", "   BWB", "   BWB", "   BWB", "   BWB",
	  "BBBBWBBBB", " BWWWWWB", "  BWWWB", "   BWB", "    B", 0 },
	{ "BBBBBBBBB", "BWWWWWWWB", " BWWWWWB", " BWWWWWB", "  BWWWB", "   BWB", "   BWB", "  BWBWB", " BWWBWWB",
	  " BWBBBWB", "BWBBBBBWB", "BBBBBBBBB", 0 },
	{ "BBB BBB", "   B", "   B", "   B", "   B", "   B", "   B", "   B", "   B", "   B", "   B", "   B", "BBB BBB", 0 },
};
static const int8_t cur_hot[4][2] = { { 0, 0 }, { 4, 7 }, { 4, 6 }, { 3, 6 } };

static void cursor_load(int shape)
{
	uint32_t bits[64];
	memset(bits, 0, sizeof bits);
	for (int y = 0; cur_img[shape][y]; y++)
		for (int x = 0; cur_img[shape][y][x]; x++) {
			const char c = cur_img[shape][y][x];
			const uint32_t v = c == 'B' ? 1 : c == 'W' ? 2 : 0;
			bits[2 * y + x / 16] |= v << (2 * (x % 16));
		}
	kg_cursor_image(bits);
}

void ui_cursor(int shape) { cur_next = shape; }
void ui_busy(void) { if (cur_shown != CUR_BUSY) { cursor_load(CUR_BUSY); cur_shown = CUR_BUSY; } }

void ui_init(void)
{
	for (int i = 0; i < C_N; i++) kg_palette(i, pal[i]);
	memset(&ui, 0, sizeof ui);
	ui.bg = C_PANEL;
	cursor_load(CUR_ARROW); cur_shown = CUR_ARROW;
	kg_mouse_bounds(SCR_W, SCR_H);
}

void ui_repaint(void) { memset(cache, 0, sizeof cache); }
void ui_forget(int from, int to) { for (int i = from; i < to && i < UI_IDS; i++) cache[i] = 0; }

void ui_frame(const kg_mouse_t *m, int key, int mods)
{
	py = ui.my;
	ui.mx = m->x; ui.my = m->y; ui.wheel = m->wheel;
	ui.prev = ui.btn; ui.btn = m->buttons;
	press_edge = (ui.btn & 1) && !(ui.prev & 1);
	release_edge = !(ui.btn & 1) && (ui.prev & 1);
	ui.key = key; ui.key_mods = mods;
	ui.ctrl = (mods & 0x11) != 0;   /* HID modifiers: left / right Ctrl */
	ui.dbl = 0;
	cur_next = CUR_ARROW;
	if (ui.act && !(ui.btn & 1) && !release_edge) ui.act = 0;
}

void ui_frame_end(void)
{
	if (press_edge && !ui.act) ui.focus = 0;   /* a click on nothing: the text field lets the keys go */
	if (release_edge) ui.act = 0;
	if (ui.act) cur_next = cur_next == CUR_ARROW ? CUR_DRAG : cur_next;
	if (cur_next != cur_shown) { cursor_load(cur_next); cur_shown = cur_next; }
	kg_cursor_at(ui.mx - cur_hot[cur_shown][0], ui.my - cur_hot[cur_shown][1], 1);
}

uint32_t ui_hash(uint32_t h, const void *p, int n)
{
	const uint8_t *b = p;
	if (!h) h = 2166136261u;
	for (int i = 0; i < n; i++) { h ^= b[i]; h *= 16777619u; }
	return h;
}
uint32_t ui_hashs(uint32_t h, const char *s) { return ui_hash(h, s, (int)strlen(s) + 1); }

int ui_changed(int id, uint32_t key)
{
	key |= 1;
	if (id <= 0 || id >= UI_IDS) return 1;
	if (cache[id] == key) return 0;
	cache[id] = key;
	return 1;
}

/* ------------------------------------------------------------------ input */
static int inside(int x, int y, int w, int h) { return ui.mx >= x && ui.mx < x + w && ui.my >= y && ui.my < y + h; }

int ui_area(int id, int x, int y, int w, int h, int dis)
{
	if (dis || (ui.modal && id < UI_DLG)) return ui.act == id ? ST_A : ST_N;
	const int in = inside(x, y, w, h);
	if (in && press_edge && !ui.act) {
		const uint32_t now = (uint32_t)kg_time_us();
		ui.dbl = ui.last_click_id == id && now - ui.last_click_us < 400000u;
		ui.last_click_id = id; ui.last_click_us = now;
		ui.act = id; ui.ax = ui.mx; ui.ay = ui.my; ui.acc = 0;
		if (ui.focus && ui.focus != id) ui.focus = 0;
	}
	if (ui.act == id) return ST_A;
	return in && !ui.act ? ST_H : ST_N;
}
int ui_pressed(int id) { return press_edge && ui.act == id; }
int ui_clicked(int id) { return release_edge && ui.act == id && ui.mx >= 0; }
int ui_wheel_of(int id) { (void)id; return ui.wheel; }

/* ------------------------------------------------------------------ the formats */
static char fbuf[4][12];
static int fb_i;
static char *fb(void) { fb_i = (fb_i + 1) & 3; return fbuf[fb_i]; }
const char *ui_fmt_d(int v) { char *b = fb(); snprintf(b, 12, "%d", v); return b; }
const char *ui_fmt_sgn(int v) { char *b = fb(); snprintf(b, 12, v > 0 ? "+%d" : "%d", v); return b; }
const char *ui_fmt_note(int v)
{
	static const char *const nn[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
	char *b = fb(); snprintf(b, 12, "%s%d", nn[v % 12], v / 12 - 2); return b;
}
const char *ui_fmt_pan(int v)
{
	char *b = fb(); const int p = v - 64;
	if (!p) strcpy(b, "C"); else snprintf(b, 12, "%c%d", p < 0 ? 'L' : 'R', p < 0 ? -p : p);
	return b;
}

/* ------------------------------------------------------------------ drawing */
static int tw(const char *s, int font) { return (int)strlen(s) * (font == FONT_S ? 6 : 8); }

void ui_tri_down(int x, int y, int n, int c) { for (int r = 0; r < n; r++) gfx_hline(x + r, y + r, 2 * (n - r) - 1, (uint8_t)c); }

void ui_panel(int x, int y, int w, int h, const char *title)
{
	gfx_fill(x, y, w, h, C_BG); gfx_rect(x, y, w, h, C_FRAME);
	if (title) gfx_text(x + 8, y + 3, title, C_ACCENT, -1, FONT_B);
}

/* s cut to w pixels */
static const char *fit(const char *s, int w, int font)
{
	static char b[96];
	const int max = w / (font == FONT_S ? 6 : 8);
	if ((int)strlen(s) <= max) return s;
	snprintf(b, sizeof b, "%.*s", max < 95 ? max : 95, s);
	return b;
}

void ui_text(int id, int x, int y, int w, const char *s, int fg, int font)
{
	if (!ui_changed(id, ui_hashi(ui_hashs(ui_hashi(0, fg), s), ui.bg))) return;
	gfx_fill(x, y, w, gfx_font_h(font), (uint8_t)ui.bg);
	gfx_text(x, y, fit(s, w, font), (uint8_t)fg, -1, font);
}

void ui_rtext(int id, int x, int y, int w, const char *s, int fg, int font)
{
	if (!ui_changed(id, ui_hashi(ui_hashs(ui_hashi(0, fg), s), ui.bg))) return;
	gfx_fill(x, y, w, gfx_font_h(font), (uint8_t)ui.bg);
	s = fit(s, w, font);
	gfx_text(x + w - tw(s, font), y, s, (uint8_t)fg, -1, font);
}

static const uint8_t st_border[4] = { C_FRAME, C_FRAME_HI, C_ACCENT, C_FRAME };

void ui_field_draw(int x, int y, int w, const char *s, int st, int font, int align)
{
	static const uint8_t fg[4] = { C_TEXT, C_TEXT, C_ACCENT, C_OFF };
	const int h = font == FONT_S ? 14 : 18, fh = gfx_font_h(font);
	gfx_fill(x, y, w, h, C_INSET); gfx_rect(x, y, w, h, st_border[st]);
	const int tx = align == 'r' ? x + w - 3 - tw(s, font) : align == 'l' ? x + 3 : x + (w - tw(s, font)) / 2;
	gfx_text(tx, y + (h - fh) / 2, s, fg[st], -1, font);
}

/* a value: the wheel steps it, a drag up / down (4 px a step) */
int ui_num(int id, int x, int y, int w, int *v, int lo, int hi, const char *(*fmt)(int), int font, int dis)
{
	const int h = font == FONT_S ? 14 : 18;
	const int st = dis ? ST_D : ui_area(id, x, y, w, h, 0);
	const int old = *v;
	if (st == ST_H || st == ST_A) ui_cursor(CUR_DRAG);
	if (st == ST_H && ui.wheel) *v += ui.wheel;
	if (st == ST_A) {
		ui.acc += py - ui.my;
		while (ui.acc >= 4) { (*v)++; ui.acc -= 4; }
		while (ui.acc <= -4) { (*v)--; ui.acc += 4; }
	}
	if (*v < lo) *v = lo;
	if (*v > hi) *v = hi;
	const char *s = fmt ? fmt(*v) : ui_fmt_d(*v);
	if (ui_changed(id, ui_hashi(ui_hashs(ui_hashi(0, st), s), font)))
		ui_field_draw(x, y, w, s, st, font, ui.align ? ui.align : 'r');
	return *v != old;
}

int ui_slider(int id, int x, int y, int w, int h, int *v, int lo, int hi, const char *(*fmt)(int), int center, int dis)
{
	const int st = dis ? ST_D : ui_area(id, x, y, w, h, 0);
	const int old = *v;
	if (st == ST_H || st == ST_A) ui_cursor(CUR_DRAG);
	if (st == ST_H && ui.wheel) *v += ui.wheel;
	if (st == ST_A) *v = lo + ((ui.mx - x - 1) * (hi - lo) + (w - 3) / 2) / (w - 3);
	if (*v < lo) *v = lo;
	if (*v > hi) *v = hi;
	const char *s = fmt ? fmt(*v) : ui_fmt_d(*v);
	if (!ui_changed(id, ui_hashi(ui_hashi(ui_hashs(ui_hashi(0, st), s), *v), ui.bg))) return *v != old;
	static const uint8_t fillc[4] = { C_ACC_DK, C_ACC_DK, C_ACCENT, C_OFF }, edge[4] = { C_ACCENT, C_ACCENT, C_TEXT, C_DIM },
	                     fg[4] = { C_TEXT, C_TEXT, C_ACCENT, C_OFF };
	gfx_fill(x, y, w, h, C_INSET); gfx_rect(x, y, w, h, st_border[st]);
	const int iw = w - 2, vv = *v - lo, vm = hi - lo;
	if (center) {
		const int mid = x + 1 + iw / 2, p = x + 1 + (iw - 1) * vv / vm;
		const int a = mid < p ? mid : p, b = mid < p ? p : mid;
		gfx_fill(a, y + 1, b - a + 1, h - 2, fillc[st]);
		gfx_vline(mid, y + 1, h - 2, C_DIM);
		gfx_vline(p, y + 1, h - 2, edge[st]);
	} else {
		const int p = (iw - 1) * vv / vm;
		if (p > 0) gfx_fill(x + 1, y + 1, p, h - 2, fillc[st]);
		gfx_vline(x + 1 + p, y + 1, h - 2, edge[st]);
	}
	gfx_fill(x + w + 3, y + (h - 12) / 2, 18, 12, (uint8_t)ui.bg);   /* the number after it: up to 3 characters */
	gfx_text(x + w + 3, y + (h - 12) / 2, s, fg[st], -1, FONT_S);
	return *v != old;
}

int ui_fader(int id, int x, int y, int w, int h, int *v, int lo, int hi, int dis)
{
	const int st = dis ? ST_D : ui_area(id, x, y, w, h, 0);
	const int old = *v;
	if (st == ST_H || st == ST_A) ui_cursor(CUR_DRAG);
	if (st == ST_H && ui.wheel) *v += ui.wheel;
	if (st == ST_A) *v = lo + ((y + h - 2 - ui.my) * (hi - lo) + (h - 2) / 2) / (h - 2);
	if (*v < lo) *v = lo;
	if (*v > hi) *v = hi;
	if (!ui_changed(id, ui_hashi(ui_hashi(0, st), *v))) return *v != old;
	static const uint8_t fillc[4] = { C_ACC_DK, C_ACC_DK, C_ACCENT, C_OFF };
	gfx_fill(x, y, w, h, C_INSET); gfx_rect(x, y, w, h, st_border[st]);
	const int p = (h - 2) * (*v - lo) / (hi - lo);
	gfx_fill(x + 1, y + h - 1 - p, w - 2, p, fillc[st]);
	gfx_hline(x + 1, y + h - 1 - p, w - 2, st == ST_A ? C_TEXT : C_ACCENT);
	return *v != old;
}

int ui_button(int id, int x, int y, int w, const char *s, int dis)
{
	const int st = dis ? ST_D : ui_area(id, x, y, w, 18, 0);
	/* pressed and still over it: the accent; pressed and moved away: hover look */
	const int look = st == ST_A ? (inside(x, y, w, 18) ? ST_A : ST_H) : st;
	if (ui_changed(id, ui_hashs(ui_hashi(0, look), s))) {
		static const uint8_t bgc[4] = { C_FRAME, C_FRAME_HI, C_ACCENT, C_PANEL }, fg[4] = { C_TEXT, C_TEXT, C_BG, C_OFF };
		gfx_fill(x, y, w, 18, bgc[look]);
		if (look == ST_D) gfx_rect(x, y, w, 18, C_FRAME);
		gfx_text(x + (w - tw(s, FONT_N)) / 2, y + 1, s, fg[look], -1, FONT_N);
	}
	return !dis && ui_clicked(id) && inside(x, y, w, 18);
}

static void box_draw(int x, int y, int on, int st)
{
	static const uint8_t border[4] = { C_FRAME_HI, C_TEXT, C_ACCENT, C_FRAME };
	gfx_fill(x, y + 2, 12, 12, C_INSET); gfx_rect(x, y + 2, 12, 12, border[st]);
	if (on) gfx_fill(x + 3, y + 5, 6, 6, st == ST_D ? C_OFF : C_ACCENT);
}

int ui_check(int id, int x, int y, const char *s, int *on, int dis)
{
	const int w = 16 + tw(s, FONT_N);
	const int st = dis ? ST_D : ui_area(id, x, y, w, 16, 0);
	int ch = 0;
	if (!dis && ui_clicked(id) && inside(x, y, w, 16)) { *on = !*on; ch = 1; }
	if (ui_changed(id, ui_hashi(ui_hashi(0, st), *on))) {
		box_draw(x, y, *on, st);
		gfx_fill(x + 16, y, tw(s, FONT_N), 16, (uint8_t)ui.bg);
		gfx_text(x + 16, y, s, st == ST_D ? C_OFF : C_TEXT, -1, FONT_N);
	}
	return ch;
}

int ui_box(int id, int x, int y, int *on, int dis)
{
	const int st = dis ? ST_D : ui_area(id, x, y, 12, 14, 0);
	int ch = 0;
	if (!dis && ui_clicked(id) && inside(x, y, 12, 14)) { *on = !*on; ch = 1; }
	if (ui_changed(id, ui_hashi(ui_hashi(0, st), *on))) box_draw(x, y - 1, *on, st);
	return ch;
}

int ui_edit(int id, int x, int y, int w, char *buf, int len)
{
	const int st = ui_area(id, x, y, w, 18, 0);
	int r = 0;
	if (st != ST_N || ui.focus == id) ui_cursor(CUR_TEXT);
	if (ui_pressed(id)) ui.focus = id;
	if (ui.focus == id && ui.key) {
		const int n = (int)strlen(buf);
		if (ui.key == 0x100 + 0x2A) { if (n) buf[n - 1] = 0; r = 1; }               /* Backspace */
		else if (ui.key == 0x100 + 0x28 || ui.key == 0x100 + 0x58) { ui.focus = 0; r = 2; }   /* Enter */
		else if (ui.key == 0x100 + 0x29) ui.focus = 0;                            /* Esc */
		else if (ui.key >= 32 && ui.key < 127 && n < len - 1 && ui.key != '/' && ui.key != '\\' && ui.key != ':') {
			buf[n] = (char)ui.key; buf[n + 1] = 0; r = 1;
		}
		ui.key = 0;
	}
	const int f = ui.focus == id;
	if (ui_changed(id, ui_hashi(ui_hashs(ui_hashi(0, f ? ST_A : st), buf), f))) {
		ui_field_draw(x, y, w, buf, f ? ST_A : st == ST_A ? ST_H : st, FONT_N, 'l');
		if (f) gfx_vline(x + 3 + tw(buf, FONT_N), y + 2, 14, C_TEXT);   /* the caret */
	}
	return r;
}

void ui_dot(int id, int x, int y, int on)
{
	if (ui_changed(id, (uint32_t)on * 2)) gfx_fill(x, y, 6, 6, on ? C_OK : C_OK_DK);
}

static uint8_t seg_c(int i, int n, int lit)
{
	if (i < lit) return i == n - 1 ? C_HOT : i >= n - 3 ? C_ACCENT : C_OK;
	return i < n - 3 ? C_OK_DK : C_INSET;
}
void ui_meter_v(int id, int x, int y, int n, int lit, int seg, int gap, int w)
{
	if (!ui_changed(id, (uint32_t)lit * 2)) return;
	for (int i = 0; i < n; i++) gfx_fill(x, y + (n - 1 - i) * (seg + gap), w, seg, seg_c(i, n, lit));
}
void ui_meter_h(int id, int x, int y, int n, int lit, int seg, int gap, int h)
{
	if (!ui_changed(id, (uint32_t)lit * 2)) return;
	for (int i = 0; i < n; i++) gfx_fill(x + i * (seg + gap), y, seg, h, seg_c(i, n, lit));
}

/* the screen switcher (ids id .. id + n - 1) */
int ui_tabs(int id, int x, int y, const char *const *names, int n, int *cur)
{
	int ch = 0;
	for (int i = 0; i < n; i++) {
		const int w = tw(names[i], FONT_B) + 20;
		const int st = ui_area(id + i, x, y, w, 20, 0);
		if (ui_clicked(id + i) && *cur != i) { *cur = i; ch = 1; }
		const int look = i == *cur ? 3 : st == ST_H ? 1 : 0;
		if (ui_changed(id + i, (uint32_t)look * 2 + 2)) {
			if (i == *cur) {
				gfx_fill(x, y, w, 20, C_PANEL); gfx_hline(x, y, w, C_ACCENT); gfx_hline(x, y + 1, w, C_ACCENT);
				gfx_text(x + 10, y + 3, names[i], C_TEXT, -1, FONT_B);
			} else {
				gfx_fill(x, y, w, 2, C_BG);
				gfx_fill(x, y + 2, w, 18, look == 1 ? C_HOVER : C_BG);
				gfx_text(x + 10, y + 3, names[i], look == 1 ? C_TEXT : C_DIM, -1, FONT_B);
			}
		}
		x += w + 2;
	}
	return ch;
}

/* a list (ids id .. id + rows + 1): the rows, its scroll bar; the wheel scrolls it */
int ui_list(int id, int x, int y, int w, int rows, int n, const char *(*item)(int), int *sel, int *first, int num)
{
	const int h = rows * 16 + 2;
	int r = 0;
	const int st = ui_area(id + rows, x, y, w - 10, h, 0);   /* the rows as one area */
	if ((st == ST_H || st == ST_A) && ui.wheel) *first -= ui.wheel;
	const int sb = ui_area(id + rows + 1, x + w - 10, y, 10, h, 0);
	if (sb == ST_A && n > rows) *first = (ui.my - y - 1) * (n - rows) / (h - 2);
	if (*first > n - rows) *first = n - rows;
	if (*first < 0) *first = 0;
	if (ui_pressed(id + rows) && ui.my > y && ui.my < y + h - 1) {
		const int k = *first + (ui.my - y - 1) / 16;
		if (k < n) { r = ui.dbl && *sel == k ? 2 : 1; *sel = k; }
	}
	if (ui_changed(id + rows + 1, ui_hashi(ui_hashi(0, *first), n))) {
		gfx_rect(x, y, w, h, C_FRAME);
		gfx_fill(x + w - 10, y + 1, 9, h - 2, C_BG);
		const int vis = rows < n ? rows : n, th0 = n ? (h - 4) * vis / n : h - 4, th = th0 < 8 ? 8 : th0;
		gfx_fill(x + w - 9, y + 2 + (n > rows ? (h - 4 - th) * *first / (n - rows) : 0), 7, th, C_FRAME_HI);
	}
	const int hov = st == ST_H && ui.my > y && ui.my < y + h - 1 ? *first + (ui.my - y - 1) / 16 : -1;
	for (int i = 0; i < rows; i++) {
		const int k = *first + i, yy = y + 1 + i * 16;
		const char *s = k < n ? item(k) : "";
		const int look = k >= n ? 0 : k == *sel ? 2 : k == hov ? 1 : 0;
		if (!ui_changed(id + i, ui_hashi(ui_hashs(ui_hashi(0, look), s), k))) continue;
		gfx_fill(x + 1, yy, w - 11, 16, look == 2 ? C_ACC_DK : look == 1 ? C_HOVER : C_INSET);
		if (k >= n) continue;
		int tx = x + 4;
		if (num) { char b[8]; snprintf(b, sizeof b, "%02d ", k + 1); tx = gfx_text(tx, yy, b, look == 2 ? C_TEXT : C_DIM, -1, FONT_N); }
		char t[80];
		int max = (w - 14 - (tx - x)) / 8;
		if (max > (int)sizeof t - 1) max = (int)sizeof t - 1;
		strncpy(t, s, (size_t)max); t[max] = 0;
		gfx_text(tx, yy, t, C_TEXT, -1, FONT_N);
	}
	return r;
}
