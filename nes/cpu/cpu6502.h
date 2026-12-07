// cpu6502.h: a cycle-counted MOS 6502 (NES 2A03 flavour: no decimal mode).
//
// The CPU only sees a bus: read(addr) and write(addr, value). The NES board decides what
// lives at each address (RAM, PPU registers, cartridge...).
//
// step() runs one instruction (or an interrupt) and returns the clock cycles it took, including
// the +1 for crossing a page on indexed reads and the +1/+2 for taken branches.
// Official opcodes plus the unofficial ones that nestest checks (LAX, SAX, DCP, ISB, SLO, RLA,
// SRE, RRA, the extra NOPs and SBC $EB).
#pragma once
#include <cstdint>
#include <functional>

struct Cpu6502 {
    // registers
    uint16_t pc = 0;
    uint8_t a = 0, x = 0, y = 0, sp = 0xFD, p = 0x24;
    uint64_t cycles = 0;
    std::function<uint8_t(uint16_t)> read;
    std::function<void(uint16_t, uint8_t)> write;
    bool nmi_pending = false, irq_line = false;

    // status flags
    enum : uint8_t { C = 0x01, Z = 0x02, I = 0x04, D = 0x08, B = 0x10, U = 0x20, V = 0x40, N = 0x80 };

    void reset() {
        pc = read16(0xFFFC);
        sp = 0xFD; p = I | U; cycles = 7;
    }
    void nmi() { nmi_pending = true; }

    int step() {
        if (nmi_pending) { nmi_pending = false; return interrupt(0xFFFA, false); }
        if (irq_line && !(p & I)) return interrupt(0xFFFE, false);
        uint8_t op = read(pc++);
        extra = 0;
        int base = CYC[op];
        exec(op);
        int c = base + extra;
        cycles += c;
        return c;
    }

  private:
    int extra = 0;   // page-cross / branch penalties of the current instruction

    // base cycle count per opcode (unofficial "KIL" opcodes are listed as 2 and treated as NOP)
    static constexpr uint8_t CYC[256] = {
    //  0 1 2 3 4 5 6 7 8 9 A B C D E F
        7,6,2,8,3,3,5,5,3,2,2,2,4,4,6,6,  // 0
        2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,  // 1
        6,6,2,8,3,3,5,5,4,2,2,2,4,4,6,6,  // 2
        2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,  // 3
        6,6,2,8,3,3,5,5,3,2,2,2,3,4,6,6,  // 4
        2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,  // 5
        6,6,2,8,3,3,5,5,4,2,2,2,5,4,6,6,  // 6
        2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,  // 7
        2,6,2,6,3,3,3,3,2,2,2,2,4,4,4,4,  // 8
        2,6,2,6,4,4,4,4,2,5,2,5,5,5,5,5,  // 9
        2,6,2,6,3,3,3,3,2,2,2,2,4,4,4,4,  // A
        2,5,2,5,4,4,4,4,2,4,2,4,4,4,4,4,  // B
        2,6,2,8,3,3,5,5,2,2,2,2,4,4,6,6,  // C
        2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,  // D
        2,6,2,8,3,3,5,5,2,2,2,2,4,4,6,6,  // E
        2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,  // F
    };

    uint16_t read16(uint16_t a_) { return read(a_) | (read((uint16_t)(a_ + 1)) << 8); }
    // 16-bit read that wraps inside the page (zero page pointers, JMP ($xxFF) bug)
    uint16_t read16_wrap(uint16_t a_) { return read(a_) | (read((a_ & 0xFF00) | ((a_ + 1) & 0xFF)) << 8); }
    void push(uint8_t v) { write(0x100 | sp--, v); }
    uint8_t pop() { return read(0x100 | ++sp); }
    void setZN(uint8_t v) { p = (p & ~(Z | N)) | (v ? 0 : Z) | (v & N); }
    void setf(uint8_t f, bool on) { p = on ? (p | f) : (p & ~f); }

