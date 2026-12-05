/* Ф2 / Ф3: the FM engine check of the DX7 core (docs/PLAN.md): 8 TG of 16 voices each (TX816) play from the
   USB MIDI input by their channels (TG1 omni, the others off at the start); the voices come from the .syx banks on
   the SD card (/dx7, else the root; the ISS bench: its file table), a bulk dump sent over MIDI (a bank in RAM) or
   a single voice dump; INIT VOICE without any.
   Keys: 1..8 the TG to set, Left / Right its voice, Up / Down its bank, C its channel (off, omni, 1..16), [ / ] its
   pan, , / . its volume, Space a test note (C4) on it, A all notes off, T the test tone.
   The OSD "MIDI thru" sends the MIDI input to the SAM2695 too (Ф1). This is a check screen, not the UI of Ф4.
   In the bench (ISS / Verilator, kg_bench) it plays a note of the first bank (or INIT VOICE), saves a shot and
   stops: the ISS --wav has the sound. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include "kg_plat.h"
#include "gfx.h"
#include "mmio.h"
#include "dx7_engine.h"
#include "dx7_tg.h"
#include "dx7_perf.h"
#include <sys/stat.h>

enum { C_BG, C_PANEL, C_TEXT, C_DIM, C_ACCENT, C_FRAME, C_OK };
static const uint32_t pal[] = { 0x101418, 0x1e252c, 0xd8dee4, 0x7c8894, 0xf0a030, 0x3a4652, 0x60c060 };

static volatile uint32_t ticks;
static void tick_tg(void);
static volatile uint32_t irq_max, irq_max_tick, irq_max_ev, irq_max_mod, dbg_ev, dbg_mod;   /* the longest tick interrupt (samples) and when */
void kg_audio_irq(void)
{
	const uint32_t s0 = DX7E(DX7E_SMP_OFS);
	DX7E(DX7E_ACK_OFS) = 0; ticks++; kg_midi_drain(); tick_tg(); kg_midi_pump();
	const uint32_t d = DX7E(DX7E_SMP_OFS) - s0;
	if (d > irq_max) { irq_max = d; irq_max_tick = ticks; irq_max_ev = dbg_ev; irq_max_mod = dbg_mod; }
}

static void irq_on(void)
{
	__asm__ volatile ("csrw 0xBC0, %0" :: "r"(1u));    /* the external mask: interrupt 0 = the engine */
	__asm__ volatile ("csrs mie, %0" :: "r"(0x800u));  /* mie.MEIE */
	__asm__ volatile ("csrsi mstatus, 8");             /* mstatus.MIE */
}

/* an arrow: 2 bits a pixel, word 2 row + half (16 pixels each), pixel 0 in bits 1..0 (1 black, 2 white) */
static void cursor_arrow(void)
{
	static const char *a[] = {
		"B", "BB", "BWB", "BWWB", "BWWWB", "BWWWWB", "BWWWWWB", "BWWWWWWB", "BWWWWWWWB", "BWWWWWWWWB",
		"BWWWWWBBBB", "BWWBWWB", "BWB BWWB", "BB  BWWB", "B    BWWB", "     BWWB", "      BB", 0 };
	uint32_t bits[64];
	memset(bits, 0, sizeof bits);
	for (int y = 0; a[y]; y++)
		for (int x = 0; a[y][x]; x++) {
			const uint32_t v = a[y][x] == 'B' ? 1 : a[y][x] == 'W' ? 2 : 0;
			bits[2 * y + x / 16] |= v << (2 * (x % 16));
		}
	kg_cursor_image(bits);
}

/* a row is drawn only when its text changes: a redraw every frame tears (the beam meets the half drawn row) */
static void row(int y, const char *label, const char *val)
{
	static char last[24][96];
	char *l = last[(y / 20) % 24];
	if (!strncmp(l, val, sizeof last[0] - 1) && l[sizeof last[0] - 1] == 1) return;
	strncpy(l, val, sizeof last[0] - 1);
	l[sizeof last[0] - 1] = 1;
	gfx_fill(160, y, SCR_W - 176, 16, C_PANEL);
	gfx_text(24, y, label, C_DIM, C_PANEL, FONT_N);
	gfx_text(160, y, val, C_TEXT, C_PANEL, FONT_N);
}

/* ------------------------------------------------------------------ banks
   MiniDexed's: SD:/sysex/voice/NNNNNN_name.syx (and one level of folders in it), numbered by NNNNNN (a
   performance's BankNumber = NNNNNN - 1); else the .syx of /dx7 (or the root), in the order of the directory */
#define MAXB 128
static char bdir[16];
static char bname[MAXB][64];   /* the path in bdir */
static int bnum[MAXB];         /* MiniDexed's number, -1: /dx7 */
#define NTG 8
static int nb;
static struct { int b, v; } sel[NTG];      /* per TG: b -1 INIT VOICE, nb the MIDI bank in RAM; v 0..31 */
static int cur_tg, loaded_b = -2;          /* the TG the keys set; the bank in bank[] */
#define cur_b sel[cur_tg].b
#define cur_v sel[cur_tg].v
static uint8_t bank[4104];
static int bank_len;
static uint8_t midi_bank[4104];
static int midi_bank_ok;
static dx7_tg_t tgs[NTG];
static char status[64] = "";

static int is_syx(const char *n)
{
	size_t l = strlen(n);
	return l > 4 && !strcasecmp(n + l - 4, ".syx");
}

static int numbered(const char *n) { return n[0] >= '0' && n[0] <= '9' ? atoi(n) : -1; }

