/* dx7_filter.h - the TG filter's coefficients (Ф6-3): MiniDexed's FilterCutoff / FilterResonance 0..99 ->
   the engine's DX7C_TF_* values (Synth_Dexed PluginFx, its float maths; the engine runs the filter itself) */
#pragma once
#include <stdint.h>
/* k[0..3] = LPC, R24ML, KK, COMP; returns 1 for the bypass (cutoff 99: PluginFx skips the filter) */
int dx7_filter_coefs(int cutoff, int reso, uint32_t k[4]);
