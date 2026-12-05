/* Ф2: the FM engine check of the DX7 core (docs/PLAN.md): one TG on all 128 voices of the engine plays from the
   USB MIDI input; the voices come from the .syx banks on the SD card (/dx7, else the root; the ISS bench: its
   file table), a bulk dump sent over MIDI (a bank in RAM) or a single voice dump; INIT VOICE without any.
   Keys: Left / Right the voice, Up / Down the bank, Space a test note (C4), A all notes off, T the test tone.
   The OSD "MIDI thru" sends the MIDI input to the SAM2695 too (Ф1). This is a check screen, not the UI of Ф4.
   In the bench (ISS / Verilator, kg_bench) it plays a note of the first bank (or INIT VOICE), saves a shot and
   stops: the ISS --wav has the sound. */
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include "kg_plat.h"
#include "gfx.h"
#include "mmio.h"
#include "dx7_engine.h"
#include "dx7_tg.h"
#include "dx7_reverb.h"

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

/* ------------------------------------------------------------------ banks */
#define MAXB 64
static char bdir[16];
static char bname[MAXB][40];
static int nb, cur_b = -1, cur_v;          /* cur_b: -1 INIT VOICE, nb: the MIDI bank in RAM */
static uint8_t bank[4104];
static int bank_len;
static uint8_t midi_bank[4104];
static int midi_bank_ok;
static dx7_tg_t tg;
static char status[64] = "";

static int is_syx(const char *n)
{
	size_t l = strlen(n);
	return l > 4 && !strcasecmp(n + l - 4, ".syx");
}

static void scan_banks(void)
{
	static const char *dirs[] = { "/dx7", "/DX7", ".", 0 };
	nb = 0;
	for (int d = 0; dirs[d] && nb == 0; d++) {
		DIR *dp = opendir(dirs[d]);
		if (!dp) continue;
		struct dirent *e;
		while ((e = readdir(dp)) && nb < MAXB)
			if (is_syx(e->d_name) && strlen(e->d_name) < sizeof bname[0]) strcpy(bname[nb++], e->d_name);
		closedir(dp);
		snprintf(bdir, sizeof bdir, "%s", dirs[d]);
	}
}

static int load_bank(int b)
{
	bank_len = 0;
	if (b == nb) { if (!midi_bank_ok) return -1; memcpy(bank, midi_bank, 4104); bank_len = 4104; return 0; }
	char path[80];
	snprintf(path, sizeof path, "%s/%s", bdir, bname[b]);
	FILE *f = fopen(path, "rb");
	if (!f) { snprintf(status, sizeof status, "cannot open %s", path); return -1; }
	bank_len = (int)fread(bank, 1, sizeof bank, f);
	fclose(f);
	if (bank_len != 4104 && bank_len != 4096) { snprintf(status, sizeof status, "%s: %d bytes, not a bank", bname[b], bank_len); bank_len = 0; return -1; }
	return 0;
}

/* Ф3: the TG and the engine queue belong to the tick interrupt (one writer of the queue; MIDI without the frame's
   jitter). The main loop (UI, SD) hands over: a voice (patch_req + patch_pending), MIDI-like events (ring evq). */
static uint8_t patch_req[156];
static volatile int patch_pending, tg_ready;
typedef struct { uint8_t m[3]; } ev_t;
#define EV_ALL_OFF 0xFF
static ev_t evq[64];
static volatile uint32_t ev_w, ev_r;
static volatile int pc_req;        /* program change from MIDI: voice + 1, done by the main loop (the bank) */
static volatile int sx_got;        /* 1: a bulk dump in midi_bank, 2: a single voice taken */

static void post_patch(const uint8_t p[156])
{
	while (patch_pending) ;        /* the next tick takes it (1.3 ms) */
	memcpy(patch_req, p, 156);
	patch_pending = 1;
}

static void post_ev(uint8_t a, uint8_t b, uint8_t c)
{
	if (ev_w - ev_r >= 64) return;
	ev_t *e = &evq[ev_w & 63];
	e->m[0] = a; e->m[1] = b; e->m[2] = c;
	ev_w++;
}

static void select_voice(void)
{
	uint8_t p[156];
	if (cur_b < 0 || !bank_len || dx7_bank_unpack(bank, bank_len, cur_v, p) < 0) memcpy(p, dx7_init_voice, 156);
	post_patch(p);
}

static void select_bank(int b)
{
	const int last = midi_bank_ok ? nb : nb - 1;
	if (b < -1) b = last;
	if (b > last) b = -1;
	cur_b = b;
	if (b >= 0 && load_bank(b) < 0) cur_b = -1;
	select_voice();
}

