/* dx7_freq.c - see dx7_freq.h. A port of Freqlut::lookup (upstream/dexed source/msfa/freqlut.cc, GPL-3,
   (C) Google Inc.); the tables are made by tools/mkfreq.py. */
#include "dx7_freq.h"
#include "dx7_freq_tab.h"

int32_t dx7_freq_lookup(int32_t logfreq)
{
	int ix = (logfreq & 0xffffff) >> 14;
	int32_t lowbits = logfreq & 0x3fff;
	int32_t y = dx7_freq_lut[ix] + (int32_t)(((int64_t)dx7_freq_d[ix] * lowbits) >> 14);
	int hibits = logfreq >> 24;
	return y >> (20 - hibits);
}
