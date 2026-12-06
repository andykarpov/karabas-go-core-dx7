/* dx7_perf.h - performances of the DX7 core (Ф3): the setup of the 8 TGs and the reverb, in the files of MiniDexed
   (github.com/probonopd/MiniDexed, src/performanceconfig.cpp): "Key<TG>=value" lines, TG 1..8 (a file of a 16-TG
   MiniDexed: TGs 9..16 ignored); SD:/performance.ini = performance 1 ("Default"), SD:/performance/NNNNNN_Name.ini
   the others (NNNNNN = 2..); voice banks SD:/sysex/voice/NNNNNN_name.syx (BankNumber = NNNNNN - 1).
   Values as MiniDexed reads them (its defaults when a key is missing); what the core does not have yet is kept
   (saved back as read): Cutoff / Resonance, PortamentoMode, CompressorEnable, the plate reverb's LowDamp /
   LowPass / Diffusion. */
#pragma once
#include <stdint.h>

#define DX7_PERF_TG 8

typedef struct {
	int bank, voice;          /* BankNumber 0..16383, VoiceNumber 0..31 (the file: 1..32) */
	int channel;              /* MIDIChannel: 0 off, 1..16, > 16 omni (saved as 255) */
	int volume, pan, detune;  /* 0..127, 0..127, -99..99 (Dexed's master tune, cents) */
	int cutoff, resonance;    /* 0..99 (not used: the core has no filter) */
	int note_lo, note_hi, shift;
	int send;                 /* ReverbSend 0..99 */
	int pb_range, pb_step;    /* 0..12 */
	int porta_mode, porta_gliss, porta_time;   /* Ф6: gliss and time (Synth_Dexed: on = time > 0; the mode is kept) */
	int has_voice;            /* VoiceData given: it is the voice (not bank / voice) */
	uint8_t voice_data[156];  /* Dexed's unpacked order */
	int mono;                 /* Ф6: the mono mode */
	int mw_range, mw_target, fc_range, fc_target, bc_range, bc_target, at_range, at_target;   /* 0..99, 0..7 */
} dx7_perf_tg_t;

typedef struct {
	dx7_perf_tg_t tg[DX7_PERF_TG];
	int compressor;
	int rv_enable, rv_size, rv_highdamp, rv_lowdamp, rv_lowpass, rv_diffusion, rv_level;   /* 0..99 */
} dx7_perf_t;

void dx7_perf_defaults(dx7_perf_t *p);                   /* MiniDexed's values of the missing keys */
int dx7_perf_parse(dx7_perf_t *p, const char *text);      /* the keys of a file's text over p; the keys taken */
int dx7_perf_format(const dx7_perf_t *p, char *out, int n);   /* the file's text (MiniDexed's order); its length */
/* the reverb of a performance -> the engine's registers (Freeverb: room, damp, wet; dx7_engine.h DX7E_RV*) */
void dx7_perf_reverb(const dx7_perf_t *p, int *en, int *fb, int *damp1, int *wet);
