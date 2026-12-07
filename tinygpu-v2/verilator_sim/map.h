// map.h: a 3D relief map you fly over with the arrow keys (sim.cpp -map).
//
// CPU side (this file):
//   - builds a 1024x1024 island once: height field (fractal noise) + colours by height +
//     hill shading (light baked into the colours, like a printed relief map)
//   - picks 15 colours for it from the VGA PMOD's 64 (greedy, same idea as palette_tool.py)
//   - every GPU frame: cuts a 256x256 window around the camera, dithers it into the GPU's
//     texture, and rebuilds a GRID x GRID mesh whose heights follow the terrain.
// GPU side: TinyGPU v2 renders the textured mesh (palette mod, textured mode).
//
// As in game.h, the CPU writes GPU RAM directly (simulation shortcut), and nothing may leave
// the screen (TinyGPU v2 freezes), so the mesh is a fixed-size square under a fixed camera.
#pragma once
#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

struct MapDemo {
    static const int WORLD = 1024;         // world size in texels
    static const int WIN = 256;            // window = GPU texture size
    static const int GRID = 16;            // GRID x GRID quads = 512 triangles
    static const int N_TRI = GRID * GRID * 2;
    static const uint32_t TEX_BASE = 153600, TRI_BASE = 153600 + 32768;
    static constexpr float HALF = 7.5f;    // mesh spans [-HALF, HALF] in x and z
    static constexpr float HSCALE = 2.2f;  // height of the highest peak

    std::vector<float> height;             // WORLD*WORLD, 0..1 (sea level 0.42)
    std::vector<float> rgb;                // WORLD*WORLD*3, shaded colours
    uint8_t pal[16];                       // 00RRGGBB, index 0 = background
    float pal_rgb[16][3];
    int cam_x = WORLD / 2 - WIN / 2, cam_y = WORLD / 2 - WIN / 2;   // top-left of the window
    int tilt = getenv("MAP_TILT") ? atoi(getenv("MAP_TILT")) : 7;
    int zoom = getenv("MAP_ZOOM") ? atoi(getenv("MAP_ZOOM")) : 8;
    int setup_tick = 0;
    bool autopan = getenv("MAP_AUTOPAN") != nullptr;
    int tick = 0;