static void scan_md_dir(const char *sub)
{
	char path[80];
	snprintf(path, sizeof path, "/sysex/voice%s%s", sub[0] ? "/" : "", sub);
	DIR *dp = opendir(path);
	if (!dp) return;
	struct dirent *e;
	while ((e = readdir(dp)) && nb < MAXB) {
		const int n = numbered(e->d_name);
		if (n < 1 || !is_syx(e->d_name) || strlen(sub) + strlen(e->d_name) + 2 > sizeof bname[0]) continue;
		int dup = 0;
		for (int i = 0; i < nb; i++) dup |= bnum[i] == n;   /* MiniDexed: the first one found */
		if (dup) continue;
		snprintf(bname[nb], sizeof bname[0], "%s%s%s", sub, sub[0] ? "/" : "", e->d_name);
		bnum[nb++] = n;
	}
	closedir(dp);
}

static void scan_banks(void)
{
	static const char *dirs[] = { "/dx7", "/DX7", ".", 0 };
	nb = 0;
	/* MiniDexed's banks: the folder, then its folders (one listing at a time: their names first) */
	static char subs[16][40];
	int ns = 0;
	DIR *dp = opendir("/sysex/voice");
	if (dp) {
		struct dirent *e;
		while ((e = readdir(dp)) && ns < 16)
			if (e->d_type == DT_DIR && e->d_name[0] != '.' && strlen(e->d_name) < sizeof subs[0]) strcpy(subs[ns++], e->d_name);
		closedir(dp);
		scan_md_dir("");
		for (int i = 0; i < ns; i++) scan_md_dir(subs[i]);
	}
	if (nb) {
		strcpy(bdir, "/sysex/voice");
		for (int i = 1; i < nb; i++)   /* by number */
			for (int j = i; j > 0 && bnum[j] < bnum[j - 1]; j--) {
				char t[sizeof bname[0]]; int tn = bnum[j];
				memcpy(t, bname[j], sizeof t); memcpy(bname[j], bname[j - 1], sizeof t); memcpy(bname[j - 1], t, sizeof t);
				bnum[j] = bnum[j - 1]; bnum[j - 1] = tn;
			}
		return;
	}
	for (int d = 0; dirs[d] && nb == 0; d++) {
		DIR *dp = opendir(dirs[d]);
		if (!dp) continue;
		struct dirent *e;
		while ((e = readdir(dp)) && nb < MAXB)
			if (is_syx(e->d_name) && strlen(e->d_name) < sizeof bname[0]) { bnum[nb] = -1; strcpy(bname[nb++], e->d_name); }
		closedir(dp);
		snprintf(bdir, sizeof bdir, "%s", dirs[d]);
	}
}

static int load_bank(int b)
{
	bank_len = 0;
	loaded_b = -2;
	if (b == nb) { if (!midi_bank_ok) return -1; memcpy(bank, midi_bank, 4104); bank_len = 4104; loaded_b = b; return 0; }
	char path[96];
	snprintf(path, sizeof path, "%s/%s", bdir, bname[b]);
	FILE *f = fopen(path, "rb");
	if (!f) { snprintf(status, sizeof status, "cannot open %s", path); return -1; }
	bank_len = (int)fread(bank, 1, sizeof bank, f);
	fclose(f);
	if (bank_len != 4104 && bank_len != 4096) { snprintf(status, sizeof status, "%s: %d bytes, not a bank", bname[b], bank_len); bank_len = 0; return -1; }
	loaded_b = b;
	return 0;
}

/* Ф3: the TG and the engine queue belong to the tick interrupt (one writer of the queue; MIDI without the frame's
   jitter). The main loop (UI, SD) hands over: a voice (patch_req + patch_pending per TG), events (ring evq). */
static uint8_t patch_req[NTG][156];
static volatile int patch_pending[NTG], tg_ready;
typedef struct { uint8_t tg, m[3]; } ev_t;   /* tg: one TG, or EV_ANY: the MIDI way (every TG of the channel) */
#define EV_ANY 0xFF
#define EV_ALL_OFF 0xFF   /* m[0]: all notes off */
#define EV_MIX 0xFE       /* m[0]: the TG's vol / pan / send changed */
static ev_t evq[64];
static volatile uint32_t ev_w, ev_r;
static volatile int pc_req[NTG];   /* program change from MIDI: voice + 1, done by the main loop (the bank) */
static volatile int sx_got;        /* 1: a bulk dump in midi_bank, 2: a single voice taken, 3: a parameter */
static volatile int sx_req, sx_req_ch;
static volatile uint8_t last_sx[3];      /* the last parameter change (the status row) */   /* a dump request (Dexed's): 1 the voice, 2 the bank; its channel */

static void post_patch(int t, const uint8_t p[156])
{
	while (patch_pending[t]) ;     /* the next tick takes it (1.3 ms) */
	memcpy(patch_req[t], p, 156);
	patch_pending[t] = 1;
}

static void post_ev(uint8_t tg, uint8_t a, uint8_t b, uint8_t c)
{
	if (ev_w - ev_r >= 64) return;
	ev_t *e = &evq[ev_w & 63];
	e->tg = tg; e->m[0] = a; e->m[1] = b; e->m[2] = c;
	ev_w++;
}

