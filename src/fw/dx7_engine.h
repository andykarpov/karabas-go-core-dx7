/* The DX7 engine window (src/rtl/dx7_engine.v; the ISS runs the model dx7_emodel.c): 0x80001000..0x80002FFF.
   Ф1: the tick (an interrupt every TICK samples of 48 kHz) and a test tone; Ф2: the FM engine (below). */
#pragma once
#include <stdint.h>

#define DX7E_CTRL_OFS  0x1000u   /* W: bit 0 run (the tick and its interrupt), bit 1 the test tone */
#define DX7E_TICK_OFS  0x1004u   /* W: samples per tick, 1..65535 (default 64) */
#define DX7E_ACK_OFS   0x1008u   /* W: the interrupt of the last tick is taken */
#define DX7E_LATE_OFS  0x100Cu   /* R: ticks that came while the one before was not acked */
#define DX7E_SMP_OFS   0x1010u   /* R: 48 kHz strobes since reset */
#define DX7E_STAT_OFS  0x1014u   /* R: bit 0 the interrupt, bit 2 run */
#define DX7E_CADR_OFS  0x1020u   /* W: the command address of the next CMD_DATA (14 bits) */
#define DX7E_CDAT_OFS  0x1024u   /* W: push {command address, data} into the queue; the address + 1 */
#define DX7E_CFREE_OFS 0x1028u   /* R: free entries of the queue (512); W: any: push the commit marker */
#define DX7E_MIX_OFS   0x102Cu   /* W: bits 2..0 the mix shift (the voice sum >> shift, default 3) */
#define DX7E_FMST_OFS  0x1030u   /* R: bits 31..16 passes that waited for the queue (late), 15..0 pushes lost (queue full) */
#define DX7E_RVB_OFS   0x1034u   /* W: bit 0 the reverb on (taken at a block of 32); R: blocks it did not finish in time */
#define DX7E_RVP_OFS   0x1038u   /* W: bits 14..0 the combs' feedback, 30..16 their damp1 (Q15, < 1; Freeverb's
                                    feedback = room * 0.28 + 0.7, damp1 = damp * 0.4) */
#define DX7E_RVW_OFS   0x103Cu   /* W: the wet gain (Q15, 16 bits); the wet is added to the mix 64 samples after */
#define DX7E_PLAY_OFS  0x1040u   /* R 0x1040..0x104C: voices 32 w .. 32 w + 31 playing (Dexed's Dx7Note::isPlaying: a
                                    carrier (OUT_BUS_ADD) whose envelope is not done or has L4 > 0), the last pass */
#define DX7E_PEAK_OFS  0x1050u   /* R 0x1050..0x105C: TG 2 w in bits 15..0, 2 w + 1 in 31..16: the peak of its level
                                    (max |left|, |right| of its voices' sum after the gains, >> the mix shift; 0xFFFF
                                    over); W 0x1050: the peaks from now (Ф4 the meters) */
#define DX7E_WIN       0x2000u

/* Ф2 FM engine (src/sim/engine/dx7_eng.c is its model, src/rtl/dx7_fm.v the RTL; docs/PLAN.md «Устройство RTL-
   движка»): 128 voices x 6 operators, slot = op * 128 + voice (op 0 = DX7 op6). Every CPU write goes through the
   command queue {address, data}; the engine applies, after the pass of a sample, the batches whose commit marker
   was in the queue at the end of that pass: so a batch acts from a sample boundary, whole. Command addresses: */
#define DX7C_SLOT(slot, f)   ((uint32_t)(slot) << 2 | (f))          /* 0x0000..0x0BFF */
#define DX7C_RATES    0   /* r0 6..0, r1 13..7, r2 20..14, r3 27..21 (0..99) */
#define DX7C_LEVELS   1   /* the same for the levels */
#define DX7C_MISC     2   /* outlevel 12..0, rate scaling 17..13, AMS 19..18, mode 20 (fixed), op on 21 */
#define DX7C_PITCH    3   /* base pitch: logfreq, Q24 octaves (signed) */
#define DX7C_VOICE(v, f)     (0x1000u | (uint32_t)(v) << 2 | (f))  /* 0x1000..0x11FF */
#define DX7C_VCFG     0   /* algorithm 4..0, feedback shift 9..5 (8 - feedback, 16 off), TG 12..10 */
#define DX7C_PENV     1   /* the pitch EG of the voice: logfreq offset (signed) */
#define DX7C_TG(t, f)        (0x1800u | (uint32_t)(t) << 3 | (f))  /* 0x1800..0x183F */
#define DX7C_PBASE    0   /* pitch bend + master tune: logfreq offset of every operator (signed) */
#define DX7C_LFOP     1   /* the LFO pitch term (ratio operators only, signed) */
#define DX7C_PT1      2   /* pt of AMS 1..3: Dexed's (uint32)exp(sensamp / 262144 * 0.07 + 12.2), 25 bits */
#define DX7C_GL       5   /* Ф3 the mix: gain of the left channel, 17 bits unsigned, 32768 = 1 (the reset value) */
#define DX7C_GR       6   /*   the right channel (32768 at reset) */
#define DX7C_GS       7   /*   the reverb send (0 at reset); per voice (int16 * gain) >> 15, summed, >> mix shift */
#define DX7_GAIN_1    32768u
/* Ф6-3 the TG filter (src/tools/mkfilt.py; values: dx7_filter.c from MiniDexed's cutoff / resonance): the engine
   filters each TG's mono sum before its gains; the output is a sample later than the voices */
#define DX7C_TF(t, f)        (0x1840u | (uint32_t)(t) << 3 | (f))  /* 0x1840..0x187F */
#define DX7C_TF_LPC   0   /* g / (1 + g), Q.17 */
#define DX7C_TF_R24ML 1   /* R24 / (1 + g), Q2.15 */
#define DX7C_TF_KK    2   /* 1 / (1 + R24 lpc^4), Q.17 */
#define DX7C_TF_COMP  3   /* 1 + 0.45 R24, Q2.15 */
#define DX7C_TF_BYP   4   /* bit 0: bypass (cutoff 99; the reset value 1) */
#define DX7C_KEYON(v)        (0x2000u | (uint32_t)(v))   /* data bit 0: OSC KEY SYNC (phase, gain, feedback to 0) */
#define DX7C_KEYOFF(v)       (0x2080u | (uint32_t)(v))
#define DX7C_COMMIT          0x3FFFu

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
