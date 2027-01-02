#include "kit_library.h"
#include <cmath>
#include <functional>

// Every starter part is rings of points joined up: an outline extruded, a profile turned on a lathe, or a section
// carried along a curve. Enough points to sculpt on and for the merge to read, few enough to cost nothing.
namespace {
using Ring = std::vector<Vec3>;
constexpr float kPi = 3.14159265f;

Ring scaled(const Ring& r, float f) {
    Vec3 c(0, 0, 0);
    for (const Vec3& p : r) c = c + p;
    c = c * (1.0f / r.size());
    Ring o;
    for (const Vec3& p : r) o.push_back(c + (p - c) * f);
    return o;
}

// Rings in order, each the same length. `closed` joins the last to the first; else both ends are filled in.
void skin(Mesh& m, std::vector<Ring> rings, bool closed) {
    if (!closed) {
        std::vector<Ring> all;
        for (float f : {0.25f, 0.5f, 0.75f}) all.push_back(scaled(rings.front(), f));
        for (Ring& r : rings) all.push_back(r);
        for (float f : {0.75f, 0.5f, 0.25f}) all.push_back(scaled(rings.back(), f));
        rings = std::move(all);
    }
    const uint32_t base = m.vertex_count(), n = (uint32_t)rings[0].size(), k = (uint32_t)rings.size();
    auto put = [&](const Vec3& p) { m.pos_x.push_back(p.x); m.pos_y.push_back(p.y); m.pos_z.push_back(p.z); };
    for (const Ring& r : rings) for (const Vec3& p : r) put(p);
    const size_t i0 = m.indices.size();
    auto tri = [&](uint32_t a, uint32_t b, uint32_t c) { m.indices.insert(m.indices.end(), {base + a, base + b, base + c}); };
    for (uint32_t r = 0; r + (closed ? 0 : 1) < k; r++)
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t a = r * n + i, b = r * n + (i + 1) % n, c = (r + 1) % k * n + i, d = (r + 1) % k * n + (i + 1) % n;
            tri(a, b, d); tri(a, d, c);
        }
    if (!closed) {
        put(scaled(rings.front(), 0.0f)[0]);
        put(scaled(rings.back(), 0.0f)[0]);
        const uint32_t s = k * n, e = s + 1, l = (k - 1) * n;
        for (uint32_t i = 0; i < n; i++) { tri(s, (i + 1) % n, i); tri(e, l + i, l + (i + 1) % n); }
    }
    // Outward, whichever way round the rings were given.
    double vol = 0;
    for (size_t t = i0; t < m.indices.size(); t += 3)
        vol += m.get_pos(m.indices[t]).dot(m.get_pos(m.indices[t + 1]).cross(m.get_pos(m.indices[t + 2])));
    if (vol < 0) for (size_t t = i0; t < m.indices.size(); t += 3) std::swap(m.indices[t + 1], m.indices[t + 2]);
}

// An outline with each side cut into pieces about `step` long, corners kept.
Ring outline(const std::vector<std::pair<float, float>>& c, float step, const std::function<Vec3(float, float)>& at) {
    Ring o;
    for (size_t i = 0; i < c.size(); i++) {
        const auto a = c[i], b = c[(i + 1) % c.size()];
        const int k = std::max(1, (int)std::lround(std::hypot(b.first - a.first, b.second - a.second) / step));
        for (int j = 0; j < k; j++) {
            const float t = (float)j / k;
            o.push_back(at(a.first + (b.first - a.first) * t, a.second + (b.second - a.second) * t));
        }
    }
    return o;
}

// Rings filled in between the given ones, about `step` apart.
std::vector<Ring> filled(const std::vector<Ring>& key, float step) {
    std::vector<Ring> o;
    for (size_t i = 0; i + 1 < key.size(); i++) {
        float d = 0;
        for (size_t v = 0; v < key[i].size(); v++) d = std::max(d, (key[i + 1][v] - key[i][v]).length());
        const int k = std::max(1, (int)std::lround(d / step));
        for (int j = 0; j < k; j++) {
            Ring r;
            for (size_t v = 0; v < key[i].size(); v++) r.push_back(key[i][v] + (key[i + 1][v] - key[i][v]) * ((float)j / k));
            o.push_back(r);
        }
    }
    o.push_back(key.back());
    return o;
}

using Pts = std::vector<std::pair<float, float>>;

