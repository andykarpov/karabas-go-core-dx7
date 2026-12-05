// Ф1 Verilator testbench of the SoC RTL (dx7_tb.v = src/rtl/dx7_soc.v + dx7_video.v; after tb_rtl.cpp of
// core-maximite / core-doom): dx7.bin preloaded into the SDRAM model at 0 (the loader of the .kg is not run), the
// files of --file into the SDRAM file table as the ISS puts them (0x11800000, table at 0x11f00000), console output
// printed. C++ models of the board memories at the pins:
//   SDRAM: commands at the rising edge (ACTIVE / READ / WRITE / PRECHARGE / REFRESH / MODE, A10 auto
//     precharge), CAS latency 2, DQM on writes; checks: a READ / WRITE to a bank without its row open,
//     tRCD < 2, tRP < 2, refresh interval > 7.8 us.
//   SRAM: asynchronous: MD_I after edge k = the halfword at the MA of edge k-1, a write while /WE is low.
// Video: clk_pix = clk_sys / 3 (25 / 75 MHz); the 640 x 480 picture (the whole de window) of
// the last whole frame -> --shot (PPM); the syncs are checked (800 x 525 per frame). --sram f: the frame window
// bytes (640 x 480 from --fb, default pixel 0x4000) at the end, as indices.
// Input: --mouse "dx,dy,b@frame ..." mouse reports at the given frames; --key "code@frame ..." a key pressed
// at the frame (the report with it, released 3 frames later). --board: no bench mark "KGFT" after the file
// table: the firmware takes the input of the board (kg_board.c), not a scenario.
//
// usage: tb_rtl dx7.bin [--file name=path ...] [--max Mcycles] [--frames N] [--shot f.ppm] [--sram f.bin]
//        [--mouse ...] [--key ...] [--board] [--sd img] [--sd-out img] [--sd-err N] [--sd-werr N] [--sd-die N] [--sd-nocrc]
// --sd img: the SD2 card (sdcard.h, the same model as the ISS) at the SPI pins of the SoC.
// --sw hex: the OSD switches (byte n = item n: 100 = MIDI thru on).
// --midi "90,3c,64@frame ...": MIDI bytes (hex) from the frame on, as kg_mcu2 PORT 2 gives them (a byte per 64
// clocks while midi_in_ready).
// --wav f: the samples of the engine (pcm_l / pcm_r at each toggle of pcm_t), 16-bit stereo 48 kHz.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <string>
#include <vector>
#include <algorithm>
#include "Vdx7_tb.h"
#include "engine/dx7_reverb.h"
#include "verilated.h"
#include "sdcard.h"

