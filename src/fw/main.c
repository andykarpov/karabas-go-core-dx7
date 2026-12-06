/* The DX7 x8 core (docs/PLAN.md): 8 TG of 16 voices each (TX816) play from the USB MIDI input by their channels;
   the voices come from the .syx banks on the SD card (MiniDexed's /sysex/voice, else /dx7 or the root; the ISS
   bench: its file table), a bulk dump sent over MIDI (a bank in RAM) or a single voice dump; INIT VOICE without
   any. The performances in MiniDexed's files (dx7_perf.h), SysEx in / out (Dexed), the reverb.
   Ф4: the UI (ui_*.c: PERFORMANCE / VOICE / LIBRARY) over this state (dx7_app.h).
   The OSD "MIDI thru" sends the MIDI input to the SAM2695 too (Ф1).
   In the bench (ISS / Verilator, kg_bench) it plays chords, loads the engine, saves / loads a performance, drives
   the UI with a mouse script (ui_bench) and saves shots. */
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
#include "dx7_app.h"
#include "ui.h"
#include "ui_screens.h"
#include <sys/stat.h>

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

/* ------------------------------------------------------------------ banks
   MiniDexed's: SD:/sysex/voice/NNNNNN_name.syx (and one level of folders in it), numbered by NNNNNN (a
   performance's BankNumber = NNNNNN - 1); else the .syx of /dx7 (or the root), in the order of the directory */
char bdir[16];
char bname[MAXB][64];          /* the path in bdir */
int bnum[MAXB];                /* MiniDexed's number, -1: /dx7 */
int nb;
struct app_sel sel[NTG];       /* per TG: b -1 INIT VOICE, nb the MIDI bank in RAM; v 0..31 */
int cur_tg;                    /* the TG the screens show */
static int loaded_b = -2;      /* the bank in bank[] */
static uint8_t bank[4104];
static int bank_len;
static uint8_t midi_bank[4104];
static int midi_bank_ok;
dx7_tg_t tgs[NTG];
char status[64] = "";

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
void app_voice(int t, int b, int v)
{
	sel[t].b = b; sel[t].v = v & 31;
	select_voice_tg(t);
}
void app_patch(int t, const uint8_t p[156]) { post_patch(t, p); }

/* ------------------------------------------------------------------ a TG's settings from the UI: the main loop
   computes the gains / the tune (float: not in the tick) into set_req, the tick takes them whole */
app_tg_t app_tg[NTG];
static struct { app_tg_t a; uint32_t g_l, g_r, g_s, fk[4]; int fbyp; int32_t mt; } set_req[NTG];
static volatile int set_pending[NTG];
static int set_dirty[NTG];
static dx7_tg_t scratch;   /* dx7_tg_gains / dx7_tg_tune on the values only */

void app_tg_changed(int t) { set_dirty[t] = 1; }

void app_sync(void)
{
	for (int t = 0; t < NTG; t++) {
		const dx7_tg_t *x = &tgs[t];
		app_tg_t *a = &app_tg[t];
		a->off = x->off; a->channel = x->channel; a->lo = x->note_lo; a->hi = x->note_hi; a->shift = x->shift;
		a->vol = x->vol; a->pan = x->pan; a->send = x->send; a->tune = x->tune; a->br = x->bend_range; a->bs = x->bend_step;
		a->mono = x->mono; a->porta = x->porta_time; a->gliss = x->porta_gliss;
		a->cutoff = x->cutoff; a->reso = x->reso;
		a->m[0] = x->ctrl.wheel; a->m[1] = x->ctrl.foot; a->m[2] = x->ctrl.breath; a->m[3] = x->ctrl.at;
		set_dirty[t] = 0;
	}
}

