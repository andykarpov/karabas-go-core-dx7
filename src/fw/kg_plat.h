/* The rv32 platform of the DX7 core: the board (src/rtl/dx7_soc.v) and the ISS (src/sim/iss.cpp) have one MMIO map
   (mmio.h), so one dx7.bin runs on both. */
#pragma once
#include <stdint.h>
#include <stddef.h>

uint64_t kg_time_us(void);            /* monotonic microseconds (ISS: modelled time) */
void kg_idle_us(uint32_t us);         /* sleep: time passes, the CPU is idle */
void kg_vsync(void);                  /* wait for the end of the next picture (60 Hz) */
void kg_shot(const char *name);       /* the ISS saves the picture as name.ppm (board: nothing) */
void kg_mark(uint32_t id);            /* measurement mark: the ISS prints its counters since the last mark */
void kg_exit(int code);
size_t kg_heap_used(void);
int kg_bench(void);                   /* 1: running in the ISS / Verilator with the bench file table */
void kg_con(const char *s);           /* text to the console (USB serial port 0 / the ISS stdout) */

/* the input of the board (kg_board.c): call kg_input_poll once a frame */
enum { KG_KEY_DOWN = 1, KG_KEY_UP = 2, KG_KEY_REPEAT = 3 };
typedef struct { uint8_t type, usage, mods; char ch; } kg_key_t;   /* usage = USB HID usage; ch = US layout, 0 none */
typedef struct { int x, y, wheel; uint32_t buttons; } kg_mouse_t;  /* buttons: bit 0 left, 1 right, 2 middle */
void kg_input_poll(void);
int kg_key_get(kg_key_t *k);          /* the next key event (1) or none (0) */
const kg_mouse_t *kg_mouse(void);     /* the state after the last poll; wheel = the sum since that poll */
void kg_mouse_bounds(int w, int h);
int kg_midi_in(void);                 /* the next byte of the USB MIDI input or -1 */
void kg_midi_drain(void);             /* the SoC fifo into the ring of kg_midi_in (the tick interrupt calls it) */
uint32_t kg_midi_lost(void);          /* bytes lost: the ring was full */
enum { KG_MIDI_DIN = 1, KG_MIDI_USB = 2 };
void kg_midi_out(uint8_t b, unsigned to);   /* a byte to the DIN out and / or USB MIDI (rings: never waits) */
void kg_midi_pump(void);              /* the out rings into the SoC (the tick interrupt calls it) */
uint32_t kg_midi_out_lost(void);      /* bytes lost: an out ring was full */

/* the hardware cursor: 32 x 32, 2 bits a pixel (0 transparent, 1 black, 2 white, 3 inverse), hot spot */
void kg_cursor_image(const uint32_t bits[64]);
void kg_cursor_at(int x, int y, int shown);
void kg_palette(int i, uint32_t rgb);

/* the engine tick (kg_trap.c calls it on the external interrupt) */
void kg_audio_irq(void);

/* the progress of long file operations (syscalls.c calls them; a UI window later) */
void kg_busy_open(int id, const char *path, int writing, uint32_t size);
void kg_busy_step(int id, uint32_t pos);
void kg_busy_close(int id);
