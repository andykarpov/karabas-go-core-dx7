/* dx7_tg.c - see dx7_tg.h. The note handling follows Dexed's DexedAudioProcessor::keydown / keyup
   (upstream/dexed source/PluginProcessor.cpp, GPL-3): the voice by Dexed's score (+4 not playing, +2 key up,
   +1 the same pitch; a tie: the older key down; the search from the voice after the last one taken), OSC KEY SYNC
   only when the voice was not playing (the engine's play map = Dx7Note::isPlaying); the unpacking is
   Cartridge::unpackProgram. */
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
void dx7q_play_map(uint32_t map[4]) { for (int w = 0; w < 4; w++) map[w] = DX7E(DX7E_PLAY_OFS + 4u * (uint32_t)w); }
#endif

void dx7_tg_init(dx7_tg_t *t, int tg, int v0, int nv)
{
	memset(t, 0, sizeof *t);
	t->tg = tg; t->v0 = v0; t->nv = nv > DX7_TG_MAXV ? DX7_TG_MAXV : nv;
	t->channel = -1;
	t->bend_range = 2;
	t->note_lo = 0; t->note_hi = 127;
	t->vol = 127; t->pan = 64; t->send = 0;
	memcpy(t->patch, dx7_init_voice, 156);
	for (int i = 0; i < DX7_TG_MAXV; i++) { t->note[i] = -1; t->pitch[i] = -1; }
	dx7_ctrl_init(&t->ctrl);
	dx7_lfo_reset(&t->lfo, t->patch + 137);
	dx7q_cmd(DX7C_TG(tg, DX7C_PBASE), 0);
	dx7_tg_gains(t);
	dx7_tg_mix(t);   /* commits */
}

/* pan: constant power, scaled so that the centre is 1 (the Ф2 level): L = sqrt2 cos(p pi / 2), R = sqrt2 sin;
   volume: the MIDI curve (GM CC 7: 40 log10 (v / 127) dB = (v / 127)^2; MiniDexed's linear one moved little over
   the upper half of a fader); the send 0..99 -> 0..1, after the volume (a TG faded out sends nothing to the reverb) */
#include <math.h>
void dx7_tg_gains(dx7_tg_t *t)
{
	const int pn = t->pan < 0 ? 0 : t->pan > 127 ? 127 : t->pan;
	const float p = (pn <= 64 ? pn / 128.0f : 0.5f + (pn - 64) / 126.0f) * 1.5707963f;   /* 64: exactly the centre */
	const float lv = (t->vol < 0 ? 0 : t->vol > 127 ? 127 : t->vol) / 127.0f, g = lv * lv;
	const float v = g * 32768.0f * 1.4142136f;
	t->g_l = (uint32_t)(v * cosf(p) + 0.5f);
	t->g_r = (uint32_t)(v * sinf(p) + 0.5f);
	t->g_s = (uint32_t)((t->send < 0 ? 0 : t->send > 99 ? 99 : t->send) * g * 32768.0f / 99.0f + 0.5f);
}

void dx7_tg_mix(dx7_tg_t *t)
{
	dx7q_cmd(DX7C_TG(t->tg, DX7C_GL), t->g_l);
	dx7q_cmd(DX7C_TG(t->tg, DX7C_GR), t->g_r);
	dx7q_cmd(DX7C_TG(t->tg, DX7C_GS), t->g_s);
	dx7q_commit();
}

int dx7_tg_takes(const dx7_tg_t *t, const uint8_t *m)
{
	if (t->off || m[0] < 0x80 || m[0] >= 0xF0) return 0;
	return t->channel < 0 || (m[0] & 15) == t->channel;
}

/* the maximum of each VCED parameter: an operator (21), then 126..155 */
static const uint8_t op_max[21] = { 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 3, 3, 7, 3, 7, 99, 1, 31, 99, 14 };
static const uint8_t gl_max[30] = { 99, 99, 99, 99, 99, 99, 99, 99, 31, 7, 1, 99, 99, 99, 99, 1, 5, 7, 48,
                                    127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 63 };

/* a byte out of range (a damaged bank, a single voice SysEx): Dexed's normparm (value / 255 * max); the tables
   indexed by the patch (LFO rate, pitch EG) never overrun */
static void sanitize(uint8_t p[156])
{
	for (int op = 0; op < 6; op++)
		for (int k = 0; k < 21; k++)
			if (p[op * 21 + k] > op_max[k]) p[op * 21 + k] = (uint8_t)((float)p[op * 21 + k] / 255 * op_max[k]);
	for (int k = 0; k < 30; k++) if (p[126 + k] > gl_max[k]) p[126 + k] = (uint8_t)((float)p[126 + k] / 255 * gl_max[k]);
}