void app_frame(void)
{
	for (int t = 0; t < NTG; t++) {
		if (!set_dirty[t] || set_pending[t]) continue;
		const app_tg_t *a = &app_tg[t];
		scratch.vol = a->vol; scratch.pan = a->pan; scratch.send = a->send; scratch.tune = a->tune;
		scratch.cutoff = a->cutoff; scratch.reso = a->reso;
		dx7_tg_gains(&scratch); dx7_tg_tune(&scratch);
		set_req[t].a = *a;
		set_req[t].g_l = scratch.g_l; set_req[t].g_r = scratch.g_r; set_req[t].g_s = scratch.g_s;
		set_req[t].mt = scratch.master_tune;
		memcpy(set_req[t].fk, scratch.fk, sizeof scratch.fk); set_req[t].fbyp = scratch.fbyp;
		set_pending[t] = 1;
		set_dirty[t] = 0;
	}
}

/* in the tick: 1 = taken (0: no room in the queue for the notes off yet) */
static int set_take(int t)
{
	dx7_tg_t *x = &tgs[t];
	const app_tg_t *a = &set_req[t].a;
	if (a->off != x->off || a->channel != x->channel || a->lo != x->note_lo || a->hi != x->note_hi || a->shift != x->shift
	    || a->mono != x->mono) {
		if (dx7q_room() < 48) return 0;
		dx7_tg_all_off(x);   /* the keys down would not find their notes (the mono mode: Synth_Dexed's notesOff too) */
		x->mv = -1;
	}
	x->mono = a->mono; x->porta_time = a->porta; x->porta_gliss = a->gliss;
	x->cutoff = a->cutoff; x->reso = a->reso;
	memcpy(x->fk, set_req[t].fk, sizeof x->fk); x->fbyp = set_req[t].fbyp;
	x->off = a->off; x->channel = a->channel; x->note_lo = a->lo; x->note_hi = a->hi; x->shift = a->shift;
	x->vol = a->vol; x->pan = a->pan; x->send = a->send; x->tune = a->tune;
	x->bend_range = a->br; x->bend_step = a->bs;
	x->ctrl.wheel = a->m[0]; x->ctrl.foot = a->m[1]; x->ctrl.breath = a->m[2]; x->ctrl.at = a->m[3];
	dx7_ctrl_refresh(&x->ctrl);
	x->g_l = set_req[t].g_l; x->g_r = set_req[t].g_r; x->g_s = set_req[t].g_s; x->master_tune = set_req[t].mt;
	dx7_tg_mix(x);
	dx7_tg_pbase(x);
	return 1;
}

