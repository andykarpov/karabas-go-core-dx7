/* dx7_mod.c - see dx7_mod.h. msfa lfo.cc / pitchenv.cc / sin.cc / controllers.h / dx7note.cc (Dx7Note::compute,
   the PITCH and AMP MOD parts) of upstream/dexed, at N = 64 and 48 kHz. */
#include <math.h>
#include <stdlib.h>
#include "dx7_mod.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define MOD_N 64
#define MOD_SR 48000.0

/* ------------------------------------------------------------------ Sin (SIN_DELTA, 1024) */
#define SIN_LG 10
#define SIN_NS (1 << SIN_LG)
static int32_t sintab[SIN_NS << 1];

static void sin_init(void)
{
	const int32_t R = 1 << 29;
	double dphase = 2 * M_PI / SIN_NS;
	int32_t c = (int32_t)floor(cos(dphase) * (1 << 30) + 0.5);
	int32_t s = (int32_t)floor(sin(dphase) * (1 << 30) + 0.5);
	int32_t u = 1 << 30;
	int32_t v = 0;
	for (int i = 0; i < SIN_NS / 2; i++) {
		sintab[(i << 1) + 1] = (v + 32) >> 6;
		sintab[((i + SIN_NS / 2) << 1) + 1] = -((v + 32) >> 6);
		int32_t t = (int32_t)(((int64_t)u * (int64_t)s + (int64_t)v * (int64_t)c + R) >> 30);
		u = (int32_t)(((int64_t)u * (int64_t)c - (int64_t)v * (int64_t)s + R) >> 30);
		v = t;
	}
	for (int i = 0; i < SIN_NS - 1; i++) sintab[i << 1] = sintab[(i << 1) + 3] - sintab[(i << 1) + 1];
	sintab[(SIN_NS << 1) - 2] = -sintab[(SIN_NS << 1) - 1];
}

static int32_t sin_lookup(int32_t phase)
{
	const int SHIFT = 24 - SIN_LG;
	int lowbits = phase & ((1 << SHIFT) - 1);
	int phase_int = (phase >> (SHIFT - 1)) & ((SIN_NS - 1) << 1);
	int dy = sintab[phase_int];
	int y0 = sintab[phase_int + 1];
	return y0 + (int32_t)(((int64_t)dy * (int64_t)lowbits) >> SHIFT);
}

/* ------------------------------------------------------------------ Lfo */
static const double lfo_source[100] = {
	0.062541, 0.125031, 0.312393, 0.437120, 0.624610, 0.750694, 0.936330, 1.125302, 1.249609, 1.436782,
	1.560915, 1.752081, 1.875117, 2.062494, 2.247191, 2.374451, 2.560492, 2.686728, 2.873976, 2.998950,
	3.188013, 3.369840, 3.500175, 3.682224, 3.812065, 4.000800, 4.186202, 4.310716, 4.501260, 4.623209,
	4.814636, 4.930480, 5.121901, 5.315191, 5.434783, 5.617346, 5.750431, 5.946717, 6.062811, 6.248438,
	6.431695, 6.564264, 6.749460, 6.868132, 7.052186, 7.250580, 7.375719, 7.556294, 7.687577, 7.877738,
	7.993605, 8.181967, 8.372405, 8.504848, 8.685079, 8.810573, 8.986341, 9.122423, 9.300595, 9.500285,
	9.607994, 9.798158, 9.950249, 10.117361, 11.251125, 11.384335, 12.562814, 13.676149, 13.904338, 15.092062,
	16.366612, 16.638935, 17.869907, 19.193858, 19.425019, 20.833333, 21.034918, 22.502250, 24.003841, 24.260068,
	25.746653, 27.173913, 27.578599, 29.052876, 30.693677, 31.191516, 32.658393, 34.317090, 34.674064, 36.416606,
	38.197097, 38.550501, 40.387722, 40.749796, 42.625746, 44.326241, 44.883303, 46.772685, 48.590865, 49.261084
};
static uint32_t lfo_unit, lfo_ratio;