/* ------------------------------------------------------------------ MIDI in */
static uint8_t sx[4200];
static int sx_n, in_sx;
static uint8_t msg[3];
static volatile uint8_t last_msg[3];   /* the last message that is not a note on / off (the check screen) */
static int msg_n, msg_need;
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
		memcpy(p, sx + 6, 155); p[155] = 0x3F;
		dx7_tg_patch(&tg, p);
		sx_got = 2;
	}
}

static void midi_byte(uint8_t b)
{
	nmidi++;
	if ((MMIO_SW >> 8) & 1) kg_midi_out(b, KG_MIDI_DIN);   /* OSD MIDI thru: to the SAM2695 */
	if (b >= 0xF8) return;                                  /* real time */
	if (b == 0xF0) { in_sx = 1; sx_n = 0; }
	if (in_sx) {
		if (sx_n < (int)sizeof sx) sx[sx_n++] = b;
		if (b == 0xF7) { in_sx = 0; sysex_done(); return; }
		if (b < 0x80 || b == 0xF0) return;
		in_sx = 0;   /* a status byte ends a broken SysEx: handle it below */
	}
	if (b >= 0x80) {
		msg[0] = b; msg_n = 1;
		msg_need = (b >= 0xF0) ? 0 : ((b & 0xE0) == 0xC0) ? 2 : 3;
		return;
	}
	if (!msg_need) return;
	msg[msg_n++] = b;
	if (msg_n < msg_need) return;
	if ((msg[0] & 0xE0) != 0x80) { last_msg[0] = msg[0]; last_msg[1] = msg[1]; last_msg[2] = msg_n > 2 ? msg[2] : 0; }
	if ((msg[0] & 0xF0) == 0xC0) pc_req = (msg[1] & 31) + 1;
	else { if ((msg[0] & 0xF0) == 0x90 && msg[2]) nnotes++; dx7_tg_midi(&tg, msg, msg_n); }
	msg_n = 1;   /* running status */
}

static void tick_tg(void)
{
	if (!tg_ready) return;
	if (patch_pending) { dx7_tg_patch(&tg, patch_req); patch_pending = 0; }
	/* the budget: new messages only in the first 40 of the tick's 64 samples (a note on costs ~6: a chord of 24
	   takes 3 ticks, not one interrupt of 150 samples); the rest waits in its ring */
	dbg_ev = 0;
	const uint32_t s0 = DX7E(DX7E_SMP_OFS);
#define TICK_BUDGET_OK() (DX7E(DX7E_SMP_OFS) - s0 < 40u && dx7_tg_room(&tg))
	while (ev_r != ev_w && TICK_BUDGET_OK()) {
		dbg_ev++;
		const ev_t *e = &evq[ev_r & 63];
		if (e->m[0] == EV_ALL_OFF) dx7_tg_all_off(&tg);
		else dx7_tg_midi(&tg, e->m, 3);
		ev_r++;
	}
	for (int b; TICK_BUDGET_OK() && (b = kg_midi_in()) >= 0; ) midi_byte((uint8_t)b);
	const uint32_t s1 = DX7E(DX7E_SMP_OFS);
	dx7_tg_tick(&tg);
	dbg_mod = (DX7E(DX7E_SMP_OFS) - s1) | (s1 - s0) << 16;
}

