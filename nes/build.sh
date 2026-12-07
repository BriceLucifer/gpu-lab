#!/bin/sh
# Build the NES board simulator: Verilog PPU + C++ 6502.  ->  ./obj_dir/nes
set -e
cd "$(dirname "$0")"
verilator -cc --exe --build -j 0 -O3 --x-assign fast --x-initial fast \
  -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-BLKSEQ -Wno-DECLFILENAME \
  --top-module ppu ppu/ppu.v sim/nes_sim.cpp -o nes \
  -CFLAGS "-O2 -std=c++17 -I$(pwd)/cpu $(sdl2-config --cflags)" -LDFLAGS "$(sdl2-config --libs)"
echo "Built ./obj_dir/nes"
