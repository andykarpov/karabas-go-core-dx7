/* dx7_reverb.c - Freeverb (Jezar at Dreampoint, public domain) in integers for the CPU of the DX7 core (Ф3: the
   measurement of a reverb on the CPU, docs/PLAN.md «Ф3 — ход работ» step 2): mono in (the sum of the TG sends),
   stereo out; 8 lowpass-feedback combs + 4 allpasses per channel, the right channel's lines 23 samples longer
   (the stereo spread); the line lengths of Freeverb (44.1 kHz) scaled to 48 kHz. Coefficients Q15. The lines are
   in the heap (the SDRAM). */
#include <stdlib.h>
#include <string.h>
#include "dx7_reverb.h"

static const int comb_len[8] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
static const int ap_len[4] = { 556, 441, 341, 225 };
#define SPREAD 23

typedef struct { int16_t *buf; int len, i; int32_t store; } comb_t;
typedef struct { int16_t *buf; int len, i; } ap_t;

static comb_t comb[2][8];
static ap_t ap[2][4];
static int32_t fb = 27525, damp1 = 6554, damp2 = 26214;   /* room 0.84, damp 0.2 (Freeverb's defaults: 0.5 / 0.5) */
static int32_t wet = 16384;

static int scale(int n) { return (n * 48000 + 22050) / 44100; }

int dx7_reverb_init(void)
{
	for (int c = 0; c < 2; c++) {
		for (int k = 0; k < 8; k++) {
			comb_t *m = &comb[c][k];
			m->len = scale(comb_len[k] + c * SPREAD);
			m->buf = calloc((size_t)m->len, sizeof(int16_t));
			if (!m->buf) return -1;
			m->i = 0; m->store = 0;
		}
		for (int k = 0; k < 4; k++) {
			ap_t *a = &ap[c][k];
			a->len = scale(ap_len[k] + c * SPREAD);
			a->buf = calloc((size_t)a->len, sizeof(int16_t));
			if (!a->buf) return -1;
			a->i = 0;
		}
	}
	return 0;
}

void dx7_reverb_params(int room, int damp, int wet_q15)
{
	/* Freeverb: feedback = room * 0.28 + 0.7, damp1 = damp * 0.4, damp2 = 1 - damp1 (room, damp 0..32767) */
	fb = (room * 9175 >> 15) + 22938;
	damp1 = damp * 13107 >> 15;
	damp2 = 32768 - damp1;
	wet = wet_q15;
}

static inline int16_t sat16(int32_t x) { return (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x); }

/* n samples: in (mono, int16) -> out (interleaved L, R; the wet signal only) */
void dx7_reverb_block(const int16_t *in, int16_t *out, int n)
{
	for (int c = 0; c < 2; c++) {
		for (int j = 0; j < n; j++) {
			const int32_t x = in[j] >> 3;   /* Freeverb's fixed gain 0.015 ~ the input scaled down */
			int32_t acc = 0;
			for (int k = 0; k < 8; k++) {
				comb_t *m = &comb[c][k];
				const int32_t y = m->buf[m->i];
				m->store = (y * damp2 + m->store * damp1) >> 15;
				m->buf[m->i] = sat16(x + (m->store * fb >> 15));
				if (++m->i >= m->len) m->i = 0;
				acc += y;
			}
			for (int k = 0; k < 4; k++) {
				ap_t *a = &ap[c][k];
				const int32_t b = a->buf[a->i];
				a->buf[a->i] = sat16(acc + (b >> 1));
				acc = b - acc;
				if (++a->i >= a->len) a->i = 0;
			}
			out[2 * j + c] = sat16(acc * wet >> 15);
		}
	}
}
