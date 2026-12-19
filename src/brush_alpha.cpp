#include "brush_alpha.h"
#include "stb/stb_image.h"   // stbi_load — already vendored (used by window_icon too)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

// Build the 16x16 preview by nearest-sampling the full bitmap.
void build_preview(AlphaEntry& e) {
    if (e.data.empty() || e.w == 0 || e.h == 0) {
        for (float& p : e.preview) p = 0.0f;
        return;
    }
    for (int py = 0; py < 16; py++) {
        for (int px = 0; px < 16; px++) {
            uint32_t sx = (uint32_t)((px + 0.5f) / 16.0f * e.w);
            uint32_t sy = (uint32_t)((py + 0.5f) / 16.0f * e.h);
            if (sx >= e.w) sx = e.w - 1;
            if (sy >= e.h) sy = e.h - 1;
            e.preview[py * 16 + px] = e.data[sy * e.w + sx];
        }
    }
}

// A procedural preset generated from a normalized (u,v) in [-1,1]^2 (stamp square).
template <typename F>
AlphaEntry make_preset(const char* name, uint32_t res, F fn) {
    AlphaEntry e;
    e.name = name;
    e.w = res;
    e.h = res;
    e.data.resize((size_t)res * res);
    for (uint32_t y = 0; y < res; y++) {
        for (uint32_t x = 0; x < res; x++) {
            float u = ((x + 0.5f) / res) * 2.0f - 1.0f;
            float v = ((y + 0.5f) / res) * 2.0f - 1.0f;
            float a = fn(u, v);
            e.data[y * res + x] = a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a);
        }
    }
    build_preview(e);
    return e;
}

float smoothstep01(float a, float b, float t) {
    if (b - a < 1e-6f) return t >= b ? 1.0f : 0.0f;
    t = (t - a) / (b - a);
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return t * t * (3.0f - 2.0f * t);
}

// Cheap hash-based value noise for the "Grunge" preset.
float hash2(int x, int y) {
    uint32_t h = (uint32_t)(x * 374761393 + y * 668265263);
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (h & 0xFFFFFF) / (float)0xFFFFFF;
}
float value_noise(float u, float v) {
    float fx = u * 6.0f, fy = v * 6.0f;
    int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
    float tx = fx - x0, ty = fy - y0;
    float a = hash2(x0, y0), b = hash2(x0 + 1, y0);
    float c = hash2(x0, y0 + 1), d = hash2(x0 + 1, y0 + 1);
    float sx = tx * tx * (3 - 2 * tx), sy = ty * ty * (3 - 2 * ty);
    return (a + (b - a) * sx) * (1 - sy) + (c + (d - c) * sx) * sy;
}

}  // namespace

void AlphaLibrary::init_builtins() {
    entries.clear();

    // Index 0: Round — no stamp, classic radial brush.
    AlphaEntry round;
    round.name = "Round";
    round.is_round = true;
    for (float& p : round.preview) p = 0.0f;
    // A filled disc preview so the swatch reads as "the default round brush".
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            float u = (x + 0.5f) / 16.0f * 2 - 1, v = (y + 0.5f) / 16.0f * 2 - 1;
            round.preview[y * 16 + x] = std::sqrt(u * u + v * v) < 0.85f ? 1.0f : 0.0f;
        }
    entries.push_back(std::move(round));

    // Soft: radial smooth falloff (a gentler bump than Round's hard-ish core).
    entries.push_back(make_preset("Soft", 128, [](float u, float v) {
        float r = std::sqrt(u * u + v * v);
        return 1.0f - smoothstep01(0.0f, 1.0f, r);
    }));

    // Ring: annulus — 0 at centre and edge, peak at mid radius.
    entries.push_back(make_preset("Ring", 128, [](float u, float v) {
        float r = std::sqrt(u * u + v * v);
        float d = std::fabs(r - 0.6f);
        return 1.0f - smoothstep01(0.0f, 0.28f, d);
    }));

    // Square: filled square (chisel/stamp shape), inscribed in the dab circle so the
    // corners survive the kernels' dist < radius gate (corner distance is m*sqrt(2) of
    // the half-diameter — outer extent must stay under 0.707). Edge band is ~2.5 texels
    // at 256; bilinear sampling in the kernel turns that into clean anti-aliasing.
    entries.push_back(make_preset("Square", 256, [](float u, float v) {
        float m = std::fmax(std::fabs(u), std::fabs(v));
        return 1.0f - smoothstep01(0.685f, 0.705f, m);
    }));

    // Grunge: value noise, edge-faded so it stays inside the dab.
    entries.push_back(make_preset("Grunge", 128, [](float u, float v) {
        float r = std::sqrt(u * u + v * v);
        float edge = 1.0f - smoothstep01(0.7f, 1.0f, r);
        float n = value_noise(u, v);
        n = smoothstep01(0.35f, 0.75f, n);
        return n * edge;
    }));
}

