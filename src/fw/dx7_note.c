/* dx7_note.c - see dx7_note.h. A port of Dx7Note::init and its helpers (upstream/dexed source/msfa/dx7note.cc,
   GPL-3, (C) Google Inc. / Pascal Gauthier), standard tuning, no MTS. */
#include "dx7_note.h"
#include "dx7_note_tab.h"

static const int32_t coarsemul[32] = {
	-16777216, 0, 16777216, 26591258, 33554432, 38955489, 43368474, 47099600,
	50331648, 53182516, 55732705, 58039632, 60145690, 62083076, 63876816,
	65546747, 67108864, 68576247, 69959732, 71268397, 72509921, 73690858,
	74816848, 75892776, 76922906, 77910978, 78860292, 79773775, 80654032,
	81503396, 82323963, 83117622
};

static const uint8_t velocity_data[64] = {
	0, 70, 86, 97, 106, 114, 121, 126, 132, 138, 142, 148, 152, 156, 160, 163,
	166, 170, 173, 174, 178, 181, 184, 186, 189, 190, 194, 196, 198, 200, 202,
	205, 206, 209, 211, 214, 216, 218, 220, 222, 224, 225, 227, 229, 230, 232,
	233, 235, 237, 238, 240, 241, 242, 243, 244, 246, 246, 248, 249, 250, 251,
	252, 253, 254
};

static const uint8_t exp_scale_data[] = {
	0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 14, 16, 19, 23, 27, 33, 39, 47, 56, 66,
	80, 94, 110, 126, 142, 158, 174, 190, 206, 222, 238, 250
};

static const int levellut[20] = {
	0, 5, 9, 13, 17, 20, 23, 25, 27, 29, 31, 33, 35, 37, 39, 41, 42, 43, 45, 46
};

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

int dx7_scale_velocity(int velocity, int sensitivity)
{
	int clamped = imax(0, imin(127, velocity));
	int vel_value = velocity_data[clamped >> 1] - 239;
	return ((sensitivity * vel_value + 7) >> 3) << 4;
}

int dx7_scale_rate(int midinote, int sensitivity)
{
	int x = imin(31, imax(0, midinote / 3 - 7));
	return (sensitivity * x) >> 3;
}

static int scale_curve(int group, int depth, int curve)
{
	int scale;
	if (curve == 0 || curve == 3) {
		scale = (group * depth * 329) >> 12;
	} else {
		int raw = exp_scale_data[imin(group, (int)sizeof exp_scale_data - 1)];
		scale = (raw * depth * 329) >> 15;
	}
	return curve < 2 ? -scale : scale;
}

int dx7_scale_level(int midinote, int break_pt, int left_depth, int right_depth, int left_curve, int right_curve)
{
	int offset = midinote - break_pt - 17;
	if (offset >= 0)
		return scale_curve((offset + 1) / 3, right_depth, right_curve);
	return scale_curve(-(offset - 1) / 3, left_depth, left_curve);
}

int32_t dx7_osc_freq(int midinote, int mode, int coarse, int fine, int detune)
{
	int32_t logfreq;
	if (mode == 0) {
		logfreq = 50857777 + ((1 << 24) / 12) * midinote;
		logfreq += dx7_detune[midinote & 127][detune < 0 ? 0 : detune > 14 ? 14 : detune];
		logfreq += coarsemul[coarse & 31];
		if (fine) logfreq += dx7_fine[fine < 100 ? fine : 99];
	} else {
		logfreq = (4458616 * ((coarse & 3) * 100 + fine)) >> 3;
		logfreq += detune > 7 ? 13457 * (detune - 7) : 0;
	}
	return logfreq;
}

void dx7_note_setup(dx7_notecfg_t *c, const uint8_t patch[156], int midinote, int velocity)
{
	for (int op = 0; op < 6; op++) {
		const uint8_t *o = patch + op * 21;
		dx7_opcfg_t *q = &c->op[op];
		for (int i = 0; i < 4; i++) { q->rates[i] = o[i]; q->levels[i] = o[4 + i]; }
		int outlevel = o[16];
		outlevel = outlevel >= 20 ? 28 + outlevel : levellut[outlevel];
		outlevel += dx7_scale_level(midinote, o[8], o[9], o[10], o[11], o[12]);
		outlevel = imin(127, outlevel);
		outlevel = outlevel << 5;
		outlevel += dx7_scale_velocity(velocity, o[15]);
		outlevel = imax(0, outlevel);
		q->outlevel = (uint16_t)outlevel;
		q->rate_scaling = (uint8_t)dx7_scale_rate(midinote, o[13]);
		q->mode = o[17];
		q->basepitch = dx7_osc_freq(midinote, o[17], o[18], o[19], o[20]);
		q->ams = o[14] & 3;
	}
	c->algo = patch[134];
	c->fb_shift = patch[135] != 0 ? 8 - patch[135] : 16;
	c->sync = patch[136] != 0;
	c->opswitch = patch[155];
}
