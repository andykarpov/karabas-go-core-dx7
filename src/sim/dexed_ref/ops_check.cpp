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
#include "../../fw/dx7_note.h"
#include "../engine/dx7_eng.h"
#include "../../fw/dx7_engine.h"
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

// the events of a run: key on (a re-trigger of the same voice: Dx7Note::init, the state carries over) / key off
struct Ev { long at; int on, note, vel; };

// one voice of a patch (156 bytes, unpacked): returns the mismatches
static long run_patch(uint8_t *patch, const std::vector<Ev> &evs, long frames, long *samples) {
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
    dn.init(patch, evs[0].note, evs[0].vel, 1, &ctrls);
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
        for (size_t k = 1; k < evs.size(); k++)
            if (evs[k].at == i) {
                if (evs[k].on) { dn.init(patch, evs[k].note, evs[k].vel, 1, &ctrls); env_from_dexed(); }
                else { dn.keyup(); for (int op = 0; op < 6; op++) dx7_egs_keyup(&env[op]); }
            }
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

// one note of a bank voice: key on at 0 (velocity 100), off at keyoff, again (note + 7, velocity 64) later
static long run(const uint8_t *bank, int voice, int note, int algo, int fb, long frames, long keyoff, long *samples) {
    uint8_t patch[156];
    unpack(bank + voice * 128, patch);
    if (algo >= 0) patch[134] = algo;
    if (fb >= 0) patch[135] = fb;
    std::vector<Ev> evs = { { 0, 1, note, 100 }, { keyoff, 0, 0, 0 }, { frames / 2 + keyoff / 2, 1, note + 7, 64 } };
    return run_patch(patch, evs, frames, samples);
}

// random patches: the corners of the envelopes (rates / levels 0, 99, equal neighbours), every parameter in range
static uint32_t rnd_state = 1;
static uint32_t rnd() { rnd_state ^= rnd_state << 13; rnd_state ^= rnd_state >> 17; rnd_state ^= rnd_state << 5; return rnd_state; }
static int rr(int n) { return (int)(rnd() % (uint32_t)n); }
static int corner(int prev) {   // 0, 99, the previous value, or any
    switch (rr(5)) { case 0: return 0; case 1: return 99; case 2: return prev; default: return rr(100); }
}
static void random_patch(uint8_t *p) {
    memset(p, 0, 156);
    for (int op = 0; op < 6; op++) {
        uint8_t *o = p + op * 21;
        for (int i = 0; i < 4; i++) o[i] = corner(i ? o[i - 1] : rr(100));
        for (int i = 0; i < 4; i++) o[4 + i] = corner(i ? o[4 + i - 1] : rr(100));
        o[8] = rr(100); o[9] = rr(100); o[10] = rr(100); o[11] = rr(4); o[12] = rr(4);
        o[13] = rr(8); o[14] = rr(4); o[15] = rr(8); o[16] = rr(3) ? 80 + rr(20) : rr(100);
        o[17] = rr(8) == 0; o[18] = rr(32); o[19] = rr(3) ? 0 : rr(100); o[20] = rr(15);
    }
    for (int i = 0; i < 4; i++) p[126 + i] = rr(100);
    for (int i = 0; i < 4; i++) p[130 + i] = rr(2) ? 50 : rr(100);
    p[134] = rr(32); p[135] = rr(8); p[136] = rr(2);
    p[137] = rr(100); p[138] = rr(100); p[139] = rr(3) ? 0 : rr(100); p[140] = rr(2) ? 0 : rr(100);
    p[141] = rr(2); p[142] = rr(6); p[143] = rr(8); p[144] = 24;
    memcpy(p + 145, "RANDOM    ", 10);
    p[155] = 0x3f;
}

// the firmware's note on (src/fw/dx7_note.c) against Dx7Note::init's own fields: every note and velocity
static long note_check(const uint8_t *patch, long *n) {
    long bad = 0;
    Controllers ctrls;
    ctrls.masterTune = 0;
    alignas(Dx7Note) static unsigned char mem[sizeof(Dx7Note)];
    memset(mem, 0, sizeof mem);
    Dx7Note &dn = *new (mem) Dx7Note(std::make_shared<StdTuning>(), nullptr);
    static const int ams_tab[4] = { 0, 4342338, 7171437, 16777216 };
    for (int note = 0; note < 128; note++)
        for (int vel = 0; vel < 128; vel += (note & 7) == 0 ? 1 : 9) {
            dn.init(patch, note, vel, 1, &ctrls);
            dx7_notecfg_t c;
            dx7_note_setup(&c, patch, note, vel);
            int ok = c.algo == dn.algorithm_ && c.fb_shift == dn.fb_shift_ && c.opswitch == dn.opSwitch_;
            for (int op = 0; op < 6; op++) {
                const dx7_opcfg_t &q = c.op[op];
                for (int k = 0; k < 4; k++) ok &= q.rates[k] == dn.env_[op].rates_[k] && q.levels[k] == dn.env_[op].levels_[k];
                ok &= q.outlevel == dn.env_[op].outlevel_ && q.rate_scaling == dn.env_[op].rate_scaling_;
                ok &= q.basepitch == dn.basepitch_[op] && q.mode == dn.opMode[op] && ams_tab[q.ams] == (int)dn.ampmodsens_[op];
            }
            (*n)++;
            if (!ok) { if (bad < 3) fprintf(stderr, "  note %d vel %d: mismatch\n", note, vel); bad++; }
        }
    dn.~Dx7Note();
    return bad;
}

// the whole engine model (dx7_eng.c) through its command queue: the firmware's note on (dx7_note.c) as slot /
// voice commands, the per-sample pitch (pitch EG + LFO, as Dx7Note::compute) and AM pt as commands one sample
// ahead (a batch acts after the pass it was committed before); the voice's int16 against Dexed's (>> 4, clip,
// >> 9), bit for bit, any patch (LFO too: the engine takes Dexed's own per-sample values)
static void push_note(dx7_eng_t *e, int v, int t, const uint8_t *patch, int note, int vel, int sync) {
    dx7_notecfg_t c;
    dx7_note_setup(&c, patch, note, vel);
    for (int op = 0; op < 6; op++) {
        const dx7_opcfg_t &q = c.op[op];
        int s = op * 128 + v;
        uint32_t r = 0, l = 0;
        for (int k = 0; k < 4; k++) { r |= (uint32_t)q.rates[k] << (7 * k); l |= (uint32_t)q.levels[k] << (7 * k); }
        dx7_eng_push(e, DX7C_SLOT(s, DX7C_RATES), r);
        dx7_eng_push(e, DX7C_SLOT(s, DX7C_LEVELS), l);
        dx7_eng_push(e, DX7C_SLOT(s, DX7C_MISC), q.outlevel | (uint32_t)q.rate_scaling << 13 | (uint32_t)q.ams << 18
                     | (uint32_t)q.mode << 20 | (uint32_t)((c.opswitch >> op) & 1) << 21);
        dx7_eng_push(e, DX7C_SLOT(s, DX7C_PITCH), (uint32_t)q.basepitch);
    }
    dx7_eng_push(e, DX7C_VOICE(v, DX7C_VCFG), c.algo | (uint32_t)c.fb_shift << 5 | (uint32_t)t << 10);
    dx7_eng_push(e, DX7C_KEYON(v), sync);
}

static long nplay_true;   // samples where Dexed's isPlaying was true (the check is not vacuous)
static long engine_patch(uint8_t *patch, const std::vector<Ev> &evs, long frames, long *samples, int v, int t) {
    Controllers ctrls;
    ctrls.masterTune = 0;
    ctrls.pitch_cc = 0x2000; ctrls.pitch_range_up = 2; ctrls.pitch_range_dn = 2; ctrls.pitch_step = 0;
    ctrls.modwheel_cc = ctrls.foot_cc = ctrls.breath_cc = ctrls.aftertouch_cc = 0;
    ctrls.portamento_enable_cc = false; ctrls.portamento_cc = 0; ctrls.portamento_gliss_cc = false;
    ctrls.refresh();
    EngineMkI mki;
    ctrls.core = &mki;
    Lfo lfo;
    lfo.reset(patch + 137);
    lfo.keydown();
    alignas(Dx7Note) static unsigned char mem[sizeof(Dx7Note)];
    memset(mem, 0, sizeof mem);
    Dx7Note &dn = *new (mem) Dx7Note(std::make_shared<StdTuning>(), nullptr);
    dn.init(patch, evs[0].note, evs[0].vel, 1, &ctrls);
    static dx7_eng_t eng;
    dx7_eng_reset(&eng);
    long bad = 0;
    int16_t ref = 0;   // Dexed's sample i - 1: the engine's pass i gives it (batch i - 1 acts from pass i)
    int refp = 0;      // Dexed's isPlaying() before compute(i - 1) = the engine's play map of pass i (Ф3)
    for (long i = 0; i <= frames; i++) {
        if (i < frames) {
            for (size_t k = 0; k < evs.size(); k++)
                if (evs[k].at == i) {
                    if (k == 0) push_note(&eng, v, t, patch, evs[0].note, evs[0].vel, 1);
                    else if (evs[k].on) { dn.init(patch, evs[k].note, evs[k].vel, 1, &ctrls); push_note(&eng, v, t, patch, evs[k].note, evs[k].vel, 0); }
                    else { dn.keyup(); dx7_eng_push(&eng, DX7C_KEYOFF(v), 0); }
                }
        }
        int32_t lv = lfo.getsample(), ld = lfo.getdelay();
        if (i < frames) {
            // what Dx7Note::compute takes this sample: the pitch (a copy of the pitch EG gives its next value)
            PitchEnv pe = dn.pitchenv_;
            uint32_t pmd = dn.pitchmoddepth_ * ld;
            int32_t senslfo = dn.pitchmodsens_ * (lv - (1 << 23));
            int32_t pmod_1 = abs((int32_t)((((int64_t)pmd) * (int64_t)senslfo) >> 39));
            int32_t pmod_2 = abs((int32_t)(((int64_t)ctrls.pitch_mod * (int64_t)senslfo) >> 14));
            int32_t pitch_mod = std::max(pmod_1, pmod_2);
            pitch_mod = pe.getsample() + (pitch_mod * (senslfo < 0 ? -1 : 1));
            // the AM pt per AMS
            uint32_t lfo_inv = (1 << 24) - lv;
            uint32_t amod_1 = (uint32_t)(((int64_t)dn.ampmoddepth_ * (int64_t)ld) >> 8);
            amod_1 = (uint32_t)(((int64_t)amod_1 * (int64_t)lfo_inv) >> 24);
            uint32_t amod_2 = (uint32_t)(((int64_t)ctrls.amp_mod * (int64_t)lfo_inv) >> 7);
            uint32_t amd = std::max(amod_1, amod_2);
            amd = std::max((uint32_t)((1 << 24) - ((ctrls.eg_mod + 1) << 17)), amd);
            static const uint32_t ams_tab[4] = { 0, 4342338, 7171437, 16777216 };
            dx7_eng_push(&eng, DX7C_VOICE(v, DX7C_PENV), (uint32_t)pitch_mod);
            for (int a = 1; a < 4; a++) {
                uint32_t sensamp = (uint32_t)(((uint64_t)amd) * ((uint64_t)ams_tab[a]) >> 24);
                dx7_eng_push(&eng, DX7C_TG(t, DX7C_PT1 + a - 1), (uint32_t)exp(((float)sensamp) / 262144 * 0.07 + 12.2));
            }
        }
        dx7_eng_push(&eng, DX7C_COMMIT, 0);
        dx7_eng_sample(&eng);
        if (i > 0) {
            if (eng.vout[v] != ref) { if (bad < 3) fprintf(stderr, "  sample %ld: dexed %d engine %d\n", i - 1, ref, eng.vout[v]); bad++; }
            const int ep = (eng.play[v >> 5] >> (v & 31)) & 1;
            if (ep != refp) { if (bad < 3) fprintf(stderr, "  sample %ld: dexed isPlaying %d engine play %d\n", i - 1, refp, ep); bad++; }
            nplay_true += refp;
            (*samples)++;
        }
        if (eng.q_lost) { fprintf(stderr, "queue overflow\n"); bad++; break; }
        if (i < frames) {
            AlignedBuf<int32_t, N> buf;
            buf.get()[0] = 0;
            refp = dn.isPlaying();
            dn.compute(buf.get(), lv, ld, &ctrls);
            int32_t val = buf.get()[0] >> 4;
            ref = val < -(1 << 24) ? -32768 : val >= (1 << 24) ? 32767 : (int16_t)(val >> 9);
        }
    }
    dn.~Dx7Note();
    return bad;
}

int main(int argc, char **argv) {
    if (N != 1) { fprintf(stderr, "build with N = 1\n"); return 2; }
    if (argc < 2) { fprintf(stderr, "usage: ops_check <bank.syx>... | ops_check --random <patches> <seed>\n"); return 2; }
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
    if (!strcmp(argv[1], "--notes")) {   // --notes <bank.syx>... : banks, then 5000 random patches
        long n = 0, nb = 0;
        for (int a = 2; a < argc; a++) {
            FILE *f = fopen(argv[a], "rb");
            if (!f) { perror(argv[a]); return 2; }
            std::vector<uint8_t> b(8192);
            size_t len = fread(b.data(), 1, b.size(), f);
            fclose(f);
            if (len != 4104) { fprintf(stderr, "%s: not a bank\n", argv[a]); return 2; }
            for (int v = 0; v < 32; v++) {
                uint8_t patch[156];
                unpack(b.data() + 6 + v * 128, patch);
                long e = note_check(patch, &n);
                if (e) { nb += e; fprintf(stderr, "%s voice %d: %ld\n", argv[a], v, e); }
            }
        }
        for (int k = 0; k < 5000; k++) {
            uint8_t patch[156];
            random_patch(patch);
            long e = note_check(patch, &n);
            if (e) { nb += e; fprintf(stderr, "random patch %d: %ld\n", k, e); }
        }
        printf("note_check: %ld note ons, %ld mismatches\n", n, nb);
        return nb ? 1 : 0;
    }
    if (!strcmp(argv[1], "--engine") && argc == 4) {   // --engine <patches> <seed>: random patches, any voice / TG
        int np = atoi(argv[2]);
        rnd_state = (uint32_t)strtoul(argv[3], 0, 0) | 1;
        for (int k = 0; k < np; k++) {
            uint8_t patch[156];
            random_patch(patch);
            long fr = 4800 + rr(24000);
            std::vector<Ev> evs = { { 0, 1, 12 + rr(108), rr(128) } };
            long tt = 0;
            for (int e = 0, ne = rr(5); e < ne; e++) {
                tt += 1 + (rr(4) ? rr(2000) : rr(12000));
                if (tt >= fr) break;
                evs.push_back({ tt, rr(3) != 0 ? (int)(evs.back().on == 0) : 1, 12 + rr(108), rr(128) });
            }
            if (k % 3 == 0) {   // a release that ends (L4 0, fast R4): isPlaying goes false
                for (int op = 0; op < 6; op++) { patch[op * 21 + 7] = 0; patch[op * 21 + 3] = 60 + rr(40); }
                evs.resize(1);
                evs.push_back({ 100 + rr(2000), 0, evs[0].note, 0 });
                if (rr(2)) evs.push_back({ evs[1].at + 2000 + rr(4000), 1, 12 + rr(108), rr(128) });
            }
            long e = engine_patch(patch, evs, fr, &samples, rr(128), rr(8));
            runs++;
            if (e) { badruns++; bad += e; fprintf(stderr, "engine patch %d (algo %d fb %d): %ld\n", k, patch[134] + 1, patch[135], e); }
        }
        printf("engine_check: %ld random runs, %ld samples, %ld mismatching samples in %ld runs; isPlaying true %ld, false %ld\n",
               runs, samples, bad, badruns, nplay_true, samples - nplay_true);
        return bad ? 1 : 0;
    }
    if (!strcmp(argv[1], "--random") && argc == 4) {
        int np = atoi(argv[2]);
        rnd_state = (uint32_t)strtoul(argv[3], 0, 0) | 1;
        for (int k = 0; k < np; k++) {
            uint8_t patch[156];
            random_patch(patch);
            long fr = 4800 + rr(48000);
            std::vector<Ev> evs = { { 0, 1, 12 + rr(108), rr(128) } };
            long t = 0;
            for (int e = 0, ne = rr(5); e < ne; e++) {   // key off / re-trigger (also while down), early too
                t += rr(4) ? rr(2000) : rr(20000);
                if (t >= fr) break;
                evs.push_back({ t, rr(3) != 0 ? (int)(evs.back().on == 0) : 1, 12 + rr(108), rr(128) });
            }
            long e = run_patch(patch, evs, fr, &samples);
            runs++;
            if (e) { badruns++; bad += e; fprintf(stderr, "random patch %d (algo %d fb %d): %ld\n", k, patch[134] + 1, patch[135], e); }
        }
        printf("ops_check: %ld random runs, %ld samples, %ld mismatching samples in %ld runs\n", runs, samples, bad, badruns);
        return bad ? 1 : 0;
    }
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
