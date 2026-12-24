// Dyntopo's bubble removal (tri_dyntopo.h, untangle): where a stroke went over a line along which the skin passes through
// itself, the skin hidden behind that line goes and the two edges left are joined.
//
//   1. crossings among the stroke's own triangles (a hashed grid); none = done, which is nearly every stroke
//   2. the seam is followed past the brush to its end: half a seam can't be closed
//   3. the crossing triangles are cut out with one ring round them (without the ring a seam that runs out in the middle
//      of the skin doesn't separate anything)
//   4. each piece that leaves goes by its winding number just outside it: 0 = the model's outer skin, it stays; -1 = a
//      loop of skin turned inside out, it is turned back (dropping it would take a piece of the visible shape); anything
//      else = buried, it goes
//   5. each hole is closed with the cheapest triangulation of its rim, and the join is smoothed a little
// A seam it can't close cleanly is left as it was.
#include "tri_dyntopo.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <numeric>
#include <unordered_map>
#include <unordered_set>
#ifndef __EMSCRIPTEN__
#include <thread>
#endif

namespace tri_dyntopo {
namespace {

using Clock = std::chrono::steady_clock;
double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

struct V3 { float x, y, z; };
inline V3 sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float len(V3 a) { return std::sqrt(dot(a, a)); }

constexpr int   kMinHidden = 8;        // a hidden piece smaller than this is a fold, not a bubble: Smooth's business
constexpr int   kSpeck     = 16;       // a piece this small between cuts goes with them
constexpr size_t kMaxPairs = 200000;   // a seam longer than this isn't followed
constexpr size_t kMaxFlood = 4000000;
constexpr double kTurn = 150.0;       // doubling back costs as much as this many squared edges (Filler)
const char* const kFold = "only a fold";

struct Uf {
    std::vector<int> p;
    explicit Uf(size_t n) : p(n) { std::iota(p.begin(), p.end(), 0); }
    int find(int a) { while (p[size_t(a)] != a) { p[size_t(a)] = p[size_t(p[size_t(a)])]; a = p[size_t(a)]; } return a; }
    void join(int a, int b) { a = find(a); b = find(b); if (a != b) p[size_t(std::max(a, b))] = std::min(a, b); }
};

struct Skin {
    const MeshView& m;
    V3 at(uint32_t v) const { return {m.x[v], m.y[v], m.z[v]}; }
    const uint32_t* tri(uint32_t t) const { return &m.idx[3 * size_t(t)]; }
    V3 normal(uint32_t t) const { const uint32_t* c = tri(t); const V3 a = at(c[0]); return cross(sub(at(c[1]), a), sub(at(c[2]), a)); }
    bool full(uint32_t t) const {
        const uint32_t* c = tri(t);
        return m.mask && m.mask[c[0]] >= kFullMask && m.mask[c[1]] >= kFullMask && m.mask[c[2]] >= kFullMask;
    }
    // The triangle across edge a -> b of t, UINT32_MAX = the mesh's border.
    uint32_t across(uint32_t t, uint32_t a, uint32_t b) const {
        for (uint32_t j = m.vt_off[a]; j < m.vt_off[a + 1]; ++j) {
            const uint32_t u = m.vt_list[j];
            const uint32_t* c = tri(u);
            if (u != t && (c[0] == b || c[1] == b || c[2] == b)) return u;
        }
        return UINT32_MAX;
    }
    template <class F> void ring(uint32_t t, F fn) const {   // the triangles round its corners (some twice)
        for (int k = 0; k < 3; ++k) {
            const uint32_t v = tri(t)[k];
            for (uint32_t j = m.vt_off[v]; j < m.vt_off[v + 1]; ++j) if (m.vt_list[j] != t) fn(m.vt_list[j]);
        }
    }
};

// Do two triangles pass through each other? Only for two that share no corner.
bool pierces(const V3* s, const V3* t, const float ds[3], V3 n) {   // an edge of s through t; ds = s's corners off t's plane
    for (int k = 0; k < 3; ++k) {
        const int l = (k + 1) % 3;
        if ((ds[k] > 0) == (ds[l] > 0)) continue;
        const float f = ds[k] / (ds[k] - ds[l]);
        const V3 e = sub(s[l], s[k]), q = {s[k].x + e.x * f, s[k].y + e.y * f, s[k].z + e.z * f};
        bool in = true;
        for (int i = 0; i < 3 && in; ++i) in = dot(cross(sub(t[(i + 1) % 3], t[i]), sub(q, t[i])), n) >= 0;
        if (in) return true;
    }
    return false;
}
bool crosses(const Skin& s, uint32_t a, uint32_t b) {
    const uint32_t *ca = s.tri(a), *cb = s.tri(b);
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) if (ca[i] == cb[j]) return false;
    const V3 o = s.at(ca[0]);   // from a corner of the first: small numbers
    V3 A[3], B[3];
    for (int k = 0; k < 3; ++k) { A[k] = sub(s.at(ca[k]), o); B[k] = sub(s.at(cb[k]), o); }
    const V3 na = cross(sub(A[1], A[0]), sub(A[2], A[0]));
    float db[3], da[3];
    for (int k = 0; k < 3; ++k) db[k] = dot(sub(B[k], A[0]), na);
    if ((db[0] > 0) == (db[1] > 0) && (db[0] > 0) == (db[2] > 0)) return false;
    const V3 nb = cross(sub(B[1], B[0]), sub(B[2], B[0]));
    for (int k = 0; k < 3; ++k) da[k] = dot(sub(A[k], B[0]), nb);
    if ((da[0] > 0) == (da[1] > 0) && (da[0] > 0) == (da[2] > 0)) return false;
    return pierces(B, A, db, na) || pierces(A, B, da, nb);
}

using Pair = std::pair<uint32_t, uint32_t>;

// Every crossing pair among these triangles.
void find_crossings(const Skin& s, const std::vector<uint32_t>& T, std::vector<Pair>& out) {
    const int n = int(T.size());
    if (n < 2) return;
    struct Box { float lo[3], hi[3]; };
    std::vector<Box> bx(static_cast<size_t>(n));
    double ext = 0;
    V3 org{1e30f, 1e30f, 1e30f};
    for (int i = 0; i < n; ++i) {
        const uint32_t* c = s.tri(T[size_t(i)]);
        const V3 p[3] = {s.at(c[0]), s.at(c[1]), s.at(c[2])};
        Box& b = bx[size_t(i)];
        b.lo[0] = std::min({p[0].x, p[1].x, p[2].x}); b.hi[0] = std::max({p[0].x, p[1].x, p[2].x});
        b.lo[1] = std::min({p[0].y, p[1].y, p[2].y}); b.hi[1] = std::max({p[0].y, p[1].y, p[2].y});
        b.lo[2] = std::min({p[0].z, p[1].z, p[2].z}); b.hi[2] = std::max({p[0].z, p[1].z, p[2].z});
        ext += std::max({b.hi[0] - b.lo[0], b.hi[1] - b.lo[1], b.hi[2] - b.lo[2]});
        org.x = std::min(org.x, b.lo[0]); org.y = std::min(org.y, b.lo[1]); org.z = std::min(org.z, b.lo[2]);
    }
    const float h = float(ext / n) * 2.0f;
    if (!(h > 0)) return;
    const float ih = 1.0f / h;
    const float o[3] = {org.x, org.y, org.z};
    uint32_t M = 1;
    while (M < uint32_t(2 * n)) M <<= 1;
    auto cell = [&](int x, int y, int z) { return (uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u ^ uint32_t(z) * 83492791u) & (M - 1); };
    auto each = [&](const Box& b, auto fn) {
        int l[3], u[3];
        for (int k = 0; k < 3; ++k) { l[k] = int((b.lo[k] - o[k]) * ih); u[k] = int((b.hi[k] - o[k]) * ih); }
        for (int x = l[0]; x <= u[0]; ++x) for (int y = l[1]; y <= u[1]; ++y) for (int z = l[2]; z <= u[2]; ++z) fn(x, y, z);
    };
    std::vector<uint32_t> off(size_t(M) + 1, 0);
    for (const Box& b : bx) each(b, [&](int x, int y, int z) { ++off[cell(x, y, z) + 1]; });
    for (uint32_t k = 0; k < M; ++k) off[k + 1] += off[k];
    std::vector<int> li(off[M]);
    {
        std::vector<uint32_t> cur(off.begin(), off.end() - 1);
        for (int i = 0; i < n; ++i) each(bx[size_t(i)], [&](int x, int y, int z) { li[cur[cell(x, y, z)]++] = i; });
    }
    auto run = [&](int i0, int i1, std::vector<Pair>& found) {
        for (int i = i0; i < i1; ++i) {
            const Box& a = bx[size_t(i)];
            each(a, [&](int x, int y, int z) {
                const uint32_t c = cell(x, y, z);
                const int at[3] = {x, y, z};
                for (uint32_t u = off[c]; u < off[c + 1]; ++u) {
                    const int j = li[u];
                    if (j <= i) continue;
                    const Box& b = bx[size_t(j)];
                    if (a.hi[0] < b.lo[0] || b.hi[0] < a.lo[0] || a.hi[1] < b.lo[1] || b.hi[1] < a.lo[1] ||
                        a.hi[2] < b.lo[2] || b.hi[2] < a.lo[2]) continue;
                    // met once: in the first cell the two boxes share
                    bool first = true;
                    for (int k = 0; k < 3 && first; ++k) first = int((std::max(a.lo[k], b.lo[k]) - o[k]) * ih) == at[k];
                    if (first && crosses(s, T[size_t(i)], T[size_t(j)])) found.push_back({T[size_t(i)], T[size_t(j)]});
                }
            });
        }
    };
#ifndef __EMSCRIPTEN__
    const int nt = std::min({n / 4000, int(std::thread::hardware_concurrency()), 8});
    if (nt > 1) {
        std::vector<std::vector<Pair>> part(static_cast<size_t>(nt));
        std::vector<std::thread> pool;
        for (int t = 0; t < nt; ++t)
            pool.emplace_back([&, t] { run(int(int64_t(n) * t / nt), int(int64_t(n) * (t + 1) / nt), part[size_t(t)]); });
        for (auto& th : pool) th.join();
        for (const auto& f : part) out.insert(out.end(), f.begin(), f.end());
        return;
    }
#endif
    run(0, n, out);
}

// The crossings joined to these: the next one along a seam is always between a neighbour of one side and the other.
bool follow(const Skin& s, std::vector<Pair>& pairs) {
    auto key = [](Pair p) { return (uint64_t(std::min(p.first, p.second)) << 32) | std::max(p.first, p.second); };
    std::unordered_set<uint64_t> seen;   // tested, crossing or not
    for (const Pair& p : pairs) seen.insert(key(p));
    for (size_t i = 0; i < pairs.size(); ++i) {
        if (pairs.size() > kMaxPairs) return false;
        const Pair p = pairs[i];
        s.ring(p.first, [&](uint32_t t) { if (t != p.second && seen.insert(key({t, p.second})).second && crosses(s, t, p.second)) pairs.push_back({t, p.second}); });
        s.ring(p.second, [&](uint32_t t) { if (t != p.first && seen.insert(key({p.first, t})).second && crosses(s, p.first, t)) pairs.push_back({p.first, t}); });
    }
    return true;
}

// Winding numbers by counting the skin's crossings along rays: out through the skin +1, in through it -1. One pass over
// the mesh for all of them; only triangles in the rays' own narrow shadow cost more than a look.
struct Probe { double p[3]; int w[3]; };   // w = along +x, +y, +z: all the same on a closed mesh
void wind(const Skin& s, std::vector<Probe>& pr) {
    if (pr.empty()) return;
    constexpr int G = 48;
    struct Axis { double lo[2], hi[2], inv[2], wmin; std::vector<int> off, li; };
    Axis ax[3];
    for (int a = 0; a < 3; ++a) {
        Axis& A = ax[a];
        const int U = (a + 1) % 3, V = (a + 2) % 3;
        for (int k = 0; k < 2; ++k) { A.lo[k] = 1e300; A.hi[k] = -1e300; }
        A.wmin = 1e300;
        for (const Probe& q : pr) {
            const double uv[2] = {q.p[U], q.p[V]};
            for (int k = 0; k < 2; ++k) { A.lo[k] = std::min(A.lo[k], uv[k]); A.hi[k] = std::max(A.hi[k], uv[k]); }
            A.wmin = std::min(A.wmin, q.p[a]);
        }
        for (int k = 0; k < 2; ++k) A.inv[k] = A.hi[k] > A.lo[k] ? (G - 1e-6) / (A.hi[k] - A.lo[k]) : 0.0;
        A.off.assign(G * G + 1, 0);
        auto bin = [&](const Probe& q) { return int((q.p[U] - A.lo[0]) * A.inv[0]) * G + int((q.p[V] - A.lo[1]) * A.inv[1]); };
        for (const Probe& q : pr) ++A.off[size_t(bin(q)) + 1];
        for (int k = 0; k < G * G; ++k) A.off[size_t(k) + 1] += A.off[size_t(k)];
        A.li.resize(pr.size());
        std::vector<int> cur(A.off.begin(), A.off.end() - 1);
        for (size_t i = 0; i < pr.size(); ++i) A.li[size_t(cur[size_t(bin(pr[i]))]++)] = int(i);
    }
    auto run = [&](uint32_t t0, uint32_t t1, std::vector<int>& w) {
        w.assign(3 * pr.size(), 0);
        for (uint32_t t = t0; t < t1; ++t) {
            const uint32_t* c = s.tri(t);
            const float P[3][3] = {{s.m.x[c[0]], s.m.y[c[0]], s.m.z[c[0]]}, {s.m.x[c[1]], s.m.y[c[1]], s.m.z[c[1]]},
                                   {s.m.x[c[2]], s.m.y[c[2]], s.m.z[c[2]]}};
            float lo[3], hi[3];
            for (int k = 0; k < 3; ++k) { lo[k] = std::min({P[0][k], P[1][k], P[2][k]}); hi[k] = std::max({P[0][k], P[1][k], P[2][k]}); }
            for (int a = 0; a < 3; ++a) {
                const Axis& A = ax[a];
                const int U = (a + 1) % 3, V = (a + 2) % 3;
                if (hi[U] < A.lo[0] || lo[U] > A.hi[0] || hi[V] < A.lo[1] || lo[V] > A.hi[1] || hi[a] < A.wmin) continue;
                const int u0 = int((std::max(double(lo[U]), A.lo[0]) - A.lo[0]) * A.inv[0]), u1 = int((std::min(double(hi[U]), A.hi[0]) - A.lo[0]) * A.inv[0]);
                const int v0 = int((std::max(double(lo[V]), A.lo[1]) - A.lo[1]) * A.inv[1]), v1 = int((std::min(double(hi[V]), A.hi[1]) - A.lo[1]) * A.inv[1]);
                for (int gu = u0; gu <= u1; ++gu) for (int g = A.off[size_t(gu * G + v0)]; g < A.off[size_t(gu * G + v1) + 1]; ++g) {
                    const int i = A.li[size_t(g)];
                    const double* q = pr[size_t(i)].p;
                    double e[3];
                    for (int k = 0; k < 3; ++k) {   // the point against the side across from corner k, seen along the ray
                        const float *b = P[(k + 1) % 3], *d = P[(k + 2) % 3];
                        e[k] = (double(b[U]) - q[U]) * (double(d[V]) - q[V]) - (double(b[V]) - q[V]) * (double(d[U]) - q[U]);
                    }
                    if ((e[0] > 0) != (e[1] > 0) || (e[0] > 0) != (e[2] > 0)) continue;
                    const double sum = e[0] + e[1] + e[2];
                    if (sum == 0 || (e[0] * P[0][a] + e[1] * P[1][a] + e[2] * P[2][a]) / sum <= q[a]) continue;
                    w[3 * size_t(i) + size_t(a)] += e[0] > 0 ? 1 : -1;
                }
            }
        }
    };
    std::vector<int> w;
#ifndef __EMSCRIPTEN__
    const uint32_t nt = std::min({s.m.tc / 50000u, std::max(1u, std::thread::hardware_concurrency()), 12u});
    if (nt > 1) {
        std::vector<std::vector<int>> part(nt);
        std::vector<std::thread> pool;
        for (uint32_t t = 0; t < nt; ++t)
            pool.emplace_back([&, t] { run(uint32_t(uint64_t(s.m.tc) * t / nt), uint32_t(uint64_t(s.m.tc) * (t + 1) / nt), part[t]); });
        for (auto& th : pool) th.join();
        w = std::move(part[0]);
        for (uint32_t t = 1; t < nt; ++t) for (size_t i = 0; i < w.size(); ++i) w[i] += part[t][i];
    } else
#endif
    run(0, s.m.tc, w);
    for (size_t i = 0; i < pr.size(); ++i) for (int a = 0; a < 3; ++a) pr[i].w[a] = w[3 * i + size_t(a)];
}

// The cheapest triangulation of a closed run of rim vertices: least squared edge length, plus `turn` for doubling back.
// Across a thin crest the far side is nearer than the skin the rim should carry on to; the turn is what tells them apart.
// Only links up to `lim` count, which keeps a long seam's rim (two sides a few edges apart) at a handful of candidates per vertex.
struct Filler {
    const Skin& s;
    std::vector<uint32_t> id;          // the rim, in the new triangles' own direction
    std::vector<V3> P, out_n;          // position; normal of the skin across edge i -> i+1
    std::vector<uint8_t> has_n;
    float turn = 0;
    std::vector<std::vector<int>> to;  // i -> the j > i it may link to, ascending
    struct Cell { float cost; int k; };
    std::vector<std::vector<Cell>> best;
    const Cell* get(int i, int j) const {
        const auto& l = to[size_t(i)];
        const auto it = std::lower_bound(l.begin(), l.end(), j);
        return it != l.end() && *it == j ? &best[size_t(i)][size_t(it - l.begin())] : nullptr;
    }
    static float fold(V3 a, V3 b) {   // 0 flat .. 1 folded back on itself
        const float l = len(a) * len(b);
        return l > 0 ? 0.5f * (1.0f - dot(a, b) / l) : 0.5f;
    }
    V3 nrm(int i, int k, int j) const { return cross(sub(P[size_t(k)], P[size_t(i)]), sub(P[size_t(j)], P[size_t(i)])); }
    template <class Ok> bool solve(float lim, Ok ok, std::vector<uint32_t>& tris) {
        const int n = int(id.size());
        to.assign(size_t(n), {}); best.assign(size_t(n), {});
        size_t cells = 0;
        for (int i = 0; i < n; ++i) for (int j = i + 1; j < n; ++j) {
            if (j != i + 1 && !(i == 0 && j == n - 1)) {
                const V3 d = sub(P[size_t(i)], P[size_t(j)]);
                if (dot(d, d) > lim * lim || !ok(id[size_t(i)], id[size_t(j)])) continue;
            }
            to[size_t(i)].push_back(j);
            if (++cells > 3000000) return false;
        }
        for (int i = 0; i < n; ++i) best[size_t(i)].assign(to[size_t(i)].size(), {1e30f, -1});
        for (int i = n - 2; i >= 0; --i) for (size_t c = 0; c < to[size_t(i)].size(); ++c) {
            const int j = to[size_t(i)][c];
            Cell& b = best[size_t(i)][c];
            if (j == i + 1) { b.cost = 0; continue; }
            const V3 ij = sub(P[size_t(i)], P[size_t(j)]);
            const float l_ij = dot(ij, ij);
            for (size_t e = 0; e < c; ++e) {
                const int k = to[size_t(i)][e];
                const Cell& ik = best[size_t(i)][e];
                if (ik.cost >= b.cost) continue;
                const Cell* kj = get(k, j);
                if (!kj || ik.cost + kj->cost >= b.cost) continue;
                const V3 nn = nrm(i, k, j);
                const V3 a = sub(P[size_t(i)], P[size_t(k)]), d = sub(P[size_t(k)], P[size_t(j)]);
                const float l_ik = dot(a, a), l_kj = dot(d, d);
                float cost = ik.cost + kj->cost + l_ij + l_ik + l_kj;
                auto side = [&](int p, int q, const Cell& in) {
                    if (in.k >= 0) cost += turn * fold(nn, nrm(p, in.k, q));
                    else if (has_n[size_t(p)]) cost += turn * fold(nn, out_n[size_t(p)]);
                };
                side(i, k, ik); side(k, j, *kj);
                if (i == 0 && j == n - 1 && has_n[size_t(n - 1)]) cost += turn * fold(nn, out_n[size_t(n - 1)]);
                if (cost < b.cost) { b.cost = cost; b.k = k; }
            }
        }
        const Cell* top = get(0, n - 1);
        if (!top || top->k < 0) return false;
        std::vector<Pair> st{{0u, uint32_t(n - 1)}};
        while (!st.empty()) {
            const int i = int(st.back().first), j = int(st.back().second);
            st.pop_back();
            if (j == i + 1) continue;
            const Cell* c = get(i, j);
            tris.insert(tris.end(), {id[size_t(i)], id[size_t(c->k)], id[size_t(j)]});
            st.push_back({uint32_t(i), uint32_t(c->k)}); st.push_back({uint32_t(c->k), uint32_t(j)});
        }
        return true;
    }
};

// The rim follows triangle edges, so the join comes out as a saw line: its vertices and the ring round them settle toward
// their neighbours' middle, the ring half as much. Masked ones don't move.
void smooth_join(const Skin& s, const std::unordered_set<uint32_t>& rem, const std::vector<uint32_t>& rim, Result& out) {
    std::unordered_map<uint32_t, int> at;
    std::vector<uint32_t> v;
    std::vector<V3> p;
    std::vector<float> w;
    auto add = [&](uint32_t g, float k) {
        const auto it = at.emplace(g, int(v.size()));
        if (it.second) { v.push_back(g); p.push_back(s.at(g)); w.push_back(s.m.mask && s.m.mask[g] >= 0.5f ? 0.0f : k); }
        return it.first->second;
    };
    std::unordered_map<uint32_t, std::vector<uint32_t>> fresh;   // the new triangles round a vertex
    for (size_t t = 0; t < out.tris.size(); t += 3) for (int k = 0; k < 3; ++k) fresh[out.tris[t + size_t(k)]].push_back(uint32_t(t));
    std::vector<std::vector<int>> nb;
    auto round = [&](uint32_t g, auto fn) {
        for (uint32_t j = s.m.vt_off[g]; j < s.m.vt_off[g + 1]; ++j) if (!rem.count(s.m.vt_list[j])) for (int k = 0; k < 3; ++k) fn(s.tri(s.m.vt_list[j])[k]);
        const auto it = fresh.find(g);
        if (it != fresh.end()) for (uint32_t t : it->second) for (int k = 0; k < 3; ++k) fn(out.tris[t + size_t(k)]);
    };
    for (uint32_t g : rim) add(g, 1.0f);
    const size_t n0 = v.size();
    for (size_t i = 0; i < n0; ++i) round(v[i], [&](uint32_t g) { add(g, 0.5f); });
    const size_t n1 = v.size();
    for (size_t i = 0; i < n1; ++i) {
        nb.emplace_back();
        round(v[i], [&](uint32_t g) { if (g != v[i]) { const int k = add(g, 0.0f); if (std::find(nb[i].begin(), nb[i].end(), k) == nb[i].end()) nb[i].push_back(k); } });
    }
    std::vector<V3> q(p);
    for (int it = 0; it < 6; ++it) {
        for (size_t i = 0; i < n1; ++i) {
            if (!(w[i] > 0) || nb[i].empty()) continue;
            V3 c{0, 0, 0};
            for (int k : nb[i]) { c.x += p[size_t(k)].x; c.y += p[size_t(k)].y; c.z += p[size_t(k)].z; }
            const float f = 1.0f / float(nb[i].size()), k = 0.5f * w[i];
            q[i] = {p[i].x + k * (c.x * f - p[i].x), p[i].y + k * (c.y * f - p[i].y), p[i].z + k * (c.z * f - p[i].z)};
        }
        std::swap(p, q);
        for (size_t i = n1; i < p.size(); ++i) p[i] = s.at(v[i]);
    }
    for (size_t i = 0; i < n1; ++i) if (w[i] > 0) { out.moved.push_back(v[i]); out.moved_pos.insert(out.moved_pos.end(), {p[i].x, p[i].y, p[i].z}); }
}

// Last look before anything is written: every edge that opens where triangles leave is taken by a new one, and no edge is
// used twice the same way round. A seam left tangled can be brushed again; a torn mesh can't be brushed whole.
bool sews_up(const Skin& s, const std::unordered_set<uint32_t>& rem, const Result& out) {
    auto key = [](uint32_t a, uint32_t b) { return (uint64_t(a) << 32) | b; };
    std::unordered_set<uint64_t> fresh, open;
    for (size_t t = 0; t < out.tris.size(); t += 3) for (int k = 0; k < 3; ++k)
        if (!fresh.insert(key(out.tris[t + size_t(k)], out.tris[t + size_t((k + 1) % 3)])).second) return false;
    for (uint32_t t : rem) {
        const uint32_t* c = s.tri(t);
        for (int k = 0; k < 3; ++k) {   // the skin across it stays: its side needs a partner again
            const uint32_t u = s.across(t, c[k], c[(k + 1) % 3]);
            if (u != UINT32_MAX && !rem.count(u)) open.insert(key(c[k], c[(k + 1) % 3]));
        }
    }
    for (uint64_t e : open) if (!fresh.count(e)) return false;
    for (uint64_t e : fresh) if (!open.count(e)) {   // inside the new skin: the other way round is new too, and the old skin has neither
        if (!fresh.count((e << 32) | (e >> 32))) return false;
        const uint32_t a = uint32_t(e >> 32), b = uint32_t(e);
        for (uint32_t j = s.m.vt_off[a]; j < s.m.vt_off[a + 1]; ++j) {
            const uint32_t t = s.m.vt_list[j], *c = s.tri(t);
            if (!rem.count(t) && (c[0] == b || c[1] == b || c[2] == b)) return false;
        }
    }
    return true;
}

}  // namespace

