/* Drawing into the picture: 8 bits a pixel (a palette index) through the frame window of dx7_sram (a 32-bit store
   a pixel, the index in bits 31..24). */
#pragma once
#include <stdint.h>
#define SCR_W 632
#define SCR_H 400
enum { FONT_N = 0, FONT_B = 1, FONT_S = 2 };   /* Terminus 8x16, 8x16 bold, 6x12 */
void gfx_fill(int x, int y, int w, int h, uint8_t c);
void gfx_hline(int x, int y, int w, uint8_t c);
void gfx_vline(int x, int y, int h, uint8_t c);
void gfx_rect(int x, int y, int w, int h, uint8_t c);
int gfx_text(int x, int y, const char *s, uint8_t fg, int bg, int font);   /* bg < 0: transparent; returns the end x */
int gfx_font_h(int font);