    int interrupt(uint16_t vec, bool brk) {
        push(pc >> 8); push(pc & 0xFF);
        push((p | U | (brk ? B : 0)) & ~(brk ? 0 : B));
        p |= I;
        pc = read16(vec);
        cycles += 7;
        return 7;
    }

    // ---- addressing modes: return the effective address
    // `pen` = this instruction pays +1 when the index crosses a page (reads only)
    uint16_t imm() { return pc++; }
    uint16_t zp() { return read(pc++); }
    uint16_t zpx() { return (read(pc++) + x) & 0xFF; }
    uint16_t zpy() { return (read(pc++) + y) & 0xFF; }
    uint16_t abs_() { uint16_t v = read16(pc); pc += 2; return v; }
    uint16_t abx(bool pen) { uint16_t b = abs_(), e = b + x; if (pen && ((b ^ e) & 0xFF00)) extra++; return e; }
    uint16_t aby(bool pen) { uint16_t b = abs_(), e = b + y; if (pen && ((b ^ e) & 0xFF00)) extra++; return e; }
    uint16_t izx() { uint8_t z = read(pc++) + x; return read16_wrap(z); }
    uint16_t izy(bool pen) { uint8_t z = read(pc++); uint16_t b = read16_wrap(z), e = b + y; if (pen && ((b ^ e) & 0xFF00)) extra++; return e; }

    // ---- operations
    void adc(uint8_t m) {
        unsigned s = a + m + (p & C);
        setf(V, (~(a ^ m) & (a ^ s) & 0x80) != 0);
        setf(C, s > 0xFF);
        a = (uint8_t)s; setZN(a);
    }
    void sbc(uint8_t m) { adc(m ^ 0xFF); }
    void cmp(uint8_t r, uint8_t m) { setf(C, r >= m); setZN((uint8_t)(r - m)); }
    uint8_t asl(uint8_t v) { setf(C, v & 0x80); v <<= 1; setZN(v); return v; }
    uint8_t lsr(uint8_t v) { setf(C, v & 1); v >>= 1; setZN(v); return v; }
    uint8_t rol(uint8_t v) { uint8_t c = p & C; setf(C, v & 0x80); v = (v << 1) | c; setZN(v); return v; }
    uint8_t ror(uint8_t v) { uint8_t c = p & C; setf(C, v & 1); v = (v >> 1) | (c << 7); setZN(v); return v; }
    void branch(bool cond) {
        int8_t off = (int8_t)read(pc++);
        if (cond) {
            uint16_t t = pc + off;
            extra += ((t ^ pc) & 0xFF00) ? 2 : 1;
            pc = t;
        }
    }
    // read-modify-write helper
    template <class F> void rmw(uint16_t ad, F f) { uint8_t v = read(ad); write(ad, v); v = f(v); write(ad, v); }

