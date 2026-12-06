/* filter_check.c - the TG filter (Ф6-3): the fixed point C model (src/sim/engine/dx7_filt.c, the coefficients of
   src/fw/dx7_filter.c) against Synth_Dexed's PluginFx (a02b5c0, the version MiniDexed 8e3fa30 pins; its filter
   part ported line by line below, in float as there; GPL-3, (c) Pascal Gauthier, Filatov Vadim, Obxd 2DaT).
   Not compared: PluginFx's DC filter and gain ramp (the core has neither: the gain is its mix after the filter).
   Signals: sines (several pitches and levels), noise, an impulse, then silence; every cutoff 0..98 x resonance
   0..99 (step 3). Prints the worst errors in int16 steps and whether silence decays to 0. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "../engine/dx7_filt.h"
#include "../../fw/dx7_filter.h"

/* ---- PluginFx (Synth_Dexed src/PluginFx.cpp), the filter part */
typedef struct { float s1, s2, s3, s4, c, d, R24, rcor24, rcor24Inv, bright, sampleRateInv, rCutoff; } pfx_t;
static float tptpc(float *state, float inp, float cutoff) { float v = (inp - *state) * cutoff / (1 + cutoff); float res = v + *state; *state = res + v; return res; }
static float tptlpupw(float *state, float inp, float cutoff, float srInv) { cutoff = (cutoff * srInv) * (float)M_PI; float v = (inp - *state) * cutoff / (1 + cutoff); float res = v + *state; *state = res + v; return res; }
static float logsc(float param, const float min, const float max) { const float rolloff = 19.0f; return ((expf(param * logf(rolloff + 1)) - 1.0f) / (rolloff)) * (max - min) + min; }
static void pfx_init(pfx_t *p, float Cutoff, float Reso)
{
	const float sampleRate = 48000;
	*p = (pfx_t){ 0 };
	p->sampleRateInv = 1 / sampleRate;
	float rcrate = sqrtf((44000 / sampleRate));
	p->rcor24 = (970.0 / 44000) * rcrate;
	p->rcor24Inv = 1 / p->rcor24;
	p->bright = tanf((sampleRate * 0.5f - 10) * (float)M_PI * p->sampleRateInv);
	float rReso = (0.991 - logsc(1 - Reso, 0, 0.991));
	p->R24 = 3.5 * rReso;
	float cutoffNorm = logsc(Cutoff, 60, 19000);
	p->rCutoff = (float)tanf(cutoffNorm * p->sampleRateInv * (float)M_PI);
}
static float NR24(pfx_t *p, float sample, float g, float lpc)
{
	float ml = 1 / (1 + g);
	float S = (lpc * (lpc * (lpc * p->s1 + p->s2) + p->s3) + p->s4) * ml;
	float G = lpc * lpc * lpc * lpc;
	float y = (sample - p->R24 * S) / (1 + p->R24 * G);
	return y + 1e-8;
}
static float pfx_sample(pfx_t *p, float s)
{
	float g = p->rCutoff;
	float lpc = g / (1 + g);
	s = s - 0.45 * tptlpupw(&p->c, s, 15, p->sampleRateInv);
	s = tptpc(&p->d, s, p->bright);
	float y0 = NR24(p, s, g, lpc);
	float v = (y0 - p->s1) * lpc;
	float res = v + p->s1;
	p->s1 = res + v;
	p->s1 = atanf(p->s1 * p->rcor24) * p->rcor24Inv;
	float y1 = res;
	float y2 = tptpc(&p->s2, y1, g);
	float y3 = tptpc(&p->s3, y2, g);
	float y4 = tptpc(&p->s4, y3, g);
	return y4 * (1 + p->R24 * 0.45);
}