/* the voice of TG t from its bank (loaded into bank[] if another one is there) */
static void voice_of(int t, uint8_t p[156])
{
	const int b = sel[t].b;
	if (b >= 0 && loaded_b != b && load_bank(b) < 0) sel[t].b = -1;
	if (sel[t].b < 0 || !bank_len || dx7_bank_unpack(bank, bank_len, sel[t].v, p) < 0) memcpy(p, dx7_init_voice, 156);
}
static void select_voice_tg(int t)
{
	uint8_t p[156];
	voice_of(t, p);
	post_patch(t, p);
}
static void select_voice(void) { select_voice_tg(cur_tg); }

static void select_bank(int b)
{
	const int last = midi_bank_ok ? nb : nb - 1;
	if (b < -1) b = last;
	if (b > last) b = -1;
	cur_b = b;
	select_voice();
}

/* ------------------------------------------------------------------ MIDI in */
static uint8_t sx[4200];
static int sx_n, in_sx;
static uint8_t msg[3];
static volatile uint8_t last_msg[3];   /* the last message that is not a note on / off (the check screen) */
static int msg_n, msg_need, msg_got;
static volatile unsigned nmidi, nnotes, nsx;

/* in the tick interrupt: no stdio here (main formats the status) */
static void sysex_done(void)
{
	nsx++;
	/* a 32 voice bulk dump: F0 43 0n 09 20 00 <4096> sum F7 (main selects it) */
	if (sx_n == 4104 && sx[1] == 0x43 && sx[3] == 0x09 && !sx_got) {
		memcpy(midi_bank, sx, 4104);
		sx_got = 1;
	/* a single voice: F0 43 0n 00 01 1B <155> sum F7 (VCED: the unpacked order) */
	} else if (sx_n == 163 && sx[1] == 0x43 && sx[3] == 0x00) {
		uint8_t p[156];
		const uint8_t ch[1] = { (uint8_t)(0xB0 | (sx[2] & 15)) };   /* the TGs of the channel 0n */
		memcpy(p, sx + 6, 155); p[155] = 0x3F;
		for (int t = 0; t < NTG; t++) if (dx7_tg_takes(&tgs[t], ch)) dx7_tg_patch(&tgs[t], p);
		sx_got = 2;
	/* a parameter change: F0 43 1n gg pp dd F7, the voice's byte (gg << 7) + pp (Dexed: a uint8, <= 155);
	   the TGs of the channel take it at their next note on */
	} else if (sx_n == 7 && sx[1] == 0x43 && (sx[2] >> 4) == 1) {
		const uint8_t o = (uint8_t)((sx[3] << 7) + sx[4]);
		last_sx[0] = sx[3]; last_sx[1] = sx[4]; last_sx[2] = sx[5];
		const uint8_t ch[1] = { (uint8_t)(0xB0 | (sx[2] & 15)) };
		if (o <= 155)
			for (int t = 0; t < NTG; t++)
				if (dx7_tg_takes(&tgs[t], ch)) {
					uint8_t p[156];
					memcpy(p, tgs[t].patch, 156);
					p[o] = sx[5] & 0x7F;
					dx7_tg_patch(&tgs[t], p);
				}
		sx_got = 3;
	/* a dump request: F0 43 2n 00 F7 (the voice) / F0 43 2n 09 F7 (the bank): the main loop sends it */
	} else if (sx_n == 5 && sx[1] == 0x43 && (sx[2] >> 4) == 2 && (sx[3] == 0 || sx[3] == 9) && !sx_req) {
		sx_req_ch = sx[2] & 15;
		sx_req = sx[3] == 0 ? 1 : 2;
	}
}

static int midi_byte(uint8_t b)   /* 1: a channel message in msg[0..msg_n) for the TGs */
{
	nmidi++;
	if ((MMIO_SW >> 8) & 1) kg_midi_out(b, KG_MIDI_DIN);   /* OSD MIDI thru: to the SAM2695 */
	if (b >= 0xF8) return 0;                                  /* real time */
	if (b == 0xF0) { in_sx = 1; sx_n = 0; }
	if (in_sx) {
		if (sx_n < (int)sizeof sx) sx[sx_n++] = b;
		if (b == 0xF7) { in_sx = 0; sysex_done(); return 0; }
		if (b < 0x80 || b == 0xF0) return 0;
		in_sx = 0;   /* a status byte ends a broken SysEx: handle it below */
	}
	if (b >= 0x80) {
		msg[0] = b; msg_n = 1;
		msg_need = (b >= 0xF0) ? 0 : ((b & 0xE0) == 0xC0) ? 2 : 3;
		return 0;
	}
	if (!msg_need) return 0;
	msg[msg_n++] = b;
	if (msg_n < msg_need) return 0;
	if ((msg[0] & 0xE0) != 0x80) { last_msg[0] = msg[0]; last_msg[1] = msg[1]; last_msg[2] = msg_n > 2 ? msg[2] : 0; }
	const int n = msg_n;
	msg_n = 1;   /* running status (msg[0] stays) */
	if ((msg[0] & 0xF0) == 0xC0) { for (int t = 0; t < NTG; t++) if (dx7_tg_takes(&tgs[t], msg)) pc_req[t] = (msg[1] & 31) + 1; return 0; }
	if ((msg[0] & 0xF0) == 0x90 && msg[2]) nnotes++;
	msg_got = n;
	return 1;
}

static ev_t disp;                  /* the message being given to the TGs, from TG disp_t on */
static volatile int disp_t = NTG;
static int disp_n;

