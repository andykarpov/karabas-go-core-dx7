// mod_check - the modulation of the firmware (src/fw/dx7_mod.c: LFO, pitch EG, controllers, LFOP / PT of a tick)
// against Dexed's own msfa at N = 64 (the stock synth.h), bit for bit, 48 kHz. Dexed's Dx7Note::compute is run for
// real; its results are read back: params_[op].freq of a ratio op = Freqlut::lookup(basepitch + pitch_mod) and
// params_[op].level_in = level - level * pt (the AM). Random patches, all 6 LFO waveforms, random controllers, key
// ups and LFO restarts. Part of karabas-go-core-dx7 (GPL-3).
// Usage: mod_check [patches] [seed]
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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
extern "C" {
#include "../../fw/dx7_mod.h"
}

struct StdTuning : public TuningState {
    int32_t t[128];
    StdTuning() { for (int mn = 0; mn < 128; mn++) t[mn] = 50857777 + ((1 << 24) / 12) * mn; }
    int32_t midinote_to_logfreq(int mn) override { return t[mn]; }
};

static uint32_t rs = 1;
static int rnd(int n) { rs = rs * 1103515245u + 12345u; return (int)((rs >> 8) % (uint32_t)n); }

static void rand_patch(uint8_t *p) {
    for (int op = 0; op < 6; op++) {
        uint8_t *o = p + op * 21;
        for (int k = 0; k < 8; k++) o[k] = (uint8_t)rnd(100);      // EG rates / levels
        o[8] = (uint8_t)rnd(100); o[9] = (uint8_t)rnd(100); o[10] = (uint8_t)rnd(100);
        o[11] = (uint8_t)rnd(4); o[12] = (uint8_t)rnd(4); o[13] = (uint8_t)rnd(8);
        o[14] = (uint8_t)rnd(4);                                    // AMS
        o[15] = (uint8_t)rnd(8); o[16] = (uint8_t)(70 + rnd(30));
        o[17] = (uint8_t)rnd(8) ? 0 : 1;                            // mostly ratio mode
        o[18] = (uint8_t)rnd(32); o[19] = (uint8_t)rnd(100); o[20] = (uint8_t)rnd(15);
    }
    for (int k = 126; k < 134; k++) p[k] = (uint8_t)rnd(100);       // pitch EG
    p[134] = (uint8_t)rnd(32); p[135] = (uint8_t)rnd(8); p[136] = (uint8_t)rnd(2);
    p[137] = (uint8_t)rnd(100); p[138] = (uint8_t)rnd(100); p[139] = (uint8_t)rnd(100); p[140] = (uint8_t)rnd(100);
    p[141] = (uint8_t)rnd(2); p[142] = (uint8_t)rnd(6); p[143] = (uint8_t)rnd(8);
    p[144] = 24; p[155] = 63;
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "--pt")) {   // the integer pt: every sensamp 0..2^24
        long bad = 0;
        for (uint32_t s = 0; s <= (1u << 24); s++) {
            const uint32_t ref = exp(((float)s) / 262144 * 0.07 + 12.2);
            const uint32_t got = dx7_pt_exp(s);
            if (ref != got && bad++ < 10) printf("pt %u: %u vs %u\n", s, got, ref);
        }
        printf("mod_check --pt: %u values, %ld mismatches\n", (1u << 24) + 1, bad);
        return bad != 0;
    }
    const int npatch = argc > 1 ? atoi(argv[1]) : 200;
    rs = argc > 2 ? (uint32_t)atoi(argv[2]) : 1;
    const double fs = 48000;
    Exp2::init(); Tanh::init(); Sin::init(); Freqlut::init(fs); Lfo::init(fs); PitchEnv::init(fs); Env::init_sr(fs); Porta::init_sr(fs);
    dx7_mod_init();
    auto tuning = std::make_shared<StdTuning>();
    EngineMkI core;
    long blocks = 0, bad = 0, checks = 0;
    for (int pi = 0; pi < npatch; pi++) {
        uint8_t patch[156];
        rand_patch(patch);
        Controllers ctrls;
        ctrls.masterTune = 0; ctrls.core = &core; ctrls.mpeEnabled = false;
        ctrls.pitch_cc = 0x2000; ctrls.pitch_range_up = 2; ctrls.pitch_range_dn = 2; ctrls.pitch_step = 0;
        ctrls.portamento_enable_cc = false; ctrls.portamento_cc = 0; ctrls.portamento_gliss_cc = false;
        ctrls.modwheel_cc = ctrls.foot_cc = ctrls.breath_cc = ctrls.aftertouch_cc = 0;
        dx7_ctrl_t mc; dx7_ctrl_init(&mc);
        // the same random controller setup on both sides
        dx7_fmmod_t *mm[4] = { &mc.wheel, &mc.foot, &mc.breath, &mc.at };
        FmMod *dm[4] = { &ctrls.wheel, &ctrls.foot, &ctrls.breath, &ctrls.at };
        for (int k = 0; k < 4; k++) {
            mm[k]->range = rnd(100); mm[k]->pitch = rnd(2); mm[k]->amp = rnd(2); mm[k]->eg = rnd(3) == 0;
            dm[k]->range = mm[k]->range; dm[k]->pitch = mm[k]->pitch; dm[k]->amp = mm[k]->amp; dm[k]->eg = mm[k]->eg;
        }
        ctrls.refresh(); dx7_ctrl_refresh(&mc);
        Lfo lfo; memset((void *)&lfo, 0, sizeof lfo); lfo.reset(patch + 137);
        dx7_lfo_t ml; memset(&ml, 0, sizeof ml); dx7_lfo_reset(&ml, patch + 137);
        dx7_tgmod_t prev; int prev_ok = 0;
        Dx7Note note(tuning, nullptr);
        int nn = 36 + rnd(60);
        note.init(patch, nn, 1 + rnd(127), 0, &ctrls);
        dx7_penv_t mp; int pr[4], pl[4];
        for (int k = 0; k < 4; k++) { pr[k] = patch[126 + k]; pl[k] = patch[130 + k]; }
        dx7_penv_set(&mp, pr, pl);
        lfo.keydown(); dx7_lfo_keydown(&ml);
        const int nb = 200 + rnd(1500), up = rnd(nb);
        int32_t buf[N];
        for (int b = 0; b < nb; b++, blocks++) {
            if (rnd(50) == 0) {
                int cc = rnd(128);
                switch (rnd(4)) {
                case 0: ctrls.modwheel_cc = mc.modwheel_cc = cc; break;
                case 1: ctrls.foot_cc = mc.foot_cc = cc; break;
                case 2: ctrls.breath_cc = mc.breath_cc = cc; break;
                default: ctrls.aftertouch_cc = mc.aftertouch_cc = cc; break;
                }
                ctrls.refresh(); dx7_ctrl_refresh(&mc);
            }
            if (rnd(300) == 0) { lfo.keydown(); dx7_lfo_keydown(&ml); }
            if (b == up) { note.keyup(); dx7_penv_keydown(&mp, 0); }
            if (mc.pitch_mod != ctrls.pitch_mod || mc.amp_mod != ctrls.amp_mod || mc.eg_mod != ctrls.eg_mod) {
                if (bad++ < 10) printf("patch %d block %d: controllers differ\n", pi, b);
            }
            const int32_t lv = lfo.getsample(), ld = lfo.getdelay();
            const int32_t mlv = dx7_lfo_sample(&ml), mld = dx7_lfo_delay(&ml);
            if (lv != mlv || ld != mld) { if (bad++ < 10) printf("patch %d block %d: lfo %d/%d vs %d/%d\n", pi, b, lv, ld, mlv, mld); }
            // the expected op levels before AM: copies of the envelopes, one step on
            int32_t lev[6];
            for (int op = 0; op < 6; op++) { Env e = note.env_[op]; lev[op] = e.getsample(); }
            const int32_t pe = dx7_penv_sample(&mp);
            dx7_tgmod_t m;
            dx7_mod_tg(&m, prev_ok ? &prev : nullptr, patch, &mc, mlv, mld);
            prev = m; prev_ok = 1;
            note.compute(buf, lv, ld, &ctrls);
            for (int op = 0; op < 6; op++) {
                if (!(note.opSwitch_ & (1U << op))) continue;
                checks++;
                if (!note.opMode[op]) {
                    const int32_t f = Freqlut::lookup(note.basepitch_[op] + pe + m.lfop);
                    if (f != note.params_[op].freq) {
                        if (bad++ < 10) printf("patch %d block %d op %d: freq %d vs %d (penv %d lfop %d)\n", pi, b, op, note.params_[op].freq, f, pe, m.lfop);
                    }
                }
                int32_t level = lev[op];
                const int ams = patch[op * 21 + 14] & 3;   // Dexed's ampmodsens_[op]
                if (ams) {
                    const uint32_t pt = m.pt[ams - 1];
                    level -= (uint32_t)(((uint64_t)level * ((uint64_t)pt << 4)) >> 28);
                }
                if (level != note.params_[op].level_in) {
                    if (bad++ < 10) printf("patch %d block %d op %d: level_in %d vs %d (ams %d)\n", pi, b, op, note.params_[op].level_in, level, ams);
                }
            }
        }
    }
    printf("mod_check: %d patches, %ld blocks, %ld op checks, %ld mismatches\n", npatch, blocks, checks, bad);
    return bad != 0;
}
