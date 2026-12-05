/* dx7_tg.h - a tone generator of the DX7 core (Ф2: one TG on all 128 engine voices; Ф3: eight, the voices shared):
   the voice of a patch, MIDI note on / off, sustain, pitch bend, program change of its bank; it drives the FM
   engine through its command queue (dx7_engine.h DX7C_*). LFO, pitch EG, mod wheel / aftertouch: Ф3 (the TG
   writes the neutral values: LFO pitch 0, pitch EG 0, AM pt of depth 0). */
#pragma once
#include <stdint.h>

#define DX7_TG_MAXV 128

typedef struct {
	int tg;                       /* 0..7: its registers in the engine */
	int v0, nv;                   /* its engine voices: v0 .. v0 + nv - 1 */
	uint8_t patch[156];           /* the voice (Dexed's unpacked order) */
	int channel;                  /* MIDI channel 0..15, -1 = omni */
	int bend, bend_range;         /* the pitch wheel (-8192..8191), semitones */
	int sustain;
	/* per engine voice */
	int8_t note[DX7_TG_MAXV];     /* -1: free */
	uint8_t down[DX7_TG_MAXV], held[DX7_TG_MAXV];
	uint32_t age[DX7_TG_MAXV];
	uint32_t clock;
	uint32_t steals;
} dx7_tg_t;

void dx7_tg_init(dx7_tg_t *t, int tg, int v0, int nv);
void dx7_tg_patch(dx7_tg_t *t, const uint8_t patch[156]);   /* takes effect at the next note on */
void dx7_tg_midi(dx7_tg_t *t, const uint8_t *msg, int len); /* one channel message */
void dx7_tg_all_off(dx7_tg_t *t);
int dx7_tg_active(const dx7_tg_t *t);                       /* keys down or held by the sustain pedal */

/* the engine queue (dx7_tg.c): a command, then dx7q_commit() ends a batch; dx7q_room() = free entries */
void dx7q_cmd(uint32_t addr, uint32_t data);
void dx7q_commit(void);
int dx7q_room(void);

/* the banks: a 4104-byte .syx (or 4096 raw) -> 32 voices unpacked (Dexed's Cartridge::unpackProgram) */
int dx7_bank_unpack(const uint8_t *data, int len, int voice, uint8_t patch[156]);
void dx7_voice_name(const uint8_t patch[156], char name[11]);
extern const uint8_t dx7_init_voice[156];                   /* Dexed's INIT VOICE */
