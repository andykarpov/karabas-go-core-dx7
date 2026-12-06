#!/usr/bin/env python3
"""mkfilt.py - the microprogram of the TG filter (Ф6-3): Synth_Dexed's PluginFx (the Obxd 4-pole low pass,
MiniDexed's FilterCutoff / FilterResonance) in fixed point, one table for the C model and the RTL:
  src/sim/engine/dx7_filt_prog.h   (dx7_filt.c runs it)
  src/rtl/dx7_filt_prog.vh         (dx7_fm.v's filter unit runs it)
Part of karabas-go-core-dx7 (GPL-3).

Every step: dst = sat32((sat32(A - B) * K rounded >>> sh) + C); the registers are 32 bits, the float 1.0 of
PluginFx = 2^23 (an int16 sample step = 256). The rounding: away from zero at sh 15 / 17 (the filter: a pole never
stops short of its input, so silence decays to exact 0, no dead band), to nearest (half up) at sh 23 (the mix). K is 18 bits signed: a constant, a coefficient of the TG (written by
the CPU, dx7_engine.h DX7C_TF), H (the TG's atan term) or a mix gain. The steps go over the 8 TGs in turn
(TG 0..7 of step 0, then of step 1, ...): a TG's next step comes 8 clocks later in the RTL pipeline.

PluginFx::process per sample, as the steps below:
  s = x - 0.45 * tptlpupw(c, x, 15 Hz)      the 15 Hz one pole, subtracted
  s = tptpc(d, s, bright)                    left out: a one pole at 23990 Hz (|H| > 0.99999 up to 20 kHz), whose
                                             state in fixed point keeps a limit cycle at Nyquist
  y0 = (s - R24 * S) / (1 + R24 * lpc^4),    S = (lpc (lpc (lpc s1 + s2) + s3) + s4) / (1 + g)
  s1 stage (y1), s1 = atan(s1 * rcor24) / rcor24 (here s1 - s1^3 rcor24^2 / 3: |s1| < 40 for the cube)
  s2, s3, s4 stages: tptpc(s, y, g), out = y4 * (1 + 0.45 R24)
The DC filter and the gain ramp of PluginFx are not here (the gain is the mix after the filter: GL / GR / GS).
"""
import math, os

HERE = os.path.dirname(os.path.abspath(__file__))
SR = 48000.0

# the registers (per TG): 0 is zero (never written)
REGS = ['Z', 'XF', 'C', 'D', 'S1', 'S2', 'S3', 'S4', 'V', 'R', 'T', 'Y', 'Q', 'O']
R = {n: i for i, n in enumerate(REGS)}
XIN = 15                     # A: the TG's input sum (int16 units)
D_H, D_NONE = 14, 15         # dst: H (the atan term), none (a mix step)

# the constants (Q.17 unless said)
k15 = (15.0 / SR) * math.pi
K15 = round(k15 / (1 + k15) * (1 << 17))
bright = math.tan((SR * 0.5 - 10) * math.pi / SR)
KB = round(bright / (1 + bright) * (1 << 17))
K045 = round(0.45 * (1 << 17))
rcor24 = (970.0 / 44000) * math.sqrt(44000 / SR)
KATAN = round(rcor24 * rcor24 / 3 * (1 << 14) * (1 << 15))   # Q2.15: see the H steps
KSRC = [('K1', 32768), ('K256', 256), ('K15', K15), ('K045', K045), ('KB', KB), ('KATAN', KATAN),
        ('LPC', None), ('R24ML', None), ('KK', None), ('COMP', None), ('H', None), ('GL', None), ('GR', None),
        ('GS', None)]
K = {n: i for i, (n, _) in enumerate(KSRC)}
SH = {0: 0, 15: 1, 17: 2, 23: 3}
ACC = {None: 0, 'L': 1, 'R': 2, 'S': 3}

P = []
def op(dst, a, b, k, sh, c='Z', cond=0, acc=None):
    P.append((dst, a, b, c, k, sh, cond, acc))

def mov_add(dst, a, c):      # dst = a + c
    op(dst, a, 'Z', 'K1', 15, c)

def tpt(state, inp, out):    # PluginFx tptpc with lpc: v = (inp - state) lpc, out = v + state, state = out + v
    op('V', inp, state, 'LPC', 17)
    mov_add(out, 'V', state)
    mov_add(state, out, 'V')

