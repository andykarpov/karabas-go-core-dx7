// Model of an SD card in SPI mode for the ISS (byte level) and tb_rtl (bit level at the pins): the SD2 slot of the
// core (src/rtl/spi_master.v, src/fw/kg_sd.c). An image file in memory (--sd img: a FAT / exFAT volume); the
// writes stay in memory, --sd-out f saves the image at the end (the input file is never changed). SDHC: block
// addresses, OCR CCS = 1.
// Commands: CMD0, CMD8, CMD59 (CRC on / off), CMD55 + ACMD41 (idle once, then ready), CMD58, CMD16, CMD17,
// CMD18 + CMD12 (a stuff byte of data, then R1, then a busy), CMD24 (a byte at least before the token; data
// response, a busy of a random length), CMD25 (token 0xFC a block, each answered and busy; 0xFD stop, a byte,
// a busy), CMD13 (R2).
// Strict: with CRC on, a command with a bad CRC7 gets R1 "CRC error" (bit 3), a block with a bad CRC16 the data
// response "CRC error" (not written); CMD0 / CMD8 are always checked. Protocol slips are counted in `errors`
// (a token right after R1, a command while busy, data or commands while not ready).
// --sd-err N: every N-th block read goes out with one byte damaged (its CRC16 of the good data), every N-th block
// written is refused as damaged on the wire: the host must read / write again. --sd-werr N: the writes only
// (1: the card takes no write: the save must fail with a message and leave the volume as it was).
// --sd-nocrc: a card that takes CMD59 and checks nothing (the driver must stay read only).
// --sd-die N: the first N blocks written are taken, then none (power cut / reset in the middle of a save).
// A response comes one byte after the command (NCR 1), a data token one byte after R1.
// Byte level: next_out() is the byte the card drives at the start of a byte, take(in) the byte the host sent.
#pragma once
#include <cstdint>
#include <cstdio>
#include <deque>
#include <vector>

struct SdCard {
    std::vector<uint8_t> img;
    bool present = false, cs = false;
    std::deque<uint8_t> out;
    uint8_t cmd[6]; int ncmd = 0;
    bool app = false, ready = false, crc_on = false;
    int acmd41 = 0;
    bool multi = false; uint32_t mlba = 0;
    int wstate = 0;                         // CMD24 / CMD25: 1 waiting for the token, 2 taking the data
    bool wmulti = false;                    // CMD25: 0xFC a block, 0xFD the stop token
    bool wabort = false;                    // CMD25 after a rejected block: only CMD12 may follow (spec 7.3.3.1)
    int wgap = 0;                           // bytes since R1 of CMD24 (NWR >= 1 after the R1 byte)
    uint32_t wlba = 0; int wn = 0; uint8_t wbuf[514];
    int busy = 0;                           // bytes of a write busy still to send
    uint64_t reads = 0, writes = 0, cmds = 0, errors = 0, crc_errs = 0, injected = 0;
    int err_every = 0, werr_every = 0; uint64_t rd_n = 0, wr_n = 0;
    bool no_crc = false;                     // --sd-nocrc: CMD59 answered, but no CRC checked (some cards)
    long long die_after = -1;                // --sd-die N: after N blocks written the card takes no more (a cut)
    uint32_t rnd = 12345;