void dx7_lfo_reset(dx7_lfo_t *l, const uint8_t params[6])
{
	int rate = params[0];
	l->delta = (uint32_t)(lfo_source[rate] * lfo_ratio);
	int a = 99 - params[1];
	if (a == 99) {
		l->delayinc = ~0u;
		l->delayinc2 = ~0u;
	} else {
		a = (16 + (a & 15)) << (1 + (a >> 4));
		l->delayinc = lfo_unit * (uint32_t)a;
		a &= 0xff80;
		a = a > 0x80 ? a : 0x80;
		l->delayinc2 = lfo_unit * (uint32_t)a;
	}
	l->waveform = params[5];
	l->sync = params[4] != 0;
}

void dx7_lfo_keydown(dx7_lfo_t *l)
{
	if (l->sync) l->phase = (1U << 31) - 1;
	l->delaystate = 0;
}

int32_t dx7_lfo_sample(dx7_lfo_t *l)
{
	l->phase += l->delta;
	int32_t x;
	switch (l->waveform) {
	case 0:
		x = (int32_t)(l->phase >> 7);
		x ^= -(int32_t)(l->phase >> 31);
		x &= (1 << 24) - 1;
		return x;
	case 1: return (int32_t)((~l->phase ^ (1U << 31)) >> 8);
	case 2: return (int32_t)((l->phase ^ (1U << 31)) >> 8);
	case 3: return (int32_t)(((~l->phase) >> 7) & (1 << 24));
	case 4: return (1 << 23) + (sin_lookup((int32_t)(l->phase >> 8)) >> 1);
	case 5:
		if (l->phase < l->delta) l->randstate = (uint8_t)((l->randstate * 179 + 17) & 0xff);
		x = l->randstate ^ 0x80;
		return (x + 1) << 16;
	}
	return 1 << 23;
}

int32_t dx7_lfo_delay(dx7_lfo_t *l)
{
	uint32_t delta = l->delaystate < (1U << 31) ? l->delayinc : l->delayinc2;
	uint64_t d = (uint64_t)l->delaystate + delta;
	if (d > ~0u) return 1 << 24;
	l->delaystate = (uint32_t)d;
	if (d < (1U << 31)) return 0;
	return (int32_t)((d >> 7) & ((1 << 24) - 1));
}

/* ------------------------------------------------------------------ PitchEnv */
static int penv_unit;
static const uint8_t penv_rate[] = {
	1, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12,
	12, 13, 13, 14, 14, 15, 16, 16, 17, 18, 18, 19, 20, 21, 22, 23, 24,
	25, 26, 27, 28, 30, 31, 33, 34, 36, 37, 38, 39, 41, 42, 44, 46, 47,
	49, 51, 53, 54, 56, 58, 60, 62, 64, 66, 68, 70, 72, 74, 76, 79, 82,
	85, 88, 91, 94, 98, 102, 106, 110, 115, 120, 125, 130, 135, 141, 147,
	153, 159, 165, 171, 178, 185, 193, 202, 211, 232, 243, 254, 255
};
static const int8_t penv_tab[] = {
	-128, -116, -104, -95, -85, -76, -68, -61, -56, -52, -49, -46, -43,
	-41, -39, -37, -35, -33, -32, -31, -30, -29, -28, -27, -26, -25, -24,
	-23, -22, -21, -20, -19, -18, -17, -16, -15, -14, -13, -12, -11, -10,
	-9, -8, -7, -6, -5, -4, -3, -2, -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10,
	11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27,
	28, 29, 30, 31, 32, 33, 34, 35, 38, 40, 43, 46, 49, 53, 58, 65, 73,
	82, 92, 103, 115, 127
};

