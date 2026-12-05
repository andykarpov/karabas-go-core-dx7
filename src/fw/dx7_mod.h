/* dx7_mod.h - the modulation of the DX7 core on the CPU (Ф3), once a tick of 64 samples = Dexed's block (N = 64):
   the LFO of a TG (msfa Lfo), the pitch EG of a voice (msfa PitchEnv), the controllers (msfa Controllers: wheel,
   foot, breath, aftertouch -> pitch / amp / EG bias) and the pitch / amplitude modulation of Dx7Note::compute.
   The engine gets them as LFOP / PT1..3 (TG) and PENV (voice). Ported from upstream/dexed (msfa, Apache-2.0 /
   GPL-3), bit for bit (src/sim/dexed_ref/mod_check). */
#pragma once
#include <stdint.h>

typedef struct {
	uint32_t phase, delta;
	uint8_t waveform, randstate, sync;
	uint32_t delaystate, delayinc, delayinc2;
} dx7_lfo_t;

typedef struct {
	int rates[4], levels[4];
	int32_t level, targetlevel;
	int rising, ix, inc, down;
} dx7_penv_t;

typedef struct { int range, pitch, amp, eg; } dx7_fmmod_t;   /* msfa FmMod: range 0..99, targets */

typedef struct {
	int modwheel_cc, foot_cc, breath_cc, aftertouch_cc;   /* 0..127 */
	dx7_fmmod_t wheel, foot, breath, at;
	int pitch_mod, amp_mod, eg_mod;                         /* refresh() results */
} dx7_ctrl_t;

void dx7_mod_init(void);                                  /* the sine table, the units (48 kHz, N = 64) */

void dx7_lfo_reset(dx7_lfo_t *l, const uint8_t params[6]); /* patch[137..142] */
void dx7_lfo_keydown(dx7_lfo_t *l);
int32_t dx7_lfo_sample(dx7_lfo_t *l);
int32_t dx7_lfo_delay(dx7_lfo_t *l);

void dx7_penv_set(dx7_penv_t *p, const int rates[4], const int levels[4]);
void dx7_penv_keydown(dx7_penv_t *p, int down);
int32_t dx7_penv_sample(dx7_penv_t *p);

void dx7_ctrl_init(dx7_ctrl_t *c);
void dx7_ctrl_refresh(dx7_ctrl_t *c);

/* a tick of a TG: from the LFO value / delay of this block, the patch and the controllers -> the LFO pitch (the
   engine's LFOP) and the AM pt of the sensitivities 1..3 (PT1..3).
   pt (dx7_pt_exp, integer) only for the sensitivities the patch's operators use and only when amd_mod changes
   (prev: the last result of this TG, or 0) */
typedef struct { int32_t lfop; uint32_t amd; uint8_t used; uint32_t pt[3]; } dx7_tgmod_t;
void dx7_mod_tg(dx7_tgmod_t *o, const dx7_tgmod_t *prev, const uint8_t patch[156], const dx7_ctrl_t *c,
                int32_t lfo_val, int32_t lfo_delay);
uint32_t dx7_pt_exp(uint32_t sensamp);                  /* the same, integer: (uint32_t)exp(s / 262144 * 0.07 + 12.2) */
uint32_t dx7_mod_pt(uint32_t amd_mod, int ams);         /* Dexed's exp(sensamp / 262144 * 0.07 + 12.2) */
