/* dx7_note.h - the CPU's part of a DX7 note on (Ф2): from a voice (156 bytes, Dexed's unpacked order), a
   midinote and a velocity, what the engine takes per operator (envelope configuration, base pitch, mode, AMS)
   and per voice (algorithm, feedback, key sync). Dexed's Dx7Note::init (upstream/dexed source/msfa/dx7note.cc,
   GPL-3), integer only (tools/mknote.py makes the double / float parts as tables); checked against Dx7Note's
   own fields by src/sim/dexed_ref/note_check. Shared by the firmware and the host checks. */
#pragma once
#include <stdint.h>

typedef struct {
	uint8_t rates[4], levels[4];
	uint16_t outlevel;      /* Env's outlevel_: 0 .. ~4300 */
	uint8_t rate_scaling;   /* 0..27 */
	uint8_t mode;           /* 0 ratio, 1 fixed */
	uint8_t ams;            /* 0..3: the AMS of the operator (the engine takes the TG's pt[ams]) */
	int32_t basepitch;      /* logfreq, Q24 octaves */
} dx7_opcfg_t;

typedef struct {
	dx7_opcfg_t op[6];      /* 0 = DX7 op6 .. 5 = op1 */
	uint8_t algo;           /* 0..31 */
	uint8_t fb_shift;       /* 8 - feedback, 16 = off */
	uint8_t sync;           /* OSC KEY SYNC */
	uint8_t opswitch;       /* bit op: on (Dexed's opSwitch_, patch byte 155) */
} dx7_notecfg_t;

void dx7_note_setup(dx7_notecfg_t *c, const uint8_t patch[156], int midinote, int velocity);

/* the parts, for the checks */
int dx7_scale_velocity(int velocity, int sensitivity);
int dx7_scale_rate(int midinote, int sensitivity);
int dx7_scale_level(int midinote, int break_pt, int left_depth, int right_depth, int left_curve, int right_curve);
int32_t dx7_osc_freq(int midinote, int mode, int coarse, int fine, int detune);
