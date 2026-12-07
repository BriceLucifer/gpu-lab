// Verilator + SDL2 simulation harness for TinyGPU v2 (tt_um_pongsagon_tinygpu_v2).
//
// The real chip talks to external parts through its pins. This file emulates them:
//   - QSPI PMOD: a flash chip holding the 3D model (.bin) and a PSRAM chip used as
//     the frame buffers + depth buffer.     (uio pins)
//   - TinyVGA PMOD: 2-bit-per-channel VGA, drawn into an SDL window.   (uo_out)
//   - Gamepad PMOD: SNES pad, driven from the keyboard.                 (ui_in[6:4])
//
// Pin map (from src/project.v):
//   uio[0] flash CS#   uio[1] IO0   uio[2] IO1   uio[3] SCK
//   uio[4] IO2         uio[5] IO3   uio[6] RAM A CS#   uio[7] RAM B CS#
//   uo_out = {HS, B0, G0, R0, VS, B1, G1, R1}
//   ui_in[2:0] QSPI read latency, ui_in[4] pad latch, ui_in[5] pad clk, ui_in[6] pad data
//
// SPI timing: the design outputs SCK = !clk, so SCK rises on the clk falling edge.
// Memories sample IO on SCK rising and drive read data on SCK falling.

#include <SDL.h>
#include <verilated.h>
#include "Vtt_um_pongsagon_tinygpu_v2.h"
#ifdef VSFS_PROF   // build with -DVSFS_PROF and --public-flat-rw: histogram of the render FSM state per clock
#include "Vtt_um_pongsagon_tinygpu_v2___024root.h"
static uint64_t st_hist[256], st_wait[256];
#endif

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "game.h"
#include "map.h"    // -map: fly over a 3D relief map   // -game: a small game whose "CPU" is C++ and whose GPU is TinyGPU v2

// ---------------------------------------------------------------- QSPI devices
struct QspiDevice {
    enum Phase { CMD, ADDR, DUMMY, DATA_OUT, DATA_IN, IGNORE };
    std::vector<uint8_t> mem;
    bool is_ram;
    bool qpi = false;  // RAM only: after 0x35 the command is sent 4 bits per clock
    Phase phase = CMD;
    int count = 0;
    uint32_t cmd = 0, addr = 0;
    int dummy = 0;
    uint64_t nib = 0;      // nibble index inside the current data phase
    uint64_t falls = 0;    // SCK falling edges seen in DATA_OUT
    int delay = 1;         // extra SCK cycles before read data appears (models chip + pad delay)
    uint8_t out = 0;       // nibble being driven onto IO[3:0]
    bool driving = false;

    QspiDevice(size_t size, bool ram) : mem(size, 0), is_ram(ram) {}

