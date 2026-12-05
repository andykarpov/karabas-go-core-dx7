/* ui_screens.h - the screens of the DX7 core (Ф4, docs/sketches/f4-*.png): the top bar and its tabs, PERFORMANCE
   (ui_perf.c), VOICE (ui_voice.c), LIBRARY (ui_lib.c), the dialogs; the bench's mouse script. */
#pragma once
#include <stdint.h>
#include "kg_plat.h"

enum { SCR_PERF, SCR_VOICE, SCR_LIB };
extern int ui_scr;

void ui_start(void);
void ui_run(void);                                   /* a frame: input, then what changed is drawn */
void ui_bench_input(uint32_t frame, kg_mouse_t *m);  /* the bench: the mouse of frame */
int ui_bench_key(uint32_t frame);                    /* the bench: a key of frame (0 none) */
#define UI_BENCH_END 230

void ui_goto(int scr);                               /* another screen (or the same: repainted) */
void ui_want_repaint(void);                          /* the screen again, whole (at the next frame) */
const char *ui_bank_short(int b);                    /* "000001_rom1a.syx" -> "rom1a" */
void ui_name(const uint8_t *patch, char out[11]);    /* the voice name, spaces squeezed */

/* the dialogs: one at a time, over the screen */
enum { DLG_NONE, DLG_LOAD_PERF, DLG_CONFIRM, DLG_NAME };
void ui_dialog(int kind);
void ui_confirm(const char *text, void (*yes)(void));
void ui_ask_name(const char *title, const char *init, void (*done)(const char *name));

void perf_paint(void);
void perf_run(void);
void perf_select(int t);                             /* TG t selected (its strip marked) */
void voice_paint(void);
void voice_run(void);
void lib_paint(void);
void lib_run(void);
void lib_enter(int t);                               /* LIBRARY for TG t */
