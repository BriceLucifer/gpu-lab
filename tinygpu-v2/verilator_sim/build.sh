#!/bin/sh
# Build the TinyGPU v2 Verilator simulation. Run from this folder.
set -e
cd "$(dirname "$0")"
verilator -cc --exe --build -j 0 -O3 --x-assign fast --x-initial fast \
  -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-DECLFILENAME \
  -I../src --top-module tt_um_pongsagon_tinygpu_v2 \
  ../src/*.v sim.cpp -o tinygpu_v2 \
  -CFLAGS "-O2 -std=c++17 $(sdl2-config --cflags)" -LDFLAGS "$(sdl2-config --libs)"
echo "Built ./obj_dir/tinygpu_v2"
