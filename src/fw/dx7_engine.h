/* The DX7 engine window (src/rtl/dx7_engine.v; the ISS runs the model dx7_emodel.c): 0x80001000..0x80002FFF.
   Ф1: the tick (an interrupt every TICK samples of 48 kHz) and a test tone; the FM engine of Ф2 adds to this. */
#pragma once
#include <stdint.h>

#define DX7E_CTRL_OFS  0x1000u   /* W: bit 0 run (the tick and its interrupt), bit 1 the test tone */
#define DX7E_TICK_OFS  0x1004u   /* W: samples per tick, 1..65535 (default 64) */
#define DX7E_ACK_OFS   0x1008u   /* W: the interrupt of the last tick is taken */
#define DX7E_LATE_OFS  0x100Cu   /* R: ticks that came while the one before was not acked */
#define DX7E_SMP_OFS   0x1010u   /* R: 48 kHz strobes since reset */
#define DX7E_STAT_OFS  0x1014u   /* R: bit 0 the interrupt, bit 2 run */
#define DX7E_WIN       0x2000u

#define DX7E_RUN  1u
#define DX7E_TONE 2u

#ifdef KG_RV32
#define DX7E(o) (*(volatile uint32_t *)(0x80001000u + (o)))
#endif

/* the model (dx7_emodel.c) for the ISS: one strobe per 48 kHz sample */
#ifdef __cplusplus
extern "C" {
#endif
void dx7e_strobe(void);
uint32_t dx7e_read(uint32_t ofs);
void dx7e_write(uint32_t ofs, uint32_t v);
int dx7e_irq(void);
uint32_t dx7e_to_irq(void);          /* strobes until the interrupt rises: 0 = up now, ~0 = never (not running) */
void dx7e_wav(const char *path);     /* the output as 16-bit stereo WAV (closed by dx7e_report) */
void dx7e_report(void);
#ifdef __cplusplus
}
#endif
