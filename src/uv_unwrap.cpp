#include "uv_unwrap.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <unordered_map>

float uv_used(const RetopoMesh& rm, const UvLayout& L) {
    double used = 0.0;
    for (uint32_t f = 0; f < rm.face_count(); f++) {
        if (L.face_chart[f] >= L.charts) continue;
        const uint32_t o = rm.face_off[f], m = rm.face_size(f);
        double a2 = 0.0;
        for (uint32_t j = 0; j < m; j++) {
            const uint32_t a = o + j, b = o + (j + 1) % m;
            a2 += (double)L.uv[2 * a] * L.uv[2 * b + 1] - (double)L.uv[2 * b] * L.uv[2 * a + 1];
        }
        used += std::fabs(a2) * 0.5;
    }
    return (float)std::min(1.0, used);
}

// ---- The mouth's island ----

RetopoMesh uv_mesh(const RetopoMesh& rm, const UvLayout& L) {
    if (L.mouth_faces) {
        RetopoMesh with = retopo_with_mouth(rm);
        if (with.face_count() == rm.face_count() + L.mouth_faces) return with;
    }
    return rm;
}

bool uv_mouth_place(const UvLayout& L, float m[6]) {
    // Least squares over the corners: it's only ever moved, turned and scaled, so this is exact.
    const size_t n = L.mouth_faces * (size_t)4;
    if (!n || L.mouth_sheet.size() != 2 * n || L.uv.size() < 2 * n) return false;
    const float* q = L.uv.data() + L.uv.size() - 2 * n;
    double mx = 0, my = 0, mu = 0, mv = 0;
    for (size_t i = 0; i < n; i++) { mx += L.mouth_sheet[2 * i]; my += L.mouth_sheet[2 * i + 1]; mu += q[2 * i]; mv += q[2 * i + 1]; }
    mx /= n; my /= n; mu /= n; mv /= n;
    double xx = 0, xy = 0, yy = 0, xu = 0, yu = 0, xv = 0, yv = 0;
    for (size_t i = 0; i < n; i++) {
        const double x = L.mouth_sheet[2 * i] - mx, y = L.mouth_sheet[2 * i + 1] - my, u = q[2 * i] - mu, v = q[2 * i + 1] - mv;
        xx += x * x; xy += x * y; yy += y * y; xu += x * u; yu += y * u; xv += x * v; yv += y * v;
    }
    const double d = xx * yy - xy * xy;
    if (!(d > 1e-20)) return false;
    const double a = (xu * yy - yu * xy) / d, b = (yu * xx - xu * xy) / d, c = (xv * yy - yv * xy) / d, e = (yv * xx - xv * xy) / d;
    m[0] = (float)a; m[1] = (float)b; m[2] = (float)(mu - a * mx - b * my);
    m[3] = (float)c; m[4] = (float)e; m[5] = (float)(mv - c * mx - e * my);
    return true;
}

void uv_mouth_drop(UvLayout& L) {
    if (!L.mouth_faces) return;
    L.uv.resize(L.uv.size() - L.mouth_faces * (size_t)8);
    L.face_chart.resize(L.face_chart.size() - L.mouth_faces);
    L.mouth_faces = 0;
    L.mouth_sheet.clear();
    L.charts--;
    if (L.names.size() > L.charts) L.names.resize(L.charts);
    if (L.needs_cut.size() > L.charts) L.needs_cut.resize(L.charts);
    if (L.pins.size() > L.charts) L.pins.resize(L.charts);
}

bool uv_mouth_put(const RetopoMesh& rm, UvLayout& L, const float m[6]) {
    const MouthPocket& p = retopo_mouth_pocket(rm);
    std::string name = L.mouth_faces && L.names.size() == L.charts ? L.names.back() : std::string("Mouth");
    const bool pin = L.mouth_faces && L.pinned(L.charts - 1);
    uv_mouth_drop(L);
    if (!p.closed || p.quads.empty() || !L.fits(rm)) return false;
    L.mouth_faces = (uint32_t)(p.quads.size() / 4);
    for (uint32_t i : p.quads) {
        const float x = p.sheet.uv[2 * i], y = p.sheet.uv[2 * i + 1];
        L.mouth_sheet.push_back(x);
        L.mouth_sheet.push_back(y);
        L.uv.push_back(m[0] * x + m[1] * y + m[2]);
        L.uv.push_back(m[3] * x + m[4] * y + m[5]);
    }
    L.names.resize(L.charts);
    L.names.push_back(std::move(name));
    if (!L.needs_cut.empty()) { L.needs_cut.resize(L.charts, 0); L.needs_cut.push_back(0); }
    if (pin || !L.pins.empty()) { L.pins.resize(L.charts, 0); L.pins.push_back(pin); }
    L.face_chart.insert(L.face_chart.end(), L.mouth_faces, L.charts++);
    return true;
}

bool uv_mouth_sync(const RetopoMesh& rm, UvLayout& L, bool add) {
    if (L.empty() || !L.fits(rm) || (!add && !L.mouth_faces)) return false;
    const MouthPocket& p = retopo_mouth_pocket(rm);
    if (!p.closed || p.quads.empty()) {
        if (!L.mouth_faces) return false;
        uv_mouth_drop(L);
        return true;
    }
    bool same = L.mouth_faces * (size_t)4 == p.quads.size() && L.mouth_sheet.size() == 2 * p.quads.size();
    // Within a hair: another build of Chisel may work the sheet out a last digit off, and that's no change.
    for (size_t i = 0; same && i < p.quads.size(); i++)
        same = std::fabs(L.mouth_sheet[2 * i] - p.sheet.uv[2 * p.quads[i]]) < 1e-5f
            && std::fabs(L.mouth_sheet[2 * i + 1] - p.sheet.uv[2 * p.quads[i] + 1]) < 1e-5f;
    if (same) return false;
    float m[6];
    if (!uv_mouth_place(L, m)) {
        // New: the sheet as it is, but its faces must run counter-clockwise, like every island's.
        double a2 = 0.0;
        for (size_t q = 0; q < p.quads.size(); q += 4)
            for (int j = 0; j < 4; j++) {
                const float *a = &p.sheet.uv[2 * p.quads[q + j]], *b = &p.sheet.uv[2 * p.quads[q + (j + 1) % 4]];
                a2 += (double)a[0] * b[1] - (double)b[0] * a[1];
            }
        const float id[6] = {a2 < 0.0 ? -1.0f : 1.0f, 0, 0, 0, 1, 0};
        std::copy(id, id + 6, m);
    }
    return uv_mouth_put(rm, L, m);
}

uint64_t uv_topology_key(const RetopoMesh& rm) {
    // FNV-1a over the corner lists and the face boundaries: two meshes with the same
    // vertex ids in the same faces get the same key, whatever their positions.
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](uint32_t x) { for (int i = 0; i < 4; i++) { h ^= (x >> (8 * i)) & 0xff; h *= 1099511628211ull; } };
    for (uint32_t i : rm.faces) mix(i);
    for (uint32_t i : rm.face_off) mix(i);
    return h;
}

uint64_t uv_seam_key(const RetopoMesh& rm) {
    std::vector<uint32_t> e;
    retopo_seam_edges(rm, e);
    uint64_t h = 1469598103934665603ull;
    for (uint32_t i : e) for (int b = 0; b < 4; b++) { h ^= (i >> (8 * b)) & 0xff; h *= 1099511628211ull; }
    return h;
}

// Ear-clip face f into triangles, as corner positions within the face (0..k-1), in the
// face's own plane (Newell normal). Quads are most of a retopo mesh, but the eraser
// merges faces into bigger, sometimes concave ones, and a fan would fold those.
static void triangulate(const RetopoMesh& rm, uint32_t f, std::vector<uint32_t>& out) {
    const uint32_t* c = rm.face(f);
    const uint32_t k = rm.face_size(f);
    Vec3 n;
    for (uint32_t j = 0; j < k; j++) {
        const Vec3& a = rm.v[c[j]];
        const Vec3& b = rm.v[c[(j + 1) % k]];
        n += Vec3((a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y));
    }
    std::vector<uint32_t> ring(k);
    for (uint32_t j = 0; j < k; j++) ring[j] = j;
    auto convex = [&](uint32_t a, uint32_t b, uint32_t d) {
        return (rm.v[c[b]] - rm.v[c[a]]).cross(rm.v[c[d]] - rm.v[c[b]]).dot(n) > 0.0f;
    };
    auto inside = [&](uint32_t p, uint32_t a, uint32_t b, uint32_t d) {
        const Vec3& P = rm.v[c[p]];
        return (rm.v[c[b]] - rm.v[c[a]]).cross(P - rm.v[c[a]]).dot(n) >= 0.0f &&
               (rm.v[c[d]] - rm.v[c[b]]).cross(P - rm.v[c[b]]).dot(n) >= 0.0f &&
               (rm.v[c[a]] - rm.v[c[d]]).cross(P - rm.v[c[d]]).dot(n) >= 0.0f;
    };
    while (ring.size() > 3) {
        const size_t m = ring.size();
        size_t ear = m;
        for (size_t i = 0; i < m && ear == m; i++) {
            const uint32_t a = ring[(i + m - 1) % m], b = ring[i], d = ring[(i + 1) % m];
            if (!convex(a, b, d)) continue;
            bool clear = true;
            for (size_t j = 0; j < m && clear; j++) {
                const uint32_t p = ring[j];
                if (p != a && p != b && p != d && inside(p, a, b, d)) clear = false;
            }
            if (clear) ear = i;
        }
        if (ear == m) ear = 0;   // nothing clean (a twisted face): clip anyway, it still covers it
        out.push_back(ring[(ear + m - 1) % m]);
        out.push_back(ring[ear]);
        out.push_back(ring[(ear + 1) % m]);
        ring.erase(ring.begin() + ear);
    }
    out.insert(out.end(), ring.begin(), ring.end());
}