op('XF', 'XIN', 'Z', 'K256', 0)                  # the input, float 1.0 = 2^23
op('V', 'XF', 'C', 'K15', 17)                    # the 15 Hz one pole
mov_add('R', 'V', 'C')
mov_add('C', 'R', 'V')
op('R', 'Z', 'R', 'K045', 17, 'XF')              # s = x - 0.45 lp
op('T', 'S1', 'Z', 'LPC', 17, 'S2')              # NR24: S (without 1 / (1 + g): in R24ML)
op('T', 'T', 'Z', 'LPC', 17, 'S3')
op('T', 'T', 'Z', 'LPC', 17, 'S4')
op('Y', 'Z', 'T', 'R24ML', 15, 'R')              # s - R24 S
op('Y', 'Y', 'Z', 'KK', 17)                      # / (1 + R24 G)
tpt('S1', 'Y', 'Y')                              # the first pole: y1
op('H', 'S1', 'Z', 'K1', 15)                     # H = s1 >> 14 (clamped)
op('Q', 'S1', 'Z', 'H', 17)                      # s1^2 >> 31
op('Q', 'Q', 'Z', 'H', 15)                       # s1^3 >> 60
op('S1', 'Z', 'Q', 'KATAN', 15, 'S1')            # s1 -= s1^3 rcor24^2 / 3 (in units of 2^23)
tpt('S2', 'Y', 'Y')
tpt('S3', 'Y', 'Y')
tpt('S4', 'Y', 'Y')
op('O', 'Y', 'Z', 'COMP', 15)                    # the half volume compensation
op('O', 'XF', 'Z', 'K1', 15, cond=1)             # bypass (cutoff 99): the input
op(None, 'O', 'Z', 'GL', 23, acc='L')            # the mix, int16 units
op(None, 'O', 'Z', 'GR', 23, acc='R')
op(None, 'O', 'Z', 'GS', 23, acc='S')

def enc(st):
    dst, a, b, c, k, sh, cond, acc = st
    return dict(a=XIN if a == 'XIN' else R[a], b=R[b], c=R[c],
                d=D_NONE if dst is None else D_H if dst == 'H' else R[dst],
                k=K[k], sh=SH[sh], cond=cond, acc=ACC[acc])

E = [enc(s) for s in P]
# the RTL reads two registers a step (two copies): A or C on the first, B or C on the second
for i, e in enumerate(E):
    assert sum(1 for f in ('b', 'c') if e[f]) + (e['a'] != 0) <= 2, 'step %d reads three registers' % i
N = len(E)

h = ['/* dx7_filt_prog.h - generated by src/tools/mkfilt.py: the TG filter microprogram (do not edit) */',
     '#pragma once', '#define DX7F_N %d' % N, '#define DX7F_XIN %d' % XIN, '#define DX7F_DH %d' % D_H,
     '#define DX7F_DNONE %d' % D_NONE, '#define DX7F_KC 6   /* K sources below this: constants */',
     'static const int32_t dx7f_kconst[6] = { %s };' % ', '.join(str(v) for _, v in KSRC[:6]),
     'enum { %s };' % ', '.join('DX7F_K_' + n for n, _ in KSRC),
     'static const uint8_t dx7f_sh[4] = { 0, 15, 17, 23 };',
     'static const struct { uint8_t a, b, c, d, k, sh, cond, acc; } dx7f_prog[DX7F_N] = {']
for i, e in enumerate(E):
    h.append('\t{ %2d, %2d, %2d, %2d, %2d, %d, %d, %d },   /* %2d */' % (e['a'], e['b'], e['c'], e['d'], e['k'], e['sh'],
                                                                  e['cond'], e['acc'], i))
h.append('};')
open(os.path.join(HERE, '../sim/engine/dx7_filt_prog.h'), 'w').write('\n'.join(h) + '\n')

v = ['// dx7_filt_prog.vh - generated by src/tools/mkfilt.py: the TG filter microprogram (do not edit)',
     '// {a 4, b 4, c 4, d 4, k 4, sh 2, cond 1, acc 2} = 25 bits',
     'localparam integer F_N = %d;' % N]
for i, (n, val) in enumerate(KSRC[:6]):
    v.append('localparam signed [17:0] F_%s = 18\'sd%d;' % (n, val))
v.append('function [24:0] f_prog;')
v.append('\tinput [5:0] i;')
v.append('\tcase (i)')
for i, e in enumerate(E):
    v.append("\t%d: f_prog = { 4'd%d, 4'd%d, 4'd%d, 4'd%d, 4'd%d, 2'd%d, 1'd%d, 2'd%d };" % (
        i, e['a'], e['b'], e['c'], e['d'], e['k'], e['sh'], e['cond'], e['acc']))
v.append("\tdefault: f_prog = 25'd0;")
v.append('\tendcase')
v.append('endfunction')
open(os.path.join(HERE, '../rtl/dx7_filt_prog.vh'), 'w').write('\n'.join(v) + '\n')
print('mkfilt: %d steps; K15 %d KB %d K045 %d KATAN %d' % (N, K15, KB, K045, KATAN))
