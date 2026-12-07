// step5.cpp: step 4 + the timing fix (read data 1 SCK later), statistics, and a headless mode
//            that saves frames as images, so you can check the output without a window.
//
// QSPI pins (from src/project.v):
//   uio[0] flash CS#   uio[1] IO0   uio[2] IO1   uio[3] SCK
//   uio[4] IO2         uio[5] IO3   uio[6] RAM A CS#   uio[7] RAM B CS#
// The design makes SCK = !clk, so SCK rises on the clk falling edge.
// A memory chip samples IO on SCK rising and puts read data on IO on SCK falling.
#include <SDL.h>
#include <verilated.h>
#include "Vtt_um_pongsagon_tinygpu_v2.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// ---------------------------------------------------------------- QSPI device
struct QspiDevice {
    enum Phase { CMD, ADDR, DUMMY, DATA_OUT, DATA_IN, IGNORE };
    std::vector<uint8_t> mem;
    bool is_ram;
    bool qpi = false;       // RAM only: after command 35h, commands also use 4 bits per clock
    Phase phase = CMD;
    int count = 0;          // clocks seen in the current phase
    uint32_t cmd = 0, addr = 0;
    int dummy = 0;          // dummy clocks between address and data
    uint64_t nib = 0;       // nibble index inside the data phase
    uint64_t falls = 0;     // SCK falling edges seen in DATA_OUT
    int delay = 1;          // extra SCK cycles before read data appears (chip + pad delay)
    uint8_t out = 0;        // nibble we drive onto IO[3:0]
    bool driving = false;   // are we driving IO right now?

    QspiDevice(size_t size, bool ram) : mem(size, 0), is_ram(ram) {}

    // QSPI_DEBUG=N prints the first N transactions when they end
    static inline int dbg = getenv("QSPI_DEBUG") ? atoi(getenv("QSPI_DEBUG")) : 0;

    void select() {          // CS# went low: a new transaction starts with a command
        phase = CMD; count = 0; cmd = 0; addr = 0; nib = 0; falls = 0; driving = false;
    }
    uint64_t n_txn = 0, n_rd = 0, n_wr = 0;   // statistics: transactions, bytes read, bytes written
    void deselect() {        // CS# went high: the transaction is over
        n_txn++;
        if (phase == DATA_OUT) n_rd += nib / 2;
        if (phase == DATA_IN) n_wr += nib / 2;
        if (dbg > 0) {
            dbg--;
            fprintf(stderr, "%s cmd=%02x addr=%06x phase=%d nibbles=%llu\n", is_ram ? "RAM  " : "FLASH",
                    cmd, addr, phase, (unsigned long long)nib);
        }
        // 35h "enter quad mode" takes effect when CS# goes high
        if (is_ram && phase == CMD && !qpi && count == 8 && cmd == 0x35) qpi = true;
        driving = false;
        phase = IGNORE;
    }
    // SCK rising edge: sample IO
    void rise(uint8_t io /*4 bits*/) {
        switch (phase) {
        case CMD:
            if (is_ram && qpi) {
                // RAM in quad mode: the command takes 2 clocks of 4 bits
                cmd = (cmd << 4) | io; count++;
                if (count == 2) {
                    if (cmd == 0x0B) { phase = ADDR; dummy = 4; }        // quad read, 4 wait clocks
                    else if (cmd == 0x02) { phase = ADDR; dummy = 0; }   // quad write
                    else { phase = IGNORE; fprintf(stderr, "RAM: unknown QPI cmd %02x\n", cmd); }
                    count = 0;
                }
            } else {
                // 1 bit per clock on IO0, MSB first
                cmd = (cmd << 1) | (io & 1); count++;
                if (count == 8) {
                    if (!is_ram && cmd == 0xEB) { phase = ADDR; dummy = 6; count = 0; }   // flash quad read
                    else if (is_ram && cmd == 0x35) { /* wait for CS# high */ }
                    else { phase = IGNORE; fprintf(stderr, "%s: unknown cmd %02x\n", is_ram ? "RAM" : "FLASH", cmd); }
                }
            }
            break;
        case ADDR:           // 24-bit address, 4 bits per clock = 6 clocks
            addr = (addr << 4) | io; count++;
            if (count == 6) {
                count = 0; nib = 0;
                if (dummy > 0) phase = DUMMY;
                else phase = (is_ram && cmd == 0x02) ? DATA_IN : DATA_OUT;
            }
            break;
        case DUMMY:          // EBh: 2 mode clocks + 4 wait clocks = 6
            if (++count == dummy) { phase = DATA_OUT; count = 0; }
            break;
        case DATA_IN: {      // write: store one nibble per clock, high nibble first
            uint8_t &b = mem[(addr + nib / 2) % mem.size()];
            if ((nib & 1) == 0) b = (b & 0x0F) | (io << 4);
            else b = (b & 0xF0) | io;
            nib++;
            break;
        }
        default: break;
        }
    }
    // SCK falling edge: drive the next nibble, high nibble of each byte first
    void fall() {
        if (phase != DATA_OUT) return;
        if (falls++ < (uint64_t)delay) { out = 0; driving = true; return; }   // not ready yet
        uint8_t b = mem[(addr + nib / 2) % mem.size()];
        out = (nib & 1) ? (b & 0x0F) : (b >> 4);
        driving = true;
        nib++;
    }
};