// An outline in the ground plane pushed up through (height, scale) stops.
Mesh stack(const Pts& c, const Pts& stops, float step) {
    Mesh m;
    std::vector<Ring> key;
    for (const auto& s : stops) key.push_back(outline(c, step, [&](float x, float z) { return Vec3(x * s.second, s.first, z * s.second); }));
    // Scaled outlines count their points at full size, so every ring has the same.
    skin(m, filled(key, step), false);
    return m;
}
Pts polygon(int n, float r, float turn = 0.0f) {
    Pts c;
    for (int i = 0; i < n; i++) c.push_back({r * std::cos(turn + 2 * kPi * i / n), r * std::sin(turn + 2 * kPi * i / n)});
    return c;
}
// A side view (x, y) carried across z from -w to w.
void slab(Mesh& m, const Pts& c, float w, float step) {
    skin(m, filled({outline(c, step, [&](float x, float y) { return Vec3(x, y, -w); }),
                    outline(c, step, [&](float x, float y) { return Vec3(x, y, w); })}, step), false);
}
// A closed (radius, height) outline turned all the way round.
Mesh turned(const Pts& c, float step, int round) {
    Mesh m;
    std::vector<Ring> r;
    for (int i = 0; i < round; i++) {
        const float a = 2 * kPi * i / round;
        r.push_back(outline(c, step, [&](float x, float y) { return Vec3(x * std::cos(a), y, x * std::sin(a)); }));
    }
    skin(m, r, true);
    return m;
}
// An oval section carried along a curve in the xy plane: at(t) gives the middle, size(t) its half width (in the
// plane) and half depth.
Mesh carried(int steps, int round, const std::function<Vec3(float)>& at, const std::function<std::pair<float, float>(float)>& size) {
    Mesh m;
    std::vector<Ring> r;
    for (int i = 0; i <= steps; i++) {
        const float t = (float)i / steps, e = 1e-3f;
        const Vec3 d = (at(std::min(1.0f, t + e)) - at(std::max(0.0f, t - e))).normalized(), side(d.y, -d.x, 0), z(0, 0, 1);
        const auto s = size(t);
        Ring ring;
        for (int k = 0; k < round; k++) {
            const float a = 2 * kPi * k / round;
            ring.push_back(at(t) + side * (s.first * std::cos(a)) + z * (s.second * std::sin(a)));
        }
        r.push_back(ring);
    }
    skin(m, r, false);
    return m;
}

// ---- Hard ----
Mesh wedge()   { Mesh m; slab(m, {{-1, 0}, {1, 0}, {1, 0.15f}, {-1, 1}}, 0.7f, 0.14f); return m; }
Mesh plate()   { return stack({{-1, -0.55f}, {-0.85f, -0.7f}, {0.85f, -0.7f}, {1, -0.55f}, {1, 0.55f}, {0.85f, 0.7f}, {-0.85f, 0.7f}, {-1, 0.55f}},
                              {{0, 1}, {0.16f, 1}, {0.26f, 0.9f}}, 0.1f); }
