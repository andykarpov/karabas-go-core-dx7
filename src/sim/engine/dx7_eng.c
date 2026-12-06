/* dx7_eng.c - see dx7_eng.h. */
#include <string.h>
#include "dx7_eng.h"
#include "dx7_freq.h"
#include "../../fw/dx7_engine.h"

void dx7_eng_reset(dx7_eng_t *e)
{
	memset(e, 0, sizeof *e);
	for (int v = 0; v < DX7_NV; v++) e->fb_shift[v] = DX7_FB_OFF;
	for (int s = 0; s < 6 * DX7_NV; s++) e->env[s].ix = 4;   /* done: level 0, no step */
	for (int t = 0; t < DX7_NTG; t++) e->gl[t] = e->gr[t] = 32768;
	e->mix_shift = 3;
	dx7_filt_init(&e->filt);
}

int dx7_eng_free(const dx7_eng_t *e) { return DX7_QLEN - e->q_n; }

void dx7_eng_push(dx7_eng_t *e, uint32_t addr, uint32_t data)
{
	if (e->q_n == DX7_QLEN) { e->q_lost++; return; }
	int i = (e->q_head + e->q_n) % DX7_QLEN;
	e->q_addr[i] = (uint16_t)(addr & 0x3fff);
	e->q_data[i] = data;
	e->q_n++;
	if ((addr & 0x3fff) == DX7C_COMMIT) e->q_commits++;
}

static void apply(dx7_eng_t *e, uint32_t a, uint32_t d)
{
	if (a < 0x0c00) {
		int s = a >> 2;
		dx7_env_t *v = &e->env[s];
		switch (a & 3) {
		case DX7C_RATES: for (int k = 0; k < 4; k++) v->rates[k] = (d >> (7 * k)) & 0x7f; break;
		case DX7C_LEVELS: for (int k = 0; k < 4; k++) v->levels[k] = (d >> (7 * k)) & 0x7f; break;
		case DX7C_MISC:
			v->outlevel = d & 0x1fff; v->rate_scaling = (d >> 13) & 0x1f;
			e->ams[s] = (d >> 18) & 3; e->mode[s] = (d >> 20) & 1; e->opon[s] = (d >> 21) & 1;
			break;
		default: e->basepitch[s] = (int32_t)d; break;
		}
	} else if (a >= 0x1000 && a < 0x1200) {
		int v = (a >> 2) & 127;
		switch (a & 3) {
		case DX7C_VCFG: e->algo[v] = d & 31; e->fb_shift[v] = (d >> 5) & 31; e->tg[v] = (d >> 10) & 7; break;
		case DX7C_PENV: e->penv[v] = (int32_t)d; break;
		default: break;
		}
	} else if (a >= 0x1800 && a < 0x1840) {
		int t = (a >> 3) & 7;
		switch (a & 7) {
		case DX7C_PBASE: e->pbase[t] = (int32_t)d; break;
		case DX7C_LFOP: e->lfop[t] = (int32_t)d; break;
		case 2: case 3: case 4: e->pt[t][(a & 7) - 2] = d & 0x1ffffff; break;
		case DX7C_GL: e->gl[t] = d & 0x1ffff; break;
		case DX7C_GR: e->gr[t] = d & 0x1ffff; break;
		default: e->gs[t] = d & 0x1ffff; break;
		}
	} else if (a >= 0x1840 && a < 0x1880) {
		int t = (a >> 3) & 7, f = a & 7;
		if (f < 4) e->filt.k[t][f] = (int32_t)(d << 14) >> 14;   /* 18 bits signed, as the RTL */
		else if (f == DX7C_TF_BYP) e->filt.bypass[t] = d & 1;
	} else if (a >= 0x2000 && a < 0x2100) {
		int v = a & 127;
		for (int op = 0; op < 6; op++) {
			dx7_env_t *en = &e->env[op * DX7_NV + v];
			if (a < 0x2080) dx7_egs_keyon(en); else dx7_egs_keyup(en);
		}
		if (a < 0x2080 && (d & 1)) {
			dx7_voice_t *vs = &e->vs[v];
			for (int op = 0; op < 6; op++) { vs->phase[op] = 0; vs->gain_out[op] = 0; }
			vs->fb_y0 = vs->fb_y = 0;
		}
	}
}

