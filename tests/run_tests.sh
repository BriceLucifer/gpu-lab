#!/bin/sh
# Run every project's checkpoint. Output checks are exact strings; image checks compare the SHA-256
# of a rendered frame with tests/golden.txt.  --update re-records the image hashes.
#
# Note: the image hashes were recorded on macOS arm64 (Apple clang). The hardware simulations are
# integer-exact, but the hosts of fpga-gpu and the map/game demos use floating point, so a different
# compiler or CPU can change those frames slightly.
cd "$(dirname "$0")/.."
ROOT=$(pwd)
OUT=$ROOT/tests/out
GOLDEN=$ROOT/tests/golden.txt
UPDATE=0; [ "$1" = "--update" ] && UPDATE=1 && : > "$GOLDEN.new"
rm -rf "$OUT"; mkdir -p "$OUT"
pass=0; fail=0

ok()   { echo "PASS  $1"; pass=$((pass + 1)); }
bad()  { echo "FAIL  $1: $2"; fail=$((fail + 1)); }
expect() {   # name  log  text
    if grep -qF "$3" "$2"; then ok "$1"; else bad "$1" "expected '$3' in $2"; fi
}
image() {    # name  file
    h=$(shasum -a 256 "$2" 2>/dev/null | cut -d' ' -f1)
    [ -z "$h" ] && { bad "$1" "no image $2"; return; }
    if [ $UPDATE = 1 ]; then echo "$1 $h" >> "$GOLDEN.new"; ok "$1 (recorded)"; return; fi
    want=$(grep "^$1 " "$GOLDEN" | cut -d' ' -f2)
    if [ "$h" = "$want" ]; then ok "$1"; else bad "$1" "image hash $h, expected $want"; fi
}
run() {      # dir  command...  (runs in tests/out/<dir>, log in run.log)
    d=$OUT/$1; shift; mkdir -p "$d"; (cd "$d" && "$@" > run.log 2>&1)
}

# the guide pages must match their sources and the code they quote (python3 guide/build.py)
if python3 guide/build.py --check > "$OUT/guide-pages.log" 2>&1; then ok "guide pages up to date"
else bad guide-pages "$(cat "$OUT/guide-pages.log")"; fi

TG=$ROOT/tinygpu-v2
run tinygpu-teapot $TG/verilator_sim/obj_dir/tinygpu_v2 $TG/3Dmodels/teapot_992_cyan.bin -headless 30
expect tinygpu-teapot-flash $OUT/tinygpu-teapot/run.log "frame 30 saved | flash txn 10913"
image  tinygpu-teapot $OUT/tinygpu-teapot/frame_030.ppm

run tinygpu-globe $TG/verilator_sim/obj_dir/tinygpu_v2 $TG/3Dmodels/globe_1368_bluemarble.bin -renders 6
image  tinygpu-globe $OUT/tinygpu-globe/render_006.ppm

run guide-step1 $ROOT/guide/steps/obj_step1/sim
expect guide-step1 $OUT/guide-step1/run.log "2000000 cycles -> 2500 lines, 4 frames"

run guide-step6 $ROOT/guide/steps/obj_step6/sim $TG/3Dmodels/teapot_992_cyan.bin -headless 30
if cmp -s $OUT/guide-step6/frame_030.ppm $OUT/tinygpu-teapot/frame_030.ppm; then ok "guide-step6 == full simulator"
else bad guide-step6 "frame differs from verilator_sim"; fi

run nes-cpu $ROOT/nes/tests/nestest $ROOT/nes/roms/nestest
expect nes-cpu $OUT/nes-cpu/run.log "all 8991 log lines match"

run nes-ppu $ROOT/nes/obj_dir/nes $ROOT/nes/roms/nestest/nestest.nes -headless 60
image  nes-ppu-nestest $OUT/nes-ppu/frame_060.ppm

run nes-thwaite $ROOT/nes/obj_dir/nes $ROOT/nes/roms/homebrew/thwaite.nes -headless 600 -shots 600 \
    -input "60-64:8,160-164:8,260-264:8,300-340:128,340-380:16,380-420:1,450-470:64,470-520:1"
image  nes-thwaite $OUT/nes-thwaite/frame_600.ppm

run fpga-gpu $ROOT/fpga-gpu/obj_dir/fpga_gpu $ROOT/fpga-gpu/assets/earth_tex.bin -frames 30 -every 30
expect fpga-gpu-stats $OUT/fpga-gpu/run.log "tris 1097 drawn 2871 culled"
image  fpga-gpu $OUT/fpga-gpu/frame_030.ppm

[ $UPDATE = 1 ] && mv "$GOLDEN.new" "$GOLDEN" && echo "recorded $GOLDEN"
echo "$pass passed, $fail failed"
[ $fail = 0 ]