int AlphaLibrary::load_custom(const char* path, const char* display_name) {
    int w = 0, h = 0, ch = 0;
    unsigned char* pixels = stbi_load(path, &w, &h, &ch, 4);
    if (!pixels || w <= 0 || h <= 0) {
        std::printf("[alpha] load failed: %s\n", path ? path : "(null)");
        if (pixels) stbi_image_free(pixels);
        return -1;
    }

    // Colour or not: a pixel counts as coloured when its channels spread past a few
    // steps (JPEG noise on a grey image stays under it), and it takes more than a
    // sprinkle of them (0.2%) to make a decal, so a stray tinted speck doesn't.
    const size_t n = (size_t)w * h;
    size_t coloured = 0;
    bool see_through = false;
    for (size_t i = 0; i < n; i++) {
        const unsigned char* p = pixels + i * 4;
        if (p[3] < 250) see_through = true;
        if (p[3] < 8) continue;
        const int mx = std::max(p[0], std::max(p[1], p[2])), mn = std::min(p[0], std::min(p[1], p[2]));
        if (mx - mn > 12) coloured++;
    }
    const bool decal = coloured * 500 > n;

    // Decals are capped at 1024 on the long side (box-filtered down): they ride the
    // GPU twice (colour + alpha) and the web build's heap is small. Paint lives on the
    // vertices, so a finer image than that would not show anyway.
    uint32_t dw = (uint32_t)w, dh = (uint32_t)h, step = 1;
    if (decal) while (std::max(dw, dh) > 1024) { step *= 2; dw = ((uint32_t)w + step - 1) / step; dh = ((uint32_t)h + step - 1) / step; }

    AlphaEntry e;
    if (display_name && display_name[0]) {
        e.name = display_name;
    } else {
        std::string s = path;
        auto slash = s.find_last_of("/\\");
        e.name = (slash == std::string::npos) ? s : s.substr(slash + 1);
    }
    if (!decal) {
        // An alpha, as before: luminance, the stamp's strength (transparency ignored).
        e.w = (uint32_t)w;
        e.h = (uint32_t)h;
        e.data.resize(n);
        for (size_t i = 0; i < n; i++) {
            const unsigned char* p = pixels + i * 4;
            e.data[i] = (0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]) / 255.0f;
        }
    } else {
        e.w = dw;
        e.h = dh;
        e.own_alpha = see_through;
        e.data.resize((size_t)dw * dh);
        e.rgba.resize((size_t)dw * dh);
        for (uint32_t y = 0; y < dh; y++)
            for (uint32_t x = 0; x < dw; x++) {
                float acc[4] = {0, 0, 0, 0};   // premultiplied sums over the box
                int cnt = 0;
                for (uint32_t sy = y * step; sy < std::min((uint32_t)h, (y + 1) * step); sy++)
                    for (uint32_t sx = x * step; sx < std::min((uint32_t)w, (x + 1) * step); sx++) {
                        const unsigned char* p = pixels + ((size_t)sy * w + sx) * 4;
                        const float a = p[3] / 255.0f;
                        acc[0] += p[0] * a; acc[1] += p[1] * a; acc[2] += p[2] * a; acc[3] += a;
                        cnt++;
                    }
                const float a = acc[3] / cnt;
                auto b = [&](float v) { return (uint32_t)std::min(255.0f, v / cnt + 0.5f); };
                e.rgba[(size_t)y * dw + x] = b(acc[0]) | b(acc[1]) << 8 | b(acc[2]) << 16
                                           | (uint32_t)(a * 255.0f + 0.5f) << 24;
                e.data[(size_t)y * dw + x] = a;
            }
        // The swatch's colours: un-premultiplied, so a soft edge keeps its hue (the
        // preview's grey value already carries how much of it there is).
        for (int py = 0; py < 16; py++)
            for (int px = 0; px < 16; px++) {
                uint32_t sx = std::min(dw - 1, (uint32_t)((px + 0.5f) / 16.0f * dw));
                uint32_t sy = std::min(dh - 1, (uint32_t)((py + 0.5f) / 16.0f * dh));
                const uint32_t c = e.rgba[(size_t)sy * dw + sx];
                const float a = std::max(1e-3f, (c >> 24) / 255.0f);
                auto u = [&](int sh) { return (uint32_t)std::min(255.0f, ((c >> sh) & 255u) / a + 0.5f); };
                e.preview_rgb[py * 16 + px] = u(0) | u(8) << 8 | u(16) << 16 | 0xFF000000u;
            }
    }
    stbi_image_free(pixels);
    build_preview(e);

    std::string logged_name = e.name;
    entries.push_back(std::move(e));
    const AlphaEntry& le = entries.back();
    std::printf("[alpha] loaded %s (%dx%d) as index %d%s\n", logged_name.c_str(), (int)le.w, (int)le.h,
                count() - 1, le.is_decal() ? (le.own_alpha ? " — decal, own transparency" : " — decal, no transparency") : "");
    return count() - 1;
}

