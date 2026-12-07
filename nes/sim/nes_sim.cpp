// nes_sim.cpp: an NES board around the Verilog PPU (ppu/ppu.v) and the C++ 6502 (cpu/cpu6502.h).
//
//   ./obj_dir/nes game.nes                  window, keyboard as controller
//   ./obj_dir/nes game.nes -headless 120    no window, run 120 frames, save frame_NNN.ppm every 30
//
// Timing: the PPU runs 3 dots per CPU cycle. The CPU runs one instruction, then the PPU catches
// up. A PPU register access is one PPU clock with cpu_rd / cpu_wr high (it counts toward the
// 3-per-cycle budget). Mapper 0 (NROM) only, for now. No sound (APU registers are ignored).
#include <SDL.h>
#include <verilated.h>
#include "Vppu.h"
#include "cpu6502.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// NES colour index -> RGB (the commonly used 2C02 palette)
static const uint8_t NES_RGB[64][3] = {
    {84,84,84},{0,30,116},{8,16,144},{48,0,136},{68,0,100},{92,0,48},{84,4,0},{60,24,0},
    {32,42,0},{8,58,0},{0,64,0},{0,60,0},{0,50,60},{0,0,0},{0,0,0},{0,0,0},
    {152,150,152},{8,76,196},{48,50,236},{92,30,228},{136,20,176},{160,20,100},{152,34,32},{120,60,0},
    {84,90,0},{40,114,0},{8,124,0},{0,118,40},{0,102,120},{0,0,0},{0,0,0},{0,0,0},
    {236,238,236},{76,154,236},{120,124,236},{176,98,236},{228,84,236},{236,88,180},{236,106,100},{212,136,32},
    {160,170,0},{116,196,0},{76,208,32},{56,204,108},{56,180,204},{60,60,60},{0,0,0},{0,0,0},
    {236,238,236},{168,204,236},{188,188,236},{212,178,236},{236,174,236},{236,174,212},{236,180,176},{228,196,144},
    {204,210,120},{180,222,120},{168,226,144},{152,226,180},{160,214,228},{160,162,160},{0,0,0},{0,0,0},
};