// One island laid flat by least-squares conformal maps: every triangle keeps its angles
// as well as it can, and the island's outer border goes wherever that puts it; holes
// hold their outline (below), then rounds that weigh the worst triangles more spread
// the strain over all the edges. Two vertices are pinned (the pair farthest apart, on
// the border if there is one), the rest solved by conjugate gradients from a flat
// projection as the first guess.
// `tris` are triangle numbers into wv (3 vertex copies each); positions are pos[orig[copy]].
// Writes uv (2 per copy) for the island's copies, in mesh units.
struct LscmResult { bool closed = false; bool mirrored = false; uint32_t folds = 0; };
constexpr double kHoleMinRound = 0.05;   // 1 = a circle; under this a border loop is a slit, not a hole
constexpr double kHoleWeight   = 0.5;    // a fan triangle's edges, in cotangent terms: a neat 45 degree corner's
constexpr int    kArapRounds   = 30, kEvenFrom = 6;
constexpr double kEvenPow      = 4.0, kEvenMax = 100.0;

static LscmResult lscm(const std::vector<Vec3>& pos, const std::vector<uint32_t>& orig,
                       const std::vector<uint32_t>& wv, const std::vector<uint32_t>& tris, std::vector<float>& uv) {
    LscmResult res;
    if (tris.empty()) return res;
    // The island's copies, numbered 0..n-1.
    std::map<uint32_t, uint32_t> local;
    std::vector<uint32_t> copy;
    for (uint32_t t : tris)
        for (int j = 0; j < 3; j++)
            if (local.emplace(wv[3 * t + j], (uint32_t)copy.size()).second) copy.push_back(wv[3 * t + j]);
    uint32_t n = (uint32_t)copy.size();
    const uint32_t n_real = n;
    std::vector<Vec3> hole_mid;   // past the real copies: one made-up vertex per filled hole
    auto P = [&](uint32_t i) { return i < n_real ? pos[orig[copy[i]]] : hole_mid[i - n_real]; };

    // Its border: edges only one triangle uses. A piece with none (closed) can't lie flat;
    // a ring or a tube can (as a flat ring, its inner loop held open like any hole).
    std::map<uint64_t, int> edge_use;
    for (uint32_t t : tris)
        for (int j = 0; j < 3; j++) {
            const uint32_t a = local[wv[3 * t + j]], b = local[wv[3 * t + (j + 1) % 3]];
            edge_use[((uint64_t)std::min(a, b) << 32) | std::max(a, b)]++;
        }
    std::vector<uint8_t> border(n, 0);
    for (const auto& e : edge_use)
        if (e.second == 1) border[(uint32_t)(e.first >> 32)] = border[(uint32_t)e.first] = 1;

    // Holes (an eye socket, a nostril) are just more free border to the solve, and nothing
    // resists a free border closing up: the rim would crunch into the hole and fold. So
    // each one is filled for the solve, with a fan from a made-up vertex at its middle,
    // which holds its true outline like any other surface and is dropped afterwards. The
    // loop with the most area is the outside and stays free. A slit has no area (both
    // sides of the cut lie together) and is there to open, so it's left alone too.
    std::vector<uint32_t> border_next(n, ~0u);
    for (uint32_t t : tris)
        for (int j = 0; j < 3; j++) {
            const uint32_t a = local[wv[3 * t + j]], b = local[wv[3 * t + (j + 1) % 3]];
            if (edge_use[((uint64_t)std::min(a, b) << 32) | std::max(a, b)] == 1) border_next[a] = b;
        }
    struct Fan { uint32_t mid, a, b; };
    std::vector<Fan> fans;
    {
        struct Loop { std::vector<uint32_t> v; double perim = 0.0, area = 0.0; };
        std::vector<Loop> loops;
        std::vector<uint8_t> walked(n, 0);
        for (uint32_t s = 0; s < n; s++) {
            if (border_next[s] == ~0u || walked[s]) continue;
            Loop L;
            Vec3 vec;
            uint32_t i = s;
            while (i != ~0u && !walked[i]) {
                walked[i] = 1;
                L.v.push_back(i);
                const uint32_t nx = border_next[i];
                if (nx == ~0u) break;
                L.perim += (P(nx) - P(i)).length();
                vec += (P(i) - P(s)).cross(P(nx) - P(s));
                i = nx;
            }
            if (i != s || L.v.size() < 3) continue;   // didn't close (two loops touching at a vertex)
            L.area = 0.5 * vec.length();
            loops.push_back(std::move(L));
        }
        size_t outer = 0;
        for (size_t i = 1; i < loops.size(); i++) if (loops[i].area > loops[outer].area) outer = i;
        for (size_t i = 0; i < loops.size(); i++) {
            const Loop& L = loops[i];
            if (i == outer || 12.566370614 * L.area / std::max(1e-20, L.perim * L.perim) < kHoleMinRound) continue;
            Vec3 c;
            for (uint32_t v : L.v) c += P(v);
            hole_mid.push_back(c * (1.0f / (float)L.v.size()));
            const uint32_t mid = n++;
            for (size_t j = 0; j < L.v.size(); j++)
                fans.push_back({mid, L.v[j], L.v[(j + 1) % L.v.size()]});
        }
        border.resize(n, 0);
    }

    // First guess: projected onto the island's mean plane, seen from the side its faces
    // face (so it isn't mirrored).
    Vec3 nsum, mid;
    for (uint32_t i = 0; i < n; i++) mid += P(i);
    mid = mid * (1.0f / (float)n);
    for (uint32_t t : tris) {
        const Vec3 a = pos[orig[wv[3 * t]]], b = pos[orig[wv[3 * t + 1]]], d = pos[orig[wv[3 * t + 2]]];
        nsum += (b - a).cross(d - a);
    }
    Vec3 nz = nsum.length() > 1e-20f ? nsum.normalized() : Vec3(0, 0, 1);
    Vec3 ax = std::fabs(nz.x) < 0.9f ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
    ax = (ax - nz * ax.dot(nz)).normalized();
    const Vec3 ay = nz.cross(ax);
    std::vector<double> x(2 * (size_t)n);   // u's, then v's
    for (uint32_t i = 0; i < n; i++) { x[i] = (P(i) - mid).dot(ax); x[n + i] = (P(i) - mid).dot(ay); }

    // Pins: the farthest pair (two sweeps), among border vertices if there are any.
    const bool any_border = std::find(border.begin(), border.end(), 1) != border.end();
    res.closed = !any_border;
    auto far_from = [&](uint32_t from) {
        uint32_t best = from; float bd = -1.0f;
        for (uint32_t i = 0; i < n; i++) {
            if (any_border && !border[i]) continue;
            const float d = (P(i) - P(from)).length();
            if (d > bd) { bd = d; best = i; }
        }
        return best;
    };
    uint32_t start = 0;
    for (uint32_t i = 0; i < n; i++) if (border[i]) { start = i; break; }
    const uint32_t p0 = far_from(start), p1 = far_from(p0);

    // Each triangle in its own plane: corners q0 = (0,0), q1 = (|e|,0), q2 above the
    // x axis. Conformal means sum_j W_j U_j = 0 (complex), W_j the edge opposite corner j
    // (q_{j+2} - q_{j+1}), U_j = u_j + i v_j; weighted by 1/sqrt(area) so each triangle
    // counts by its size. Two real rows per triangle.
    struct Row { uint32_t c[3]; double a[3], b[3], qx[3], qy[3], w[3]; };
    std::vector<Row> rows;
    rows.reserve(tris.size() + fans.size());
    // A hole's fan runs against the rim's direction: the rim goes round the island's side.
    auto add_row = [&](uint32_t c0, uint32_t c1, uint32_t c2, bool fill) {
        Row r;
        r.c[0] = c0; r.c[1] = c1; r.c[2] = c2;
        Vec3 Q[3];
        for (int j = 0; j < 3; j++) Q[j] = P(r.c[j]);
        const Vec3 e1 = Q[1] - Q[0], e2 = Q[2] - Q[0];
        const double l1 = e1.length();
        const Vec3 nn = e1.cross(e2);
        if (l1 < 1e-12 || nn.length() < 1e-14f) return;   // degenerate: no say
        const Vec3 xa = e1 * (float)(1.0 / l1), ya = nn.normalized().cross(xa);
        const double qx[3] = {0.0, l1, e2.dot(xa)}, qy[3] = {0.0, 0.0, e2.dot(ya)};
        const double s = 1.0 / std::sqrt(l1 * qy[2]);
        for (int j = 0; j < 3; j++) {
            const int a = (j + 1) % 3, b = (j + 2) % 3;
            r.a[j] = (qx[b] - qx[a]) * s;
            r.b[j] = (qy[b] - qy[a]) * s;
            r.qx[j] = qx[j];
            r.qy[j] = qy[j];
            // The cotangent of the angle at corner j: the weight of the edge facing it.
            const double ux = qx[a] - qx[j], uy = qy[a] - qy[j], vx = qx[b] - qx[j], vy = qy[b] - qy[j];
            r.w[j] = 0.5 * (ux * vx + uy * vy) / std::max(1e-300, ux * vy - uy * vx);
            // A fan's triangles are slivers more often than not, and a sliver's cotangent
            // is huge: a plain even weight, so no one spoke runs the show.
            if (fill) r.w[j] = kHoleWeight;
        }
        rows.push_back(r);
    };
    for (uint32_t t : tris) add_row(local[wv[3 * t]], local[wv[3 * t + 1]], local[wv[3 * t + 2]], false);
    for (const Fan& f : fans) add_row(f.b, f.a, f.mid, true);
    // M = AᵀA applied to y, as rows of A: re = sum a u - b v, im = sum b u + a v.
    auto apply = [&](const std::vector<double>& y, std::vector<double>& out) {
        std::fill(out.begin(), out.end(), 0.0);
        for (const Row& r : rows) {
            double re = 0.0, im = 0.0;
            for (int j = 0; j < 3; j++) {
                re += r.a[j] * y[r.c[j]] - r.b[j] * y[n + r.c[j]];
                im += r.b[j] * y[r.c[j]] + r.a[j] * y[n + r.c[j]];
            }
            for (int j = 0; j < 3; j++) {
                out[r.c[j]]     += r.a[j] * re + r.b[j] * im;
                out[n + r.c[j]] += -r.b[j] * re + r.a[j] * im;
            }
        }
    };
    std::vector<double> diag(2 * (size_t)n, 0.0);
    for (const Row& r : rows)
        for (int j = 0; j < 3; j++) {
            const double d = r.a[j] * r.a[j] + r.b[j] * r.b[j];
            diag[r.c[j]] += d;
            diag[n + r.c[j]] += d;
        }
    // Fixed: the pins, and any vertex only degenerate triangles touch (no equation).
    std::vector<uint8_t> fixed(2 * (size_t)n, 0);
    fixed[p0] = fixed[n + p0] = fixed[p1] = fixed[n + p1] = 1;
    for (size_t i = 0; i < diag.size(); i++) if (diag[i] <= 0.0) fixed[i] = 1;

    // Preconditioned conjugate gradients on the free entries.
    std::vector<double> r(2 * (size_t)n), z(r.size()), p(r.size()), Ap(r.size());
    apply(x, r);
    for (size_t i = 0; i < r.size(); i++) r[i] = fixed[i] ? 0.0 : -r[i];
    for (size_t i = 0; i < r.size(); i++) z[i] = fixed[i] ? 0.0 : r[i] / diag[i];
    p = z;
    double rz = 0.0, r0 = 0.0;
    for (size_t i = 0; i < r.size(); i++) { rz += r[i] * z[i]; r0 += r[i] * r[i]; }
    const uint32_t max_it = std::max(200u, 4u * n);
    for (uint32_t it = 0; it < max_it && r0 > 0.0; it++) {
        apply(p, Ap);
        double pAp = 0.0;
        for (size_t i = 0; i < p.size(); i++) if (!fixed[i]) pAp += p[i] * Ap[i];
        if (pAp <= 0.0) break;
        const double al = rz / pAp;
        double rr = 0.0;
        for (size_t i = 0; i < p.size(); i++) {
            if (fixed[i]) continue;
            x[i] += al * p[i];
            r[i] -= al * Ap[i];
            rr += r[i] * r[i];
        }
        if (rr < 1e-16 * r0) break;
        double rz2 = 0.0;
        for (size_t i = 0; i < r.size(); i++) {
            z[i] = fixed[i] ? 0.0 : r[i] / diag[i];
            rz2 += r[i] * z[i];
        }
        const double be = rz2 / rz;
        rz = rz2;
        for (size_t i = 0; i < p.size(); i++) p[i] = fixed[i] ? 0.0 : z[i] + be * p[i];
    }

    // Conformal alone isn't enough on a dome (a face, the back of a head): a curved cap has
    // a whole family of conformal flattenings, like shining a light on it from different
    // spots, and they score alike, so the solve settles on a lopsided one, big on one
    // side and shrinking toward the other like a road into the horizon (2026-10-26,
    // Goggins: one half 1.75x the other). As-rigid-as-possible fixes the sizes: each
    // triangle is held to the nearest turned copy of its true shape (local step), then
    // the vertices are re-solved to fit those (global step, the cotangent Laplacian).
    // Started from the conformal map, a few rounds settle it.
    if (!rows.empty()) {
        // L (cotangent weights) as a sparse matrix over the vertices, built once.
        // Each triangle's share is scaled by how badly it's doing (row_k, below).
        std::vector<std::map<uint32_t, double>> Lm(n);
        for (const Row& r : rows)
            for (int j = 0; j < 3; j++) {
                const uint32_t a = r.c[(j + 1) % 3], b = r.c[(j + 2) % 3];
                Lm[a][b] -= r.w[j]; Lm[b][a] -= r.w[j];
                Lm[a][a] += r.w[j]; Lm[b][b] += r.w[j];
            }
        std::vector<uint32_t> off(n + 1, 0), col;
        std::vector<double> val, ldiag(n, 0.0);
        for (uint32_t i = 0; i < n; i++) {
            for (const auto& kv : Lm[i]) { col.push_back(kv.first); val.push_back(kv.second); if (kv.first == i) ldiag[i] = kv.second; }
            off[i + 1] = (uint32_t)col.size();
        }
        // One vertex holds still (the island may otherwise drift); a vertex with no
        // weight of its own (only degenerate triangles) too.
        std::vector<uint8_t> hold(n, 0);
        hold[p0] = 1;
        for (uint32_t i = 0; i < n; i++) if (ldiag[i] <= 1e-300) hold[i] = 1;
        auto solve = [&](double* y, const std::vector<double>& rhs) {   // L y = rhs, PCG from y
            std::vector<double> rr(n), zz(n), pp(n), Ap(n);
            auto mul = [&](const double* in, std::vector<double>& o) {
                for (uint32_t i = 0; i < n; i++) {
                    double acc = 0.0;
                    for (uint32_t k = off[i]; k < off[i + 1]; k++) acc += val[k] * in[col[k]];
                    o[i] = acc;
                }
            };
            mul(y, Ap);
            double rz = 0.0, r0 = 0.0;
            for (uint32_t i = 0; i < n; i++) {
                rr[i] = hold[i] ? 0.0 : rhs[i] - Ap[i];
                zz[i] = hold[i] ? 0.0 : rr[i] / ldiag[i];
                pp[i] = zz[i];
                rz += rr[i] * zz[i]; r0 += rr[i] * rr[i];
            }
            for (uint32_t it = 0; it < 4 * n + 100 && r0 > 0.0; it++) {
                mul(pp.data(), Ap);
                double pAp = 0.0;
                for (uint32_t i = 0; i < n; i++) if (!hold[i]) pAp += pp[i] * Ap[i];
                if (pAp <= 0.0) break;
                const double al = rz / pAp;
                double rn = 0.0, rz2 = 0.0;
                for (uint32_t i = 0; i < n; i++) {
                    if (hold[i]) continue;
                    y[i] += al * pp[i];
                    rr[i] -= al * Ap[i];
                    rn += rr[i] * rr[i];
                }
                if (rn < 1e-20 * r0) break;
                for (uint32_t i = 0; i < n; i++) { zz[i] = hold[i] ? 0.0 : rr[i] / ldiag[i]; rz2 += rr[i] * zz[i]; }
                const double be = rz2 / rz;
                rz = rz2;
                for (uint32_t i = 0; i < n; i++) pp[i] = hold[i] ? 0.0 : zz[i] + be * pp[i];
            }
        };
        // The conformal map's size is arbitrary: bring it to true size first, so the
        // turned copies (true size) and the map agree on scale.
        double au = 0.0, a3 = 0.0;
        for (const Row& r : rows) {
            const uint32_t a = r.c[0], b = r.c[1], d = r.c[2];
            au += 0.5 * ((x[b] - x[a]) * (x[n + d] - x[n + a]) - (x[d] - x[a]) * (x[n + b] - x[n + a]));
            a3 += 0.5 * r.qx[1] * r.qy[2];
        }
        if (au > 1e-30) {   // a mirrored conformal map (shouldn't happen) is left as it is
            const double k = std::sqrt(a3 / au);
            for (double& t : x) t *= k;
            std::vector<double> bu(n), bv(n), row_k(rows.size(), 1.0);
            // ARAP alone is happy to crunch: a triangle squashed flat costs it a limited
            // amount, so it pays that on one loop rather than a little on every edge. From
            // round kEvenFrom on, a triangle far from its true shape counts for more (by
            // its worst stretch or squash, to the power kEvenPow, up to kEvenMax), which
            // leans towards the worst one being as mild as it can be: the unevenness
            // spreads out over all the edges. Re-solved each round, so L is rebuilt too.
            auto slot = [&](uint32_t i, uint32_t j) {
                return (size_t)(std::lower_bound(col.begin() + off[i], col.begin() + off[i + 1], j) - col.begin());
            };
            for (int round = 0; round < kArapRounds; round++) {
                std::fill(bu.begin(), bu.end(), 0.0);
                std::fill(bv.begin(), bv.end(), 0.0);
                if (round >= kEvenFrom) {
                    std::fill(val.begin(), val.end(), 0.0);
                    for (size_t ri = 0; ri < rows.size(); ri++) {
                        const Row& r = rows[ri];
                        const double ux = x[r.c[1]] - x[r.c[0]], uy = x[n + r.c[1]] - x[n + r.c[0]];
                        const double vx = x[r.c[2]] - x[r.c[0]], vy = x[n + r.c[2]] - x[n + r.c[0]];
                        const double j00 = ux / r.qx[1], j10 = uy / r.qx[1];
                        const double j01 = (vx - r.qx[2] * j00) / r.qy[2], j11 = (vy - r.qx[2] * j10) / r.qy[2];
                        const double q = std::hypot((j00 + j11) * 0.5, (j10 - j01) * 0.5);
                        const double f = std::hypot((j00 - j11) * 0.5, (j10 + j01) * 0.5);
                        const bool flipped = j00 * j11 - j01 * j10 <= 0.0;
                        const double hi = q + f, lo = std::fabs(q - f);
                        const double bad = std::max(hi, 1.0 / std::max(lo, 1e-3));
                        const double want = flipped ? kEvenMax : std::min(kEvenMax, std::pow(bad, kEvenPow));
                        row_k[ri] = 0.5 * (row_k[ri] + want);   // half way: a jump each round rings
                        for (int j = 0; j < 3; j++) {
                            const uint32_t a = r.c[(j + 1) % 3], b = r.c[(j + 2) % 3];
                            const double w = row_k[ri] * r.w[j];
                            val[slot(a, b)] -= w; val[slot(b, a)] -= w;
                            val[slot(a, a)] += w; val[slot(b, b)] += w;
                        }
                    }
                    for (uint32_t i = 0; i < n; i++) ldiag[i] = val[slot(i, i)];
                }
                for (size_t ri = 0; ri < rows.size(); ri++) {
                    const Row& r = rows[ri];
                    // Local: the turn that best fits the triangle's current UV shape.
                    double s00 = 0.0, s01 = 0.0, s10 = 0.0, s11 = 0.0;
                    for (int j = 0; j < 3; j++) {
                        const int a = (j + 1) % 3, b = (j + 2) % 3;
                        const double du = x[r.c[a]] - x[r.c[b]], dv = x[n + r.c[a]] - x[n + r.c[b]];
                        const double dx = r.qx[a] - r.qx[b], dy = r.qy[a] - r.qy[b];
                        s00 += r.w[j] * du * dx; s01 += r.w[j] * du * dy;
                        s10 += r.w[j] * dv * dx; s11 += r.w[j] * dv * dy;
                    }
                    const double th = std::atan2(s10 - s01, s00 + s11), cs = std::cos(th), sn = std::sin(th);
                    // Global's right-hand side: each edge's turned true vector, both ends.
                    for (int j = 0; j < 3; j++) {
                        const int a = (j + 1) % 3, b = (j + 2) % 3;
                        const double dx = r.qx[a] - r.qx[b], dy = r.qy[a] - r.qy[b];
                        const double ru = cs * dx - sn * dy, rv = sn * dx + cs * dy;
                        const double wk = row_k[ri] * r.w[j];
                        bu[r.c[a]] += wk * ru; bv[r.c[a]] += wk * rv;
                        bu[r.c[b]] -= wk * ru; bv[r.c[b]] -= wk * rv;
                    }
                }
                solve(x.data(), bu);
                solve(x.data() + n, bv);
            }
        }
    }

    // Area in UV against area on the mesh: the scale, and (signed) whether it came out
    // mirrored, which a conformal map shouldn't; folds = triangles turned over.
    double a_uv = 0.0, a_3d = 0.0;
    for (uint32_t t : tris) {
        const uint32_t a = local[wv[3 * t]], b = local[wv[3 * t + 1]], d = local[wv[3 * t + 2]];
        a_uv += 0.5 * ((x[b] - x[a]) * (x[n + d] - x[n + a]) - (x[d] - x[a]) * (x[n + b] - x[n + a]));
        a_3d += 0.5 * (P(b) - P(a)).cross(P(d) - P(a)).length();
    }
    res.mirrored = a_uv < 0.0;
    const double sc = std::fabs(a_uv) > 1e-30 ? std::sqrt(a_3d / std::fabs(a_uv)) : 1.0;
    for (uint32_t i = 0; i < n_real; i++) {
        uv[2 * copy[i]]     = (float)((res.mirrored ? -x[i] : x[i]) * sc);
        uv[2 * copy[i] + 1] = (float)(x[n + i] * sc);
    }
    for (uint32_t t : tris) {
        const uint32_t a = wv[3 * t], b = wv[3 * t + 1], d = wv[3 * t + 2];
        const float ar = (uv[2 * b] - uv[2 * a]) * (uv[2 * d + 1] - uv[2 * a + 1])
                       - (uv[2 * d] - uv[2 * a]) * (uv[2 * b + 1] - uv[2 * a + 1]);
        res.folds += ar < 0.0f;
    }
    return res;
}

