/* dx7_perf.c - performances of the DX7 core in MiniDexed's files (see dx7_perf.h). Part of karabas-go-core-dx7
   (GPL-3). */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dx7_perf.h"

void dx7_perf_defaults(dx7_perf_t *p)
{
	memset(p, 0, sizeof *p);
	for (int t = 0; t < DX7_PERF_TG; t++) {
		dx7_perf_tg_t *g = &p->tg[t];
		g->bank = 0; g->voice = 0; g->channel = 0;
		g->volume = 100; g->pan = 64; g->detune = 0;
		g->cutoff = 99; g->resonance = 0;
		g->note_lo = 0; g->note_hi = 127; g->shift = 0;
		g->send = 50;
		g->pb_range = 2; g->pb_step = 0;
		g->mw_range = 99; g->mw_target = 1;
		g->fc_range = 99; g->bc_range = 99; g->at_range = 99;
	}
	p->compressor = 1;
	p->rv_enable = 1; p->rv_size = 70; p->rv_highdamp = 50; p->rv_lowdamp = 50; p->rv_lowpass = 30;
	p->rv_diffusion = 65; p->rv_level = 99;
}

/* the per-TG keys: name, offset of its int in dx7_perf_tg_t */
#define TGK(n, f) { n, (int)offsetof(dx7_perf_tg_t, f) }
static const struct { const char *name; int ofs; } tgk[] = {
	TGK("BankNumber", bank), TGK("VoiceNumber", voice), TGK("MIDIChannel", channel), TGK("Volume", volume),
	TGK("Pan", pan), TGK("Detune", detune), TGK("Cutoff", cutoff), TGK("Resonance", resonance),
	TGK("NoteLimitLow", note_lo), TGK("NoteLimitHigh", note_hi), TGK("NoteShift", shift), TGK("ReverbSend", send),
	TGK("PitchBendRange", pb_range), TGK("PitchBendStep", pb_step), TGK("PortamentoMode", porta_mode),
	TGK("PortamentoGlissando", porta_gliss), TGK("PortamentoTime", porta_time), { "VoiceData", -1 },
	TGK("MonoMode", mono), TGK("ModulationWheelRange", mw_range), TGK("ModulationWheelTarget", mw_target),
	TGK("FootControlRange", fc_range), TGK("FootControlTarget", fc_target),
	TGK("BreathControlRange", bc_range), TGK("BreathControlTarget", bc_target),
	TGK("AftertouchRange", at_range), TGK("AftertouchTarget", at_target),
};
#define NTGK ((int)(sizeof tgk / sizeof tgk[0]))
static const struct { const char *name; int ofs; } gk[] = {
	{ "CompressorEnable", (int)offsetof(dx7_perf_t, compressor) }, { "ReverbEnable", (int)offsetof(dx7_perf_t, rv_enable) },
	{ "ReverbSize", (int)offsetof(dx7_perf_t, rv_size) }, { "ReverbHighDamp", (int)offsetof(dx7_perf_t, rv_highdamp) },
	{ "ReverbLowDamp", (int)offsetof(dx7_perf_t, rv_lowdamp) }, { "ReverbLowPass", (int)offsetof(dx7_perf_t, rv_lowpass) },
	{ "ReverbDiffusion", (int)offsetof(dx7_perf_t, rv_diffusion) }, { "ReverbLevel", (int)offsetof(dx7_perf_t, rv_level) },
};
#define NGK ((int)(sizeof gk / sizeof gk[0]))

static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

/* one "key=value" line (value up to the end of the line) */
static int take(dx7_perf_t *p, const char *k, int kl, const char *v, int vl)
{
	for (int i = 0; i < NGK; i++)
		if ((int)strlen(gk[i].name) == kl && !strncmp(k, gk[i].name, (size_t)kl)) {
			*(int *)((char *)p + gk[i].ofs) = (int)strtol(v, 0, 10);
			return 1;
		}
	/* name + TG number */
	int nl = kl;
	while (nl > 0 && k[nl - 1] >= '0' && k[nl - 1] <= '9') nl--;
	if (nl == kl || nl == 0) return 0;
	const int t = atoi(k + nl) - 1;
	if (t < 0 || t >= DX7_PERF_TG) return 0;
	dx7_perf_tg_t *g = &p->tg[t];
	for (int i = 0; i < NTGK; i++) {
		if ((int)strlen(tgk[i].name) != nl || strncmp(k, tgk[i].name, (size_t)nl)) continue;
		if (tgk[i].ofs >= 0) {
			int x = (int)strtol(v, 0, 10);
			if (tgk[i].ofs == (int)offsetof(dx7_perf_tg_t, voice) && x > 0) x--;   /* the file: 1..32 */
			*(int *)((char *)g + tgk[i].ofs) = x;
			return 1;
		}
		/* VoiceData: "5F 1D ..." 156 hex bytes (empty: the bank's voice) */
		int n = 0;
		for (int j = 0; j + 1 < vl && n < 156; ) {
			const int a = hexv(v[j]), b = hexv(v[j + 1]);
			if (a < 0 || b < 0) { j++; continue; }
			g->voice_data[n++] = (uint8_t)(a * 16 + b);
			j += 2;
		}
		/* the last byte (Dexed: the operators on) is not MiniDexed's: Synth_Dexed takes 155 bytes, the rest is junk in
		   its files (00, 55, D5 ...): all six operators on, as there */
		g->voice_data[155] = 0x3F;
		g->has_voice = n == 156;
		return 1;
	}
	return 0;
}