int main(int argc, char **argv) {
    const char *rom_path = nullptr;
    int headless = 0;
    // -input "60-65:8,200-260:128": frames 60..65 press Start (8), 200..260 press Right (128)
    // buttons: 1 A, 2 B, 4 Select, 8 Start, 16 Up, 32 Down, 64 Left, 128 Right
    struct Press { int from, to, mask; };
    std::vector<Press> script;
    int shot_every = 30;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-headless") && i + 1 < argc) headless = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-shots") && i + 1 < argc) shot_every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-input") && i + 1 < argc) {
            char *spec = argv[++i];
            for (char *tok = strtok(spec, ","); tok; tok = strtok(nullptr, ",")) {
                Press p{}; sscanf(tok, "%d-%d:%d", &p.from, &p.to, &p.mask); script.push_back(p);
            }
        }
        else if (argv[i][0] != '+') rom_path = argv[i];
    }
    if (!rom_path) { printf("usage: nes game.nes [-headless N]\n"); return 1; }

    // ---------------------------------------------------------------- cartridge (iNES)
    FILE *f = fopen(rom_path, "rb");
    if (!f) { printf("cannot open %s\n", rom_path); return 1; }
    std::vector<uint8_t> file(4 << 20);
    size_t n = fread(file.data(), 1, file.size(), f); fclose(f);
    if (n < 16 || memcmp(file.data(), "NES\x1a", 4)) { printf("not an iNES file\n"); return 1; }
    int prg_banks = file[4], chr_banks = file[5];
    int mapper = (file[6] >> 4) | (file[7] & 0xF0);
    bool vertical = file[6] & 1, trainer = file[6] & 4;
    size_t off = 16 + (trainer ? 512 : 0);
    std::vector<uint8_t> prg(file.begin() + off, file.begin() + off + prg_banks * 16384);
    std::vector<uint8_t> chr(8192, 0);
    if (chr_banks) std::copy(file.begin() + off + prg.size(), file.begin() + off + prg.size() + 8192, chr.begin());
    printf("%s: PRG %d KB, CHR %s, mapper %d, %s mirroring\n", rom_path, prg_banks * 16,
           chr_banks ? "8 KB ROM" : "8 KB RAM", mapper, vertical ? "vertical" : "horizontal");
    if (mapper != 0) { printf("only mapper 0 (NROM) is supported so far\n"); return 1; }

    // ---------------------------------------------------------------- PPU (Verilog)
    Verilated::commandArgs(argc, argv);
    auto *ppu = new Vppu;
    uint64_t dots = 0;
    std::vector<uint32_t> fb(256 * 240, 0);
    bool frame_done = false, prev_nmi = false;
    Cpu6502 cpu;

    auto tick = [&]() {                       // one PPU dot
        ppu->clk = 1; ppu->eval();
        if (ppu->pix_valid) {
            const uint8_t *c = NES_RGB[ppu->pix_color & 63];
            fb[ppu->pix_y * 256 + ppu->pix_x] = c[0] << 16 | c[1] << 8 | c[2];
        }
        if (ppu->frame_start) frame_done = true;
        ppu->clk = 0; ppu->eval();
        bool nmi = ppu->nmi;
        if (nmi && !prev_nmi) cpu.nmi();      // NMI is edge triggered on the CPU
        prev_nmi = nmi;
        dots++;
    };
    ppu->rst_n = 0; ppu->mirror_vertical = vertical;
    for (int i = 0; i < 8192; i++) {          // load CHR while held in reset
        ppu->chr_load_we = 1; ppu->chr_load_addr = i; ppu->chr_load_data = chr[i];
        ppu->clk = 1; ppu->eval(); ppu->clk = 0; ppu->eval();
    }
    ppu->chr_load_we = 0;
    ppu->clk = 1; ppu->eval(); ppu->clk = 0; ppu->eval();
    ppu->rst_n = 1;

    auto ppu_access = [&](int reg, bool write, uint8_t value) -> uint8_t {
        ppu->cpu_addr = reg; ppu->cpu_din = value;
        ppu->cpu_wr = write; ppu->cpu_rd = !write;
        ppu->eval();
        uint8_t r = ppu->cpu_dout;            // read data is valid before the edge
        tick();                               // side effects happen on the edge
        ppu->cpu_wr = 0; ppu->cpu_rd = 0;
        return r;
    };

    // ---------------------------------------------------------------- CPU bus
    std::vector<uint8_t> ram(2048, 0), prg_ram(8192, 0);
    uint8_t pad_state = 0, pad_shift = 0; bool pad_strobe = false;
    uint64_t stall = 0;
    cpu.read = [&](uint16_t a) -> uint8_t {
        if (a < 0x2000) return ram[a & 0x7FF];
        if (a < 0x4000) return ppu_access(a & 7, false, 0);
        if (a == 0x4016) {
            uint8_t bit = pad_strobe ? (pad_state & 1) : (pad_shift & 1);
            if (!pad_strobe) pad_shift = (pad_shift >> 1) | 0x80;
            return 0x40 | bit;
        }
        if (a < 0x6000) return 0;
        if (a < 0x8000) return prg_ram[a - 0x6000];
        return prg[(a - 0x8000) % prg.size()];
    };
    cpu.write = [&](uint16_t a, uint8_t v) {
        if (a < 0x2000) ram[a & 0x7FF] = v;
        else if (a < 0x4000) ppu_access(a & 7, true, v);
        else if (a == 0x4014) {               // OAM DMA: 256 bytes into $2004, CPU stalls 513 cycles
            for (int i = 0; i < 256; i++) ppu_access(4, true, cpu.read((v << 8) | i));
            stall += 513;
        } else if (a == 0x4016) {
            pad_strobe = v & 1;
            if (pad_strobe) pad_shift = pad_state;
        } else if (a >= 0x6000 && a < 0x8000) prg_ram[a - 0x6000] = v;
    };
    cpu.reset();

    // ---------------------------------------------------------------- window
    SDL_Window *win = nullptr; SDL_Renderer *ren = nullptr; SDL_Texture *tex = nullptr;
    if (!headless) {
        SDL_Init(SDL_INIT_VIDEO);
        win = SDL_CreateWindow("NES (Verilog PPU)", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 256 * 3, 240 * 3, 0);
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        SDL_RenderSetLogicalSize(ren, 256, 240);
        tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, 256, 240);
    }

    // ---------------------------------------------------------------- run
    uint64_t target = dots, frames = 0;
    bool quit = false;
    while (!quit) {
        int c = cpu.step();
        target += 3ull * (c + stall); stall = 0;
        while (dots < target) tick();
        if (!frame_done) continue;
        frame_done = false;
        frames++;
        if (headless) {
            pad_state = 0;
            for (auto &p : script) if ((int)frames >= p.from && (int)frames <= p.to) pad_state |= p.mask;
            if (frames % shot_every == 0 || frames == (uint64_t)headless) {
                char name[64]; snprintf(name, sizeof name, "frame_%03llu.ppm", (unsigned long long)frames);
                FILE *pf = fopen(name, "wb");
                fprintf(pf, "P6 256 240 255\n");
                for (uint32_t px : fb) { uint8_t rgb[3] = {uint8_t(px >> 16), uint8_t(px >> 8), uint8_t(px)}; fwrite(rgb, 1, 3, pf); }
                fclose(pf);
            }
            if (frames >= (uint64_t)headless) quit = true;
            continue;
        }
        SDL_UpdateTexture(tex, nullptr, fb.data(), 256 * 4);
        SDL_RenderClear(ren); SDL_RenderCopy(ren, tex, nullptr, nullptr); SDL_RenderPresent(ren);
        SDL_Event e;
        while (SDL_PollEvent(&e)) if (e.type == SDL_QUIT) quit = true;
        const Uint8 *k = SDL_GetKeyboardState(nullptr);
        if (k[SDL_SCANCODE_ESCAPE]) quit = true;
        // controller bits: A B Select Start Up Down Left Right (bit 0 first)
        pad_state = (k[SDL_SCANCODE_X] ? 1 : 0) | (k[SDL_SCANCODE_Z] ? 2 : 0) | (k[SDL_SCANCODE_RSHIFT] || k[SDL_SCANCODE_TAB] ? 4 : 0) |
                    (k[SDL_SCANCODE_RETURN] ? 8 : 0) | (k[SDL_SCANCODE_UP] ? 16 : 0) | (k[SDL_SCANCODE_DOWN] ? 32 : 0) |
                    (k[SDL_SCANCODE_LEFT] ? 64 : 0) | (k[SDL_SCANCODE_RIGHT] ? 128 : 0);
    }
    ppu->final();
    delete ppu;
    return 0;
}