// ---- Packing. Each island is drawn onto a grid of cells (every cell one of its
// triangles so much as touches), grown by the padding, and placed biggest first wherever
// its top ends lowest, trying all four quarter turns: true rotations, since a reflection
// would hand the island back mirrored. Islands fit by shape, not by box, so a small one
// can sit in a big one's bay. A search over the scale finds the largest that fits.

struct PackShape {
    int w = 0, h = 0;              // the grown mask, cells
    float mnx = 0.0f, mny = 0.0f;  // the turned island's lower corner, mesh units
    std::vector<uint8_t> raw;      // the cells the island itself covers, w*h
    std::vector<int32_t> runs;     // the grown mask as runs (y, x0, x1), bottom row first
    int cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;   // a rectangle wholly inside the grown mask
};

// Calls set(x, y) for every cell of [x0, x1] x [y0, y1] the triangle so much as touches (cells = units).
template <class Set>
static void pack_cells(float px[3], float py[3], int x0, int y0, int x1, int y1, const Set& set) {
    if ((px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]) < 0.0f) {
        std::swap(px[1], px[2]); std::swap(py[1], py[2]);
    }
    auto cell = [](float v, int lo, int hi) { return std::min(hi, std::max(lo, (int)std::floor(v))); };
    const int cx0 = cell(std::min({px[0], px[1], px[2]}), x0, x1), cx1 = cell(std::max({px[0], px[1], px[2]}), x0, x1);
    const int cy0 = cell(std::min({py[0], py[1], py[2]}), y0, y1), cy1 = cell(std::max({py[0], py[1], py[2]}), y0, y1);
    // A cell is in if, for every edge, its corner furthest inside that edge is inside:
    // with the box test that's exact overlap, and a flat triangle gets the cells its
    // line crosses rather than none.
    for (int y = cy0; y <= cy1; y++)
        for (int x = cx0; x <= cx1; x++) {
            bool in = true;
            for (int k = 0; k < 3 && in; k++) {
                const float ex = px[(k + 1) % 3] - px[k], ey = py[(k + 1) % 3] - py[k];
                const float cx = ey < 0.0f ? x + 1.0f : (float)x, cy = ex > 0.0f ? y + 1.0f : (float)y;
                in = ex * (cy - py[k]) - ey * (cx - px[k]) >= 0.0f;
            }
            if (in) set(x, y);
        }
}

