/* dx7_filt.h - C model of the TG filter of the engine (Ф6-3): MiniDexed's FilterCutoff / FilterResonance =
   Synth_Dexed's PluginFx (Obxd 4-pole low pass) on each TG's mono sum, before the mix gains. The microprogram is
   src/tools/mkfilt.py (dx7_filt_prog.h); the RTL (dx7_fm.v) runs the same steps bit for bit. */
#pragma once
#include <stdint.h>

#define DX7F_NTG 8
typedef struct {
	int32_t r[DX7F_NTG][16];          /* the registers of each TG (mkfilt.py REGS; 0 = zero) */
	int32_t h[DX7F_NTG];              /* the atan term */
	int32_t k[DX7F_NTG][4];           /* LPC, R24ML, KK, COMP (dx7_engine.h DX7C_TF_*) */
	uint8_t bypass[DX7F_NTG];
} dx7_filt_t;

void dx7_filt_init(dx7_filt_t *f);
/* one sample: x[t] = the TG's sum of its voices (int16 units); g[t] = its GL, GR, GS; adds the TG's left / right /
   send (int16 units) to acc[0..2] and returns them per TG in out[t][0..2] */
void dx7_filt_run(dx7_filt_t *f, const int32_t x[DX7F_NTG], const uint32_t g[DX7F_NTG][3], int64_t acc[3],
                  int32_t out[DX7F_NTG][3]);
