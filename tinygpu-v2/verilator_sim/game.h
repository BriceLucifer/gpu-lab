// game.h: a small 3D game whose "CPU" is this C++ code and whose GPU is TinyGPU v2.
//
// How it works (sim.cpp -game):
//   1. The flash holds a model with N_SLOTS triangles. The GPU copies them into its RAM at boot.
//   2. Every time the GPU finishes a frame (buffer swap), the game advances one tick, builds the
//      scene as triangles, and writes them into GPU RAM at 153600 (the triangle area).
//      In this simulation the CPU writes RAM directly; real hardware would need a CPU port
//      to the RAM (the GPU owns the QSPI bus), see the guide.
//   3. The GPU renders them in the next frame.
//
// Triangle record in GPU RAM (flat model, 22 bytes = 11 big-endian 16-bit words):
//   w0..w8 : x1 y1 z1 x2 y2 z2 x3 y3 z3   Q8.8, keep inside [-10, 10]
//   w9     : packed[15:0]                 packed = color<<30 | nz<<20 | ny<<10 | nx
//   w10    : packed[31:16]                n* = face normal, Q2.8 in 10 bits; color 0..3
// Colors without palette: 0 white, 1 pink, 2 cyan, 3 green (4 light levels each).
//
// IMPORTANT: a triangle that leaves the screen freezes TinyGPU v2 (author's README).
// Everything stays inside the play field, and unused slots are back-facing (culled early).
#pragma once
#include <SDL.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

struct V3 { float x, y, z; };
static V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

struct Tri { V3 a, b, c; int color; };

struct Game {
    static const int N_SLOTS = 128;          // triangle slots the GPU draws every frame
    static const uint32_t TRI_BASE = 153600; // where the GPU keeps triangles in its RAM

    // ---- model file for the flash: header + N_SLOTS unused triangles
    static std::vector<uint8_t> flash_image() {
        std::vector<uint8_t> img = {uint8_t(N_SLOTS & 0xFF), uint8_t(N_SLOTS >> 8), 0};
        for (int i = 0; i < N_SLOTS; i++) {
            uint8_t rec[22];
            encode(unused(), rec, false);    // flash is little endian
            img.insert(img.end(), rec, rec + 22);
        }
        return img;
    }

    // an invisible triangle: tiny, at the origin, facing away from the camera (culled)
    static Tri unused() { return {{0, 0, 0}, {0, 0.01f, 0}, {0.01f, 0, 0}, 0}; }

    static int16_t q88(float v) { return (int16_t)lrintf(v * 256.0f); }

    // encode one triangle; big_endian = true for GPU RAM, false for the flash file
    static void encode(const Tri &t, uint8_t *out, bool big_endian) {
        V3 n = cross(t.b - t.a, t.c - t.a);
        float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        if (len < 1e-9f) n = {0, 0, -1}; else n = {n.x / len, n.y / len, n.z / len};
        uint32_t nx = (uint16_t)q88(n.x) & 0x3FF, ny = (uint16_t)q88(n.y) & 0x3FF, nz = (uint16_t)q88(n.z) & 0x3FF;
        uint32_t packed = (uint32_t)(t.color & 3) << 30 | nz << 20 | ny << 10 | nx;
        uint16_t w[11] = {(uint16_t)q88(t.a.x), (uint16_t)q88(t.a.y), (uint16_t)q88(t.a.z),
                          (uint16_t)q88(t.b.x), (uint16_t)q88(t.b.y), (uint16_t)q88(t.b.z),
                          (uint16_t)q88(t.c.x), (uint16_t)q88(t.c.y), (uint16_t)q88(t.c.z),
                          (uint16_t)(packed & 0xFFFF), (uint16_t)(packed >> 16)};
        for (int i = 0; i < 11; i++) {
            uint8_t hi = w[i] >> 8, lo = w[i] & 0xFF;
            out[2 * i] = big_endian ? hi : lo;
            out[2 * i + 1] = big_endian ? lo : hi;
        }
    }