/* ---- the signals */
#define NS 24000
static float sig(int kind, int i, uint32_t *rng)
{
	const double t = i / 48000.0;
	if (i >= NS / 4) return 0;                         /* then silence (the 15 Hz pole: tau 10 ms) */
	switch (kind) {
	case 0: return 0.3f * sinf(2 * M_PI * 110 * t);
	case 1: return 0.3f * sinf(2 * M_PI * 1000 * t);
	case 2: return 0.3f * sinf(2 * M_PI * 6000 * t);
	case 3: return 2.0f * sinf(2 * M_PI * 220 * t) + 1.0f * sinf(2 * M_PI * 330 * t);   /* loud: a TG of chords */
	case 4: *rng = *rng * 1664525u + 1013904223u; return 0.5f * ((int32_t)*rng / 2147483648.0f);
	default: return i == 100 ? 1.0f : 0;
	}
}

int main(void)
{
	/* the grid: cutoff 0, 5, .. 95, 98 x resonance 0, 10, .. 90, 99; 8 pairs at a time, one a TG of the model */
	int pc[256], pr[256], np = 0;
	for (int co = 0; co <= 98; co = co == 95 ? 98 : co + 5)
		for (int re = 0; re <= 99; re = re == 90 ? 99 : re + 10) { pc[np] = co; pr[np] = re; np++; }
	double worst_rel = 0, worst_abs = 0; int wc = -1, wr = -1, wk = -1, stuck = 0, nrun = 0;
	for (int p0 = 0; p0 < np; p0 += DX7F_NTG)
		for (int kind = 0; kind < 6; kind++) {
			static pfx_t p[DX7F_NTG];
			static dx7_filt_t f; dx7_filt_init(&f);
			uint32_t g[DX7F_NTG][3];
			double e2[DX7F_NTG] = { 0 }, s2[DX7F_NTG] = { 0 }, emax[DX7F_NTG] = { 0 }; int last[DX7F_NTG] = { 0 }, n2 = 0; float fl[DX7F_NTG] = { 0 };
			for (int t = 0; t < DX7F_NTG; t++) {
				const int k = p0 + t < np ? p0 + t : np - 1;
				pfx_init(&p[t], pc[k] / 99.0f, pr[k] / 99.0f);
				dx7_filter_coefs(pc[k], pr[k], (uint32_t *)f.k[t]);
				f.bypass[t] = 0;
				g[t][0] = 32768; g[t][1] = 0; g[t][2] = 0;
			}
			uint32_t rng = 1;
			for (int i = 0; i < NS; i++) {
				const float in = sig(kind, i, &rng);
				if (i < NS / 4) { n2++; for (int t = 0; t < DX7F_NTG; t++) s2[t] += (double)in * in * 32768.0 * 32768.0; }
				int32_t x[DX7F_NTG];
				for (int t = 0; t < DX7F_NTG; t++) x[t] = (int32_t)lrintf(in * 32768.0f);
				int64_t acc[3] = { 0, 0, 0 }; int32_t out[DX7F_NTG][3];
				dx7_filt_run(&f, x, g, acc, out);
				for (int t = 0; t < DX7F_NTG; t++) {
					const float yf = pfx_sample(&p[t], in) * 32768.0f;
					const double e = fabs((double)out[t][0] - yf);
					e2[t] += e * e; if (e > emax[t]) emax[t] = e;
					if (i >= NS - 1200) { if (out[t][0] != 0) last[t] = 1; if (fabsf(yf) > fl[t]) fl[t] = fabsf(yf); }
				}
			}
			for (int t = 0; t < DX7F_NTG && p0 + t < np; t++) {
				nrun++;
				const double rel = sqrt(e2[t] / NS) / sqrt(s2[t] / n2 + 1e-9);   /* the rms error over the input rms */
				if (kind != 5 && rel > worst_rel) { worst_rel = rel; wc = pc[p0 + t]; wr = pr[p0 + t]; wk = kind; }
				if (emax[t] > worst_abs) worst_abs = emax[t];
				if (last[t] && fl[t] < 0.5f) {   /* the float is silent on the whole tail, the core not */ if (stuck < 5) printf("not silent at the end: cutoff %d reso %d signal %d\n", pc[p0 + t], pr[p0 + t], kind); stuck++; }
			}
		}
	printf("%d runs: worst rms error %.4f %% of the input (cutoff %d reso %d signal %d), worst sample error %.1f steps; %d not silent\n",
	       nrun, worst_rel * 100, wc, wr, wk, worst_abs, stuck);
	return 0;
}
