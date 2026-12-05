// ops_check - the C model of the operators and envelopes (src/sim/engine/dx7_ops.c, dx7_egs.c) against Dexed EngineMkI at N = 1, bit
// for bit, at 48 kHz (built from dexed_ref.cpp's front). Derived from: dexed_ref - host reference renderer for the DX7 core (karabas-go-core-dx7, GPL-3).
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
#include <new>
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


extern "C" {
#include "../engine/dx7_ops.h"
#include "../engine/dx7_egs.h"
#include "../engine/dx7_freq.h"
}
#include <cmath>

// karabas: an EngineMkI that also runs the C model (src/sim/engine: the operators on Dexed's frequencies and the
// model's own envelopes + amplitude modulation) and compares the levels and the outputs bit for bit (N = 1).
// Built with -Dprivate=public to read Dx7Note's envelope configuration (the CPU's part of a note on).
struct CheckEngine : public EngineMkI {
    dx7_voice_t v;
    long n = 0, bad = 0, badenv = 0;
    int32_t mylevel[6];     // the model's envelope level after the amplitude modulation, this sample
    CheckEngine() { memset(&v, 0, sizeof v); }
    void render(int32_t *output, FmOpParams *params, int algorithm, int32_t *fb_buf, int32_t fb_shift) override {
        uint32_t fr[6]; uint16_t g[6];
        for (int op = 0; op < 6; op++) {
            fr[op] = (uint32_t)params[op].freq;
            g[op] = dx7_egs_gain(mylevel[op]);     // the model's own envelope, not Dexed's
            if (mylevel[op] != params[op].level_in) {
                if (badenv < 3) fprintf(stderr, "  sample %ld op %d: dexed level %d model %d\n", n, 6 - op, params[op].level_in, mylevel[op]);
                badenv++;
            }
        }
        int32_t mine = dx7_ops_sample(&v, algorithm, fb_shift, fr, g);
        EngineMkI::render(output, params, algorithm, fb_buf, fb_shift);
        if (output[0] != mine) {
            if (bad < 3) fprintf(stderr, "  sample %ld algo %d fb %d: dexed %d model %d\n", n, algorithm + 1, fb_shift, output[0], mine);
            bad++;
        }
        n++;
    }
};

// one note of one voice: returns the mismatches
static long run(const uint8_t *bank, int voice, int note, int algo, int fb, long frames, long keyoff, long *samples) {
    uint8_t patch[156];
    unpack(bank + voice * 128, patch);
    if (algo >= 0) patch[134] = algo;
    if (fb >= 0) patch[135] = fb;
    CheckEngine engine;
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
    // Dx7Note leaves fb_buf_ uninitialised (stack garbage in the first samples): built in zeroed memory
    alignas(Dx7Note) static unsigned char mem[sizeof(Dx7Note)];
    memset(mem, 0, sizeof mem);
    Dx7Note &dn = *new (mem) Dx7Note(std::make_shared<StdTuning>(), nullptr);
    dn.init(patch, note, 100, 1, &ctrls);
    dx7_env_t env[6];
    auto env_from_dexed = [&]() {   // the CPU's part: what Dx7Note::init computed per operator
        for (int op = 0; op < 6; op++) {
            uint8_t r[4], l[4];
            for (int k = 0; k < 4; k++) { r[k] = dn.env_[op].rates_[k]; l[k] = dn.env_[op].levels_[k]; }
            dx7_egs_init(&env[op], r, l, dn.env_[op].outlevel_, dn.env_[op].rate_scaling_);
        }
    };
    env_from_dexed();
    for (long i = 0; i < frames; i++) {
        if (i == keyoff) { dn.keyup(); for (int op = 0; op < 6; op++) dx7_egs_keyup(&env[op]); }
        if (i == frames / 2 + keyoff / 2) { dn.init(patch, note + 7, 64, 1, &ctrls); env_from_dexed(); }   // re-trigger
        AlignedBuf<int32_t, N> buf;
        buf.get()[0] = 0;
        int32_t lv = lfo.getsample(), ld = lfo.getdelay();
        // the amplitude modulation as Dx7Note::compute (the CPU's part: pt per operator)
        uint32_t lfo_inv = (1 << 24) - lv;
        uint32_t amod_1 = (uint32_t)(((int64_t)dn.ampmoddepth_ * (int64_t)ld) >> 8);
        amod_1 = (uint32_t)(((int64_t)amod_1 * (int64_t)lfo_inv) >> 24);
        uint32_t amod_2 = (uint32_t)(((int64_t)ctrls.amp_mod * (int64_t)lfo_inv) >> 7);
        uint32_t amd = std::max(amod_1, amod_2);
        uint32_t amod_3 = (ctrls.eg_mod + 1) << 17;
        amd = std::max((uint32_t)((1 << 24) - amod_3), amd);
        for (int op = 0; op < 6; op++) {
            uint32_t pt = 0;
            if (dn.ampmodsens_[op] != 0) {
                uint32_t sensamp = (uint32_t)(((uint64_t)amd) * ((uint64_t)dn.ampmodsens_[op]) >> 24);
                pt = exp(((float)sensamp) / 262144 * 0.07 + 12.2);
            }
            engine.mylevel[op] = dx7_egs_am(dx7_egs_sample(&env[op]), pt);
        }
        dn.compute(buf.get(), lv, ld, &ctrls);
    }
    dn.~Dx7Note();
    *samples += engine.n;
    if (engine.badenv) fprintf(stderr, "  envelope: %ld mismatching operator samples\n", engine.badenv);
    return engine.bad + engine.badenv;
}

