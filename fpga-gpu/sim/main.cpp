// main.cpp: host for gpu.v. The C++ side plays the CPU (scene, transform, lighting);
// the Verilog GPU does triangle setup, rasterisation, texturing, depth test and buffering.
//
//   ./obj_dir/fpga_gpu                 window: spinning Earth, arrows rotate, Z/X zoom
//   ./obj_dir/fpga_gpu -frames 60      headless: render 60 frames, save frame_NNN.ppm every 20
//
// Fast simulation: the GPU only runs the clocks it is busy. While it waits for vsync (SWAP),
// the host presents the finished frame and immediately gives it vsync, so idle clocks are
// skipped. stat_cycles tells how long the frame took on real hardware at 50 MHz.
#include <SDL.h>
#include <verilated.h>
#include "Vgpu.h"
#include "Vgpu_gpu.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static const int W = 320, H = 240;
static const double CLOCK_HZ = 50e6;

struct Vec { double x, y, z; };

int main(int argc, char **argv) {
    int frames_to_run = 0, every = 20;
    const char *tex_path = "assets/earth_tex.bin";
    int slices = 64, stacks = 32;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-frames") && i + 1 < argc) frames_to_run = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-every") && i + 1 < argc) every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-mesh") && i + 2 < argc) { slices = atoi(argv[++i]); stacks = atoi(argv[++i]); }
        else if (argv[i][0] != '+') tex_path = argv[i];
    }

    Verilated::commandArgs(argc, argv);
    auto *g = new Vgpu;
    auto tick = [&]() { g->clk = 1; g->eval(); g->clk = 0; g->eval(); };
    g->rst_n = 0; tick(); tick(); g->rst_n = 1;

    // ---------------------------------------------------------------- texture upload
    {
        FILE *f = fopen(tex_path, "rb");
        if (!f) { printf("cannot open %s\n", tex_path); return 1; }
        std::vector<uint8_t> t(512 + 65536);
        fread(t.data(), 1, t.size(), f); fclose(f);
        for (int i = 0; i < 256; i++) { g->pal_we = 1; g->pal_addr = i; g->pal_data = t[2 * i] | t[2 * i + 1] << 8; tick(); }
        g->pal_we = 0;
        for (int i = 0; i < 65536; i++) { g->tex_we = 1; g->tex_addr = i; g->tex_data = t[512 + i]; tick(); }
        g->tex_we = 0;
    }

    // ---------------------------------------------------------------- the globe mesh
    std::vector<Vec> pos; std::vector<double> tu, tv;
    for (int j = 0; j <= stacks; j++)
        for (int i = 0; i <= slices; i++) {
            double lat = M_PI / 2 - M_PI * j / stacks, lon = 2 * M_PI * i / slices;
            pos.push_back({cos(lat) * cos(lon), sin(lat), -cos(lat) * sin(lon)});
            tu.push_back((double)i / slices); tv.push_back((double)j / stacks);
        }
    struct Tri { int a, b, c; };
    std::vector<Tri> tris;
    auto at = [&](int i, int j) { return j * (slices + 1) + i; };
    for (int j = 0; j < stacks; j++)
        for (int i = 0; i < slices; i++) {
            // winding: positive screen area (y down) when the outside faces the camera
            if (j > 0) tris.push_back({at(i, j), at(i + 1, j), at(i, j + 1)});
            if (j < stacks - 1) tris.push_back({at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)});
        }
    printf("globe: %zu triangles, 256x256 texture with 256 colours\n", tris.size());

    // ---------------------------------------------------------------- window
    SDL_Window *win = nullptr; SDL_Renderer *ren = nullptr; SDL_Texture *stex = nullptr;
    if (!frames_to_run) {
        SDL_Init(SDL_INIT_VIDEO);
        win = SDL_CreateWindow("FPGA-class GPU", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W * 3, H * 3, 0);
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        SDL_RenderSetLogicalSize(ren, W, H);
        stex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, W, H);
    }

    // ---------------------------------------------------------------- command helpers
    auto send = [&](int op) {
        g->cmd_op = op; g->cmd_valid = 1;
        while (true) { bool ready = g->cmd_ready; tick(); if (ready) break; }   // accepted on this edge
        g->cmd_valid = 0;
    };

    double yaw = 0, pitch = 0.35, dist = 2.6;
    const Vec sun = {-0.6, 0.35, 0.72};
    uint64_t frame = 0, sim_cycles = 0;
    auto t0 = std::chrono::steady_clock::now();
    int shown = 0;
    bool quit = false;
    std::vector<uint16_t> pixels(W * H);
    std::vector<double> sx(pos.size()), sy(pos.size()), sz(pos.size()), sh(pos.size());

    while (!quit) {
        // ---- CPU: input
        if (win) {
            SDL_Event e;
            while (SDL_PollEvent(&e)) if (e.type == SDL_QUIT) quit = true;
            const Uint8 *k = SDL_GetKeyboardState(nullptr);
            if (k[SDL_SCANCODE_ESCAPE] || k[SDL_SCANCODE_Q]) quit = true;
            bool manual = k[SDL_SCANCODE_LEFT] || k[SDL_SCANCODE_RIGHT];
            if (k[SDL_SCANCODE_LEFT]) yaw -= 0.03;
            if (k[SDL_SCANCODE_RIGHT]) yaw += 0.03;
            if (k[SDL_SCANCODE_UP]) pitch = std::min(1.4, pitch + 0.03);
            if (k[SDL_SCANCODE_DOWN]) pitch = std::max(-1.4, pitch - 0.03);
            if (k[SDL_SCANCODE_Z]) dist = std::max(1.25, dist - 0.03);
            if (k[SDL_SCANCODE_X]) dist = std::min(8.0, dist + 0.03);
            if (!manual) yaw += 0.008;
        } else yaw += 0.03;

        // ---- CPU: transform + lighting per vertex
        double cy = cos(yaw), syw = sin(yaw), cp = cos(pitch), sp = sin(pitch);
        const double f = 1.0 / tan(30 * M_PI / 180), near = 0.1, far = 20;
        for (size_t i = 0; i < pos.size(); i++) {
            Vec p = pos[i];
            Vec r1 = {cy * p.x + syw * p.z, p.y, -syw * p.x + cy * p.z};           // yaw
            Vec r = {r1.x, cp * r1.y - sp * r1.z, sp * r1.y + cp * r1.z};         // pitch
            double vz = r.z - dist;                                               // camera at +dist
            double w = -vz;
            sx[i] = (W / 2.0 + f * r.x / w * (H / 2.0)) * 16;                    // 12.4 fixed point
            sy[i] = (H / 2.0 - f * r.y / w * (H / 2.0)) * 16;
            sz[i] = (1 / near - 1 / w) / (1 / near - 1 / far) * 65535;          // 1/w depth: affine on screen
            Vec n = r;                                                            // sphere normal = position
            double d = n.x * sun.x + n.y * sun.y + n.z * sun.z;
            sh[i] = 255 * std::min(1.0, 0.10 + 0.95 * std::max(0.0, d));
        }

        // ---- GPU commands: clear, triangles, swap
        uint64_t c0 = 0;
        g->clear_color = 0x0841;   // very dark blue
        send(1);
        for (auto &t : tris) {
            int v[3] = {t.a, t.b, t.c};
            int16_t X[3], Y[3]; uint16_t Z[3], U[3], V[3]; uint8_t S[3];
            for (int k = 0; k < 3; k++) {
                X[k] = (int16_t)std::max(-32000.0, std::min(32000.0, sx[v[k]]));
                Y[k] = (int16_t)std::max(-32000.0, std::min(32000.0, sy[v[k]]));
                Z[k] = (uint16_t)std::max(0.0, std::min(65535.0, sz[v[k]]));
                U[k] = (uint16_t)std::min(65535.0, tu[v[k]] * 65536);
                V[k] = (uint16_t)std::min(65535.0, tv[v[k]] * 65536);
                S[k] = (uint8_t)sh[v[k]];
            }
            g->x0 = X[0]; g->y0 = Y[0]; g->x1 = X[1]; g->y1 = Y[1]; g->x2 = X[2]; g->y2 = Y[2];
            g->z0 = Z[0]; g->z1 = Z[1]; g->z2 = Z[2];
            g->u0 = U[0]; g->u1 = U[1]; g->u2 = U[2]; g->v0 = V[0]; g->v1 = V[1]; g->v2 = V[2];
            g->s0 = S[0]; g->s1 = S[1]; g->s2 = S[2];
            g->tex_en = 1;
            send(0);
        }
        g->vsync = 1;                 // fast mode: vsync is "now"; the window paces to 60 Hz
        send(2);
        while (!g->cmd_ready) tick(); // finish the swap
        g->vsync = 0;
        (void)c0;
        frame++;

        // ---- show the front buffer
        auto &fbm = g->gpu->fb;
        int base = g->front * W * H;
        for (int i = 0; i < W * H; i++) pixels[i] = fbm[base + i];
        double gpu_fps = CLOCK_HZ / std::max<uint32_t>(1, g->stat_cycles);
        if (win) {
            SDL_UpdateTexture(stex, nullptr, pixels.data(), W * 2);
            SDL_RenderClear(ren); SDL_RenderCopy(ren, stex, nullptr, nullptr); SDL_RenderPresent(ren);
            shown++;
            double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (dt >= 1.0) {
                char title[200];
                snprintf(title, sizeof title, "FPGA-class GPU | on screen %.0f fps | GPU frame %u clocks = %.0f fps at 50 MHz | %u tris drawn, %u culled, %u px",
                         shown / dt, g->stat_cycles, gpu_fps, g->stat_tris, g->stat_culled, g->stat_pixels);
                SDL_SetWindowTitle(win, title);
                printf("%s\n", title); fflush(stdout);
                t0 = std::chrono::steady_clock::now(); shown = 0;
            }
        } else {
            if (frame % every == 0 || frame == (uint64_t)frames_to_run) {
                char name[64]; snprintf(name, sizeof name, "frame_%03llu.ppm", (unsigned long long)frame);
                FILE *pf = fopen(name, "wb"); fprintf(pf, "P6 %d %d 255\n", W, H);
                for (uint16_t c : pixels) { uint8_t rgb[3] = {uint8_t((c >> 11) << 3), uint8_t(((c >> 5) & 63) << 2), uint8_t((c & 31) << 3)}; fwrite(rgb, 1, 3, pf); }
                fclose(pf);
                printf("frame %llu: GPU %u clocks = %.0f fps at 50 MHz | tris %u drawn %u culled | %u pixels\n",
                       (unsigned long long)frame, g->stat_cycles, gpu_fps, g->stat_tris, g->stat_culled, g->stat_pixels);
            }
            if (frame >= (uint64_t)frames_to_run) quit = true;
        }
        (void)sim_cycles;
    }
    g->final();
    delete g;
    return 0;
}
