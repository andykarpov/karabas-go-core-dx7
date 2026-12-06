/* dx7_app.h - the state of the DX7 core that the UI screens (ui_*.c) show and change; it lives in main.c.
   The TGs belong to the tick interrupt: the UI reads them, and changes them only through these calls (a TG's
   settings as a whole, a voice, a patch) that the tick takes at its start. */
#pragma once
#include <stdint.h>
#include "dx7_tg.h"
#include "dx7_perf.h"

#define NTG 8
#define MAXB 128
#define MAXP 128

extern dx7_tg_t tgs[NTG];
extern struct app_sel { int b, v; } sel[NTG];   /* per TG: its bank (-1 INIT VOICE, nb the MIDI bank) and voice */
extern int cur_tg;                               /* the TG the screens show */
extern int nb;                                   /* the banks found */
extern char bdir[16], bname[MAXB][64];           /* their folder and file names (in bdir) */
extern int bnum[MAXB];                           /* MiniDexed's numbers (-1: /dx7) */
extern struct app_perf { int num; char name[40]; } perf[MAXP];   /* the performances of the bank perf_bank */
extern int np, cur_p;                            /* cur_p: the loaded one in perf[] (-1: another bank or none) */
/* Ф6-2: MiniDexed's performance banks, the folders SD:/performance/NNN_Name; num 0: the flat /performance */
#define MAXPB 64
extern struct app_pbank { int num; char name[24]; } pbank[MAXPB];
extern int npb, perf_bank, pdef;                 /* the banks; the one in perf[]; the one with SD:/performance.ini */
extern int cur_pb, cur_pnum;                     /* the loaded performance: its bank (-1: none), number, name */
extern char cur_pname[40];
void perf_list(int b);                           /* perf[] = the performances of bank b */
extern dx7_perf_t cur_perf;                      /* the performance loaded (its reverb and what the core keeps) */
extern char status[64];

/* a TG's settings as the UI edits them */
typedef struct {
	int off, channel;            /* channel -1 omni, 0..15 */
	int lo, hi, shift, vol, pan, send, tune, br, bs;
	int mono, porta, gliss;      /* Ф6: MonoMode, PortamentoTime 0..99, PortamentoGlissando */
	int cutoff, reso;            /* Ф6-3: FilterCutoff, FilterResonance 0..99 */
	dx7_fmmod_t m[4];            /* wheel, foot, breath, aftertouch */
} app_tg_t;
extern app_tg_t app_tg[NTG];
void app_tg_changed(int t);      /* the tick takes app_tg[t] (at most once a frame; notes off if the routing changed) */
void app_sync(void);             /* app_tg from the TGs (after a performance or at the start) */
void app_frame(void);            /* the end of a frame: publish what changed */

void app_voice(int t, int b, int v);                 /* TG t plays voice v of bank b */
void app_patch(int t, const uint8_t p[156]);         /* TG t's voice is p (from its next note) */
void app_levels(uint16_t pk[NTG]);                  /* each TG's level peak (0..32767, 0xFFFF over) since the last call */

void app_reverb(void);                               /* cur_perf.rv_* -> the engine */
int perf_load(int i);
int perf_save_over(void);                            /* over the current file */
int perf_save_as(const char *name);                  /* a new number, this name */

int bank_read(int b, uint8_t data[4104]);            /* bank b's file (4104 or 4096 -> 4104 with its header); 0 ok */
int bank_write(const char *file, const uint8_t data[4104]);   /* /sysex/voice/file (or bdir); 0 ok */
int bank_delete(int b);
void banks_rescan(void);
void send_voice(int t, int ch);
void send_patch(const uint8_t p[156], int ch);
void send_bank_data(const uint8_t data[4104], int ch);
int app_channel_of(int t);                           /* its MIDI channel for SysEx out (omni / off: 0) */
unsigned app_midi_bytes(void);                       /* MIDI bytes taken so far (the activity dot) */
int app_midi_bank(void);                             /* 1: a bulk dump is in RAM (bank nb) */