int dx7_perf_parse(dx7_perf_t *p, const char *s)
{
	int got = 0;
	while (*s) {
		const char *e = s;
		while (*e && *e != '\n') e++;
		const char *k = s;
		while (k < e && (*k == ' ' || *k == '\t')) k++;
		if (k < e && *k != '#' && *k != ';') {
			const char *eq = k;
			while (eq < e && *eq != '=') eq++;
			if (eq < e) {
				int kl = (int)(eq - k);
				while (kl > 0 && (k[kl - 1] == ' ' || k[kl - 1] == '\t')) kl--;
				const char *v = eq + 1;
				while (v < e && (*v == ' ' || *v == '\t')) v++;
				char vb[512];
				int vl = (int)(e - v);
				if (vl > (int)sizeof vb - 1) vl = (int)sizeof vb - 1;
				memcpy(vb, v, (size_t)vl); vb[vl] = 0;
				while (vl > 0 && (vb[vl - 1] == '\r' || vb[vl - 1] == ' ' || vb[vl - 1] == '\t')) vb[--vl] = 0;
				got += take(p, k, kl, vb, vl);
			}
		}
		s = *e ? e + 1 : e;
	}
	return got;
}

int dx7_perf_format(const dx7_perf_t *p, char *out, int n)
{
	int o = 0;
#define PUT(...) do { if (o < n) o += snprintf(out + o, (size_t)(n - o), __VA_ARGS__); } while (0)
	PUT("#\n# performance.ini (MiniDexed's format; written by the DX7 x8 core of Karabas Go)\n#\n");
	for (int t = 0; t < DX7_PERF_TG; t++) {
		const dx7_perf_tg_t *g = &p->tg[t];
		const int u = t + 1;
		PUT("\n# TG%d\n", u);
		PUT("BankNumber%d=%d\nVoiceNumber%d=%d\n", u, g->bank, u, g->voice + 1);
		PUT("MIDIChannel%d=%d\n", u, g->channel > 16 ? 255 : g->channel);
		PUT("Volume%d=%d\nPan%d=%d\nDetune%d=%d\nCutoff%d=%d\nResonance%d=%d\n", u, g->volume, u, g->pan, u, g->detune,
		    u, g->cutoff, u, g->resonance);
		PUT("NoteLimitLow%d=%d\nNoteLimitHigh%d=%d\nNoteShift%d=%d\nReverbSend%d=%d\n", u, g->note_lo, u, g->note_hi,
		    u, g->shift, u, g->send);
		PUT("PitchBendRange%d=%d\nPitchBendStep%d=%d\n", u, g->pb_range, u, g->pb_step);
		PUT("PortamentoMode%d=%d\nPortamentoGlissando%d=%d\nPortamentoTime%d=%d\n", u, g->porta_mode, u, g->porta_gliss,
		    u, g->porta_time);
		PUT("VoiceData%d=", u);
		if (g->has_voice)
			for (int i = 0; i < 156; i++) PUT("%02X%s", g->voice_data[i], i < 155 ? " " : "");
		PUT("\nMonoMode%d=%d\n", u, g->mono);
		PUT("ModulationWheelRange%d=%d\nModulationWheelTarget%d=%d\n", u, g->mw_range, u, g->mw_target);
		PUT("FootControlRange%d=%d\nFootControlTarget%d=%d\n", u, g->fc_range, u, g->fc_target);
		PUT("BreathControlRange%d=%d\nBreathControlTarget%d=%d\n", u, g->bc_range, u, g->bc_target);
		PUT("AftertouchRange%d=%d\nAftertouchTarget%d=%d\n", u, g->at_range, u, g->at_target);
	}
	PUT("\n# Effects\nCompressorEnable=%d\nReverbEnable=%d\nReverbSize=%d\nReverbHighDamp=%d\nReverbLowDamp=%d\n"
	    "ReverbLowPass=%d\nReverbDiffusion=%d\nReverbLevel=%d\n", p->compressor, p->rv_enable, p->rv_size, p->rv_highdamp,
	    p->rv_lowdamp, p->rv_lowpass, p->rv_diffusion, p->rv_level);
#undef PUT
	return o < n ? o : n;
}

static int clamp(int x, int a, int b) { return x < a ? a : x > b ? b : x; }

void dx7_perf_reverb(const dx7_perf_t *p, int *en, int *fb, int *damp1, int *wet)
{
	/* MiniDexed's plate reverb -> Freeverb: size -> room (feedback 0.7 + 0.28 room), high damp -> damp (damp1 = 0.4
	   damp), level -> wet (99: 0.5, the level the core had before the performances) */
	const int room = clamp(p->rv_size, 0, 99) * 32767 / 99, damp = clamp(p->rv_highdamp, 0, 99) * 32767 / 99;
	*en = p->rv_enable != 0;
	*fb = (room * 9175 >> 15) + 22938;
	*damp1 = damp * 13107 >> 15;
	*wet = clamp(p->rv_level, 0, 99) * 16384 / 99;
}