void app_levels(uint16_t pk[NTG])
{
	for (int w = 0; w < NTG / 2; w++) {
		const uint32_t x = DX7E(DX7E_PEAK_OFS + 4u * (uint32_t)w);
		pk[2 * w] = (uint16_t)x; pk[2 * w + 1] = (uint16_t)(x >> 16);
	}
	DX7E(DX7E_PEAK_OFS) = 0;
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

#ifndef PORTA_BUDGET
#define PORTA_BUDGET 64   /* PITCH writes a tick (~10 voices): ISS, 8 TGs x 8 notes gliding at time 99 + 64 note ons in one tick = 64 samples */
#endif
static ev_t disp;                  /* the message being given to the TGs, from TG disp_t on */
static volatile int disp_t = NTG;
static int disp_n;

static void tick_tg(void)
{
	if (!tg_ready) return;
	const uint32_t s0 = DX7E(DX7E_SMP_OFS);
	for (int t = 0; t < NTG; t++) if (patch_pending[t]) { dx7_tg_patch(&tgs[t], patch_req[t]); patch_pending[t] = 0; }
	for (int t = 0; t < NTG; t++) if (set_pending[t] && set_take(t)) set_pending[t] = 0;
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
	/* the portamento's PITCH writes have a budget (the worst: 128 voices gliding); the TG that starts turns */
	static int t0;
	dx7_porta_budget = PORTA_BUDGET;
	for (int k = 0; k < NTG; k++) dx7_tg_tick(&tgs[(t0 + k) & (NTG - 1)]);
	t0 = (t0 + 1) & (NTG - 1);
	dbg_mod = (DX7E(DX7E_SMP_OFS) - s1) | (s1 - s0) << 16;
}

/* ------------------------------------------------------------------ performances (MiniDexed's files, dx7_perf.h; its
   performanceconfig.cpp): the banks are the folders SD:/performance/NNN_Name (NNN 001..128, the folder name < 26
   chars); the first one, 001 or else /performance itself, has SD:/performance.ini ("Default") as its performance 1;
   the others are <bank>/NNNNNN_Name.ini. The flat /performance (the core before Ф6-2) is a bank too, "performance",
   when it has files or there is no 001. Save as: at the end of the bank of the loaded one, as MiniDexed. */
struct app_perf perf[MAXP];
int np, cur_p = -1;
struct app_pbank pbank[MAXPB];
int npb, perf_bank = -1, pdef, cur_pb = -1, cur_pnum;
char cur_pname[40];
dx7_perf_t cur_perf;                 /* the last loaded (what the core does not use is saved back as it was) */
static char ptext[16384];

static void bank_dir(int b, char *d, int n)
{
	if (b < 0 || b >= npb || !pbank[b].num) snprintf(d, (size_t)n, "/performance");
	else snprintf(d, (size_t)n, "/performance/%03d_%s", pbank[b].num, pbank[b].name);
}

static void perf_file(int b, int num, const char *name, char *path, int n)
{
	if (b == pdef && num == 1 && !strcmp(name, "Default")) { snprintf(path, (size_t)n, "/performance.ini"); return; }
	char d[48];
	bank_dir(b, d, sizeof d);
	snprintf(path, (size_t)n, "%s/%06d_%s.ini", d, num, name);
}

/* NNNNNN_Name.ini: its number (>= min; -1: not one), the name into nm */
static int perf_entry(const char *n, int min, char *nm)
{
	const size_t l = strlen(n);
	const int num = numbered(n);
	if (num < min || l < 12 || l - 11 >= sizeof perf[0].name || n[6] != '_' || strcasecmp(n + l - 4, ".ini")) return -1;
	if (nm) { memcpy(nm, n + 7, l - 11); nm[l - 11] = 0; }
	return num;
}

static void scan_pbanks(void)
{
	static struct app_pbank f[MAXPB];
	int nf = 0, flat = 0, has1 = 0;
	DIR *dp = opendir("/performance");
	if (dp) {
		struct dirent *e;
		while ((e = readdir(dp))) {
			const char *n = e->d_name;
			const size_t l = strlen(n);
			if (e->d_type != DT_DIR) { flat |= perf_entry(n, 1, 0) >= 0; continue; }
			const int k = numbered(n);
			if (l <= 4 || l >= 26 || n[3] != '_' || k < 1 || k > 128 || nf >= MAXPB - 1) continue;
			int dup = 0;
			for (int i = 0; i < nf; i++) dup |= f[i].num == k;   /* MiniDexed: the first one found */
			if (dup) continue;
			f[nf].num = k; strcpy(f[nf].name, n + 4); nf++;
			has1 |= k == 1;
		}
		closedir(dp);
	}
	for (int i = 1; i < nf; i++)
		for (int j = i; j > 0 && f[j].num < f[j - 1].num; j--) { struct app_pbank t = f[j]; f[j] = f[j - 1]; f[j - 1] = t; }
	npb = 0;
	if (flat || !has1) { pbank[0].num = 0; strcpy(pbank[0].name, "performance"); npb = 1; }
	for (int i = 0; i < nf; i++) pbank[npb++] = f[i];
	pdef = 0;
	for (int b = 0; b < npb; b++) if (pbank[b].num == 1) pdef = b;
}

void perf_list(int b)
{
	np = 0;
	perf_bank = b;
	if (b == pdef) {
		FILE *f = fopen("/performance.ini", "rb");
		if (f) { fclose(f); perf[np].num = 1; strcpy(perf[np++].name, "Default"); }
	}
	char d[48];
	bank_dir(b, d, sizeof d);
	DIR *dp = opendir(d);
	if (dp) {
		struct dirent *e;
		while ((e = readdir(dp)) && np < MAXP) {
			if (e->d_type == DT_DIR) continue;
			const int num = perf_entry(e->d_name, b == pdef ? 2 : 1, perf[np].name);
			if (num >= 0) perf[np++].num = num;
		}
		closedir(dp);
	}
	for (int i = 1; i < np; i++)
		for (int j = i; j > 0 && perf[j].num < perf[j - 1].num; j--) { __typeof__(perf[0]) t = perf[j]; perf[j] = perf[j - 1]; perf[j - 1] = t; }
	cur_p = -1;
	if (b == cur_pb)
		for (int i = 0; i < np; i++) if (perf[i].num == cur_pnum && !strcmp(perf[i].name, cur_pname)) cur_p = i;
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
		patch_pending[t] = 0; set_pending[t] = 0;
		x->off = g->channel == 0;
		x->channel = g->channel > 16 ? -1 : g->channel - 1;
		x->vol = g->volume; x->pan = g->pan; x->send = g->send;
		x->note_lo = g->note_lo; x->note_hi = g->note_hi; x->shift = g->shift;
		x->bend_range = g->pb_range < 0 ? 0 : g->pb_range > 12 ? 12 : g->pb_range;
		x->bend_step = g->pb_step < 0 ? 0 : g->pb_step > 12 ? 12 : g->pb_step;
		x->tune = g->detune; x->mono = g->mono != 0; x->mv = -1;
		x->porta_time = g->porta_time < 0 ? 0 : g->porta_time > 99 ? 99 : g->porta_time; x->porta_gliss = g->porta_gliss != 0;
		x->cutoff = g->cutoff < 0 ? 0 : g->cutoff > 99 ? 99 : g->cutoff; x->reso = g->resonance < 0 ? 0 : g->resonance > 99 ? 99 : g->resonance;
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
	tg_ready = 1;
	app_sync();
	app_reverb();
}

void app_reverb(void)
{
	int en, fb, d1, w;
	dx7_perf_reverb(&cur_perf, &en, &fb, &d1, &w);
	DX7E(DX7E_RVP_OFS) = (uint32_t)fb | (uint32_t)d1 << 16;
	DX7E(DX7E_RVW_OFS) = (uint32_t)w;
	DX7E(DX7E_RVB_OFS) = (uint32_t)en;
}

int perf_load(int i)
{
	ui_busy();
	char path[96];
	perf_file(perf_bank, perf[i].num, perf[i].name, path, sizeof path);
	FILE *f = fopen(path, "rb");
	if (!f) { snprintf(status, sizeof status, "cannot open %s", path); return -1; }
	const int n = (int)fread(ptext, 1, sizeof ptext - 1, f);
	fclose(f);
	ptext[n < 0 ? 0 : n] = 0;
	dx7_perf_defaults(&cur_perf);
	const int k = dx7_perf_parse(&cur_perf, ptext);
	perf_apply(&cur_perf);
	cur_p = i;
	cur_pb = perf_bank; cur_pnum = perf[i].num; strcpy(cur_pname, perf[i].name);
	(void)k;
	snprintf(status, sizeof status, "loaded %s", perf[i].name);
	return 0;
}

/* the TGs now -> the performance file at path */
static int perf_write(const char *path)
{
	ui_busy();
	dx7_perf_t p = cur_perf;   /* what the core does not use: as loaded (or MiniDexed's defaults) */
	for (int t = 0; t < NTG; t++) {
		dx7_perf_tg_t *g = &p.tg[t];
		const dx7_tg_t *x = &tgs[t];
		g->bank = sel[t].b >= 0 && sel[t].b < nb ? (bnum[sel[t].b] > 0 ? bnum[sel[t].b] - 1 : sel[t].b) : 0;
		g->voice = sel[t].v;
		g->channel = x->off ? 0 : x->channel < 0 ? 255 : x->channel + 1;
		g->volume = x->vol; g->pan = x->pan; g->detune = x->tune; g->send = x->send;
		g->note_lo = x->note_lo; g->note_hi = x->note_hi; g->shift = x->shift;
		g->pb_range = x->bend_range; g->pb_step = x->bend_step; g->mono = x->mono;
		g->porta_time = x->porta_time; g->porta_gliss = x->porta_gliss;
		g->cutoff = x->cutoff; g->resonance = x->reso;
		const dx7_fmmod_t *m[4] = { &x->ctrl.wheel, &x->ctrl.foot, &x->ctrl.breath, &x->ctrl.at };
		int *rg[4] = { &g->mw_range, &g->fc_range, &g->bc_range, &g->at_range };
		int *tg4[4] = { &g->mw_target, &g->fc_target, &g->bc_target, &g->at_target };
		for (int k = 0; k < 4; k++) { *rg[k] = m[k]->range; *tg4[k] = (m[k]->pitch ? 1 : 0) | (m[k]->amp ? 2 : 0) | (m[k]->eg ? 4 : 0); }
		g->has_voice = 1;
		memcpy(g->voice_data, x->patch, 156);   /* as MiniDexed saves: the voice itself */
	}
	const int n = dx7_perf_format(&p, ptext, sizeof ptext);
	kg_busy_open(1, path, 1, (uint32_t)n);
	FILE *f = fopen(path, "wb");
	const int ok = f && (int)fwrite(ptext, 1, (size_t)n, f) == n;
	if (f) fclose(f);
	kg_busy_close(1);
	if (!ok) { snprintf(status, sizeof status, "cannot write %s", path); return -1; }
	cur_perf = p;
	return 0;
}

int perf_save_over(void)
{
	if (cur_pb < 0) return perf_save_as("DX7x8");
	char path[96];
	perf_file(cur_pb, cur_pnum, cur_pname, path, sizeof path);
	if (perf_write(path)) return -1;
	snprintf(status, sizeof status, "saved %s", strrchr(path, '/') + 1);
	return 0;
}

/* a new file (never over one): <bank>/NNNNNN_Name.ini, NNNNNN = the last of the bank + 1; the bank of the loaded one */
int perf_save_as(const char *name)
{
	char nm[40];
	int k = 0;
	for (const char *c = name; *c && k < (int)sizeof nm - 1; c++)
		if (*c >= 32 && *c < 127 && !strchr("/\\:*?\"<>|", *c)) nm[k++] = *c;
	nm[k] = 0;
	if (!k) strcpy(nm, "DX7x8");
	const int b = cur_pb >= 0 && cur_pb < npb ? cur_pb : pdef;
	perf_list(b);
	int num = b == pdef ? 2 : 1;
	for (int i = 0; i < np; i++) if (perf[i].num >= num) num = perf[i].num + 1;
	if (num > 999999) { snprintf(status, sizeof status, "the bank is full"); return -1; }
	mkdir("/performance", 0777);
	char path[96];
	perf_file(b, num, nm, path, sizeof path);
	if (perf_write(path)) return -1;
	snprintf(status, sizeof status, "saved %s", strrchr(path, '/') + 1);
	cur_pb = b; cur_pnum = num; strcpy(cur_pname, nm);
	perf_list(b);
	return 0;
}

/* ------------------------------------------------------------------ SysEx out (to the PC: USB MIDI, as Dexed's
   "DX7 out"): the voice of a TG (VCED, 163 bytes) or its bank (32 voices, 4104 bytes), on channel n */
static void sx_out(const uint8_t *d, int n) { for (int i = 0; i < n; i++) kg_midi_out(d[i], KG_MIDI_USB); }
static uint8_t sx_sum(const uint8_t *d, int n) { unsigned s = 0; for (int i = 0; i < n; i++) s += d[i]; return (uint8_t)(-s & 0x7F); }

void send_patch(const uint8_t p[156], int n)
{
	static uint8_t m[163];
	m[0] = 0xF0; m[1] = 0x43; m[2] = (uint8_t)(n & 15); m[3] = 0x00; m[4] = 0x01; m[5] = 0x1B;
	for (int i = 0; i < 155; i++) m[6 + i] = p[i] & 0x7F;
	m[161] = sx_sum(m + 6, 155); m[162] = 0xF7;
	sx_out(m, 163);
	char name[11];
	dx7_voice_name(p, name);
	snprintf(status, sizeof status, "voice out: '%s', channel %d", name, n + 1);
}
void send_voice(int t, int n) { send_patch(tgs[t].patch, n); }

/* a bank (4104 bytes: its header and sum are made here) */
void send_bank_data(const uint8_t d[4104], int n)
{
	static uint8_t m[4104];
	m[0] = 0xF0; m[1] = 0x43; m[2] = (uint8_t)(n & 15); m[3] = 0x09; m[4] = 0x20; m[5] = 0x00;
	for (int i = 6; i < 4102; i++) m[i] = d[i] & 0x7F;
	m[4102] = sx_sum(m + 6, 4096); m[4103] = 0xF7;
	sx_out(m, 4104);
	snprintf(status, sizeof status, "bank out, channel %d", n + 1);
}

/* TG t's bank (no bank: INIT VOICE x 32) */
static void send_bank(int t, int n)
{
	static uint8_t d[4104];
	const int b = sel[t].b;
	if (b >= 0 && loaded_b != b) load_bank(b);
	if (b >= 0 && loaded_b == b && bank_len) memcpy(d + 6, bank_len == 4104 ? bank + 6 : bank, 4096);
	else for (int v = 0; v < 32; v++) dx7_voice_pack(dx7_init_voice, d + 6 + v * 128);
	send_bank_data(d, n);
}

unsigned app_midi_bytes(void) { return nmidi; }
int app_midi_bank(void) { return midi_bank_ok; }
int app_channel_of(int t) { return tgs[t].off || tgs[t].channel < 0 ? 0 : tgs[t].channel; }

/* ------------------------------------------------------------------ the library's files */
int bank_read(int b, uint8_t d[4104])
{
	ui_busy();
	if (b == nb) { if (!midi_bank_ok) return -1; memcpy(d, midi_bank, 4104); return 0; }
	if (b < 0 || b >= nb) return -1;
	char path[96];
	snprintf(path, sizeof path, "%s/%s", bdir, bname[b]);
	FILE *f = fopen(path, "rb");
	if (!f) { snprintf(status, sizeof status, "cannot open %s", bname[b]); return -1; }
	const int n = (int)fread(d, 1, 4104, f);
	fclose(f);
	if (n == 4096) { memmove(d + 6, d, 4096); d[0] = 0xF0; d[1] = 0x43; d[2] = 0; d[3] = 9; d[4] = 0x20; d[5] = 0; d[4103] = 0xF7; }
	else if (n != 4104) { snprintf(status, sizeof status, "%s: %d bytes, not a bank", bname[b], n); return -1; }
	return 0;
}

int bank_write(const char *file, const uint8_t d[4104])
{
	ui_busy();
	static uint8_t m[4104];
	memcpy(m, d, 4104);
	m[0] = 0xF0; m[1] = 0x43; m[2] = 0; m[3] = 0x09; m[4] = 0x20; m[5] = 0x00;
	for (int i = 6; i < 4102; i++) m[i] &= 0x7F;
	m[4102] = sx_sum(m + 6, 4096); m[4103] = 0xF7;
	char path[96];
	if (!nb || bnum[0] >= 0) { mkdir("/sysex", 0777); mkdir("/sysex/voice", 0777); snprintf(path, sizeof path, "/sysex/voice/%s", file); }
	else snprintf(path, sizeof path, "%s/%s", bdir, file);
	kg_busy_open(1, path, 1, 4104);
	FILE *f = fopen(path, "wb");
	const int ok = f && fwrite(m, 1, 4104, f) == 4104;
	if (f) fclose(f);
	kg_busy_close(1);
	if (!ok) { snprintf(status, sizeof status, "cannot write %s", file); return -1; }
	loaded_b = -2;   /* bank[] may be this file's old contents */
	snprintf(status, sizeof status, "saved %s", file);
	return 0;
}

int bank_delete(int b)
{
	ui_busy();
	if (b < 0 || b >= nb) return -1;
	char path[96];
	snprintf(path, sizeof path, "%s/%s", bdir, bname[b]);
	if (remove(path)) { snprintf(status, sizeof status, "cannot delete %s", bname[b]); return -1; }
	snprintf(status, sizeof status, "deleted %s", bname[b]);
	loaded_b = -2;
	return 0;
}

/* the banks again (a file saved / deleted): the TGs keep their banks by name */
void banks_rescan(void)
{
	static char old[NTG][64];
	for (int t = 0; t < NTG; t++) strcpy(old[t], sel[t].b >= 0 && sel[t].b < nb ? bname[sel[t].b] : "");
	int midi[NTG];
	for (int t = 0; t < NTG; t++) midi[t] = sel[t].b == nb;
	scan_banks();
	loaded_b = -2;
	for (int t = 0; t < NTG; t++) {
		if (midi[t]) { sel[t].b = nb; continue; }
		int b = -1;
		for (int i = 0; i < nb && old[t][0]; i++) if (!strcmp(bname[i], old[t])) b = i;
		sel[t].b = b;
	}
}

int main(void)
{
	ui_init();
	gfx_fill(0, 0, SCR_W, SCR_H, C_PANEL);

	const int bench = kg_bench();
	DX7E(DX7E_TICK_OFS) = 64;
	DX7E(DX7E_MIX_OFS) = 3u;   /* the voice sum >> 3 */
	dx7_mod_init();
	dx7_perf_defaults(&cur_perf);
	for (int t = 0; t < NTG; t++) {
		dx7_tg_init(&tgs[t], t, 16 * t, 16);
		tgs[t].off = t != 0;   /* TG1 omni, the others off (until a performance) */
		tgs[t].send = 20; dx7_tg_gains(&tgs[t]);
		sel[t].v = t;
	}
	app_reverb();
	DX7E(DX7E_CTRL_OFS) = DX7E_RUN;   /* the tick starts: its interrupt follows at once (no late tick from the init) */
	irq_on();

	scan_banks();
	tg_ready = 1;
	for (int t = 0; t < NTG; t++) { sel[t].b = nb ? 0 : -1; select_voice_tg(t); post_ev((uint8_t)t, EV_MIX, 0, 0); }
	app_sync();
	scan_pbanks();
	perf_list(pdef);
	if (np && !strcmp(perf[0].name, "Default")) perf_load(0);   /* MiniDexed starts with its performance.ini */
	ui_start();

	static int keyq[16];
	unsigned kq_w = 0, kq_r = 0;
	int mods = 0;   /* the modifiers held (every event has them, a modifier's own too) */
	for (uint32_t frame = 0;; frame++) {
		kg_input_poll();
		kg_key_t k;
		while (kg_key_get(&k)) {
			mods = k.mods;
			if (k.type == KG_KEY_UP || k.usage >= 0xE0) continue;
			/* printable: the character; Enter, Esc, Backspace, Tab and the rest: 0x100 + the HID usage */
			if (kq_w - kq_r < 16) keyq[kq_w++ & 15] = k.ch >= 32 && k.ch < 127 ? (uint8_t)k.ch : 0x100 + k.usage;
		}
		if (bench) { const int bk = ui_bench_key(frame); if (bk && kq_w - kq_r < 16) keyq[kq_w++ & 15] = bk; }
		const int key = kq_r != kq_w ? keyq[kq_r++ & 15] : 0;   /* a key a frame */

		for (int t = 0; t < NTG; t++) if (pc_req[t]) { sel[t].v = pc_req[t] - 1; pc_req[t] = 0; select_voice_tg(t); }
		if (sx_got == 1) { midi_bank_ok = 1; snprintf(status, sizeof status, "bulk dump in: the MIDI bank (TG%d)", cur_tg + 1); app_voice(cur_tg, nb, sel[cur_tg].v); sx_got = 0; }
		if (sx_got == 2) { snprintf(status, sizeof status, "single voice in"); sx_got = 0; }
		if (sx_got == 3) { snprintf(status, sizeof status, "parameter in: %02X %02X = %d", last_sx[0], last_sx[1], last_sx[2]); sx_got = 0; }
		if (sx_req) {   /* Dexed's request: the first TG of the channel, else the current one */
			const uint8_t ch[1] = { (uint8_t)(0xB0 | sx_req_ch) };
			int t = cur_tg;
			for (int i = NTG - 1; i >= 0; i--) if (dx7_tg_takes(&tgs[i], ch)) t = i;
			if (sx_req == 1) send_voice(t, sx_req_ch); else send_bank(t, sx_req_ch);
			sx_req = 0;
		}

		kg_mouse_t m = *kg_mouse();
		if (bench) ui_bench_input(frame, &m);   /* the bench's mouse script */
		ui_frame(&m, key, mods);
		ui_run();
		app_frame();
		ui_frame_end();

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
			/* 8 TG at once through the UI's settings: all omni, voices 1..8 of the bank, panned left to right; a
			   chord of 4 = 32 voices */
			if (frame == 60) {
				for (int t = 0; t < NTG; t++) {
					app_tg[t].off = 0; app_tg[t].channel = -1; app_tg[t].pan = t * 127 / 7; app_tg[t].send = 40;
					app_tg_changed(t);
					app_voice(t, sel[t].b, t);
				}
				kg_mark(5);
			}
			for (unsigned i = 0; i < sizeof keys; i++) {
				if (frame == 62) post_ev(EV_ANY, 0x90, keys[i], 100);
				if (frame == 82) post_ev(EV_ANY, 0x80, keys[i], 0);
			}
			if (frame == 70) kg_shot("f8");
			if (frame == 88) kg_mark(6);
			/* performances: the setup saved as a new one, then loaded back (an SD image: iss --sd) */
			if (frame == 95) { printf("perf: %d found, current %d\n", np, cur_p >= 0 ? perf[cur_p].num : 0); perf_save_as("Bench"); printf("perf: %s\n", status); }
			if (frame == 97 && cur_p >= 0) { perf_load(cur_p); printf("perf: %s, TG2 pan %d send %d\n", status, tgs[1].pan, tgs[1].send); }
			/* the UI: the sketch's performance (the bench's SD image has it), TG2 selected */
			if (frame == 99) { for (int i = 0; i < np; i++) if (!strcmp(perf[i].name, "Split Piano")) perf_load(i); cur_tg = 1; ui_goto(SCR_PERF); }
			/* a routing change with a key down: the TG's notes go off (set_take) */
			if (frame == 212) { post_ev(EV_ANY, 0x91, 36, 100); }   /* TG1: channel 2 (the bench's wheel), C1 */
			if (frame == 214) {
				uint16_t pk[NTG];
				app_levels(pk);
				printf("routing: TG1 keys down %d; levels", dx7_tg_active(&tgs[0]));
				for (int t = 0; t < NTG; t++) printf(" %u", pk[t]);
				printf("\n");
			}
			if (frame == 215) { app_tg[0].shift = 0; app_tg_changed(0); }
			if (frame == 218) printf("routing: TG1 shift %d, keys down %d after the change\n", tgs[0].shift, dx7_tg_active(&tgs[0]));
			if (frame == UI_BENCH_END) {
				const uint32_t st = DX7E(DX7E_FMST_OFS), smp = DX7E(DX7E_SMP_OFS);
				printf("frames %lu samples %lu ticks %lu banks %d queue lost %lu late %lu; the longest tick %lu samples (tick %lu)\n",
				       (unsigned long)frame + 1, (unsigned long)smp, (unsigned long)ticks, nb, (unsigned long)(st & 0xffff),
				       (unsigned long)(st >> 16), (unsigned long)irq_max, (unsigned long)irq_max_tick);
				printf("  that tick: %lu events, events+MIDI %lu samples, mod %lu samples\n", (unsigned long)irq_max_ev,
				       (unsigned long)(irq_max_mod >> 16), (unsigned long)(irq_max_mod & 0xffff));
				kg_exit(0);
			}
		}
		kg_vsync();
	}
}
