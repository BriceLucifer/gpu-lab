# linear-gpu-lab

**English** · [中文](README.zh-CN.md) · **Guide: <https://bricelucifer.github.io/gpu-lab/>** (Chinese, English, or side by side)

<img src="guide/img/globe.gif" width="320" alt="TinyGPU v2 rendering NASA's Blue Marble in simulation"> <img src="guide/img/fpga_earth.gif" width="320" alt="the FPGA-class GPU rendering a lit, textured Earth">

A hands-on GPU hardware lab. It starts from a 3D GPU that was really manufactured, Matt Pongsagon's
[TinyGPU v2](https://github.com/pongsagon/tt_um_pongsagon_tinygpu_v2) (a Tiny Tapeout chip: 24 pins,
25 MHz, about 240,000 transistors), runs its Verilog clock by clock on a laptop with Verilator, and
then goes further: understand it, modify it, speed it up, and design new chips from a blank page.
All hardware is Verilog; everything around it (CPU, memory chips, monitor, gamepad) is C++.

| Chapter | What you do | Highlights |
|---|---|---|
| [1 · How the GPU works](https://bricelucifer.github.io/gpu-lab/gpu.html) | Take TinyGPU v2 apart module by module | Pin budget, memory map, bus time sharing, fixed point, edge functions, every tradeoff; interactive bus map and rasteriser |
| [2 · Write the emulator](https://bricelucifer.github.io/gpu-lab/emulator.html) | Build the simulator yourself in 6 steps | ~300 lines of C++, a real QSPI timing bug, a verifiable checkpoint per step |
| [3 · Modify and optimise](https://bricelucifer.github.io/gpu-lab/optimize.html) | Change the Verilog | 2047 triangles (was 1023), programmable palette, 1.5–2.4× faster with every frame pixel-identical, a game and a 3D map |
| [4 · Design your own GPU](https://bricelucifer.github.io/gpu-lab/fpga-gpu.html) | An FPGA-class GPU from scratch | On-chip dual-port memory, 4 pixels per clock, Gouraud shading, ~925 fps for a 3,968-triangle Earth at 50 MHz |
| [5 · The NES game chip](https://bricelucifer.github.io/gpu-lab/nes.html) | A GPU with no frame buffer | Verilog PPU + cycle-counted C++ 6502 (all 8,991 nestest lines), plays free homebrew games |
| [6 · Reading and exercises](https://bricelucifer.github.io/gpu-lab/learn.html) | Keep going | Reading list, study order, 11 graded exercises, cheat sheet |

## Quick start (macOS)

```sh
brew install verilator sdl2 uv
make          # build every simulator
make test     # download the test ROMs, run every check
```

Run:

```sh
cd tinygpu-v2/verilator_sim && ./obj_dir/tinygpu_v2 ../3Dmodels/globe_1368_bluemarble.bin   # TinyGPU globe
cd tinygpu-v2/verilator_sim && ./obj_dir/tinygpu_v2 -game                                  # 3D dodge game
cd tinygpu-v2/verilator_sim && ./obj_dir/tinygpu_v2 -map                                   # 3D relief map
cd nes && ./obj_dir/nes roms/homebrew/thwaite.nes                                          # NES game
cd fpga-gpu && ./obj_dir/fpga_gpu                                                          # FPGA-class GPU
```

Each folder's README lists its keys and options. Linux with your distribution's `verilator` (5.x),
`libsdl2-dev` and `uv` should work too, but is untested.

## Tests

`make test` builds everything, downloads the ROMs (`scripts/fetch_roms.sh`, SHA-256 checked) and runs
[`tests/run_tests.sh`](tests/run_tests.sh):

- exact numbers: TinyGPU's flash reads (10913 = 1 + 992 × 11), tutorial step 1's line count, all 8,991
  nestest log lines, the FPGA GPU's triangle statistics
- tutorial step 6 must render frames **byte-identical** to the full simulator
- other frames are compared with SHA-256 hashes in [`tests/golden.txt`](tests/golden.txt)
- the guide pages must match their sources and the code they quote

Frame hashes were recorded on macOS arm64. The hardware simulation is integer-exact, but the hosts
of the FPGA GPU and some demos use floating point, so another compiler or CPU may change those frames
slightly. After a change you have verified, `make golden` re-records them.

## Repository layout

```
linear-gpu-lab/
├── tinygpu-v2/        TinyGPU v2 (upstream + mods marked MOD, see MODIFICATIONS.md)
│   ├── src/           Verilog
│   ├── verilator_sim/ simulator, game and map demos
│   ├── OBJconverter/  model converter, palette tool, globe builder
│   └── 3Dmodels/      model files (flash images)
├── guide/             the website: src/ (sources), build.py, assets/, img/, steps/ (tutorial code)
├── fpga-gpu/          rtl/ sim/ tools/ assets/
├── nes/               cpu/ ppu/ sim/ tests/ (roms/ is downloaded)
├── scripts/           fetch_roms.sh
├── tests/             run_tests.sh, golden.txt
├── Makefile
├── LICENSE            Apache-2.0
└── NOTICE             third-party work and licences
```

The guide is generated: edit `guide/src/*.html`, then `make site` (Python 3, standard library only).
Code excerpts on the site are read from the repository at build time, so they cannot go stale.
`uv run guide/tools/make_images.py` regenerates every screenshot from the simulators.

## Status and limits

- All results come from Verilator simulation; nothing has been synthesised or run on an FPGA yet.
  The FPGA GPU's 50 MHz is a design target, not a measurement.
- TinyGPU v2 hangs when part of a model leaves the screen (a known upstream limitation; the guide
  explains why).
- NES: mapper 0 (NROM) only, no sound yet.

## Licence

This repository's own code and documentation are [Apache-2.0](LICENSE). TinyGPU v2 is by Matt
Pongsagon Vichitvejpaisal (Apache-2.0); a few files carry their own licences (`slowmpy.v` GPL-3.0,
`div.v` MIT), see [NOTICE](NOTICE). NASA Blue Marble imagery is public domain. No game ROMs are
included.

## Thanks

- Matt Pongsagon Vichitvejpaisal: TinyGPU v1 / v2 / v3
- Will Green (Project F), Dan Gisselquist (ZipCPU), Michael Bell, Pat Deegan: modules used by TinyGPU
- Kevin Horton: nestest; Damian Yerrick: Thwaite, Concentration Room
- NASA Goddard Space Flight Center: Blue Marble
- The NESdev Wiki community: PPU and CPU documentation