static void tick_tg(void)
{
	if (!tg_ready) return;
	const uint32_t s0 = DX7E(DX7E_SMP_OFS);
	for (int t = 0; t < NTG; t++) if (patch_pending[t]) { dx7_tg_patch(&tgs[t], patch_req[t]); patch_pending[t] = 0; }
	/* the budget: TG work only in the first 40 of the tick's 64 samples (a note on costs ~6: cold caches, its code
	   and tables in the SDRAM); a message goes to the TGs one by one and goes on next tick if the budget ends
	   (a chord on 8 layered TGs takes a few ticks, not one interrupt of 150 samples); room for the worst step */
	dbg_ev = 0;
#define TICK_BUDGET_OK() (DX7E(DX7E_SMP_OFS) - s0 < 40u && dx7q_room() >= 48)   /* > a note on (40, dx7_tg.c) or all off of a TG */
	for (;;) {
		while (disp_t < NTG) {
			if (!TICK_BUDGET_OK()) goto out;
			const int t = disp_t++;
			if (disp.tg != EV_ANY && disp.tg != t) continue;
			if (disp.m[0] == EV_ALL_OFF) dx7_tg_all_off(&tgs[t]);
			else if (disp.m[0] == EV_MIX) dx7_tg_mix(&tgs[t]);
			else dx7_tg_midi(&tgs[t], disp.m, disp_n);
		}
		if (!TICK_BUDGET_OK()) break;
		if (ev_r != ev_w) { disp = evq[ev_r & 63]; ev_r++; disp_n = 3; disp_t = 0; dbg_ev++; continue; }
		const int b = kg_midi_in();
		if (b < 0) break;
		if (midi_byte((uint8_t)b)) { disp.tg = EV_ANY; memcpy(disp.m, msg, 3); disp_n = msg_got; disp_t = 0; dbg_ev++; }
	}
out:
	const uint32_t s1 = DX7E(DX7E_SMP_OFS);
	for (int t = 0; t < NTG; t++) dx7_tg_tick(&tgs[t]);
	dbg_mod = (DX7E(DX7E_SMP_OFS) - s1) | (s1 - s0) << 16;
}

/* ------------------------------------------------------------------ performances (MiniDexed's files, dx7_perf.h)
   1 = SD:/performance.ini ("Default"), the others SD:/performance/NNNNNN_Name.ini (the performance banks of
   MiniDexed, its folders in performance/, not yet) */
#define MAXP 128
static struct { int num; char name[40]; } perf[MAXP];
static int np, cur_p = -1;
static dx7_perf_t cur_perf;          /* the last loaded (what the core does not use is saved back as it was) */
static int rvb = 1;
static char ptext[16384];

static void perf_path(int i, char *path, int n)
{
	if (perf[i].num == 1 && !strcmp(perf[i].name, "Default")) snprintf(path, (size_t)n, "/performance.ini");
	else snprintf(path, (size_t)n, "/performance/%06d_%s.ini", perf[i].num, perf[i].name);
}

static void scan_perfs(void)
{
	np = 0;
	FILE *f = fopen("/performance.ini", "rb");
	if (f) { fclose(f); perf[np].num = 1; strcpy(perf[np++].name, "Default"); }
	DIR *dp = opendir("/performance");
	if (dp) {
		struct dirent *e;
		while ((e = readdir(dp)) && np < MAXP) {
			const char *n = e->d_name;
			const size_t l = strlen(n);
			const int num = numbered(n);
			if (num < 2 || l < 12 || l - 11 >= sizeof perf[0].name || n[6] != '_' || strcasecmp(n + l - 4, ".ini")) continue;
			perf[np].num = num;
			memcpy(perf[np].name, n + 7, l - 11); perf[np].name[l - 11] = 0;
			np++;
		}
		closedir(dp);
	}
	for (int i = 1; i < np; i++)
		for (int j = i; j > 0 && perf[j].num < perf[j - 1].num; j--) { __typeof__(perf[0]) t = perf[j]; perf[j] = perf[j - 1]; perf[j - 1] = t; }
}

/* the TGs and the reverb from p: the tick stops for it (the main loop writes the queue meanwhile) */
static void perf_apply(const dx7_perf_t *p)
{
	post_ev(EV_ANY, EV_ALL_OFF, 0, 0);
	while (ev_r != ev_w || disp_t < NTG) ;   /* the tick gives it to every TG */
	tg_ready = 0;                            /* the next tick does nothing until the end */
	for (int t = 0; t < NTG; t++) {
		const dx7_perf_tg_t *g = &p->tg[t];
		dx7_tg_t *x = &tgs[t];
		patch_pending[t] = 0;
		x->off = g->channel == 0;
		x->channel = g->channel > 16 ? -1 : g->channel - 1;
		x->vol = g->volume; x->pan = g->pan; x->send = g->send;
		x->note_lo = g->note_lo; x->note_hi = g->note_hi; x->shift = g->shift;
		x->bend_range = g->pb_range < 0 ? 0 : g->pb_range > 12 ? 12 : g->pb_range;
		x->bend_step = g->pb_step < 0 ? 0 : g->pb_step > 12 ? 12 : g->pb_step;
		x->tune = g->detune; x->mono = g->mono;
		const int rg[4] = { g->mw_range, g->fc_range, g->bc_range, g->at_range };
		const int tg4[4] = { g->mw_target, g->fc_target, g->bc_target, g->at_target };
		dx7_fmmod_t *m[4] = { &x->ctrl.wheel, &x->ctrl.foot, &x->ctrl.breath, &x->ctrl.at };
		for (int k = 0; k < 4; k++) {
			const int tk = tg4[k] < 0 || tg4[k] > 7 ? 0 : tg4[k];
			*m[k] = (dx7_fmmod_t){ rg[k] < 0 || rg[k] > 99 ? 0 : rg[k], tk & 1, (tk >> 1) & 1, (tk >> 2) & 1 };
		}
		dx7_ctrl_refresh(&x->ctrl);
		/* the voice: VoiceData, else its bank and number */
		int b = -1;
		for (int i = 0; i < nb; i++) if (bnum[i] == g->bank + 1) b = i;
		if (b < 0 && nb && bnum[0] < 0 && g->bank < nb) b = g->bank;   /* /dx7: the order of the folder */
		sel[t].b = b; sel[t].v = g->voice & 31;
		uint8_t v[156];
		if (g->has_voice) memcpy(v, g->voice_data, 156); else voice_of(t, v);
		dx7_tg_patch(x, v);
		dx7_tg_gains(x);
		dx7_tg_mix(x);
		dx7_tg_tune(x);
		dx7_tg_pbase(x);
	}
	int en, fb, d1, w;
	dx7_perf_reverb(p, &en, &fb, &d1, &w);
	rvb = en;
	DX7E(DX7E_RVP_OFS) = (uint32_t)fb | (uint32_t)d1 << 16;
	DX7E(DX7E_RVW_OFS) = (uint32_t)w;
	DX7E(DX7E_RVB_OFS) = (uint32_t)rvb;
	tg_ready = 1;
}

