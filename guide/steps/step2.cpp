// step2.cpp: step 1 + read the VGA pins every cycle and draw them in an SDL window.
#include <SDL.h>
#include <verilated.h>
#include "Vtt_um_pongsagon_tinygpu_v2.h"

#include <cstdint>
#include <cstdio>
#include <vector>

// The GPU draws a 320x240 image into the top-left corner of a 640x480 VGA frame.
static const int W = 320, H = 240;

int main(int argc, char **argv) {
    // ---- window: 3x bigger than the image, SDL scales it up for us
    if (SDL_Init(SDL_INIT_VIDEO) < 0) { printf("SDL init failed\n"); return 1; }
    SDL_Window *win = SDL_CreateWindow("TinyGPU v2 (step 2)", SDL_WINDOWPOS_CENTERED,
                                       SDL_WINDOWPOS_CENTERED, W * 3, H * 3, SDL_WINDOW_SHOWN);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
    SDL_RenderSetLogicalSize(ren, W, H);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, W, H);
    std::vector<uint32_t> fb(W * H, 0);   // our copy of the screen, 0x00RRGGBB per pixel

    // ---- the chip, same as step 1
    Verilated::commandArgs(argc, argv);
    auto *top = new Vtt_um_pongsagon_tinygpu_v2;
    top->ena = 1;
    top->ui_in = 0;
    top->uio_in = 0;
    top->rst_n = 0;
    for (int i = 0; i < 10; i++) { top->clk = 1; top->eval(); top->clk = 0; top->eval(); }
    top->rst_n = 1;

    // Our own copy of the beam position. src/vga.v resets x,y to 0 and steps them on
    // every rising edge, so counting the same way keeps us in sync without extra pins.
    int vx = 0, vy = 0;
    bool quit = false;

    while (!quit) {
        // ---- rising edge
        top->clk = 1; top->eval();
        if (++vx == 800) { vx = 0; if (++vy == 525) vy = 0; }   // 800 clocks per line, 525 lines

        // uo_out = {HS, B0, G0, R0, VS, B1, G1, R1}: 2 bits per color, high bit in the low nibble
        uint8_t u = top->uo_out;
        if (vx < W && vy < H) {
            int r = ((u >> 0) & 1) << 1 | ((u >> 4) & 1);
            int g = ((u >> 1) & 1) << 1 | ((u >> 5) & 1);
            int b = ((u >> 2) & 1) << 1 | ((u >> 6) & 1);
            fb[vy * W + vx] = (r * 85) << 16 | (g * 85) << 8 | (b * 85);   // 0..3 -> 0..255
        }

        // ---- falling edge
        top->clk = 0; top->eval();

        // ---- once per frame, when the beam has just left the image: show it
        if (vx == 0 && vy == H) {
            SDL_UpdateTexture(tex, nullptr, fb.data(), W * 4);
            SDL_RenderClear(ren);
            SDL_RenderCopy(ren, tex, nullptr, nullptr);
            SDL_RenderPresent(ren);
            SDL_Event e;
            while (SDL_PollEvent(&e)) if (e.type == SDL_QUIT) quit = true;
            const Uint8 *k = SDL_GetKeyboardState(nullptr);
            if (k[SDL_SCANCODE_Q] || k[SDL_SCANCODE_ESCAPE]) quit = true;
        }
    }

    top->final();
    delete top;
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
