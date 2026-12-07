# TinyGPU v2 — Verilator + SDL simulation on macOS (with mods)

Written for this checkout (the upstream repo has no simulator for v2).
`sim.cpp` emulates the chips the real GPU is wired to: QSPI flash (model file),
QSPI PSRAM (frame buffers + depth buffer), VGA monitor, and a SNES gamepad.

Build:  ./build.sh            (needs: brew install verilator sdl2)
Run:    ./obj_dir/tinygpu_v2 [model.bin] [-d N] [-l N] [-headless N]

  model.bin    one of ../3Dmodels/*.bin (default: earth_960_tex.bin)
  -d N         memory read delay in SCK cycles (default 1; the design reads at a
               fixed cycle count, so 1 is required)
  -l N         ui_in[2:0] QSPI latency setting of the design (default 0)
  -headless N  no window: simulate N VGA frames, save every 10th as frame_XXX.ppm
  QSPI_DEBUG=N env var: log the first N QSPI transactions

Keys: arrows = D-pad (rotate model), Z / X = A / B (zoom), C / V = X / Y (rotate light),
      F = smooth / pixel scaling, P = screenshot (shot_NN.bmp), Q or Esc = quit.

Hardware mods in ../src (search for "MOD"):
  1. up to 2047 triangles (numtri 10 -> 11 bit, byte addresses 16 -> 17 bit)
  2. 16-color palette in the model file (flash byte 2 bit 1), 16-level flat shading
Models made for the mods: ../3Dmodels/torus_2000_*.bin, *_pal.bin, jupiter_960_*.bin
Palette tool: ../OBJconverter/palette_tool.py (run with `uv run`)

Step-by-step guide: ../../guide/index.html