struct PackPlace { int q = 0, x = 0, y = 0; float mnx = 0.0f, mny = 0.0f, s = 1.0f; };   // s: cells per mesh unit

static void pack_turn(int q, float x, float y, float& ox, float& oy) {
    switch (q) {
        case 0:  ox = x;  oy = y;  break;
        case 1:  ox = -y; oy = x;  break;
        case 2:  ox = -x; oy = -y; break;
        default: ox = y;  oy = -x; break;
    }
}

// Island `tris` (6 floats per triangle, mesh units) turned q quarter turns, at s cells
// per mesh unit, grown by pad cells. False when it can't fit an n-cell square at all.
static bool pack_raster(const std::vector<float>& tris, int q, float s, int pad, int n, PackShape& o) {
    float mnx = 1e30f, mny = 1e30f, mxx = -1e30f, mxy = -1e30f;
    for (size_t i = 0; i < tris.size(); i += 2) {
        float x, y;
        pack_turn(q, tris[i], tris[i + 1], x, y);
        mnx = std::min(mnx, x); mxx = std::max(mxx, x);
        mny = std::min(mny, y); mxy = std::max(mxy, y);
    }
    const double fw = (double)(mxx - mnx) * s, fh = (double)(mxy - mny) * s;
    if (fw + 1 + 2 * pad > n || fh + 1 + 2 * pad > n) return false;
    o.mnx = mnx; o.mny = mny;
    o.w = (int)fw + 1 + 2 * pad;
    o.h = (int)fh + 1 + 2 * pad;
    const int w = o.w, h = o.h;
    o.raw.assign((size_t)w * h, 0);
    for (size_t i = 0; i + 5 < tris.size(); i += 6) {
        float px[3], py[3];
        for (int k = 0; k < 3; k++) {
            pack_turn(q, tris[i + 2 * k], tris[i + 2 * k + 1], px[k], py[k]);
            px[k] = (px[k] - mnx) * s + pad;
            py[k] = (py[k] - mny) * s + pad;
        }
        pack_cells(px, py, pad, pad, w - pad - 1, h - pad - 1, [&](int x, int y) { o.raw[(size_t)y * w + x] = 1; });
    }
    // Grown by pad cells every way (a square, so two islands' cells end up at least pad+1
    // apart along some axis: a gap of at least pad cells between the real edges).
    std::vector<uint8_t> a((size_t)w * h, 0), g((size_t)w * h, 0);
    for (int y = 0; y < h; y++)
        for (int x = pad; x < w - pad; x++)
            if (o.raw[(size_t)y * w + x]) for (int d = -pad; d <= pad; d++) a[(size_t)y * w + x + d] = 1;
    for (int y = pad; y < h - pad; y++)
        for (int x = 0; x < w; x++)
            if (a[(size_t)y * w + x]) for (int d = -pad; d <= pad; d++) g[(size_t)(y + d) * w + x] = 1;
    o.runs.clear();
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w;) {
            if (!g[(size_t)y * w + x]) { x++; continue; }
            int e = x;
            while (e < w && g[(size_t)y * w + e]) e++;
            o.runs.push_back(y); o.runs.push_back(x); o.runs.push_back(e);
            x = e;
        }
    // The biggest rectangle inside the grown mask (row by row, as a histogram): one sum
    // over it rules out most places before the runs are looked at.
    std::vector<int> ht(w + 1, 0), stk;
    long best = 0;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) ht[x] = g[(size_t)y * w + x] ? ht[x] + 1 : 0;
        stk.clear();
        for (int x = 0; x <= w; x++) {
            const int hx = x < w ? ht[x] : 0;
            while (!stk.empty() && ht[stk.back()] >= hx) {
                const int top = ht[stk.back()];
                stk.pop_back();
                const int left = stk.empty() ? 0 : stk.back() + 1;
                if ((long)top * (x - left) > best) {
                    best = (long)top * (x - left);
                    o.cx0 = left; o.cx1 = x; o.cy0 = y - top + 1; o.cy1 = y + 1;
                }
            }
            stk.push_back(x);
        }
    }
    return best > 0;
}