    // ---- shapes (counter-clockwise seen from outside = normal points outward)
    static void box(std::vector<Tri> &out, V3 c, V3 h, int color) {
        V3 p[8];
        for (int i = 0; i < 8; i++)
            p[i] = {c.x + ((i & 1) ? h.x : -h.x), c.y + ((i & 2) ? h.y : -h.y), c.z + ((i & 4) ? h.z : -h.z)};
        int f[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
        for (auto &q : f) {
            out.push_back({p[q[0]], p[q[1]], p[q[2]], color});
            out.push_back({p[q[0]], p[q[2]], p[q[3]], color});
        }
    }
    static void ship(std::vector<Tri> &out, V3 c, int color) {
        V3 nose = c + V3{0, 0, -1.6f}, l = c + V3{-1.0f, 0, 0.8f}, r = c + V3{1.0f, 0, 0.8f};
        V3 top = c + V3{0, 0.7f, 0.5f}, bot = c + V3{0, -0.1f, 0.5f};
        out.push_back({nose, top, l, color});
        out.push_back({nose, r, top, color});
        out.push_back({l, top, r, color});
        out.push_back({nose, l, bot, color});
        out.push_back({nose, bot, r, color});
        out.push_back({l, r, bot, color});
    }

    // ---- game state
    struct Rock { float lane_x, z; bool alive; };
    std::vector<Rock> rocks;
    float ship_x = 0, ship_target = 0;
    int lane = 1;                // 0, 1, 2
    float speed = 0.35f;         // rock speed per tick
    int tick = 0, score = 0, best = 0;
    bool over = false;
    int spawn_cd = 0;
    uint32_t rng = 12345;
    bool prev_l = false, prev_r = false;
    // camera setup: the GPU's own controls, "pressed" for a few frames at boot.
    // down = tilt the view by 4 degrees per frame, A / B = move the camera closer / farther
    int tilt = getenv("GAME_TILT") ? atoi(getenv("GAME_TILT")) : 6;
    int zoom = getenv("GAME_ZOOM") ? atoi(getenv("GAME_ZOOM")) : 8;   // > 0: A presses, < 0: B presses
    int light = getenv("GAME_LIGHT") ? atoi(getenv("GAME_LIGHT")) : 0; // > 0: X presses, < 0: Y presses (4 deg each)
    int setup_tick = 0;

    static constexpr float LANE_W = 3.2f, NEAR_Z = 5.5f, FAR_Z = -8.0f, Y0 = -1.5f;

    uint32_t rnd() { rng = rng * 1664525u + 1013904223u; return rng >> 8; }

    // gamepad bits the game sends to the GPU this tick: only used to set up the camera
    uint16_t camera_pad() {
        uint16_t bits = 0;
        if (setup_tick < tilt) bits |= 1 << 6;                       // down
        if (setup_tick < zoom) bits |= 1 << 3;                       // A
        if (setup_tick < -zoom) bits |= 1 << 11;                     // B
        if (setup_tick < light) bits |= 1 << 2;                      // X: rotate the light
        if (setup_tick < -light) bits |= 1 << 10;                    // Y
        setup_tick++;
        return bits;
    }

    void reset() { rocks.clear(); lane = 1; ship_x = ship_target = 0; speed = 0.35f; score = 0; over = false; spawn_cd = 0; tick = 0; }

    // one game tick = one GPU frame
    bool autopilot = getenv("GAME_AUTOPILOT") != nullptr;   // for testing: the CPU dodges by itself

    void update(const Uint8 *k) {
        bool l = k[SDL_SCANCODE_LEFT] || k[SDL_SCANCODE_A], r = k[SDL_SCANCODE_RIGHT] || k[SDL_SCANCODE_D];
        if (autopilot) {                     // pick the lane whose nearest rock is farthest away
            float best_d = -1e9f; int best_lane = lane;
            for (int ln = 0; ln < 3; ln++) {
                if (ln < lane - 1 || ln > lane + 1) continue;
                float d = 1e9f;
                for (auto &rk : rocks)
                    if (std::fabs(rk.lane_x - (ln - 1) * LANE_W) < 0.1f && rk.z < NEAR_Z + 1.2f) d = std::fmin(d, NEAR_Z - rk.z);
                if (d > best_d + 0.01f) { best_d = d; best_lane = ln; }
            }
            l = best_lane < lane && !prev_l; r = best_lane > lane && !prev_r;
            if (over) l = r = false;
        }
        if (over) {
            if (k[SDL_SCANCODE_SPACE] || k[SDL_SCANCODE_RETURN]) reset();
            prev_l = l; prev_r = r;
            return;
        }
        if (l && !prev_l && lane > 0) lane--;
        if (r && !prev_r && lane < 2) lane++;
        prev_l = l; prev_r = r;
        ship_target = (lane - 1) * LANE_W;
        ship_x += (ship_target - ship_x) * 0.6f;

        tick++;
        if (tick % 10 == 0) score++;
        speed = 0.35f + 0.01f * (tick / 20);
        if (speed > 0.9f) speed = 0.9f;

        for (auto &rk : rocks) rk.z += speed;
        for (auto &rk : rocks)
            if (rk.alive && rk.z > NEAR_Z - 1.2f && rk.z < NEAR_Z + 1.2f && std::fabs(rk.lane_x - ship_x) < 1.6f) over = true;
        std::vector<Rock> keep;
        for (auto &rk : rocks) if (rk.z < NEAR_Z + 2.0f) keep.push_back(rk);
        rocks = keep;
        if (--spawn_cd <= 0 && rocks.size() < 8) {
            int ln = rnd() % 3;
            rocks.push_back({(ln - 1) * LANE_W, FAR_Z, true});
            if (rnd() % 3 == 0 && rocks.size() < 8) rocks.push_back({(((ln + 1 + rnd() % 2) % 3) - 1) * LANE_W, FAR_Z, true});
            spawn_cd = 6 + rnd() % 5;
        }
        if (over && score > best) best = score;
    }

    // build the scene and write it into GPU RAM
    void draw(std::vector<uint8_t> &ram) {
        std::vector<Tri> t;
        // floor and lane lines (green), slightly below everything
        float fx = LANE_W * 1.5f + 0.4f;
        t.push_back({{-fx, Y0 - 0.6f, FAR_Z - 1}, {-fx, Y0 - 0.6f, NEAR_Z + 1.2f}, {fx, Y0 - 0.6f, NEAR_Z + 1.2f}, 3});
        t.push_back({{-fx, Y0 - 0.6f, FAR_Z - 1}, {fx, Y0 - 0.6f, NEAR_Z + 1.2f}, {fx, Y0 - 0.6f, FAR_Z - 1}, 3});
        for (int i = -1; i <= 1; i += 2) {
            float x = i * LANE_W * 0.5f;
            box(t, {x, Y0 - 0.55f, (FAR_Z + NEAR_Z) / 2 - 0.5f}, {0.08f, 0.05f, (NEAR_Z - FAR_Z) / 2 + 1.5f}, 0);
        }
        for (auto &rk : rocks) {
            float s = 0.9f;
            box(t, {rk.lane_x, Y0 + s - 0.6f, rk.z}, {s, s, s}, over ? 0 : 1);
        }
        ship(t, {ship_x, Y0 - 0.1f, NEAR_Z}, over ? 1 : 0);
        if ((int)t.size() > N_SLOTS) t.resize(N_SLOTS);
        while ((int)t.size() < N_SLOTS) t.push_back(unused());
        for (int i = 0; i < N_SLOTS; i++) encode(t[i], &ram[TRI_BASE + 22 * i], true);
    }

    void title(SDL_Window *win) {
        char s[128];
        if (over) snprintf(s, sizeof s, "TinyGPU Dodge | GAME OVER  score %d  best %d | Space = restart", score, best);
        else snprintf(s, sizeof s, "TinyGPU Dodge | score %d  best %d | arrows = move", score, best);
        if (win) SDL_SetWindowTitle(win, s);
    }
};
