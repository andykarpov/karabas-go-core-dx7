/* dx7_egs.h - C model of the envelope part of the DX7 engine (Ф2): one operator envelope, one sample.

   Dexed's Env (upstream/dexed source/msfa/env.cc, GPL-3, ACCURATE_ENVELOPE) at N = 1 and fs = 48000, bit for
   bit, with its sr_multiplier products taken from tables made at 48 kHz (dx7_egs_tables(): the RTL holds them
   as ROMs, it has no multiply by the rate). Then the amplitude modulation of Dx7Note::compute
   (level -= level * pt >> 24, pt from the CPU) and the gain of EngineMkI (ENV_MAX - level >> 14).
   The CPU gives per operator at a note: rates / levels (0..99), outlevel (Dx7Note::init: the scaled output
   level, keyboard level scaling, velocity), rate_scaling (ScaleRate); at a key off: keyup. */
#pragma once
#include <stdint.h>

typedef struct {
	/* configuration (written by the CPU at a note on) */
	uint8_t rates[4], levels[4];
	uint16_t outlevel;     /* 0..~4300 */
	uint8_t rate_scaling;  /* 0..27 */
	/* state: only what the RTL stores; target, inc and rising are made from the configuration at every step
	   (rising = target > level holds in every state where the level moves) */
	int32_t level;         /* 0 .. < 2^28 */
	int32_t staticcount;   /* 21 bits */
	uint8_t ix;            /* 0..3 segments, 4 = done */
	uint8_t down;
} dx7_env_t;

#define DX7_SR_MUL 15414067u   /* (44100.0 / 48000) * 2^24, as Env::init_sr(48000) */

/* the 48 kHz tables: inc of a qrate, the static counts of a rate (and of the attack with level 0) */
extern const int32_t dx7_egs_inc[64];
extern const int32_t dx7_egs_static[100];
extern const int32_t dx7_egs_static_att[77];
int dx7_egs_scaleoutlevel(int outlevel);

void dx7_egs_init(dx7_env_t *e, const uint8_t rates[4], const uint8_t levels[4], int outlevel, int rate_scaling);
void dx7_egs_keyon(dx7_env_t *e);   /* the state of dx7_egs_init with the configuration already there */
void dx7_egs_keyup(dx7_env_t *e);
int32_t dx7_egs_sample(dx7_env_t *e);

/* the amplitude modulation: pt = the CPU's (uint32)exp(sensamp / 262144 * 0.07 + 12.2) or 0 for AMS 0.
   pt goes up to ~17.5 M > 2^24 (AMS 3, full depth): the level can go a little below 0 (signed), the gain above
   16384 (to ~17100: 15 bits; the operator kernel takes it as it is, no clamp, as Dexed). */
static inline int32_t dx7_egs_am(int32_t level, uint32_t pt)
{
	if (!pt) return level;
	return level - (int32_t)(uint32_t)(((uint64_t)(uint32_t)level * ((uint64_t)pt << 4)) >> 28);
}
static inline uint16_t dx7_egs_gain(int32_t level) { return (uint16_t)(16384 - (level >> 14)); }