    void select() {
        phase = CMD; count = 0; cmd = 0; addr = 0; nib = 0; falls = 0; driving = false;
    }
    uint64_t n_txn = 0, n_rd = 0, n_wr = 0;
    // TINYGPU_PROFILE=1: SCK clocks spent per kind of RAM access (see print_profile)
    static inline bool prof = getenv("TINYGPU_PROFILE") != nullptr;
    uint64_t txn_clk = 0;                 // SCK clocks in the current transaction
    // render detection: the line-0 display read switches between front buffer 0 and 38400 on every swap
    long last_base = -1;
    bool swapped = false;
    uint64_t pclk[10] = {0}, pcnt[10] = {0};
    static inline const char *pname[10] = {"display read (front)", "clear back buffer", "clear Z buffer",
        "Z read", "Z write", "color read (back)", "color write (back)", "triangle read", "texel read", "other"};
    int classify() const {
        bool rd = cmd == 0x0B, wr = cmd == 0x02;
        uint64_t len = nib;
        // texture and triangles both live above 153600: a texel read is 2 nibbles, a triangle 44 or 56
        if (addr >= 153600) return rd ? (len < 16 ? 8 : 7) : 9;
        if (addr >= 76800) { if (wr && len > 100000) return 2; return rd ? 3 : 4; }
        if (rd && len >= 300) return 0;
        if (wr && len >= 300) return 1;
        return rd ? 5 : 6;
    }
    static inline int dbg = getenv("QSPI_DEBUG") ? atoi(getenv("QSPI_DEBUG")) : 0;
    void deselect() {
        n_txn++;
        if (is_ram && qpi && cmd == 0x0B && nib >= 300 && (addr == 0 || addr == 38400)) {
            if (last_base >= 0 && (long)addr != last_base) swapped = true;
            last_base = addr;
        }
        if (prof && is_ram && qpi && (cmd == 0x0B || cmd == 0x02)) { int c = classify(); pclk[c] += txn_clk; pcnt[c]++; }
        txn_clk = 0;
        if (phase == DATA_OUT) n_rd += nib / 2;
        if (phase == DATA_IN) n_wr += nib / 2;
        if (dbg > 0) {
            dbg--;
            fprintf(stderr, "%s cmd=%02x addr=%06x phase=%d nibbles=%llu qpi=%d\n", is_ram ? "RAM  " : "FLASH",
                    cmd, addr, phase, (unsigned long long)nib, qpi);
        }
        if (is_ram && phase == CMD && !qpi && count == 8 && cmd == 0x35) qpi = true;
        driving = false;
        phase = IGNORE;
    }
    // SCK rising edge: sample IO
    void rise(uint8_t io /*4 bits*/) {
        txn_clk++;
        switch (phase) {
        case CMD:
            if (is_ram && qpi) {
                cmd = (cmd << 4) | io; count++;
                if (count == 2) {
                    if (cmd == 0x0B) { phase = ADDR; dummy = 4; }
                    else if (cmd == 0x02) { phase = ADDR; dummy = 0; }
                    else { phase = IGNORE; fprintf(stderr, "RAM: unknown QPI cmd %02x\n", cmd); }
                    count = 0;
                }
            } else {
                cmd = (cmd << 1) | (io & 1); count++;
                if (count == 8) {
                    if (!is_ram && cmd == 0xEB) { phase = ADDR; dummy = 6; count = 0; }
                    else if (is_ram && cmd == 0x35) { /* wait for CS# high */ }
                    else { phase = IGNORE; fprintf(stderr, "%s: unknown cmd %02x\n", is_ram ? "RAM" : "FLASH", cmd); }
                }
            }
            break;
        case ADDR:
            addr = (addr << 4) | io; count++;
            if (count == 6) {
                count = 0; nib = 0;
                if (dummy > 0) phase = DUMMY;
                else phase = (is_ram && cmd == 0x02) ? DATA_IN : DATA_OUT;
            }
            break;
        case DUMMY:
            if (++count == dummy) { phase = DATA_OUT; count = 0; }
            break;
        case DATA_IN: {
            uint8_t &b = mem[(addr + nib / 2) % mem.size()];
            if ((nib & 1) == 0) b = (b & 0x0F) | (io << 4);
            else b = (b & 0xF0) | io;
            nib++;
            break;
        }
        default: break;
        }
    }
    // SCK falling edge: drive read data
    void fall() {
        if (phase != DATA_OUT) return;
        if (falls++ < (uint64_t)delay) { out = 0; driving = true; return; }
        uint8_t b = mem[(addr + nib / 2) % mem.size()];
        out = (nib & 1) ? (b & 0x0F) : (b >> 4);
        driving = true;
        nib++;
    }
};

// ---------------------------------------------------------------- main
static const int W = 320, H = 240;  // the design draws a 320x240 image into the top-left of 640x480

