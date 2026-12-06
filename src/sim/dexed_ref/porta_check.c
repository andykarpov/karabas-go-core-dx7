/* porta_check: the firmware's portamento (src/fw/dx7_tg.c, the real TG with a recording queue) against a literal port
   of Synth_Dexed's (codeberg dcoredump/Synth_Dexed a02b5c0 = MiniDexed 8e3fa30, GPL-3) porta.cpp Porta::init_sr,
   dx7note.cpp logfreq_round2semi and Dx7Note::init / compute's porta: random voices (fixed operators, coarse 0, any
   detune / fine / transpose), time 1..99, glissando on / off; the PITCH of every operator each block, bit for bit.
   The firmware's IRQ: the MIDI, then the tick, then block 0 plays. usage: porta_check [seed]  -> exit 0 = no mismatch */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "dx7_tg.h"
#include "dx7_note.h"
#include "dx7_engine.h"
static int32_t slot[768];
void dx7q_cmd(uint32_t a, uint32_t d) { if (a < 0x1000 && (a & 3) == DX7C_PITCH) slot[a >> 2] = (int32_t)d; }
void dx7q_commit(void) {}
int dx7q_room(void) { return 1000; }
void dx7q_play_map(uint32_t m[4]) { memset(m, 0, 16); }
static dx7_tg_t T;
static void midi(int a, int b, int c) { uint8_t m[3] = { (uint8_t)a, (uint8_t)b, (uint8_t)c }; dx7_tg_midi(&T, m, 3); }
/* Synth_Dexed */
static int32_t rates[128];
static int32_t r2s(int freq) { const int base = 50857777; const int step = (1 << 24) / 12; const int rem = (freq - base) % step; return freq - rem; }
int main(int argc, char **argv)
{
	srand(argc > 1 ? (unsigned)atoi(argv[1]) : 1);
	for (int i = 0; i < 128; ++i) { double sps = 350.0 * pow(2.0, -0.062 * i); double spf = sps / 48000; double spp = spf * 64; const int32_t step = (1 << 24) / 12; rates[i] = (int32_t)(0.5f + step * spp); }
	int bad = 0, cases = 0;
	for (int c = 0; c < 400; c++) {
		dx7_tg_init(&T, 0, 0, 16);
		uint8_t p[156]; memcpy(p, dx7_init_voice, 156);
		for (int op = 0; op < 6; op++) { uint8_t *o = p + op * 21; o[17] = rand() % 5 == 0; o[18] = rand() % 32; o[19] = rand() % 100; o[20] = rand() % 15; }
		p[144] = 12 + rand() % 25;
		dx7_tg_patch(&T, p);
		const int time = 1 + rand() % 99, gl = rand() & 1;
		T.porta_time = time; T.porta_gliss = gl;
		const int a = 30 + rand() % 60, b = 30 + rand() % 60;
		midi(0x90, a, 100);
		for (int k = 0; k < 3; k++) dx7_tg_tick(&T);
		midi(0x80, a, 0);
		midi(0x90, b, 100);
		/* the voice of b: the slot whose note is b and down */
		int vi = -1;
		for (int i = 0; i < 16; i++) if (T.note[i] == b && T.down[i]) vi = i;
		const int ma = a + p[144] - 24, mb = b + p[144] - 24;
		int32_t cur[6], base[6];
		for (int op = 0; op < 6; op++) { const uint8_t *o = p + op * 21;
			base[op] = dx7_osc_freq(mb, o[17], o[18], o[19], o[20]);
			cur[op] = ma == mb ? base[op] : dx7_osc_freq(ma, o[17], o[18], o[19], o[20]); }
		for (int blk = 0; blk < 6000; blk++) {
			dx7_tg_tick(&T);   /* the tick of the IRQ that had the note on: then block 0 plays */
			for (int op = 0; op < 6; op++) {
				int32_t bp = base[op];
				if (!p[op * 21 + 17] && cur[op] != base[op]) { bp = cur[op]; if (gl) bp = r2s(bp); }
				if (slot[op * 128 + vi] != bp) { if (bad < 10) printf("case %d blk %d op %d: fw %d ref %d (t %d gl %d %d->%d)\n", c, blk, op, slot[op * 128 + vi], bp, time, gl, ma, mb); bad++; }
			}
			for (int op = 0; op < 6; op++) { int32_t cu = cur[op], ds = base[op]; int up = cu < ds; int32_t nw = cu + (up ? rates[time] : -rates[time]); if ((up && nw > ds) || (!up && nw < ds)) nw = ds; cur[op] = nw; }
		}
		cases++;
	}
	printf("cases %d mismatches %d\n", cases, bad);
	return bad != 0;
}
