// nestest.cpp: run nestest.nes from $C000 (automation mode) and compare every instruction
// with the reference log (registers + cycle count). Stops at the first difference.
//   c++ -std=c++17 -O2 -I../cpu nestest.cpp -o nestest && ./nestest ../roms/nestest
#include "cpu6502.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

int main(int argc, char **argv) {
    std::string dir = argc > 1 ? argv[1] : "../roms/nestest";
    FILE *f = fopen((dir + "/nestest.nes").c_str(), "rb");
    if (!f) { printf("no rom\n"); return 1; }
    std::vector<uint8_t> rom(1 << 20);
    size_t n = fread(rom.data(), 1, rom.size(), f); fclose(f);
    int prg_banks = rom[4];
    std::vector<uint8_t> prg(rom.begin() + 16, rom.begin() + 16 + prg_banks * 16384);
    printf("nestest.nes: %zu bytes, PRG %d x 16 KB\n", n, prg_banks);

    std::vector<uint8_t> ram(2048, 0);
    Cpu6502 cpu;
    cpu.read = [&](uint16_t a) -> uint8_t {
        if (a < 0x2000) return ram[a & 0x7FF];
        if (a >= 0x8000) return prg[(a - 0x8000) % prg.size()];
        return 0xFF;                       // PPU / APU / IO: not present in this test
    };
    cpu.write = [&](uint16_t a, uint8_t v) { if (a < 0x2000) ram[a & 0x7FF] = v; };
    cpu.pc = 0xC000; cpu.sp = 0xFD; cpu.p = 0x24; cpu.cycles = 7;

    FILE *log = fopen((dir + "/nestest.log").c_str(), "r");
    char line[256];
    std::vector<std::string> recent;
    int ln = 0;
    while (fgets(line, sizeof line, log)) {
        ln++;
        unsigned pc, a, x, y, p, sp; unsigned long long cyc;
        sscanf(line, "%4x", &pc);
        sscanf(strstr(line, "A:"), "A:%2x X:%2x Y:%2x P:%2x SP:%2x", &a, &x, &y, &p, &sp);
        sscanf(strstr(line, "CYC:"), "CYC:%llu", &cyc);
        char mine[128];
        snprintf(mine, sizeof mine, "%04X A:%02X X:%02X Y:%02X P:%02X SP:%02X CYC:%llu", cpu.pc, cpu.a, cpu.x, cpu.y, cpu.p, cpu.sp,
                 (unsigned long long)cpu.cycles);
        if (cpu.pc != pc || cpu.a != a || cpu.x != x || cpu.y != y || cpu.p != p || cpu.sp != sp || cpu.cycles != cyc) {
            printf("MISMATCH at log line %d\n", ln);
            for (auto &r : recent) printf("  ok   %s", r.c_str());
            printf("  log  %s", line);
            printf("  mine %s\n", mine);
            return 1;
        }
        recent.push_back(line);
        if (recent.size() > 4) recent.erase(recent.begin());
        cpu.step();
    }
    printf("all %d log lines match (registers + cycles). result bytes $02=%02X $03=%02X (00 00 = all tests passed)\n",
           ln, ram[2], ram[3]);
    return 0;
}
