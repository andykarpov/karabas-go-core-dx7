/* ui.h - the UI toolkit of the DX7 core (Ф4): the widgets of the approved sketches (docs/sketches/f4_common.py,
   the same coordinates, colours and states), immediate mode: a screen calls its widgets every frame; a widget is
   drawn only when what it shows changed (a cache per id: no tearing, little SRAM traffic); the mouse (hover,
   press, drag with capture, the wheel, double click) and the keyboard (a text field with the focus). */
#pragma once
#include <stdint.h>
#include "gfx.h"
#include "kg_plat.h"

/* the palette (f4_common.py PAL) */
enum { C_BG, C_PANEL, C_TEXT, C_DIM, C_ACCENT, C_FRAME, C_OK, C_HOVER, C_INSET, C_ACC_DK, C_HOT, C_FRAME_HI, C_SEL,
       C_OK_DK, C_OFF, C_BLUE, C_N };
enum { ST_N, ST_H, ST_A, ST_D };                 /* normal, hover, active, disabled */
enum { CUR_ARROW, CUR_DRAG, CUR_BUSY, CUR_TEXT };

#define UI_IDS 1024                              /* widget ids 1 .. UI_IDS - 1 (0: none) */
#define UI_DLG 900                               /* ids of a modal dialog: UI_DLG .. UI_IDS - 1 */

typedef struct {
	int mx, my, wheel;
	uint32_t btn, prev;                          /* bit 0 left, 1 right */
	int hot, act, focus;                         /* the id under the mouse (last frame), held (captured), with keys */
	int hot_next;
	int ax, ay, acc;                             /* where the press was; the drag's sum not yet a step */
	int dbl;                                     /* this press is a double click */
	uint32_t last_click_us; int last_click_id;
	int modal;                                   /* a dialog is open: ids below UI_DLG take no input */
	int bg;                                      /* the colour under the widgets drawn now (labels after sliders) */
	int key;                                     /* this frame's key for the focused field (ch, or 0x100 + usage) */
	int key_mods;
	int ctrl;                                    /* Ctrl is held */
	int dirty_all;                               /* the screen was repainted: every widget draws again */
	int cursor;
	int align;                                   /* ui_num's text: 0 / 'r' right, 'c' centre, 'l' left */
} ui_t;
extern ui_t ui;

void ui_init(void);
void ui_frame(const kg_mouse_t *m, int key, int mods);   /* at the start of a frame */
void ui_frame_end(void);                                 /* the cursor's shape and place */
void ui_repaint(void);                                   /* forget the cache: everything draws again */
void ui_forget(int from, int to);                        /* ids from .. to - 1 draw again */
void ui_cursor(int shape);
void ui_busy(void);                                      /* the busy cursor now (before SD work); the next frame ends it */

/* the cache: 1 = draw it (what it shows changed) */
int ui_changed(int id, uint32_t key);
uint32_t ui_hash(uint32_t h, const void *p, int n);
uint32_t ui_hashs(uint32_t h, const char *s);
static inline uint32_t ui_hashi(uint32_t h, int v) { return ui_hash(h, &v, 4); }

/* input of a rectangle: its state (ST_N / ST_H / ST_A) */
int ui_area(int id, int x, int y, int w, int h, int dis);
int ui_pressed(int id);                         /* pressed this frame on id */
int ui_clicked(int id);                         /* released on id (pressed on it) */
int ui_wheel_of(int id);                        /* the wheel's steps over id (up = +) */

/* the widgets (drawing as the sketch); a value widget returns 1 when the value changed */
void ui_text(int id, int x, int y, int w, const char *s, int fg, int font);   /* a changing text, cleared to ui.bg */
void ui_rtext(int id, int x, int y, int w, const char *s, int fg, int font);  /* right aligned in w */
void ui_field_draw(int x, int y, int w, const char *s, int st, int font, int align);
int ui_num(int id, int x, int y, int w, int *v, int lo, int hi, const char *(*fmt)(int), int font, int dis);
int ui_slider(int id, int x, int y, int w, int h, int *v, int lo, int hi, const char *(*fmt)(int), int center, int dis);
int ui_fader(int id, int x, int y, int w, int h, int *v, int lo, int hi, int dis);
int ui_button(int id, int x, int y, int w, const char *s, int dis);
int ui_check(int id, int x, int y, const char *s, int *on, int dis);
int ui_box(int id, int x, int y, int *on, int dis);                 /* a check box without a label */
int ui_edit(int id, int x, int y, int w, char *buf, int len);       /* 1 changed, 2 Enter */
void ui_dot(int id, int x, int y, int on);
void ui_meter_v(int id, int x, int y, int n, int lit, int seg, int gap, int w);
void ui_meter_h(int id, int x, int y, int n, int lit, int seg, int gap, int h);
int ui_tabs(int id, int x, int y, const char *const *names, int n, int *cur);
/* a list: rows of 16 px, a scroll bar of 10; returns 1 click, 2 double click (on *sel) */
int ui_list(int id, int x, int y, int w, int rows, int n, const char *(*item)(int), int *sel, int *first, int num);
void ui_panel(int x, int y, int w, int h, const char *title);
void ui_tri_down(int x, int y, int n, int c);

/* the formats of numbers (a static buffer each) */
const char *ui_fmt_d(int v);
const char *ui_fmt_sgn(int v);
const char *ui_fmt_note(int v);        /* Yamaha: MIDI 60 = C3 */
const char *ui_fmt_pan(int v);         /* 0..127: L64 .. C .. R63 */
