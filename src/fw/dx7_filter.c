/* dx7_filter.c - the TG filter's coefficients (dx7_filter.h): PluginFx::process's set up at 48 kHz */
#include <math.h>
#include "dx7_filter.h"

static float logsc(float param, float min, float max) { return ((expf(param * logf(20.0f)) - 1.0f) / 19.0f) * (max - min) + min; }

static uint32_t q(float v, int frac, int32_t max)
{
	int32_t i = (int32_t)lrintf(v * (float)(1 << frac));
	if (i > max) i = max;
	if (i < 0) i = 0;
	return (uint32_t)i;
}

int dx7_filter_coefs(int cutoff, int reso, uint32_t k[4])
{
	if (cutoff < 0) cutoff = 0;
	if (cutoff > 99) cutoff = 99;
	if (reso < 0) reso = 0;
	if (reso > 99) reso = 99;
	const float co = cutoff / 99.0f, re = reso / 99.0f;    /* MiniDexed: mapfloat(n, 0, 99, 0, 1) */
	const float rreso = 0.991f - logsc(1 - re, 0, 0.991f);
	const float r24 = 3.5f * rreso;
	const float g = tanf(logsc(co, 60, 19000) / 48000.0f * 3.14159265f);
	const float lpc = g / (1 + g), lpc2 = lpc * lpc;
	k[0] = q(lpc, 17, 131071);
	k[1] = q(r24 / (1 + g), 15, 131071);
	k[2] = q(1 / (1 + r24 * lpc2 * lpc2), 17, 131071);
	k[3] = q(1 + 0.45f * r24, 15, 131071);
	return cutoff == 99;
}