    void exec(uint8_t op) {
        uint16_t ad;
        switch (op) {
        // ---- loads / stores
        case 0xA9: a = read(imm()); setZN(a); break;
        case 0xA5: a = read(zp()); setZN(a); break;
        case 0xB5: a = read(zpx()); setZN(a); break;
        case 0xAD: a = read(abs_()); setZN(a); break;
        case 0xBD: a = read(abx(true)); setZN(a); break;
        case 0xB9: a = read(aby(true)); setZN(a); break;
        case 0xA1: a = read(izx()); setZN(a); break;
        case 0xB1: a = read(izy(true)); setZN(a); break;
        case 0xA2: x = read(imm()); setZN(x); break;
        case 0xA6: x = read(zp()); setZN(x); break;
        case 0xB6: x = read(zpy()); setZN(x); break;
        case 0xAE: x = read(abs_()); setZN(x); break;
        case 0xBE: x = read(aby(true)); setZN(x); break;
        case 0xA0: y = read(imm()); setZN(y); break;
        case 0xA4: y = read(zp()); setZN(y); break;
        case 0xB4: y = read(zpx()); setZN(y); break;
        case 0xAC: y = read(abs_()); setZN(y); break;
        case 0xBC: y = read(abx(true)); setZN(y); break;
        case 0x85: write(zp(), a); break;
        case 0x95: write(zpx(), a); break;
        case 0x8D: write(abs_(), a); break;
        case 0x9D: write(abx(false), a); break;
        case 0x99: write(aby(false), a); break;
        case 0x81: write(izx(), a); break;
        case 0x91: write(izy(false), a); break;
        case 0x86: write(zp(), x); break;
        case 0x96: write(zpy(), x); break;
        case 0x8E: write(abs_(), x); break;
        case 0x84: write(zp(), y); break;
        case 0x94: write(zpx(), y); break;
        case 0x8C: write(abs_(), y); break;
        // ---- transfers
        case 0xAA: x = a; setZN(x); break;
        case 0xA8: y = a; setZN(y); break;
        case 0x8A: a = x; setZN(a); break;
        case 0x98: a = y; setZN(a); break;
        case 0xBA: x = sp; setZN(x); break;
        case 0x9A: sp = x; break;
        // ---- stack
        case 0x48: push(a); break;
        case 0x08: push(p | B | U); break;
        case 0x68: a = pop(); setZN(a); break;
        case 0x28: p = (pop() & ~B) | U; break;
        // ---- logic / arithmetic
        case 0x29: a &= read(imm()); setZN(a); break;
        case 0x25: a &= read(zp()); setZN(a); break;
        case 0x35: a &= read(zpx()); setZN(a); break;
        case 0x2D: a &= read(abs_()); setZN(a); break;
        case 0x3D: a &= read(abx(true)); setZN(a); break;
        case 0x39: a &= read(aby(true)); setZN(a); break;
        case 0x21: a &= read(izx()); setZN(a); break;
        case 0x31: a &= read(izy(true)); setZN(a); break;
        case 0x09: a |= read(imm()); setZN(a); break;
        case 0x05: a |= read(zp()); setZN(a); break;
        case 0x15: a |= read(zpx()); setZN(a); break;
        case 0x0D: a |= read(abs_()); setZN(a); break;
        case 0x1D: a |= read(abx(true)); setZN(a); break;
        case 0x19: a |= read(aby(true)); setZN(a); break;
        case 0x01: a |= read(izx()); setZN(a); break;
        case 0x11: a |= read(izy(true)); setZN(a); break;
        case 0x49: a ^= read(imm()); setZN(a); break;
        case 0x45: a ^= read(zp()); setZN(a); break;
        case 0x55: a ^= read(zpx()); setZN(a); break;
        case 0x4D: a ^= read(abs_()); setZN(a); break;
        case 0x5D: a ^= read(abx(true)); setZN(a); break;
        case 0x59: a ^= read(aby(true)); setZN(a); break;
        case 0x41: a ^= read(izx()); setZN(a); break;
        case 0x51: a ^= read(izy(true)); setZN(a); break;
        case 0x69: adc(read(imm())); break;
        case 0x65: adc(read(zp())); break;
        case 0x75: adc(read(zpx())); break;
        case 0x6D: adc(read(abs_())); break;
        case 0x7D: adc(read(abx(true))); break;
        case 0x79: adc(read(aby(true))); break;
        case 0x61: adc(read(izx())); break;
        case 0x71: adc(read(izy(true))); break;
        case 0xE9: case 0xEB: sbc(read(imm())); break;
        case 0xE5: sbc(read(zp())); break;
        case 0xF5: sbc(read(zpx())); break;
        case 0xED: sbc(read(abs_())); break;
        case 0xFD: sbc(read(abx(true))); break;
        case 0xF9: sbc(read(aby(true))); break;
        case 0xE1: sbc(read(izx())); break;
        case 0xF1: sbc(read(izy(true))); break;
        case 0xC9: cmp(a, read(imm())); break;
        case 0xC5: cmp(a, read(zp())); break;
        case 0xD5: cmp(a, read(zpx())); break;
        case 0xCD: cmp(a, read(abs_())); break;
        case 0xDD: cmp(a, read(abx(true))); break;
        case 0xD9: cmp(a, read(aby(true))); break;
        case 0xC1: cmp(a, read(izx())); break;
        case 0xD1: cmp(a, read(izy(true))); break;
        case 0xE0: cmp(x, read(imm())); break;
        case 0xE4: cmp(x, read(zp())); break;
        case 0xEC: cmp(x, read(abs_())); break;
        case 0xC0: cmp(y, read(imm())); break;
        case 0xC4: cmp(y, read(zp())); break;
        case 0xCC: cmp(y, read(abs_())); break;
        case 0x24: { uint8_t m = read(zp()); setf(Z, !(a & m)); p = (p & 0x3F) | (m & 0xC0); break; }
        case 0x2C: { uint8_t m = read(abs_()); setf(Z, !(a & m)); p = (p & 0x3F) | (m & 0xC0); break; }
        // ---- increments
        case 0xE8: x++; setZN(x); break;
        case 0xC8: y++; setZN(y); break;
        case 0xCA: x--; setZN(x); break;
        case 0x88: y--; setZN(y); break;
        case 0xE6: rmw(zp(), [&](uint8_t v) { v++; setZN(v); return v; }); break;
        case 0xF6: rmw(zpx(), [&](uint8_t v) { v++; setZN(v); return v; }); break;
        case 0xEE: rmw(abs_(), [&](uint8_t v) { v++; setZN(v); return v; }); break;
        case 0xFE: rmw(abx(false), [&](uint8_t v) { v++; setZN(v); return v; }); break;
        case 0xC6: rmw(zp(), [&](uint8_t v) { v--; setZN(v); return v; }); break;
        case 0xD6: rmw(zpx(), [&](uint8_t v) { v--; setZN(v); return v; }); break;
        case 0xCE: rmw(abs_(), [&](uint8_t v) { v--; setZN(v); return v; }); break;
        case 0xDE: rmw(abx(false), [&](uint8_t v) { v--; setZN(v); return v; }); break;
        // ---- shifts
        case 0x0A: a = asl(a); break;
        case 0x06: rmw(zp(), [&](uint8_t v) { return asl(v); }); break;
        case 0x16: rmw(zpx(), [&](uint8_t v) { return asl(v); }); break;
        case 0x0E: rmw(abs_(), [&](uint8_t v) { return asl(v); }); break;
        case 0x1E: rmw(abx(false), [&](uint8_t v) { return asl(v); }); break;
        case 0x4A: a = lsr(a); break;
        case 0x46: rmw(zp(), [&](uint8_t v) { return lsr(v); }); break;
        case 0x56: rmw(zpx(), [&](uint8_t v) { return lsr(v); }); break;
        case 0x4E: rmw(abs_(), [&](uint8_t v) { return lsr(v); }); break;
        case 0x5E: rmw(abx(false), [&](uint8_t v) { return lsr(v); }); break;
        case 0x2A: a = rol(a); break;
        case 0x26: rmw(zp(), [&](uint8_t v) { return rol(v); }); break;
        case 0x36: rmw(zpx(), [&](uint8_t v) { return rol(v); }); break;
        case 0x2E: rmw(abs_(), [&](uint8_t v) { return rol(v); }); break;
        case 0x3E: rmw(abx(false), [&](uint8_t v) { return rol(v); }); break;
        case 0x6A: a = ror(a); break;
        case 0x66: rmw(zp(), [&](uint8_t v) { return ror(v); }); break;
        case 0x76: rmw(zpx(), [&](uint8_t v) { return ror(v); }); break;
        case 0x6E: rmw(abs_(), [&](uint8_t v) { return ror(v); }); break;
        case 0x7E: rmw(abx(false), [&](uint8_t v) { return ror(v); }); break;
        // ---- jumps
        case 0x4C: pc = abs_(); break;
        case 0x6C: pc = read16_wrap(abs_()); break;
        case 0x20: { uint16_t t = abs_(); uint16_t r = pc - 1; push(r >> 8); push(r & 0xFF); pc = t; break; }
        case 0x60: { uint16_t lo = pop(), hi = pop(); pc = ((hi << 8) | lo) + 1; break; }
        case 0x40: { p = (pop() & ~B) | U; uint16_t lo = pop(), hi = pop(); pc = (hi << 8) | lo; break; }
        case 0x00: { pc++; push(pc >> 8); push(pc & 0xFF); push(p | B | U); p |= I; pc = read16(0xFFFE); break; }
        // ---- branches
        case 0x10: branch(!(p & N)); break;
        case 0x30: branch(p & N); break;
        case 0x50: branch(!(p & V)); break;
        case 0x70: branch(p & V); break;
        case 0x90: branch(!(p & C)); break;
        case 0xB0: branch(p & C); break;
        case 0xD0: branch(!(p & Z)); break;
        case 0xF0: branch(p & Z); break;
        // ---- flags
        case 0x18: p &= ~C; break;
        case 0x38: p |= C; break;
        case 0x58: p &= ~I; break;
        case 0x78: p |= I; break;
        case 0xB8: p &= ~V; break;
        case 0xD8: p &= ~D; break;
        case 0xF8: p |= D; break;
        case 0xEA: break;
        // ---- unofficial: NOPs with operands
        case 0x1A: case 0x3A: case 0x5A: case 0x7A: case 0xDA: case 0xFA: break;
        case 0x80: case 0x82: case 0x89: case 0xC2: case 0xE2: imm(); break;
        case 0x04: case 0x44: case 0x64: read(zp()); break;
        case 0x14: case 0x34: case 0x54: case 0x74: case 0xD4: case 0xF4: read(zpx()); break;
        case 0x0C: read(abs_()); break;
        case 0x1C: case 0x3C: case 0x5C: case 0x7C: case 0xDC: case 0xFC: read(abx(true)); break;
        // ---- unofficial: LAX / SAX
        case 0xA7: a = x = read(zp()); setZN(a); break;
        case 0xB7: a = x = read(zpy()); setZN(a); break;
        case 0xAF: a = x = read(abs_()); setZN(a); break;
        case 0xBF: a = x = read(aby(true)); setZN(a); break;
        case 0xA3: a = x = read(izx()); setZN(a); break;
        case 0xB3: a = x = read(izy(true)); setZN(a); break;
        case 0x87: write(zp(), a & x); break;
        case 0x97: write(zpy(), a & x); break;
        case 0x8F: write(abs_(), a & x); break;
        case 0x83: write(izx(), a & x); break;
        // ---- unofficial: read-modify-write combos
#define RMW_SET(base, body)                                                   \
        case base + 0x07: rmw(zp(), [&](uint8_t v) { body }); break;          \
        case base + 0x17: rmw(zpx(), [&](uint8_t v) { body }); break;         \
        case base + 0x0F: rmw(abs_(), [&](uint8_t v) { body }); break;        \
        case base + 0x1F: rmw(abx(false), [&](uint8_t v) { body }); break;    \
        case base + 0x1B: rmw(aby(false), [&](uint8_t v) { body }); break;    \
        case base + 0x03: rmw(izx(), [&](uint8_t v) { body }); break;         \
        case base + 0x13: rmw(izy(false), [&](uint8_t v) { body }); break;
        RMW_SET(0x00, v = asl(v); a |= v; setZN(a); return v;)                    // SLO
        RMW_SET(0x20, v = rol(v); a &= v; setZN(a); return v;)                    // RLA
        RMW_SET(0x40, v = lsr(v); a ^= v; setZN(a); return v;)                    // SRE
        RMW_SET(0x60, v = ror(v); adc(v); return v;)                              // RRA
        RMW_SET(0xC0, v--; cmp(a, v); return v;)                                  // DCP
        RMW_SET(0xE0, v++; sbc(v); return v;)                                     // ISB
#undef RMW_SET
        default: break;   // remaining unofficial opcodes: treated as 2-cycle NOPs
        }
    }
};
