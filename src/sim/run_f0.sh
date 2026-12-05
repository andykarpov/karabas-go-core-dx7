#!/bin/bash
# run_f0.sh - Ф0 measurements of karabas-go-core-dx7 (see docs/PLAN.md, "Ф0").
#   1. Dexed reference renderer (N = 64 and N = 1) + LUT check vs tangnano-dx7 .mem
#   2. tangnano-dx7 unit testbenches in Verilator (kernel, ops engine, EGS, freqlut)
#   3. tangnano-dx7 Python golden vs Dexed N = 1: 8 ROM1A voices x 3 notes, fs 56448
#   4. the same for all 32 algorithms with feedback 7 (voice 1 of a patched copy of the bank)
#   5. (--xst) XST of the blocks alone on xc6slx25-2: src/sim/xst_fit.sh (~5 min)
# Steps 1-3 take ~30 s. Work dir: build/f0. ROM1A is read from the submodule, not copied into git.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
UP=$ROOT/upstream/tangnano-dx7/dx7
W=$ROOT/build/f0
SIM=$ROOT/src/sim
rm -rf "${W:?}" && mkdir -p "$W"

echo "JOB-STAGE: dexed"
make -s -C "$SIM/dexed_ref" dexed_ref dexed_ref_n1
"$SIM/dexed_ref/dexed_ref" --tables "$UP/data/sin_log.mem" "$UP/data/sin_exp.mem"

echo "JOB-STAGE: unit-tb"
cp -r "$UP/sim" "$UP/rtl" "$UP/data" "$W/"
(cd "$W/sim" && nice -n 19 make -s -j2 run run_engine run_egs run_freq 2>/dev/null | grep -E "PASS|FAIL|MISMATCH")

echo "JOB-STAGE: golden-vs-dexed"
G=$W/gold
mkdir -p "$G/dx7/fw" "$G/dx7/rtl" "$G/out"
cp -r "$UP/tools" "$UP/data" "$G/dx7/"
cp "$UP/fw/freqlut_table.c" "$G/dx7/fw/"
(cd "$G/dx7/tools" && python3 -I gen_freqlut.py 56448 ../fw/freqlut_table.c > /dev/null)
BANK=$UP/data/sysexNew/00000_DX7-0ROM1A.syx
for v in 0 1 10 12 18 19 20 25; do
  for n in 36 60 84; do
    # golden_render.py writes to /tmp/golden_v<v>_n<n>*: moved into the work dir at once
    (cd "$G/dx7/tools" && python3 -I golden_render.py $v $n 100 4000 > /dev/null 2>&1)
    mv /tmp/golden_v${v}_n${n}.raw "$G/out/"; rm -f /tmp/golden_v${v}_n${n}_env.csv /tmp/golden_v${v}_n${n}_ops.csv
    # golden_render plays note + transpose - 24 (DX7 transpose byte 117); Dexed's renderer gets the same note
    tn=$((n + $(python3 -I -c "import sys; print(open(sys.argv[1],'rb').read()[6 + $v * 128 + 117])" "$BANK") - 24))
    "$SIM/dexed_ref/dexed_ref_n1" "$BANK" $v $tn 100 4000 56448 "$G/out/dexed_v${v}_n${n}.raw" 2> /dev/null
    echo "voice $v note $n: $(python3 -I "$SIM/cmp_pcm.py" "$G/out/golden_v${v}_n${n}.raw" "$G/out/dexed_v${v}_n${n}.raw")"
  done
done

echo "JOB-STAGE: algorithms"
# golden_render.py always reads data/sysexNew/00000_DX7-0ROM1A.syx: the work copy is patched per algorithm
GB=$G/dx7/data/sysexNew/00000_DX7-0ROM1A.syx
for a in $(seq 0 31); do
  python3 -I -c "
import sys
p, a = sys.argv[1], int(sys.argv[2])
d = bytearray(open(sys.argv[3], 'rb').read())
o = 6 + 1 * 128
d[o + 110] = a
d[o + 111] = (d[o + 111] & 8) | 7
open(p, 'wb').write(d)" "$GB" $a "$BANK"
  (cd "$G/dx7/tools" && python3 -I golden_render.py 1 60 100 4000 > /dev/null 2>&1)
  mv /tmp/golden_v1_n60.raw "$G/out/golden_algo$a.raw"; rm -f /tmp/golden_v1_n60_env.csv /tmp/golden_v1_n60_ops.csv
  "$SIM/dexed_ref/dexed_ref_n1" "$GB" 1 60 100 4000 56448 "$G/out/dexed_algo$a.raw" 2> /dev/null
  echo "algorithm $((a + 1)) fb 7: $(python3 -I "$SIM/cmp_pcm.py" "$G/out/golden_algo$a.raw" "$G/out/dexed_algo$a.raw")"
done
cp "$BANK" "$GB"

if [ "${1:-}" = "--xst" ]; then
  echo "JOB-STAGE: xst"
  "$SIM/xst_fit.sh"
fi
