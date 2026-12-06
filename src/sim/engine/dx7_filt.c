/* dx7_filt.c - C model of the TG filter (dx7_filt.h): the microprogram of src/tools/mkfilt.py */
#include <string.h>
#include "dx7_filt.h"
#include "dx7_filt_prog.h"

void dx7_filt_init(dx7_filt_t *f)
{
	memset(f, 0, sizeof *f);
	for (int t = 0; t < DX7F_NTG; t++) f->bypass[t] = 1;
}

static int32_t sat32(int64_t v) { return v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : (int32_t)v; }

void dx7_filt_run(dx7_filt_t *f, const int32_t x[DX7F_NTG], const uint32_t g[DX7F_NTG][3], int64_t acc[3],
                  int32_t out[DX7F_NTG][3])
{
	for (int i = 0; i < DX7F_N; i++)
		for (int t = 0; t < DX7F_NTG; t++) {
			const int a = dx7f_prog[i].a, b = dx7f_prog[i].b, c = dx7f_prog[i].c, d = dx7f_prog[i].d, ks = dx7f_prog[i].k;
			if (dx7f_prog[i].cond && !f->bypass[t]) continue;
			int32_t *r = f->r[t];
			const int32_t va = a == DX7F_XIN ? x[t] : r[a];
			const int32_t diff = sat32((int64_t)va - r[b]);
			const int32_t k = ks < DX7F_KC ? dx7f_kconst[ks] : ks <= DX7F_K_COMP ? f->k[t][ks - DX7F_K_LPC]
			                : ks == DX7F_K_H ? f->h[t] : (int32_t)g[t][ks - DX7F_K_GL];
			const int sh = dx7f_sh[dx7f_prog[i].sh];
			const int64_t m = (int64_t)diff * k;
			/* away from zero at 15 / 17 (the filter), to nearest at 23 (the mix), exact at 0 */
			const int64_t rnd = sh == 23 ? (int64_t)1 << 22 : sh && m >= 0 ? ((int64_t)1 << sh) - 1 : 0;
			const int64_t p = (m + rnd) >> sh;
			if (dx7f_prog[i].acc) {
				const int ch = dx7f_prog[i].acc - 1;
				acc[ch] += p;
				out[t][ch] = (int32_t)p;
				continue;
			}
			const int32_t v = sat32(p + r[c]);
			if (d == DX7F_DH) { int32_t hh = v >> 14; f->h[t] = hh > 20480 ? 20480 : hh < -20480 ? -20480 : hh; }
			else if (d != DX7F_DNONE && d) r[d] = v;
		}
}
