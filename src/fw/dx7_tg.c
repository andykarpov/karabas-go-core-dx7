/* dx7_tg.c - see dx7_tg.h. The note handling follows Dexed's DexedAudioProcessor::keydown / keyup
   (upstream/dexed source/PluginProcessor.cpp, GPL-3): a free voice or the oldest one, OSC KEY SYNC only when the
   voice was not sounding; the unpacking is Cartridge::unpackProgram. */
#include <string.h>
#include "dx7_tg.h"
#include "dx7_note.h"
#include "dx7_engine.h"

/* ------------------------------------------------------------------ the queue */
#ifdef KG_RV32
static uint32_t q_adr = 0xffffffffu;
void dx7q_cmd(uint32_t a, uint32_t d)
{
	if (a != q_adr) DX7E(DX7E_CADR_OFS) = a;
	DX7E(DX7E_CDAT_OFS) = d;
	q_adr = (a + 1) & 0x3fff;
}
void dx7q_commit(void) { DX7E(DX7E_CFREE_OFS) = 0; }
int dx7q_room(void) { return (int)DX7E(DX7E_CFREE_OFS); }
#endif

/* the AM pt of depth 0 (no LFO yet): Dexed's (uint32_t)exp((float)0 / 262144 * 0.07 + 12.2) */
#define PT_DEPTH0 198789u

void dx7_tg_init(dx7_tg_t *t, int tg, int v0, int nv)
{
	memset(t, 0, sizeof *t);
	t->tg = tg; t->v0 = v0; t->nv = nv > DX7_TG_MAXV ? DX7_TG_MAXV : nv;
	t->channel = -1;
	t->bend_range = 2;
	memcpy(t->patch, dx7_init_voice, 156);
	for (int i = 0; i < DX7_TG_MAXV; i++) t->note[i] = -1;
	dx7q_cmd(DX7C_TG(tg, DX7C_PBASE), 0);
	dx7q_cmd(DX7C_TG(tg, DX7C_LFOP), 0);
	for (int a = 0; a < 3; a++) dx7q_cmd(DX7C_TG(tg, DX7C_PT1 + a), PT_DEPTH0);
	dx7q_commit();
}

void dx7_tg_patch(dx7_tg_t *t, const uint8_t patch[156]) { memcpy(t->patch, patch, 156); }

static void key_on(dx7_tg_t *t, int note, int vel)
{
	/* a free voice (the one released longest ago: its release tail has had the most time), else the oldest */
	int best = -1;
	uint32_t oldest = 0xffffffffu;
	for (int i = 0; i < t->nv; i++) if (t->note[i] < 0 && t->age[i] < oldest) { oldest = t->age[i]; best = i; }
	if (best < 0) {
		for (int i = 0; i < t->nv; i++) if (t->age[i] < oldest) { oldest = t->age[i]; best = i; }
		t->steals++;
	}
	/* Dexed: no OSC KEY SYNC on a voice that still sounds (no click). Here: only a voice still held is known to
	   sound; a released one may still ring (its release) - Ф3: the engine reports the voices that sound */
	const int steal = t->note[best] >= 0;
	int v = t->v0 + best;
	int mn = note + (int)t->patch[144] - 24;   /* the transpose of the voice (24 = none) */
	if (mn < 0) mn = 0;
	if (mn > 127) mn = 127;
	dx7_notecfg_t c;
	dx7_note_setup(&c, t->patch, mn, vel);
	if (dx7q_room() < 40) return;   /* the queue is full (it should not be): this note is dropped */
	for (int op = 0; op < 6; op++) {
		const dx7_opcfg_t *q = &c.op[op];
		int s = op * 128 + v;
		uint32_t r = 0, l = 0;
		for (int k = 0; k < 4; k++) { r |= (uint32_t)q->rates[k] << (7 * k); l |= (uint32_t)q->levels[k] << (7 * k); }
		dx7q_cmd(DX7C_SLOT(s, DX7C_RATES), r);
		dx7q_cmd(DX7C_SLOT(s, DX7C_LEVELS), l);
		dx7q_cmd(DX7C_SLOT(s, DX7C_MISC), q->outlevel | (uint32_t)q->rate_scaling << 13 | (uint32_t)q->ams << 18
		         | (uint32_t)q->mode << 20 | (uint32_t)((c.opswitch >> op) & 1) << 21);
		dx7q_cmd(DX7C_SLOT(s, DX7C_PITCH), (uint32_t)q->basepitch);
	}
	dx7q_cmd(DX7C_VOICE(v, DX7C_VCFG), c.algo | (uint32_t)c.fb_shift << 5 | (uint32_t)t->tg << 10);
	dx7q_cmd(DX7C_VOICE(v, DX7C_PENV), 0);
	dx7q_cmd(DX7C_KEYON(v), (c.sync && !steal) ? 1u : 0u);
	dx7q_commit();
	t->note[best] = (int8_t)note;
	t->down[best] = 1;
	t->held[best] = 0;
	t->age[best] = ++t->clock;
}

static void key_off_voice(dx7_tg_t *t, int i)
{
	dx7q_cmd(DX7C_KEYOFF(t->v0 + i), 0);
	dx7q_commit();
	t->note[i] = -1;   /* free for a new note */
	t->age[i] = ++t->clock;   /* released now */
	t->down[i] = 0;
	t->held[i] = 0;
}

static void key_off(dx7_tg_t *t, int note)
{
	for (int i = 0; i < t->nv; i++)
		if (t->note[i] == note && t->down[i]) {
			if (t->sustain) { t->down[i] = 0; t->held[i] = 1; }
			else key_off_voice(t, i);
		}
}