/* Dexed: a program change resets the LFO (lfo.reset of the new parameters) */
void dx7_tg_patch(dx7_tg_t *t, const uint8_t patch[156])
{
	memcpy(t->patch, patch, 156);
	sanitize(t->patch);
	dx7_lfo_reset(&t->lfo, t->patch + 137);
}

/* playing: the engine's map (the last pass) or keyed on in this tick (not in the map yet) */
static int playing(const dx7_tg_t *t, const uint32_t map[4], int i)
{
	const int v = t->v0 + i;
	return (t->age[i] && t->kon_tick[i] == t->ticks) || ((map[v >> 5] >> (v & 31)) & 1);
}

static void key_on(dx7_tg_t *t, int note, int vel)
{
	/* Dexed's keydown: the best score, from the voice after the last one taken */
	uint32_t map[4];
	dx7q_play_map(map);
	int best = t->rr, bestscore = -1;
	for (int k = 0, i = t->rr; k < t->nv; k++, i = i + 1 == t->nv ? 0 : i + 1) {
		const int score = (playing(t, map, i) ? 0 : 4) + (t->down[i] ? 0 : 2) + (t->pitch[i] == note ? 1 : 0);
		if (score > bestscore || (score == bestscore && t->seq[i] < t->seq[best])) { best = i; bestscore = score; }
	}
	t->rr = best + 1 == t->nv ? 0 : best + 1;
	/* Dexed: the LFO restarts (sync, delay) only when no key is down */
	int any_down = 0;
	for (int i = 0; i < t->nv; i++) any_down |= t->down[i];
	if (!any_down) dx7_lfo_keydown(&t->lfo);
	/* Dexed: no OSC KEY SYNC on a voice that still plays (no click) */
	const int steal = playing(t, map, best);
	if (steal) t->steals++;
	int v = t->v0 + best;
	int mn = note + (int)t->patch[144] - 24 + t->shift;   /* the transpose of the voice (24 = none), the TG's shift */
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
	/* the pitch EG: its first value goes with this tick (dx7_tg_tick, after the MIDI of the tick) */
	int pr[4], pl[4];
	for (int k = 0; k < 4; k++) { pr[k] = t->patch[126 + k]; pl[k] = t->patch[130 + k]; }
	dx7_penv_set(&t->penv[best], pr, pl);
	dx7q_cmd(DX7C_VOICE(v, DX7C_PENV), (uint32_t)t->penv[best].level);   /* Dexed's start: the level L4 */
	t->penv_out[best] = t->penv[best].level;
	dx7q_cmd(DX7C_KEYON(v), (c.sync && !steal) ? 1u : 0u);
	dx7q_commit();
	t->note[best] = (int8_t)note;
	t->pitch[best] = (int8_t)note;
	t->down[best] = 1;
	t->held[best] = 0;
	t->age[best] = ++t->clock;
	t->seq[best] = ++t->seqn;
	t->kon_tick[best] = t->ticks;
}

