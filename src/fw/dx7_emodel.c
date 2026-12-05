/* The model of src/rtl/dx7_engine.v for the ISS (src/sim/iss.cpp): the same registers, the tick, the test tone. */
#include <stdio.h>
#include <stdint.h>
#include "dx7_engine.h"

static uint32_t run, tone, pending, tick_len = 64, tick_cnt, late, nsmp, ph;
static FILE *wav;
static uint32_t wav_n;

void dx7e_strobe(void)
{
    nsmp++;
    const int16_t s = tone ? ((ph & 32) ? -2048 : 2048) : 0;
    ph = (ph + 1) & 63;
    if (wav) { int16_t w[2] = { s, s }; fwrite(w, 2, 2, wav); wav_n++; }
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
    fprintf(stderr, "ENGINE samples %u late ticks %u\n", nsmp, late);
    if (!wav) return;
    fseek(wav, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, wav); wr32(36 + wav_n * 4); fwrite("WAVEfmt ", 1, 8, wav);
    wr32(16); wr16(1); wr16(2); wr32(48000); wr32(48000 * 4); wr16(4); wr16(16);
    fwrite("data", 1, 4, wav); wr32(wav_n * 4);
    fclose(wav); wav = 0;
}