int main(int argc, char **argv) {
    const char *model = "../3Dmodels/earth_960_tex.bin";
    int latency = 0;
    int headless = 0;   // -headless N: no window, run N VGA frames, save frames as PPM
    int mem_delay = 1;  // -d N: memory read delay in SCK cycles
    bool game_mode = false;  // -game: play TinyGPU Dodge
    bool map_mode = false;   // -map: fly over a relief map
    int render_dump = 0; // -renders N: headless, save each finished GPU frame as render_NNN.ppm, stop after N
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-l") && i + 1 < argc) latency = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-d") && i + 1 < argc) mem_delay = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-headless") && i + 1 < argc) headless = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-game")) game_mode = true;
        else if (!strcmp(argv[i], "-map")) map_mode = true;
        else if (!strcmp(argv[i], "-renders") && i + 1 < argc) { render_dump = atoi(argv[++i]); headless = 1 << 30; }
        else if (argv[i][0] != '+') model = argv[i];
    }

    QspiDevice flash(16 << 20, false), ram(8 << 20, true);
    flash.delay = ram.delay = mem_delay;
    Game game;
    size_t n;
    MapDemo *mapd = map_mode ? new MapDemo : nullptr;
    if (map_mode) {                        // the flash gets the first map window
        auto img = mapd->flash_image();
        std::copy(img.begin(), img.end(), flash.mem.begin());
        n = img.size();
        model = "(relief map)";
    } else if (game_mode) {                // the flash gets the game's empty scene
        auto img = Game::flash_image();
        std::copy(img.begin(), img.end(), flash.mem.begin());
        n = img.size();
        model = "(game scene)";
    } else {
        FILE *f = fopen(model, "rb");
        if (!f) { fprintf(stderr, "cannot open model %s\n", model); return 1; }
        n = fread(flash.mem.data(), 1, flash.mem.size(), f);
        fclose(f);
    }
    printf("Loaded %s (%zu bytes, %d triangles, %s%s)\n", model, n,
           flash.mem[1] << 8 | flash.mem[0], (flash.mem[2] & 1) ? "textured" : "flat",
           (flash.mem[2] & 2) ? ", 16-color palette" : "");

    SDL_Window *win = nullptr; SDL_Renderer *ren = nullptr; SDL_Texture *tex = nullptr;
    if (!headless) {
        if (SDL_Init(SDL_INIT_VIDEO) < 0) { printf("SDL init failed\n"); return 1; }
        win = SDL_CreateWindow("TinyGPU v2 (Verilator)", SDL_WINDOWPOS_CENTERED,
                               SDL_WINDOWPOS_CENTERED, W * 3, H * 3, SDL_WINDOW_SHOWN);
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
        SDL_RenderSetLogicalSize(ren, W, H);
        tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, W, H);
    }
    std::vector<uint32_t> fb(W * H, 0);
    bool smooth = false;          // F: nearest-neighbour (pixel art) <-> linear filtering
    bool prev_f = false, prev_p = false;
    int shots = 0;

    Verilated::commandArgs(argc, argv);
    auto *top = new Vtt_um_pongsagon_tinygpu_v2;
    top->ena = 1;
    top->ui_in = latency & 7;
    top->uio_in = 0;
    top->rst_n = 0;
    for (int i = 0; i < 10; i++) { top->clk = 1; top->eval(); top->clk = 0; top->eval(); }
    top->rst_n = 1;

    // VGA counters mirroring src/vga.v (both reset to 0 and step on every clk rising edge)
    int vx = 0, vy = 0;
    bool prev_sck = false, prev_fcs = true, prev_rcs = true;

    // gamepad bit-banging state
    uint16_t pad_bits = 0;
    uint16_t game_pad = game_mode ? game.camera_pad() : map_mode ? mapd->camera_pad() : 0;   // game mode: the GPU's pad only sets up the camera
    static Uint8 no_keys[SDL_NUM_SCANCODES] = {0};
    int pad_step = -1;  // -1 idle
    const int PAD_HOLD = 4;

    uint64_t cycles = 0, frames = 0, last_frames = 0, renders = 0, last_render_frame = 0;
    auto t0 = std::chrono::steady_clock::now();
    bool quit = false;

    auto handle_pins = [&]() {
        uint8_t o = top->uio_out;
        bool fcs = o & 0x01, rcs = o & 0x40, sck = o & 0x08;
        if (prev_fcs && !fcs) flash.select();
        if (!prev_fcs && fcs) flash.deselect();
        if (prev_rcs && !rcs) ram.select();
        if (!prev_rcs && rcs) ram.deselect();
        uint8_t io = ((o >> 1) & 3) | (((o >> 4) & 3) << 2);
        if (!prev_sck && sck) {
            if (!fcs) flash.rise(io);
            if (!rcs) ram.rise(io);
        } else if (prev_sck && !sck) {
            if (!fcs) flash.fall();
            if (!rcs) ram.fall();
        }
        prev_sck = sck; prev_fcs = fcs; prev_rcs = rcs;
        uint8_t din = 0;
        if (!fcs && flash.driving) din = flash.out;
        else if (!rcs && ram.driving) din = ram.out;
        top->uio_in = (o & ~0x36) | ((din & 3) << 1) | (((din >> 2) & 3) << 4);
    };

    while (!quit && !Verilated::gotFinish()) {
        // ---- rising edge
        top->clk = 1; top->eval();
        handle_pins();
        if (++vx == 800) { vx = 0; if (++vy == 525) vy = 0; }

        uint8_t u = top->uo_out;
        if (vx < W && vy < H) {
            int r = ((u >> 0) & 1) << 1 | ((u >> 4) & 1);
            int g = ((u >> 1) & 1) << 1 | ((u >> 5) & 1);
            int b = ((u >> 2) & 1) << 1 | ((u >> 6) & 1);
            fb[vy * W + vx] = (r * 85) << 16 | (g * 85) << 8 | (b * 85);
        }

        // ---- gamepad: shift 12 bits {b,y,select,start,up,down,left,right,a,x,l,r} then latch
        if (pad_step >= 0) {
            int bit = pad_step / (2 * PAD_HOLD), sub = pad_step % (2 * PAD_HOLD);
            uint8_t ui = latency & 7;
            if (bit < 12) {
                int d = (pad_bits >> (11 - bit)) & 1;
                ui |= d << 6;
                if (sub >= PAD_HOLD) ui |= 1 << 5;          // pad clk high: sampled on rise
            } else if (bit == 12) {
                if (sub < PAD_HOLD) ui |= 1 << 4;            // latch pulse
            }
            top->ui_in = ui;
            if (++pad_step > 13 * 2 * PAD_HOLD) pad_step = -1;
        }

#ifdef VSFS_PROF
        {
            auto *r = top->rootp;
            int st = r->tt_um_pongsagon_tinygpu_v2__DOT___vsfs__DOT__fsm_state;
            st_hist[st]++;
            if (!r->tt_um_pongsagon_tinygpu_v2__DOT__ram_notbusy) st_wait[st]++;
        }
#endif
        // ---- falling edge
        top->clk = 0; top->eval();
        handle_pins();
        cycles++;

        // ---- once per VGA frame: show it and read the keyboard
        if (vx == 0 && vy == H) {
            frames++;
            if (ram.swapped) {
                ram.swapped = false;
                renders++;
                last_render_frame = frames;
                if (map_mode) {                // CPU side: move, then rewrite texture + mesh
                    mapd->update(headless ? no_keys : SDL_GetKeyboardState(nullptr));
                    mapd->draw(ram.mem);
                    game_pad = mapd->camera_pad();
                    mapd->title(win);
                }
                if (game_mode) {               // CPU side: one game tick per GPU frame
                    game.update(headless ? no_keys : SDL_GetKeyboardState(nullptr));
                    game.draw(ram.mem);
                    game_pad = game.camera_pad();
                    game.title(win);
                }
                if (render_dump) {
                    char name[64]; snprintf(name, sizeof name, "render_%03llu.ppm", (unsigned long long)renders);
                    FILE *pf = fopen(name, "wb");
                    fprintf(pf, "P6 %d %d 255\n", W, H);
                    for (uint32_t px : fb) { uint8_t c[3] = {uint8_t(px >> 16), uint8_t(px >> 8), uint8_t(px)}; fwrite(c, 1, 3, pf); }
                    fclose(pf);
                    if (renders >= (uint64_t)render_dump) {
                        printf("%llu renders in %llu VGA frames = %.2f fps on the real chip\n", (unsigned long long)renders,
                               (unsigned long long)frames, 60.0 * renders / frames);
                        quit = true;
                    }
                }
            }
            if (headless) {
                if (frames % 10 == 0 || frames == (uint64_t)headless) {
                    char name[64]; snprintf(name, sizeof name, "frame_%03llu.ppm", (unsigned long long)frames);
                    FILE *pf = fopen(name, "wb");
                    fprintf(pf, "P6 %d %d 255\n", W, H);
                    for (uint32_t px : fb) { uint8_t c[3] = {uint8_t(px >> 16), uint8_t(px >> 8), uint8_t(px)}; fwrite(c, 1, 3, pf); }
                    fclose(pf);
                    printf("frame %llu saved | flash txn %llu rd %llu | ram txn %llu rd %llu wr %llu\n", (unsigned long long)frames,
                           (unsigned long long)flash.n_txn, (unsigned long long)flash.n_rd,
                           (unsigned long long)ram.n_txn, (unsigned long long)ram.n_rd, (unsigned long long)ram.n_wr); fflush(stdout);
                }
                if (frames >= (uint64_t)headless) quit = true;
                // stall guard: TinyGPU v2 freezes when a triangle leaves the screen
                if (render_dump && frames - last_render_frame > 300) {
                    printf("GPU stalled: no new frame for 300 VGA frames (after %llu renders)\n", (unsigned long long)renders);
                    quit = true;
                }
                if (game_mode || map_mode) { pad_bits = game_pad; pad_step = 0; }
                continue;
            }
            SDL_UpdateTexture(tex, nullptr, fb.data(), W * 4);
            SDL_RenderClear(ren);
            SDL_RenderCopy(ren, tex, nullptr, nullptr);
            SDL_RenderPresent(ren);

            SDL_Event e;
            while (SDL_PollEvent(&e)) if (e.type == SDL_QUIT) quit = true;
            const Uint8 *k = SDL_GetKeyboardState(nullptr);
            if (k[SDL_SCANCODE_Q] || k[SDL_SCANCODE_ESCAPE]) quit = true;
            // F toggles smoothing (only how the window scales 320x240 up; the GPU output is unchanged)
            if (k[SDL_SCANCODE_F] && !prev_f) {
                smooth = !smooth;
                SDL_SetTextureScaleMode(tex, smooth ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);
                SDL_SetWindowTitle(win, smooth ? "TinyGPU v2 (Verilator) - smooth" : "TinyGPU v2 (Verilator)");
            }
            prev_f = k[SDL_SCANCODE_F];
            // P saves the current frame at the GPU's real resolution
            if (k[SDL_SCANCODE_P] && !prev_p) {
                SDL_Surface *shot = SDL_CreateRGBSurfaceWithFormatFrom(fb.data(), W, H, 32, W * 4, SDL_PIXELFORMAT_RGB888);
                char name[64]; snprintf(name, sizeof name, "shot_%02d.bmp", shots++);
                SDL_SaveBMP(shot, name);
                SDL_FreeSurface(shot);
                printf("saved %s\n", name); fflush(stdout);
            }
            prev_p = k[SDL_SCANCODE_P];
            int up = k[SDL_SCANCODE_UP], down = k[SDL_SCANCODE_DOWN];
            int left = k[SDL_SCANCODE_LEFT], right = k[SDL_SCANCODE_RIGHT];
            int a = k[SDL_SCANCODE_Z], bb = k[SDL_SCANCODE_X];
            int x = k[SDL_SCANCODE_C], y = k[SDL_SCANCODE_V];
            pad_bits = bb << 11 | y << 10 | up << 7 | down << 6 | left << 5 | right << 4 | a << 3 | x << 2;
            if (game_mode || map_mode) pad_bits = game_pad;  // keys belong to the CPU side, not the camera
            pad_step = 0;

            auto now = std::chrono::steady_clock::now();
            double dt = std::chrono::duration<double>(now - t0).count();
            if (dt >= 2.0) {
                printf("%.1f VGA frames/s  (%.1f MHz simulated, real chip: 60 frames/s at 25 MHz)\n",
                       (frames - last_frames) / dt, cycles / dt / 1e6);
                fflush(stdout);
                t0 = now; last_frames = frames; cycles = 0;
            }
        }
    }

    if (QspiDevice::prof) {
        uint64_t total = 0, renders = ram.pcnt[2];
        for (int i = 0; i < 10; i++) total += ram.pclk[i];
        uint64_t all = frames * 800ull * 525ull;
        printf("\nRAM bus profile over %llu VGA frames (%llu clocks), %llu rendered frames (= Z clears)\n",
               (unsigned long long)frames, (unsigned long long)all, (unsigned long long)renders);
        printf("%-24s %12s %8s %12s %7s\n", "kind", "SCK clocks", "share", "txns", "clk/txn");
        for (int i = 0; i < 10; i++) if (ram.pcnt[i])
            printf("%-24s %12llu %7.1f%% %12llu %7.1f\n", QspiDevice::pname[i], (unsigned long long)ram.pclk[i],
                   100.0 * ram.pclk[i] / all, (unsigned long long)ram.pcnt[i], (double)ram.pclk[i] / ram.pcnt[i]);
        printf("%-24s %12llu %7.1f%%\n", "bus idle", (unsigned long long)(all - total), 100.0 * (all - total) / all);
        if (renders > 1) printf("render rate: %.2f frames per 60 VGA frames (real chip fps)\n", 60.0 * renders / frames);
    }
#ifdef VSFS_PROF
    {
        FILE *pf = fopen("vsfs_states.txt", "w");
        for (int i = 0; i < 256; i++) if (st_hist[i]) fprintf(pf, "%d %llu %llu\n", i, (unsigned long long)st_hist[i], (unsigned long long)st_wait[i]);
        fclose(pf);
    }
#endif
    top->final();
    delete top;
    if (headless) return 0;
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