void dx7_tg_all_off(dx7_tg_t *t)
{
	for (int i = 0; i < t->nv; i++) if (t->note[i] >= 0) key_off_voice(t, i);
}

int dx7_tg_active(const dx7_tg_t *t)
{
	int n = 0;
	for (int i = 0; i < t->nv; i++) n += t->down[i] || t->held[i];
	return n;
}

/* Dexed's pitch bend: (pb << 11) * range / 12, a logfreq offset */
static void bend(dx7_tg_t *t)
{
	int32_t pb = (int32_t)(((int64_t)t->bend << 11) * t->bend_range / 12);
	dx7q_cmd(DX7C_TG(t->tg, DX7C_PBASE), (uint32_t)pb);
	dx7q_commit();
}

void dx7_tg_midi(dx7_tg_t *t, const uint8_t *m, int len)
{
	if (len < 1 || m[0] < 0x80 || m[0] >= 0xF0) return;
	if (t->channel >= 0 && (m[0] & 15) != t->channel) return;
	switch (m[0] & 0xF0) {
	case 0x90:
		if (len >= 3 && m[2]) { key_on(t, m[1] & 127, m[2] & 127); break; }
		/* velocity 0: off */
		/* fall through */
	case 0x80:
		if (len >= 2) key_off(t, m[1] & 127);
		break;
	case 0xB0:
		if (len < 3) break;
		if (m[1] == 64) {
			t->sustain = m[2] >= 64;
			if (!t->sustain)
				for (int i = 0; i < t->nv; i++) if (t->held[i]) key_off_voice(t, i);
		} else if (m[1] == 120 || m[1] == 123) {
			dx7_tg_all_off(t);
		}
		break;
	case 0xE0:
		if (len >= 3) { t->bend = ((m[2] & 127) << 7 | (m[1] & 127)) - 8192; bend(t); }
		break;
	default:
		break;
	}
}

/* ------------------------------------------------------------------ banks */
int dx7_bank_unpack(const uint8_t *data, int len, int voice, uint8_t ret[156])
{
	const uint8_t *bank = len == 4104 ? data + 6 : len == 4096 ? data : 0;
	if (!bank || voice < 0 || voice > 31) return -1;
	const uint8_t *b = bank + voice * 128;
	for (int op = 0; op < 6; op++) {
		memcpy(ret + op * 21, b + op * 17, 11);
		uint8_t lr = b[op * 17 + 11] & 0xF;
		ret[op * 21 + 11] = lr & 3;
		ret[op * 21 + 12] = (lr >> 2) & 3;
		uint8_t dr = b[op * 17 + 12] & 0x7F;
		ret[op * 21 + 13] = dr & 7;
		uint8_t ka = b[op * 17 + 13] & 0x1F;
		ret[op * 21 + 14] = ka & 3;
		ret[op * 21 + 15] = (ka >> 2) & 7;
		ret[op * 21 + 16] = b[op * 17 + 14] & 0x7F;
		uint8_t fc = b[op * 17 + 15] & 0x3F;
		ret[op * 21 + 17] = fc & 1;
		ret[op * 21 + 18] = (fc >> 1) & 0x1F;
		ret[op * 21 + 19] = b[op * 17 + 16] & 0x7F;
		ret[op * 21 + 20] = (dr >> 3) & 0x7F;
	}
	for (int i = 0; i < 8; i++) ret[126 + i] = b[102 + i] & 0x7F;
	ret[134] = b[110] & 0x1F;
	uint8_t of = b[111] & 0xF;
	ret[135] = of & 7;
	ret[136] = of >> 3;
	ret[137] = b[112] & 0x7F;
	ret[138] = b[113] & 0x7F;
	ret[139] = b[114] & 0x7F;
	ret[140] = b[115] & 0x7F;
	uint8_t pl = b[116] & 0x7F;
	ret[141] = pl & 1;
	ret[142] = (pl >> 1) & 7;
	ret[143] = pl >> 4;
	ret[144] = b[117] & 0x7F;
	for (int i = 0; i < 10; i++) ret[145 + i] = b[118 + i] & 0x7F;
	ret[155] = 0x3F;
	return 0;
}

void dx7_voice_name(const uint8_t patch[156], char name[11])
{
	for (int i = 0; i < 10; i++) {
		char c = (char)patch[145 + i];
		name[i] = (c >= 32 && c < 127) ? c : ' ';
	}
	name[10] = 0;
}

/* Dexed's init voice (source/core/Program.cpp init_voice, unpacked: 155 bytes, op on byte added): algorithm 1,
   op1 at level 99, the rest 0, "INIT VOICE" */
const uint8_t dx7_init_voice[156] = {
	99, 99, 99, 99, 99, 99, 99, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 7,
	99, 99, 99, 99, 99, 99, 99, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 7,
	99, 99, 99, 99, 99, 99, 99, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 7,
	99, 99, 99, 99, 99, 99, 99, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 7,
	99, 99, 99, 99, 99, 99, 99, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 7,
	99, 99, 99, 99, 99, 99, 99, 0, 0, 0, 0, 0, 0, 0, 0, 0, 99, 0, 1, 0, 7,
	99, 99, 99, 99, 50, 50, 50, 50, 0, 0, 1, 35, 0, 0, 0, 1, 0, 3, 24,
	73, 78, 73, 84, 32, 86, 79, 73, 67, 69,
	63
};