int main(int argc, char **argv) {
    if (N != 1) { fprintf(stderr, "build with N = 1\n"); return 2; }
    if (argc < 2) { fprintf(stderr, "usage: ops_check <bank.syx>...\n"); return 2; }
    double fs = 48000;
    Exp2::init(); Tanh::init(); Sin::init();
    Freqlut::init(fs); Lfo::init(fs); PitchEnv::init(fs); Env::init_sr(fs); Porta::init_sr(fs);
    long bad = 0, samples = 0, runs = 0, badruns = 0;
    // the frequency model against Freqlut::lookup over the whole range used (0 .. 20 octaves)
    {
        long fbad = 0, fn = 0;
        for (int64_t lf = 0; lf < (20LL << 24); lf += 997, fn++)
            if (dx7_freq_lookup((int32_t)lf) != Freqlut::lookup((int32_t)lf)) { if (!fbad) fprintf(stderr, "freq %lld: dexed %d model %d\n", (long long)lf, Freqlut::lookup((int32_t)lf), dx7_freq_lookup((int32_t)lf)); fbad++; }
        printf("freq_check: %ld logfreqs, %ld mismatches\n", fn, fbad);
        bad += fbad;
    }
    long frames = 48000, keyoff = 24000;
    for (int a = 1; a < argc; a++) {
        FILE *f = fopen(argv[a], "rb");
        if (!f) { perror(argv[a]); return 2; }
        std::vector<uint8_t> b(8192);
        size_t n = fread(b.data(), 1, b.size(), f);
        fclose(f);
        const uint8_t *bank = n == 4104 ? b.data() + 6 : n == 4096 ? b.data() : nullptr;
        if (!bank) { fprintf(stderr, "%s: not a bank\n", argv[a]); return 2; }
        // every voice as it is, three notes
        for (int v = 0; v < 32; v++)
            for (int note : { 36, 60, 84 }) {
                long e = run(bank, v, note, -1, -1, frames, keyoff, &samples);
                runs++; if (e) { badruns++; bad += e; fprintf(stderr, "%s voice %d note %d: %ld\n", argv[a], v, note, e); }
            }
        if (a > 1) continue;
        // every algorithm with feedback 0 and 7 (voice 1, BRASS 2 in ROM1A), two notes
        for (int al = 0; al < 32; al++)
            for (int fb : { 0, 7 })
                for (int note : { 48, 72 }) {
                    long e = run(bank, 1, note, al, fb, frames, keyoff, &samples);
                    runs++; if (e) { badruns++; bad += e; fprintf(stderr, "algo %d fb %d note %d: %ld\n", al + 1, fb, note, e); }
                }
    }
    printf("ops_check: %ld runs, %ld samples, %ld mismatching samples in %ld runs\n", runs, samples, bad, badruns);
    return bad ? 1 : 0;
}
