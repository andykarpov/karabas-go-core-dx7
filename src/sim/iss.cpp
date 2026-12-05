#include <map>
#include <vector>
#include <algorithm>
// RV32IM ISS for the DX7 core (karabas: iss.cpp of core-ft2) (decoder and cache / time model from core-maximite / core-doom iss.cpp).
// Memory: SRAM 4 MB at 0x00000000, SDRAM 32 MB at 0x10000000, MMIO at 0x80000000 (uncached).
// Cache model as VexRiscv: I$ / D$ of 32-byte lines (1 way = direct-mapped, as the VexRiscv we build; more = LRU
// what-if), D$ write-through without allocate.
// Time model (core-doom Ф0.4, Verilator-calibrated for VexRiscv at the CPU clock; core-maximite checked 16K):
//   busy cycles = BASE * instr + line fills * (SDRAM --sdram-line | SRAM --sram-line) [+ --st * stores]
//   --wfifo D --wdrain C: SRAM stores are posted into a write FIFO of D entries that the SRAM drains at C clocks
//   per store; the CPU stalls only while it is full (the stalls are busy cycles; --st then counts SDRAM stores only).
//   time = busy + idle (kg_idle_us: the CPU waits for vsync / sleeps; it is not counted as busy).
//
// usage: iss ft2.bin [--org A] [--file name=path ...] [--mhz 75] [--base 1.5] [--sdram-line 28] [--sram-line 34]
//            [--st C] [--wfifo D --wdrain C] [--icache B] [--dcache B] [--ways W] [--max Minstr] [--prof file] [--shotdir dir]
//            [--sd img] [--sd-out img] [--sd-err N] [--sd-werr N] [--sd-die N] [--sd-nocrc]
//            [--wav out.wav] [--vtrace trace.bin] [--vmem sdram.bin [--vmem-mark N]]
// MMIO (src/fw/kg_rv32.c): 0x00 W console byte; 0x04 W mark id (prints the counters since the last mark);
//   0x08 W exit; 0x0c R busy cycles; 0x40 / 0x44 R microseconds lo / hi (time incl. idle; reading lo latches hi);
//   0x48 W idle microseconds; 0x4c W shot: address of a name, the frame buffer at --fb as 632 x 400 palette indices (bits 31..24) -> name.ppm;
//   0x50 W frame wait (frame statistics; idle to the next frame of the board video, 16.8 ms: 800 x 525 at 25 MHz);
//   0x1000..0x2fff the DX7 engine (src/fw/dx7_engine.h): the model dx7_emodel.c runs by its sample clock (48 kHz
//   of the time incl. idle); its interrupt = the external interrupt (CSR 0xBC0 mask, mie.MEIE, mstatus.MIE; the
//   CSRs, the trap entry and mret as VexRiscv; misaligned accesses do not trap here, they are counted). IDLE and
//   FRAME_WAIT end early when the interrupt rises (as the SoC); FRAME reads the frames waited to their end.
//   --wav: the engine output; --vtrace: its writes { sample clocks done, offset, value } (u32 x 3; the last record
//   { sample clocks, 0xffffffff, 0 }) and --vmem: the SDRAM at mark N (default: the end; before a quit frees
//   the module), for the replay (vreplay) and the RTL bench (tb_voice). The map is the board's (src/rtl/dx7_soc.v): the
//   input registers read as "nothing" (0x10 STAT 0, 0x14 UART_IN / 0x38 MIDI_IN none, 0x18..0x24 keys / mouse 0), 0x2c FRAME
//   counts the frame waits; the palette / cursor / VBASE / CURSOR writes are ignored.
//   0x60 / 0x64 / 0x68 the SPI master (spi_master.v): DATA (a byte; R: bit 8 busy = 0, the answer), CS, DIV; the
//   SD2 card = --sd img (sdcard.h); each byte costs 16 * (DIV + 1) busy cycles. 0x30 PAGE_W / 0x34 PAGE_V: the SRAM
//   pages of the frame window (a second SRAM image; the shot follows PAGE_V).
// Files: --file name=path puts the file into SDRAM from 0x11800000; the table at 0x11f00000:
//   64 entries of { char name[56]; uint32 addr; uint32 size } (name "" = end).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <vector>
#include <string>
#include "sdcard.h"
#include "../fw/dx7_engine.h"

