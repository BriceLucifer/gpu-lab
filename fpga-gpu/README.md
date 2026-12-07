# FPGA-class GPU (stage 1)

A new triangle GPU in Verilog (`rtl/gpu.v`), designed for a mid-range FPGA (Artix-7 100T class,
~600 KB block RAM, DSPs, 50 MHz) instead of Tiny Tapeout's 8 pins.

- On-chip dual-port memories: 2 x 320x240 RGB565 framebuffers, 16-bit depth, 256x256 8-bit texture + 256-colour palette
- Hardware: triangle setup (edge functions, 1/area by a 33-step divider, attribute gradients),
  1 pixel per clock raster with a 3-stage pipeline (depth+texel read, palette, test+shade+write),
  Gouraud shading, bounding box clamped to the screen (off-screen triangles are safe), fast clear, vsync swap
- Host (`sim/main.cpp`) plays the CPU: transform, projection, per-vertex lighting (stage 2 moves this into hardware)

Build and run (from this folder):

    ./build.sh
    ./obj_dir/fpga_gpu              # arrows rotate, Z / X zoom, Esc quits
    ./obj_dir/fpga_gpu -frames 60   # headless, frame_NNN.ppm every 20 frames

Texture: `uv run tools/make_texture.py ../tinygpu-v2/3Dmodels/source/blue_marble_2048.jpg assets/earth_tex.bin`
(k-means 256 colours, mean error 2.5/255; NASA Blue Marble, public domain).

| Earth | TinyGPU v2 (optimised) | this GPU |
|---|---|---|
| triangles | 1368 | 3968 |
| frame rate on hardware | 9.7 fps | ~925 fps at 50 MHz (54k clocks per frame) |
| on screen in simulation | ~3 fps | 120 fps (the display's refresh limit) |
| colours | 64 | 65536 (RGB565) |
| lighting | none in textured mode | per-vertex, day/night terminator |

## Performance steps (every step: 30 frames compared pixel by pixel with the first version, all identical)

| step | clocks per frame | fps at 50 MHz |
|---|---|---|
| stage 1 | 212,614 | 235 |
| clear 8 pixels per clock (8 banks), radix-16 divider, cull in one clock | 115,118 | 434 |
| raster 4 pixels per clock (4 banks, lane i = pixel x+i) | 54,062 | 925 |

Where the remaining ~54k clocks go (estimate): clear 9.6k, culled triangles ~8.6k, setup of drawn
triangles ~17.5k, raster ~18k. Next big win: run setup of the next triangle while the current one rasterises.

Next (stage 2): vertex transform + lighting in hardware, perspective-correct texturing, skip empty
bounding-box pixels faster, stars / more scenes.
