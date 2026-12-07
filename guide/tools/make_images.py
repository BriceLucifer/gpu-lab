# /// script
# requires-python = ">=3.9"
# dependencies = ["pillow"]
# ///
"""Re-create the screenshots and animations in guide/img from the simulators.

    make                                  # build the simulators first
    uv run guide/tools/make_images.py     # about a minute

Every image on the site comes from a simulator run, nothing is drawn by hand.
"""
import os
import pathlib
import subprocess
import tempfile

from PIL import Image

REPO = pathlib.Path(__file__).resolve().parents[2]
IMG = REPO / "guide" / "img"
TG = REPO / "tinygpu-v2" / "verilator_sim" / "obj_dir" / "tinygpu_v2"
MODELS = REPO / "tinygpu-v2" / "3Dmodels"


def run(cwd, args, env=None):
    cwd.mkdir(parents=True, exist_ok=True)
    subprocess.run([str(a) for a in args], cwd=cwd, check=True, stdout=subprocess.DEVNULL,
                   env={**os.environ, **(env or {})})


def png(src, name):
    Image.open(src).convert("RGB").save(IMG / name, optimize=True)
    print("wrote guide/img/" + name)


def gif(frames, name, ms):
    ims = [Image.open(f).convert("RGB") for f in frames]
    pal = [im.quantize(colors=255, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE) for im in ims]
    pal[0].save(IMG / name, save_all=True, append_images=pal[1:], duration=ms, loop=0, optimize=True, disposal=1)
    print(f"wrote guide/img/{name} ({len(ims)} frames, {(IMG / name).stat().st_size // 1024} KB)")


def main():
    with tempfile.TemporaryDirectory() as tmp:
        t = pathlib.Path(tmp)
        # TinyGPU v2: NASA Blue Marble globe, 36 rendered frames (one per buffer swap)
        run(t / "globe", [TG, MODELS / "globe_1368_bluemarble.bin", "-renders", 36])
        gif([t / "globe" / f"render_{i:03d}.ppm" for i in range(1, 37)], "globe.gif", 103)
        # TinyGPU v2 + C++ "CPU": the dodge game and the relief map
        run(t / "game", [TG, "-game", "-renders", 40])
        png(t / "game" / "render_030.ppm", "game.png")
        run(t / "map", [TG, "-map", "-renders", 40], env={"MAP_AUTOPAN": "1"})
        png(t / "map" / "render_015.ppm", "map.png")
        gif([t / "map" / f"render_{i:03d}.ppm" for i in range(2, 41)], "map.gif", 109)
        # FPGA-class GPU: textured Earth, a frame every 2
        run(t / "fpga", [REPO / "fpga-gpu" / "obj_dir" / "fpga_gpu", REPO / "fpga-gpu" / "assets" / "earth_tex.bin",
                         "-frames", 72, "-every", 2])
        gif([t / "fpga" / f"frame_{i:03d}.ppm" for i in range(2, 73, 2)], "fpga_earth.gif", 50)
        png(t / "fpga" / "frame_040.ppm", "fpga_earth.png")
        # NES: Verilog PPU + C++ 6502 playing two free homebrew games (ROMs from scripts/fetch_roms.sh)
        roms = REPO / "nes" / "roms" / "homebrew"
        run(t / "thwaite", [REPO / "nes" / "obj_dir" / "nes", roms / "thwaite.nes", "-headless", 450, "-shots", 50,
                            "-input", "60-64:8,160-164:8,260-264:8,300-340:128,340-380:16,380-420:1"])
        png(t / "thwaite" / "frame_100.ppm", "thwaite_title.png")
        png(t / "thwaite" / "frame_450.ppm", "thwaite_play.png")
        run(t / "croom", [REPO / "nes" / "obj_dir" / "nes", roms / "croom.nes", "-headless", 250, "-shots", 50,
                          "-input", "100-104:8,200-204:8"])
        png(t / "croom" / "frame_100.ppm", "croom_title.png")
        png(t / "croom" / "frame_250.ppm", "croom_play.png")


if __name__ == "__main__":
    main()