// The square being filled: which cells are taken, with sums to ask "anything taken
// in here?" in one step, and run lengths to hop over a row's taken or too-short stretches.
struct PackGrid {
    int n = 0;
    std::vector<uint8_t>  occ;    // n*n
    std::vector<int32_t>  row;    // per row, running count: n*(n+1)
    std::vector<int32_t>  sat;    // summed area: (n+1)*(n+1)
    std::vector<uint16_t> run;    // per cell: cells to the end of its run (free or taken)
    std::vector<uint16_t> widest; // per row: its longest free run
    void reset(int size) {
        n = size;
        occ.assign((size_t)n * n, 0);
        row.assign((size_t)n * (n + 1), 0);
        sat.assign((size_t)(n + 1) * (n + 1), 0);
        run.assign((size_t)n * n, 0);
        widest.assign(n, 0);
        fix(0, 0, n);
    }
    // Rows y0..y1 changed, from column x0 on.
    void fix(int x0, int y0, int y1) {
        for (int y = y0; y < y1; y++) {
            const uint8_t* o = &occ[(size_t)y * n];
            int32_t* r = &row[(size_t)y * (n + 1)];
            uint16_t* u = &run[(size_t)y * n];
            for (int x = x0; x < n; x++) r[x + 1] = r[x] + o[x];
            int longest = 0;
            for (int x = n - 1; x >= 0; x--) {
                u[x] = (uint16_t)(x + 1 < n && o[x + 1] == o[x] ? u[x + 1] + 1 : 1);
                if (!o[x]) longest = std::max(longest, (int)u[x]);
            }
            widest[y] = (uint16_t)longest;
        }
        for (int y = y0; y < n; y++)
            for (int x = x0 + 1; x <= n; x++)
                sat[(size_t)(y + 1) * (n + 1) + x] = sat[(size_t)y * (n + 1) + x] + row[(size_t)y * (n + 1) + x];
    }
    int32_t taken(int x0, int y0, int x1, int y1) const {
        const size_t m = n + 1;
        return sat[y1 * m + x1] - sat[y0 * m + x1] - sat[y1 * m + x0] + sat[y0 * m + x0];
    }
    // The lowest, then leftmost, spot for sh whose top stays under `below`.
    bool find(const PackShape& sh, int below, int& bx, int& by) const {
        const int cw = sh.cx1 - sh.cx0;
        for (int y = 0; y + sh.h <= n && y + sh.h < below; y++) {
            const int yb = y + sh.cy0;
            if (widest[yb] < cw) continue;
            for (int x = 0; x + sh.w <= n;) {
                const size_t c = (size_t)yb * n + x + sh.cx0;
                if (occ[c] || run[c] < cw) { x += run[c]; continue; }
                // On a clash, hop to the first x that clears the rightmost taken cell
                // it hit: every x short of that still covers it.
                const int c0 = x + sh.cx0, c1 = x + sh.cx1, r0 = y + sh.cy0, r1 = y + sh.cy1;
                if (taken(c0, r0, c1, r1)) {
                    int lo = c0, hi = c1 - 1;   // the last column with something taken from it on
                    while (lo < hi) { const int m = (lo + hi + 1) / 2; if (taken(m, r0, c1, r1)) lo = m; else hi = m - 1; }
                    x = lo - sh.cx0 + 1;
                    continue;
                }
                int next = -1;
                if (taken(x, y, x + sh.w, y + sh.h)) {
                    for (size_t i = 0; i < sh.runs.size(); i += 3) {
                        const int32_t* r = &row[(size_t)(y + sh.runs[i]) * (n + 1)];
                        const int a = x + sh.runs[i + 1], b = x + sh.runs[i + 2];
                        if (r[b] == r[a]) continue;
                        int lo = a, hi = b - 1;
                        while (lo < hi) { const int m = (lo + hi + 1) / 2; if (r[b] != r[m]) lo = m; else hi = m - 1; }
                        next = lo - sh.runs[i + 1] + 1;
                        break;
                    }
                }
                if (next < 0) { bx = x; by = y; return true; }
                x = next;
            }
        }
        return false;
    }
    void stamp(const PackShape& sh, int x, int y) {
        for (int j = 0; j < sh.h; j++)
            for (int i = 0; i < sh.w; i++)
                if (sh.raw[(size_t)j * sh.w + i]) occ[(size_t)(y + j) * n + x + i] = 1;
        fix(x, y, y + sh.h);
    }
};

// Every island placed at s cells per mesh unit, biggest first, on what `base` has free; false when one won't fit.
// An island never goes below its own least scale (`least_of`, empty = none has one).
static bool pack_try(const std::vector<std::vector<float>>& isl, const std::vector<uint32_t>& order,
                     const std::vector<float>& least_of, float s, int pad, const PackGrid& base, PackGrid& g, std::vector<PackPlace>& at) {
    g = base;
    at.assign(isl.size(), PackPlace());
    PackShape sh[4];
    for (uint32_t i : order) {
        int best = g.n + 1, bq = -1, bx = 0, by = 0;
        const float si = least_of.empty() ? s : std::max(s, least_of[i]);
        for (int q = 0; q < 2; q++) {
            if (!pack_raster(isl[i], q, si, pad, g.n, sh[q])) continue;
            int x, y;
            if (g.find(sh[q], best, x, y)) { best = y + sh[q].h; bq = q; bx = x; by = y; }
        }
        if (bq < 0) return false;
        g.stamp(sh[bq], bx, by);
        at[i] = PackPlace{bq, bx, by, sh[bq].mnx, sh[bq].mny, si};
    }
    return true;
}

// Packs the islands (each a list of triangles, 6 floats apiece, mesh units) into an
// square with pad cells between them, round whatever's taken in it already (an empty list = a pinned
// island: skipped). Writes where each went; returns the scale (cells per mesh unit), at most `most`,
// 0 when they can't be made to fit at `least`. `least_of`: the islands' own least scales, see pack_try.
static float pack_islands(const std::vector<std::vector<float>>& isl, const std::vector<float>& least_of,
                          const PackGrid& base, int pad, float least, float most,
                          std::vector<PackPlace>& out) {
    const int n = base.n;
    double area = 0.0;
    std::vector<double> isl_area(isl.size(), 0.0);
    for (size_t i = 0; i < isl.size(); i++) {
        const std::vector<float>& t = isl[i];
        for (size_t k = 0; k + 5 < t.size(); k += 6)
            isl_area[i] += 0.5 * std::fabs((double)(t[k + 2] - t[k]) * (t[k + 5] - t[k + 1]) - (double)(t[k + 4] - t[k]) * (t[k + 3] - t[k + 1]));
        area += isl_area[i];
    }
    std::vector<uint32_t> order;
    for (uint32_t i = 0; i < isl.size(); i++) if (!isl[i].empty()) order.push_back(i);
    if (order.empty()) return 0.0f;
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return isl_area[a] > isl_area[b]; });
    PackGrid g;
    std::vector<PackPlace> trial;
    auto fits = [&](float s) {
        if (!least_of.empty()) {   // biggest first as they'll lie, which the least scales can change
            auto size = [&](uint32_t i) { const double k = std::max(s, least_of[i]); return isl_area[i] * k * k; };
            std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return size(a) > size(b); });
        }
        return pack_try(isl, order, least_of, s, pad, base, g, trial);
    };
    // A first guess from the area, stepped until one scale fits and a bigger one doesn't,
    // then halved between them.
    float s = (float)std::sqrt(0.6 * n * n / std::max(area, 1e-12)), lo = 0.0f, hi = 0.0f;
    s = std::max(least, std::min(most, s));
    // With least scales, room can run out however small the rest get: find that out first, not by 150 shrinks.
    if (!least_of.empty() && !fits(std::max(least, s * 0.02f))) return 0.0f;
    for (int i = 0; i < 150 && (lo == 0.0f || hi == 0.0f); i++) {
        if (fits(s)) { lo = s; out = trial; if (s >= most) break; s = std::min(most, s * 1.1f); }
        else { hi = s; if (s <= least) break; s = std::max(least, s / 1.1f); }
    }
    if (lo == 0.0f) return 0.0f;
    for (int i = 0; i < 4 && hi > 0.0f; i++) {
        const float mid = std::sqrt(lo * hi);
        if (fits(mid)) { lo = mid; out = trial; }
        else hi = mid;
    }
    return lo;
}

void retopo_face_triangles(const RetopoMesh& rm, uint32_t f, std::vector<uint32_t>& out) { triangulate(rm, f, out); }