int main(void)
{
	for (unsigned i = 0; i < sizeof pal / sizeof pal[0]; i++) kg_palette((int)i, pal[i]);
	gfx_fill(0, 0, SCR_W, SCR_H, C_BG);
	gfx_fill(8, 8, SCR_W - 16, SCR_H - 16, C_PANEL);
	gfx_rect(8, 8, SCR_W - 16, SCR_H - 16, C_FRAME);
	gfx_text(24, 20, "DX7 x8", C_ACCENT, C_PANEL, FONT_B);
	gfx_text(88, 20, "- F2 engine check", C_TEXT, C_PANEL, FONT_N);
	gfx_text(24, SCR_H - 44, "Left / Right: voice   Up / Down: bank   Space: note C4   A: all off   T: test tone   - / =: mix", C_DIM, C_PANEL, FONT_S);
	gfx_text(24, SCR_H - 30, "MIDI in: notes, program change, pitch bend, sustain; SysEx: a 32-voice bank or one voice", C_DIM, C_PANEL, FONT_S);
	cursor_arrow();
	kg_mouse_bounds(SCR_W, SCR_H);

	const int bench = kg_bench();
	uint32_t ctrl = DX7E_RUN;
	DX7E(DX7E_TICK_OFS) = 64;
	int mix = 3;
	DX7E(DX7E_MIX_OFS) = (uint32_t)mix;
	DX7E(DX7E_CTRL_OFS) = ctrl;
	dx7_mod_init();
	dx7_tg_init(&tg, 0, 0, 128);
	irq_on();

	if (bench) {
		/* Ф3 step 2: the cost of a CPU reverb (Freeverb stereo, blocks of 64 as the tick): ISS marks 1 -> 2 */
		static int16_t rin[64], rout[128];
		if (dx7_reverb_init() == 0) {
			uint32_t r = 1;
			kg_mark(1);
			for (int b = 0; b < 75; b++) {
				for (int j = 0; j < 64; j++) { r = r * 1103515245u + 12345u; rin[j] = (int16_t)(r >> 16); }
				dx7_reverb_block(rin, rout, 64);
			}
			kg_mark(2);
			printf("reverb: 4800 samples, out %d %d\n", rout[0], rout[127]);
		}
	}
	scan_banks();
	tg_ready = 1;
	select_bank(nb ? 0 : -1);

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
				if (k.ch == 'a' || k.ch == 'A') post_ev(EV_ALL_OFF, 0, 0);
				if (k.ch == '-' && mix < 7) DX7E(DX7E_MIX_OFS) = (uint32_t)++mix;   /* quieter */
				if (k.ch == '=' && mix > 0) DX7E(DX7E_MIX_OFS) = (uint32_t)--mix;   /* louder (0: Dexed's level) */
				if (k.ch == ' ') {
					post_ev((uint8_t)(test_note ? 0x80 : 0x90), 60, 100);
					test_note = !test_note;
				}
				break;
			}
		}
		if (pc_req) { cur_v = pc_req - 1; pc_req = 0; select_voice(); }
		if (sx_got == 1) { midi_bank_ok = 1; snprintf(status, sizeof status, "bulk dump in: the MIDI bank"); select_bank(nb); sx_got = 0; }
		if (sx_got == 2) { snprintf(status, sizeof status, "single voice in"); sx_got = 0; }
		const kg_mouse_t *m = kg_mouse();
		kg_cursor_at(m->x, m->y, 1);

		if (bench) {
			/* a chord of 0.5 s, then its release */
			static const uint8_t keys[] = { 48, 60, 64, 67 };
			for (unsigned i = 0; i < sizeof keys; i++) {
				if (frame == 1) post_ev(0x90, keys[i], 100);
				if (frame == 31) post_ev(0x80, keys[i], 0);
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
				post_patch(p);
				kg_mark(3);
			}
			for (int i = 0; i < 24; i++) {
				if (frame == 33) post_ev(0x90, (uint8_t)(36 + i * 2), 100);
				if (frame == 50) post_ev(0x80, (uint8_t)(36 + i * 2), 0);
			}
			if (frame == 58) kg_mark(4);
		}

		char name[11];
		dx7_voice_name(tg.patch, name);
		if (cur_b < 0) snprintf(buf, sizeof buf, "INIT VOICE (%d banks in %s)", nb, nb ? bdir : "-");
		else if (cur_b == nb) snprintf(buf, sizeof buf, "the MIDI bulk dump");
		else snprintf(buf, sizeof buf, "%d / %d  %s/%s", cur_b + 1, nb, bdir, bname[cur_b]);
		row(60, "bank", buf);
		snprintf(buf, sizeof buf, "%2d  %s  algorithm %d  feedback %d", cur_v + 1, name, tg.patch[134] + 1, tg.patch[135]);
		row(80, "voice", buf);
		snprintf(buf, sizeof buf, "%d keys, %lu stolen, bend %d%s", dx7_tg_active(&tg), (unsigned long)tg.steals, tg.bend, tg.sustain ? ", sustain" : "");
		row(100, "notes", buf);
		const uint32_t st = DX7E(DX7E_FMST_OFS), smp = DX7E(DX7E_SMP_OFS);
		snprintf(buf, sizeof buf, "queue %lu free, %lu lost, %lu late; %lu ticks", (unsigned long)DX7E(DX7E_CFREE_OFS),
		         (unsigned long)(st & 0xffff), (unsigned long)(st >> 16), (unsigned long)ticks);
		row(120, "engine", buf);
		snprintf(buf, sizeof buf, "%u bytes, %u notes, %u SysEx, lost %lu", nmidi, nnotes, nsx, (unsigned long)kg_midi_lost());
		row(140, "MIDI in", buf);
		row(160, "test tone", (ctrl & DX7E_TONE) ? "on (750 Hz square)" : "off");
		snprintf(buf, sizeof buf, "voice sum >> %d   (- / =; 0 = Dexed's level, may clip)", mix);
		row(200, "mix", buf);
		row(180, "status", status[0] ? status : "-");
		snprintf(buf, sizeof buf, "last %02X %02X %02X  wheel %d  pitch_mod %d  lfop %ld  pt1 %lu",
		         last_msg[0], last_msg[1], last_msg[2], tg.ctrl.modwheel_cc, tg.ctrl.pitch_mod,
		         (long)tg.mod_out.lfop, (unsigned long)tg.mod_out.pt[0]);
		row(220, "control", buf);

		if (bench && frame == 3) kg_shot("f2");
		if (bench && frame == 60) {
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
