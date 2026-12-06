/* dx7_eng.h - C model of the whole FM engine (Ф2): 768 slots, the command queue, the mix. The RTL (src/rtl/dx7_fm.v)
   must give the same samples bit for bit on the same command tape (src/sim/tb_fm). The command addresses and
   their fields: src/fw/dx7_engine.h (DX7C_*). The parts: dx7_ops.c, dx7_egs.c, dx7_freq.c (each bit for bit with
   Dexed at N = 1, src/sim/dexed_ref/ops_check). */
#pragma once
#include <stdint.h>
#include "dx7_ops.h"
#include "dx7_egs.h"
#include "dx7_filt.h"

#define DX7_NV     128
#define DX7_NTG    8
#define DX7_QLEN   512

typedef struct {
	dx7_env_t env[6 * DX7_NV];      /* by slot = op * 128 + voice */
	int32_t basepitch[6 * DX7_NV];
	uint8_t mode[6 * DX7_NV], ams[6 * DX7_NV], opon[6 * DX7_NV];
	dx7_voice_t vs[DX7_NV];         /* phase / previous gain per operator, feedback per voice */
	uint8_t algo[DX7_NV], fb_shift[DX7_NV], tg[DX7_NV];
	int32_t penv[DX7_NV];
	int32_t pbase[DX7_NTG], lfop[DX7_NTG];
	uint32_t pt[DX7_NTG][3];
	uint32_t gl[DX7_NTG], gr[DX7_NTG], gs[DX7_NTG];   /* the mix (17 bits, DX7_GAIN_1 = 1) */
	/* the queue */
	uint16_t q_addr[DX7_QLEN];
	uint32_t q_data[DX7_QLEN];
	int q_head, q_n, q_commits;
	uint32_t q_lost;                /* pushes into a full queue (dropped) */
	int mix_shift;
	/* Ф6-3 the TG filter: the sums of the last pass (filtered in the next: the RTL's filter runs during a pass) */
	dx7_filt_t filt;
	int32_t fx[DX7_NTG];
	/* the last sample: per voice (int16 as Dexed's clip) and the mix */
	int16_t vout[DX7_NV];
	int16_t out;                    /* = out_l (the mono of Ф2 with the reset gains) */
	int16_t out_l, out_r, out_s;    /* the left, right, reverb send */
	uint32_t play[4];               /* voices playing in the last pass (bit v & 31 of word v >> 5) */
	uint16_t peak[DX7_NTG];         /* the level of each TG since dx7_eng_peak_clear (dx7_fm.v) */
} dx7_eng_t;
static inline void dx7_eng_peak_clear(dx7_eng_t *e) { for (int t = 0; t < DX7_NTG; t++) e->peak[t] = 0; }

void dx7_eng_reset(dx7_eng_t *e);
void dx7_eng_push(dx7_eng_t *e, uint32_t addr, uint32_t data);   /* addr DX7C_COMMIT = the marker */
int dx7_eng_free(const dx7_eng_t *e);
/* one sample: the pass of the 768 slots, then the batches committed by now; returns the mix */
int16_t dx7_eng_sample(dx7_eng_t *e);