const char* uv_unwrap(const RetopoMesh& rm, const UvSettings& s, UvLayout& out, double& ms) {
    out.clear();
    ms = 0.0;
    const uint32_t nf = rm.face_count();
    if (nf == 0) return "no retopo mesh to unwrap (Build one in Retopo mode first)";
    const auto t0 = std::chrono::steady_clock::now();

    // Faces as triangles (the flattening works on triangles), quads put back below.
    // tri_corner holds, per triangle corner, which corner of rm.faces it came from.
    std::vector<uint32_t> tri_idx, tri_corner, tri_face, local;
    for (uint32_t f = 0; f < nf; f++) {
        if (rm.face_size(f) < 3) continue;
        local.clear();
        triangulate(rm, f, local);
        for (uint32_t j : local) {
            tri_corner.push_back(rm.face_off[f] + j);
            tri_idx.push_back(rm.faces[rm.face_off[f] + j]);
        }
        for (size_t t = 0; t < local.size() / 3; t++) tri_face.push_back(f);
    }
    const uint32_t nt = (uint32_t)tri_face.size();

    // Islands are exactly what the painted seams (and the mesh's own borders) fence off:
    // nothing else is cut. Each vertex on a seam is split into one copy per wedge (the
    // faces round it between seams); everything joined through a shared vertex copy is
    // one island.
    std::vector<uint32_t> seam_e;
    retopo_seam_edges(rm, seam_e);
    std::vector<uint32_t> wv = tri_idx;    // per triangle corner: its vertex copy
    std::vector<uint32_t> orig(rm.v.size());   // per copy: the mesh vertex
    for (uint32_t i = 0; i < orig.size(); i++) orig[i] = i;
    if (!seam_e.empty()) {
        std::vector<uint64_t> seam_k;
        std::vector<uint8_t> on_seam(rm.v.size(), 0);
        for (size_t i = 0; i < seam_e.size(); i += 2) {
            seam_k.push_back(((uint64_t)std::min(seam_e[i], seam_e[i + 1]) << 32) | std::max(seam_e[i], seam_e[i + 1]));
            on_seam[seam_e[i]] = on_seam[seam_e[i + 1]] = 1;
        }
        std::sort(seam_k.begin(), seam_k.end());
        auto is_seam = [&](uint32_t a, uint32_t b) {
            return std::binary_search(seam_k.begin(), seam_k.end(), ((uint64_t)std::min(a, b) << 32) | std::max(a, b));
        };
        // Wedges: a seam vertex's corners, joined across the non-seam edges they share.
        std::vector<uint32_t> up(rm.faces.size());
        for (uint32_t c = 0; c < up.size(); c++) up[c] = c;
        auto root = [&](uint32_t x) { while (up[x] != x) x = up[x] = up[up[x]]; return x; };
        std::map<std::pair<uint64_t, uint32_t>, uint32_t> at_edge;   // (edge, its end v) -> a corner at v beside it
        for (uint32_t f = 0; f < nf; f++) {
            const uint32_t o = rm.face_off[f], k = rm.face_size(f);
            for (uint32_t j = 0; j < k; j++) {
                const uint32_t v = rm.faces[o + j];
                if (!on_seam[v]) continue;
                for (uint32_t w : {rm.faces[o + (j + 1) % k], rm.faces[o + (j + k - 1) % k]}) {
                    if (w == v || is_seam(v, w)) continue;
                    const auto key = std::make_pair(((uint64_t)std::min(v, w) << 32) | std::max(v, w), v);
                    const auto it = at_edge.find(key);
                    if (it == at_edge.end()) at_edge.emplace(key, o + j);
                    else up[root(o + j)] = root(it->second);
                }
            }
        }
        // Copies: the first wedge round a vertex keeps its number, the rest get new ones.
        std::vector<uint32_t> wedge_vert(rm.faces.size(), ~0u), wedges_at(rm.v.size(), 0);
        for (uint32_t i = 0; i < tri_idx.size(); i++) {
            const uint32_t v = tri_idx[i];
            if (!on_seam[v]) continue;
            const uint32_t r = root(tri_corner[i]);
            if (wedge_vert[r] == ~0u) {
                if (wedges_at[v]++ == 0) wedge_vert[r] = v;
                else { wedge_vert[r] = (uint32_t)orig.size(); orig.push_back(v); }
            }
            wv[i] = wedge_vert[r];
        }
    }
    const uint32_t nw = (uint32_t)orig.size();
    // Islands: copies joined by the triangles they share.
    std::vector<uint32_t> isl(nw);
    {
        std::vector<uint32_t> up(nw);
        for (uint32_t i = 0; i < nw; i++) up[i] = i;
        auto root = [&](uint32_t x) { while (up[x] != x) x = up[x] = up[up[x]]; return x; };
        for (uint32_t t = 0; t < nt; t++) {
            up[root(wv[3 * t + 1])] = root(wv[3 * t]);
            up[root(wv[3 * t + 2])] = root(wv[3 * t]);
        }
        std::vector<uint32_t> num(nw, ~0u);
        for (uint32_t t = 0; t < nt; t++) {
            const uint32_t r = root(wv[3 * t]);
            if (num[r] == ~0u) num[r] = out.charts++;
        }
        for (uint32_t i = 0; i < nw; i++) isl[i] = num[root(i)];
    }
    out.face_chart.assign(nf, ~0u);
    uint32_t orphans = 0;
    for (uint32_t t = 0; t < nt; t++) out.face_chart[tri_face[t]] = isl[wv[3 * t]];
    for (uint32_t c : out.face_chart) orphans += c == ~0u;

    // Each island laid flat, then scaled so its area in UV matches its area on the mesh
    // (pass 2 packs them all at one scale, so a big island stays big).
    std::vector<std::vector<uint32_t>> isl_tris(out.charts);
    for (uint32_t t = 0; t < nt; t++) isl_tris[isl[wv[3 * t]]].push_back(t);
    std::vector<float> wuv(2 * (size_t)nw, 0.0f);
    out.needs_cut.assign(out.charts, 0);
    uint32_t mirrored = 0, folds = 0, not_flat = 0;
    for (uint32_t c = 0; c < out.charts; c++) {
        const LscmResult r = lscm(rm.v, orig, wv, isl_tris[c], wuv);
        mirrored += r.mirrored;
        folds += r.folds;
        if (r.closed || r.folds) { out.needs_cut[c] = 1; not_flat++; }
    }

    // Corner UVs from their copies, in mesh units: one scale for every island, which is
    // all the packer needs (it scales each island back to its size on the mesh anyway).
    std::vector<float>& flat = out.uv;
    flat.assign(rm.faces.size() * 2, 0.0f);
    for (uint32_t i = 0; i < wv.size(); i++) {
        flat[2 * tri_corner[i]]     = wuv[2 * wv[i]];
        flat[2 * tri_corner[i] + 1] = wuv[2 * wv[i] + 1];
    }

    // Each island turned (a true rotation, never a reflection) so its long axis lies along
    // u: the principal axis of its corners, about their centre, so the packer's quarter
    // turns have a box-shaped island to work with.
    {
        std::vector<double> sx(out.charts, 0.0), sy(out.charts, 0.0), n(out.charts, 0.0),
                            sxx(out.charts, 0.0), syy(out.charts, 0.0), sxy(out.charts, 0.0);
        for (uint32_t f = 0; f < nf; f++) {
            const uint32_t c = out.face_chart[f];
            if (c == ~0u) continue;
            for (uint32_t j = rm.face_off[f]; j < rm.face_off[f + 1]; j++) {
                const double x = flat[2 * j], y = flat[2 * j + 1];
                sx[c] += x; sy[c] += y; n[c] += 1.0;
                sxx[c] += x * x; syy[c] += y * y; sxy[c] += x * y;
            }
        }
        std::vector<float> cs(out.charts, 1.0f), sn(out.charts, 0.0f), mx(out.charts), my(out.charts);
        for (uint32_t c = 0; c < out.charts; c++) {
            if (n[c] <= 0.0) continue;
            mx[c] = (float)(sx[c] / n[c]); my[c] = (float)(sy[c] / n[c]);
            const double cxx = sxx[c] / n[c] - mx[c] * (double)mx[c], cyy = syy[c] / n[c] - my[c] * (double)my[c];
            const double cxy = sxy[c] / n[c] - mx[c] * (double)my[c];
            const double a = -0.5 * std::atan2(2.0 * cxy, cxx - cyy);   // turn the major axis onto u
            cs[c] = (float)std::cos(a); sn[c] = (float)std::sin(a);
        }
        for (uint32_t f = 0; f < nf; f++) {
            const uint32_t c = out.face_chart[f];
            if (c == ~0u) continue;
            for (uint32_t j = rm.face_off[f]; j < rm.face_off[f + 1]; j++) {
                const float x = flat[2 * j] - mx[c], y = flat[2 * j + 1] - my[c];
                flat[2 * j]     = mx[c] + x * cs[c] - y * sn[c];
                flat[2 * j + 1] = my[c] + x * sn[c] + y * cs[c];
            }
        }
    }

    out.key = uv_topology_key(rm);
    out.seam_key = uv_seam_key(rm);
    ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("[uv] unwrap: %u faces, %zu painted seam edge(s) -> %u islands, %.1f ms"
                " (not flat-able %u, folded triangles %u, mirrored back %u, faces in no island %u)\n",
                nf, seam_e.size() / 2, out.charts, ms, not_flat, folds, mirrored, orphans);
    if (!s.pack) return nullptr;

    // ---- Pass 2: pack the islands into the square.
    double pms = 0.0;
    const char* why = uv_pack({UvPackPart{&rm, &out}}, s, pms);
    ms += pms;
    if (why) { out.clear(); return why; }
    return nullptr;
}

// Turns every loose island with a clear straight side so that side lies level (or upright, whichever is nearer).
// Lscm pins an island's two farthest points, so a rectangle comes out lying along its diagonal. The direction is
// the one most of the border runs in, counted modulo a quarter turn; under kStraightShare of the border agreeing,
// it's an organic outline and stays as it is.
constexpr double kStraightShare = 0.3;   // a hexagon's three directions have a third each
static void straighten_islands(const RetopoMesh& rm, UvLayout& L) {
    struct Edge { uint32_t c, a, b; float u0, v0, u1, v1; };
    std::vector<Edge> es;
    es.reserve(rm.faces.size());
    for (uint32_t f = 0; f < rm.face_count(); f++) {
        const uint32_t c = L.face_chart[f], o = rm.face_off[f], m = rm.face_size(f);
        if (c >= L.charts || L.pinned(c)) continue;
        for (uint32_t j = 0; j < m; j++) {
            uint32_t p = o + j, q = o + (j + 1) % m;
            if (rm.faces[p] > rm.faces[q]) std::swap(p, q);
            es.push_back({c, rm.faces[p], rm.faces[q], L.uv[2 * p], L.uv[2 * p + 1], L.uv[2 * q], L.uv[2 * q + 1]});
        }
    }
    std::stable_sort(es.begin(), es.end(), [](const Edge& x, const Edge& y) {
        return x.c != y.c ? x.c < y.c : x.a != y.a ? x.a < y.a : x.b < y.b; });
    constexpr double kDeg = 57.29577951308232;
    std::vector<std::array<double, 90>> hist(L.charts);   // border length per degree of direction, mod 90
    std::vector<double> total(L.charts, 0.0);
    for (auto& h : hist) h.fill(0.0);
    auto border = [&](auto&& each) {   // the edges no other face of the island lies against on the square
        for (size_t i = 0; i < es.size();) {
            size_t j = i + 1;
            while (j < es.size() && es[j].c == es[i].c && es[j].a == es[i].a && es[j].b == es[i].b) j++;
            for (size_t x = i; x < j; x++) {
                bool shared = false;
                for (size_t y = i; y < j && !shared; y++)
                    shared = y != x && es[x].u0 == es[y].u0 && es[x].v0 == es[y].v0 && es[x].u1 == es[y].u1 && es[x].v1 == es[y].v1;
                if (shared) continue;
                const double du = es[x].u1 - es[x].u0, dv = es[x].v1 - es[x].v0, len = std::hypot(du, dv);
                if (len <= 0.0) continue;
                double d = std::fmod(std::atan2(dv, du) * kDeg + 360.0, 90.0);
                each(es[x].c, d, len);
            }
            i = j;
        }
    };
    border([&](uint32_t c, double d, double len) { hist[c][(size_t)std::min(89, (int)std::floor(d + 0.5) % 90)] += len; total[c] += len; });
    std::vector<int> dir(L.charts, 0);
    std::vector<uint8_t> turn(L.charts, 0);
    for (uint32_t c = 0; c < L.charts; c++) {
        if (L.pinned(c) || total[c] <= 0.0) continue;
        auto near_to = [&](int d) { double s = 0.0; for (int k = -2; k <= 2; k++) s += hist[c][(size_t)((d + k + 90) % 90)]; return s; };
        int best = 0;
        for (int d = 1; d < 90; d++) if (near_to(d) > near_to(best)) best = d;
        if (near_to(best) < kStraightShare * total[c]) continue;
        if (near_to(0) > 0.9 * near_to(best)) best = 0;   // as good as it lies: a hexagon mustn't roll on at every Re-pack
        dir[c] = best;
        turn[c] = 1;
    }
    std::vector<double> off(L.charts, 0.0), wt(L.charts, 0.0);   // the exact angle: the mean of what runs that way
    border([&](uint32_t c, double d, double len) {
        if (!turn[c]) return;
        double e = d - dir[c];
        if (e > 45.0) e -= 90.0;
        if (e < -45.0) e += 90.0;
        if (std::fabs(e) <= 2.5) { off[c] += e * len; wt[c] += len; }
    });
    std::vector<float> cs(L.charts, 1.0f), sn(L.charts, 0.0f);
    for (uint32_t c = 0; c < L.charts; c++) {
        if (!turn[c] || wt[c] <= 0.0) { turn[c] = 0; continue; }
        double a = dir[c] + off[c] / wt[c];
        if (a > 45.0) a -= 90.0;
        if (std::fabs(a) < 0.1) { turn[c] = 0; continue; }   // level enough: leave its numbers alone
        cs[c] = (float)std::cos(-a / kDeg);
        sn[c] = (float)std::sin(-a / kDeg);
    }
    for (uint32_t f = 0; f < rm.face_count(); f++) {
        const uint32_t c = L.face_chart[f];
        if (c >= L.charts || !turn[c]) continue;
        for (uint32_t j = rm.face_off[f]; j < rm.face_off[f + 1]; j++) {
            const float u = L.uv[2 * j], v = L.uv[2 * j + 1];
            L.uv[2 * j]     = cs[c] * u - sn[c] * v;
            L.uv[2 * j + 1] = sn[c] * u + cs[c] * v;
        }
    }
}