// The GPU draws a 320x240 image into the top-left corner of a 640x480 VGA frame.
static const int W = 320, H = 240;

int main(int argc, char **argv) {
    // ---- command line
    const char *model = "../../tinygpu-v2/3Dmodels/teapot_992_cyan.bin";
    int latency = 0;    // -l N: the design's own QSPI latency setting, ui_in[2:0]
    int headless = 0;   // -headless N: no window, run N VGA frames, save frames as PPM
    int mem_delay = 1;  // -d N: memory read delay in SCK cycles
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-l") && i + 1 < argc) latency = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-d") && i + 1 < argc) mem_delay = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-headless") && i + 1 < argc) headless = atoi(argv[++i]);
        else if (argv[i][0] != '+') model = argv[i];
    }

    // ---- the model file goes into the flash at address 0
    QspiDevice flash(16 << 20, false), ram(8 << 20, true);
    flash.delay = ram.delay = mem_delay;
    FILE *f = fopen(model, "rb");
    if (!f) { fprintf(stderr, "cannot open model %s\n", model); return 1; }
    size_t n = fread(flash.mem.data(), 1, flash.mem.size(), f);
    fclose(f);
    printf("Loaded %s (%zu bytes, %d triangles)\n", model, n, flash.mem[1] << 8 | flash.mem[0]);

    // ---- window (skipped in headless mode)
    SDL_Window *win = nullptr; SDL_Renderer *ren = nullptr; SDL_Texture *tex = nullptr;
    if (!headless) {
        if (SDL_Init(SDL_INIT_VIDEO) < 0) { printf("SDL init failed\n"); return 1; }
        win = SDL_CreateWindow("TinyGPU v2 (step 5)", SDL_WINDOWPOS_CENTERED,
                               SDL_WINDOWPOS_CENTERED, W * 3, H * 3, SDL_WINDOW_SHOWN);
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
        SDL_RenderSetLogicalSize(ren, W, H);
        tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, W, H);
    }
    std::vector<uint32_t> fb(W * H, 0);   // our copy of the screen, 0x00RRGGBB per pixel

    // ---- the chip, same as step 1
    Verilated::commandArgs(argc, argv);
    auto *top = new Vtt_um_pongsagon_tinygpu_v2;
    top->ena = 1;
    top->ui_in = latency & 7;
    top->uio_in = 0;
    top->rst_n = 0;
    for (int i = 0; i < 10; i++) { top->clk = 1; top->eval(); top->clk = 0; top->eval(); }
    top->rst_n = 1;

    // Our own copy of the beam position. src/vga.v resets x,y to 0 and steps them on
    // every rising edge, so counting the same way keeps us in sync without extra pins.
    int vx = 0, vy = 0;
    uint64_t frames = 0;
    bool quit = false;
    bool prev_sck = false, prev_fcs = true, prev_rcs = true;

    // Called after every eval(): look at the QSPI pins the GPU drives, find the edges,
    // let the memory react, and put its answer back on the GPU's input pins.
    auto handle_pins = [&]() {
        uint8_t o = top->uio_out;
        bool fcs = o & 0x01, rcs = o & 0x40, sck = o & 0x08;
        if (prev_fcs && !fcs) flash.select();
        if (!prev_fcs && fcs) flash.deselect();
        if (prev_rcs && !rcs) ram.select();
        if (!prev_rcs && rcs) ram.deselect();
        uint8_t io = ((o >> 1) & 3) | (((o >> 4) & 3) << 2);   // IO3..IO0 from uio[5,4,2,1]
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
        // keep the output pins as they are, put our nibble on uio[1,2,4,5]
        top->uio_in = (o & ~0x36) | ((din & 3) << 1) | (((din >> 2) & 3) << 4);
    };

    while (!quit) {
        // ---- rising edge
        top->clk = 1; top->eval();
        handle_pins();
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
        handle_pins();

        // ---- once per frame, when the beam has just left the image: show it
        if (vx == 0 && vy == H) {
            frames++;
            if (headless) {
                if (frames % 10 == 0 || frames == (uint64_t)headless) {
                    char name[64]; snprintf(name, sizeof name, "frame_%03llu.ppm", (unsigned long long)frames);
                    FILE *pf = fopen(name, "wb");          // PPM: tiny header + raw RGB bytes
                    fprintf(pf, "P6 %d %d 255\n", W, H);
                    for (uint32_t px : fb) { uint8_t c[3] = {uint8_t(px >> 16), uint8_t(px >> 8), uint8_t(px)}; fwrite(c, 1, 3, pf); }
                    fclose(pf);
                    printf("frame %llu saved | flash txn %llu rd %llu | ram txn %llu rd %llu wr %llu\n", (unsigned long long)frames,
                           (unsigned long long)flash.n_txn, (unsigned long long)flash.n_rd,
                           (unsigned long long)ram.n_txn, (unsigned long long)ram.n_rd, (unsigned long long)ram.n_wr); fflush(stdout);
                }
                if (frames >= (uint64_t)headless) quit = true;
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
        }
    }

    top->final();
    delete top;
    if (headless) return 0;
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