static void peak_take(dx7_eng_t *e, int t, int32_t l, int32_t r)
{
	uint32_t a = (uint32_t)(l < 0 ? -l : l), b = (uint32_t)(r < 0 ? -r : r);
	if (a > 0x1ffffff) a = 0x1ffffff;
	if (b > 0x1ffffff) b = 0x1ffffff;
	a = (a > b ? a : b) >> e->mix_shift;
	if (a > 32767) a = 0xFFFF;
	if (a > e->peak[t]) e->peak[t] = (uint16_t)a;
}

int16_t dx7_eng_sample(dx7_eng_t *e)
{
	/* Ф6-3 the mix: the filter of each TG's sum of the last pass, then its gains (dx7_filt.c) */
	uint32_t g[DX7_NTG][3];
	for (int t = 0; t < DX7_NTG; t++) { g[t][0] = e->gl[t]; g[t][1] = e->gr[t]; g[t][2] = e->gs[t]; }
	int64_t acc[3] = { 0, 0, 0 };
	int32_t to[DX7_NTG][3];
	dx7_filt_run(&e->filt, e->fx, g, acc, to);
	for (int t = 0; t < DX7_NTG; t++) { peak_take(e, t, to[t][0], to[t][1]); e->fx[t] = 0; }
	uint32_t play[4] = { 0, 0, 0, 0 };
	for (int v = 0; v < DX7_NV; v++) {
		uint32_t freq[6];
		uint16_t gain[6];
		int t = e->tg[v];
		for (int op = 0; op < 6; op++) {
			int s = op * DX7_NV + v;
			/* Dexed's isPlaying, on the state before this sample's step */
			if ((dx7_algo_flags[e->algo[v]][op] & 4) && (e->env[s].ix < 4 || e->env[s].levels[3] > 0))
				play[v >> 5] |= 1u << (v & 31);
			int32_t level = dx7_egs_sample(&e->env[s]);
			if (!e->opon[s]) level = 0;
			else if (e->ams[s]) level = dx7_egs_am(level, e->pt[t][e->ams[s] - 1]);
			gain[op] = dx7_egs_gain(level);
			int32_t lf = e->basepitch[s] + e->pbase[t] + (e->mode[s] ? 0 : e->penv[v] + e->lfop[t]);
			freq[op] = (uint32_t)dx7_freq_lookup(lf) & 0xffffff;
		}
		int32_t y = dx7_ops_sample(&e->vs[v], e->algo[v], e->fb_shift[v], freq, gain) >> 4;
		int16_t s16 = y < -(1 << 24) ? -32768 : y >= (1 << 24) ? 32767 : (int16_t)(y >> 9);
		e->vout[v] = s16;
		e->fx[t] += s16;
	}
	const int64_t al = acc[0] >> e->mix_shift, ar = acc[1] >> e->mix_shift, as = acc[2] >> e->mix_shift;
	e->out_l = al > 32767 ? 32767 : al < -32768 ? -32768 : (int16_t)al;
	e->out_r = ar > 32767 ? 32767 : ar < -32768 ? -32768 : (int16_t)ar;
	e->out_s = as > 32767 ? 32767 : as < -32768 ? -32768 : (int16_t)as;
	e->out = e->out_l;
	memcpy(e->play, play, sizeof play);
	/* the batches committed by the end of the pass */
	int k = e->q_commits;
	while (k > 0 && e->q_n > 0) {
		uint32_t a = e->q_addr[e->q_head], d = e->q_data[e->q_head];
		e->q_head = (e->q_head + 1) % DX7_QLEN;
		e->q_n--;
		if (a == DX7C_COMMIT) { k--; e->q_commits--; continue; }
		apply(e, a, d);
	}
	return e->out;
}
