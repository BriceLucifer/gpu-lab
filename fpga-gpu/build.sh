#!/bin/sh
# Build the FPGA-class GPU simulator  ->  ./obj_dir/fpga_gpu   (run it from this folder)
set -e
cd "$(dirname "$0")"
verilator -cc --exe --build -j 0 -O3 --x-assign fast --x-initial fast \
  -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-BLKSEQ -Wno-DECLFILENAME -Wno-UNOPTPUBLIC \
  --top-module gpu rtl/gpu.v sim/main.cpp -o fpga_gpu \
  -CFLAGS "-O2 -std=c++17 $(sdl2-config --cflags)" -LDFLAGS "$(sdl2-config --libs)"
echo "Built ./obj_dir/fpga_gpu"
