# Changes to TinyGPU v2 in this repository

Upstream: https://github.com/pongsagon/tt_um_pongsagon_tinygpu_v2 by Matt Pongsagon Vichitvejpaisal
(Apache-2.0). This folder is a copy of that repository with the changes below. Upstream files keep
their own license headers. The demo GIFs in upstream `img/` are not copied; the README links to them
on GitHub.

## Hardware (`src/`)

All hardware changes are marked `MOD` in the source.

| File | Change |
|---|---|
| `project.v` | Triangle limit 1023 → 2047 (11-bit count, 17-bit byte addresses). Optional 16-colour palette in the model file (flash byte 2 bit 1), read into `pal[16]` by new FSM states 19–21. |
| `vsfs.v` | 2047 triangles. Palette mode: 16-level flat shading. Performance: early rejection of 4-pixel groups outside the triangle, no write-back when nothing changed, raster reordered to test before fetching colour and texels, uses `fastmpy` and `fastdiv`. |
| `dot4.v` | Uses `fastmpy` instead of `slowmpy`. |
| `fastmpy.v` (new) | Multiplier with the same ports and handshake as `slowmpy`, 4 bits per clock (22-bit: 24 → 8 clocks). |
| `fastdiv.v` (new) | Copy of Project F's `div.v` (MIT, header kept) doing two iterations per clock (radix-4), bit-exact with `div.v`. |

The performance changes keep the output identical: every frame was compared pixel by pixel with the
unmodified pipeline. On the real chip's timing, frame rate went from 9.47 to 15 fps (teapot) and
from 4.14 to 10 fps (textured earth).

## Simulation and tools (new)

| Path | What |
|---|---|
| `verilator_sim/` | Verilator + SDL2 simulator for v2: QSPI flash and PSRAM models, VGA, SNES pad from the keyboard, headless mode, profilers, `-game` (TinyGPU Dodge) and `-map` (relief map) demos. |
| `OBJconverter/palette_tool.py` | Adds a 16-colour palette to model files (shading ramps, adaptive texture palettes with dithering). Run with `uv run`. |
| `OBJconverter/make_globe.py` | Builds a textured globe model from an equirectangular image. |
| `3Dmodels/` | New models: `torus_2000_*`, `*_pal`, `jupiter_960_*`, `globe_1368_bluemarble`. `3Dmodels/source/` holds the NASA Blue Marble image (public domain) used for the globe. |
