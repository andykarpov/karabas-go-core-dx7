/* dx7_reverb.h - the C model of the reverb of the DX7 core (dx7_reverb.c; the RTL: src/rtl/dx7_reverb.v) */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define DX7_RVB_LINES 24
int dx7_reverb_len(int l);                               /* the length of line l (c * 12 + k) in samples */
void dx7_reverb_set(int en, int fb, int damp1, int wet); /* the registers (Q15: fb, damp1 15 bits, wet 16; taken at
                                                            the next boundary) */
void dx7_reverb_coefs(int room, int damp, int *fb, int *damp1);   /* Freeverb's room / damp (0..32767) -> regs */
void dx7_reverb_sample(int16_t in, int16_t out[2]);      /* one sample: the send in, the wet out (latency 64) */
#ifdef __cplusplus
}
#endif