static void penv_advance(dx7_penv_t *p, int newix)
{
	p->ix = newix;
	if (p->ix < 4) {
		int newlevel = p->levels[p->ix];
		p->targetlevel = penv_tab[newlevel] * (1 << 19);
		p->rising = p->targetlevel > p->level;
		p->inc = penv_rate[p->rates[p->ix]] * penv_unit;
	}
}

void dx7_penv_set(dx7_penv_t *p, const int r[4], const int l[4])
{
	for (int i = 0; i < 4; i++) { p->rates[i] = r[i]; p->levels[i] = l[i]; }
	p->level = penv_tab[l[3]] * (1 << 19);
	p->down = 1;
	penv_advance(p, 0);
}

int32_t dx7_penv_sample(dx7_penv_t *p)
{
	if (p->ix < 3 || (p->ix < 4 && !p->down)) {
		if (p->rising) {
			p->level += p->inc;
			if (p->level >= p->targetlevel) { p->level = p->targetlevel; penv_advance(p, p->ix + 1); }
		} else {
			p->level -= p->inc;
			if (p->level <= p->targetlevel) { p->level = p->targetlevel; penv_advance(p, p->ix + 1); }
		}
	}
	return p->level;
}

void dx7_penv_keydown(dx7_penv_t *p, int d)
{
	d = d != 0;
	if (p->down != d) { p->down = d; penv_advance(p, d ? 0 : 3); }
}

/* ------------------------------------------------------------------ Controllers */
static void apply_mod(dx7_ctrl_t *c, int cc, const dx7_fmmod_t *m)
{
	float range = 0.01 * m->range;
	int total = (int)(cc * range);
	if (m->amp && total > c->amp_mod) c->amp_mod = total;
	if (m->pitch && total > c->pitch_mod) c->pitch_mod = total;
	if (m->eg && total > c->eg_mod) c->eg_mod = total;
}

void dx7_ctrl_refresh(dx7_ctrl_t *c)
{
	c->amp_mod = 0; c->pitch_mod = 0; c->eg_mod = 0;
	apply_mod(c, c->modwheel_cc, &c->wheel);
	apply_mod(c, c->breath_cc, &c->breath);
	apply_mod(c, c->foot_cc, &c->foot);
	apply_mod(c, c->aftertouch_cc, &c->at);
	if (!((c->wheel.eg || c->foot.eg) || (c->breath.eg || c->at.eg))) c->eg_mod = 127;
}

void dx7_ctrl_init(dx7_ctrl_t *c)
{
	*c = (dx7_ctrl_t){ 0 };
	/* the DX7's usual: the wheel to the pitch (vibrato by the LFO), the aftertouch to the amplitude; range 99 */
	c->wheel = (dx7_fmmod_t){ 99, 1, 0, 0 };
	c->at = (dx7_fmmod_t){ 99, 0, 1, 0 };
	dx7_ctrl_refresh(c);
}

/* ------------------------------------------------------------------ Dx7Note::compute: PITCH / AMP MOD */
static const uint8_t pitchmodsenstab[] = { 0, 10, 20, 33, 55, 92, 153, 255 };
static const uint32_t ampmodsenstab[] = { 0, 4342338, 7171437, 16777216 };

/* pt without the soft-float exp (~3000 instructions on rv32): tables (dx7_mod_tab.h, gen_pt_tab.py),
   s = a * 2^16 + b * 2^8 + c, pt = P[a] (1 + F2[b]) (1 + F3[c]) in Q38, error < 2^-36; the floor is certain unless
   the fraction is within 2^-16 of an integer (Dexed's double rounding is ~2^-25 there): then the real exp().
   sim/dexed_ref/mod_check --pt: all 2^24 + 1 values against Dexed's expression. */
#include "dx7_mod_tab.h"

static uint64_t mulhi64(uint64_t a, uint64_t b)
{
	const uint64_t al = (uint32_t)a, ah = a >> 32, bl = (uint32_t)b, bh = b >> 32;
	const uint64_t ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
	const uint64_t mid = (ll >> 32) + (uint32_t)lh + (uint32_t)hl;
	return hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
}

