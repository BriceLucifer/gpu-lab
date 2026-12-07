# NES-compatible game chip (work in progress)

Goal: an NES-compatible 2D game GPU (PPU) written in Verilog, with the 6502 CPU emulated in C++,
in the same Verilator + SDL setup as TinyGPU. It runs free homebrew ROMs, or ROMs dumped from
cartridges you own (check your local law). No ROMs are stored in this repository:
`../scripts/fetch_roms.sh` downloads the test ROM and two free homebrew games into `roms/`.

## Status

| Stage | What | Check | State |
|---|---|---|---|
| 1 | 6502 CPU in C++ (`cpu/cpu6502.h`) | nestest: all 8991 log lines match (registers + cycles), result 00 00 | done 2026-12-05 |
| 2 | PPU in Verilog (`ppu/ppu.v`): registers $2000-$2007, nametables, palette, scrolling (loopy v/t/x/w), background shifters | nestest menu renders | done 2026-12-05 |
| 3 | Sprites (8 per line, priority, sprite 0 hit), OAM DMA $4014, vblank NMI | Thwaite and Concentration Room play (title, menus, gameplay, mid-frame split) | done 2026-12-05 |
| 4 | Controller $4016 done. Next: more mappers (MMC1, UxROM, CNROM, MMC3) so larger games run; APU (sound); sprite evaluation spread over dots 65-256 like real hardware | | next |

## Build and play

    ./build.sh
    ./obj_dir/nes roms/homebrew/thwaite.nes          # window
    ./obj_dir/nes game.nes -headless 300 -shots 100 -input "60-64:8"   # frames as PPM, scripted buttons

Keys: arrows, X = A, Z = B, Enter = Start, Tab / right Shift = Select, Esc = quit.
Free test games in `roms/homebrew/` after `../scripts/fetch_roms.sh` (Thwaite and Concentration Room by
Damian Yerrick, GPL-3.0). Only mapper 0 (NROM) for now.

Bug found by testing: tiles from the 3rd column on were 1 pixel late (a black column at x=16),
because a tile loaded into the shifter on the same clock edge as a shift is not shifted on that
edge. Fix: load at dots 8, 16, ... (and 328, 336) instead of 9, 17, ...

## Run the CPU test

    cd tests
    c++ -std=c++17 -O2 -I../cpu nestest.cpp -o nestest
    ./nestest ../roms/nestest

`roms/nestest/` gets Kevin Horton's nestest (a CPU test ROM shared for emulator authors) and its
reference log from https://www.qmtpro.com/~nes/misc/ (via `../scripts/fetch_roms.sh`).

## Reading
- NESdev wiki, PPU: https://www.nesdev.org/wiki/PPU  (registers, rendering, scrolling)
- NESdev wiki, CPU: https://www.nesdev.org/wiki/CPU
