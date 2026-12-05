#!/bin/bash
# xst_fit.sh - XST synthesis of tangnano-dx7 blocks alone on xc6slx25-2 (no PAR):
# LUT / FF / RAMB16 / DSP48 and XST's estimated Fmax, for the Ф0 budget.
# Usage: src/sim/xst_fit.sh [top ...]   (default: all blocks below)
# Work dirs: build/xst/<top>; summary: build/xst/summary.txt
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
RTL=$ROOT/upstream/tangnano-dx7/dx7/rtl
DATA=$ROOT/upstream/tangnano-dx7/dx7/data
ISE_SETTINGS=${ISE_SETTINGS:-/opt/Xilinx/14.7/ISE_DS/settings64.sh}
OUT=$ROOT/build/xst

declare -A FILES=(
  [dx7_op_kernel]="dx7_op_kernel.v dx7_rom_sync.v"
  [ops_engine]="ops_engine.v dx7_algo_rom.v dx7_op_kernel.v dx7_rom_sync.v"
  [egs_engine]="egs_engine.v egs_static_rom.v"
  [reverb]="reverb.v"
  [dx7_freqlut]="dx7_freqlut.v dx7_rom_sync.v"
)
TOPS=("$@")
[ ${#TOPS[@]} -eq 0 ] && TOPS=(dx7_op_kernel ops_engine egs_engine reverb dx7_freqlut)

FAILED=0
mkdir -p "$OUT"
for top in "${TOPS[@]}"; do
  echo "JOB-STAGE: $top"
  w=$OUT/$top
  rm -rf "${w:?}" && mkdir -p "$w/xst/tmp"
  cp "$DATA/sin_log.mem" "$DATA/sin_exp.mem" "$DATA/freqlut.mem" "$w/"
  : > "$w/$top.prj"
  for f in ${FILES[$top]}; do echo "verilog work \"$RTL/$f\"" >> "$w/$top.prj"; done
  cat > "$w/$top.xst" <<XST
set -tmpdir "xst/tmp"
set -xsthdpdir "xst"
run
-ifn $top.prj
-ofn $top
-ofmt NGC
-p xc6slx25-2-ftg256
-top $top
-opt_mode Speed
-opt_level 2
-iobuf NO
-keep_hierarchy No
-ram_extract Yes
-ram_style Auto
-rom_extract Yes
-use_dsp48 Auto
-register_balancing No
XST
  (cd "$w" && set +u && source "$ISE_SETTINGS" > /dev/null && nice -n 19 xst -intstyle silent -ifn "$top.xst" -ofn "$top.syr" > xst.log 2>&1) || { echo "$top: XST FAILED (see $w/$top.syr)"; FAILED=1; continue; }
done

{
  printf '%-14s %8s %8s %8s %6s %10s\n' block LUT FF RAMB16 DSP Fmax_MHz
  for top in "${TOPS[@]}"; do
    s=$OUT/$top/$top.syr
    [ -f "$s" ] || continue
    lut=$(grep -m1 "Number of Slice LUTs:" "$s" | awk '{print $5}' || true)
    ff=$(grep -m1 "Number of Slice Registers:" "$s" | awk '{print $5}' || true)
    bram=$(grep -m1 "Number of Block RAM/FIFO:" "$s" | awk '{print $5}' || true)
    dsp=$(grep -m1 "Number of DSP48A1s:" "$s" | awk '{print $4}' || true)
    fmax=$(grep -m1 "Maximum Frequency:" "$s" | sed 's/.*Maximum Frequency: *\([0-9.]*\).*/\1/' || true)
    printf '%-14s %8s %8s %8s %6s %10s\n' "$top" "${lut:-?}" "${ff:-?}" "${bram:-0}" "${dsp:-0}" "${fmax:-?}"
  done
} | tee "$OUT/summary.txt"
exit $FAILED