static int perf_load(int i)
{
	char path[80];
	perf_path(i, path, sizeof path);
	FILE *f = fopen(path, "rb");
	if (!f) { snprintf(status, sizeof status, "cannot open %s", path); return -1; }
	const int n = (int)fread(ptext, 1, sizeof ptext - 1, f);
	fclose(f);
	ptext[n < 0 ? 0 : n] = 0;
	dx7_perf_defaults(&cur_perf);
	const int k = dx7_perf_parse(&cur_perf, ptext);
	perf_apply(&cur_perf);
	cur_p = i;
	snprintf(status, sizeof status, "performance %d: %d keys", perf[i].num, k);
	return 0;
}

/* the TGs now -> a new file (never over one): performance/NNNNNN_DX7x8.ini, NNNNNN = the last + 1 */
static void perf_save(void)
{
	dx7_perf_t p = cur_perf;   /* what the core does not use: as loaded (or MiniDexed's defaults) */
	if (cur_p < 0) dx7_perf_defaults(&p);
	for (int t = 0; t < NTG; t++) {
		dx7_perf_tg_t *g = &p.tg[t];
		const dx7_tg_t *x = &tgs[t];
		g->bank = sel[t].b >= 0 && sel[t].b < nb ? (bnum[sel[t].b] > 0 ? bnum[sel[t].b] - 1 : sel[t].b) : 0;
		g->voice = sel[t].v;
		g->channel = x->off ? 0 : x->channel < 0 ? 255 : x->channel + 1;
		g->volume = x->vol; g->pan = x->pan; g->detune = x->tune; g->send = x->send;
		g->note_lo = x->note_lo; g->note_hi = x->note_hi; g->shift = x->shift;
		g->pb_range = x->bend_range; g->pb_step = x->bend_step; g->mono = x->mono;
		const dx7_fmmod_t *m[4] = { &x->ctrl.wheel, &x->ctrl.foot, &x->ctrl.breath, &x->ctrl.at };
		int *rg[4] = { &g->mw_range, &g->fc_range, &g->bc_range, &g->at_range };
		int *tg4[4] = { &g->mw_target, &g->fc_target, &g->bc_target, &g->at_target };
		for (int k = 0; k < 4; k++) { *rg[k] = m[k]->range; *tg4[k] = (m[k]->pitch ? 1 : 0) | (m[k]->amp ? 2 : 0) | (m[k]->eg ? 4 : 0); }
		g->has_voice = 1;
		memcpy(g->voice_data, x->patch, 156);   /* as MiniDexed saves: the voice itself */
	}
	p.rv_enable = rvb;
	int num = 2;
	for (int i = 0; i < np; i++) if (perf[i].num >= num) num = perf[i].num + 1;
	mkdir("/performance", 0777);
	char path[80];
	snprintf(path, sizeof path, "/performance/%06d_DX7x8.ini", num);
	const int n = dx7_perf_format(&p, ptext, sizeof ptext);
	FILE *f = fopen(path, "wb");
	if (!f || (int)fwrite(ptext, 1, (size_t)n, f) != n) { if (f) fclose(f); snprintf(status, sizeof status, "cannot write %s", path); return; }
	fclose(f);
	snprintf(status, sizeof status, "saved %s", path + 13);
	scan_perfs();
	for (int i = 0; i < np; i++) if (perf[i].num == num) cur_p = i;
	cur_perf = p;
}

/* ------------------------------------------------------------------ SysEx out (to the PC: USB MIDI, as Dexed's
   "DX7 out"): the voice of a TG (VCED, 163 bytes) or its bank (32 voices, 4104 bytes), on channel n */
static void sx_out(const uint8_t *d, int n) { for (int i = 0; i < n; i++) kg_midi_out(d[i], KG_MIDI_USB); }
static uint8_t sx_sum(const uint8_t *d, int n) { unsigned s = 0; for (int i = 0; i < n; i++) s += d[i]; return (uint8_t)(-s & 0x7F); }

static void send_voice(int t, int n)
{
	static uint8_t m[163];
	m[0] = 0xF0; m[1] = 0x43; m[2] = (uint8_t)(n & 15); m[3] = 0x00; m[4] = 0x01; m[5] = 0x1B;
	for (int i = 0; i < 155; i++) m[6 + i] = tgs[t].patch[i] & 0x7F;
	m[161] = sx_sum(m + 6, 155); m[162] = 0xF7;
	sx_out(m, 163);
	char name[11];
	dx7_voice_name(tgs[t].patch, name);
	snprintf(status, sizeof status, "voice out: TG%d '%s', channel %d", t + 1, name, n + 1);
}

