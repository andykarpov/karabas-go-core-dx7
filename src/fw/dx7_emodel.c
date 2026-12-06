/* The model of src/rtl/dx7_engine.v for the ISS (src/sim/iss.cpp): the same registers, the tick, the test tone,
   and the FM engine (Ф2): its C model src/sim/engine/dx7_eng.c (bit for bit with dx7_fm.v), the queue included;
   the reverb (Ф3): src/sim/engine/dx7_reverb.c (bit for bit with dx7_reverb.v). */
#include <stdio.h>
#include <stdint.h>
#include "dx7_engine.h"
#include "../sim/engine/dx7_eng.h"
#include "../sim/engine/dx7_reverb.h"

static dx7_eng_t eng;
static int eng_up;
static uint32_t cadr;
static uint32_t peak;

static uint32_t run, tone, pending, tick_len = 64, tick_cnt, late, nsmp, ph;
static int rv_en, rv_fb = 27525, rv_damp1 = 6554, rv_wet = 16384;
static int16_t sat17(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
static FILE *wav;
static uint32_t wav_n;

void dx7e_strobe(void)
{
    nsmp++;
    if (!eng_up) { dx7_eng_reset(&eng); eng_up = 1; }
    const int16_t fm = dx7_eng_sample(&eng);
    int16_t w[2];
    dx7_reverb_sample(eng.out_s, w);
    const int16_t sl = tone ? ((ph & 32) ? -2048 : 2048) : sat17(eng.out_l + w[0]);
    const int16_t sr = tone ? ((ph & 32) ? -2048 : 2048) : sat17(eng.out_r + w[1]);
    if ((uint32_t)(fm < 0 ? -fm : fm) > peak) peak = (uint32_t)(fm < 0 ? -fm : fm);
    ph = (ph + 1) & 63;
    if (wav) { int16_t w[2] = { sl, sr }; fwrite(w, 2, 2, wav); wav_n++; }
    if (run)
    {
        if (tick_cnt + 1 >= tick_len) { tick_cnt = 0; if (pending) late++; pending = 1; }
        else tick_cnt++;
    }
}
uint32_t dx7e_read(uint32_t o)
{
    switch (o)
    {
    case DX7E_LATE_OFS: return late;
    case DX7E_SMP_OFS: return nsmp;
    case DX7E_STAT_OFS: return (run << 2) | (uint32_t)dx7e_irq();
    case DX7E_CFREE_OFS: return eng_up ? (uint32_t)dx7_eng_free(&eng) : 512;
    case DX7E_FMST_OFS: return eng.q_lost & 0xffff;
    case DX7E_RVB_OFS: return 0;   /* the model is never late */
    case DX7E_PLAY_OFS: case DX7E_PLAY_OFS + 4: case DX7E_PLAY_OFS + 8: case DX7E_PLAY_OFS + 12:
        return eng_up ? eng.play[(o - DX7E_PLAY_OFS) >> 2] : 0;
    case DX7E_PEAK_OFS: case DX7E_PEAK_OFS + 4: case DX7E_PEAK_OFS + 8: case DX7E_PEAK_OFS + 12:
        return eng_up ? eng.peak[(o - DX7E_PEAK_OFS) >> 1] | (uint32_t)eng.peak[((o - DX7E_PEAK_OFS) >> 1) + 1] << 16 : 0;
    }
    return 0;
}
void dx7e_write(uint32_t o, uint32_t v)
{
    switch (o)
    {
    case DX7E_CTRL_OFS:
        if ((v & 1) && !run) { tick_cnt = 0; pending = 0; }
        run = v & 1; tone = (v >> 1) & 1;
        break;
    case DX7E_TICK_OFS: tick_len = (v & 0xffff) ? (v & 0xffff) : 1; break;
    case DX7E_ACK_OFS: pending = 0; break;
    case DX7E_CADR_OFS: cadr = v & 0x3fff; break;
    case DX7E_CDAT_OFS:
    case DX7E_CFREE_OFS:
        if (!eng_up) { dx7_eng_reset(&eng); eng_up = 1; }
        if (o == DX7E_CFREE_OFS) dx7_eng_push(&eng, DX7C_COMMIT, 0);
        else { dx7_eng_push(&eng, cadr, v); cadr = (cadr + 1) & 0x3fff; }
        break;
    case DX7E_RVB_OFS: rv_en = v & 1; dx7_reverb_set(rv_en, rv_fb, rv_damp1, rv_wet); break;
    case DX7E_RVP_OFS: rv_fb = v & 0x7fff; rv_damp1 = (v >> 16) & 0x7fff; dx7_reverb_set(rv_en, rv_fb, rv_damp1, rv_wet); break;
    case DX7E_RVW_OFS: rv_wet = v & 0xffff; dx7_reverb_set(rv_en, rv_fb, rv_damp1, rv_wet); break;
    case DX7E_PEAK_OFS: if (eng_up) dx7_eng_peak_clear(&eng); break;
    case DX7E_MIX_OFS: if (!eng_up) { dx7_eng_reset(&eng); eng_up = 1; } eng.mix_shift = v & 7; break;
    }
}
int dx7e_irq(void) { return run && pending; }
uint32_t dx7e_to_irq(void) { return !run ? ~0u : pending ? 0 : tick_len - tick_cnt; }

static void wr32(uint32_t v) { fwrite(&v, 4, 1, wav); }
static void wr16(uint16_t v) { fwrite(&v, 2, 1, wav); }
void dx7e_wav(const char *path)
{
    wav = fopen(path, "wb");
    if (wav) { uint8_t z[44] = { 0 }; fwrite(z, 1, 44, wav); }
}
void dx7e_report(void)
{
    fprintf(stderr, "ENGINE samples %u late ticks %u, FM peak %u, queue lost %u\n", nsmp, late, peak, eng.q_lost);
    if (!wav) return;
    fseek(wav, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, wav); wr32(36 + wav_n * 4); fwrite("WAVEfmt ", 1, 8, wav);
    wr32(16); wr16(1); wr16(2); wr32(48000); wr32(48000 * 4); wr16(4); wr16(16);
    fwrite("data", 1, 4, wav); wr32(wav_n * 4);
    fclose(wav); wav = 0;
}