bool untangle(const MeshView& m, const std::vector<uint32_t>& touched, Result& out, TangleStats& st) {
    out = Result{};
    const bool trace = st.trace;
    st = TangleStats{};
    const auto t0 = Clock::now();
    const Skin s{m};
    // ---- 1. crossings under the brush ----
    std::vector<uint32_t> tris;
    {
        std::vector<uint32_t> all;
        all.reserve(touched.size() * 6);
        for (uint32_t v : touched) if (v < m.vc) all.insert(all.end(), m.vt_list + m.vt_off[v], m.vt_list + m.vt_off[v + 1]);
        std::sort(all.begin(), all.end());
        all.erase(std::unique(all.begin(), all.end()), all.end());
        for (uint32_t t : all) if (!s.full(t)) tris.push_back(t);
    }
    std::vector<Pair> pairs;
    find_crossings(s, tris, pairs);
    st.checked = int(tris.size());
    st.found = int(pairs.size());
    st.ms_find = ms_since(t0);
    if (pairs.empty()) return false;
    const auto t1 = Clock::now();
    auto done = [&](const char* why) { st.why = why; st.ms_fix = ms_since(t1); return false; };
    // ---- 2. their seams, whole ----
    std::sort(pairs.begin(), pairs.end());   // the same order whatever the threads did
    if (!follow(s, pairs)) return done("the seam is too long to follow");
    // ---- 3. the cut: every crossing triangle and one ring ----
    std::unordered_map<uint32_t, int> cut;   // triangle -> its place in cl
    std::vector<uint32_t> cl;
    auto add_cut = [&](uint32_t t) { if (cut.emplace(t, int(cl.size())).second) cl.push_back(t); };
    std::unordered_map<uint32_t, int> lab;
    struct Front { std::vector<uint32_t> tris; size_t next = 0; };
    std::vector<Front> fr;
    Uf uf(0);
    int main_piece = -1;
    auto piece_of = [&](uint32_t t) { const auto it = lab.find(t); return it == lab.end() ? -1 : uf.find(it->second); };
    enum Kind : uint8_t { NONE, OUTER, HIDDEN, FLIP, MIXED };
    std::vector<uint8_t> kind;
    for (int attempt = 0;; ++attempt) {
        st.pairs = int(pairs.size());
        cut.clear(); cl.clear(); lab.clear(); fr.clear();
        for (const Pair& p : pairs) { add_cut(p.first); add_cut(p.second); }
        {
            const size_t n0 = cl.size();
            for (size_t i = 0; i < n0; ++i) s.ring(cl[i], add_cut);
        }
        // ---- 4. pieces: floods from the cut's edge, side by side, until only one is still going (the rest of the model) ----
        for (uint32_t t : cl) for (int k = 0; k < 3; ++k) {
            const uint32_t u = s.across(t, s.tri(t)[k], s.tri(t)[(k + 1) % 3]);
            if (u == UINT32_MAX || cut.count(u) || !lab.emplace(u, int(fr.size())).second) continue;
            fr.push_back({{u}, 0});
        }
        if (fr.empty()) return done("nothing would be left");
        uf = Uf(fr.size());
        {
            std::vector<int> live(fr.size());
            std::iota(live.begin(), live.end(), 0);
            while (live.size() > 1) {
                if (lab.size() > kMaxFlood) return done("the pieces are too big");
                std::vector<int> still;
                for (int r0 : live) {
                    if (uf.find(r0) != r0) continue;
                    int r = r0;
                    for (int step = 0; step < 256 && fr[size_t(r)].next < fr[size_t(r)].tris.size(); ++step) {
                        const uint32_t t = fr[size_t(r)].tris[fr[size_t(r)].next++];
                        for (int k = 0; k < 3; ++k) {
                            const uint32_t u = s.across(t, s.tri(t)[k], s.tri(t)[(k + 1) % 3]);
                            if (u == UINT32_MAX || cut.count(u)) continue;
                            const auto it = lab.emplace(u, r);
                            if (it.second) { fr[size_t(r)].tris.push_back(u); continue; }
                            const int q = uf.find(it.first->second);
                            if (q == r) continue;
                            // two fronts met: one piece, what's been looked at in front
                            uf.join(q, r);
                            const int keep = uf.find(r), go = keep == r ? q : r;
                            Front &A = fr[size_t(keep)], &B = fr[size_t(go)];
                            std::vector<uint32_t> all;
                            all.reserve(A.tris.size() + B.tris.size());
                            all.insert(all.end(), A.tris.begin(), A.tris.begin() + std::ptrdiff_t(A.next));
                            all.insert(all.end(), B.tris.begin(), B.tris.begin() + std::ptrdiff_t(B.next));
                            const size_t nx = all.size();
                            all.insert(all.end(), A.tris.begin() + std::ptrdiff_t(A.next), A.tris.end());
                            all.insert(all.end(), B.tris.begin() + std::ptrdiff_t(B.next), B.tris.end());
                            A.tris = std::move(all); A.next = nx;
                            B = Front{};
                            r = keep;   // and on with this triangle's other sides
                        }
                    }
                }
                for (int r : live) if (uf.find(r) == r && fr[size_t(r)].next < fr[size_t(r)].tris.size()) still.push_back(r);
                if (still.empty()) break;
                live = std::move(still);
            }
            size_t most = 0;
            for (size_t r = 0; r < fr.size(); ++r) {
                if (uf.find(int(r)) != int(r)) continue;
                const size_t n = fr[r].tris.size() + (fr[r].next < fr[r].tris.size() ? kMaxFlood : 0);   // unfinished = the biggest
                if (n > most) { most = n; main_piece = int(r); }
            }
        }
        // ---- hidden or not ----
        kind.assign(fr.size(), NONE);
        bool mixed = false;
        {
            std::vector<Probe> pr;
            std::vector<int> whose;
            for (size_t r = 0; r < fr.size(); ++r) {
                if (uf.find(int(r)) != int(r)) continue;
                const auto& T = fr[r].tris;
                const size_t n = std::min<size_t>(T.size(), 32);
                for (size_t i = 0; i < n; ++i) {
                    const uint32_t t = T[i * T.size() / n];
                    const uint32_t* c = s.tri(t);
                    const V3 a = s.at(c[0]), b = s.at(c[1]), d = s.at(c[2]), nn = s.normal(t);
                    const double l = len(nn), e = std::sqrt(l);
                    if (!(l > 0)) continue;
                    // a hair off the skin, and off its middle, so that no ray runs along an edge of a regular mesh
                    Probe q{};
                    q.p[0] = 0.35 * a.x + 0.33 * b.x + 0.32 * d.x + 0.02 * e * nn.x / l;
                    q.p[1] = 0.35 * a.y + 0.33 * b.y + 0.32 * d.y + 0.02 * e * nn.y / l;
                    q.p[2] = 0.35 * a.z + 0.33 * b.z + 0.32 * d.z + 0.02 * e * nn.z / l;
                    pr.push_back(q); whose.push_back(int(r));
                }
            }
            wind(s, pr);
            std::vector<int> n(fr.size(), 0), in(fr.size(), 0), rev(fr.size(), 0);   // probes that say something, buried, inside out
            for (size_t i = 0; i < pr.size(); ++i) {
                const Probe& q = pr[i];
                if (q.w[0] != q.w[1] || q.w[0] != q.w[2]) continue;   // the mesh is open there: no saying
                ++n[size_t(whose[i])];
                in[size_t(whose[i])] += q.w[0] != 0 && q.w[0] != -1;
                rev[size_t(whose[i])] += q.w[0] == -1;
            }
            for (size_t r = 0; r < fr.size(); ++r) {
                if (uf.find(int(r)) != int(r)) continue;
                const float all = float(std::max(1, n[r])), f = float(in[r]) / all, b = float(rev[r]) / all;
                kind[r] = !n[r] ? MIXED : f >= 0.8f ? HIDDEN : b >= 0.8f ? FLIP : f + b <= 0.2f ? OUTER : MIXED;
                if (int(r) == main_piece && n[r] && f + b < 0.5f) kind[r] = OUTER;
                mixed = mixed || (kind[r] == MIXED && fr[r].tris.size() >= size_t(kSpeck));
                if (trace) std::printf("[untangle]   piece %zu: %zu tris%s, of %d probes %d buried, %d inside out\n", r, fr[r].tris.size(),
                                          int(r) == main_piece ? " (the rest)" : "", n[r], in[r], rev[r]);
            }
        }
        // Partly hidden = another seam runs through that piece, one the stroke didn't touch: found here and cut as well.
        if (!mixed || attempt == 4) break;
        std::vector<uint32_t> near(cl);
        for (const auto& e : lab) near.push_back(e.first);
        std::sort(near.begin(), near.end());
        std::vector<Pair> all;
        find_crossings(s, near, all);
        const size_t had = pairs.size();
        {
            std::unordered_set<uint64_t> known;
            for (const Pair& p : pairs) known.insert((uint64_t(std::min(p.first, p.second)) << 32) | std::max(p.first, p.second));
            std::sort(all.begin(), all.end());
            for (const Pair& p : all) if (known.insert((uint64_t(std::min(p.first, p.second)) << 32) | std::max(p.first, p.second)).second) pairs.push_back(p);
        }
        if (pairs.size() == had) break;
        if (!follow(s, pairs)) return done("the seam is too long to follow");
    }
    // ---- one skin or two? Separate parts in one mesh overlap on purpose ----
    Uf same(cl.size() + fr.size());
    for (size_t i = 0; i < cl.size(); ++i) for (int k = 0; k < 3; ++k) {
        const uint32_t t = cl[i], u = s.across(t, s.tri(t)[k], s.tri(t)[(k + 1) % 3]);
        if (u == UINT32_MAX) continue;
        const auto it = cut.find(u);
        same.join(int(i), it != cut.end() ? it->second : int(cl.size()) + piece_of(u));
    }
    std::unordered_set<uint32_t> two_skins;
    for (const Pair& p : pairs) if (same.find(cut[p.first]) != same.find(cut[p.second])) { two_skins.insert(p.first); two_skins.insert(p.second); }
    // ---- specks between cuts go with them, and the rim is trimmed until it is one clean line everywhere ----
    for (size_t r = 0; r < fr.size(); ++r)
        if (uf.find(int(r)) == int(r) && int(r) != main_piece && fr[r].tris.size() < size_t(kSpeck)) {
            if ((kind[r] == HIDDEN || kind[r] == FLIP) && fr[r].tris.size() >= size_t(kMinHidden)) continue;
            kind[r] = NONE;
            for (uint32_t t : fr[r].tris) add_cut(t);
        }
    auto stays = [&](uint32_t t) {
        if (cut.count(t)) return false;
        const int p = piece_of(t);
        return p < 0 || kind[size_t(p)] != HIDDEN;
    };
    for (int round = 0; round < 32; ++round) {
        std::vector<uint32_t> more;
        std::unordered_map<uint32_t, int> out_of;   // rim vertex -> rim edges leaving it
        std::unordered_map<uint32_t, int> bites;
        for (size_t i = 0; i < cl.size(); ++i) for (int k = 0; k < 3; ++k) {
            const uint32_t a = s.tri(cl[i])[k], b = s.tri(cl[i])[(k + 1) % 3], u = s.across(cl[i], a, b);
            if (u == UINT32_MAX || !stays(u)) continue;
            ++out_of[a];
            if (++bites[u] >= 2) more.push_back(u);   // a tooth
        }
        for (const auto& e : out_of) {
            if (e.second < 2) continue;               // two rims touch in one point
            for (uint32_t j = m.vt_off[e.first]; j < m.vt_off[e.first + 1]; ++j) if (stays(m.vt_list[j])) more.push_back(m.vt_list[j]);
        }
        if (more.empty()) break;
        std::sort(more.begin(), more.end());
        for (uint32_t t : more) add_cut(t);
    }
    // ---- which cuts belong together: touching, or crossing each other ----
    Uf grp(cl.size());
    {
        std::unordered_map<uint32_t, int> at;
        for (size_t i = 0; i < cl.size(); ++i) for (int k = 0; k < 3; ++k) {
            const auto it = at.emplace(s.tri(cl[i])[k], int(i));
            if (!it.second) grp.join(it.first->second, int(i));
        }
        for (const Pair& p : pairs) grp.join(cut[p.first], cut[p.second]);
    }
    struct Group {
        std::vector<int> hidden;                      // pieces that go, or turn round, with it
        std::vector<std::vector<uint32_t>> rims;      // closed, in the new triangles' direction
        std::vector<uint32_t> fill;
        const char* bad = nullptr;
    };
    std::unordered_map<int, Group> groups;
    for (size_t i = 0; i < cl.size(); ++i) groups[grp.find(int(i))];
    std::unordered_map<uint64_t, uint32_t> rim_tri;   // rim edge a -> b (the new triangles' way round) -> the skin across it
    {
        std::unordered_map<uint32_t, uint32_t> next;  // the same as a chain
        std::unordered_map<uint32_t, int> own;
        for (size_t i = 0; i < cl.size(); ++i) {
            const int g = grp.find(int(i));
            Group& G = groups[g];
            if (two_skins.count(cl[i])) G.bad = "separate parts";
            if (s.full(cl[i])) G.bad = "masked";
            for (int k = 0; k < 3; ++k) {
                const uint32_t a = s.tri(cl[i])[k], b = s.tri(cl[i])[(k + 1) % 3], u = s.across(cl[i], a, b);
                if (u == UINT32_MAX) { G.bad = "it reaches the mesh's open edge"; continue; }
                if (cut.count(u)) continue;
                const int p = piece_of(u);
                if (p >= 0 && kind[size_t(p)] == MIXED) { G.bad = "part hidden, part not"; continue; }
                if (!stays(u)) { G.hidden.push_back(p); continue; }
                const bool turned = p >= 0 && kind[size_t(p)] == FLIP;   // its rim runs the other way round then
                if (turned) G.hidden.push_back(p);
                const uint32_t from = turned ? b : a, to = turned ? a : b;
                if (!next.emplace(from, to).second) G.bad = "rims that touch";
                own[from] = g;
                rim_tri[(uint64_t(from) << 32) | to] = u;
            }
        }
        std::vector<uint32_t> starts;
        for (const auto& e : next) starts.push_back(e.first);
        std::sort(starts.begin(), starts.end());
        std::unordered_set<uint32_t> used;
        for (uint32_t v0 : starts) {
            if (used.count(v0)) continue;
            std::vector<uint32_t> loop;
            uint32_t v = v0;
            bool closed = false;
            while (used.insert(v).second) {
                loop.push_back(v);
                const auto it = next.find(v);
                if (it == next.end()) break;
                v = it->second;
                if (v == v0) { closed = true; break; }
            }
            Group& G = groups[own[v0]];
            if (!closed) G.bad = "a rim that isn't closed";
            else G.rims.push_back(std::move(loop));
        }
    }
    // ---- 5. close each group's rims with one sheet ----
    std::vector<int> order;
    for (auto& g : groups) order.push_back(g.first);
    std::sort(order.begin(), order.end());
    auto across_rim = [&](uint32_t a, uint32_t b) {   // the normal of the skin across a rim edge, as it will face
        const uint32_t t = rim_tri.find((uint64_t(a) << 32) | b)->second;
        const V3 n = s.normal(t);
        const int p = piece_of(t);
        return p >= 0 && kind[size_t(p)] == FLIP ? V3{-n.x, -n.y, -n.z} : n;
    };
    for (int gi : order) {
        Group& G = groups[gi];
        std::sort(G.hidden.begin(), G.hidden.end());
        G.hidden.erase(std::unique(G.hidden.begin(), G.hidden.end()), G.hidden.end());
        ++st.seams;
        if (trace) {
            size_t n = 0;
            for (size_t i = 0; i < cl.size(); ++i) n += grp.find(int(i)) == gi;
            std::printf("[untangle]   seam %d: %zu tris cut, %zu hidden pieces, %zu rims:", gi, n, G.hidden.size(), G.rims.size());
            for (const auto& r : G.rims) std::printf(" %zu", r.size());
            std::printf("%s%s\n", G.bad ? " | left open: " : "", G.bad ? G.bad : "");
        }
        if (G.bad) continue;
        size_t hid = 0;
        for (int p : G.hidden) hid += fr[size_t(p)].tris.size();
        if (hid < size_t(kMinHidden)) { G.bad = kFold; continue; }
        if (G.rims.empty()) continue;   // a seam all inside what goes: nothing to close
        std::unordered_set<uint64_t> banned;
        // a link that is an edge of the skin already would be that edge a second time
        auto ok = [&](uint32_t a, uint32_t b) {
            if (a == b || banned.count((uint64_t(std::min(a, b)) << 32) | std::max(a, b))) return false;
            for (uint32_t j = m.vt_off[a]; j < m.vt_off[a + 1]; ++j) {
                const uint32_t t = m.vt_list[j], *c = s.tri(t);
                if ((c[0] == b || c[1] == b || c[2] == b) && stays(t)) return false;
            }
            return true;
        };
        // the rims, joined into one run where they come closest and face the same way
        std::unordered_map<uint32_t, V3> face;   // rim vertex -> the way its skin faces
        double edge = 0;
        size_t edges = 0;
        for (const auto& R : G.rims) for (size_t i = 0; i < R.size(); ++i) {
            const uint32_t a = R[i], b = R[(i + 1) % R.size()];
            const V3 on = across_rim(a, b);
            for (uint32_t v : {a, b}) { V3& f = face.emplace(v, V3{0, 0, 0}).first->second; f = {f.x + on.x, f.y + on.y, f.z + on.z}; }
            edge += len(sub(s.at(a), s.at(b)));
            ++edges;
        }
        edge /= double(edges);
        const float turn = float(kTurn * edge * edge);
        std::vector<uint32_t> run = G.rims[0];
        std::vector<char> in(G.rims.size(), 0);
        in[0] = 1;
        for (size_t left = G.rims.size() - 1; left > 0; --left) {
            float bd = 1e30f; size_t bi = 0, bl = 0, bj = 0;
            for (size_t l = 0; l < G.rims.size(); ++l) if (!in[l])
                for (size_t j = 0; j < G.rims[l].size(); ++j) for (size_t i = 0; i < run.size(); ++i) {
                    const V3 d = sub(s.at(run[i]), s.at(G.rims[l][j]));
                    float d2 = dot(d, d);
                    if (d2 < bd) d2 += turn * Filler::fold(face[run[i]], face[G.rims[l][j]]);
                    if (d2 < bd && ok(run[i], G.rims[l][j])) { bd = d2; bi = i; bl = l; bj = j; }
                }
            if (bd >= 1e30f) break;
            const auto& R = G.rims[bl];
            std::vector<uint32_t> way;   // to it, round it, and back
            for (size_t j = 0; j <= R.size(); ++j) way.push_back(R[(bj + j) % R.size()]);
            way.push_back(run[bi]);
            run.insert(run.begin() + std::ptrdiff_t(bi) + 1, way.begin(), way.end());
            in[bl] = 1;
        }
        Filler F{s, run, {}, {}, {}, 0.0f, {}, {}};
        F.turn = turn;
        for (size_t i = 0; i < run.size(); ++i) {
            const uint32_t a = run[i], b = run[(i + 1) % run.size()];
            F.P.push_back(s.at(a));
            F.has_n.push_back(rim_tri.count((uint64_t(a) << 32) | b) > 0);
            F.out_n.push_back(F.has_n.back() ? across_rim(a, b) : V3{0, 0, 0});
        }
        // Solved again without a link that came out twice (the run passes some rim vertices twice, once per tie).
        for (int tries = 0; tries < 12; ++tries) {
            bool filled = false;
            for (float lim = 5.0f; lim < 400.0f && !filled; lim *= 2.0f) {
                G.fill.clear();
                filled = F.solve(lim * float(edge), ok, G.fill);
            }
            G.bad = filled ? nullptr : "no way to close it";
            if (!filled) break;
            // every edge of the sheet once each way, the rim's against the skin's
            std::unordered_map<uint64_t, int> he;
            std::vector<uint64_t> twice;
            for (size_t t = 0; t < G.fill.size(); t += 3) for (int k = 0; k < 3; ++k) {
                const uint64_t e = (uint64_t(G.fill[t + size_t(k)]) << 32) | G.fill[t + size_t((k + 1) % 3)];
                if (++he[e] == 2) twice.push_back(e);
            }
            for (const auto& e : he) {
                const bool rim = rim_tri.count(e.first) > 0, back = he.count((e.first << 32) | (e.first >> 32)) > 0;
                if (rim == back) { G.bad = "a link used twice"; twice.push_back(e.first); }
            }
            if (twice.empty()) break;
            G.bad = "a link used twice";
            for (uint64_t e : twice) banned.insert(std::min(e, (e << 32) | (e >> 32)));
        }
        if (G.bad) continue;
        st.rims += int(G.rims.size());
        st.rim_max = std::max(st.rim_max, int(run.size()));
    }
    // a piece between two seams goes only if both close
    auto settle = [&] {
        for (bool again = true; again;) {
            again = false;
            std::unordered_set<int> held;
            for (int gi : order) if (groups[gi].bad) held.insert(groups[gi].hidden.begin(), groups[gi].hidden.end());
            for (int gi : order) {
                Group& G = groups[gi];
                if (G.bad) continue;
                for (int p : G.hidden) if (held.count(p)) { G.bad = "tied to one that can't be closed"; again = true; break; }
            }
        }
    };
    settle();
    {   // Never a whole part: one sitting inside another (an eye in a head) is buried all over, and that is no bubble. What
        // goes has to hang, seam by seam, on a rim that gets closed.
        Uf with(fr.size());
        std::unordered_set<int> hung;
        for (int gi : order) { const Group& G = groups[gi]; if (!G.bad) for (int p : G.hidden) with.join(G.hidden[0], p); }
        for (int gi : order) { const Group& G = groups[gi]; if (!G.bad && !G.fill.empty()) for (int p : G.hidden) hung.insert(with.find(p)); }
        for (int gi : order) {
            Group& G = groups[gi];
            if (!G.bad && G.fill.empty() && (G.hidden.empty() || !hung.count(with.find(G.hidden[0])))) G.bad = "a whole part is buried";
        }
    }
    settle();
    // ---- put together ----
    for (int gi : order) {
        Group& G = groups[gi];
        if (G.bad) continue;
        for (int p : G.hidden) for (uint32_t t : fr[size_t(p)].tris) if (s.full(t)) G.bad = "masked";   // masked skin stays as it is
    }
    settle();
    for (int gi : order) {
        const Group& G = groups[gi];
        if (G.bad) { if (!st.why || G.bad != kFold) st.why = G.bad; }
        else ++st.closed;
    }
    if (!st.closed) return done(st.why);
    // A pocket the join closes off from the rest is an air bubble inside the model (a dent whose mouth crossed shut): it
    // faces inward, nothing can reach it, it goes too. A part that faces outward stays, on its own.
    std::unordered_set<int> pocket;
    {
        Uf on(fr.size());
        std::unordered_map<uint32_t, int> at;   // rim vertex -> its piece
        for (const auto& e : rim_tri) { const int p = piece_of(e.second); if (p >= 0) { at[uint32_t(e.first >> 32)] = p; at[uint32_t(e.first)] = p; } }
        std::unordered_map<int, int> through;   // a seam left open still holds its pieces together
        for (int gi : order) {
            const Group& G = groups[gi];
            if (!G.bad) { for (size_t i = 1; i < G.fill.size(); ++i) if (at.count(G.fill[0]) && at.count(G.fill[i])) on.join(at[G.fill[0]], at[G.fill[i]]); }
        }
        for (size_t i = 0; i < cl.size(); ++i) {
            const int g = grp.find(int(i));
            if (!groups[g].bad) continue;
            for (int k = 0; k < 3; ++k) {
                const uint32_t u = s.across(cl[i], s.tri(cl[i])[k], s.tri(cl[i])[(k + 1) % 3]);
                const int p = u == UINT32_MAX || cut.count(u) ? -1 : piece_of(u);
                if (p >= 0) on.join(through.emplace(g, p).first->second, p);
            }
        }
        std::unordered_map<int, double> vol;
        const V3 o = s.at(s.tri(cl[0])[0]);
        auto add = [&](int p, uint32_t a, uint32_t b, uint32_t c) {
            const V3 x = sub(s.at(a), o), y = sub(s.at(b), o), z = sub(s.at(c), o);
            vol[on.find(p)] += double(dot(x, cross(y, z)));
        };
        for (size_t p = 0; p < fr.size(); ++p) {
            if (uf.find(int(p)) != int(p) || int(p) == main_piece || (kind[p] != OUTER && kind[p] != FLIP)) continue;
            if (on.find(int(p)) == on.find(main_piece)) continue;
            for (uint32_t t : fr[p].tris) { if (cut.count(t)) continue; const uint32_t* c = s.tri(t); if (kind[p] == FLIP) add(int(p), c[0], c[2], c[1]); else add(int(p), c[0], c[1], c[2]); }
        }
        for (int gi : order) {
            const Group& G = groups[gi];
            if (G.bad || G.fill.empty() || !at.count(G.fill[0]) || on.find(at[G.fill[0]]) == on.find(main_piece)) continue;
            for (size_t i = 0; i < G.fill.size(); i += 3) add(at[G.fill[0]], G.fill[i], G.fill[i + 1], G.fill[i + 2]);
        }
        for (size_t p = 0; p < fr.size(); ++p) {
            const auto it = uf.find(int(p)) == int(p) ? vol.find(on.find(int(p))) : vol.end();
            if (it == vol.end() || it->second >= 0 || (kind[p] != OUTER && kind[p] != FLIP)) continue;
            bool masked = false;
            for (uint32_t t : fr[p].tris) masked = masked || s.full(t);
            if (!masked) pocket.insert(int(p));
        }
        if (!pocket.empty()) {   // ...but only out of a part that keeps some skin: a cavity put there on purpose is all inward
            Uf part(fr.size());
            std::unordered_map<int, int> first;
            for (size_t i = 0; i < cl.size(); ++i) for (int k = 0; k < 3; ++k) {
                const uint32_t u = s.across(cl[i], s.tri(cl[i])[k], s.tri(cl[i])[(k + 1) % 3]);
                const int p = u == UINT32_MAX || cut.count(u) ? -1 : piece_of(u);
                if (p >= 0) part.join(first.emplace(grp.find(int(i)), p).first->second, p);
            }
            std::unordered_set<int> keeps;
            for (size_t p = 0; p < fr.size(); ++p)
                if (uf.find(int(p)) == int(p) && (kind[p] == OUTER || kind[p] == FLIP) && !pocket.count(int(p))) keeps.insert(part.find(int(p)));
            for (auto it = pocket.begin(); it != pocket.end();) it = keeps.count(part.find(*it)) ? std::next(it) : pocket.erase(it);
        }
        for (int gi : order) {
            Group& G = groups[gi];
            if (!G.bad && !G.fill.empty() && at.count(G.fill[0]) && pocket.count(at[G.fill[0]])) G.fill.clear();
        }
    }
    std::unordered_set<uint32_t> rem;
    std::unordered_set<int> turn;
    for (size_t i = 0; i < cl.size(); ++i) if (!groups[grp.find(int(i))].bad) rem.insert(cl[i]);
    for (int p : pocket) { rem.insert(fr[size_t(p)].tris.begin(), fr[size_t(p)].tris.end()); ++st.bubbles; }
    std::vector<uint32_t> rim_v;
    for (int gi : order) {
        const Group& G = groups[gi];
        if (G.bad) continue;
        out.tris.insert(out.tris.end(), G.fill.begin(), G.fill.end());
        for (int p : G.hidden) {
            if (pocket.count(p)) continue;
            if (kind[size_t(p)] == FLIP) { if (turn.insert(p).second) ++st.turned; }
            else if (rem.insert(fr[size_t(p)].tris[0]).second) { rem.insert(fr[size_t(p)].tris.begin(), fr[size_t(p)].tris.end()); ++st.bubbles; }
        }
    }
    st.tris_new = int(out.tris.size() / 3);
    rim_v = out.tris;
    std::sort(rim_v.begin(), rim_v.end());
    rim_v.erase(std::unique(rim_v.begin(), rim_v.end()), rim_v.end());
    {   // turned pieces: the same triangles the other way round
        std::vector<int> tl(turn.begin(), turn.end());
        std::sort(tl.begin(), tl.end());
        for (int p : tl) for (uint32_t t : fr[size_t(p)].tris) {
            if (cut.count(t)) continue;   // trimmed off its rim
            const uint32_t* c = s.tri(t);
            out.tris.insert(out.tris.end(), {c[0], c[2], c[1]});
            rem.insert(t);
        }
    }
    out.removed_slots.assign(rem.begin(), rem.end());
    std::sort(out.removed_slots.begin(), out.removed_slots.end());
    if (!sews_up(s, rem, out)) { out = Result{}; return done("wouldn't sew up"); }
    smooth_join(s, rem, rim_v, out);
    {   // vertices nothing uses any more
        const std::unordered_set<uint32_t> kept(out.tris.begin(), out.tris.end());
        std::unordered_set<uint32_t> seen;
        for (uint32_t t : out.removed_slots) for (int k = 0; k < 3; ++k) {
            const uint32_t v = s.tri(t)[k];
            if (kept.count(v) || !seen.insert(v).second) continue;
            bool dead = true;
            for (uint32_t j = m.vt_off[v]; j < m.vt_off[v + 1] && dead; ++j) dead = rem.count(m.vt_list[j]) > 0;
            if (dead) out.gone.push_back(v);
        }
        std::sort(out.gone.begin(), out.gone.end());
    }
    st.tris_gone = int(out.removed_slots.size());
    st.ms_fix = ms_since(t1);
    return true;
}

}  // namespace tri_dyntopo
