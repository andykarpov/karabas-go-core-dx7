// tb_rvb - the RTL reverb (src/rtl/dx7_reverb.v) against its C model (engine/dx7_reverb.c), bit for bit, on an
// SDRAM slave with the protocol of dx7_sdram.v (8-word bursts from an aligned line, CTI 010 .. 111, single word
// writes) and random waits (the CPU's transactions before ours), the SDRAM filled with garbage (the lines must
// read 0 before their first write). Sends: noise bursts (loud: the saturations), sines, silence; random enable
// toggles and parameters (extremes too) at random samples. Part of karabas-go-core-dx7 (GPL-3).
// Usage: obj_rvb/tb_rvb [samples] [seed] [clocks per sample]
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "Vdx7_reverb.h"
#include "verilated.h"
#include "dx7_reverb.h"

static uint32_t rs = 1;
static uint32_t rnd(uint32_t n) { rs = rs * 1103515245u + 12345u; return (rs >> 8) % n; }

int main(int argc, char **argv) {
    const long nsmp = argc > 1 ? atol(argv[1]) : 20000;
    rs = argc > 2 ? (uint32_t)atoi(argv[2]) : 1;
    const int per = argc > 3 ? atoi(argv[3]) : 700;
    Verilated::commandArgs(argc, argv);
    Vdx7_reverb *t = new Vdx7_reverb;
    std::vector<uint32_t> sd(1u << 23);
    for (auto &w : sd) w = (uint32_t)rnd(1u << 24) << 8 ^ rnd(256);   // garbage
    // the slave
    int busy = 0, wait = 0, bn = 0; uint32_t badr = 0;
    long bad = 0, protocol = 0, nout = 0, nonzero = 0, bursts = 0, writes = 0;
    int en = 0, fb = 0, damp1 = 0, wet = 0;
    t->clk = 0; t->reset = 1; t->smp_stb = 0; t->send = 0; t->en = 0; t->fb = 0; t->damp1 = 0; t->wet = 0; t->m_ack = 0;
    for (int i = 0; i < 4; i++) { t->clk = 1; t->eval(); t->clk = 0; t->eval(); }
    t->reset = 0;
    std::vector<int16_t> expect;   // the C model's outputs, in order
    long got = 0, peak = 0;
    double ph = 0; int mode = 0, mode_left = 0;
    for (long n = 0; n < nsmp; n++) {
        // the sample's input and the register changes (before its strobe: the C model takes them in the same order)
        if (mode_left-- <= 0) { mode = rnd(5); mode_left = 200 + rnd(3000); }
        int16_t in;
        switch (mode) {
        case 0: in = (int16_t)(rnd(65536) - 32768); break;                       // loud noise
        case 1: ph += 0.031; in = (int16_t)(20000 * sin(ph)); break;
        case 2: in = 0; break;
        case 3: in = (n / 700) & 1 ? 32767 : -32768; break;                     // a loud square: acc > 18 bits
        default: in = (int16_t)((int)rnd(4096) - 2048); break;
        }
        if (n == 50 || rnd(2500) == 0) en = n < 50 ? 1 : (rnd(2) ? 1 : !en);
        if (n == 0 || rnd(2000) == 0) {
            switch (rnd(4)) {
            case 0: fb = 32112; damp1 = 0; wet = 32767; break;                     // the loudest
            case 1: fb = rnd(65536); damp1 = rnd(65536); wet = rnd(65536); break;  // anything the CPU may write
            default: { int f, d; dx7_reverb_coefs(rnd(32768), rnd(32768), &f, &d); fb = f; damp1 = d; wet = rnd(32768); }
            }
        }
        if (getenv("TB_V") && (en != t->en || (fb & 0x7FFF) != t->fb || (damp1 & 0x7FFF) != t->damp1 || wet != t->wet))
            printf("n %ld: en %d fb %d damp1 %d wet %d\n", n, en, fb, damp1, wet);
        t->en = en; t->fb = fb & 0x7FFF; t->damp1 = damp1 & 0x7FFF; t->wet = wet;
        dx7_reverb_set(en, fb, damp1, wet);
        int16_t o[2];
        dx7_reverb_sample(in, o);
        expect.push_back(o[0]); expect.push_back(o[1]);
        t->send = in;
        for (int c = 0; c < per; c++) {
            t->smp_stb = c == 0;
            // the slave drives this clock: an ack (a burst's word with its data)
            const int ack = busy && wait == 0;
            t->m_ack = ack;
            if (ack && busy == 1) {
                t->m_dat = sd[(badr & ~7u) | ((badr + bn) & 7u)];
                if ((bn == 7) != (t->m_cti == 7)) protocol++;
            }
            if (busy && (t->m_adr != badr || !t->m_cyc)) protocol++;   // the request held to its last ack
            t->clk = 1; t->eval();
            t->clk = 0; t->eval();
            if (t->wet_stb) {
                const int16_t l = (int16_t)t->wet_l, r = (int16_t)t->wet_r;
                if (l != expect[got] || r != expect[got + 1]) {
                    if (bad++ < 10) printf("sample %ld: rtl %d %d, model %d %d\n", got / 2, l, r, expect[got], expect[got + 1]);
                }
                if (l || r) nonzero++;
                if (abs(l) > peak) peak = abs(l);
                got += 2; nout++;
            }
            // the slave after the edge
            if (ack) {
                if (busy == 1 && ++bn < 8) wait = rnd(5) == 0 ? 1 + rnd(3) : 1;
                else busy = 0;
            } else if (busy) wait--;
            if (!busy && !ack && t->m_cyc) {
                badr = t->m_adr;
                if (badr < 0x7E0000u || badr >= 0x7E0000u + 24 * 1024) protocol++;
                wait = 2 + (rnd(3) == 0 ? rnd(40) : 0);   // ACTIVE etc., sometimes a CPU line fill first
                if (t->m_we) { sd[badr] = t->m_wdat; busy = 2; writes++; }
                else {
                    if (t->m_cti != 2 || (badr & 7)) protocol++;
                    busy = 1; bn = 0; bursts++;
                }
            } else if (!busy && ack && t->m_cyc) protocol++;   // cyc must drop after the last ack
        }
    }
    printf("tb_rvb: %ld samples (%d clocks each), %ld outputs (%ld not 0, peak %ld), %ld bursts, %ld writes, "
           "%ld mismatches, %ld protocol errors, overrun %d\n",
           nsmp, per, nout, nonzero, peak, bursts, writes, bad, protocol, (int)t->overrun);
    const int ovr = t->overrun;
    delete t;
    if (ovr) return 1;
    return (bad || protocol) ? 1 : 0;
}