static const uint32_t SRAM_SIZE = 4u << 20, SDRAM_BASE = 0x10000000u, SDRAM_SIZE = 32u << 20;
static const uint32_t FILES_BASE = 0x11800000u, FILES_END = 0x11f00000u, FTAB = 0x11f00000u;
static std::vector<uint8_t> sram(SRAM_SIZE + 8), sdram(SDRAM_SIZE + 8);
static SdCard sd;
// the palette (MMIO 0x400..0x7ff): the shot shows pixel index (bits 31..24) through it, as the board video does
static uint32_t pal[256];
static const char *sd_out = nullptr;
// SRAM pages (dx7_sram / dx7_video, src/fw/kg_pat.c): window accesses at and above pg_thr go to page pg_w
static std::vector<uint8_t> sram2(SRAM_SIZE + 8);
static uint32_t pg_w = 0, pg_thr = 0xffffffffu, pg_v = 0, pg_row = 400;
static inline uint8_t *page(uint32_t a, int reg, uint8_t *p) { return (reg == 0 && pg_w && a >= pg_thr) ? &sram2[a] : p; }
static inline uint8_t *host(uint32_t a, int &reg) {
    if (a < SRAM_SIZE) { reg = 0; return &sram[a]; }
    if (a - SDRAM_BASE < SDRAM_SIZE) { reg = 1; return &sdram[a - SDRAM_BASE]; }
    reg = -1; return nullptr;
}
struct Cache {
    uint32_t sets = 0, ways = 1;
    std::vector<uint32_t> tag, age;
    uint32_t clk = 0;
    void init(uint32_t bytes, uint32_t w) { ways = w ? w : 1; sets = bytes / 32 / ways; tag.assign(sets ? sets * ways : 1, 0xffffffffu); age.assign(tag.size(), 0); }
    bool miss(uint32_t a) {
        if (!sets) return true;
        uint32_t l = a >> 5, s = (l % sets) * ways;
        clk++;
        for (uint32_t w = 0; w < ways; w++) if (tag[s + w] == l) { age[s + w] = clk; return false; }
        uint32_t v = 0;
        for (uint32_t w = 1; w < ways; w++) if (age[s + w] < age[s + v]) v = w;
        tag[s + v] = l; age[s + v] = clk;
        return true;
    }
};
struct Cnt { uint64_t instr = 0, im[2] = {0, 0}, dm[2] = {0, 0}, st[2] = {0, 0}, vreg = 0; double busy = 0, idle = 0; };

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s ft2.bin [--file name=path] [--mhz 75] [--icache B] [--dcache B] ...\n", argv[0]); return 2; }
    uint64_t max_instr = 50000ull * 1000 * 1000;
    uint32_t icb = 16384, dcb = 8192, org = SDRAM_BASE, ways = 1, fb = 0x10000;
    double mhz = 75, base = 1.5, line_sd = 28, line_sr = 34, stc = 0, wdrain = 3;
    uint32_t wfifo = 0;
    const char *shotdir = ".";
    const char *wav_path = nullptr, *vmem_path = nullptr;
    long vmem_mark = -1;
    FILE *vtrace = nullptr;
    FILE *prof = 0;
    std::vector<std::pair<std::string, std::string>> files;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--max")) max_instr = strtoull(argv[++i], 0, 10) * 1000000ull;
        else if (!strcmp(argv[i], "--icache")) icb = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--dcache")) dcb = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--ways")) ways = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--org")) org = strtoul(argv[++i], 0, 0);
        else if (!strcmp(argv[i], "--fb")) fb = strtoul(argv[++i], 0, 0);
        else if (!strcmp(argv[i], "--mhz")) mhz = atof(argv[++i]);
        else if (!strcmp(argv[i], "--base")) base = atof(argv[++i]);
        else if (!strcmp(argv[i], "--sdram-line")) line_sd = atof(argv[++i]);
        else if (!strcmp(argv[i], "--sram-line")) line_sr = atof(argv[++i]);
        else if (!strcmp(argv[i], "--st")) stc = atof(argv[++i]);
        else if (!strcmp(argv[i], "--wfifo")) wfifo = strtoul(argv[++i], 0, 0);
        else if (!strcmp(argv[i], "--wdrain")) wdrain = atof(argv[++i]);
        else if (!strcmp(argv[i], "--prof")) prof = fopen(argv[++i], "w");
        else if (!strcmp(argv[i], "--shotdir")) shotdir = argv[++i];
        else if (!strcmp(argv[i], "--sd")) { if (!sd.load(argv[++i])) return 2; }
        else if (!strcmp(argv[i], "--sd-out")) sd_out = argv[++i];
        else if (!strcmp(argv[i], "--sd-err")) sd.err_every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--sd-werr")) sd.werr_every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--sd-die")) sd.die_after = atoll(argv[++i]);
        else if (!strcmp(argv[i], "--sd-nocrc")) sd.no_crc = true;
        else if (!strcmp(argv[i], "--wav")) wav_path = argv[++i];
        else if (!strcmp(argv[i], "--vtrace")) vtrace = fopen(argv[++i], "wb");
        else if (!strcmp(argv[i], "--vmem")) vmem_path = argv[++i];
        else if (!strcmp(argv[i], "--vmem-mark")) vmem_mark = atol(argv[++i]);
        else if (!strcmp(argv[i], "--file")) {
            std::string s = argv[++i]; size_t eq = s.find('=');
            if (eq == std::string::npos) { fprintf(stderr, "--file name=path\n"); return 2; }
            files.push_back({ s.substr(0, eq), s.substr(eq + 1) });
        }
        else { fprintf(stderr, "unknown %s\n", argv[i]); return 2; }
    }
    int reg;
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    size_t n = fread(host(org, reg), 1, 16u << 20, f);
    fclose(f);
    (void)n;
    {   // the file table
        uint32_t at = FILES_BASE, e = 0;
        for (auto &fl : files) {
            FILE *q = fopen(fl.second.c_str(), "rb");
            if (!q) { perror(fl.second.c_str()); return 2; }
            fseek(q, 0, SEEK_END); long sz = ftell(q); fseek(q, 0, SEEK_SET);
            if (at + sz > FILES_END || e >= 63 || fl.first.size() > 55) { fprintf(stderr, "files: no room for %s\n", fl.first.c_str()); return 2; }
            if (fread(host(at, reg), 1, sz, q) != (size_t)sz) { perror("read"); return 2; }
            fclose(q);
            uint8_t *t = host(FTAB + e * 64, reg);
            memset(t, 0, 64); memcpy(t, fl.first.c_str(), fl.first.size());
            uint32_t a = at, s = (uint32_t)sz; memcpy(t + 56, &a, 4); memcpy(t + 60, &s, 4);
            at = (at + (uint32_t)sz + 31) & ~31u; e++;
        }
        memset(host(FTAB + e * 64, reg), 0, 64);
    }
    memcpy(host(FTAB + 64 * 64, reg), "KGFT", 4);   // the bench mark (syscalls.c kg_bench): a scenario runs, no board input
    Cache ic, dc; ic.init(icb, ways); dc.init(dcb, ways);
    uint32_t x[32] = {0}, pc = org;
    uint64_t ninstr = 0;
    Cnt tot, mark0;
    int exit_code = 0;
    bool done = false;
    uint32_t us_hi_latch = 0;
    uint64_t frames_waited = 0;
    uint64_t misal = 0;                      // misaligned accesses (the trap of kg_trap.c on the board)
    std::map<uint32_t, uint64_t> misal_pc;   // by the pc of the access (the top ones printed at the end)
    const double MISAL_CYCLES = 250;         // its cost: 64 register saves / loads + decode + byte accesses
    double spi_cyc = 0;                      // SPI: the cycles the CPU waited for a byte (polling the busy bit)
    double spi_done = 0; uint64_t spi_lost = 0;                     // when the byte in flight is done (now_cycles): work meanwhile is free
    uint32_t spi_rd = 0xff, spi_cs = 15, spi_div = 2;
    double wstall = 0;                       // write FIFO: stall cycles; done times of the stores in it (a ring)
    std::vector<double> wq(wfifo ? wfifo : 1, 0.0); uint32_t wq_head = 0; double wq_last = 0;
    auto busy = [&]() -> double {
        return base * (double)ninstr + line_sr * (double)(tot.im[0] + tot.dm[0]) + line_sd * (double)(tot.im[1] + tot.dm[1])
             + stc * (double)((wfifo ? 0 : tot.st[0]) + tot.st[1]) + wstall + spi_cyc + MISAL_CYCLES * (double)misal;
    };
    auto now_cycles = [&]() -> double { return busy() + tot.idle; };
    // the voice engine: its sample clocks up to now; the time its interrupt rises
    if (wav_path) dx7e_wav(wav_path);
    const double sper = mhz * 1e6 / 48000.0;
    uint64_t eng_n = 0;
    auto eng_sync = [&]() { const double t = now_cycles(); while ((double)eng_n * sper <= t) { dx7e_strobe(); eng_n++; } };
    auto eng_irq_at = [&]() -> double {   // cycles
        const uint32_t k = dx7e_to_irq();
        if (k == ~0u) return 1e300;
        if (k == 0) return 0;
        return (double)(eng_n + k - 1) * sper;
    };
    // the CSRs (VexRiscv: mstatus, mie, mtvec, mscratch, mepc, mcause, mtval, mip; 0xBC0 the external mask)
    uint32_t mstatus = 0, mie = 0, mtvec = 0, mscratch = 0, mepc = 0, mcause = 0, mtval = 0, xmask = 0;
    int irq_chk = 0; uint64_t n_irq = 0;
    // frame statistics (per mark window): frames, busy sum / max, frames over 1/60 s
    double fr_last = 0, fr_sum = 0, fr_max = 0; uint64_t fr_n = 0, fr_over = 0;
    uint32_t late0 = 0;   // the engine's late samples at the last mark
    auto bad = [&](const char *what, uint32_t a) {
        fprintf(stderr, "%s %08x at pc %08x ra %08x after %llu\n", what, a, pc, x[1], (unsigned long long)ninstr);
        exit(3);
    };
    auto vmem_dump = [&]() { FILE *q = fopen(vmem_path, "wb"); if (q) { fwrite(sdram.data(), 1, SDRAM_SIZE, q); fclose(q); } };
    auto print_mark = [&](uint32_t id) {
        if (vmem_path && (long)id == vmem_mark) vmem_dump();
        Cnt d; double b = busy();
        d.instr = ninstr - mark0.instr;
        for (int r = 0; r < 2; r++) { d.im[r] = tot.im[r] - mark0.im[r]; d.dm[r] = tot.dm[r] - mark0.dm[r]; d.st[r] = tot.st[r] - mark0.st[r]; }
        d.vreg = tot.vreg - mark0.vreg;
        double db = b - mark0.busy, di = tot.idle - mark0.idle, ms = (db + di) / (mhz * 1000.0);
        printf("MARK %u: %.1f ms  busy %.1f%%  instr %.2fM  frames %llu busy avg %.2f ms max %.2f ms over16.7 %llu  "
               "im %llu/%llu dm %llu/%llu st %llu/%llu vreg %llu late %u\n",
               id, ms, ms > 0 ? 100.0 * db / (db + di) : 0, d.instr / 1e6, (unsigned long long)fr_n,
               fr_n ? fr_sum / fr_n / (mhz * 1000.0) : 0, fr_max / (mhz * 1000.0), (unsigned long long)fr_over,
               (unsigned long long)d.im[0], (unsigned long long)d.im[1], (unsigned long long)d.dm[0], (unsigned long long)d.dm[1],
               (unsigned long long)d.st[0], (unsigned long long)d.st[1], (unsigned long long)d.vreg,
               dx7e_read(DX7E_LATE_OFS) - late0);
        late0 = dx7e_read(DX7E_LATE_OFS);
        fflush(stdout);
        mark0 = tot; mark0.instr = ninstr; mark0.busy = b;
        fr_sum = fr_max = 0; fr_n = fr_over = 0;
    };
    auto ld = [&](uint32_t a, int sz) -> uint32_t {
        if (a & (sz - 1)) { misal++; misal_pc[pc]++; }   // VexRiscv traps: kg_trap.c emulates it (MISAL_CYCLES each)
        if (a & 0x80000000u) {
            if (a - 0x80001000u < DX7E_WIN) { eng_sync(); return dx7e_read(a - 0x80001000u); }
            switch (a & 0xfff) {
            case 0x0c: return (uint32_t)(uint64_t)busy();
            case 0x40: { uint64_t us = (uint64_t)(now_cycles() / mhz); us_hi_latch = (uint32_t)(us >> 32); return (uint32_t)us; }
            case 0x44: return us_hi_latch;
            case 0x14: case 0x38: return 0xffffffffu;   // UART_IN, MIDI_IN: none
            case 0x2c: return (uint32_t)frames_waited;
            case 0x60: { double t = now_cycles(); if (t < spi_done) spi_cyc += spi_done - t; return spi_rd; }
            case 0x64: return spi_cs;
            case 0x68: return spi_div;
            }
            return 0;
        }
        uint8_t *p = host(a, reg);
        if (!p) bad("load from", a);
        p = page(a, reg, p);
        if (dc.miss(a)) tot.dm[reg]++;
        uint32_t v = 0;
        memcpy(&v, p, sz);
        return v;
    };
    auto st = [&](uint32_t a, uint32_t v, int sz) {
        if (a & (sz - 1)) { misal++; misal_pc[pc]++; }
        if (a & 0x80000000u) {
            if (a - 0x80001000u < DX7E_WIN) {
                tot.vreg++;
                eng_sync();
                if (vtrace) { uint32_t w[3] = { (uint32_t)eng_n, a - 0x80001000u, v }; fwrite(w, 4, 3, vtrace); }
                dx7e_write(a - 0x80001000u, v);
                irq_chk = 0;
                return;
            }
            uint32_t o = a & 0xfff;
            if (o >= 0x400 && o < 0x800) { pal[(o - 0x400) >> 2] = v & 0xffffff; return; }
            if (o == 0x00) putchar((char)v);
            else if (o == 0x04) print_mark(v);
            else if (o == 0x08) { exit_code = (int)v; done = true; }
            else if (o == 0x48) {   // sleep; the engine's interrupt ends it early
                eng_sync();
                const double t = now_cycles(), w = eng_irq_at() - t;
                tot.idle += std::max(0.0, std::min((double)v * mhz, w));
                irq_chk = 0;
            }
            else if (o == 0x60) {
                // spi_master ignores a write while busy: the firmware must poll first (counted, the byte lost)
                if (now_cycles() < spi_done) spi_lost++;
                else { spi_rd = sd.xfer((uint8_t)v); spi_done = now_cycles() + 16.0 * (spi_div + 1) + 2; }
            }
            else if (o == 0x64) { spi_cs = v & 15; sd.select(!(spi_cs & 1)); }
            else if (o == 0x68) spi_div = v & 0xffff;
            else if (o == 0x30) { pg_w = v >> 31; pg_thr = v & 0x3ffffcu; }
            else if (o == 0x34) { pg_v = v >> 31; pg_row = v & 0x1ff; }
            else if (o == 0x50) {
                // idle to the next end of a picture (the board: FRAME_WAIT is acked there), or to the engine's interrupt
                eng_sync();
                const double per = mhz * 16800.0, t = now_cycles(), fe = (double)((uint64_t)(t / per) + 1) * per;
                const double wi = eng_irq_at();
                if (wi < fe) tot.idle += std::max(0.0, wi - t);
                else {
                    double b = busy(), fb_ = b - fr_last; fr_last = b;
                    fr_n++; fr_sum += fb_; if (fb_ > fr_max) fr_max = fb_; if (fb_ > mhz * 1e6 / 60.0) fr_over++;
                    tot.idle += fe - t;
                    frames_waited++;
                }
                irq_chk = 0;
            }
            else if (o == 0x4c) {
                char name[64]; int k = 0;
                for (; k < 63; k++) { uint8_t *q = host(v + k, reg); if (!q || !*q) break; name[k] = (char)*q; }
                name[k] = 0;
                std::string p = std::string(shotdir) + "/" + name + ".ppm";
                FILE *pp = fopen(p.c_str(), "wb");
                if (pp) {
                    fprintf(pp, "P6\n632 400\n255\n");
                    for (int i = 0; i < 632 * 400; i++) { uint32_t c; uint32_t fa = fb + i * 4; uint8_t *q = host(fa, reg); if (pg_v && i / 632 >= (int)pg_row) q = &sram2[fa]; memcpy(&c, q, 4); c = pal[c >> 24]; fputc((c >> 16) & 255, pp); fputc((c >> 8) & 255, pp); fputc(c & 255, pp); }
                    fclose(pp);
                    printf("shot %s\n", p.c_str());
                }
            }
            return;
        }
        uint8_t *p = host(a, reg);
        if (!p) bad("store to", a);
        p = page(a, reg, p);
        tot.st[reg]++;
        if (wfifo && reg == 0) {
            double t = busy() + tot.idle;
            double oldest = wq[wq_head];          // the entry this store reuses: it must have drained
            if (oldest > t) { wstall += oldest - t; t = oldest; }
            double done_at = (wq_last > t ? wq_last : t) + wdrain;
            wq[wq_head] = done_at; wq_last = done_at; wq_head = (wq_head + 1) % wfifo;
        }
        memcpy(p, &v, sz);
    };

    while (!done && ninstr < max_instr) {
        if (--irq_chk < 0) {   // the engine: its clock, its interrupt (checked every 64 instructions and after a change)
            irq_chk = 64;
            eng_sync();
            if ((mstatus & 8) && (mie & 0x800) && (xmask & 1) && dx7e_irq()) {
                mepc = pc; mcause = 0x8000000bu; mtval = 0;
                mstatus = (mstatus & ~0x88u) | ((mstatus & 8) << 4) | 0x1800u;   // MPIE = MIE, MIE = 0, MPP = M
                pc = mtvec & ~3u; n_irq++;
            }
        }
        if (prof && (ninstr & 255) == 0) fprintf(prof, "%x %x\n", pc, x[1]);
        uint8_t *ip = host(pc, reg);
        if (!ip) bad("fetch from", pc);
        if (ic.miss(pc)) tot.im[reg]++;
        uint32_t in; memcpy(&in, ip, 4);
        uint32_t op = in & 0x7f, rd = (in >> 7) & 31, f3 = (in >> 12) & 7, rs1 = (in >> 15) & 31, rs2 = (in >> 20) & 31, f7 = in >> 25;
        int32_t immi = (int32_t)in >> 20;
        int32_t imms = ((int32_t)in >> 25 << 5) | ((in >> 7) & 31);
        int32_t immb = (((int32_t)in >> 31) << 12) | (((in >> 7) & 1) << 11) | (((in >> 25) & 63) << 5) | (((in >> 8) & 15) << 1);
        int32_t immj = (((int32_t)in >> 31) << 20) | (in & 0xff000) | (((in >> 20) & 1) << 11) | (((in >> 21) & 1023) << 1);
        uint32_t a = x[rs1], b = x[rs2], r = 0, npc = pc + 4;
        bool wr = true;
        switch (op) {
        case 0x37: r = in & 0xfffff000u; break;
        case 0x17: r = pc + (in & 0xfffff000u); break;
        case 0x6f: r = pc + 4; npc = pc + immj; break;
        case 0x67: r = pc + 4; npc = (a + immi) & ~1u; break;
        case 0x63: {
            bool t = false;
            switch (f3) {
            case 0: t = a == b; break; case 1: t = a != b; break;
            case 4: t = (int32_t)a < (int32_t)b; break; case 5: t = (int32_t)a >= (int32_t)b; break;
            case 6: t = a < b; break; case 7: t = a >= b; break;
            default: fprintf(stderr, "bad branch at %08x\n", pc); return 3;
            }
            if (t) npc = pc + immb;
            wr = false; break;
        }
        case 0x03: {
            uint32_t ea = a + immi;
            switch (f3) {
            case 0: r = (uint32_t)(int32_t)(int8_t)ld(ea, 1); break;
            case 1: r = (uint32_t)(int32_t)(int16_t)ld(ea, 2); break;
            case 2: r = ld(ea, 4); break;
            case 4: r = ld(ea, 1) & 0xff; break;
            case 5: r = ld(ea, 2) & 0xffff; break;
            default: fprintf(stderr, "bad load at %08x\n", pc); return 3;
            }
            break;
        }
        case 0x23: {
            uint32_t ea = a + imms;
            st(ea, b, f3 == 0 ? 1 : f3 == 1 ? 2 : 4);
            wr = false; break;
        }
        case 0x13: {
            uint32_t sh = immi & 31;
            switch (f3) {
            case 0: r = a + immi; break;
            case 2: r = (int32_t)a < immi; break;
            case 3: r = a < (uint32_t)immi; break;
            case 4: r = a ^ immi; break;
            case 6: r = a | immi; break;
            case 7: r = a & immi; break;
            case 1: r = a << sh; break;
            case 5: r = (in >> 30 & 1) ? (uint32_t)((int32_t)a >> sh) : a >> sh; break;
            }
            break;
        }
        case 0x33:
            if (f7 == 1) {
                int64_t sa = (int32_t)a, sb = (int32_t)b;
                switch (f3) {
                case 0: r = a * b; break;
                case 1: r = (uint32_t)((sa * sb) >> 32); break;
                case 2: r = (uint32_t)((sa * (int64_t)(uint64_t)b) >> 32); break;
                case 3: r = (uint32_t)(((uint64_t)a * b) >> 32); break;
                case 4: r = b == 0 ? 0xffffffffu : (a == 0x80000000u && b == 0xffffffffu) ? a : (uint32_t)((int32_t)a / (int32_t)b); break;
                case 5: r = b == 0 ? 0xffffffffu : a / b; break;
                case 6: r = b == 0 ? a : (a == 0x80000000u && b == 0xffffffffu) ? 0 : (uint32_t)((int32_t)a % (int32_t)b); break;
                case 7: r = b == 0 ? a : a % b; break;
                }
            } else {
                switch (f3) {
                case 0: r = (f7 & 0x20) ? a - b : a + b; break;
                case 1: r = a << (b & 31); break;
                case 2: r = (int32_t)a < (int32_t)b; break;
                case 3: r = a < b; break;
                case 4: r = a ^ b; break;
                case 5: r = (f7 & 0x20) ? (uint32_t)((int32_t)a >> (b & 31)) : a >> (b & 31); break;
                case 6: r = a | b; break;
                case 7: r = a & b; break;
                }
            }
            break;
        case 0x0f: wr = false; break; // fence
        case 0x73: {
            if (f3 == 0) {
                wr = false;
                if (in == 0x30200073u) {   // mret
                    npc = mepc;
                    mstatus = (mstatus & ~0x88u) | ((mstatus >> 4) & 8) | 0x80u;   // MIE = MPIE, MPIE = 1
                    irq_chk = 0;
                } // wfi, fence.i (0x100f): nothing
                break;
            }
            const uint32_t csr = in >> 20, src = (f3 & 4) ? rs1 : a;
            uint32_t *p = nullptr, mip = dx7e_irq() && (xmask & 1) ? 0x800u : 0;
            switch (csr) {
            case 0x300: p = &mstatus; break; case 0x304: p = &mie; break; case 0x305: p = &mtvec; break;
            case 0x340: p = &mscratch; break; case 0x341: p = &mepc; break; case 0x342: p = &mcause; break;
            case 0x343: p = &mtval; break; case 0xbc0: p = &xmask; break;
            }
            r = p ? *p : csr == 0x344 ? mip : 0;
            if (p) {
                const bool w = (f3 & 3) == 1 || rs1 != 0;   // csrrs / csrrc with x0 (or 0): a read only
                if (w) *p = (f3 & 3) == 1 ? src : (f3 & 3) == 2 ? (*p | src) : (*p & ~src);
            }
            irq_chk = 0;
            wr = (rd != 0);
            break;
        }
        default:
            fprintf(stderr, "illegal %08x at %08x after %llu\n", in, pc, (unsigned long long)ninstr);
            return 3;
        }
        if (wr && rd) x[rd] = r;
        pc = npc;
        ninstr++;
    }
    fflush(stdout);
    if (prof) fclose(prof);
    dx7e_report();
    fprintf(stderr, "ENGINE interrupts %llu, sample clocks %llu, late ticks %u\n", (unsigned long long)n_irq,
            (unsigned long long)eng_n, dx7e_read(DX7E_LATE_OFS));
    if (vtrace) { uint32_t w[3] = { (uint32_t)eng_n, 0xffffffffu, 0 }; fwrite(w, 4, 3, vtrace); fclose(vtrace); }
    if (vmem_path && vmem_mark < 0) vmem_dump();
    if (sd.present) { sd.report(stderr); fprintf(stderr, "SD spi wait %.1f ms, bytes lost (written while busy) %llu\n", spi_cyc / (mhz * 1000.0), (unsigned long long)spi_lost); }
    if (sd.present && sd_out && !sd.save(sd_out)) return 2;
    if (misal) {   // where (addr2line -e ft2.elf)
        std::vector<std::pair<uint64_t, uint32_t>> v;
        for (auto &e : misal_pc) v.push_back({e.second, e.first});
        std::sort(v.rbegin(), v.rend());
        for (size_t k = 0; k < v.size() && k < 6; k++)
            fprintf(stderr, "MISALIGNED pc %08x %llu\n", v[k].second, (unsigned long long)v[k].first);
    }
    fprintf(stderr, "END misaligned %llu instr %llu busy %.0f idle %.0f ms %.3f exit %d%s im %llu/%llu dm %llu/%llu st %llu/%llu (sram/sdram) I$ %u D$ %u ways %u\n",
           (unsigned long long)misal, (unsigned long long)ninstr, busy(), tot.idle, now_cycles() / (mhz * 1000.0), exit_code, done ? "" : " (max)",
           (unsigned long long)tot.im[0], (unsigned long long)tot.im[1], (unsigned long long)tot.dm[0], (unsigned long long)tot.dm[1],
           (unsigned long long)tot.st[0], (unsigned long long)tot.st[1], icb, dcb, ways);
    return done ? exit_code : 1;
}
