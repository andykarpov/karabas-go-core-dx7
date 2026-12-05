/* dx7_ops.c - see dx7_ops.h. A port of EngineMkI (upstream/dexed source/engine/EngineMkI.cpp, GPL-3,
   (C) Pascal Gauthier) at N = 1. */
#include "dx7_ops.h"
#include "dx7_tables.h"

const uint8_t dx7_algo_flags[32][6] = {
	{ 0xc1, 0x11, 0x11, 0x14, 0x01, 0x14 }, { 0x01, 0x11, 0x11, 0x14, 0xc1, 0x14 },
	{ 0xc1, 0x11, 0x14, 0x01, 0x11, 0x14 }, { 0xc1, 0x11, 0x94, 0x01, 0x11, 0x14 },
	{ 0xc1, 0x14, 0x01, 0x14, 0x01, 0x14 }, { 0xc1, 0x94, 0x01, 0x14, 0x01, 0x14 },
	{ 0xc1, 0x11, 0x05, 0x14, 0x01, 0x14 }, { 0x01, 0x11, 0xc5, 0x14, 0x01, 0x14 },
	{ 0x01, 0x11, 0x05, 0x14, 0xc1, 0x14 }, { 0x01, 0x05, 0x14, 0xc1, 0x11, 0x14 },
	{ 0xc1, 0x05, 0x14, 0x01, 0x11, 0x14 }, { 0x01, 0x05, 0x05, 0x14, 0xc1, 0x14 },
	{ 0xc1, 0x05, 0x05, 0x14, 0x01, 0x14 }, { 0xc1, 0x05, 0x11, 0x14, 0x01, 0x14 },
	{ 0x01, 0x05, 0x11, 0x14, 0xc1, 0x14 }, { 0xc1, 0x11, 0x02, 0x25, 0x05, 0x14 },
	{ 0x01, 0x11, 0x02, 0x25, 0xc5, 0x14 }, { 0x01, 0x11, 0x11, 0xc5, 0x05, 0x14 },
	{ 0xc1, 0x14, 0x14, 0x01, 0x11, 0x14 }, { 0x01, 0x05, 0x14, 0xc1, 0x14, 0x14 },
	{ 0x01, 0x14, 0x14, 0xc1, 0x14, 0x14 }, { 0xc1, 0x14, 0x14, 0x14, 0x01, 0x14 },
	{ 0xc1, 0x14, 0x14, 0x01, 0x14, 0x04 }, { 0xc1, 0x14, 0x14, 0x14, 0x04, 0x04 },
	{ 0xc1, 0x14, 0x14, 0x04, 0x04, 0x04 }, { 0xc1, 0x05, 0x14, 0x01, 0x14, 0x04 },
	{ 0x01, 0x05, 0x14, 0xc1, 0x14, 0x04 }, { 0x04, 0xc1, 0x11, 0x14, 0x01, 0x14 },
	{ 0xc1, 0x14, 0x01, 0x14, 0x04, 0x04 }, { 0x04, 0xc1, 0x11, 0x14, 0x04, 0x04 },
	{ 0xc1, 0x14, 0x04, 0x04, 0x04, 0x04 }, { 0xc4, 0x04, 0x04, 0x04, 0x04, 0x04 },
};

int32_t dx7_mki_sin(uint32_t phase, uint32_t gain)
{
	uint32_t phi = (phase >> 12) & 0xfff;
	uint32_t ix = phi & 0x3ff;
	uint32_t lg = (phi & 0x400) ? dx7_sin_log[ix ^ 0x3ff] : dx7_sin_log[ix];
	uint32_t e = lg + gain;                     /* <= 10597 + 17100 for any real gain (Dexed's uint16 holds it) */
	uint32_t sh = e >> 10;                      /* > 12: 0 (defined here for any 16-bit gain; the RTL does the same) */
	uint32_t r = sh > 12 ? 0 : (4096u + dx7_sin_exp[(e & 0x3ff) ^ 0x3ff]) >> sh;
	return (phi & 0x800) ? (int32_t)((uint32_t)(-(int32_t)r - 1) << 13) : (int32_t)(r << 13);
}

#define THRESH (DX7_ENV_MAX - 100)
#define WADD(a, b) ((int32_t)((uint32_t)(a) + (uint32_t)(b)))   /* 32-bit wrap, as the RTL */

int32_t dx7_ops_sample(dx7_voice_t *v, int algo, int fb_shift, const uint32_t freq[6], const uint16_t gain[6])
{
	int32_t out = 0, bus[2] = { 0, 0 };
	int has[3] = { 1, 0, 0 };
	int fb_on = fb_shift < DX7_FB_OFF;
	uint8_t fl[6];
	for (int i = 0; i < 6; i++) fl[i] = dx7_algo_flags[algo][i];
	if ((algo == 3 || algo == 5) && fb_on) fl[0] = 0xc4;

	for (int op = 0; op < 6; op++) {
		int flags = fl[op];
		int add = (flags & 4) != 0, inb = (flags >> 4) & 3, outb = flags & 3;
		int32_t *dst = outb == 0 ? &out : &bus[outb - 1];
		uint32_t g1 = v->gain_out[op] == 0 ? DX7_ENV_MAX - 1 : v->gain_out[op];
		uint32_t g2 = gain[op];
		int skip = 0;
		v->gain_out[op] = (uint16_t)g2;
		if (g1 <= THRESH || g2 <= THRESH) {
			if (!has[outb]) add = 0;
			if (inb == 0 || !has[inb]) {
				if ((flags & 0xc0) == 0xc0 && fb_on) {
					int32_t sfb;
					if (algo == 3 || algo == 5) {
						/* compute_fb3 / fb2: op6 with the feedback, then op5 (op4) on the previous output;
						   their gains are the current ones (no gate), the result overwrites the output */
						int n = algo == 3 ? 3 : 2, sh = fb_shift + 2 > 16 ? 16 : fb_shift + 2;
						int32_t y;
						sfb = WADD(v->fb_y0, v->fb_y) >> (sh + 1);
						v->fb_y0 = v->fb_y;
						y = dx7_mki_sin(v->phase[op] + (uint32_t)sfb, g2);
						for (int k = 1; k < n; k++) {
							/* fb2 / fb3 start from gain_out (0 -> ENV_MAX - 1) and step to it: always the current gain */
							v->gain_out[op + k] = gain[op + k];
							y = dx7_mki_sin(v->phase[op + k] + (uint32_t)y, gain[op + k]);
							v->phase[op + k] += freq[op + k];
						}
						v->fb_y = y;
						*dst = y;
						skip = n - 1;
					} else {
						int sh = algo == 31 ? (fb_shift + 2 > 16 ? 16 : fb_shift + 2) : fb_shift;
						int32_t y;
						sfb = WADD(v->fb_y0, v->fb_y) >> (sh + 1);
						v->fb_y0 = v->fb_y;
						y = dx7_mki_sin(v->phase[op] + (uint32_t)sfb, g2);
						v->fb_y = y;
						*dst = add ? WADD(*dst, y) : y;
					}
				} else {
					int32_t y = dx7_mki_sin(v->phase[op], g2);
					*dst = add ? WADD(*dst, y) : y;
				}
			} else {
				int32_t y = dx7_mki_sin(v->phase[op] + (uint32_t)bus[inb - 1], g2);
				*dst = add ? WADD(*dst, y) : y;
			}
			has[outb] = 1;
		} else if (!add) {
			has[outb] = 0;
		}
		v->phase[op] += freq[op];
		op += skip;
	}
	return out;
}