static const uint32_t SRAM_SIZE = 4u << 20, SDRAM_SIZE = 32u << 20;
static const uint32_t FILES_OFS = 0x01800000u, FTAB_OFS = 0x01f00000u;   // in the SDRAM (CPU 0x11800000 / 0x11f00000)
static std::vector<uint8_t> sram(SRAM_SIZE), sdram(SDRAM_SIZE);

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s dx7.bin [--file name=path] [--max Mcycles] [--frames N] [--shot f.ppm] [--sram f]\n", argv[0]); return 2; }
    int stop_frames = 1000000;
    uint64_t max_cycles = 100ull * 1000 * 1000;
    const char *shot = 0, *sram_path = 0;
    FILE *wav = 0; uint32_t wav_n = 0; int pcm_tp = 0;
    int16_t rv_exp[8][2]; uint32_t rv_w = 0, rv_r_ = 0, rv_bad = 0, rv_nz = 0;
    uint32_t fb_pix = 0x4000, sw = 0;   // --sw hex: the OSD switches (byte n = item n)
    int io_log = 0;
    FILE *prof = 0;                       // --prof f: the last instruction fetch address every 256 clocks (prof.py)                       // --io N: print the first N MMIO accesses (not the console bytes)
    uint32_t last_iadr[16] = { 0 }; int li = 0;
    struct Ms { int dx, dy, b, at; }; std::vector<Ms> mouse;
    struct Key { int code, at; }; std::vector<Key> keys;
    struct Midi { std::vector<uint8_t> b; int at; }; std::vector<Midi> midis; std::vector<uint8_t> midi_q; size_t midi_n = 0;
    std::vector<std::pair<std::string, std::string>> files;
    bool board = false;
    SdCard sdc; SdPins sdp; sdp.sd = &sdc;
    const char *sd_out = nullptr;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--board")) board = true;
        else if (!strcmp(argv[i], "--sd")) { if (!sdc.load(argv[++i])) return 2; }
        else if (!strcmp(argv[i], "--sd-out")) sd_out = argv[++i];
        else if (!strcmp(argv[i], "--sd-err")) sdc.err_every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--sd-werr")) sdc.werr_every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--sd-die")) sdc.die_after = atoll(argv[++i]);
        else if (!strcmp(argv[i], "--sd-nocrc")) sdc.no_crc = true;
        else if (!strcmp(argv[i], "--frames")) stop_frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--max")) max_cycles = strtoull(argv[++i], 0, 10) * 1000000ull;
        else if (!strcmp(argv[i], "--shot")) shot = argv[++i];
        else if (!strcmp(argv[i], "--sw")) sw = strtoul(argv[++i], 0, 16);
        else if (!strcmp(argv[i], "--midi")) {
            char *e = argv[++i];
            while (*e) {
                Midi m; unsigned v; int n;
                while (sscanf(e, "%x%n", &v, &n) == 1) { m.b.push_back((uint8_t)v); e += n; if (*e == ',') e++; else break; }
                if (*e != '@' || sscanf(e + 1, "%d%n", &m.at, &n) != 1) { fprintf(stderr, "--midi: bytes@frame\n"); return 2; }
                e += 1 + n; while (*e == ' ') e++;
                midis.push_back(m);
            }
        }
        else if (!strcmp(argv[i], "--wav")) { wav = fopen(argv[++i], "wb"); if (wav) { uint8_t z[44] = { 0 }; fwrite(z, 1, 44, wav); } }
        else if (!strcmp(argv[i], "--sram")) sram_path = argv[++i];
        else if (!strcmp(argv[i], "--fb")) fb_pix = strtoul(argv[++i], 0, 0);
        else if (!strcmp(argv[i], "--io")) io_log = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--prof")) prof = fopen(argv[++i], "w");
        else if (!strcmp(argv[i], "--file")) { std::string a = argv[++i]; size_t e = a.find('='); files.push_back({a.substr(0, e), a.substr(e + 1)}); }
        else if (!strcmp(argv[i], "--mouse")) { char *e = argv[++i]; Ms m; int n; while (sscanf(e, "%d,%d,%d@%d%n", &m.dx, &m.dy, &m.b, &m.at, &n) == 4) { mouse.push_back(m); e += n; while (*e == ' ') e++; } }
        else if (!strcmp(argv[i], "--key")) { char *e = argv[++i]; Key k; int n; while (sscanf(e, "%x@%d%n", &k.code, &k.at, &n) == 2) { keys.push_back(k); e += n; while (*e == ' ') e++; } }
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    size_t n = fread(sdram.data(), 1, FILES_OFS, f);
    fclose(f);
    {   // the file table as the ISS makes it
        uint32_t at = FILES_OFS; int e = 0;
        for (auto &fl : files) {
            FILE *q = fopen(fl.second.c_str(), "rb");
            if (!q) { perror(fl.second.c_str()); return 2; }
            size_t sz = fread(&sdram[at], 1, FTAB_OFS - at, q); fclose(q);
            uint8_t *t = &sdram[FTAB_OFS + e * 64];
            memset(t, 0, 64); memcpy(t, fl.first.c_str(), std::min<size_t>(55, fl.first.size()));
            uint32_t a = 0x10000000u + at, s = (uint32_t)sz; memcpy(t + 56, &a, 4); memcpy(t + 60, &s, 4);
            at = (at + (uint32_t)sz + 31) & ~31u; e++;
        }
        memset(&sdram[FTAB_OFS + e * 64], 0, 64);
        if (!board) memcpy(&sdram[FTAB_OFS + 64 * 64], "KGFT", 4);   // the bench mark (syscalls.c kg_bench)
    }
    fprintf(stderr, "loaded %zu bytes, %zu files\n", n, files.size());

    Verilated::commandArgs(argc, argv);
    Vdx7_tb *t = new Vdx7_tb;
    t->reset = 1;
    t->kbd = 0; t->kbd_wr = 0; t->ms_x = t->ms_y = t->ms_z = t->ms_b = 0; t->ms_wr = 0;
    t->sdr_dq_i = 0; t->MD_I = 0; t->spi_miso = 1;

    // SDRAM model state
    bool open[4] = {false, false, false, false};
    uint32_t row[4] = {0, 0, 0, 0};
    int64_t act_at[4] = {-100, -100, -100, -100}, pre_at[4] = {-100, -100, -100, -100};
    struct Rd { int64_t at; uint32_t addr; };
    std::vector<Rd> rd;
    int64_t last_ref = 0;
    int errors = 0, sync_err = 0;
    uint32_t prev_ma = 0;
    uint64_t cyc = 0;
    // video capture (clk_pix)
    std::vector<uint8_t> pic(640 * 480 * 3), last_pic;
    int px = 0, py = 0, hcnt = 0, vlines = 0, frames = 0;
    bool frame_new = false;
    bool prev_hs = false, prev_vs = false, prev_de = false;
    auto err = [&](const char *m, int b) {
        if (errors++ < 20) fprintf(stderr, "SDRAM %s bank %d at cycle %llu\n", m, b, (unsigned long long)cyc);
    };

    for (int i = 0; i < 16; i++) { t->clk_sys = 0; t->clk_pix = 0; t->eval(); t->clk_sys = 1; t->eval(); }
    t->reset = 0;
    bool done = false;
    while (!done && cyc < max_cycles) {
        t->sdr_dq_i = 0xdead;
        for (auto &r : rd) if (cyc == (uint64_t)r.at + 2) { uint16_t v; memcpy(&v, &sdram[r.addr * 2], 2); t->sdr_dq_i = v; }
        // input at the start of a frame (once each)
        t->kbd_wr = 0; t->ms_wr = 0; t->midi_in_wr = 0; t->sw = sw;
        if (midi_n < midi_q.size() && (cyc & 63) == 0 && t->midi_in_ready) { t->midi_in_data = midi_q[midi_n++]; t->midi_in_wr = 1; }
        if (frame_new) {
            frame_new = false;
            for (auto &m : midis) if (m.at == frames) midi_q.insert(midi_q.end(), m.b.begin(), m.b.end());
            for (auto &m : mouse) if (m.at == frames) { t->ms_x = (uint8_t)m.dx; t->ms_y = (uint8_t)m.dy; t->ms_z = 0; t->ms_b = (uint8_t)m.b; t->ms_wr = 1; }
            for (auto &k : keys) {
                if (k.at == frames) { t->kbd = (uint64_t)k.code << 16; t->kbd_wr = 1; }
                if (k.at + 3 == frames) { t->kbd = 0; t->kbd_wr = 1; }
            }
        }
        bool pix_edge = (cyc % 3) == 0;
        t->clk_sys = 0; if (pix_edge) t->clk_pix = 0; t->eval();
        t->clk_sys = 1; if (pix_edge) t->clk_pix = 1; t->eval();
        cyc++;
        sdp.step(t->spi_cs_n, t->spi_sck, t->spi_mosi);
        t->spi_miso = sdp.miso;
        if (t->con_out_wr) { putchar(t->con_out_data); fflush(stdout); }
        if (t->midi_usb_wr) printf("MIDI USB %02x\n", t->midi_usb_data);
        // the DIN MIDI out: 8N1 at 31250 baud = 2400 clocks a bit, sampled in the middle of each bit
        {
            static int st = -1; static uint64_t at; static unsigned v;
            if (st < 0) { if (!t->midi_tx) { st = 0; at = cyc + 1200; v = 0; } }
            else if (cyc == at) {
                if (st == 0) { if (t->midi_tx) st = -1; else { st = 1; at += 2400; } }
                else if (st <= 8) { v |= (unsigned)t->midi_tx << (st - 1); st++; at += 2400; }
                else { printf(t->midi_tx ? "MIDI DIN %02x\n" : "MIDI DIN %02x framing error\n", v); st = -1; }
            }
        }
        if (t->dbg_io && t->dbg_we && (t->dbg_adr & 0xfff) == 4)
            fprintf(stderr, "MARK %u: %.3f ms (cycle %llu)\n", t->dbg_dat, cyc / 75000.0, (unsigned long long)cyc);
        if (t->dbg_io && io_log > 0 && !(t->dbg_we && (t->dbg_adr & 0xfff) == 0)) {
            io_log--;
            fprintf(stderr, "io %s %08x %08x at %.3f ms\n", t->dbg_we ? "W" : "R", t->dbg_adr, t->dbg_dat, cyc / 75000.0);
        }
        if (t->dbg_ireq && t->dbg_iadr != last_iadr[(li + 15) & 15]) { last_iadr[li] = t->dbg_iadr; li = (li + 1) & 15; }
        {   // the first fetch outside the program: print it with the fetches before
            static bool wild = false;
            if (!wild && t->dbg_ireq && cyc > 1000 && (t->dbg_iadr < 0x10000000u || t->dbg_iadr >= 0x10200000u)) {
                wild = true;
                fprintf(stderr, "WILD fetch %08x at %.3f ms, before:", t->dbg_iadr, cyc / 75000.0);
                for (int i = 0; i < 16; i++) fprintf(stderr, " %08x", last_iadr[(li + i) & 15]);
                fprintf(stderr, "\n");
            }
        }
        if (prof && (cyc & 255) == 0) fprintf(prof, "%08x 0\n", last_iadr[(li + 15) & 15]);
        // outputs after edge cyc (registered): the command the SDRAM takes at this edge
        uint8_t c = (t->sdr_ras_n << 2) | (t->sdr_cas_n << 1) | t->sdr_we_n;
        int b = t->sdr_ba;
        uint32_t a = t->sdr_a;
        int64_t k = (int64_t)cyc;
        switch (c) {
        case 3: // ACTIVE
            if (open[b]) err("ACTIVE to an open bank", b);
            if (k - pre_at[b] < 2) err("tRP", b);
            open[b] = true; row[b] = a; act_at[b] = k; break;
        case 5: case 4: { // READ / WRITE
            if (!open[b]) { err("READ/WRITE to a closed bank", b); break; }
            if (k - act_at[b] < 2) err("tRCD", b);
            uint32_t addr = ((uint32_t)b << 22) | (row[b] << 9) | (a & 0x1ff);   // halfword
            if (c == 5) rd.push_back({k, addr});
            else {
                uint16_t v = t->sdr_dq_o;
                if (t->sdr_dq_oe_n != 0) err("WRITE without DQ driven", b);
                if (!(t->sdr_dqm & 1)) sdram[addr * 2] = v & 0xff;
                if (!(t->sdr_dqm & 2)) sdram[addr * 2 + 1] = v >> 8;
            }
            if (a & 0x400) { open[b] = false; pre_at[b] = k + 1; }
            break;
        }
        case 2: // PRECHARGE
            if (a & 0x400) { for (int i = 0; i < 4; i++) { open[i] = false; pre_at[i] = k; } }
            else { open[b] = false; pre_at[b] = k; }
            break;
        case 1: // REFRESH
            for (int i = 0; i < 4; i++) if (open[i]) err("REFRESH with a bank open", i);
            if (last_ref && k - last_ref > 585 + 600) err("refresh interval", 0);
            last_ref = k; break;
        default: break;
        }
        rd.erase(std::remove_if(rd.begin(), rd.end(), [&](const Rd &r) { return k > r.at + 3; }), rd.end());

        // SRAM: a write lane while /WE is low; MD_I = the halfword at the MA of the previous edge
        uint32_t ma = t->MA & 0x1fffff;
        if (!(t->MWR_N & 1) && !(t->MD_OE_N & 0xff)) sram[ma * 2] = t->MD_O & 0xff;
        if (!(t->MWR_N & 2) && !(t->MD_OE_N & 0xff00)) sram[ma * 2 + 1] = t->MD_O >> 8;
        { uint16_t v; memcpy(&v, &sram[prev_ma * 2], 2); t->MD_I = v; }
        prev_ma = ma;

        if (pix_edge) {
            // one pixel per clk_pix: de window -> the picture; frames counted at the rising edge of vs
            bool hs = t->hs, vs = t->vs, de = t->de;
            if (de) {
                if (!prev_de) px = 0;
                if (px < 640 && py < 480) { uint32_t c = t->rgb; uint8_t *p = &pic[(py * 640 + px) * 3]; p[0] = c >> 16; p[1] = c >> 8; p[2] = c; }
                px++;
            } else if (prev_de) py++;
            hcnt++;
            if (hs && !prev_hs) {
                if (vlines > 0 && hcnt != 800 && sync_err++ < 5) fprintf(stderr, "line of %d clocks\n", hcnt);
                hcnt = 0; vlines++;
            }
            if (vs && !prev_vs) {
                if (frames > 0 && vlines != 525 && sync_err++ < 5) fprintf(stderr, "frame of %d lines\n", vlines);
                if (frames > 0 && py == 480) last_pic = pic;
                frames++; vlines = 0; py = 0; frame_new = true;
                fprintf(stderr, "frame %d at %.1f ms\n", frames, cyc / 75000.0);
                if (frames >= stop_frames) done = true;
            }
            prev_hs = hs; prev_vs = vs; prev_de = de;
        }
        // the reverb against its C model: the send at the engine's sample, the wet 3 clocks after
        {
            if (t->rv_smp) {
                dx7_reverb_set(t->rv_en, t->rv_fb, t->rv_damp1, t->rv_wet);
                int16_t o[2];
                dx7_reverb_sample((int16_t)t->rv_send, o);
                rv_exp[rv_w & 7][0] = o[0]; rv_exp[rv_w & 7][1] = o[1]; rv_w++;
            }
            if (t->rv_stb) {
                const int16_t l = (int16_t)t->rv_l, rr = (int16_t)t->rv_r;
                if (rv_r_ < rv_w && (l != rv_exp[rv_r_ & 7][0] || rr != rv_exp[rv_r_ & 7][1]) && rv_bad++ < 5)
                    fprintf(stderr, "reverb sample %u: rtl %d %d, model %d %d\n", rv_r_, l, rr, rv_exp[rv_r_ & 7][0], rv_exp[rv_r_ & 7][1]);
                if (l || rr) rv_nz++;
                rv_r_++;
            }
        }
        if (wav && t->pcm_t != pcm_tp) { int16_t p[2] = { (int16_t)t->pcm_l, (int16_t)t->pcm_r }; fwrite(p, 2, 2, wav); wav_n++; }
        pcm_tp = t->pcm_t;
        if (t->dbg_exit & 0x100) { printf("EXIT %d\n", t->dbg_exit & 0xff); done = true; }
    }
    fprintf(stderr, "reverb: %u samples (%u not 0), %u mismatches with the C model, %u blocks late\n", rv_r_, rv_nz, rv_bad,
            (unsigned)t->rv_over);
    if (wav) {
        uint8_t h[44] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x02\0\x80\xbb\0\0\0\xee\x02\0\x04\0\x10\0data";
        uint32_t b = wav_n * 4, a = 36 + b; memcpy(&h[4], &a, 4); memcpy(&h[40], &b, 4);
        fseek(wav, 0, SEEK_SET); fwrite(h, 1, 44, wav); fclose(wav);
        fprintf(stderr, "wav: %u samples\n", wav_n);
    }
    fprintf(stderr, "last instruction fetches:");
    for (int i = 0; i < 16; i++) fprintf(stderr, " %08x", last_iadr[(li + i) & 15]);
    fprintf(stderr, "\n");
    if (shot && !last_pic.empty()) {
        FILE *pp = fopen(shot, "wb");
        fprintf(pp, "P6 640 480 255\n");
        fwrite(&last_pic[0], 1, 640 * 480 * 3, pp);
        fclose(pp);
    }
    if (sram_path) { FILE *q = fopen(sram_path, "wb"); fwrite(&sram[fb_pix], 1, 640 * 480, q); fclose(q); }
    if (sdc.present) { printf("\n"); fflush(stdout); sdc.report(stdout); if (sd_out) sdc.save(sd_out); }
    printf("\nEND cycles %llu (%.1f ms) frames %d sdram errors %d sync errors %d\n", (unsigned long long)cyc, cyc / 75000.0, frames, errors, sync_err);
    t->final();
    delete t;
    return (errors || sync_err) ? 1 : 0;
}