static void send_bank(int t, int n)
{
	static uint8_t m[4104];
	const int b = sel[t].b;
	if (b >= 0 && loaded_b != b) load_bank(b);
	m[0] = 0xF0; m[1] = 0x43; m[2] = (uint8_t)(n & 15); m[3] = 0x09; m[4] = 0x20; m[5] = 0x00;
	if (b >= 0 && loaded_b == b && bank_len) memcpy(m + 6, bank_len == 4104 ? bank + 6 : bank, 4096);
	else for (int v = 0; v < 32; v++) dx7_voice_pack(dx7_init_voice, m + 6 + v * 128);   /* no bank: INIT VOICE x 32 */
	for (int i = 6; i < 4102; i++) m[i] &= 0x7F;
	m[4102] = sx_sum(m + 6, 4096); m[4103] = 0xF7;
	sx_out(m, 4104);
	snprintf(status, sizeof status, "bank out: TG%d's, channel %d", t + 1, n + 1);
}

int main(void)
{
	for (unsigned i = 0; i < sizeof pal / sizeof pal[0]; i++) kg_palette((int)i, pal[i]);
	gfx_fill(0, 0, SCR_W, SCR_H, C_BG);
	gfx_fill(8, 8, SCR_W - 16, SCR_H - 16, C_PANEL);
	gfx_rect(8, 8, SCR_W - 16, SCR_H - 16, C_FRAME);
	gfx_text(24, 20, "DX7 x8", C_ACCENT, C_PANEL, FONT_B);
	gfx_text(88, 20, "- F2 engine check", C_TEXT, C_PANEL, FONT_N);
	gfx_text(24, SCR_H - 44, "1-8 TG  L/R voice  Up/Dn bank  C channel  [ ] pan  , . vol  Space C4  A all off  T tone  - = mix", C_DIM, C_PANEL, FONT_S);
	gfx_text(24, SCR_H - 30, "R reverb  ; ' send  V / B: voice / bank out (USB MIDI)   SysEx in: bank, voice, parameter, request", C_DIM, C_PANEL, FONT_S);
	cursor_arrow();
	kg_mouse_bounds(SCR_W, SCR_H);

	const int bench = kg_bench();
	uint32_t ctrl = DX7E_RUN;
	DX7E(DX7E_TICK_OFS) = 64;
	int mix = 3;
	DX7E(DX7E_MIX_OFS) = (uint32_t)mix;
	dx7_mod_init();
	for (int t = 0; t < NTG; t++) {
		dx7_tg_init(&tgs[t], t, 16 * t, 16);
		tgs[t].off = t != 0;   /* TG1 omni, the others off */
		tgs[t].send = 20; dx7_tg_gains(&tgs[t]);   /* a little reverb until the performances (Ф3 step 6) */
		sel[t].v = t;
	}
	/* the reverb: Freeverb room 0.5, damp 0.2 (the engine's defaults), wet 0.5 */
	DX7E(DX7E_RVW_OFS) = 16384;
	DX7E(DX7E_RVB_OFS) = 1;
	DX7E(DX7E_CTRL_OFS) = ctrl;   /* the tick starts: its interrupt follows at once (no late tick from the init) */
	irq_on();

	scan_banks();
	tg_ready = 1;
	for (int t = 0; t < NTG; t++) { sel[t].b = nb ? 0 : -1; select_voice_tg(t); post_ev((uint8_t)t, EV_MIX, 0, 0); }
	scan_perfs();
	if (np && !strcmp(perf[0].name, "Default")) perf_load(0);   /* MiniDexed starts with its performance.ini */

	char buf[96];
	int test_note = 0;
	for (uint32_t frame = 0;; frame++) {
		kg_input_poll();
		kg_key_t k;
		while (kg_key_get(&k)) {
			if (k.type == KG_KEY_UP) continue;
			switch (k.usage) {
			case 0x4F: cur_v = (cur_v + 1) & 31; select_voice(); break;     /* Right */
			case 0x50: cur_v = (cur_v + 31) & 31; select_voice(); break;    /* Left */
			case 0x52: select_bank(cur_b - 1); break;                       /* Up */
			case 0x51: select_bank(cur_b + 1); break;                       /* Down */
			default:
				if (k.type != KG_KEY_DOWN) break;
				if (k.ch == 't' || k.ch == 'T') { ctrl ^= DX7E_TONE; DX7E(DX7E_CTRL_OFS) = ctrl; }
				if (k.ch == 'a' || k.ch == 'A') post_ev(EV_ANY, EV_ALL_OFF, 0, 0);
				if (k.ch == 'r' || k.ch == 'R') { rvb = !rvb; DX7E(DX7E_RVB_OFS) = (uint32_t)rvb; }
				if ((k.ch == 'p' || k.ch == 'P') && np) perf_load(cur_p + 1 < np ? cur_p + 1 : 0);
				if ((k.ch == 'o' || k.ch == 'O') && np) perf_load(cur_p > 0 ? cur_p - 1 : np - 1);
				if (k.ch == 'w' || k.ch == 'W') perf_save();
				if (k.ch == 'v' || k.ch == 'V') send_voice(cur_tg, tgs[cur_tg].channel < 0 ? 0 : tgs[cur_tg].channel);
				if (k.ch == 'b' || k.ch == 'B') send_bank(cur_tg, tgs[cur_tg].channel < 0 ? 0 : tgs[cur_tg].channel);
				if (k.ch >= '1' && k.ch <= '8') cur_tg = k.ch - '1';
				if (k.ch == 'c' || k.ch == 'C') {   /* off -> omni -> 1 .. 16 -> off */
					dx7_tg_t *t = &tgs[cur_tg];
					if (t->off) { post_ev((uint8_t)cur_tg, EV_ALL_OFF, 0, 0); t->channel = -1; t->off = 0; }
					else if (t->channel < 15) t->channel++;
					else { t->off = 1; post_ev((uint8_t)cur_tg, EV_ALL_OFF, 0, 0); }
				}
				if (k.ch == '[' || k.ch == ']' || k.ch == ',' || k.ch == '.' || k.ch == ';' || k.ch == '\'') {
					dx7_tg_t *t = &tgs[cur_tg];
					if (k.ch == '[') t->pan = t->pan > 8 ? t->pan - 8 : 0;
					if (k.ch == ']') t->pan = t->pan < 119 ? t->pan + 8 : 127;
					if (k.ch == ',') t->vol = t->vol > 8 ? t->vol - 8 : 0;
					if (k.ch == '.') t->vol = t->vol < 119 ? t->vol + 8 : 127;
					if (k.ch == ';') t->send = t->send > 10 ? t->send - 10 : 0;
					if (k.ch == '\'') t->send = t->send < 89 ? t->send + 10 : 99;
					dx7_tg_gains(t);
					post_ev((uint8_t)cur_tg, EV_MIX, 0, 0);
				}
				if (k.ch == '-' && mix < 7) DX7E(DX7E_MIX_OFS) = (uint32_t)++mix;   /* quieter */
				if (k.ch == '=' && mix > 0) DX7E(DX7E_MIX_OFS) = (uint32_t)--mix;   /* louder (0: Dexed's level) */
				if (k.ch == ' ') {
					const dx7_tg_t *t = &tgs[cur_tg];
					post_ev((uint8_t)cur_tg, (uint8_t)((test_note ? 0x80 : 0x90) | (t->channel < 0 ? 0 : t->channel)), 60, 100);
					test_note = !test_note;
				}
				break;
			}
		}
		for (int t = 0; t < NTG; t++) if (pc_req[t]) { sel[t].v = pc_req[t] - 1; pc_req[t] = 0; select_voice_tg(t); }
		if (sx_got == 1) { midi_bank_ok = 1; snprintf(status, sizeof status, "bulk dump in: the MIDI bank"); select_bank(nb); sx_got = 0; }
		if (sx_got == 2) { snprintf(status, sizeof status, "single voice in"); sx_got = 0; }
		if (sx_got == 3) { snprintf(status, sizeof status, "parameter in: %02X %02X = %d", last_sx[0], last_sx[1], last_sx[2]); sx_got = 0; }
		if (sx_req) {   /* Dexed's request: the first TG of the channel, else the current one */
			const uint8_t ch[1] = { (uint8_t)(0xB0 | sx_req_ch) };
			int t = cur_tg;
			for (int i = NTG - 1; i >= 0; i--) if (dx7_tg_takes(&tgs[i], ch)) t = i;
			if (sx_req == 1) send_voice(t, sx_req_ch); else send_bank(t, sx_req_ch);
			sx_req = 0;
		}
		const kg_mouse_t *m = kg_mouse();
		kg_cursor_at(m->x, m->y, 1);

		if (bench) {
			/* a chord of 0.5 s, then its release */
			static const uint8_t keys[] = { 48, 60, 64, 67 };
			for (unsigned i = 0; i < sizeof keys; i++) {
				if (frame == 1) post_ev(EV_ANY, 0x90, keys[i], 100);
				if (frame == 31) post_ev(EV_ANY, 0x80, keys[i], 0);
			}
			/* the load: 24 notes at once on a patch with a moving pitch EG, LFO AM 99 (AMS 1..3) and vibrato;
			   ISS marks 3 -> 4: the tick's cost, queue lost must stay 0 */
			if (frame == 32) {
				uint8_t p[156];
				memcpy(p, dx7_init_voice, 156);
				for (int op = 0; op < 6; op++) { p[op * 21 + 14] = (uint8_t)(op % 3 + 1); p[op * 21 + 16] = op ? 60 : 99; }
				p[134] = 31;   /* algorithm 32: 6 carriers */
				for (int k = 0; k < 4; k++) { p[126 + k] = 30; }
				p[130] = 70; p[131] = 30; p[132] = 60; p[133] = 50;
				p[137] = 40; p[138] = 0; p[139] = 50; p[140] = 99; p[142] = 4; p[143] = 3;
				post_patch(0, p);
				kg_mark(3);
			}
			for (int i = 0; i < 24; i++) {
				if (frame == 33) post_ev(EV_ANY, 0x90, (uint8_t)(36 + i * 2), 100);
				if (frame == 50) post_ev(EV_ANY, 0x80, (uint8_t)(36 + i * 2), 0);
			}
			if (frame == 58) kg_mark(4);
			/* 8 TG at once: all omni, voices 1..8 of the bank, panned left to right; a chord of 4 = 32 voices */
			if (frame == 60) {
				for (int t = 0; t < NTG; t++) {
					tgs[t].off = 0; tgs[t].channel = -1; tgs[t].pan = t * 127 / 7; tgs[t].send = 40; dx7_tg_gains(&tgs[t]);
					sel[t].v = t; select_voice_tg(t);
					post_ev((uint8_t)t, EV_MIX, 0, 0);
				}
				kg_mark(5);
			}
			for (unsigned i = 0; i < sizeof keys; i++) {
				if (frame == 62) post_ev(EV_ANY, 0x90, keys[i], 100);
				if (frame == 82) post_ev(EV_ANY, 0x80, keys[i], 0);
			}
			if (frame == 88) kg_mark(6);
			/* performances: the setup saved as a new one, then loaded back (an SD image: iss --sd) */
			if (frame == 95) { printf("perf: %d found, current %d\n", np, cur_p >= 0 ? perf[cur_p].num : 0); perf_save(); printf("perf: %s\n", status); }
			if (frame == 97 && cur_p >= 0) { perf_load(cur_p); printf("perf: %s, TG2 pan %d send %d\n", status, tgs[1].pan, tgs[1].send); }
		}

		char name[11];
		const dx7_tg_t *ct = &tgs[cur_tg];
		dx7_voice_name(ct->patch, name);
		if (cur_b < 0) snprintf(buf, sizeof buf, "INIT VOICE (%d banks in %s)", nb, nb ? bdir : "-");
		else if (cur_b == nb) snprintf(buf, sizeof buf, "the MIDI bulk dump");
		else snprintf(buf, sizeof buf, "%d / %d  %s/%s", cur_b + 1, nb, bdir, bname[cur_b]);
		row(60, "bank", buf);
		if (cur_p >= 0) snprintf(buf, sizeof buf, "%d  %s   (%d found; P / O: next / previous, W: save as new)", perf[cur_p].num, perf[cur_p].name, np);
		else snprintf(buf, sizeof buf, "-   (%d found; P / O: next / previous, W: save as new)", np);
		row(40, "performance", buf);
		snprintf(buf, sizeof buf, "TG%d  %2d  %s  algorithm %d  feedback %d", cur_tg + 1, cur_v + 1, name, ct->patch[134] + 1, ct->patch[135]);
		row(80, "voice", buf);
		{
			int keys = 0; unsigned long st = 0;
			for (int t = 0; t < NTG; t++) { keys += dx7_tg_active(&tgs[t]); st += tgs[t].steals; }
			snprintf(buf, sizeof buf, "%d keys, %lu stolen, bend %d%s", keys, st, ct->bend, ct->sustain ? ", sustain" : "");
		}
		row(100, "notes", buf);
		const uint32_t st = DX7E(DX7E_FMST_OFS), smp = DX7E(DX7E_SMP_OFS);
		snprintf(buf, sizeof buf, "queue %lu free, %lu lost, %lu late; %lu ticks", (unsigned long)DX7E(DX7E_CFREE_OFS),
		         (unsigned long)(st & 0xffff), (unsigned long)(st >> 16), (unsigned long)ticks);
		row(120, "engine", buf);
		snprintf(buf, sizeof buf, "%u bytes, %u notes, %u SysEx, lost %lu", nmidi, nnotes, nsx, (unsigned long)kg_midi_lost());
		row(140, "MIDI in", buf);
		snprintf(buf, sizeof buf, "tone %s   reverb %s, late blocks %lu", (ctrl & DX7E_TONE) ? "on (750 Hz)" : "off",
		         rvb ? "on" : "off", (unsigned long)DX7E(DX7E_RVB_OFS));
		row(160, "tone, reverb", buf);
		snprintf(buf, sizeof buf, "voice sum >> %d   (- / =; 0 = Dexed's level, may clip)", mix);
		row(200, "mix", buf);
		row(180, "status", status[0] ? status : "-");
		snprintf(buf, sizeof buf, "last %02X %02X %02X  wheel %d  pitch_mod %d  lfop %ld",
		         last_msg[0], last_msg[1], last_msg[2], ct->ctrl.modwheel_cc, ct->ctrl.pitch_mod, (long)ct->mod_out.lfop);
		row(220, "control", buf);
		for (int t = 0; t < NTG; t++) {
			const dx7_tg_t *g = &tgs[t];
			char tn[11], chs[8], lab[8];
			dx7_voice_name(g->patch, tn);
			if (g->off) strcpy(chs, "off"); else if (g->channel < 0) strcpy(chs, "omni"); else snprintf(chs, sizeof chs, "ch %d", g->channel + 1);
			snprintf(lab, sizeof lab, "TG%d", t + 1);
			snprintf(buf, sizeof buf, "%c %-5s %2d %s  vol %3d pan %3d rev %2d  keys %2d", t == cur_tg ? '>' : ' ', chs,
			         sel[t].v + 1, tn, g->vol, g->pan, g->send, dx7_tg_active(g));
			row(250 + 20 * t, lab, buf);
		}

		if (bench && frame == 3) kg_shot("f2");
		if (bench && frame == 70) kg_shot("f8");
		if (bench && frame == 112) {
			printf("F2 frames %lu samples %lu ticks %lu banks %d voice '%s' queue lost %lu; the longest tick %lu samples (tick %lu)\n",
			       (unsigned long)frame + 1, (unsigned long)smp, (unsigned long)ticks, nb, name, (unsigned long)(st & 0xffff),
			       (unsigned long)irq_max, (unsigned long)irq_max_tick);
			printf("  that tick: %lu events, events+MIDI %lu samples, mod %lu samples\n", (unsigned long)irq_max_ev,
			       (unsigned long)(irq_max_mod >> 16), (unsigned long)(irq_max_mod & 0xffff));
			kg_exit(0);
		}
		kg_vsync();
	}
}