Mesh bolt()    { return stack(polygon(6, 1), {{0, 1}, {0.55f, 1}, {0.7f, 0.84f}}, 0.17f); }
Mesh pipe()    { return turned({{0.68f, 0}, {1, 0}, {1, 1.6f}, {0.68f, 1.6f}}, 0.16f, 40); }
Mesh elbow()   {
    Mesh m = carried(20, 28, [](float t) { const float a = t * kPi * 0.5f; return Vec3(1 - std::cos(a), std::sin(a), 0); },
                     [](float) { return std::make_pair(0.42f, 0.42f); });
    return m;
}
Mesh dome()    {
    Pts stops;
    for (int i = 0; i <= 10; i++) { const float a = kPi * 0.5f * i / 10 * 0.96f; stops.push_back({std::sin(a), std::cos(a)}); }
    return stack(polygon(40, 1), stops, 0.16f);
}
Mesh ring()    { return turned({{0.7f, 0}, {1, 0}, {1, 0.2f}, {0.95f, 0.26f}, {0.75f, 0.26f}, {0.7f, 0.2f}}, 0.09f, 56); }
Mesh louvre()  {
    Mesh m;
    slab(m, {{-1, 0}, {1, 0}, {1, 0.1f}, {-1, 0.1f}}, 0.8f, 0.1f);
    for (int i = 0; i < 4; i++) {
        const float x = -0.78f + 0.45f * i;
        slab(m, {{x - 0.1f, 0.04f}, {x + 0.1f, 0.04f}, {x + 0.34f, 0.3f}, {x + 0.27f, 0.36f}}, 0.68f, 0.09f);
    }
    return m;
}
// ---- Cutters: deep enough to go in by half and still show ----
Mesh slot()    {
    Pts c;
    for (int i = 0; i <= 12; i++) { const float a = -kPi / 2 + kPi * i / 12; c.push_back({0.7f + 0.3f * std::cos(a), 0.3f * std::sin(a)}); }
    for (int i = 0; i <= 12; i++) { const float a = kPi / 2 + kPi * i / 12; c.push_back({-0.7f + 0.3f * std::cos(a), 0.3f * std::sin(a)}); }
    return stack(c, {{0, 1}, {0.6f, 1}}, 0.1f);
}
Mesh hole()    { return stack(polygon(40, 0.6f), {{0, 1}, {1.2f, 1}}, 0.12f); }
Mesh line()    { return stack({{-1, -0.035f}, {1, -0.035f}, {1, 0.035f}, {-1, 0.035f}}, {{0, 1}, {0.14f, 1}}, 0.05f); }
Mesh notch()   { Mesh m; slab(m, {{0, -0.5f}, {0.5f, 0}, {0, 0.5f}, {-0.5f, 0}}, 0.8f, 0.1f); return m; }
// ---- Creature ----
Mesh horn()    { return carried(28, 20, [](float t) { const float a = t * 1.9f; return Vec3(1.1f * (1 - std::cos(a)), 1.1f * std::sin(a) + 0.35f * t, 0); },
                                [](float t) { const float r = 0.34f * std::pow(1 - t, 0.8f) + 0.02f; return std::make_pair(r, r); }); }
Mesh tooth()   { return carried(16, 20, [](float t) { return Vec3(0.14f * t * t, t, 0); },
                                [](float t) { const float r = std::sqrt(std::max(0.0f, 1 - t * t * 0.97f)); return std::make_pair(0.34f * r, 0.26f * r); }); }
Mesh claw()    { return carried(24, 18, [](float t) { const float a = t * 1.5f; return Vec3(0.9f * (1 - std::cos(a)), 0.9f * std::sin(a), 0); },
                                [](float t) { const float r = std::pow(1 - t, 0.65f); return std::make_pair(0.3f * r + 0.012f, 0.15f * r + 0.012f); }); }
Mesh eyeball() { return uv_sphere(40, 20); }
Mesh ear()     { return carried(26, 26, [](float t) { return Vec3(0.25f * t * t, 1.5f * t, 0); },
                                [](float t) { const float w = std::sin(kPi * std::pow(0.1f + 0.895f * t, 0.75f)); return std::make_pair(0.06f + 0.03f * (1 - t), 0.5f * w + 0.015f); }); }
// ---- Shapes ----
Mesh ball()     { Mesh m = icosphere(4); return m; }
Mesh box()      { return box_primitive(12); }
Mesh cylinder() { return cylinder_primitive(32, 8); }
Mesh torus()    { return torus_primitive(32, 16); }
Mesh pyramid()  { return pyramid_primitive(12); }
}

const StarterPart kStarterParts[] = {
    {"Shapes", "Sphere", ball, false, true},   {"Shapes", "Box", box, false, false},
    {"Shapes", "Cylinder", cylinder, false, false}, {"Shapes", "Torus", torus, false, false},
    {"Shapes", "Pyramid", pyramid, false, false},
    {"Hard", "Wedge", wedge, false, false},    {"Hard", "Plate", plate, false, false},
    {"Hard", "Hex bolt", bolt, false, false},  {"Hard", "Pipe", pipe, false, false},
    {"Hard", "Elbow", elbow, false, false},    {"Hard", "Dome", dome, false, false},
    {"Hard", "Ring", ring, false, false},      {"Hard", "Louvre", louvre, false, false},
    {"Cutters", "Slot", slot, true, true},     {"Cutters", "Round hole", hole, true, true},
    {"Cutters", "Panel line", line, true, true}, {"Cutters", "Notch", notch, true, true},
    {"Creature", "Horn", horn, false, false},  {"Creature", "Tooth", tooth, false, false},
    {"Creature", "Claw", claw, false, false},  {"Creature", "Eyeball", eyeball, false, true},
    {"Creature", "Ear", ear, false, false},
};
const int kStarterPartCount = (int)(sizeof kStarterParts / sizeof kStarterParts[0]);
