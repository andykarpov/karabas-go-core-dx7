/* dx7_tg.h - a tone generator of the DX7 core (Ф2: one TG on all 128 engine voices; Ф3: eight, the voices shared):
   the voice of a patch, MIDI note on / off, sustain, pitch bend, program change of its bank; it drives the FM
   engine through its command queue (dx7_engine.h DX7C_*). Ф3: the LFO, the pitch EG and the controllers
   (dx7_mod.h) once a tick: dx7_tg_tick. */
#pragma once
#include <stdint.h>
#include "dx7_mod.h"

#define DX7_TG_MAXV 128

typedef struct {
	int tg;                       /* 0..7: its registers in the engine */
	int v0, nv;                   /* its engine voices: v0 .. v0 + nv - 1 */
	uint8_t patch[156];           /* the voice (Dexed's unpacked order) */
	int channel;                  /* MIDI channel 0..15, -1 = omni */
	int off;                      /* takes no MIDI (MiniDexed's channel 0) */
	int note_lo, note_hi, shift;  /* the notes it takes (0..127) and their shift (semitones, -24..24) */
	int vol, pan, send;           /* the mix: volume 0..127 (linear), pan 0..127 (64 centre), reverb send 0..99 */
	uint32_t g_l, g_r, g_s;       /* their gains (dx7_tg_gains), written by dx7_tg_mix */
	int bend, bend_range, bend_step;   /* the pitch wheel (-8192..8191); semitones 0..12; 0 or the step 1..12 */
	int tune;                     /* detune -99..99 cents (MiniDexed's Detune = Dexed's master tune) */
	int32_t master_tune;          /* its logfreq offset (dx7_tg_tune), added to the bend (PBASE) */
	int mono;                     /* MiniDexed's MonoMode: kept, not done yet */
	int sustain;
	/* per engine voice */
	int8_t note[DX7_TG_MAXV];     /* -1: free */
	uint8_t down[DX7_TG_MAXV], held[DX7_TG_MAXV];
	uint32_t age[DX7_TG_MAXV];       /* the clock at its last key on / off (0: never played) */
	int8_t pitch[DX7_TG_MAXV];       /* the last note it played (Dexed's midi_note) */
	uint32_t seq[DX7_TG_MAXV];       /* the order of its last key down (Dexed's keydown_seq) */
	uint32_t kon_tick[DX7_TG_MAXV];  /* the tick of its last key on: the engine's play map has it from the next */
	int rr;                          /* Dexed's currentNote: where the search starts */
	uint32_t clock, seqn, ticks;
	uint32_t steals;
	/* Ф3: the modulation (dx7_mod.h), once a tick */
	dx7_lfo_t lfo;
	dx7_ctrl_t ctrl;
	dx7_penv_t penv[DX7_TG_MAXV];
	int32_t penv_out[DX7_TG_MAXV];   /* the last PENV written */
	dx7_tgmod_t mod_out;             /* the last LFOP / PT written */
	int mod_valid;
} dx7_tg_t;

void dx7_tg_init(dx7_tg_t *t, int tg, int v0, int nv);
void dx7_tg_patch(dx7_tg_t *t, const uint8_t patch[156]);   /* takes effect at the next note on */
void dx7_tg_midi(dx7_tg_t *t, const uint8_t *msg, int len); /* one channel message */
void dx7_tg_all_off(dx7_tg_t *t);
void dx7_tg_gains(dx7_tg_t *t);                             /* vol / pan / send -> g_l / g_r / g_s (float: not in the tick) */
void dx7_tg_mix(dx7_tg_t *t);                               /* writes g_l / g_r / g_s (DX7C_GL / GR / GS) */
void dx7_tg_tune(dx7_tg_t *t);                              /* tune -> master_tune (float: not in the tick) */
void dx7_tg_pbase(dx7_tg_t *t);                             /* writes PBASE: the bend + master_tune */
int dx7_tg_takes(const dx7_tg_t *t, const uint8_t *msg);   /* a channel message for this TG (on, its channel) */
int dx7_tg_active(const dx7_tg_t *t);                       /* keys down or held by the sustain pedal */
void dx7_tg_tick(dx7_tg_t *t);                              /* once a tick (64 samples), after the MIDI of the tick */
/* room in the engine queue for one more MIDI message (the worst: all notes off = a KEYOFF per voice); the caller
   leaves the rest of the MIDI in its ring for the next tick (the queue drains every sample) */
int dx7_tg_room(const dx7_tg_t *t);

/* the engine queue (dx7_tg.c): a command, then dx7q_commit() ends a batch; dx7q_room() = free entries */
void dx7q_cmd(uint32_t addr, uint32_t data);
void dx7q_commit(void);
int dx7q_room(void);
void dx7q_play_map(uint32_t map[4]);   /* the engine's play map (DX7E_PLAY_OFS): bit v & 31 of word v >> 5 */

/* the banks: a 4104-byte .syx (or 4096 raw) -> 32 voices unpacked (Dexed's Cartridge::unpackProgram) */
int dx7_bank_unpack(const uint8_t *data, int len, int voice, uint8_t patch[156]);
void dx7_voice_name(const uint8_t patch[156], char name[11]);
void dx7_voice_pack(const uint8_t *patch, uint8_t packed[128]);   /* the inverse of dx7_bank_unpack's voice */
extern const uint8_t dx7_init_voice[156];                   /* Dexed's INIT VOICE */
