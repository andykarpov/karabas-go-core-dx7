/* dx7_reverb.c - the C model of the reverb of the DX7 core (src/rtl/dx7_reverb.v), bit for bit: Freeverb (Jezar at
   Dreampoint, public domain) in integers, mono in (the TG send sum, the engine's smp_s), stereo wet out; 8
   lowpass-feedback combs + 4 allpasses per channel, the right channel's lines 23 samples longer (the stereo
   spread); Freeverb's line lengths (44.1 kHz) scaled to 48 kHz. Coefficients Q15.
   The timing of the RTL: the sends are taken in blocks of 32; at the end of a block (the boundary) the block is
   processed (the RTL: during the next block, its lines in the SDRAM) and played during the block after: out[n] =
   the reverb of in[n - 64]. The enable and the parameters are taken at a boundary: a block collected while enabled
   is processed with the parameters of its boundary; the first block after an enable starts from empty lines.
   (Ф3 step 2 ran this Freeverb on the CPU: ~73 % of it, docs/PLAN.md.) Part of karabas-go-core-dx7 (GPL-3). */
#include <string.h>
#include "dx7_reverb.h"

#define SPREAD 23
static const int comb_len44[8] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
static const int ap_len44[4] = { 556, 441, 341, 225 };

static int16_t line[DX7_RVB_LINES][2048];   /* line c * 12 + k: combs k 0..7, allpasses 8..11 */
static int line_len[DX7_RVB_LINES], line_i[DX7_RVB_LINES];
static int32_t store[2][8];

/* the registers (dx7_reverb_set) and their values of the block being processed */
static int r_en, r_fb = 27525, r_damp1 = 6554, r_wet = 16384;
/* the block machine */
static int16_t inb[32], outb[2][32][2];
static int pos, bc, en_cur, f1, f2;

int dx7_reverb_len(int l)
{
	const int c = l / 12, k = l % 12;
	const int n = (k < 8 ? comb_len44[k] : ap_len44[k - 8]) + c * SPREAD;
	return (n * 48000 + 22050) / 44100;
}

void dx7_reverb_set(int en, int fb, int damp1, int wet)
{
	/* fb, damp1 < 1 (15 bits): the combs' stores stay in 16 bits (damp1 + damp2 = 1) */
	r_en = en & 1; r_fb = fb & 0x7FFF; r_damp1 = damp1 & 0x7FFF; r_wet = wet & 0xFFFF;
}

void dx7_reverb_coefs(int room, int damp, int *fb, int *damp1)
{
	/* Freeverb: feedback = room * 0.28 + 0.7, damp1 = damp * 0.4 (room, damp 0..32767) */
	*fb = (room * 9175 >> 15) + 22938;
	*damp1 = damp * 13107 >> 15;
}

static inline int16_t sat16(int32_t x) { return (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x); }

static void restart(void)
{
	memset(line, 0, sizeof line);
	memset(store, 0, sizeof store);
	for (int l = 0; l < DX7_RVB_LINES; l++) { line_len[l] = dx7_reverb_len(l); line_i[l] = 0; }
}

/* a block of 32: inb -> o (L, R), with fb / damp1 / wet; sample by sample (the RTL goes line by line: the same) */
static void block(int16_t o[32][2], int fb, int damp1, int wet)
{
	const int32_t damp2 = 32768 - damp1;
	for (int c = 0; c < 2; c++)
		for (int j = 0; j < 32; j++) {
			const int32_t x = inb[j] >> 3;   /* Freeverb's fixed gain 0.015 ~ the input scaled down */
			int32_t acc = 0;
			for (int k = 0; k < 8; k++) {
				const int l = c * 12 + k;
				int16_t *b = &line[l][line_i[l]];
				const int32_t y = *b;
				store[c][k] = (y * damp2 + store[c][k] * damp1) >> 15;
				*b = sat16(x + (store[c][k] * fb >> 15));
				if (++line_i[l] >= line_len[l]) line_i[l] = 0;
				acc += y;
			}
			for (int k = 8; k < 12; k++) {
				const int l = c * 12 + k;
				int16_t *b = &line[l][line_i[l]];
				const int32_t y = *b;
				*b = sat16(acc + (y >> 1));
				acc = y - acc;
				if (++line_i[l] >= line_len[l]) line_i[l] = 0;
			}
			/* the DSP operand: acc (to +-393k after the allpasses) clamped to 18 bits before the wet */
			const int32_t a18 = acc > 131071 ? 131071 : acc < -131072 ? -131072 : acc;
			o[j][c] = sat16((int32_t)((int64_t)a18 * wet >> 15));
		}
}

void dx7_reverb_sample(int16_t in, int16_t out[2])
{
	out[0] = f2 ? outb[bc][pos][0] : 0;
	out[1] = f2 ? outb[bc][pos][1] : 0;
	inb[pos] = in;
	if (++pos < 32) return;
	/* the boundary: the block just collected (enabled or not: en_cur) is processed into the buffer played next */
	pos = 0;
	f2 = f1; f1 = en_cur; en_cur = r_en;
	bc ^= 1;
	if (f1) {
		if (!f2) restart();
		block(outb[bc ^ 1], r_fb, r_damp1, r_wet);
	}
}
