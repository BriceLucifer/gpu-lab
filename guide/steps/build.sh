#!/bin/sh
# Build one step of the guide:  ./build.sh step1.cpp   ->  ./obj_step1/sim
# Verilator turns the GPU's Verilog (SRC) into C++ and compiles it together with your .cpp.
set -e
cd "$(dirname "$0")"
SRC=../../tinygpu-v2/src
STEP=$(basename "$1" .cpp)
verilator -cc --exe --build -j 0 -O3 --x-assign fast --x-initial fast \
  -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-DECLFILENAME \
  -I$SRC --top-module tt_um_pongsagon_tinygpu_v2 \
  $SRC/*.v "$1" -o sim --Mdir obj_$STEP \
  -CFLAGS "-O2 -std=c++17 $(sdl2-config --cflags)" -LDFLAGS "$(sdl2-config --libs)"
echo "Built ./obj_$STEP/sim"