const char* uv_pack(const std::vector<UvPackPart>& parts, const UvSettings& s, double& ms) {
    ms = 0.0;
    const auto t0 = std::chrono::steady_clock::now();
    // Every island of every part as triangles (faces fanned: a fan covers even a concave
    // face, which is all the grid needs), scaled back to its size on its mesh, so a
    // centimetre gets the same pixels on every mesh in the square.
    std::vector<std::vector<float>> isl;
    std::vector<RetopoMesh> mesh;                    // per part, with its mouth
    std::vector<UvLayout> was;                       // put back when it can't be done
    for (const UvPackPart& p : parts) was.push_back(*p.L);
    auto fail = [&](const char* why) { for (size_t p = 0; p < parts.size(); p++) *parts[p].L = std::move(was[p]); return why; };
    for (const UvPackPart& p : parts) { uv_mouth_sync(*p.rm, *p.L, true); mesh.push_back(uv_mesh(*p.rm, *p.L)); }
    std::vector<uint32_t> first(parts.size(), 0);   // per part: its first island in isl
    std::vector<float> k;                            // per island: layout units -> mesh units
    double area_all = 0.0;                           // on the meshes, pinned ones too
    float  pin_k = 0.0f;                             // the densest pinned island's k
    uint32_t pins = 0;
    for (size_t p = 0; p < parts.size(); p++) {
        const RetopoMesh& rm = mesh[p];
        const UvLayout& L = *parts[p].L;
        if (!L.fits(*parts[p].rm)) return fail("a layout doesn't fit its mesh: Unwrap it again");
        straighten_islands(rm, *parts[p].L);
        const float dens = L.square.density;
        first[p] = (uint32_t)isl.size();
        std::vector<double> a3(L.charts, 0.0), auv(L.charts, 0.0);
        for (uint32_t f = 0; f < rm.face_count(); f++) {
            const uint32_t c = L.face_chart[f];
            if (c >= L.charts) continue;
            const uint32_t o = rm.face_off[f], m = rm.face_size(f);
            Vec3 cr;
            double a2 = 0.0;
            for (uint32_t j = 0; j < m; j++) {
                const uint32_t q = o + j, r = o + (j + 1) % m;
                cr += rm.v[rm.faces[q]].cross(rm.v[rm.faces[r]]);
                a2 += (double)L.uv[2 * q] * L.uv[2 * r + 1] - (double)L.uv[2 * r] * L.uv[2 * q + 1];
            }
            a3[c] += cr.length() * 0.5;
            auv[c] += std::fabs(a2) * 0.5;
        }
        for (uint32_t c = 0; c < L.charts; c++) {
            k.push_back(auv[c] > 1e-20 && a3[c] > 0.0 ? (float)std::sqrt(a3[c] / auv[c]) * dens : dens);
            area_all += a3[c] * dens * dens;
            if (!L.pinned(c)) continue;
            pin_k = pins++ ? std::min(pin_k, k.back()) : k.back();
        }
        isl.resize(isl.size() + L.charts);
        for (uint32_t f = 0; f < rm.face_count(); f++) {
            const uint32_t c = L.face_chart[f];
            if (c >= L.charts || L.pinned(c)) continue;
            const uint32_t o = rm.face_off[f], m = rm.face_size(f), i = first[p] + c;
            for (uint32_t j = 1; j + 1 < m; j++)
                for (uint32_t q : {o, o + j, o + j + 1}) {
                    isl[i].push_back(L.uv[2 * q] * k[i]);
                    isl[i].push_back(L.uv[2 * q + 1] * k[i]);
                }
        }
    }
    if (isl.empty()) return fail("no islands to pack: Unwrap first");
    // The grid is at most 1024 cells a side, the padding rounded up to whole cells: 2 px a
    // cell up to 2K, so every 2 px step of the Padding packs apart (at 512 cells, 2 to 8 px
    // all came out as one cell at 4K); 4 px a cell at 4K, where 2 px is a hair anyway.
    const int res = std::max(1, s.resolution);
    const int n = std::min(std::min(1024, res), std::max(512, res / 2));
    const int pad = std::max(1, (int)std::ceil(s.padding * (float)n / res - 1e-4f));
    std::vector<float> least_of;                     // per island: cells per unit that keep it at its mesh's floor
    for (size_t p = 0; p < parts.size(); p++) {
        const UvLayout& L = *parts[p].L;
        if (L.square.floor_px <= 0) continue;
        least_of.resize(isl.size(), 0.0f);
        for (uint32_t c = 0; c < L.charts; c++) {
            const std::vector<float>& t = isl[first[p] + c];
            float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
            for (size_t q = 0; q < t.size(); q++) { lo[q & 1] = std::min(lo[q & 1], t[q]); hi[q & 1] = std::max(hi[q & 1], t[q]); }
            const float side = std::max(hi[0] - lo[0], hi[1] - lo[1]);
            if (!t.empty() && side > 0.0f) least_of[first[p] + c] = (float)L.square.floor_px * n / res / side;
        }
    }
    PackGrid base;
    base.reset(n);
    // The pinned ones first, where they are: taken cells to the rest. Two meshes' pins on one spot would
    // bake over each other; one mesh's own may (halves laid over each other on purpose).
    if (pins) {
        std::vector<uint16_t> own((size_t)n * n, 0);
        size_t cells = 0, both = 0;
        for (size_t p = 0; p < parts.size(); p++) {
            const RetopoMesh& rm = mesh[p];
            const UvLayout& L = *parts[p].L;
            for (uint32_t f = 0; f < rm.face_count(); f++) {
                if (!L.pinned(L.face_chart[f])) continue;
                const uint32_t o = rm.face_off[f], m = rm.face_size(f);
                for (uint32_t j = 1; j + 1 < m; j++) {
                    float px[3], py[3];
                    int q = 0;
                    for (uint32_t c : {o, o + j, o + j + 1}) { px[q] = L.uv[2 * c] * n; py[q++] = L.uv[2 * c + 1] * n; }
                    pack_cells(px, py, 0, 0, n - 1, n - 1, [&](int x, int y) {
                        const size_t i = (size_t)y * n + x;
                        cells += !own[i];
                        if (own[i] && own[i] != p + 1 && own[i] != 0xFFFF) { both++; own[i] = 0xFFFF; }
                        else if (!own[i]) own[i] = (uint16_t)(p + 1);
                        base.occ[i] = 1;
                    });
                }
            }
        }
        if (both > 8 && both > cells / 200) return fail("Pinned islands of two meshes lie on each other: unpin one of them");
        base.fix(0, 0, n);
    }
    // With pins, the rest get no bigger than the densest pinned island, or than an even pack of everything
    // would make them: one small loose island mustn't grow to fill the square.
    const float even = n / (float)std::sqrt(std::max(area_all, 1e-12));
    const float most = pins ? std::max(even * std::sqrt(0.75f), n / std::max(pin_k, 1e-12f)) : 1e30f;
    std::vector<PackPlace> at(isl.size());
    if (pins < isl.size()) {
        const float sc = pack_islands(isl, least_of, base, pad, pins ? even * 0.1f : 0.0f, most, at);
        if (sc <= 0.0f) return fail(!least_of.empty() ? "No room at that Floor: lower it, or bake bigger" : pins ? "The pinned islands leave no room for the rest: unpin or shrink some" : "the islands didn't fit one texture");
    }

    double all = 0.0;
    uint32_t turned = 0;
    for (size_t p = 0; p < parts.size(); p++) {
        const RetopoMesh& rm = mesh[p];
        UvLayout& L = *parts[p].L;
        std::vector<double> area(L.charts, 0.0);
        double used = 0.0;
        for (uint32_t f = 0; f < rm.face_count(); f++) {
            const uint32_t c = L.face_chart[f];
            if (c >= L.charts) continue;
            const uint32_t i = first[p] + c;
            const PackPlace& P = at[i];
            const uint32_t o = rm.face_off[f], m = rm.face_size(f);
            if (!L.pinned(c)) for (uint32_t j = o; j < o + m; j++) {
                float x, y;
                pack_turn(P.q, L.uv[2 * j] * k[i], L.uv[2 * j + 1] * k[i], x, y);
                L.uv[2 * j]     = ((x - P.mnx) * P.s + pad + P.x) / n;
                L.uv[2 * j + 1] = ((y - P.mny) * P.s + pad + P.y) / n;
            }
            // How much of the square it uses (the islands' own area), and the tripwire:
            // the packer only rotates, so no island should come out backwards.
            double a2 = 0.0;
            for (uint32_t j = 0; j < m; j++) {
                const uint32_t a = o + j, b = o + (j + 1) % m;
                a2 += (double)L.uv[2 * a] * L.uv[2 * b + 1] - (double)L.uv[2 * b] * L.uv[2 * a + 1];
            }
            area[c] += a2;
            used += std::fabs(a2) * 0.5;
        }
        for (uint32_t c = 0; c < L.charts; c++) turned += area[c] < 0.0;
        L.used = (float)std::min(1.0, used);
        L.hand_placed = false;
        L.square.stale = false;
        all += used;
    }
    ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("[uv] pack: %zu islands (%u pinned) from %zu mesh%s, %.0f%% of the square used, %.1f ms (BACKWARDS %u)\n",
                isl.size(), pins, parts.size(), parts.size() == 1 ? "" : "es", all * 100.0, ms, turned);
    return nullptr;
}

