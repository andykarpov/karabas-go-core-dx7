// dexed_ref - host reference renderer for the DX7 core (karabas-go-core-dx7, GPL-3).
// One voice of a 32-voice .syx bulk dump, one note, rendered by Dexed's own
// EngineMkI + msfa code (upstream/dexed), the model tangnano-dx7's RTL ports.
//
// Usage: dexed_ref <bank.syx|bank.bin> <voice 0..31> <note> <velocity> <frames> <fs> <out.raw> [keyoff_frame]
//   bank: 4104-byte sysex (F0 43 0n 09 20 00 + 4096 + sum + F7) or a raw 4096-byte packed bank
//   out.raw: int16 LE mono, the same int16 scaling as Dexed's processBlock (val >> 4, clip, >> 9)
// Also: dexed_ref --tables <sin_log.mem> <sin_exp.mem>  -> compares EngineMkI's tables with .mem files.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <memory>
#include "synth.h"
#include "freqlut.h"
#include "exp2.h"
#include "sin.h"
#include "lfo.h"
#include "env.h"
#include "pitchenv.h"
#include "porta.h"
#include "controllers.h"
#include "dx7note.h"
#include "engine/EngineMkI.h"

int dexed_sin_log(int i);
int dexed_sin_exp(int i);

struct StdTuning : public TuningState {
    int32_t t[128];
    StdTuning() { for (int mn = 0; mn < 128; mn++) t[mn] = 50857777 + ((1 << 24) / 12) * mn; }
    int32_t midinote_to_logfreq(int mn) override { return t[mn]; }
};

// Cartridge::unpackProgram (upstream/dexed source/core/Cartridge.cpp), without normparm clamping.
static void unpack(const uint8_t *bulk, uint8_t *ret) {
    for (int op = 0; op < 6; op++) {
        memcpy(ret + op * 21, bulk + op * 17, 11);
        uint8_t lr = bulk[op * 17 + 11] & 0xF;
        ret[op * 21 + 11] = lr & 3;
        ret[op * 21 + 12] = (lr >> 2) & 3;
        uint8_t dr = bulk[op * 17 + 12] & 0x7F;
        ret[op * 21 + 13] = dr & 7;
        uint8_t ka = bulk[op * 17 + 13] & 0x1F;
        ret[op * 21 + 14] = ka & 3;
        ret[op * 21 + 15] = (ka >> 2) & 7;
        ret[op * 21 + 16] = bulk[op * 17 + 14] & 0x7F;
        uint8_t fc = bulk[op * 17 + 15] & 0x3F;
        ret[op * 21 + 17] = fc & 1;
        ret[op * 21 + 18] = (fc >> 1) & 0x1F;
        ret[op * 21 + 19] = bulk[op * 17 + 16] & 0x7F;
        ret[op * 21 + 20] = (dr >> 3) & 0x7F;
    }
    for (int i = 0; i < 8; i++) ret[126 + i] = bulk[102 + i] & 0x7F;
    ret[134] = bulk[110] & 0x1F;
    uint8_t of = bulk[111] & 0xF;
    ret[135] = of & 7;
    ret[136] = of >> 3;
    ret[137] = bulk[112] & 0x7F;
    ret[138] = bulk[113] & 0x7F;
    ret[139] = bulk[114] & 0x7F;
    ret[140] = bulk[115] & 0x7F;
    uint8_t pl = bulk[116] & 0x7F;
    ret[141] = pl & 1;
    ret[142] = (pl >> 1) & 7;
    ret[143] = pl >> 4;
    ret[144] = bulk[117] & 0x7F;
    for (int i = 0; i < 10; i++) ret[145 + i] = bulk[118 + i] & 0x7F;
    ret[155] = 0x3F;   // all operators on
}

static int tables(const char *logf, const char *expf) {
    EngineMkI mki;   // constructor fills sinLogTable / sinExpTable
    int bad = 0;
    for (int k = 0; k < 2; k++) {
        FILE *f = fopen(k ? expf : logf, "r");
        if (!f) { perror(k ? expf : logf); return 2; }
        for (int i = 0; i < 1024; i++) {
            unsigned v;
            if (fscanf(f, "%x", &v) != 1) { fprintf(stderr, "short file\n"); return 2; }
            int ref = k ? dexed_sin_exp(i) : dexed_sin_log(i);
            if ((int)v != ref) { if (bad < 5) fprintf(stderr, "%s[%d] mem %u dexed %d\n", k ? "exp" : "log", i, v, ref); bad++; }
        }
        fclose(f);
    }
    printf("tables: %d mismatches of 2048\n", bad);
    return bad ? 1 : 0;
}

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[1], "--tables")) return tables(argv[2], argv[3]);
    if (argc < 8) { fprintf(stderr, "usage: see header of dexed_ref.cpp\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    std::vector<uint8_t> b(8192);
    size_t n = fread(b.data(), 1, b.size(), f);
    fclose(f);
    const uint8_t *bank = n == 4104 ? b.data() + 6 : n == 4096 ? b.data() : nullptr;
    if (!bank) { fprintf(stderr, "bank must be 4104 (syx) or 4096 bytes, got %zu\n", n); return 2; }
    int voice = atoi(argv[2]), note = atoi(argv[3]), vel = atoi(argv[4]);
    long frames = atol(argv[5]);
    double fs = atof(argv[6]);
    long keyoff = argc > 8 ? atol(argv[8]) : -1;

    Exp2::init(); Tanh::init(); Sin::init();
    Freqlut::init(fs); Lfo::init(fs); PitchEnv::init(fs); Env::init_sr(fs); Porta::init_sr(fs);

    uint8_t patch[156];
    unpack(bank + voice * 128, patch);

    EngineMkI engine;
    Controllers ctrls;
    ctrls.core = &engine;
    ctrls.masterTune = 0;
    ctrls.pitch_cc = 0x2000; ctrls.pitch_range_up = 2; ctrls.pitch_range_dn = 2; ctrls.pitch_step = 0;
    ctrls.modwheel_cc = ctrls.foot_cc = ctrls.breath_cc = ctrls.aftertouch_cc = 0;
    ctrls.portamento_enable_cc = false; ctrls.portamento_cc = 0; ctrls.portamento_gliss_cc = false;
    ctrls.refresh();

    Lfo lfo;
    lfo.reset(patch + 137);
    lfo.keydown();
    Dx7Note dn(std::make_shared<StdTuning>(), nullptr);
    dn.init(patch, note, vel, 1, &ctrls);

    FILE *o = fopen(argv[7], "wb");
    if (!o) { perror(argv[7]); return 2; }
    char name[11]; memcpy(name, patch + 145, 10); name[10] = 0;
    fprintf(stderr, "voice %d '%s' algo %d fb %d note %d vel %d fs %g\n", voice, name, patch[134] + 1, patch[135], note, vel, fs);
    for (long i = 0; i < frames; i += N) {
        if (keyoff >= 0 && i >= keyoff && i - N < keyoff) dn.keyup();
        AlignedBuf<int32_t, N> buf;
        for (int j = 0; j < N; j++) buf.get()[j] = 0;
        int32_t lv = lfo.getsample(), ld = lfo.getdelay();
        dn.compute(buf.get(), lv, ld, &ctrls);
        for (int j = 0; j < N && i + j < frames; j++) {
            int32_t val = buf.get()[j] >> 4;
            int16_t s = val < -(1 << 24) ? -0x8000 : val >= (1 << 24) ? 0x7fff : (int16_t)(val >> 9);
            fwrite(&s, 2, 1, o);
        }
    }
    fclose(o);
    return 0;
}
