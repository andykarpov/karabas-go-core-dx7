/* dx7_freq.h - C model of the frequency part of the DX7 engine (Ф2): Dexed's Freqlut::lookup at 48 kHz, bit for
   bit (one table word per slot: lut[ix] and its step to lut[ix + 1], one 18 x 14 multiply). logfreq: Q24 octaves,
   0 .. 20 << 24. The result is the phase increment; the operators take its low 24 bits. */
#pragma once
#include <stdint.h>

int32_t dx7_freq_lookup(int32_t logfreq);
