/* dx7_reverb.h - Freeverb in integers on the CPU (Ф3 measurement; see dx7_reverb.c) */
#pragma once
#include <stdint.h>

int dx7_reverb_init(void);                                    /* the lines in the heap; 0 ok */
void dx7_reverb_params(int room, int damp, int wet_q15);     /* room, damp 0..32767 */
void dx7_reverb_block(const int16_t *in, int16_t *out, int n); /* mono in, interleaved stereo wet out */
