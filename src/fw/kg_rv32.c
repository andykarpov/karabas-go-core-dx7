/* The rv32 platform (kg_plat.h): time, sleep, the picture, the console, the palette and the cursor. The board
   (src/rtl/dx7_soc.v) and the ISS have the same MMIO (mmio.h). */
#include <stdio.h>
#include <unistd.h>
#include "kg_plat.h"
#include "mmio.h"

char *kg_argv[] = { "dx7", 0 };

uint64_t kg_time_us(void)
{   /* LO latches HI: no interrupt between (the tick may read the time too) */
    uint32_t m;
    __asm__ volatile ("csrrci %0, mstatus, 8" : "=r"(m));
    const uint32_t lo = MMIO_US_LO, hi = MMIO_US_HI;
    if (m & 8) __asm__ volatile ("csrsi mstatus, 8");
    return ((uint64_t)hi << 32) | lo;
}
/* IDLE and FRAME_WAIT end early when the engine raises its interrupt (it is taken after the store): loops */
void kg_idle_us(uint32_t us)
{
    const uint64_t end = kg_time_us() + us;
    for (;;) { const uint64_t t = kg_time_us(); if (t >= end) break; MMIO_IDLE = (uint32_t)(end - t); }
}
int kg_usleep(useconds_t us) { kg_idle_us(us); return 0; }
void kg_vsync(void)
{
    const uint32_t f = MMIO_FRAMES;
    do MMIO_FRAME = 1; while (MMIO_FRAMES == f);
}
void kg_shot(const char *name) { MMIO_SHOT = (uint32_t)(uintptr_t)name; }
void kg_mark(uint32_t id) { MMIO_MARK = id; }
void kg_exit(int code) { fflush(stdout); MMIO_EXIT = (uint32_t)code; for (;;) ; }
void kg_con(const char *s) { while (*s) { while (MMIO_STAT & 1) ; MMIO_UART = (uint8_t)*s++; } }

void kg_palette(int i, uint32_t rgb) { MMIO_PAL(i & 255) = rgb & 0xFFFFFF; }
void kg_cursor_image(const uint32_t bits[64]) { for (int i = 0; i < 64; i++) MMIO_CUR(i) = bits[i]; }
void kg_cursor_at(int x, int y, int shown)
{
    MMIO_CURSOR = (shown ? 0x80000000u : 0) | ((uint32_t)(y & 0x7FF) << 16) | ((uint32_t)x & 0x7FF);
}

/* MIDI in: the 64-byte fifo of the SoC is drained into this ring at every engine tick (0.75 kHz) and at every
   read; the mcu waits only 10 ms for room, so a SysEx dump of the PC needs it */
#define MIDI_RING 8192u
static uint8_t midi_ring[MIDI_RING];
static volatile uint32_t midi_w, midi_r, midi_lost;
void kg_midi_drain(void)
{
    for (;;)
    {
        const uint32_t v = MMIO_MIDI_IN;
        if (v == 0xffffffffu) break;
        if (midi_w - midi_r < MIDI_RING) midi_ring[midi_w++ % MIDI_RING] = (uint8_t)v;
        else midi_lost++;
    }
}
int kg_midi_in(void)
{
    uint32_t m;
    __asm__ volatile ("csrrci %0, mstatus, 8" : "=r"(m));
    kg_midi_drain();
    const int b = midi_r == midi_w ? -1 : midi_ring[midi_r++ % MIDI_RING];
    if (m & 8) __asm__ volatile ("csrsi mstatus, 8");
    return b;
}
uint32_t kg_midi_lost(void) { return midi_lost; }

/* MIDI out: two rings, moved into the SoC at every engine tick (kg_midi_pump) and at every write; nothing waits.
   STAT bit 3: the DIN fifo full (a byte = 320 us), bit 4: the mcu port 2 full. The mcu reads port 2 only with a
   firmware that has USB MIDI ("Karabas MIDI"): with an older one the USB ring fills and its bytes are lost. */
#define MOUT_RING 8192u
static uint8_t mout_ring[2][MOUT_RING];
static volatile uint32_t mout_w[2], mout_r[2], mout_lost;
void kg_midi_pump(void)
{
    for (int k = 0; k < 2; k++)
    {
        const uint32_t full = k ? 16u : 8u, bit = k ? 0x200u : 0x100u;
        while (mout_r[k] != mout_w[k] && !(MMIO_STAT & full))
            MMIO_MIDI_OUT = mout_ring[k][mout_r[k]++ % MOUT_RING] | bit;
    }
}
void kg_midi_out(uint8_t b, unsigned to)
{
    uint32_t m;
    __asm__ volatile ("csrrci %0, mstatus, 8" : "=r"(m));
    for (int k = 0; k < 2; k++)
        if (to & (k ? KG_MIDI_USB : KG_MIDI_DIN))
        {
            if (mout_w[k] - mout_r[k] < MOUT_RING) mout_ring[k][mout_w[k]++ % MOUT_RING] = b;
            else mout_lost++;
        }
    kg_midi_pump();
    if (m & 8) __asm__ volatile ("csrsi mstatus, 8");
}
uint32_t kg_midi_out_lost(void) { return mout_lost; }

/* syscalls.c: the progress of long file operations (a UI window later) */
void kg_busy_open(int id, const char *path, int writing, uint32_t size) { (void)id; (void)path; (void)writing; (void)size; }
void kg_busy_step(int id, uint32_t pos) { (void)id; (void)pos; }
void kg_busy_close(int id) { (void)id; }