uint32_t dx7_pt_exp(uint32_t s)
{
	if (s <= (1u << 24)) {
		const uint64_t f2 = pt_f2[(s >> 8) & 255], f3 = pt_f3[s & 255];
		const uint64_t f = f2 + f3 + mulhi64(f2, f3);
		const uint64_t p = pt_p[s >> 16];
		const uint64_t r = p + mulhi64(p, f);
		const uint64_t fr = r & ((1ull << 38) - 1);
		const uint64_t m = 1ull << 22;
		if (fr >= m && fr < (1ull << 38) - m) return (uint32_t)(r >> 38);
	}
	return (uint32_t)exp(((float)s) / 262144 * 0.07 + 12.2);
}

uint32_t dx7_mod_pt(uint32_t amd_mod, int ams)
{
	uint32_t sensamp = (uint32_t)(((uint64_t)amd_mod * (uint64_t)ampmodsenstab[ams & 3]) >> 24);
	return dx7_pt_exp(sensamp);
}

void dx7_mod_tg(dx7_tgmod_t *o, const dx7_tgmod_t *prev, const uint8_t patch[156], const dx7_ctrl_t *c,
                int32_t lfo_val, int32_t lfo_delay)
{
	const int pitchmoddepth = (patch[139] * 165) >> 6;
	const int pitchmodsens = pitchmodsenstab[patch[143] & 7];
	const int ampmoddepth = (patch[140] * 165) >> 6;
	uint32_t pmd = (uint32_t)pitchmoddepth * (uint32_t)lfo_delay;
	int32_t senslfo = pitchmodsens * (lfo_val - (1 << 23));
	int32_t pmod_1 = (int32_t)(((int64_t)pmd * (int64_t)senslfo) >> 39);
	pmod_1 = abs(pmod_1);
	int32_t pmod_2 = (int32_t)(((int64_t)c->pitch_mod * (int64_t)senslfo) >> 14);
	pmod_2 = abs(pmod_2);
	int32_t pitch_mod = pmod_1 > pmod_2 ? pmod_1 : pmod_2;
	o->lfop = pitch_mod * (senslfo < 0 ? -1 : 1);

	lfo_val = (1 << 24) - lfo_val;
	uint32_t amod_1 = (uint32_t)(((int64_t)ampmoddepth * (int64_t)lfo_delay) >> 8);
	amod_1 = (uint32_t)(((int64_t)amod_1 * (int64_t)lfo_val) >> 24);
	uint32_t amod_2 = (uint32_t)(((int64_t)c->amp_mod * (int64_t)lfo_val) >> 7);
	uint32_t amd_mod = amod_1 > amod_2 ? amod_1 : amod_2;
	uint32_t amod_3 = (uint32_t)(c->eg_mod + 1) << 17;
	uint32_t egb = (1 << 24) - amod_3;
	amd_mod = egb > amd_mod ? egb : amd_mod;
	uint8_t used = 0;
	for (int op = 0; op < 6; op++) used |= (uint8_t)(1u << (patch[op * 21 + 14] & 3));
	o->amd = amd_mod;
	o->used = used;
	for (int a = 1; a <= 3; a++) {
		if (!(used & (1u << a))) o->pt[a - 1] = 0;   /* not used by the patch: the engine never reads it */
		else if (prev && (prev->used & (1u << a)) && prev->amd == amd_mod) o->pt[a - 1] = prev->pt[a - 1];
		else o->pt[a - 1] = dx7_mod_pt(amd_mod, a);
	}
}

void dx7_mod_init(void)
{
	sin_init();
	lfo_unit = (uint32_t)(int32_t)(MOD_N * 25190424 / MOD_SR + 0.5);
	double ratio = 4437500000.0 * MOD_N;
	lfo_ratio = (uint32_t)(ratio / MOD_SR);
	penv_unit = (int)(MOD_N * (1 << 24) / (21.3 * MOD_SR) + 0.5);
}