bool uv_overlap(const std::vector<UvPackPart>& parts) {
    // Sampled at 256 x 256 points: islands packed together keep the padding apart, so a
    // point inside two of them is an overlap.
    const int N = 256;
    static std::vector<int16_t> own;
    own.assign((size_t)N * N, -1);
    for (size_t i = 0; i < parts.size(); i++) {
        const UvLayout& L = *parts[i].L;
        const RetopoMesh rm = uv_mesh(*parts[i].rm, L);
        for (uint32_t f = 0; f < std::min<uint32_t>(rm.face_count(), (uint32_t)L.face_chart.size()); f++) {
            if (L.face_chart[f] >= L.charts) continue;
            const uint32_t o = rm.face_off[f], m = rm.face_size(f);
            for (uint32_t j = 1; j + 1 < m; j++) {
                const uint32_t c[3] = {o, o + j, o + j + 1};
                float x[3], y[3];
                for (int k = 0; k < 3; k++) { x[k] = L.uv[2 * c[k]] * N - 0.5f; y[k] = L.uv[2 * c[k] + 1] * N - 0.5f; }
                const float d = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
                if (std::fabs(d) < 1e-12f) continue;
                const int x0 = std::max(0, (int)std::ceil(std::min({x[0], x[1], x[2]})));
                const int x1 = std::min(N - 1, (int)std::floor(std::max({x[0], x[1], x[2]})));
                const int y0 = std::max(0, (int)std::ceil(std::min({y[0], y[1], y[2]})));
                const int y1 = std::min(N - 1, (int)std::floor(std::max({y[0], y[1], y[2]})));
                for (int py = y0; py <= y1; py++)
                    for (int px = x0; px <= x1; px++) {
                        const float a = ((x[1] - px) * (y[2] - py) - (x[2] - px) * (y[1] - py)) / d;
                        const float b = ((x[2] - px) * (y[0] - py) - (x[0] - px) * (y[2] - py)) / d;
                        if (a < 0.0f || b < 0.0f || a + b > 1.0f) continue;
                        int16_t& w = own[(size_t)py * N + px];
                        if (w >= 0 && w != (int16_t)i) return true;
                        w = (int16_t)i;
                    }
            }
        }
    }
    return false;
}

// Per face of `was`: the same face of rm (~0u = gone), and which of its corners was's corner 0 is now.
static void match_faces(const RetopoMesh& was, const RetopoMesh& rm, std::vector<uint32_t>& to, std::vector<uint32_t>& turn) {
    const uint32_t nw = was.face_count(), nf = rm.face_count();
    to.assign(nw, ~0u);
    turn.assign(nw, 0);
    if (uv_topology_key(was) == uv_topology_key(rm)) {
        for (uint32_t f = 0; f < nw; f++) to[f] = f;
        return;
    }
    // An edit renumbers vertices and faces, but leaves the ones it didn't touch to the last bit where they were.
    auto less = [](const Vec3& a, const Vec3& b) { return a.x != b.x ? a.x < b.x : a.y != b.y ? a.y < b.y : a.z < b.z; };
    auto same = [](const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
    auto start = [&](const RetopoMesh& m, uint32_t f) {   // the corner to read a face from, whatever its first is
        uint32_t b = 0;
        for (uint32_t j = 1; j < m.face_size(f); j++) if (less(m.v[m.face(f)[j]], m.v[m.face(f)[b]])) b = j;
        return b;
    };
    auto hash = [&](const RetopoMesh& m, uint32_t f, uint32_t b) {
        uint64_t h = 1469598103934665603ull;
        for (uint32_t j = 0; j < m.face_size(f); j++) {
            const Vec3& p = m.v[m.face(f)[(b + j) % m.face_size(f)]];
            for (float x : {p.x, p.y, p.z}) h = (h ^ std::hash<float>()(x)) * 1099511628211ull;
        }
        return h;
    };
    std::unordered_multimap<uint64_t, uint32_t> at;
    std::vector<uint32_t> first(nf);
    for (uint32_t f = 0; f < nf; f++) at.emplace(hash(rm, f, first[f] = start(rm, f)), f);
    for (uint32_t f = 0; f < nw; f++) {
        const uint32_t b = start(was, f), k = was.face_size(f);
        const auto r = at.equal_range(hash(was, f, b));
        for (auto it = r.first; it != r.second; ++it) {
            const uint32_t g = it->second;
            if (rm.face_size(g) != k) continue;
            bool eq = true;
            for (uint32_t j = 0; eq && j < k; j++) eq = same(was.v[was.face(f)[(b + j) % k]], rm.v[rm.face(g)[(first[g] + j) % k]]);
            if (!eq) continue;
            to[f] = g;
            turn[f] = (first[g] + k - b) % k;
            break;
        }
    }
}

uint32_t uv_keep_pins(const RetopoMesh& was, const UvLayout& old, const RetopoMesh& rm, UvLayout& L) {
    const uint32_t pins = old.pin_count();
    if (!pins) return 0;
    uint32_t kept = 0;
    const uint32_t old_n = old.charts - (old.mouth_faces ? 1 : 0);   // the mouth's own, below
    if (old.fits(was) && L.fits(rm) && old.key == uv_topology_key(was)) {
        std::vector<uint32_t> to, turn, size(L.charts, 0);
        match_faces(was, rm, to, turn);
        for (uint32_t f = 0; f < rm.face_count(); f++) if (L.face_chart[f] < L.charts) size[L.face_chart[f]]++;
        std::vector<uint32_t> goes(old_n, ~0u), n(old_n, 0);   // per old island: the new one with its faces, how many
        std::vector<uint8_t> ok(old_n, 1);
        for (uint32_t f = 0; f < was.face_count(); f++) {
            const uint32_t c = old.face_chart[f];
            if (c >= old_n || !old.pinned(c)) continue;
            const uint32_t d = to[f] == ~0u ? ~0u : L.face_chart[to[f]];
            if (d >= L.charts || (goes[c] != ~0u && goes[c] != d)) { ok[c] = 0; continue; }
            goes[c] = d;
            n[c]++;
        }
        // The old UVs, on the new corners.
        std::vector<float> uv = L.uv;
        for (uint32_t f = 0; f < was.face_count(); f++) {
            const uint32_t c = old.face_chart[f], k = was.face_size(f);
            if (c >= old_n || !old.pinned(c) || !ok[c] || to[f] == ~0u) continue;
            for (uint32_t j = 0; j < k; j++) {
                const uint32_t a = was.face_off[f] + j, b = rm.face_off[to[f]] + (j + turn[f]) % k;
                uv[2 * b] = old.uv[2 * a]; uv[2 * b + 1] = old.uv[2 * a + 1];
            }
        }
        // A seam that ends inside an island cuts it open without splitting it: an edge that was
        // open and isn't now (or the other way) is a seam changed.
        std::vector<uint8_t> moved(L.charts, 0);
        std::map<std::pair<uint32_t, uint32_t>, std::pair<uint32_t, uint32_t>> side;   // edge -> its corners in the first face
        auto open = [](const std::vector<float>& q, uint32_t a, uint32_t b) { return q[2 * a] != q[2 * b] || q[2 * a + 1] != q[2 * b + 1]; };
        for (uint32_t f = 0; f < rm.face_count(); f++) {
            const uint32_t k = rm.face_size(f), o = rm.face_off[f];
            if (L.face_chart[f] >= L.charts) continue;
            for (uint32_t j = 0; j < k; j++) {
                uint32_t a = o + j, b = o + (j + 1) % k;
                if (rm.faces[a] > rm.faces[b]) std::swap(a, b);
                const auto it = side.find({rm.faces[a], rm.faces[b]});
                if (it == side.end()) { side[{rm.faces[a], rm.faces[b]}] = {a, b}; continue; }
                const uint32_t c = it->second.first, d = it->second.second;
                const uint32_t g = (uint32_t)(std::upper_bound(rm.face_off.begin(), rm.face_off.end(), c) - rm.face_off.begin()) - 1;
                if (L.face_chart[g] != L.face_chart[f]) continue;   // a border either way
                if ((open(L.uv, a, c) || open(L.uv, b, d)) != (open(uv, a, c) || open(uv, b, d))) moved[L.face_chart[f]] = 1;
            }
        }
        for (uint32_t c = 0; c < old_n; c++) {
            const uint32_t d = goes[c];
            if (!old.pinned(c) || !ok[c] || d == ~0u || n[c] != size[d] || moved[d]) continue;
            for (uint32_t f = 0; f < rm.face_count(); f++)
                if (L.face_chart[f] == d) std::copy(&uv[2 * rm.face_off[f]], &uv[0] + 2 * rm.face_off[f + 1], &L.uv[2 * rm.face_off[f]]);
            L.pins.resize(L.charts, 0);
            L.pins[d] = 1;
            if (c < old.names.size()) { L.names.resize(L.charts); L.names[d] = old.names[c]; }
            kept++;
        }
    }
    // The mouth's island is its sheet, wherever that lies: it only goes when the mouth does.
    float m[6];
    if (old.mouth_faces && old.pinned(old.charts - 1) && uv_mouth_place(old, m) && uv_mouth_put(rm, L, m)) {
        L.pins.resize(L.charts, 0);
        L.pins.back() = 1;
        if (old.names.size() == old.charts) L.names.back() = old.names.back();
        kept++;
    }
    return pins - kept;
}