static void key_off_voice(dx7_tg_t *t, int i)
{
	dx7q_cmd(DX7C_KEYOFF(t->v0 + i), 0);
	dx7q_commit();
	dx7_penv_keydown(&t->penv[i], 0);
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

int dx7_tg_room(const dx7_tg_t *t) { return dx7q_room() >= t->nv + 8; }

/* a tick (Dexed's block, N = 64): the LFO of the TG, then the pitch EG of each voice that has played */
void dx7_tg_tick(dx7_tg_t *t)
{
	t->ticks++;
	const int32_t lv = dx7_lfo_sample(&t->lfo), ld = dx7_lfo_delay(&t->lfo);
	dx7_tgmod_t m;
	dx7_mod_tg(&m, t->mod_valid ? &t->mod_out : 0, t->patch, &t->ctrl, lv, ld);
	/* what does not fit in the queue now stays unsent (the cache keeps the old value): the next tick sends it */
	int n = 0, room = dx7q_room() - 1;   /* - the commit */
	if (room >= 4) {
		if (!t->mod_valid || m.lfop != t->mod_out.lfop) { dx7q_cmd(DX7C_TG(t->tg, DX7C_LFOP), (uint32_t)m.lfop); n++; }
		for (int a = 0; a < 3; a++)
			if ((m.used & (2u << a)) && (!t->mod_valid || !(t->mod_out.used & (2u << a)) || m.pt[a] != t->mod_out.pt[a])) {
				dx7q_cmd(DX7C_TG(t->tg, DX7C_PT1 + a), m.pt[a]);
				n++;
			}
		t->mod_out = m;
		t->mod_valid = 1;
	}
	for (int i = 0; i < t->nv; i++) {
		if (!t->age[i]) continue;   /* never played */
		const int32_t pe = dx7_penv_sample(&t->penv[i]);
		if (pe != t->penv_out[i] && n < room) { dx7q_cmd(DX7C_VOICE(t->v0 + i, DX7C_PENV), (uint32_t)pe); t->penv_out[i] = pe; n++; }
	}
	if (n) dx7q_commit();
}

/* Dexed's (Synth_Dexed of MiniDexed) pitch_base: the bend (by its range or its step) + the master tune */
void dx7_tg_pbase(dx7_tg_t *t)
{
	int32_t pb = t->bend;
	if (pb != 0) {
		if (t->bend_step == 0) pb = (int32_t)((float)(pb * 2048) * (float)t->bend_range / 12.0);
		else { const int stp = 12 / t->bend_step; pb = pb * stp / 8191; pb = (pb * (8191 / stp)) * 2048; }
	}
	dx7q_cmd(DX7C_TG(t->tg, DX7C_PBASE), (uint32_t)(pb + t->master_tune));
	dx7q_commit();
}
static void bend(dx7_tg_t *t) { dx7_tg_pbase(t); }

/* Synth_Dexed's setMasterTune: (int(tune / 100.0 * 0x4000) << 11) * (1.0 / 12.0) */
void dx7_tg_tune(dx7_tg_t *t)
{
	const int c = t->tune < -99 ? -99 : t->tune > 99 ? 99 : t->tune;
	t->master_tune = (int32_t)((double)((int)(c / 100.0 * 0x4000) * 2048) * (1.0 / 12.0));
}

void dx7_tg_midi(dx7_tg_t *t, const uint8_t *m, int len)
{
	if (len < 1 || !dx7_tg_takes(t, m)) return;
	switch (m[0] & 0xF0) {
	case 0x90:
		if (len >= 3 && m[2]) {
			const int n = m[1] & 127;
			if (n >= t->note_lo && n <= t->note_hi) key_on(t, n, m[2] & 127);
			break;
		}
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
		} else if (m[1] == 1 || m[1] == 2 || m[1] == 4) {
			if (m[1] == 1) t->ctrl.modwheel_cc = m[2] & 127;
			if (m[1] == 2) t->ctrl.breath_cc = m[2] & 127;
			if (m[1] == 4) t->ctrl.foot_cc = m[2] & 127;
			dx7_ctrl_refresh(&t->ctrl);
		}
		break;
	case 0xD0:
		if (len >= 2) { t->ctrl.aftertouch_cc = m[1] & 127; dx7_ctrl_refresh(&t->ctrl); }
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

/* Dexed's Cartridge::packProgram: a voice -> its 128 bytes of a 32-voice bank */
void dx7_voice_pack(const uint8_t *p, uint8_t b[128])
{
	for (int op = 0; op < 6; op++) {
		const uint8_t *o = p + op * 21;
		uint8_t *d = b + op * 17;
		for (int i = 0; i < 11; i++) d[i] = o[i] & 0x7F;
		d[11] = (uint8_t)(((o[12] & 3) << 2) | (o[11] & 3));
		d[12] = (uint8_t)(((o[20] & 15) << 3) | (o[13] & 7));
		d[13] = (uint8_t)(((o[15] & 7) << 2) | (o[14] & 3));
		d[14] = o[16] & 0x7F;
		d[15] = (uint8_t)(((o[18] & 31) << 1) | (o[17] & 1));
		d[16] = o[19] & 0x7F;
	}
	for (int i = 0; i < 8; i++) b[102 + i] = p[126 + i] & 0x7F;
	b[110] = p[134] & 0x1F;
	b[111] = (uint8_t)(((p[136] & 1) << 3) | (p[135] & 7));
	for (int i = 0; i < 4; i++) b[112 + i] = p[137 + i] & 0x7F;
	b[116] = (uint8_t)(((p[143] & 7) << 4) | ((p[142] & 7) << 1) | (p[141] & 1));
	b[117] = p[144] & 0x7F;
	for (int i = 0; i < 10; i++) b[118 + i] = p[145 + i] & 0x7F;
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
