// tb_fm - the RTL FM engine (src/rtl/dx7_fm.v, Verilator) against its C model (src/sim/engine/dx7_eng.c) on one
// random command tape, bit for bit: every voice's int16 of every pass (the RTL's dbg port), the mix (left, right,
// reverb send: the TG gains of Ф3) and the play map (Dexed's isPlaying per voice).
// The tape: note ons of random patches (the firmware's dx7_note_setup), key offs, re-triggers with / without sync,
// TG pitch base / LFO pitch / AM pt, voice pitch EG, Ф6-3 the TG filter (MiniDexed's cutoff / resonance, odd values,
// bypass on / off), at random sample times; the 48 kHz strobe every 1562 clocks.
// Usage: tb_fm [samples] [seed]   (default 20000, 1)
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "Vdx7_fm.h"
#include "verilated.h"
// Verilator builds the model's .c files as C++: no extern "C"
#include "engine/dx7_eng.h"
#include "../fw/dx7_note.h"
#include "../fw/dx7_engine.h"
#include "../fw/dx7_filter.h"

static uint32_t rs = 1;
static uint32_t rnd() { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static int rr(int n) { return (int)(rnd() % (uint32_t)n); }
static int corner(int prev) { switch (rr(5)) { case 0: return 0; case 1: return 99; case 2: return prev; default: return rr(100); } }
static void random_patch(uint8_t *p) {
	memset(p, 0, 156);
	for (int op = 0; op < 6; op++) {
		uint8_t *o = p + op * 21;
		for (int i = 0; i < 4; i++) o[i] = corner(i ? o[i - 1] : rr(100));
		for (int i = 0; i < 4; i++) o[4 + i] = corner(i ? o[4 + i - 1] : rr(100));
		o[8] = rr(100); o[9] = rr(100); o[10] = rr(100); o[11] = rr(4); o[12] = rr(4);
		o[13] = rr(8); o[14] = rr(4); o[15] = rr(8); o[16] = rr(3) ? 80 + rr(20) : rr(100);
		o[17] = rr(8) == 0; o[18] = rr(32); o[19] = rr(3) ? 0 : rr(100); o[20] = rr(15);
	}
	p[134] = rr(32); p[135] = rr(8); p[136] = rr(2);
	p[155] = rr(4) ? 0x3f : rr(64);
}

static Vdx7_fm *t;
static dx7_eng_t eng;
static uint64_t clk;
static void tick() {
	t->clk = 0; t->eval();
	t->clk = 1; t->eval();
	clk++;
}

// one command into both: the RTL by its CPU port (one write a clock), the model by dx7_eng_push
static uint32_t rtl_adr = 0xffffffff;
static long cur_n = 0;
static int trace = 0;
static void cmd(uint32_t a, uint32_t d) {
	if (trace && a != DX7C_COMMIT && (a < 0x0c00 ? 0 : 1)) fprintf(stderr, "  n %ld cmd %04x %08x\n", cur_n, a, d);
	dx7_eng_push(&eng, a, d);
	if (a == DX7C_COMMIT) { t->commit_we = 1; tick(); t->commit_we = 0; return; }
	if (a != rtl_adr) { t->cpu_dat = a; t->cadr_we = 1; tick(); t->cadr_we = 0; }
	t->cpu_dat = d; t->cdat_we = 1; tick(); t->cdat_we = 0;
	rtl_adr = (a + 1) & 0x3fff;
}

static void note(int v, int tg, int sync) {
	uint8_t patch[156];
	random_patch(patch);
	dx7_notecfg_t c;
	dx7_note_setup(&c, patch, 12 + rr(108), rr(128));
	for (int op = 0; op < 6; op++) {
		const dx7_opcfg_t &q = c.op[op];
		int s = op * 128 + v;
		uint32_t r = 0, l = 0;
		for (int k = 0; k < 4; k++) { r |= (uint32_t)q.rates[k] << (7 * k); l |= (uint32_t)q.levels[k] << (7 * k); }
		cmd(DX7C_SLOT(s, DX7C_RATES), r);
		cmd(DX7C_SLOT(s, DX7C_LEVELS), l);
		cmd(DX7C_SLOT(s, DX7C_MISC), q.outlevel | (uint32_t)q.rate_scaling << 13 | (uint32_t)q.ams << 18
		    | (uint32_t)q.mode << 20 | (uint32_t)((c.opswitch >> op) & 1) << 21);
		cmd(DX7C_SLOT(s, DX7C_PITCH), (uint32_t)q.basepitch);
	}
	cmd(DX7C_VOICE(v, DX7C_VCFG), c.algo | (uint32_t)c.fb_shift << 5 | (uint32_t)tg << 10);
	cmd(DX7C_KEYON(v), sync);
}

int main(int argc, char **argv) {
	long nsmp = argc > 1 ? atol(argv[1]) : 20000;
	rs = argc > 2 ? (uint32_t)strtoul(argv[2], 0, 0) | 1 : 1;
	Verilated::commandArgs(argc, argv);
	t = new Vdx7_fm;
	dx7_eng_reset(&eng);
	int mshift = rr(4);
	t->mix_shift = mshift;
	eng.mix_shift = mshift;
	t->reset = 1; tick(); tick(); t->reset = 0;
	int16_t dbg[128];
	long bad = 0, badv = 0, badp = 0, badk = 0, voices = 0, nplay = 0, npk = 0;
	int active = 0;
	uint64_t next_stb = clk + 100;
	for (long n = 0; n <= nsmp; n++) {
		cur_n = n;
		trace = getenv("TB_TRACE") != 0;
		// the tape for this sample (pushed before the strobe of pass n: it acts from pass n + 1, as the model)
		if (n < nsmp) {
			int ev = rr(100);
			if (ev < 6 || active < 4) { note(rr(128), rr(8), rr(2)); active++; }
			else if (ev < 10) cmd(DX7C_KEYOFF(rr(128)), 0);
			else if (ev < 14) {
				const int f = rr(8);
				if (f >= DX7C_GL) cmd(DX7C_TG(rr(8), f), rr(3) ? rnd() & 0x1ffff : (rr(2) ? 32768u : 0u));
				else cmd(DX7C_TG(rr(8), f), rr(2) ? rnd() & 0x1ffffff : (uint32_t)(rr(20000) - 10000));
			}
			else if (ev < 18) cmd(DX7C_VOICE(rr(128), DX7C_PENV), (uint32_t)(rr(2000000) - 1000000));
			else if (ev < 21) {
				const int tg = rr(8), co = rr(4) ? rr(99) : 99;
				uint32_t k[4];
				const int byp = dx7_filter_coefs(co, rr(100), k);
				for (int f = 0; f < 4; f++) cmd(DX7C_TF(tg, f), rr(16) ? k[f] : rnd() & 0x3ffff);
				cmd(DX7C_TF(tg, DX7C_TF_BYP), rr(8) ? byp : !byp);
			}
			if (ev < 21 || active <= 4) cmd(DX7C_COMMIT, 0);
		}
		// the pass n: the strobe, then wait for its sample
		while (clk < next_stb) tick();
		t->smp_stb = 1; tick(); t->smp_stb = 0;
		next_stb += 1562;
		memset(dbg, 0, sizeof dbg);
		int got = 0;
		while (!t->smp_wr) {
			tick();
			if (t->dbg_stb) { dbg[t->dbg_v] = (int16_t)t->dbg_out; got++; }
			if (clk > next_stb + 20000) { fprintf(stderr, "no sample at pass %ld\n", n); return 2; }
		}
		tick();   // smp follows smp_wr by one clock
		int16_t m = dx7_eng_sample(&eng);
		if (got != 128) { fprintf(stderr, "pass %ld: %d voices out\n", n, got); bad++; }
		for (int v = 0; v < 128; v++) {
			voices++;
			if (dbg[v] != eng.vout[v]) { if (badv < 60) fprintf(stderr, "pass %ld voice %d: rtl %d model %d\n", n, v, dbg[v], eng.vout[v]); badv++; }
		}
		(void)m;
		if ((int16_t)t->smp_l != eng.out_l || (int16_t)t->smp_r != eng.out_r || (int16_t)t->smp_s != eng.out_s) {
			if (bad < 5) fprintf(stderr, "pass %ld: mix rtl %d %d %d model %d %d %d (shift %d)\n", n, (int16_t)t->smp_l, (int16_t)t->smp_r,
			                     (int16_t)t->smp_s, eng.out_l, eng.out_r, eng.out_s, mshift);
			bad++;
		}
		for (int w = 0; w < 4; w++) {
			const uint32_t pr = t->play[w];
			if (pr != eng.play[w]) { if (badp < 5) fprintf(stderr, "pass %ld: play[%d] rtl %08x model %08x\n", n, w, pr, eng.play[w]); badp++; }
		}
		for (int w = 0; w < 4; w++) nplay += __builtin_popcount(eng.play[w]);
		/* Ф4 the TG levels (the last run of the pass takes 4 clocks more), then cleared in both, as the firmware does */
		for (int k = 0; k < 4; k++) tick();
		for (int g = 0; g < 8; g++) {
			const uint16_t pr = (uint16_t)(t->peak[g >> 1] >> ((g & 1) * 16));
			npk += eng.peak[g] != 0;
			if (pr != eng.peak[g]) { if (badk < 5) fprintf(stderr, "pass %ld: peak TG%d rtl %u model %u\n", n, g, pr, eng.peak[g]); badk++; }
		}
		t->peak_clr = 1; tick(); t->peak_clr = 0;
		dx7_eng_peak_clear(&eng);
	}
	long nz = 0;
	for (int v = 0; v < 128; v++) nz += eng.vout[v] != 0;
	printf("tb_fm: %ld passes, %ld voice samples, %ld voice / %ld mix / %ld play mismatches; queue lost rtl %d model %u, late %d; "
	       "%ld voices sounding at the end, playing %.1f a pass; %ld peak mismatches (%ld TG levels not 0)\n",
	       nsmp + 1, voices, badv, bad, badp, t->q_lost, eng.q_lost, t->late, nz, (double)nplay / (nsmp + 1), badk, npk);
	delete t;
	return (bad || badv || badp || badk || t->q_lost || eng.q_lost) ? 1 : 0;
}
