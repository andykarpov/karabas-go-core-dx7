/* dx7_ops.h - C model of the operator part of the DX7 engine (Ф2), one sample of one voice.

   The behaviour of Dexed's EngineMkI::render() (upstream/dexed, GPL-3) at the block size N = 1, bit for bit:
   - the operator: mkiSin (log sin table + attenuation, exp table, shift), 24-bit phase;
   - the gate: an operator is computed when its previous or its current gain is below ENV_MAX - 100, else
     only its phase advances (and a non-adding bus it would write becomes empty);
   - buses: the output and buses 1 / 2 with "has contents" flags, add / overwrite per the algorithm;
   - feedback: (y0 + y) >> (shift + 1) of the feedback operator's own last two outputs, the shift + 2 for
     algorithm 32; algorithms 4 and 6 with feedback on: the chain op6 -> op5 (-> op4) inside one sample,
     its last operator's output is the feedback source and goes to the output (EngineMkI::compute_fb3 / fb2);
   - the voice keeps per operator the phase and the previous gain, per voice y0 / y of the feedback.
   The RTL engine (dx7_ops.v) must match this model bit for bit (src/sim/engine/ops_check, tb).
   Operator index 0 = DX7 op6 ... 5 = op1 (the order of Dexed and of the slots). */
#pragma once
#include <stdint.h>

#define DX7_ENV_MAX   16384
#define DX7_FB_OFF    16

typedef struct {
	uint32_t phase[6];     /* 24 bits used */
	uint16_t gain_out[6];  /* the gain of the previous sample, 0 = none yet (taken as ENV_MAX - 1) */
	int32_t fb_y0, fb_y;
} dx7_voice_t;

/* the Dexed algorithm flags (FmCore::algorithms): bit 0..1 out bus (0 = output), 2 add, 4..5 in bus,
   6 feedback in, 7 feedback out */
extern const uint8_t dx7_algo_flags[32][6];

/* the operator kernel: phase 24 bits (bits 23..12 used), gain 0..65535 (attenuation; Dexed's range ~0..17100) */
int32_t dx7_mki_sin(uint32_t phase, uint32_t gain);

/* one sample: freq = the phase increments (24 bits), gain = ENV_MAX - (level_in >> 14) of each operator,
   fb_shift = 8 - feedback (1..7) or DX7_FB_OFF; returns the voice output (Dexed's int32, before >> 4) */
int32_t dx7_ops_sample(dx7_voice_t *v, int algo, int fb_shift, const uint32_t freq[6], const uint16_t gain[6]);