// ---- fill-bucket patterns ----

namespace {

// One tile on (u,v) in [0,1)^2. Edges are smoothed over about a texel (e) so bilinear
// sampling across the wrap has no hard seam; every shape here repeats exactly at 1.
template <typename F>
AlphaEntry make_tile(const char* name, uint32_t res, F fn) {
    AlphaEntry e;
    e.name = name;
    e.w = res;
    e.h = res;
    e.data.resize((size_t)res * res);
    const float px = 1.0f / res;
    for (uint32_t y = 0; y < res; y++)
        for (uint32_t x = 0; x < res; x++) {
            float a = fn((x + 0.5f) * px, (y + 0.5f) * px, px);
            e.data[y * res + x] = a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a);
        }
    build_preview(e);
    return e;
}

float fract(float x) { return x - std::floor(x); }
// 1 on the middle half of each period, 0 on the outer half.
float band(float x, float e) { return 1.0f - smoothstep01(0.25f - e, 0.25f + e, std::fabs(fract(x) - 0.5f)); }
// 1 within half_w of each whole number.
float line(float x, float half_w, float e) {
    return 1.0f - smoothstep01(half_w - e, half_w + e, std::fabs(fract(x + 0.5f) - 0.5f));
}

AlphaLibrary build_fill_patterns() {
    AlphaLibrary lib;
    AlphaEntry solid;
    solid.name = "Solid";
    solid.is_round = true;
    for (float& p : solid.preview) p = 1.0f;
    lib.entries.push_back(std::move(solid));

    AlphaEntry grad;   // no bitmap: the bucket lays it along the drag
    grad.name = "Gradient (drag)";
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) grad.preview[y * 16 + x] = (x + 0.5f) / 16.0f;
    lib.entries.push_back(std::move(grad));

    lib.entries.push_back(make_tile("Stripes", 128, [](float u, float, float e) { return band(u, e); }));
    lib.entries.push_back(make_tile("Checks", 128, [](float u, float v, float e) {
        float a = band(u, e), b = band(v, e);
        return a * (1.0f - b) + b * (1.0f - a);
    }));
    lib.entries.push_back(make_tile("Grid", 128, [](float u, float v, float e) {
        return std::fmax(line(u, 0.06f, e), line(v, 0.06f, e));
    }));
    lib.entries.push_back(make_tile("Dots", 128, [](float u, float v, float e) {
        float du = fract(u) - 0.5f, dv = fract(v) - 0.5f;
        return 1.0f - smoothstep01(0.27f - e, 0.27f + e, std::sqrt(du * du + dv * dv));
    }));
    lib.entries.push_back(make_tile("Zigzag", 128, [](float u, float v, float e) {
        // Two chevron bands per tile; the triangle wave keeps both ends of u level.
        float tri = std::fabs(fract(u) - 0.5f);
        return band(2.0f * (v + tri), 3.0f * e);
    }));
    return lib;
}

}  // namespace

const AlphaLibrary& fill_patterns() {
    static const AlphaLibrary lib = build_fill_patterns();
    return lib;
}