    // ---------------------------------------------------------------- world
    static float hash(int x, int y, int s) {
        uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)s * 2246822519u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return ((h ^ (h >> 16)) & 0xFFFFFF) / 16777215.0f;
    }
    static float vnoise(float x, float y, int s) {          // smooth value noise
        int xi = (int)std::floor(x), yi = (int)std::floor(y);
        float fx = x - xi, fy = y - yi;
        fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
        float a = hash(xi, yi, s), b = hash(xi + 1, yi, s), c = hash(xi, yi + 1, s), d = hash(xi + 1, yi + 1, s);
        return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy;
    }

    MapDemo() {
        height.resize(WORLD * WORLD);
        for (int y = 0; y < WORLD; y++)
            for (int x = 0; x < WORLD; x++) {
                float h = 0, amp = 0.5f, fr = 1.0f / 160;
                for (int o = 0; o < 6; o++) { h += amp * vnoise(x * fr, y * fr, o); amp *= 0.5f; fr *= 2; }
                // ridges for mountains
                float r = 1 - std::fabs(2 * vnoise(x / 90.0f, y / 90.0f, 9) - 1);
                h = 0.75f * h + 0.35f * r * r * h;
                // island mask: sea towards the edges
                float dx = (x - WORLD / 2) / (WORLD * 0.5f), dy = (y - WORLD / 2) / (WORLD * 0.5f);
                float m = 1 - std::min(1.0f, std::sqrt(dx * dx + dy * dy));
                h = h * (0.35f + 0.9f * m) - 0.05f;
                height[y * WORLD + x] = std::clamp(h, 0.0f, 1.0f);
            }
        // colours by height, then hill shading from the north-west
        rgb.resize(WORLD * WORLD * 3);
        const float SEA = 0.42f;
        for (int y = 0; y < WORLD; y++)
            for (int x = 0; x < WORLD; x++) {
                float h = height[y * WORLD + x];
                float c[3];
                auto mix = [&](const float a[3], const float b[3], float t) { for (int i = 0; i < 3; i++) c[i] = a[i] + (b[i] - a[i]) * t; };
                static const float deep[3] = {10, 30, 110}, shallow[3] = {40, 120, 200}, sand[3] = {225, 205, 140},
                                   grass[3] = {90, 170, 60}, forest[3] = {30, 100, 40}, rock[3] = {130, 110, 90}, snow[3] = {245, 245, 250};
                // sea: depth bands in exact VGA colours (no dithering noise), like a printed map
                static const float sea1[3] = {0, 0, 170}, sea2[3] = {0, 85, 170}, sea3[3] = {0, 170, 255};
                (void)deep; (void)shallow;
                if (h < SEA * 0.80f) mix(sea1, sea1, 0);
                else if (h < SEA * 0.95f) mix(sea2, sea2, 0);
                else if (h < SEA) mix(sea3, sea3, 0);
                else if (h < SEA + 0.02f) mix(sand, sand, 0);
                else if (h < 0.58f) mix(grass, forest, (h - SEA - 0.02f) / (0.58f - SEA - 0.02f));
                else if (h < 0.72f) mix(forest, rock, (h - 0.58f) / 0.14f);
                else mix(rock, snow, std::min(1.0f, (h - 0.72f) / 0.08f));
                if (h >= SEA) {   // hill shading: dot(surface normal, light)
                    int x1 = std::min(x + 1, WORLD - 1), y1 = std::min(y + 1, WORLD - 1);
                    float gx = (height[y * WORLD + x1] - h) * 90, gy = (height[y1 * WORLD + x] - h) * 90;
                    float nl = (gx * 0.6f + gy * 0.6f + 1) / std::sqrt(gx * gx + gy * gy + 1) / 1.2f;   // light from -x,-y
                    float s = std::clamp(0.55f + 0.6f * (nl - 0.6f) + 0.25f, 0.35f, 1.2f);
                    for (float &v : c) v = std::min(255.0f, v * s);
                }
                for (int i = 0; i < 3; i++) rgb[(y * WORLD + x) * 3 + i] = c[i];
            }
        choose_palette();
    }

    // greedy pick of 15 colours from the 64 VGA colours (sampled over the whole world)
    void choose_palette() {
        std::vector<int> sample;
        for (int i = 0; i < WORLD * WORLD; i += 37) sample.push_back(i);
        std::vector<float> best(sample.size(), 1e30f);
        std::vector<int> chosen;
        auto vga = [](int code, int ch) { return ((code >> (4 - 2 * ch)) & 3) * 85.0f; };
        for (int k = 0; k < 15; k++) {
            double best_cost = 1e300; int best_c = -1;
            for (int code = 0; code < 64; code++) {
                if (std::find(chosen.begin(), chosen.end(), code) != chosen.end()) continue;
                double cost = 0;
                for (size_t i = 0; i < sample.size(); i++) {
                    const float *p = &rgb[sample[i] * 3];
                    float d = 0; for (int ch = 0; ch < 3; ch++) { float e = p[ch] - vga(code, ch); d += e * e; }
                    cost += std::min(best[i], d);
                }
                if (cost < best_cost) { best_cost = cost; best_c = code; }
            }
            chosen.push_back(best_c);
            for (size_t i = 0; i < sample.size(); i++) {
                const float *p = &rgb[sample[i] * 3];
                float d = 0; for (int ch = 0; ch < 3; ch++) { float e = p[ch] - vga(best_c, ch); d += e * e; }
                best[i] = std::min(best[i], d);
            }
        }
        pal[0] = 0;
        for (int k = 0; k < 15; k++) pal[k + 1] = (uint8_t)chosen[k];
        for (int k = 0; k < 16; k++) for (int ch = 0; ch < 3; ch++) pal_rgb[k][ch] = vga(pal[k], ch);
    }

    // ---------------------------------------------------------------- GPU data
    float h_at(int wx, int wy) const {
        wx = std::clamp(wx, 0, WORLD - 1); wy = std::clamp(wy, 0, WORLD - 1);
        return height[wy * WORLD + wx];
    }
    float y_of(float h) const { return (std::max(h, 0.42f) - 0.42f) * HSCALE / 0.58f - 1.2f; }   // sea is flat

    // window -> 4-bit texels (Floyd-Steinberg onto palette entries 1..15), RAM byte order
    void texture(uint8_t *out) const {
        static std::vector<float> work(WIN * WIN * 3);
        for (int y = 0; y < WIN; y++)
            for (int x = 0; x < WIN; x++)
                for (int ch = 0; ch < 3; ch++) work[(y * WIN + x) * 3 + ch] = rgb[((cam_y + y) * WORLD + cam_x + x) * 3 + ch];
        static std::vector<uint8_t> idx(WIN * WIN);
        for (int y = 0; y < WIN; y++)
            for (int x = 0; x < WIN; x++) {
                float *p = &work[(y * WIN + x) * 3];
                int bi = 1; float bd = 1e30f;
                for (int k = 1; k < 16; k++) {
                    float d = 0; for (int ch = 0; ch < 3; ch++) { float e = p[ch] - pal_rgb[k][ch]; d += e * e; }
                    if (d < bd) { bd = d; bi = k; }
                }
                idx[y * WIN + x] = bi;
                for (int ch = 0; ch < 3; ch++) {
                    float err = (p[ch] - pal_rgb[bi][ch]) * 0.75f;   // damped: less speckle in flat areas
                    if (x + 1 < WIN) work[(y * WIN + x + 1) * 3 + ch] += err * 7 / 16;
                    if (y + 1 < WIN) {
                        if (x > 0) work[((y + 1) * WIN + x - 1) * 3 + ch] += err * 3 / 16;
                        work[((y + 1) * WIN + x) * 3 + ch] += err * 5 / 16;
                        if (x + 1 < WIN) work[((y + 1) * WIN + x + 1) * 3 + ch] += err * 1 / 16;
                    }
                }
            }
        // GPU RAM: byte (v*128 + u/2) = texel[u|1] << 4 | texel[u & ~1]
        for (int v = 0; v < WIN; v++)
            for (int u = 0; u < WIN; u += 2) out[v * 128 + u / 2] = idx[v * WIN + u + 1] << 4 | idx[v * WIN + u];
    }

    // one textured triangle in the flash byte order (as OBJconverter writes it)
    static void tri_flash(uint8_t *o, const float v[3][3], const uint8_t uv[3][2]) {
        float e1[3], e2[3], n[3];
        for (int i = 0; i < 3; i++) { e1[i] = v[1][i] - v[0][i]; e2[i] = v[2][i] - v[0][i]; }
        n[0] = e1[1] * e2[2] - e1[2] * e2[1]; n[1] = e1[2] * e2[0] - e1[0] * e2[2]; n[2] = e1[0] * e2[1] - e1[1] * e2[0];
        float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (float &c : n) c = len > 0 ? c / len : 0;
        int k = 0;
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) { int16_t q = (int16_t)lrintf(v[i][j] * 256); o[k++] = q & 0xFF; o[k++] = (q >> 8) & 0xFF; }
        uint32_t nx = (uint16_t)lrintf(n[0] * 256) & 0x3FF, ny = (uint16_t)lrintf(n[1] * 256) & 0x3FF, nz = (uint16_t)lrintf(n[2] * 256) & 0x3FF;
        uint32_t packed = nz << 20 | ny << 10 | nx;
        for (int i = 0; i < 4; i++) o[k++] = (packed >> (8 * i)) & 0xFF;
        for (int i = 0; i < 3; i++) { o[k++] = uv[i][0]; o[k++] = uv[i][1]; }
    }

    // mesh in flash byte order: GRID x GRID quads over the window, heights from the terrain
    void mesh(std::vector<uint8_t> &out) const {
        out.resize(N_TRI * 28);
        int t = 0;
        auto vert = [&](int gx, int gz, float v[3], uint8_t uv[2]) {
            int tx = gx * (WIN - 1) / GRID, tz = gz * (WIN - 1) / GRID;   // texel inside the window
            v[0] = -HALF + 2 * HALF * gx / GRID;
            v[2] = -HALF + 2 * HALF * gz / GRID;
            v[1] = y_of(h_at(cam_x + tx, cam_y + tz));
            uv[0] = (uint8_t)tx; uv[1] = (uint8_t)tz;
        };
        for (int gz = 0; gz < GRID; gz++)
            for (int gx = 0; gx < GRID; gx++) {
                float a[3], b[3], c[3], d[3]; uint8_t ua[2], ub[2], uc[2], ud[2];
                vert(gx, gz, a, ua); vert(gx + 1, gz, b, ub); vert(gx + 1, gz + 1, c, uc); vert(gx, gz + 1, d, ud);
                float t1[3][3] = {{a[0], a[1], a[2]}, {c[0], c[1], c[2]}, {b[0], b[1], b[2]}};
                uint8_t u1[3][2] = {{ua[0], ua[1]}, {uc[0], uc[1]}, {ub[0], ub[1]}};
                float t2[3][3] = {{a[0], a[1], a[2]}, {d[0], d[1], d[2]}, {c[0], c[1], c[2]}};
                uint8_t u2[3][2] = {{ua[0], ua[1]}, {ud[0], ud[1]}, {uc[0], uc[1]}};
                tri_flash(&out[28 * t++], t1, u1);
                tri_flash(&out[28 * t++], t2, u2);
            }
    }

    // flash image: header (textured + palette) + palette + texture + triangles
    std::vector<uint8_t> flash_image() const {
        std::vector<uint8_t> img = {uint8_t(N_TRI & 0xFF), uint8_t(N_TRI >> 8), 3};
        img.insert(img.end(), pal, pal + 16);
        std::vector<uint8_t> tex(32768), ramtex(32768);
        texture(ramtex.data());
        for (int i = 0; i < 32768; i += 2) { tex[i] = ramtex[i + 1]; tex[i + 1] = ramtex[i]; }   // flash pairs are swapped
        img.insert(img.end(), tex.begin(), tex.end());
        std::vector<uint8_t> m; mesh(m);
        img.insert(img.end(), m.begin(), m.end());
        return img;
    }

    // ---------------------------------------------------------------- per frame
    uint16_t camera_pad() {
        uint16_t bits = 0;
        if (setup_tick < tilt) bits |= 1 << 6;     // down: tilt
        if (setup_tick < zoom) bits |= 1 << 3;     // A: closer
        setup_tick++;
        return bits;
    }

    void update(const Uint8 *k) {
        const int STEP = 6;
        int dx = 0, dy = 0;
        if (k[SDL_SCANCODE_LEFT] || k[SDL_SCANCODE_A]) dx -= STEP;
        if (k[SDL_SCANCODE_RIGHT] || k[SDL_SCANCODE_D]) dx += STEP;
        if (k[SDL_SCANCODE_UP] || k[SDL_SCANCODE_W]) dy -= STEP;
        if (k[SDL_SCANCODE_DOWN] || k[SDL_SCANCODE_S]) dy += STEP;
        if (autopan) {   // test: circle around the island centre
            float a = tick * 0.08f;
            int tx = WORLD / 2 - WIN / 2 + (int)(180 * std::cos(a)), ty = WORLD / 2 - WIN / 2 + (int)(180 * std::sin(a));
            dx = std::clamp(tx - cam_x, -STEP * 4, STEP * 4); dy = std::clamp(ty - cam_y, -STEP * 4, STEP * 4);
        }
        cam_x = std::clamp(cam_x + dx, 0, WORLD - WIN);
        cam_y = std::clamp(cam_y + dy, 0, WORLD - WIN);
        tick++;
    }

    // write the window into GPU RAM: texture as is, triangles with byte pairs swapped (the
    // GPU's flash->RAM copy turns the little-endian file into big-endian words)
    void draw(std::vector<uint8_t> &ram) const {
        texture(&ram[TEX_BASE]);
        std::vector<uint8_t> m; mesh(m);
        for (size_t i = 0; i < m.size(); i += 2) { ram[TRI_BASE + i] = m[i + 1]; ram[TRI_BASE + i + 1] = m[i]; }
    }

    void title(SDL_Window *win) const {
        char s[128];
        snprintf(s, sizeof s, "TinyGPU Map | x %d  y %d | arrows / WASD = fly", cam_x + WIN / 2, cam_y + WIN / 2);
        if (win) SDL_SetWindowTitle(win, s);
    }
};