    uint32_t rand32() { rnd = rnd * 1103515245u + 12345u; return rnd >> 8; }
    bool load(const char *path) {
        FILE *f = fopen(path, "rb");
        if (!f) { perror(path); return false; }
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        img.assign((size_t)n, 0);
        size_t got = fread(img.data(), 1, (size_t)n, f);
        fclose(f);
        if (got != (size_t)n) return false;
        present = true;
        return true;
    }
    bool save(const char *path) {
        FILE *f = fopen(path, "wb");
        if (!f) { perror(path); return false; }
        fwrite(img.data(), 1, img.size(), f);
        fclose(f);
        return true;
    }
    void report(FILE *o) const {
        fprintf(o, "SD cmds %llu reads %llu writes %llu crc-refused %llu injected %llu protocol-errors %llu\n",
                (unsigned long long)cmds, (unsigned long long)reads, (unsigned long long)writes,
                (unsigned long long)crc_errs, (unsigned long long)injected, (unsigned long long)errors);
    }
    uint32_t sectors() const { return (uint32_t)(img.size() / 512); }
    static uint8_t crc7(const uint8_t *d, int n) {        // x^7 + x^3 + 1, bit by bit (own code, not the host's)
        uint8_t c = 0;
        for (int i = 0; i < n; i++)
            for (int b = 7; b >= 0; b--) {
                int in = (d[i] >> b) & 1, top = (c >> 6) & 1;
                c = (uint8_t)((c << 1) & 0x7f);
                if (in ^ top) c ^= 0x09;
            }
        return (uint8_t)(c << 1 | 1);
    }
    static uint16_t crc16(const uint8_t *d, int n) {      // CCITT x^16 + x^12 + x^5 + 1, bit by bit
        uint16_t c = 0;
        for (int i = 0; i < n; i++) {
            c ^= (uint16_t)(d[i] << 8);
            for (int b = 0; b < 8; b++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
        }
        return c;
    }
    void block(uint32_t lba) {
        uint8_t b[512];
        for (int i = 0; i < 512; i++) b[i] = lba < sectors() ? img[(size_t)lba * 512 + i] : 0;
        uint16_t c = crc16(b, 512);
        rd_n++;
        if (err_every && rd_n % err_every == 0) { b[rand32() % 512] ^= 0x10; injected++; }
        out.push_back(0xFF); out.push_back(0xFE);
        for (int i = 0; i < 512; i++) out.push_back(b[i]);
        out.push_back((uint8_t)(c >> 8)); out.push_back((uint8_t)c);
        reads++;
    }
    void r1(uint8_t v) { out.push_back(0xFF); out.push_back(v); }
    void select(bool on) {
        if (on == cs) return;
        cs = on;
        if (!on) { out.clear(); ncmd = 0; multi = false; if (wstate) errors++; wstate = 0; }
        // a write busy goes on without CS (the card finishes the block); the model ends it at once
        busy = 0;
    }
    void command() {
        uint8_t c = cmd[0] & 0x3f;
        uint32_t arg = (uint32_t)cmd[1] << 24 | cmd[2] << 16 | cmd[3] << 8 | cmd[4];
        bool a = app; app = false;
        cmds++;
        out.clear();
        if ((crc_on || c == 0 || c == 8) && crc7(cmd, 5) != cmd[5]) { r1(0x08 | (ready ? 0 : 1)); return; }
        uint8_t idle = ready ? 0x00 : 0x01;
        if (!ready && !(c == 0 || c == 8 || c == 55 || c == 58 || c == 59 || (a && c == 41))) errors++;
        if (a && c == 41) { if (++acmd41 >= 2) ready = true; r1(ready ? 0x00 : 0x01); return; }
        switch (c) {
        case 0: ready = false; acmd41 = 0; multi = false; crc_on = false; r1(0x01); break;
        case 8: r1(idle); out.push_back(0); out.push_back(0); out.push_back(0x01); out.push_back(cmd[4]); break;
        case 59: crc_on = (arg & 1) && !no_crc; r1(idle); break;
        case 55: app = true; r1(idle); break;
        case 58: r1(idle); out.push_back(0xC0); out.push_back(0xFF); out.push_back(0x80); out.push_back(0x00); break;
        case 16: r1(idle); break;
        case 13: r1(idle); out.push_back(0x00); break;
        case 17: r1(0x00); block(arg); break;
        case 18: r1(0x00); multi = true; mlba = arg; block(mlba++); break;
        case 12:
            multi = false; wabort = false;
            out.push_back(0x3C);                            // the stuff byte: data, not a response
            r1(0x00);
            for (int i = (int)(rand32() % 4); i > 0; i--) out.push_back(0x00);   // busy
            break;
        case 24: r1(0x00); wstate = 1; wmulti = false; wlba = arg; wgap = -2; break;
        case 25: r1(0x00); wstate = 1; wmulti = true; wlba = arg; wgap = -2; break;
        default: r1(0x04 | idle); break;                   // illegal command
        }
        if (wabort && c != 12) { errors++; wabort = false; }
    }
    uint8_t next_out() {
        if (!present || !cs) return 0xFF;
        if (out.empty() && multi) block(mlba++);
        if (out.empty()) return 0xFF;
        uint8_t o = out.front(); out.pop_front();
        return o;
    }
    void take(uint8_t in) {
        if (!present || !cs) return;
        if (wstate == 1) {
            wgap++;                                        // -2, -1: the bytes of R1 (NCR, R1)
            if (in == 0xFE || in == 0xFC) {                    // R1, then a byte at least
                if (wgap < 2) errors++;
                if ((in == 0xFC) != wmulti) errors++;              // the token of the other command
                wstate = 2; wn = 0;
            } else if (in == 0xFD && wmulti) {                 // stop: a byte, then a busy
                wmulti = false; wstate = 0;
                out.clear(); out.push_back(0xFF);
                for (int i = 1 + (int)(rand32() % 40); i > 0; i--) out.push_back(0x00);
            }
        } else if (wstate == 2) {
            wbuf[wn++] = in;
            if (wn == 514) {
                wstate = wmulti ? 1 : 0;
                wgap = 100;                                        // the next token: after the busy
                wr_n++;
                uint16_t c = (uint16_t)(wbuf[512] << 8 | wbuf[513]);
                bool bad = crc_on && c != crc16(wbuf, 512);
                if (!bad && ((err_every && wr_n % err_every == 0) || (werr_every && wr_n % werr_every == 0))) { bad = true; injected++; }
                if (!bad && die_after >= 0 && (long long)writes >= die_after) { bad = true; injected++; }
                out.clear();
                if (bad) { crc_errs++; out.push_back(0x0B); if (wmulti) { wmulti = false; wabort = true; wstate = 0; } }
                else {
                    if (wlba < sectors()) for (int i = 0; i < 512; i++) img[(size_t)wlba * 512 + i] = wbuf[i];
                    else errors++;
                    writes++;
                    if (wmulti) wlba++;
                    out.push_back(0x05);
                }
                for (int i = 1 + (int)(rand32() % 40); i > 0; i--) out.push_back(0x00);   // busy
            }
        } else if (wabort && ncmd == 0 && (in == 0xFC || in == 0xFD)) {
            errors++;                                       // a token after a rejected block: CMD12 expected
        } else if (ncmd > 0 || (in & 0xC0) == 0x40) {
            if (ncmd >= 6) ncmd = 0;
            if (ncmd == 0 && !out.empty() && out.front() == 0x00 && !multi) errors++;   // a command while busy
            cmd[ncmd++] = in;
            if (ncmd == 6) { ncmd = 0; command(); }
        }
    }
    uint8_t xfer(uint8_t in) { uint8_t o = next_out(); take(in); return o; }
};

// tb_rtl: the pins, SPI mode 0 (MISO valid before a rising SCK, the next bit after a falling one). step() once
// per clock with the pins of the SoC; miso = the pin to drive.
struct SdPins {
    SdCard *sd = nullptr;
    int bit = 0, miso = 1;
    uint8_t rx = 0, cur = 0xFF;
    bool have = false, sck0 = false;
    void step(bool cs_n, bool sck, bool mosi) {
        sd->select(!cs_n);
        if (cs_n) { bit = 0; have = false; miso = 1; sck0 = sck; return; }
        if (!have) { cur = sd->next_out(); have = true; bit = 0; miso = cur >> 7; }
        if (!sck0 && sck) {                                  // rising: the host's bit
            rx = (uint8_t)(rx << 1 | (mosi ? 1 : 0));
            if (++bit == 8) { sd->take(rx); have = false; }
        } else if (sck0 && !sck && have && bit > 0)          // falling: the card's next bit
            miso = (cur >> (7 - bit)) & 1;
        if (!have) { cur = sd->next_out(); have = true; bit = 0; miso = cur >> 7; }
        sck0 = sck;
    }
};
