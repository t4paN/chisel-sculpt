// Quad flow patch layout — C++ port of flowshading/layout.py (post-graph stages) and
// chords.py. Function names follow the prototype so the two can be read side by side;
// numbers are checked against it on the smiley (flowshading/m3-highs/stages.py).
// Doubles throughout: the prototype is float64 and the solver sees the same costs.
#include "patch_layout.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <numeric>
#include <queue>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#ifndef __EMSCRIPTEN__
#include <thread>
#endif

namespace patch_layout {
void (*yield_hook)() = nullptr;
namespace {

constexpr double kPi  = 3.14159265358979323846;
constexpr double kInf = std::numeric_limits<double>::infinity();

// ---- small maths --------------------------------------------------------------------
struct V3 {
    double x = 0, y = 0, z = 0;
    double& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }
    double operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
};
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline V3 operator*(double s, V3 a) { return {a.x * s, a.y * s, a.z * s}; }
inline double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double norm(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 mirror(V3 a) { return {-a.x, a.y, a.z}; }

inline uint64_t ekey(int u, int v) {
    if (u > v) std::swap(u, v);
    return (uint64_t(uint32_t(u)) << 32) | uint32_t(v);
}
inline uint64_t dkey(int u, int v) { return (uint64_t(uint32_t(u)) << 32) | uint32_t(v); }

double median(std::vector<double> v) {
    if (v.empty()) return 0.0;
    size_t n = v.size(), m = n / 2;
    std::nth_element(v.begin(), v.begin() + m, v.end());
    double hi = v[m];
    if (n % 2) return hi;
    double lo = *std::max_element(v.begin(), v.begin() + m);
    return 0.5 * (lo + hi);
}

// np.interp on one coordinate track (xp ascending).
V3 interp(double t, const std::vector<double>& d, const std::vector<V3>& P) {
    if (t <= d.front()) return P.front();
    if (t >= d.back()) return P.back();
    size_t k = size_t(std::upper_bound(d.begin(), d.end(), t) - d.begin()) - 1;
    double dx = d[k + 1] - d[k];
    if (dx <= 0) return P[k];
    return P[k] + (P[k + 1] - P[k]) * ((t - d[k]) / dx);
}
std::vector<double> cumlen(const std::vector<V3>& P) {
    std::vector<double> d(P.size(), 0.0);
    for (size_t i = 1; i < P.size(); ++i) d[i] = d[i - 1] + norm(P[i] - P[i - 1]);
    return d;
}

// ---- threads (serial on the web: no pthreads there) -----------------------------------
template <class Fn> void par_for(int n, Fn fn) {
#ifdef __EMSCRIPTEN__
    for (int a = 0; a < n; a += 4096) { fn(a, std::min(n, a + 4096)); yield_point(); }
#else
    unsigned nt = std::min(std::max(1u, std::thread::hardware_concurrency()), 16u);
    if (n < 2048 || nt <= 1) { fn(0, n); return; }
    std::vector<std::thread> pool;
    int chunk = (n + int(nt) - 1) / int(nt);
    for (unsigned t = 0; t < nt; ++t) {
        int a = int(t) * chunk, b = std::min(n, a + chunk);
        if (a >= b) break;
        pool.emplace_back([=, &fn]() { fn(a, b); });
    }
    for (auto& th : pool) th.join();
#endif
}

// ---- nearest point (scipy cKDTree stand-in) -------------------------------------------
struct KdTree {
    const V3* P = nullptr;
    std::vector<int> id;
    struct Nd { int lo, hi, axis, l, r; double split; };
    std::vector<Nd> nd;
    void build(const V3* pts, int n) {
        P = pts; id.resize(size_t(n)); std::iota(id.begin(), id.end(), 0);
        nd.clear(); nd.reserve(size_t(n / 4 + 4));
        if (n) mk(0, n);
    }
    int mk(int lo, int hi) {
        int me = int(nd.size());
        nd.push_back({lo, hi, -1, -1, -1, 0.0});
        if (hi - lo <= 8) return me;
        V3 mn{kInf, kInf, kInf}, mx{-kInf, -kInf, -kInf};
        for (int i = lo; i < hi; ++i)
            for (int a = 0; a < 3; ++a) { double v = P[id[size_t(i)]][a]; mn[a] = std::min(mn[a], v); mx[a] = std::max(mx[a], v); }
        int ax = 0;
        for (int a = 1; a < 3; ++a) if (mx[a] - mn[a] > mx[ax] - mn[ax]) ax = a;
        int mid = (lo + hi) / 2;
        std::nth_element(id.begin() + lo, id.begin() + mid, id.begin() + hi,
                         [&](int a, int b) { return P[a][ax] < P[b][ax]; });
        double split = P[id[size_t(mid)]][ax];
        int l = mk(lo, mid), r = mk(mid, hi);
        nd[size_t(me)].axis = ax; nd[size_t(me)].l = l; nd[size_t(me)].r = r; nd[size_t(me)].split = split;
        return me;
    }
    void q(int k, const V3& x, int& best, double& bd) const {
        const Nd& n = nd[size_t(k)];
        if (n.axis < 0) {
            for (int i = n.lo; i < n.hi; ++i) {
                int p = id[size_t(i)]; V3 d = P[p] - x; double dd = dot(d, d);
                if (dd < bd || (dd == bd && p < best)) { bd = dd; best = p; }
            }
            return;
        }
        double diff = x[n.axis] - n.split;
        int first = diff < 0 ? n.l : n.r, second = diff < 0 ? n.r : n.l;
        q(first, x, best, bd);
        if (diff * diff <= bd) q(second, x, best, bd);
    }
    int nearest(const V3& x, double* dist = nullptr) const {
        int best = -1; double bd = kInf;
        if (!nd.empty()) q(0, x, best, bd);
        if (dist) *dist = std::sqrt(bd);
        return best;
    }
};

// dynamic share-out for uneven jobs (one patch each); serial on the web
template <class Fn> void par_each(int n, Fn fn) {
#ifdef __EMSCRIPTEN__
    for (int i = 0; i < n; ++i) { fn(i); yield_point(); }
#else
    unsigned nt = std::min(std::max(1u, std::thread::hardware_concurrency()), 16u);
    std::atomic<int> next{0};
    auto work = [&]() { for (int i; (i = next++) < n;) fn(i); };
    if (nt <= 1 || n < 2) { work(); return; }
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < nt; ++t) pool.emplace_back(work);
    for (auto& th : pool) th.join();
#endif
}

// A point held on the sculpt itself: a triangle and barycentric weights, not a free 3D position.
struct SP { int f = -1; double b[3] = {0, 0, 0}; };

// ---- the sculpt ---------------------------------------------------------------------
struct Surf {
    std::vector<V3> V, N;
    std::vector<std::array<int, 3>> F;
    std::unordered_map<uint64_t, std::array<int, 2>> ed;    // faces per edge, ascending
    std::vector<int> vf_start, vf;                            // vertex -> faces, ascending
    std::vector<int> tw;                                      // mirror twin per vertex (empty: not mirrored)
    std::unordered_map<uint64_t, int> face_of;               // sorted corner triple -> face
    std::vector<double> farea;
    std::vector<V3> fn;                                       // unit face normals
    std::vector<std::array<int, 3>> fadj;                     // face across the edge opposite corner k (-1: none)
    std::vector<int> ftw;                                     // mirror twin per face (empty: not mirrored)
    double area = 0;
    KdTree tree;

    void init(const Graph& g) {
        size_t nv = g.V.size() / 3, nf = g.F.size() / 3;
        V.resize(nv); F.resize(nf);
        for (size_t i = 0; i < nv; ++i) V[i] = {g.V[3 * i], g.V[3 * i + 1], g.V[3 * i + 2]};
        for (size_t i = 0; i < nf; ++i) F[i] = {g.F[3 * i], g.F[3 * i + 1], g.F[3 * i + 2]};
        N.assign(nv, V3{}); farea.resize(nf);
        for (size_t f = 0; f < nf; ++f) {
            const auto& t = F[f];
            V3 fn = cross(V[size_t(t[1])] - V[size_t(t[0])], V[size_t(t[2])] - V[size_t(t[0])]);
            farea[f] = 0.5 * norm(fn); area += farea[f];
            for (int k = 0; k < 3; ++k) N[size_t(t[size_t(k)])] = N[size_t(t[size_t(k)])] + fn;
        }
        for (auto& n : N) n = n * (1.0 / (norm(n) + 1e-30));
        yield_point();
        ed.reserve(nf * 2);
        for (size_t f = 0; f < nf; ++f)
            for (int i = 0; i < 3; ++i) {
                uint64_t k = ekey(F[f][size_t(i)], F[f][size_t((i + 1) % 3)]);
                auto it = ed.find(k);
                if (it == ed.end()) ed.emplace(k, std::array<int, 2>{int(f), -1});
                else if (it->second[1] < 0) it->second[1] = int(f);
            }
        vf_start.assign(nv + 1, 0);
        for (const auto& t : F) for (int v : t) vf_start[size_t(v) + 1]++;
        for (size_t i = 0; i < nv; ++i) vf_start[i + 1] += vf_start[i];
        vf.resize(size_t(vf_start[nv]));
        std::vector<int> fill(vf_start.begin(), vf_start.end() - 1);
        for (size_t f = 0; f < nf; ++f) for (int v : F[f]) vf[size_t(fill[size_t(v)]++)] = int(f);
        yield_point();
        tree.build(V.data(), int(nv));
        std::vector<int> tw_(nv); std::vector<double> dd(nv);
        par_for(int(nv), [&](int a, int b) { for (int i = a; i < b; ++i) tw_[size_t(i)] = tree.nearest(mirror(V[size_t(i)]), &dd[size_t(i)]); });
        double dmax = nv ? *std::max_element(dd.begin(), dd.end()) : 1.0;
        if (dmax < 1e-3) tw = tw_;
        face_of.reserve(nf);
        yield_point();
        for (size_t f = 0; f < nf; ++f) face_of[tri_key(F[f][0], F[f][1], F[f][2])] = int(f);
        yield_point();
        // these two only read the maps, one face each: all cores
        fn.resize(nf); fadj.assign(nf, {-1, -1, -1});
        par_for(int(nf), [&](int a, int b) {
            for (size_t f = size_t(a); f < size_t(b); ++f) {
                const auto& t = F[f];
                V3 c = cross(V[size_t(t[1])] - V[size_t(t[0])], V[size_t(t[2])] - V[size_t(t[0])]);
                fn[f] = c * (1.0 / (norm(c) + 1e-30));
                for (int k = 0; k < 3; ++k) {
                    const auto& e = ed.at(ekey(t[size_t((k + 1) % 3)], t[size_t((k + 2) % 3)]));
                    fadj[f][size_t(k)] = e[0] == int(f) ? e[1] : e[0];
                }
            }
        });
        if (!tw.empty()) {
            ftw.assign(nf, -1);
            par_for(int(nf), [&](int a, int b) {
                for (size_t f = size_t(a); f < size_t(b); ++f) {
                    const auto& t = F[f];
                    auto it = face_of.find(tri_key(tw[size_t(t[0])], tw[size_t(t[1])], tw[size_t(t[2])]));
                    if (it != face_of.end()) ftw[f] = it->second;
                }
            });
        }
    }
    V3 at(const SP& p) const {
        const auto& t = F[size_t(p.f)];
        return V[size_t(t[0])] * p.b[0] + V[size_t(t[1])] * p.b[1] + V[size_t(t[2])] * p.b[2];
    }
    // barycentric weights of x (taken into the triangle's plane)
    void bary(int f, const V3& x, double b[3]) const {
        const auto& t = F[size_t(f)];
        const V3 a = V[size_t(t[0])], v0 = V[size_t(t[1])] - a, v1 = V[size_t(t[2])] - a, v2 = x - a;
        double d00 = dot(v0, v0), d01 = dot(v0, v1), d11 = dot(v1, v1), d20 = dot(v2, v0), d21 = dot(v2, v1);
        double den = d00 * d11 - d01 * d01;
        if (!(den > 1e-300)) { b[0] = 1; b[1] = b[2] = 0; return; }
        b[1] = (d11 * d20 - d01 * d21) / den; b[2] = (d00 * d21 - d01 * d20) / den; b[0] = 1 - b[1] - b[2];
    }
    static void clamp_bary(double b[3]) {
        double s = 0;
        for (int k = 0; k < 3; ++k) { b[k] = std::max(0.0, b[k]); s += b[k]; }
        if (s > 0) for (int k = 0; k < 3; ++k) b[k] /= s;
        else { b[0] = 1; b[1] = b[2] = 0; }
    }
    SP at_vertex(int v) const {
        SP p; p.f = vf[size_t(vf_start[size_t(v)])];
        for (int k = 0; k < 3; ++k) p.b[k] = F[size_t(p.f)][size_t(k)] == v ? 1.0 : 0.0;
        return p;
    }
    // closest point on the triangles round seed and its ring, as a surface point
    SP locate(const V3& x, int seed) const {
        SP best; double bd = kInf; V3 bc;
        auto tri = [&](int f) {
            const auto& t = F[size_t(f)];
            V3 c = closest_on_tri(x, V[size_t(t[0])], V[size_t(t[1])], V[size_t(t[2])]);
            V3 d = c - x; double dd = dot(d, d);
            if (dd < bd) { bd = dd; best.f = f; bc = c; }
        };
        for (int k = vf_start[size_t(seed)]; k < vf_start[size_t(seed) + 1]; ++k) {
            int f = vf[size_t(k)]; tri(f);
            for (int v : F[size_t(f)])
                if (v != seed) for (int m = vf_start[size_t(v)]; m < vf_start[size_t(v) + 1]; ++m) tri(vf[size_t(m)]);
        }
        if (best.f >= 0) { bary(best.f, bc, best.b); clamp_bary(best.b); }
        return best;
    }
    SP locate_exact(const V3& x) const { return locate(x, tree.nearest(x)); }
    // the same spot on the other half (mirrored sculpts are exact copies, triangle for triangle)
    bool mirror_sp(const SP& p, SP& out) const {
        if (ftw.empty() || p.f < 0) return false;
        int g = ftw[size_t(p.f)];
        if (g < 0) return false;
        SP o; o.f = g; int hit = 0;
        for (int k = 0; k < 3; ++k) {
            int m = tw[size_t(F[size_t(p.f)][size_t(k)])];
            for (int j = 0; j < 3; ++j) if (F[size_t(g)][size_t(j)] == m) { o.b[j] = p.b[k]; hit |= 1 << j; }
        }
        if (hit != 7) return false;
        out = o; return true;
    }
    // Moves p by d along the sculpt: straight across each triangle, unfolded over every edge it
    // crosses. A point can't leave the surface or jump a gap to a nearer wall, which snapping to
    // the nearest surface point does in a pocket (the walls are nearer to the rim than the floor).
    SP walk(SP p, V3 d) const {
        if (p.f < 0) return p;
        d = d - fn[size_t(p.f)] * dot(d, fn[size_t(p.f)]);
        int came = -1;                                    // corner opposite the edge we came in over
        for (int step = 0; step < 256; ++step) {
            const auto& t = F[size_t(p.f)];
            double q[3]; bary(p.f, at(p) + d, q);
            if (came >= 0 && q[came] < 0) {               // running along the entry edge: rounding, not a way back
                q[came] = 0; double s = q[0] + q[1] + q[2];
                if (s > 0) for (double& w : q) w /= s;
            }
            if (q[0] >= 0 && q[1] >= 0 && q[2] >= 0) { std::copy(q, q + 3, p.b); return p; }
            int k = -1; double tmin = kInf;               // first weight to reach 0: leave over the edge opposite it
            for (int i = 0; i < 3; ++i)
                if (q[i] < 0) { double tt = p.b[i] / (p.b[i] - q[i]); if (tt < tmin) { tmin = tt; k = i; } }
            tmin = std::min(1.0, std::max(0.0, tmin));
            double e[3];
            for (int i = 0; i < 3; ++i) e[i] = p.b[i] + tmin * (q[i] - p.b[i]);
            e[k] = 0; clamp_bary(e);
            int g = fadj[size_t(p.f)][size_t(k)];
            if (g < 0) { std::copy(e, e + 3, p.b); return p; }   // open border: stop on it
            const int a = t[size_t((k + 1) % 3)], c = t[size_t((k + 2) % 3)];
            const V3 r = d * (1 - tmin);
            V3 eh = V[size_t(c)] - V[size_t(a)]; eh = eh * (1.0 / (norm(eh) + 1e-30));
            auto perp = [&](V3 w) { w = w - eh * dot(w, eh); return w * (1.0 / (norm(w) + 1e-30)); };
            const V3 out_f = perp(V[size_t(a)] - V[size_t(t[size_t(k)])]);
            const auto& tg = F[size_t(g)];
            int ia = -1, ic = -1, io = -1;
            for (int j = 0; j < 3; ++j) { if (tg[size_t(j)] == a) ia = j; else if (tg[size_t(j)] == c) ic = j; else io = j; }
            if (ia < 0 || ic < 0 || io < 0) { std::copy(e, e + 3, p.b); return p; }
            const V3 in_g = perp(V[size_t(tg[size_t(io)])] - V[size_t(a)]);
            d = eh * dot(r, eh) + in_g * dot(r, out_f);
            p.f = g; p.b[ia] = e[(k + 1) % 3]; p.b[ic] = e[(k + 2) % 3]; p.b[io] = 0;
            came = io;
        }
        clamp_bary(p.b);
        return p;
    }
    static uint64_t tri_key(int a, int b, int c) {
        int s[3] = {a, b, c}; std::sort(s, s + 3);
        return (uint64_t(uint32_t(s[0])) << 42) ^ (uint64_t(uint32_t(s[1])) << 21) ^ uint64_t(uint32_t(s[2]));
    }
    V3 project(const V3& x) const {
        int i = tree.nearest(x); const V3& n = N[size_t(i)];
        return x - n * dot(x - V[size_t(i)], n);
    }
    // The true closest point on the triangles round the nearest vertex and its ring. project()
    // flattens onto one tangent plane, which on a sharp rim misses by a third of a cell; fine
    // for the relax rounds (re-projected every round), not for points placed once.
    V3 project_exact(const V3& x) const {
        int i = tree.nearest(x);
        V3 best = x; double bd = kInf;
        auto tri = [&](int f) {
            const auto& t = F[size_t(f)];
            V3 c = closest_on_tri(x, V[size_t(t[0])], V[size_t(t[1])], V[size_t(t[2])]);
            V3 d = c - x; double dd = dot(d, d);
            if (dd < bd) { bd = dd; best = c; }
        };
        for (int k = vf_start[size_t(i)]; k < vf_start[size_t(i) + 1]; ++k) {
            int f = vf[size_t(k)]; tri(f);
            for (int v : F[size_t(f)])
                if (v != i) for (int m = vf_start[size_t(v)]; m < vf_start[size_t(v) + 1]; ++m) tri(vf[size_t(m)]);
        }
        return best;
    }
    // closest point on triangle abc (Ericson, Real-Time Collision Detection 5.1.5)
    static V3 closest_on_tri(const V3& p, const V3& a, const V3& b, const V3& c) {
        V3 ab = b - a, ac = c - a, ap = p - a;
        double d1 = dot(ab, ap), d2 = dot(ac, ap);
        if (d1 <= 0 && d2 <= 0) return a;
        V3 bp = p - b; double d3 = dot(ab, bp), d4 = dot(ac, bp);
        if (d3 >= 0 && d4 <= d3) return b;
        double vc = d1 * d4 - d3 * d2;
        if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
        V3 cp = p - c; double d5 = dot(ab, cp), d6 = dot(ac, cp);
        if (d6 >= 0 && d5 <= d6) return c;
        double vb = d5 * d2 - d1 * d6;
        if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
        double va = d3 * d6 - d5 * d4;
        if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
        double den = 1.0 / (va + vb + vc);
        return a + ab * (vb * den) + ac * (vc * den);
    }
};

// ---- the layout graph ---------------------------------------------------------------
struct Arc {
    std::vector<int> path;
    bool landmark = false;
    int regs[2] = {0, 0};
    std::vector<V3> P;
    double len = 0;
};
struct Sector {
    int node = 0, reg = 0;
    int out_a = 0, out_e = 0, in_a = 0, in_e = 0;
    double ang = 0;
    int u_out = 0, u_in = 0;
    int k = 2;                      // 1 = corner, 2 = runs straight
};
using Side = std::vector<std::pair<int, bool>>;   // (arc, walked reversed)

struct Quant {
    std::vector<int> order;                        // regions in patch order
    std::vector<std::vector<Side>> sides;          // per region
    std::vector<int> cnt;                          // cells per arc
    std::map<int, std::vector<int>> spokes;        // 3-/5-sided regions
};

struct Layout {
    const Surf& S;
    // Local Patch Layout: the open surface's border, pinned (Options::pin_loops): its edges, and per vertex 1
    std::unordered_set<uint64_t> pin_e;
    std::vector<char> pin_v;
    std::vector<std::vector<int>> pin_loops;       // as given; per vertex its loop and place in it (-1: none)
    std::vector<int> pin_lid, pin_idx;
    std::vector<int> hold;                          // Options::hold_verts
    bool pinned(const Arc& a) const { return !pin_e.empty() && pin_e.count(ekey(a.path[0], a.path[1])) > 0; }
    std::vector<V3> lm;
    KdTree lm_tree;
    std::vector<Arc> arcs;
    std::unordered_map<uint64_t, int> aedge;
    int nreg = 0;
    std::vector<int> reg;
    std::vector<uint64_t> reg_keys;                // the arc edges reg was labelled with, sorted
    std::vector<char> onarc;
    std::vector<int> nodes;
    std::vector<Sector> sec;
    std::unordered_map<int, std::vector<int>> node_sec;
    std::vector<int> by_in;                        // 2 * arc + end -> sector entering there
    std::vector<int> loop_order;                   // regions by first appearance in sector order
    std::vector<std::vector<std::vector<int>>> loops;
    std::vector<double> boost, roundness;
    std::set<int> ngon_ok, banned;
    std::vector<int> mismatched, split_poles;
    bool   self_sym_pairs = true;
    double spoke_ratio = 10.0;
    int    gen = 0;                                // bumped by every refresh (graph building caches)

    explicit Layout(const Surf& s) : S(s) {}

    std::vector<double> region_area() const {
        std::vector<double> ra(size_t(nreg), 0.0);
        for (size_t f = 0; f < S.F.size(); ++f) ra[size_t(reg[f])] += S.farea[f];
        return ra;
    }

    V3 arc_dir(int i, int end, int v, double reach = 0.07) const {
        std::vector<V3> P = arcs[size_t(i)].P;
        if (end == 1) std::reverse(P.begin(), P.end());
        std::vector<double> d = cumlen(P);
        double x = std::min(reach, 0.5 * d.back());
        int k = int(std::lower_bound(d.begin(), d.end(), x) - d.begin());
        k = std::min(int(P.size()) - 1, std::max(1, k));
        V3 t = P[size_t(k)] - P[0]; const V3& n = S.N[size_t(v)];
        t = t - n * dot(t, n);
        return t * (1.0 / (norm(t) + 1e-30));
    }

    // regions, smoothed arc shapes, nodes, the sectors round each node, loops
    void refresh() {
        ++gen;
        const size_t nf = S.F.size();
        aedge.clear();
        for (size_t i = 0; i < arcs.size(); ++i) {
            const auto& p = arcs[i].path;
            for (size_t k = 0; k + 1 < p.size(); ++k) aedge[ekey(p[k], p[k + 1])] = int(i);
        }
        // faces joined across every non-arc edge; labelled in order of their first face. The labels depend on
        // the set of arc edges alone, so when that hasn't changed (arcs only split at a point: enough_nodes'
        // 20 splits re-labelled 1.2M faces each, 1.9 s on a 606k chameleon, 2026-12-03) they stand.
        std::vector<uint64_t> keys; keys.reserve(aedge.size());
        for (const auto& kv : aedge) keys.push_back(kv.first);
        std::sort(keys.begin(), keys.end());
        if (keys != reg_keys || reg.size() != nf) {
            reg_keys.swap(keys);
            std::vector<int> par(nf); std::iota(par.begin(), par.end(), 0);
            std::function<int(int)> find = [&](int x) {
                while (par[size_t(x)] != x) { par[size_t(x)] = par[size_t(par[size_t(x)])]; x = par[size_t(x)]; }
                return x;
            };
            for (const auto& kv : S.ed) {
                if (kv.second[1] < 0 || aedge.count(kv.first)) continue;
                int a = find(kv.second[0]), b = find(kv.second[1]);
                if (a != b) par[size_t(std::max(a, b))] = std::min(a, b);
            }
            reg.assign(nf, -1); std::vector<int> lab(nf, -1); nreg = 0;
            for (size_t f = 0; f < nf; ++f) {
                int r = find(int(f));
                if (lab[size_t(r)] < 0) lab[size_t(r)] = nreg++;
                reg[f] = lab[size_t(r)];
            }
        }
        onarc.assign(S.V.size(), 0);
        for (auto& a : arcs) {
            const auto& p = a.path;
            for (int v : p) onarc[size_t(v)] = 1;
            const auto& fs = S.ed.at(ekey(p[0], p[1]));
            a.regs[0] = reg[size_t(fs[0])]; a.regs[1] = fs[1] >= 0 ? reg[size_t(fs[1])] : a.regs[0];
            std::vector<V3> P(p.size());
            for (size_t k = 0; k < p.size(); ++k) P[k] = S.V[size_t(p[k])];
            auto smooth = [&](int rounds) {
                std::vector<V3> T(P.size());
                for (int it = 0; it < rounds; ++it) {
                    for (size_t k = 1; k + 1 < P.size(); ++k) T[k] = 0.25 * P[k - 1] + 0.5 * P[k] + 0.25 * P[k + 1];
                    for (size_t k = 1; k + 1 < P.size(); ++k) P[k] = T[k];
                }
            };
            smooth(40);
            if (a.landmark && !lm.empty()) {
                // a landmark border takes the shape of the true line, not of the mesh edges beside it
                auto snap = [&](double lim) {
                    for (size_t k = 1; k + 1 < P.size(); ++k) {
                        double d; int i = lm_tree.nearest(P[k], &d);
                        if (d < lim) P[k] = lm[size_t(i)];
                    }
                };
                snap(0.02); smooth(3); snap(0.006);
            }
            a.P = P; a.len = cumlen(P).back();
        }
        std::set<int> ns;
        for (const auto& a : arcs) { ns.insert(a.path.front()); ns.insert(a.path.back()); }
        nodes.assign(ns.begin(), ns.end());
        // sectors: walk each node's face fan counter-clockwise, split at arc edges
        struct H { int u, a, e; };
        std::unordered_map<int, std::vector<H>> hl;
        for (size_t i = 0; i < arcs.size(); ++i) {
            const auto& p = arcs[i].path;
            hl[p.front()].push_back({p[1], int(i), 0});
            hl[p.back()].push_back({p[p.size() - 2], int(i), 1});
        }
        sec.clear(); node_sec.clear();
        for (int v : nodes) {
            std::vector<std::array<int, 3>> nxt;           // (a, b, face): face (v, a, b) ccw
            for (int i = S.vf_start[size_t(v)]; i < S.vf_start[size_t(v) + 1]; ++i) {
                int fi = S.vf[size_t(i)]; const auto& t = S.F[size_t(fi)];
                int k = t[0] == v ? 0 : (t[1] == v ? 1 : 2);
                nxt.push_back({t[size_t((k + 1) % 3)], t[size_t((k + 2) % 3)], fi});
            }
            auto nx = [&](int u) -> const std::array<int, 3>* {
                for (const auto& q : nxt) if (q[0] == u) return &q;
                return nullptr;
            };
            const auto& hv = hl[v];
            auto half = [&](int u) -> const H* {         // later entries win, like the dict
                const H* r = nullptr;
                for (const auto& h : hv) if (h.u == u) r = &h;
                return r;
            };
            // an open fan (a node on an open surface's border) is walked from its start, and has no sector
            // across the gap from its last arc back to its first
            int fan0 = -1;
            for (const auto& q : nxt) {
                bool led = false;
                for (const auto& q2 : nxt) if (q2[1] == q[0]) { led = true; break; }
                if (!led) { fan0 = q[0]; break; }
            }
            const int u_start = fan0 >= 0 && half(fan0) ? fan0 : hv[0].u;
            std::vector<int> order; int u = u_start;
            for (size_t it = 0; it < nxt.size() + 1; ++it) {
                if (half(u)) order.push_back(u);
                const auto* q = nx(u);
                if (!q) break;                            // open fan (mesh border): stop
                u = (*q)[1];
                if (u == u_start) break;
            }
            const size_t nsec = fan0 >= 0 ? (order.empty() ? 0 : order.size() - 1) : order.size();
            for (size_t q = 0; q < nsec; ++q) {
                int u0 = order[q], u1 = order[(q + 1) % order.size()];
                const H* h0 = half(u0); const H* h1 = half(u1);
                V3 d0 = arc_dir(h0->a, h0->e, v), d1 = arc_dir(h1->a, h1->e, v);
                const V3& n = S.N[size_t(v)];
                double ang = std::atan2(dot(cross(d0, d1), n), dot(d0, d1)) * 180.0 / kPi;
                ang = std::fmod(ang, 360.0); if (ang < 0) ang += 360.0;
                if (order.size() == 1) ang = 360.0;
                Sector s;
                s.node = v; s.reg = reg[size_t((*nx(u0))[2])];
                s.out_a = h0->a; s.out_e = h0->e; s.in_a = h1->a; s.in_e = h1->e;
                s.ang = ang; s.u_out = u0; s.u_in = u1;
                node_sec[v].push_back(int(sec.size())); sec.push_back(s);
            }
        }
        by_in.assign(arcs.size() * 2, -1);
        for (size_t i = 0; i < sec.size(); ++i) by_in[size_t(2 * sec[i].in_a + sec[i].in_e)] = int(i);
        // loops: per region, its border loops as sector ids in walking order (region on the left)
        loops.assign(size_t(nreg), {}); loop_order.clear();
        std::vector<char> seen(sec.size(), 0);
        for (size_t i0 = 0; i0 < sec.size(); ++i0) {
            if (seen[i0]) continue;
            std::vector<int> loop; int i = int(i0);
            while (i >= 0 && !seen[size_t(i)]) {
                seen[size_t(i)] = 1; loop.push_back(i);
                const Sector& s = sec[size_t(i)];
                i = by_in[size_t(2 * s.out_a + (1 - s.out_e))];
            }
            int r = sec[i0].reg;
            if (loops[size_t(r)].empty()) loop_order.push_back(r);
            loops[size_t(r)].push_back(loop);
        }
    }

    void split_arc_at(int v) {
        for (size_t i = 0; i < arcs.size(); ++i) {
            auto& p = arcs[i].path;
            auto it = std::find(p.begin() + 1, p.end() - 1, v);
            if (p.size() < 3 || it == p.end() - 1) continue;
            Arc na; na.path.assign(it, p.end()); na.landmark = arcs[i].landmark;
            p.erase(it + 1, p.end());
            arcs.push_back(na);
            return;
        }
    }

    int enough_nodes() {
        int n = 0;
        for (int it = 0; it < 20; ++it) {
            int bad = -1;
            for (int r = 0; r < nreg && bad < 0; ++r) {
                size_t c = 0;
                for (const auto& l : loops[size_t(r)]) c += l.size();
                if (c < 4) bad = r;
            }
            if (bad < 0) break;
            int best = -1;
            for (const auto& l : loops[size_t(bad)])
                for (int i : l) {
                    int a = sec[size_t(i)].out_a;
                    if (best < 0 || arcs[size_t(a)].len > arcs[size_t(best)].len) best = a;
                }
            if (best < 0) {                   // a region with no border at all (a separate shell): nothing to lay
                size_t nf = 0; for (int r2 : reg) nf += r2 == bad;
                std::printf("[enough_nodes] region %d: %zu faces, %zu border loops, none with a node\n", bad, nf, loops[size_t(bad)].size());
                return -1;
            }
            const auto& A = arcs[size_t(best)];
            std::vector<double> d = cumlen(A.P);
            int k = int(std::lower_bound(d.begin(), d.end(), 0.5 * d.back()) - d.begin());
            k = std::max(1, std::min(int(A.path.size()) - 2, k));
            // mirrored: the twin region gets the twin node, or a layout half the mirror rows can't fit
            // (hippo, 2026-12-02: one unpaired node and the mirrored cell count had no answer); an arc
            // crossing the mirror line is split on it
            int v = A.path[size_t(k)], vt = -1;
            if (!S.tw.empty()) {
                int ks = -1;
                for (int j = 1; j + 1 < int(A.path.size()); ++j)
                    if (S.tw[size_t(A.path[size_t(j)])] == A.path[size_t(j)] && (ks < 0 || std::abs(j - k) < std::abs(ks - k))) ks = j;
                if (ks >= 0) v = A.path[size_t(ks)]; else vt = S.tw[size_t(v)];
            }
            split_arc_at(v); if (vt >= 0 && vt != v) { split_arc_at(vt); ++n; }
            yield_point();
            refresh(); ++n;
            yield_point();
        }
        return n;
    }

    // A wire of mirror-line patches (each crosses x = 0, four-sided, its two rungs across the line facing each
    // other) gives every rung one row count. When the rungs want very different counts (dinohead R128,
    // 2026-12-03: 2.6 to 73 cells round a ring of them, all made 16) the snout squeezes and the skull stretches,
    // and neither count solver can help: they only choose counts. A pole on the mirror line ends the wire: the
    // patch beside a wide rung takes that rung's midline point as a fifth corner, so the rung on its other side
    // may be narrower. Its spokes then need wide - narrow >= 2, narrow >= 2 and its long sides over half the
    // difference, all within spoke_ratio: breaks go only where the wanted counts already allow that. A ring needs
    // two (one where it narrows, one where it widens), a chain one; more while a piece still spans > span_max.
    // Returns the poles put on the line (0: nothing spans more than span_max).
    int break_midline_wires(double h, double span_max) {
        if (S.tw.empty()) return 0;
        Quant q;
        if (!patches(q)) return 0;
        const std::vector<int> atw = arc_twin_map(), rt = region_twins();
        const std::vector<double> tgt = arc_targets(h);
        auto arcset = [](const Side& sd) { std::set<int> as; for (const auto& e : sd) as.insert(e.first); return as; };
        auto self_side = [&](const Side& sd) {
            const std::set<int> as = arcset(sd);
            for (int a : as) if (atw[size_t(a)] < 0 || !as.count(atw[size_t(a)])) return false;
            return true;
        };
        auto side_t = [&](const Side& sd) { double t = 0; for (const auto& e : sd) t += tgt[size_t(e.first)]; return t; };
        // the point where a rung side crosses x = 0: (vertex, true) inside an arc, to split there; (node, false)
        // where two twin arcs meet; (-1, _) none
        auto mid_spot = [&](const Side& sd) -> std::pair<int, bool> {
            const size_t n = sd.size();
            if (n & 1) {
                const int a = sd[n / 2].first;
                if (atw[size_t(a)] != a) return {-1, false};
                const auto& p = arcs[size_t(a)].path;
                int best = -1;
                for (int j = 1; j + 1 < int(p.size()); ++j)
                    if (S.tw[size_t(p[size_t(j)])] == p[size_t(j)] &&
                        (best < 0 || std::abs(2 * j - int(p.size()) + 1) < std::abs(2 * best - int(p.size()) + 1))) best = j;
                return {best < 0 ? -1 : p[size_t(best)], true};
            }
            const auto& e = sd[n / 2 - 1];
            const auto& p = arcs[size_t(e.first)].path;
            const int v = e.second ? p.front() : p.back();
            return {S.tw[size_t(v)] == v ? v : -1, false};
        };
        struct Strip { int r, s[2]; int nb[2] = {-1, -1}, nbs[2] = {-1, -1}; };   // rung sides; across each: strip, its side
        std::vector<Strip> st; std::vector<int> strip_of(size_t(nreg), -1);
        for (int r : q.order) {
            const auto& sides = q.sides[size_t(r)];
            if (sides.size() != 4 || rt[size_t(r)] != r) continue;
            for (int i = 0; i < 2; ++i)
                if (self_side(sides[size_t(i)]) && self_side(sides[size_t(i + 2)])) {
                    strip_of[size_t(r)] = int(st.size()); st.push_back({r, {i, i + 2}}); break;
                }
        }
        for (auto& P : st)
            for (int j = 0; j < 2; ++j) {
                const Side& sd = q.sides[size_t(P.r)][size_t(P.s[j])];
                int r2 = -1; bool one = true;
                for (const auto& e : sd) {
                    const auto& A = arcs[size_t(e.first)];
                    const int o = A.regs[0] == P.r ? A.regs[1] : A.regs[0];
                    if (r2 >= 0 && o != r2) one = false;
                    r2 = o;
                }
                if (!one || r2 < 0 || r2 == P.r || strip_of[size_t(r2)] < 0) continue;
                const Strip& Q = st[size_t(strip_of[size_t(r2)])];
                for (int j2 = 0; j2 < 2; ++j2)
                    if (arcset(q.sides[size_t(r2)][size_t(Q.s[j2])]) == arcset(sd)) { P.nb[j] = strip_of[size_t(r2)]; P.nbs[j] = j2; }
            }
        // walk each wire: patches in order, rungs between them (chain: m patches, m + 1 rungs; ring: m and m)
        std::vector<char> seen(st.size(), 0);
        struct Put { int node; bool split; int reg; };
        std::vector<Put> puts;
        int wires = 0; double wlo = kInf, whi = 0;
        for (int pass = 0; pass < 2; ++pass)                 // chains from their open ends first, then rings
            for (size_t k0 = 0; k0 < st.size(); ++k0) {
                if (seen[k0]) continue;
                int jin = -1;
                if (pass == 0) { for (int j = 0; j < 2; ++j) if (st[k0].nb[j] < 0) jin = j; if (jin < 0) continue; }
                else jin = 0;
                std::vector<int> pk, pin;                    // strips, the side each is entered by
                for (int k = int(k0), j = jin; k >= 0 && !seen[size_t(k)];) {
                    seen[size_t(k)] = 1; pk.push_back(k); pin.push_back(j);
                    const int jo = 1 - j, nk = st[size_t(k)].nb[jo];
                    j = nk >= 0 ? st[size_t(k)].nbs[jo] : -1;
                    k = nk;
                }
                const bool ring = pass == 1;
                const int m = int(pk.size());
                const int nr = ring ? m : m + 1;
                std::vector<const Side*> rung(static_cast<size_t>(nr));
                for (int i = 0; i < m; ++i) rung[size_t(i)] = &q.sides[size_t(st[size_t(pk[size_t(i)])].r)][size_t(st[size_t(pk[size_t(i)])].s[pin[size_t(i)]])];
                if (!ring) rung[size_t(m)] = &q.sides[size_t(st[size_t(pk[size_t(m - 1)])].r)][size_t(st[size_t(pk[size_t(m - 1)])].s[1 - pin[size_t(m - 1)]])];
                std::vector<double> L(static_cast<size_t>(nr));
                double lo = kInf, hi = 0;
                for (int i = 0; i < nr; ++i) {
                    const double t = std::max(side_t(*rung[size_t(i)]), 0.5);
                    L[size_t(i)] = std::log(t); lo = std::min(lo, t); hi = std::max(hi, t);
                }
                if (hi < span_max * lo || m < (ring ? 2 : 1)) continue;
                ++wires; wlo = std::min(wlo, lo); whi = std::max(whi, hi);
                // patch b sits between rung b and rung b + 1 (mod nr on a ring); pieces = runs of rungs between breaks
                auto pieces = [&](const std::vector<int>& B) {
                    std::vector<std::vector<int>> out;
                    if (!ring) {
                        int a = 0;
                        for (int b : B) { out.emplace_back(); for (int i = a; i <= b; ++i) out.back().push_back(i); a = b + 1; }
                        out.emplace_back(); for (int i = a; i < nr; ++i) out.back().push_back(i);
                    } else {
                        for (size_t z = 0; z < B.size(); ++z) {
                            const int a = B[z] + 1, e = B[(z + 1) % B.size()] + (z + 1 == B.size() ? nr : 0);
                            out.emplace_back(); for (int i = a; i <= e; ++i) out.back().push_back(i % nr);
                        }
                    }
                    return out;
                };
                // Cost of breaks B (sorted): how far each rung's wanted count is from its piece's count, in logs, plus
                // a price per pole. A piece's count starts at its rungs' geometric mean; a break's 5-sided patch then
                // holds the two counts beside it apart by at least 2 cells and s / 11 spokes, at most 2 (s - 1) (s =
                // its long sides' wanted count), so a steep jump over a short patch is squeezed, as the count solve
                // would. kInf when that can't settle within the spokes rule or the wide rung has no midline point.
                auto score = [&](const std::vector<int>& B, std::vector<Put>* out) {
                    if (ring ? B.size() < 2 : B.empty()) {
                        double g = 0; for (double l : L) g += l;
                        g /= double(nr);
                        double c = 0; for (double l : L) c += (l - g) * (l - g);
                        return c;
                    }
                    const auto pc = pieces(B);
                    const int np = int(pc.size());
                    std::vector<int> piece_of(static_cast<size_t>(nr), -1);
                    std::vector<double> cz(static_cast<size_t>(np)), nz(static_cast<size_t>(np));
                    for (int z = 0; z < np; ++z) {
                        double g = 0;
                        for (int i : pc[size_t(z)]) { piece_of[size_t(i)] = z; g += L[size_t(i)]; }
                        nz[size_t(z)] = double(pc[size_t(z)].size()); cz[size_t(z)] = std::exp(g / nz[size_t(z)]);
                    }
                    struct Br { int za, zb; double s; };
                    std::vector<Br> br;
                    for (int b : B) {
                        const Strip& P = st[size_t(pk[size_t(b)])];
                        const auto& sides = q.sides[size_t(P.r)];
                        const int s0 = (P.s[0] + 1) % 4;
                        br.push_back({piece_of[size_t(b)], piece_of[size_t((b + 1) % nr)],
                                      0.5 * (side_t(sides[size_t(s0)]) + side_t(sides[size_t((s0 + 2) % 4)]))});
                        if (2.0 * (br.back().s - 1.0) < 2.0 * std::max(1.0, br.back().s / 11.0)) return kInf;
                    }
                    for (int it = 0; it < 200; ++it) {
                        double moved = 0;
                        for (const auto& x : br) {
                            const int w = cz[size_t(x.za)] >= cz[size_t(x.zb)] ? x.za : x.zb, n = w == x.za ? x.zb : x.za;
                            const double diff = cz[size_t(w)] - cz[size_t(n)];
                            const double lo = 2.0 * std::max(1.0, x.s / 11.0), hi = 2.0 * (x.s - 1.0);
                            const double fix = diff > hi ? diff - hi : (diff < lo ? diff - lo : 0.0);   // > 0: pull together
                            if (fix == 0.0) continue;
                            const double tw = nz[size_t(w)] + nz[size_t(n)];
                            cz[size_t(w)] -= fix * nz[size_t(n)] / tw; cz[size_t(n)] += fix * nz[size_t(w)] / tw;
                            moved = std::max(moved, std::fabs(fix));
                        }
                        if (moved < 1e-3) break;
                    }
                    double c = 0;
                    for (int i = 0; i < nr; ++i) {
                        const double cc = cz[size_t(piece_of[size_t(i)])];
                        if (!(cc >= 2.0)) return kInf;
                        const double e = L[size_t(i)] - std::log(cc);
                        c += e * e;
                    }
                    std::vector<int> wides;   // two breaks on one rung would leave its midline point with 2 edges
                    for (size_t z = 0; z < B.size(); ++z) {
                        const auto& x = br[z];
                        const double cw = std::max(cz[size_t(x.za)], cz[size_t(x.zb)]), cn = std::min(cz[size_t(x.za)], cz[size_t(x.zb)]);
                        const double d = 0.5 * (cw - cn), n2 = 0.5 * cn, ms = x.s - d;
                        const double mn = std::min(d, std::min(n2, ms)), mx = std::max(d, std::max(n2, ms));
                        if (mn < 0.95 || mx > 1.05 * spoke_ratio * mn) return kInf;
                        const int b = B[z], wide = cz[size_t(x.za)] >= cz[size_t(x.zb)] ? b : (b + 1) % nr;
                        if (std::find(wides.begin(), wides.end(), wide) != wides.end()) return kInf;
                        wides.push_back(wide);
                        const auto sp = mid_spot(*rung[size_t(wide)]);
                        if (sp.first < 0) return kInf;
                        if (out) out->push_back({sp.first, sp.second, st[size_t(pk[size_t(b)])].r});
                    }
                    return c + 1.0 * double(B.size());       // a pole pair's price, in the same log units
                };
                // every set of up to 4 breaks (3 or 2 on long wires), the cheapest wins
                const double c0 = score({}, nullptr);
                double c = kInf; std::vector<int> B, cur;
                long budget = 300000;
                std::function<void(int, int)> pick = [&](int from, int left) {
                    if (budget <= 0) return;
                    if (!cur.empty() && (!ring || cur.size() >= 2)) {
                        --budget;
                        const double v = score(cur, nullptr);
                        if (v < c) { c = v; B = cur; }
                    }
                    if (left == 0) return;
                    for (int b = from; b < m; ++b) { cur.push_back(b); pick(b + 1, left - 1); cur.pop_back(); }
                };
                int kmax = 4;
                auto choose = [](int n, int k) { double v = 1; for (int i = 0; i < k; ++i) v = v * double(n - i) / double(i + 1); return v; };
                while (kmax > 2 && choose(m, kmax) > 250000.0) --kmax;
                pick(0, kmax);
                if (!(c < 0.7 * c0)) B.clear();
                if (B.empty() || !(c < kInf)) continue;
                score(B, &puts);
            }
        if (puts.empty()) {
            if (wires) std::printf("[midline] %d wire(s) along the mirror line want rungs %.0f..%.0f cells: no pole fits\n", wires, wlo, whi);
            return 0;
        }
        // split where needed, then keep every sector's corner choice: sectors are found again by (node, way out)
        std::unordered_map<uint64_t, int> kk;
        for (const auto& sc : sec) kk[dkey(sc.node, sc.u_out)] = sc.k;
        for (const auto& pt : puts) if (pt.split) split_arc_at(pt.node);
        refresh();
        for (auto& sc : sec) { auto it = kk.find(dkey(sc.node, sc.u_out)); sc.k = it != kk.end() ? it->second : 2; }
        int put = 0;
        for (const auto& pt : puts)
            for (int i : node_sec[pt.node])
                if (sec[size_t(i)].reg == pt.reg && sec[size_t(i)].k != 1) { sec[size_t(i)].k = 1; ngon_ok.insert(pt.reg); ++put; }
        std::printf("[midline] %d wire(s) along the mirror line want rungs %.0f..%.0f cells: %d pole(s) put on the line\n",
                    wires, wlo, whi, put);
        return put;
    }

    // wanted cells per arc: length over cell size, raised next to bowls and bumps
    std::vector<double> arc_targets(double h) const {
        std::vector<double> ra = region_area(), per(size_t(nreg), 0.0), f(static_cast<size_t>(nreg));
        for (const auto& a : arcs) { per[size_t(a.regs[0])] += a.len; per[size_t(a.regs[1])] += a.len; }
        for (int r = 0; r < nreg; ++r) {
            // (not on an open surface: its pinned border has its cells already, at the border's own spacing)
            f[size_t(r)] = !pin_e.empty() ? 1.0 : std::min(2.0, std::max(1.0, 4.0 * std::sqrt(ra[size_t(r)]) / std::max(per[size_t(r)], 1e-9)));
            if (boost.size() == size_t(nreg)) f[size_t(r)] *= boost[size_t(r)];
        }
        std::vector<double> t(arcs.size());
        for (size_t i = 0; i < arcs.size(); ++i)
            t[i] = pinned(arcs[i]) ? double(arcs[i].path.size() - 1)
                                   : arcs[i].len / h * 0.5 * (f[size_t(arcs[i].regs[0])] + f[size_t(arcs[i].regs[1])]);
        return t;
    }

    std::unordered_map<uint64_t, int> arc_firsts() const {
        std::unordered_map<uint64_t, int> first;
        for (size_t i = 0; i < arcs.size(); ++i) {
            const auto& p = arcs[i].path;
            first[dkey(p[0], p[1])] = int(i); first[dkey(p.back(), p[p.size() - 2])] = int(i);
        }
        return first;
    }
    // arc -> mirror twin arc (itself on the mirror line); -1 = none
    std::vector<int> arc_twin_map() const {
        std::vector<int> out(arcs.size(), -1);
        if (S.tw.empty()) return out;
        auto first = arc_firsts();
        for (size_t i = 0; i < arcs.size(); ++i) {
            const auto& p = arcs[i].path;
            auto it = first.find(dkey(S.tw[size_t(p[0])], S.tw[size_t(p[1])]));
            if (it != first.end()) out[i] = it->second;
        }
        return out;
    }
    // region -> mirror twin region (itself across x = 0); -1 = none
    std::vector<int> region_twins() const {
        std::vector<int> out(size_t(nreg), -1), firstf(size_t(nreg), -1);
        if (S.tw.empty()) return out;
        for (size_t f = 0; f < S.F.size(); ++f) if (firstf[size_t(reg[f])] < 0) firstf[size_t(reg[f])] = int(f);
        for (int r = 0; r < nreg; ++r) {
            const auto& t = S.F[size_t(firstf[size_t(r)])];
            auto it = S.face_of.find(Surf::tri_key(S.tw[size_t(t[0])], S.tw[size_t(t[1])], S.tw[size_t(t[2])]));
            if (it != S.face_of.end()) out[size_t(r)] = reg[size_t(it->second)];
        }
        return out;
    }
    // sector -> mirror twin sector; -1 = none
    // each region as its 3-5 sides, each a list of (arc, reversed) in walking order
    bool patches(Quant& q) const {
        q.order.clear(); q.sides.assign(size_t(nreg), {});
        for (int r : loop_order) {
            const auto& ll = loops[size_t(r)];
            if (ll.size() != 1) { std::printf("region %d: still has a hole\n", r); return false; }
            std::vector<int> loop = ll[0];
            int nk = 0, st = -1;
            for (size_t i = 0; i < loop.size(); ++i)
                if (sec[size_t(loop[i])].k == 1) { ++nk; if (st < 0) st = int(i); }
            if (nk < 3 || nk > 5) { std::printf("region %d: unusable corners (%d)\n", r, nk); return false; }
            std::rotate(loop.begin(), loop.begin() + st, loop.end());
            std::vector<Side> sides;
            for (int i : loop) {
                const Sector& s = sec[size_t(i)];
                if (s.k == 1) sides.emplace_back();
                sides.back().push_back({s.out_a, s.out_e == 1});
            }
            q.sides[size_t(r)] = sides; q.order.push_back(r);
        }
        return true;
    }

    // whole cell counts per arc (and spokes of 3-/5-sided regions); pair_price < 0: facing
    // sides of a four-sided region equal, else they may differ at that price
    int    len_mode = 0;                           // quantize length term, see there
    std::vector<int> warm_cnt;                     // quantize: the last answer's counts, a start for the next
    CountSolver count_solver = nullptr;            // quantize: the row counts (layout_gpu.cpp, the GPU)
    RelaxSolver relax_solver = nullptr;            // fill: the relax rounds there first (layout_gpu.cpp)
    int relax_more = 0;                            // ...and up to this many more until settled
    double mis_w_fill = 0.3;                       // price per cell of a facing-sides miss (pairs)
    static constexpr double kPairLastResort = 50.0;    // price of a 3/5 pair when nothing else fits
    // Row counts from count_solver (the GPU swarm), checked here against every rule before they're used; a miss
    // means no answer at this rung (quantize then tries the next). pair_price >= 0 (the last-resort round):
    // 4-sided patches may take a 3/5 pair.
    // An open surface: each pinned border loop's arcs must take exactly its edges between them (how they share them
    // is free: their ends slide along the border, fill()). The solver can't hold a sum, so its answer is mended here:
    // a strip of quads across 4-sided patches from border to border, one cell wider (or narrower) along its whole
    // length, moves two cells of border total at once; the cheapest strip each time, until every loop is even.
    // Pairs allowed (pair_ok non-null): a strip may also end inside a 4-sided patch that may take a 3/5 pair, taken
    // twice (border stays even): a belt of 4-sided patches ties its two border loops' totals (every row across
    // touches both), so loops of different lengths need one.
    bool fix_pin_totals(const Quant& q, std::vector<int>& cnt, const std::vector<double>& tgt, const std::vector<double>& w,
                        const std::vector<char>* pair_ok = nullptr, double pair_price = 0, bool ngons = false) {
        const int na = int(arcs.size()), nl = int(pin_loops.size());
        auto loop_of = [&](int a) { return pinned(arcs[size_t(a)]) ? pin_lid[size_t(arcs[size_t(a)].path[0])] : -1; };
        std::vector<long> need(size_t(nl), 0);
        for (int li = 0; li < nl; ++li) need[size_t(li)] = long(pin_loops[size_t(li)].size());
        for (int a = 0; a < na; ++a) { const int li = loop_of(a); if (li >= 0) need[size_t(li)] -= cnt[size_t(a)]; }
        // (region, arc) -> side
        std::map<std::pair<int, int>, int> side_of;
        for (int r : q.order) for (size_t i = 0; i < q.sides[size_t(r)].size(); ++i) for (const auto& e : q.sides[size_t(r)][i]) side_of[{r, e.first}] = int(i);
        // ngons: a strip may cross a 3- or 5-sided patch as well, in by one side and out by the second one along (one
        // spoke longer or shorter), as long as its spokes stay in the rules with the cells d added
        auto spokes_ok = [&](const std::map<int, int>& d) {
            if (!ngons) return true;
            std::set<int> rs;
            for (const auto& kv : d) for (int r : arcs[size_t(kv.first)].regs) if (r >= 0 && r < int(q.sides.size())) rs.insert(r);
            for (int r : rs) {
                const auto& sd = q.sides[size_t(r)];
                const int n = int(sd.size());
                if (n != 3 && n != 5) continue;
                std::vector<long> Sd(size_t(n), 0); long T = 0;
                for (int i = 0; i < n; ++i) {
                    for (const auto& e : sd[size_t(i)]) { const auto it = d.find(e.first); Sd[size_t(i)] += cnt[size_t(e.first)] + (it == d.end() ? 0 : it->second); }
                    T += Sd[size_t(i)];
                }
                if (T & 1) return false;
                long lo = 1L << 30, hi = 0;
                for (int i = 0; i < n; ++i) {
                    const long sp = n == 3 ? T / 2 - Sd[size_t(i)] : T / 2 - Sd[size_t((i + 2) % 5)] - Sd[size_t((i + 3) % 5)];
                    lo = std::min(lo, sp); hi = std::max(hi, sp);
                }
                if (lo < 1 || double(hi) > spoke_ratio * double(lo)) return false;
            }
            return true;
        };
        int moves = 0;
        for (int guard = 0; guard < 4 * na + 16; ++guard) {
            int li0 = -1;
            for (int li = 0; li < nl; ++li) if (need[size_t(li)]) { li0 = li; break; }
            if (li0 < 0) break;
            {   // a strip from a loop back to it moves two of its cells: an odd miss needs a strip to another loop
                long tot = 0; for (long n : need) tot += n;
                if (tot & 1) { std::printf("   [pin] border loops are %ld cells off in all, odd: no strip mends that\n", tot); return false; }
            }
            const int sg = need[size_t(li0)] > 0 ? 1 : -1;
            const bool odd = (need[size_t(li0)] & 1) != 0;
            // BFS over (arc, the region it is entered from); start: loop li0's border arcs, entering their patch
            double best = kInf; std::vector<int> best_path; int best_mult = 1;
            for (int a0 = 0; a0 < na; ++a0) {
                if (loop_of(a0) != li0) continue;
                std::map<std::pair<int, int>, std::pair<int, int>> par;   // (arc, into region) -> previous state
                std::deque<std::pair<int, int>> qu;
                const int r0 = arcs[size_t(a0)].regs[0];
                qu.push_back({a0, r0}); par[{a0, r0}] = {-1, -1};
                while (!qu.empty()) {
                    const auto st = qu.front(); qu.pop_front();
                    const int a = st.first, r = st.second;
                    const int ns = int(q.sides[size_t(r)].size());
                    if (ns != 4 && !(ngons && (ns == 3 || ns == 5))) continue;
                    auto it = side_of.find({r, a});
                    if (it == side_of.end()) continue;
                    if (pair_ok && size_t(r) < pair_ok->size() && (*pair_ok)[size_t(r)] && std::labs(need[size_t(li0)]) >= 2) {
                        // end here, twice: patch r's facing sides then differ by 2 more (one 3/5 pair)
                        std::vector<int> path;
                        for (std::pair<int, int> x = st; x.first >= 0; x = par[x]) path.push_back(x.first);
                        double c = pair_price; bool ok = true;
                        std::map<int, int> d; for (int x : path) d[x] += 2 * sg;
                        for (const auto& kv : d) {
                            const int nc = cnt[size_t(kv.first)] + kv.second;
                            if (nc < 1) { ok = false; break; }
                            c += w[size_t(kv.first)] * (std::fabs(nc - tgt[size_t(kv.first)]) - std::fabs(cnt[size_t(kv.first)] - tgt[size_t(kv.first)]));
                        }
                        if (ok && c < best && spokes_ok(d)) { best = c; best_path = path; best_mult = 2; }
                    }
                    for (int way = 0; way < (ns == 4 ? 1 : 2); ++way)
                    for (const auto& e : q.sides[size_t(r)][size_t((it->second + (way ? ns - 2 : 2)) % ns)]) {
                        const int b = e.first;
                        const int lb = loop_of(b);
                        if (lb >= 0) {                                          // reached the border: a strip
                            // two loops off by odd amounts the opposite way: the strip leaves both even, mended after
                            if (lb == li0 ? odd : need[size_t(lb)] * sg <= 0 && !(ngons && odd && (need[size_t(lb)] & 1))) continue;
                            std::vector<int> path{b};
                            for (std::pair<int, int> x = st; x.first >= 0; x = par[x]) path.push_back(x.first);
                            double c = 0; bool ok = true;
                            std::map<int, int> d; for (int x : path) d[x] += sg;
                            for (const auto& kv : d) {
                                const int nc = cnt[size_t(kv.first)] + kv.second;
                                if (nc < 1) { ok = false; break; }
                                c += w[size_t(kv.first)] * (std::fabs(nc - tgt[size_t(kv.first)]) - std::fabs(cnt[size_t(kv.first)] - tgt[size_t(kv.first)]));
                            }
                            if (ok && c < best && spokes_ok(d)) { best = c; best_path = path; best_mult = 1; }
                            continue;
                        }
                        const int rn = arcs[size_t(b)].regs[0] == r ? arcs[size_t(b)].regs[1] : arcs[size_t(b)].regs[0];
                        if (par.count({b, rn})) continue;
                        par[{b, rn}] = st; qu.push_back({b, rn});
                    }
                }
            }
            if (best_path.empty()) { std::printf("   [pin] border loop %d is %ld cells off and no strip of quads reaches it\n", li0, need[size_t(li0)]); return false; }
            for (int x : best_path) { cnt[size_t(x)] += best_mult * sg; const int li = loop_of(x); if (li >= 0) need[size_t(li)] -= best_mult * sg; }
            ++moves;
        }
        for (long n : need) if (n) return false;
        if (moves) std::printf("   [pin] border totals mended: %d strip(s) of quads one cell wider or narrower\n", moves);
        return true;
    }
    bool counts_elsewhere(double h, bool sym, const std::vector<double>& tgt, Quant& q, double pair_price, double mis_w) {
        (void)h;
        const auto t0 = std::chrono::steady_clock::now();
        const int na = int(arcs.size());
        CountProblem P;
        P.na = na; P.t = tgt; P.lin = len_mode == 0; P.spoke_ratio = spoke_ratio;
        P.w.resize(size_t(na));
        for (int a = 0; a < na; ++a) P.w[size_t(a)] = len_mode == 2 ? 1.0 / std::max(tgt[size_t(a)], 1.0) : 1.0;
        // a border arc wants its own edges (its ends slide along the border by what it misses: fill()): a cell off
        // costs it what ~2 cells cost the longest other arcs
        for (int a = 0; a < na; ++a) if (pinned(arcs[size_t(a)])) P.w[size_t(a)] = 2.0;
        P.regs.resize(size_t(na));
        for (int a = 0; a < na; ++a) P.regs[size_t(a)] = {arcs[size_t(a)].regs[0], arcs[size_t(a)].regs[1]};
        P.sides.assign(size_t(nreg), {});
        for (int r : q.order) for (const auto& sd : q.sides[size_t(r)]) {
            P.sides[size_t(r)].emplace_back();
            for (const auto& e : sd) P.sides[size_t(r)].back().push_back(e.first);
        }
        if (sym && !S.tw.empty() && pin_e.empty()) { P.atw = arc_twin_map(); P.rt = region_twins(); }
        if (int(warm_cnt.size()) == na) P.start = warm_cnt;
        if (pair_price >= 0) {
            const std::vector<int> rt_ = region_twins();
            P.pair_price = pair_price; P.pair_w = mis_w;
            P.pair_ok.assign(size_t(nreg), 0);
            for (int r : q.order)
                P.pair_ok[size_t(r)] = q.sides[size_t(r)].size() == 4 && !banned.count(r) && !(!rt_.empty() && rt_[size_t(r)] == r && !self_sym_pairs);
        }
        // An open surface (Local Patch Layout): the solver wants two patches on every arc, so it gets the layout
        // and its mirror copy glued along the pinned border, mirrored (each arc and patch twinned, the border's
        // arcs their own twins): the copy's rows match R's, and the answer is R's half.
        std::vector<int> cnt;
        if (!pin_e.empty()) {
            CountProblem D;
            std::vector<int> tw(size_t(na), -1);
            int n2 = na;
            for (int a = 0; a < na; ++a) tw[size_t(a)] = pinned(arcs[size_t(a)]) ? a : n2++;
            D.na = n2; D.lin = P.lin; D.spoke_ratio = P.spoke_ratio;
            D.t.assign(size_t(n2), 0.0); D.w.assign(size_t(n2), 0.0); D.regs.assign(size_t(n2), {0, 0}); D.atw.assign(size_t(n2), -1);
            for (int a = 0; a < na; ++a) {
                const int b2 = tw[size_t(a)];
                D.t[size_t(a)] = D.t[size_t(b2)] = P.t[size_t(a)]; D.w[size_t(a)] = D.w[size_t(b2)] = P.w[size_t(a)];
                D.atw[size_t(a)] = b2; D.atw[size_t(b2)] = a;
                if (b2 == a) D.regs[size_t(a)] = {P.regs[size_t(a)][0], P.regs[size_t(a)][0] + nreg};
                else { D.regs[size_t(a)] = P.regs[size_t(a)]; D.regs[size_t(b2)] = {P.regs[size_t(a)][0] + nreg, P.regs[size_t(a)][1] + nreg}; }
            }
            D.sides.assign(size_t(2 * nreg), {});
            D.rt.assign(size_t(2 * nreg), -1);
            for (int r = 0; r < nreg; ++r) {
                D.sides[size_t(r)] = P.sides[size_t(r)];
                D.sides[size_t(r + nreg)] = P.sides[size_t(r)];
                for (auto& sd : D.sides[size_t(r + nreg)]) for (int& e : sd) e = tw[size_t(e)];
                D.rt[size_t(r)] = r + nreg; D.rt[size_t(r + nreg)] = r;
            }
            if (int(P.start.size()) == na) {
                D.start.assign(size_t(n2), 0);
                for (int a = 0; a < na; ++a) D.start[size_t(a)] = D.start[size_t(tw[size_t(a)])] = P.start[size_t(a)];
            }
            D.pair_price = P.pair_price; D.pair_w = P.pair_w;
            if (!P.pair_ok.empty()) { D.pair_ok = P.pair_ok; D.pair_ok.insert(D.pair_ok.end(), P.pair_ok.begin(), P.pair_ok.end()); }
            std::vector<int> c2;
            if (!count_solver(D, c2) || int(c2.size()) != n2) {
                std::printf("   [counts] GPU swarm gave no answer (open surface, doubled): next rung\n");
                if (std::getenv("CHISEL_LOCAL_DEBUG"))
                    for (int r : q.order) {
                        std::printf("   [open-debug] patch %d:", r);
                        for (const auto& sd : P.sides[size_t(r)]) {
                            double t = 0; int pin = 0;
                            for (int e : sd) { t += P.t[size_t(e)]; pin += pinned(arcs[size_t(e)]); }
                            std::printf("  [%zu arcs%s %.1f]", sd.size(), pin ? (pin == int(sd.size()) ? " PINNED" : " part-pinned") : "", t);
                        }
                        std::printf("\n");
                    }
                return false;
            }
            c2.resize(size_t(na));
            P.atw.clear(); P.rt.clear();
            cnt = std::move(c2);
        } else if (!count_solver(P, cnt) || int(cnt.size()) != na) {
            std::printf("   [counts] GPU swarm gave no answer: next rung\n");
            return false;
        }
        // every rule; when the pinned border's totals can't be mended through 4-sided patches alone, once more with
        // strips through 3- and 5-sided ones as well
        int bad = 0, b_low = 0, b_twin = 0, b_quad = 0, b_odd = 0, b_spoke = 0;
        std::map<int, std::vector<int>> spokes;
        std::vector<int> pairs; double pair_cost = 0;
        const std::vector<int> solved = cnt;
        for (int pass = 0; pass < 2; ++pass) {
        if (pass) {
            cnt = solved; spokes.clear(); pairs.clear(); pair_cost = 0;
            b_low = b_twin = b_quad = b_odd = b_spoke = 0;
        }
        for (int a = 0; a < na; ++a) b_low += cnt[size_t(a)] < 1;
        if (!pin_e.empty() && !fix_pin_totals(q, cnt, tgt, P.w, pair_price >= 0 && !P.pair_ok.empty() ? &P.pair_ok : nullptr, pair_price, pass == 1)) b_low += 1;
        if (!P.atw.empty()) for (int a = 0; a < na; ++a) b_twin += P.atw[size_t(a)] >= 0 && cnt[size_t(a)] != cnt[size_t(P.atw[size_t(a)])];
        bad = b_low + b_twin;
        for (int r : q.order) {
            const auto& sides = q.sides[size_t(r)];
            const int n = int(sides.size());
            std::vector<long> Sd(size_t(n), 0); long T = 0;
            for (int i = 0; i < n; ++i) { for (const auto& e : sides[size_t(i)]) Sd[size_t(i)] += cnt[size_t(e.first)]; T += Sd[size_t(i)]; }
            if (n == 4) {
                if (Sd[0] != Sd[2] || Sd[1] != Sd[3]) {
                    // a 3/5 pair: allowed here, border even, every side over the difference
                    const long ad = std::labs(Sd[0] - Sd[2]) + std::labs(Sd[1] - Sd[3]);
                    const long mn = std::min(std::min(Sd[0], Sd[1]), std::min(Sd[2], Sd[3]));
                    if (pair_price >= 0 && P.pair_ok[size_t(r)] && !(T & 1) && mn >= ad + 1) { pairs.push_back(r); pair_cost += pair_price + mis_w * double(ad); }
                    else { ++bad; ++b_quad; }
                }
                continue;
            }
            if (T & 1) { ++bad; ++b_odd; continue; }
            T /= 2;
            std::vector<int> sp(static_cast<size_t>(n));
            for (int i = 0; i < n; ++i)
                sp[size_t(i)] = int(n == 3 ? T - Sd[size_t(i)] : T - Sd[size_t((i + 2) % 5)] - Sd[size_t((i + 3) % 5)]);
            const int lo = *std::min_element(sp.begin(), sp.end()), hi = *std::max_element(sp.begin(), sp.end());
            if (lo < 1 || double(hi) > spoke_ratio * double(lo)) { ++bad; ++b_spoke; continue; }
            // spokes[i] sits between sides i-1 and i+1 (side_i = s_{i-1} + s_{i+1})
            spokes[r] = sp;
        }
        if (!bad || pin_e.empty()) break;
        if (!pass) std::printf("   [pin] once more, with strips through 3- and 5-sided patches\n");
        }
        if (bad) {
            std::printf("   [counts] GPU swarm's answer breaks %d rules (arcs < 1 %d, twins %d, quads %d, odd %d, spokes %d): next rung\n",
                        bad, b_low, b_twin, b_quad, b_odd, b_spoke);
            return false;
        }
        static const double B[] = {0, 1, 2, 3, 5, 8, 13, 20};
        double score = 0;
        for (int a = 0; a < na; ++a) {
            const double d = std::fabs(cnt[size_t(a)] - tgt[size_t(a)]);
            double c = 400.0 + 50.0 * (d - 20.0);
            for (int i = 0; i < 7; ++i) if (d <= B[i + 1]) { c = B[i] * B[i] + (B[i] + B[i + 1]) * (d - B[i]); break; }
            score += P.w[size_t(a)] * (P.lin ? d : c);
        }
        if (!pairs.empty()) {
            std::printf("   [counts] GPU swarm: %zu patches took a 3/5 pair (price %.1f):", pairs.size(), pair_cost);
            for (size_t i = 0; i < pairs.size() && i < 8; ++i) std::printf(" %d", pairs[i]);
            std::printf("%s\n", pairs.size() > 8 ? " ..." : "");
        }
        score += pair_cost;
        std::printf("   [counts] GPU swarm: score %.1f, %.1f s\n", score,
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
        q.cnt = cnt;
        warm_cnt = cnt;
        q.spokes = spokes;
        mismatched = pairs;
        return true;
    }
    // regions (the lower of each twin pair) whose sides don't map onto their mirror twin's: corners or nodes
    // placed one-sided
    std::vector<int> twin_mismatch(const Quant& q) {
        const std::vector<int> atw = arc_twin_map(), rt_ = region_twins();
        std::vector<int> odd;
        auto sides_as = [&](int r, bool map) {
            std::vector<std::vector<int>> o_;
            for (const auto& sd : q.sides[size_t(r)]) { std::vector<int> v; for (const auto& e : sd) v.push_back(map ? atw[size_t(e.first)] : e.first); std::sort(v.begin(), v.end()); o_.push_back(v); }
            std::sort(o_.begin(), o_.end()); return o_;
        };
        for (int r : q.order) if (rt_[size_t(r)] >= r && sides_as(r, true) != sides_as(rt_[size_t(r)], false)) odd.push_back(r);
        return odd;
    }
    // No answer at this rung: the next one. Mirrored -> unmirrored when patches don't map onto their twins' (or pairs
    // are already allowed); equal facing sides -> 3/5 pairs (last resort). On the GPU swarm's word: a proof in the
    // usual case (an arc no wire reaches can't change: wolfie's fur flap, Benchy; 2026-12-03), a strong hint
    // otherwise. (Until 2026-12-04 HiGHS proved each "no answer" first: same rungs, same layouts on 33 app runs.)
    bool next_rung(double h, bool sym, double pair_price, Quant& q, double mis_w, const std::vector<int>& odd) {
        if (sym && !S.tw.empty() && (!odd.empty() || pair_price >= 0)) {
            // say why: a region whose sides don't map onto its twin's (corners or nodes placed one-sided)
            const std::vector<int> rt_ = region_twins();
            std::printf("cell counts: no mirrored answer, solving unmirrored (%zu regions don't mirror their twin's sides:", odd.size());
            for (size_t i = 0; i < odd.size() && i < 6; ++i) std::printf(" %d/%d", odd[i], rt_[size_t(odd[i])]);
            std::printf(")\n");
            return quantize(h, false, pair_price, q, mis_w);
        }
        // facing sides can't all match (a corner one node off: sharkface's fin-tip ring, 2026-12-02): let a
        // 4-sided patch take a 3/5 pole pair where it must, priced so it's only where it must
        if (pair_price < 0) {
            std::printf("cell counts: facing sides can't all match, allowing 3/5 pairs\n");
            const bool ok = quantize(h, sym, kPairLastResort, q, mis_w);
            if (ok) std::printf("cell counts: %zu patches took a 3/5 pair\n", mismatched.size());
            return ok;
        }
        std::printf("cell count solve failed\n"); return false;
    }
    bool quantize(double h, bool sym, double pair_price, Quant& q, double mis_w = -1.0) {
        if (mis_w < 0) mis_w = mis_w_fill;
        if (!patches(q)) return false;
        const std::vector<double> tgt = arc_targets(h);
        const std::vector<int> odd_twins = sym && !S.tw.empty() ? twin_mismatch(q) : std::vector<int>{};
        if (odd_twins.empty() && counts_elsewhere(h, sym, tgt, q, pair_price, mis_w)) return true;
        return next_rung(h, sym, pair_price, q, mis_w, odd_twins);
    }

    int corners_of(int r) const {
        int n = 0; for (int i : loops[size_t(r)][0]) n += sec[size_t(i)].k == 1; return n;
    }
    int node_poles() const {
        int n = 0;
        for (int v : nodes) { int s = 0; for (int i : node_sec.at(v)) s += sec[size_t(i)].k; n += s != 4; }
        return n;
    }

};

// ---- chords.py: fill a four-sided patch with any side counts (sum even) ----------------
namespace chords {

struct V2 { double x, y; };
inline V2 operator+(V2 a, V2 b) { return {a.x + b.x, a.y + b.y}; }
inline V2 operator-(V2 a, V2 b) { return {a.x - b.x, a.y - b.y}; }
inline V2 operator*(V2 a, double s) { return {a.x * s, a.y * s}; }

const V2 CORNERS[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
const V2 INWARD[4]  = {{0, 1}, {-1, 0}, {0, -1}, {1, 0}};

using N4 = std::array<int, 4>;
using Slot = std::pair<int, int>;                  // (side, slot)
using Chord = std::pair<Slot, Slot>;

struct Fill {
    std::vector<V2> UV;
    std::vector<std::array<int, 4>> Q;
    std::map<std::pair<int, int>, int> bnd;        // (side, index along side) -> point
    std::vector<int> val;
};

V2 slot_point(const N4& n, int k, int i) {
    V2 a = CORNERS[k], b = CORNERS[(k + 1) % 4];
    return a + (b - a) * ((i + 0.5) / n[size_t(k)]);
}

bool chord_plan(const N4& n, const N4& turn, const N4& offs, std::vector<Chord>& chords) {
    std::vector<std::set<int>> used(4);
    chords.clear();
    for (int k = 0; k < 4; ++k) {
        int t = turn[size_t(k)]; if (!t) continue;
        int k1 = (k + 1) % 4;
        for (int j = 0; j < t; ++j) {
            int sa = n[size_t(k)] - 1 - offs[size_t(k)] - j, sb = offs[size_t(k)] + j;
            if (sa < 0 || sb >= n[size_t(k1)] || used[size_t(k)].count(sa) || used[size_t(k1)].count(sb)) return false;
            used[size_t(k)].insert(sa); used[size_t(k1)].insert(sb);
            chords.push_back({{k, sa}, {k1, sb}});
        }
    }
    for (int k = 0; k < 2; ++k) {
        int k2 = k + 2;
        std::vector<int> a, b;
        for (int i = 0; i < n[size_t(k)]; ++i) if (!used[size_t(k)].count(i)) a.push_back(i);
        for (int i = 0; i < n[size_t(k2)]; ++i) if (!used[size_t(k2)].count(i)) b.push_back(i);
        std::reverse(b.begin(), b.end());                           // opposite side runs the other way
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) chords.push_back({{k, a[i]}, {k2, b[i]}});
    }
    return true;
}

bool seg_x(V2 p, V2 q, V2 r, V2 s, double& t, double& u) {
    V2 d1 = q - p, d2 = s - r; double den = d1.x * d2.y - d1.y * d2.x;
    if (std::fabs(den) < 1e-14) return false;
    V2 w = r - p;
    t = (w.x * d2.y - w.y * d2.x) / den; u = (w.x * d1.y - w.y * d1.x) / den;
    return 1e-9 < t && t < 1 - 1e-9 && 1e-9 < u && u < 1 - 1e-9;
}

// opposite sides: straight; adjacent: an L, straight in from each slot, square to its side
std::vector<V2> chord_line(const N4& n, Slot a, Slot b) {
    V2 p = slot_point(n, a.first, a.second), q = slot_point(n, b.first, b.second);
    if (((a.first - b.first) % 2 + 2) % 2 == 0) return {p, q};
    V2 da = INWARD[a.first], db = INWARD[b.first], r = q - p;
    double det = da.x * (-db.y) - (-db.x) * da.y;               // [da, -db] s = r
    double s_ = (r.x * (-db.y) - (-db.x) * r.y) / det;
    return {p, p + da * s_, q};
}

// quad mesh dual to the chord arrangement; false if invalid. loops: closed chords inside the square (polylines,
// last point joins the first), the local layout's extra rows (C3): each crosses the others and the chords, never the
// border, and every turn it makes is a 3/5 pole pair.
bool build(const N4& n, const std::vector<Chord>& chords, Fill& out, const std::vector<std::vector<V2>>* loops = nullptr) {
    const int m = int(chords.size());
    const int ml = m + (loops ? int(loops->size()) : 0);
    std::vector<std::vector<V2>> P(static_cast<size_t>(ml));
    for (int i = 0; i < m; ++i) P[size_t(i)] = chord_line(n, chords[size_t(i)].first, chords[size_t(i)].second);
    for (int i = m; i < ml; ++i) P[size_t(i)] = (*loops)[size_t(i - m)];
    auto nseg = [&](int i) { return i < m ? P[size_t(i)].size() - 1 : P[size_t(i)].size(); };
    auto pt_at = [&](int i, size_t k) { return P[size_t(i)][k % P[size_t(i)].size()]; };
    std::vector<V2> X;
    std::vector<std::vector<std::pair<double, int>>> on(static_cast<size_t>(ml));
    for (int i = 0; i < ml; ++i)
        for (int j = i + 1; j < ml; ++j)
            for (size_t si = 0; si < nseg(i); ++si)
                for (size_t sj = 0; sj < nseg(j); ++sj) {
                    double t, u;
                    if (!seg_x(pt_at(i, si), pt_at(i, si + 1), pt_at(j, sj), pt_at(j, sj + 1), t, u)) continue;
                    V2 pt = pt_at(i, si) + (pt_at(i, si + 1) - pt_at(i, si)) * t;
                    int c = int(X.size()); X.push_back(pt);
                    on[size_t(i)].push_back({double(si) + t, c}); on[size_t(j)].push_back({double(sj) + u, c});
                }
    for (const auto& o : on) if (o.empty()) return false;          // a chord crossing nothing
    std::vector<V2> nodes = X;
    std::map<std::pair<int, int>, int> bnode;
    for (int k = 0; k < 4; ++k)
        for (int i = 0; i < n[size_t(k)]; ++i) {
            V2 a = CORNERS[k], b = CORNERS[(k + 1) % 4];
            bnode[{k, i}] = int(nodes.size()); nodes.push_back(a + (b - a) * (double(i) / n[size_t(k)]));
        }
    std::map<std::pair<int, int>, int> slot_end;
    std::vector<std::array<int, 2>> endn(static_cast<size_t>(m));
    for (int ci = 0; ci < m; ++ci) {
        Slot e[2] = {chords[size_t(ci)].first, chords[size_t(ci)].second};
        for (int s = 0; s < 2; ++s) {
            endn[size_t(ci)][size_t(s)] = int(nodes.size());
            slot_end[e[s]] = int(nodes.size());
            nodes.push_back(slot_point(n, e[s].first, e[s].second));
        }
    }
    for (int ci = 0; ci < ml; ++ci)
        for (size_t k = ci < m ? 1 : 0; k + (ci < m ? 1 : 0) < P[size_t(ci)].size(); ++k) {
            on[size_t(ci)].push_back({double(k), int(nodes.size())}); nodes.push_back(P[size_t(ci)][k]);
        }
    std::vector<std::vector<int>> adj(nodes.size());
    auto link = [&](int a, int b) { adj[size_t(a)].push_back(b); adj[size_t(b)].push_back(a); };
    for (int ci = 0; ci < m; ++ci) {
        auto o = on[size_t(ci)]; std::sort(o.begin(), o.end());
        std::vector<int> seq{endn[size_t(ci)][0]};
        for (const auto& e : o) seq.push_back(e.second);
        seq.push_back(endn[size_t(ci)][1]);
        for (size_t i = 0; i + 1 < seq.size(); ++i) link(seq[i], seq[i + 1]);
    }
    for (int ci = m; ci < ml; ++ci) {
        auto o = on[size_t(ci)]; std::sort(o.begin(), o.end());
        for (size_t i = 0; i < o.size(); ++i) link(o[i].second, o[(i + 1) % o.size()].second);
    }
    std::vector<int> ring;
    for (int k = 0; k < 4; ++k)
        for (int i = 0; i < n[size_t(k)]; ++i) {
            ring.push_back(bnode[{k, i}]);
            auto it = slot_end.find({k, i});
            if (it == slot_end.end()) return false;
            ring.push_back(it->second);
        }
    for (size_t i = 0; i < ring.size(); ++i) link(ring[i], ring[(i + 1) % ring.size()]);
    // faces by walking: at each node turn to the next edge clockwise from the one we came in on
    const size_t nn = nodes.size();
    std::vector<int> off(nn + 1, 0);
    std::vector<std::vector<int>> order(nn);
    for (size_t v = 0; v < nn; ++v) {
        std::vector<std::pair<double, int>> a;
        for (int w : adj[v]) { V2 d = nodes[size_t(w)] - nodes[v]; a.push_back({std::atan2(d.y, d.x), w}); }
        std::stable_sort(a.begin(), a.end(), [](const auto& p, const auto& q) { return p.first < q.first; });
        for (const auto& e : a) order[v].push_back(e.second);
        off[v + 1] = off[v] + int(order[v].size());
    }
    auto he = [&](int a, int b) {
        const auto& o = order[size_t(a)];
        for (size_t i = 0; i < o.size(); ++i) if (o[i] == b) return off[size_t(a)] + int(i);
        return -1;
    };
    std::vector<int> face_of(static_cast<size_t>(off[nn]), -1);
    std::vector<std::vector<int>> faces;
    for (size_t v = 0; v < nn; ++v)
        for (int w : order[v]) {
            if (face_of[size_t(he(int(v), w))] >= 0) continue;
            std::vector<int> f; int a = int(v), b = w;
            while (true) {
                int h = he(a, b);
                if (face_of[size_t(h)] >= 0) break;
                face_of[size_t(h)] = int(faces.size()); f.push_back(a);
                const auto& o = order[size_t(b)];
                int i = 0; while (o[size_t(i)] != a) ++i;
                int nb = o[size_t((i - 1 + int(o.size())) % int(o.size()))];
                a = b; b = nb;
            }
            faces.push_back(f);
        }
    int outer = 0; double amin = kInf;
    for (size_t fi = 0; fi < faces.size(); ++fi) {
        const auto& f = faces[fi]; double ar = 0;
        for (size_t i = 0; i < f.size(); ++i) {
            V2 p = nodes[size_t(f[i])], q = nodes[size_t(f[(i + 1) % f.size()])];
            ar += p.x * q.y - q.x * p.y;
        }
        ar *= 0.5;
        if (ar < amin) { amin = ar; outer = int(fi); }
    }
    std::vector<int> fid(faces.size(), -1); int nf = 0;
    for (size_t fi = 0; fi < faces.size(); ++fi) if (int(fi) != outer) fid[fi] = nf++;
    out.UV.assign(size_t(nf), V2{0, 0});
    for (size_t fi = 0; fi < faces.size(); ++fi) {
        if (fid[fi] < 0) continue;
        V2 s{0, 0}; for (int v : faces[fi]) s = s + nodes[size_t(v)];
        out.UV[size_t(fid[fi])] = s * (1.0 / double(faces[fi].size()));
    }
    out.Q.clear();
    for (size_t c = 0; c < X.size(); ++c) {
        const auto& o = order[c];
        if (o.size() != 4) return false;
        std::array<int, 4> q;
        for (int k = 0; k < 4; ++k) {
            int f = face_of[size_t(he(int(c), o[size_t(k)]))];
            if (f < 0 || fid[size_t(f)] < 0) return false;
            q[size_t(k)] = fid[size_t(f)];
        }
        out.Q.push_back(q);
    }
    out.bnd.clear();
    for (const auto& kv : bnode) {
        int b = kv.second; std::set<int> fs;
        for (int w : adj[size_t(b)]) { int h = he(b, w); if (h >= 0 && face_of[size_t(h)] >= 0) fs.insert(face_of[size_t(h)]); }
        fs.erase(outer);
        if (fs.size() != 1) return false;
        out.bnd[kv.first] = fid[size_t(*fs.begin())];
    }
    for (int k = 0; k < 4; ++k) out.bnd[{k, n[size_t(k)]}] = out.bnd[{(k + 1) % 4, 0}];
    for (auto& q : out.Q) {                                         // counter-clockwise in the square
        V2 e1 = out.UV[size_t(q[1])] - out.UV[size_t(q[0])], e2 = out.UV[size_t(q[2])] - out.UV[size_t(q[0])];
        if (e1.x * e2.y - e1.y * e2.x < 0) std::reverse(q.begin(), q.end());
    }
    std::set<std::pair<int, int>> es;
    for (const auto& q : out.Q)
        for (int k = 0; k < 4; ++k) { int a = q[size_t(k)], b = q[size_t((k + 1) % 4)]; es.insert({std::min(a, b), std::max(a, b)}); }
    out.val.assign(out.UV.size(), 0);
    for (const auto& e : es) { out.val[size_t(e.first)]++; out.val[size_t(e.second)]++; }
    return true;
}

// (bad border points, interior pole weight, how far poles sit from the middle)
std::tuple<int, int, double> score(const Fill& f) {
    std::vector<char> isb(f.UV.size(), 0), corner(f.UV.size(), 0);
    for (const auto& kv : f.bnd) { isb[size_t(kv.second)] = 1; if (kv.first.second == 0) corner[size_t(kv.second)] = 1; }
    int bad = 0, pw = 0; double spread = 0;
    for (size_t v = 0; v < f.UV.size(); ++v) {
        int val = f.val[v];
        if (corner[v] && val != 2) ++bad;
        if (isb[v] && !corner[v] && val != 3) ++bad;
        if (val != 4 && !isb[v]) {
            pw += (val - 4) * (val - 4);
            spread += std::max(std::fabs(f.UV[v].x - 0.5), std::fabs(f.UV[v].y - 0.5));
        }
    }
    return {bad, pw, spread};
}

// turning-chord counts that leave the straight chords balanced, fewest first
std::vector<N4> turn_options(const N4& n) {
    int d1 = n[0] - n[2], d2 = n[1] - n[3];
    if ((d1 + d2) % 2) return {};
    int D = std::abs(d1) + std::abs(d2) + 1;
    std::vector<std::tuple<int, int, N4>> out;
    for (int t0 = 0; t0 < D; ++t0)
        for (int t1 = 0; t1 < D; ++t1) {
            N4 t{t0, t1, t0 - (d1 + d2) / 2, t1 + (d1 - d2) / 2};
            if (*std::min_element(t.begin(), t.end()) < 0) continue;
            bool ok = true;
            for (int k = 0; k < 4; ++k) if (n[size_t(k)] - t[size_t(k)] - t[size_t((k + 3) % 4)] < 0) ok = false;
            if (!ok) continue;
            int nz = 0, sum = 0; for (int x : t) { nz += x != 0; sum += x; }
            out.push_back({nz, sum, t});
        }
    std::sort(out.begin(), out.end());
    std::vector<N4> r; for (const auto& e : out) r.push_back(std::get<2>(e));
    return r;
}

struct Best { bool ok = false; Fill fill; N4 turn{}, offs{}; };

// best chord fill for side counts n; sym = mirrored corner map of a self-mirrored patch (or -1s)
const Best& fill_patch(const N4& n, const N4& sym, bool has_sym, int max_turn_sets = 3, int steps = 11) {
    static std::map<std::pair<N4, N4>, Best> cache;
    N4 skey = has_sym ? sym : N4{-1, -1, -1, -1};
    auto key = std::make_pair(n, skey);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    Best& best = cache[key];
    if ((n[0] + n[1] + n[2] + n[3]) % 2 || *std::min_element(n.begin(), n.end()) < 1) return best;
    std::vector<N4> tsets;
    if (n[0] == n[2] && n[1] == n[3]) tsets = {N4{0, 0, 0, 0}};
    else tsets = turn_options(n);
    if (has_sym) {
        std::vector<N4> f;
        for (const auto& t : tsets) {
            bool ok = true; for (int k = 0; k < 4; ++k) if (t[size_t(k)] != t[size_t(sym[size_t(k)])]) ok = false;
            if (ok) f.push_back(t);
        }
        tsets = f;
    }
    if (int(tsets.size()) > max_turn_sets) tsets.resize(size_t(max_turn_sets));
    std::tuple<int, int, double> bs{0, 0, 0.0};
    for (const auto& t : tsets) {
        int lim[4] = {0, 0, 0, 0};
        for (int k = 0; k < 4; ++k) if (t[size_t(k)]) lim[k] = std::max(1, std::min(n[size_t(k)], n[size_t((k + 1) % 4)]) - t[size_t(k)]);
        std::set<N4> tried;
        for (int s = 0; s < steps; ++s) {
            double f = s == steps - 1 ? 1.0 : s * (1.0 / (steps - 1));      // np.linspace
            N4 offs{0, 0, 0, 0};
            for (int k = 0; k < 4; ++k)
                if (t[size_t(k)]) offs[size_t(k)] = int(std::min<double>(lim[k], std::max(1.0, std::nearbyint(f * lim[k]))));
            if (!tried.insert(offs).second) continue;
            std::vector<Chord> ch;
            if (!chord_plan(n, t, offs, ch)) continue;
            Fill fl;
            if (!build(n, ch, fl)) continue;
            auto sc = score(fl);
            if (!best.ok || sc < bs) { bs = sc; best.ok = true; best.fill = fl; best.turn = t; best.offs = offs; }
        }
    }
    return best;
}

} // namespace chords

// ---- fill + relax -------------------------------------------------------------------
struct Filled {
    std::vector<V3> X;
    std::vector<std::array<int, 4>> Q;
    std::vector<int> qpatch;
    std::vector<int> cnt;
    std::vector<int> pt_vert;     // per point: the pinned graph vertex it is, -1 = none (Options::pin_loops)
};

// One patch's own sculpt triangles flattened onto its fill domain (unit square, or a regular
// n-gon for 3/5 sides), so a fill point given in domain coordinates lands on the true surface,
// pocket walls and floor included. The fill used to blend the borders in 3D and snap to the
// nearest surface point; over a pocket the nearest point is the rim (goggs nostrils, 2026-12-02).
// Mean-value weights: always positive, so the flattening can't fold on a convex domain.
struct Chart {
    using V2 = chords::V2;
    bool ok = false;
    int iters = 0;
    double stretch0 = 0, stretch1 = 0;             // area-weighted stretch before / after the stretch rounds
    std::vector<int> tris;                         // sculpt faces
    std::vector<std::array<int, 3>> lt;            // their corners, local
    std::vector<V2> uv;                            // per local vertex
    double x0 = 0, y0 = 0, cs = 1; int gn = 1;     // bucket grid over the domain
    std::vector<int> bstart, bid;

    // border: (sculpt vertex, domain point) round the patch; false when the patch isn't a disc
    // bounded by exactly that loop (then the caller keeps the old placement)
    bool build(const Surf& S, const std::vector<int>& faces, const std::vector<std::pair<int, V2>>& border) {
        tris = faces;
        std::unordered_map<int, int> loc; loc.reserve(faces.size());
        std::vector<int> gv; std::vector<int> nfaces;
        lt.resize(faces.size());
        for (size_t i = 0; i < faces.size(); ++i)
            for (int k = 0; k < 3; ++k) {
                int v = S.F[size_t(faces[i])][size_t(k)];
                auto it = loc.find(v);
                if (it == loc.end()) { it = loc.emplace(v, int(gv.size())).first; gv.push_back(v); nfaces.push_back(0); }
                lt[i][size_t(k)] = it->second; nfaces[size_t(it->second)]++;
            }
        const size_t n = gv.size();
        uv.assign(n, V2{0, 0});
        std::vector<char> fixed(n, 0);
        V2 cen{0, 0};
        for (const auto& b : border) {
            auto it = loc.find(b.first);
            if (it == loc.end()) return false;
            int i = it->second;
            if (fixed[size_t(i)]) {
                V2 d = uv[size_t(i)] - b.second;
                if (d.x * d.x + d.y * d.y > 1e-18) return false;   // the loop passes here twice
                continue;
            }
            fixed[size_t(i)] = 1; uv[size_t(i)] = b.second;
        }
        size_t nfix = 0;
        for (size_t i = 0; i < n; ++i) if (fixed[i]) { cen = cen + uv[i]; ++nfix; }
        if (nfix < 3) return false;
        cen = cen * (1.0 / double(nfix));
        // a vertex off the loop must have all its triangles in the patch (else there's another border)
        for (size_t i = 0; i < n; ++i)
            if (!fixed[i] && nfaces[i] != S.vf_start[size_t(gv[i]) + 1] - S.vf_start[size_t(gv[i])]) return false;
        // Neighbour weights, flat, one entry per neighbour: each of an edge's two triangles adds its share, merged
        // here, so a solve round reads every neighbour once and in one run of memory (was a list per vertex with
        // each neighbour in it twice). iw: 1 / the vertex's weight total (0: it can't move).
        std::vector<int> nbo(n + 1, 0), nbi, at;
        std::vector<double> nbw, iw(n, 0.0);
        for (const auto& t : lt)
            for (int c = 0; c < 3; ++c) if (!fixed[size_t(t[size_t(c)])]) nbo[size_t(t[size_t(c)]) + 1] += 2;
        for (size_t i = 0; i < n; ++i) nbo[i + 1] += nbo[i];
        nbi.assign(size_t(nbo[n]), -1); nbw.assign(size_t(nbo[n]), 0.0); at.assign(nbo.begin(), nbo.end() - 1);
        auto add = [&](int i, int j, double w) {
            for (int k = nbo[size_t(i)]; k < at[size_t(i)]; ++k) if (nbi[size_t(k)] == j) { nbw[size_t(k)] += w; return; }
            nbi[size_t(at[size_t(i)])] = j; nbw[size_t(at[size_t(i)])] = w; at[size_t(i)]++;
        };
        for (const auto& t : lt)
            for (int c = 0; c < 3; ++c) {
                int i = t[size_t(c)], j = t[size_t((c + 1) % 3)], k = t[size_t((c + 2) % 3)];
                if (fixed[size_t(i)]) continue;
                const V3 P = S.V[size_t(gv[size_t(i)])];
                V3 a = S.V[size_t(gv[size_t(j)])] - P, b = S.V[size_t(gv[size_t(k)])] - P;
                double la = norm(a), lb = norm(b);
                if (!(la > 0 && lb > 0)) continue;
                double den = la * lb + dot(a, b), th = den > 1e-300 ? norm(cross(a, b)) / den : 1e6;   // tan(angle / 2)
                th = std::min(th, 1e6);
                add(i, j, th / la); add(i, k, th / lb);
            }
        {
            int o = 0;
            for (size_t i = 0; i < n; ++i) {
                const int a = nbo[i], b = at[i];
                nbo[i] = o;
                for (int k = a; k < b; ++k) { nbi[size_t(o)] = nbi[size_t(k)]; nbw[size_t(o)] = nbw[size_t(k)]; ++o; }
            }
            nbo[n] = o; nbi.resize(size_t(o)); nbw.resize(size_t(o));
        }
        auto totals = [&]() {
            for (size_t i = 0; i < n; ++i) {
                double w = 0;
                for (int k = nbo[i]; k < nbo[i + 1]; ++k) w += nbw[size_t(k)];
                iw[i] = w > 0 ? 1.0 / w : 0.0;
            }
        };
        totals();
        std::vector<int> inner;
        for (size_t i = 0; i < n; ++i) if (!fixed[i]) { inner.push_back(int(i)); uv[i] = cen; }
        // SOR; the factor is the textbook best for a grid this many points across
        std::vector<V2> start;
        // The factor backs off in small steps and the calmer one is kept for the stretch rounds: halving its excess
        // threw 1.97 down to 1.48, and every stretch round blew up from 1.97 again first (one 15k-point patch on a
        // 606k chameleon ran 13k rounds, 3 s a fill; small steps settle in ~3k, 2026-12-03).
        double om_keep = 0;
        auto solve = [&]() {
            const double D = std::max(2.0, std::sqrt(double(inner.size())) * 1.5);
            double om = 2.0 / (1.0 + std::sin(kPi / D)), last = kInf, best = kInf;
            if (om_keep > 0) om = std::min(om, om_keep);
            start.resize(inner.size());
            for (size_t k = 0; k < inner.size(); ++k) start[k] = uv[size_t(inner[k])];
            for (int it = 0; it < 20000; ++it, ++iters) {
                if ((it & 15) == 0) yield_point();   // web: one giant patch ran 2.8 s here unbroken (chameleon)
                double md = 0;
                for (int i : inner) {
                    const double w = iw[size_t(i)];
                    if (!(w > 0)) continue;
                    double sx = 0, sy = 0;
                    for (int k = nbo[size_t(i)], k1 = nbo[size_t(i) + 1]; k < k1; ++k) {
                        const V2& u = uv[size_t(nbi[size_t(k)])];
                        sx += u.x * nbw[size_t(k)]; sy += u.y * nbw[size_t(k)];
                    }
                    V2& x = uv[size_t(i)];
                    const double dx = sx * w - x.x, dy = sy * w - x.y;
                    x.x += dx * om; x.y += dy * om;
                    md = std::max(md, std::fabs(dx) + std::fabs(dy));
                }
                if (md < 1e-9) break;
                // Blowing up: the weights aren't symmetric, so the factor can be too much for them, and the
                // steps then grow a few % a round, which the jump test below misses (two 15k-point patches on
                // a 606k chameleon ran to 1e118 and inf: 14 s of garbage a fill, 2026-12-03). Start over,
                // calmer; at 1 (plain Gauss-Seidel) positive weights always settle.
                if (!std::isfinite(md) || md > 100.0 * best) {
                    if (om <= 1.0) return false;
                    om = om < 1.05 ? 1.0 : 1.0 + 0.9 * (om - 1.0); om_keep = om;
                    for (size_t k = 0; k < inner.size(); ++k) uv[size_t(inner[k])] = start[k];
                    last = best = kInf;
                    continue;
                }
                best = std::min(best, md);
                if (it > 50 && md > last * 1.5 && om > 1.05) { om = 1.0 + 0.9 * (om - 1.0); om_keep = om; }   // not settling: calmer
                last = md;
            }
            return true;
        };
        if (!inner.empty()) {
            if (!solve()) return false;
            // Stretch rounds (Yoshizawa, Belyaev, Seidel 2004): a pocket flattens into a sliver of the
            // domain, so evenly spaced grid points skip it (goggs R128 nostrils: lids, fill alone).
            // Each round divides the weights towards a vertex by its stretch, giving squeezed parts
            // room, until the stretch stops falling.
            std::vector<double> sv(n), sw(n);
            auto stretch = [&]() {
                double a2 = 0, a3 = 0;
                for (size_t t = 0; t < lt.size(); ++t) {
                    const V2 &p = uv[size_t(lt[t][0])], &q = uv[size_t(lt[t][1])], &r = uv[size_t(lt[t][2])];
                    a2 += 0.5 * std::fabs((q.x - p.x) * (r.y - p.y) - (r.x - p.x) * (q.y - p.y));
                    a3 += S.farea[size_t(tris[t])];
                }
                const double sc = a2 > 0 ? std::sqrt(a3 / a2) : 1.0;   // domain scaled to the patch's true area
                std::fill(sv.begin(), sv.end(), 0.0); std::fill(sw.begin(), sw.end(), 0.0);
                double tot = 0, ta = 0;
                for (size_t t = 0; t < lt.size(); ++t) {
                    const int i0 = lt[t][0], i1 = lt[t][1], i2 = lt[t][2];
                    // a triangle with all three corners on the border (an ear where the border turns)
                    // is set by the border alone and flattens to a sliver: no round can help it, and
                    // its huge stretch would swamp the rest
                    if (fixed[size_t(i0)] && fixed[size_t(i1)] && fixed[size_t(i2)]) continue;
                    const double s1 = uv[size_t(i0)].x * sc, t1 = uv[size_t(i0)].y * sc, s2 = uv[size_t(i1)].x * sc, t2 = uv[size_t(i1)].y * sc,
                                 s3 = uv[size_t(i2)].x * sc, t3 = uv[size_t(i2)].y * sc;
                    const double A = 0.5 * ((s2 - s1) * (t3 - t1) - (s3 - s1) * (t2 - t1));
                    const double a = S.farea[size_t(tris[t])];
                    double st = 1e3;                                    // squashed flat: as stretched as allowed
                    if (std::fabs(A) > 1e-300) {
                        const V3 p1 = S.V[size_t(gv[size_t(i0)])], p2 = S.V[size_t(gv[size_t(i1)])], p3 = S.V[size_t(gv[size_t(i2)])];
                        const V3 Ss = (p1 * (t2 - t3) + p2 * (t3 - t1) + p3 * (t1 - t2)) * (1.0 / (2 * A));
                        const V3 St = (p1 * (s3 - s2) + p2 * (s1 - s3) + p3 * (s2 - s1)) * (1.0 / (2 * A));
                        st = std::min(1e3, std::sqrt(0.5 * (dot(Ss, Ss) + dot(St, St))));
                    }
                    tot += a * st * st; ta += a;
                    for (int v : lt[t]) { sv[size_t(v)] += a * st * st; sw[size_t(v)] += a; }
                }
                for (size_t i = 0; i < n; ++i) sv[i] = sw[i] > 0 ? std::sqrt(sv[i] / sw[i]) : 1.0;
                return ta > 0 ? std::sqrt(tot / ta) : 0.0;
            };
            stretch0 = stretch1 = stretch();
            for (int round = 0; round < 8; ++round) {
                yield_point();
                std::vector<V2> keep_uv = uv; std::vector<double> keep_w = nbw, keep_iw = iw;
                for (int i : inner) for (int k = nbo[size_t(i)]; k < nbo[size_t(i) + 1]; ++k) nbw[size_t(k)] /= std::max(1e-3, sv[size_t(nbi[size_t(k)])]);
                totals();
                if (!solve()) { uv = keep_uv; nbw = keep_w; iw = keep_iw; break; }
                double s = stretch();
                if (!(s < stretch1 * 0.995)) { uv = keep_uv; nbw = keep_w; iw = keep_iw; break; }
                stretch1 = s;
            }
        }
        // bucket grid
        double x1 = -kInf, y1 = -kInf; x0 = kInf; y0 = kInf;
        for (const auto& p : uv) { x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y); }
        gn = std::max(1, std::min(128, int(std::sqrt(double(lt.size())))));
        cs = std::max(x1 - x0, y1 - y0) / gn + 1e-12;
        auto cell = [&](double x, double y, int& cx, int& cy) {
            cx = std::max(0, std::min(gn - 1, int((x - x0) / cs))); cy = std::max(0, std::min(gn - 1, int((y - y0) / cs)));
        };
        std::vector<std::vector<int>> bk(size_t(gn * gn));
        for (size_t i = 0; i < lt.size(); ++i) {
            double a0 = kInf, a1 = -kInf, b0 = kInf, b1 = -kInf;
            for (int v : lt[i]) { const V2& p = uv[size_t(v)]; a0 = std::min(a0, p.x); a1 = std::max(a1, p.x); b0 = std::min(b0, p.y); b1 = std::max(b1, p.y); }
            int cx0, cy0, cx1, cy1; cell(a0, b0, cx0, cy0); cell(a1, b1, cx1, cy1);
            for (int y = cy0; y <= cy1; ++y) for (int x = cx0; x <= cx1; ++x) bk[size_t(y * gn + x)].push_back(int(i));
        }
        bstart.assign(size_t(gn * gn + 1), 0);
        for (size_t c = 0; c < bk.size(); ++c) bstart[c + 1] = bstart[c] + int(bk[c].size());
        bid.clear(); bid.reserve(size_t(bstart.back()));
        for (const auto& b : bk) bid.insert(bid.end(), b.begin(), b.end());
        ok = true;
        return true;
    }
    // domain point -> surface point (the flattened triangle holding it, its weights on the 3D corners)
    SP eval(V2 p) const {
        int best = -1; double bm = -kInf, bb[3] = {1, 0, 0};
        auto test = [&](int i) {
            const V2 &a = uv[size_t(lt[size_t(i)][0])], &b = uv[size_t(lt[size_t(i)][1])], &c = uv[size_t(lt[size_t(i)][2])];
            V2 v0 = b - a, v1 = c - a, v2 = p - a;
            double den = v0.x * v1.y - v1.x * v0.y;
            if (std::fabs(den) < 1e-300) return;
            double w1 = (v2.x * v1.y - v1.x * v2.y) / den, w2 = (v0.x * v2.y - v2.x * v0.y) / den, w0 = 1 - w1 - w2;
            double m = std::min(w0, std::min(w1, w2));
            if (m > bm) { bm = m; best = i; bb[0] = w0; bb[1] = w1; bb[2] = w2; }
        };
        int cx = std::max(0, std::min(gn - 1, int((p.x - x0) / cs))), cy = std::max(0, std::min(gn - 1, int((p.y - y0) / cs)));
        for (int k = bstart[size_t(cy * gn + cx)]; k < bstart[size_t(cy * gn + cx) + 1]; ++k) test(bid[size_t(k)]);
        if (bm < -1e-9) for (int i = 0; i < int(lt.size()); ++i) test(i);
        SP s; if (best < 0) return s;
        s.f = tris[size_t(best)]; std::copy(bb, bb + 3, s.b); Surf::clamp_bary(s.b);
        return s;
    }
};

std::vector<int> unique_valence(const std::vector<std::array<int, 4>>& Q, size_t nv) {
    std::vector<uint64_t> es; es.reserve(Q.size() * 4);
    for (const auto& q : Q) for (int k = 0; k < 4; ++k) es.push_back(ekey(q[size_t(k)], q[size_t((k + 1) % 4)]));
    std::sort(es.begin(), es.end()); es.erase(std::unique(es.begin(), es.end()), es.end());
    std::vector<int> val(nv, 0);
    for (uint64_t e : es) { val[size_t(e >> 32)]++; val[size_t(e & 0xffffffffu)]++; }
    return val;
}
double quad_area(const std::vector<V3>& X, const std::array<int, 4>& q) {
    const V3 &a = X[size_t(q[0])], &b = X[size_t(q[1])], &c = X[size_t(q[2])], &d = X[size_t(q[3])];
    return 0.5 * (norm(cross(b - a, c - a)) + norm(cross(c - a, d - a)));
}

// Quad shape, the part area can't see (goggs 2026-12-04: neck slivers, sheared cheek diamonds).
// stretch = mean of one opposite-side pair over the other, >= 1 (1 = square-ish);
// lean = worst corner's distance from 90 degrees.
struct QuadShape { double stretch, lean; };
QuadShape quad_shape(const std::vector<V3>& X, const std::array<int, 4>& q) {
    V3 p[4]; for (int k = 0; k < 4; ++k) p[k] = X[size_t(q[size_t(k)])];
    double e[4];
    for (int k = 0; k < 4; ++k) e[k] = norm(p[(k + 1) % 4] - p[k]);
    double a = e[0] + e[2], b = e[1] + e[3];
    double st = std::max(a, b) / std::max(std::min(a, b), 1e-300);
    double lean = 0;
    for (int k = 0; k < 4; ++k) {
        V3 u = p[(k + 1) % 4] - p[k], v = p[(k + 3) % 4] - p[k];
        double nu = norm(u), nv = norm(v);
        if (nu < 1e-300 || nv < 1e-300) { lean = 90; break; }
        double c = std::max(-1.0, std::min(1.0, dot(u, v) / (nu * nv)));
        lean = std::max(lean, std::fabs(std::acos(c) * 180.0 / kPi - 90.0));
    }
    return {st, lean};
}

// One log line of quad shape, plus the patches holding most of the bad ones (by corner count
// and size), so a fix can be aimed: "bad" = stretch > 2 or lean > 35 degrees.
void log_quad_shape(const char* tag, const std::vector<V3>& X, const std::vector<std::array<int, 4>>& Q,
                    const std::vector<int>& qpatch, const std::function<int(int)>& corners_of) {
    if (Q.empty()) return;
    std::vector<double> st(Q.size()), ln(Q.size());
    size_t s2 = 0, s3 = 0, l25 = 0, l35 = 0, l50 = 0;
    std::map<int, std::array<size_t, 2>> per;   // patch -> {bad, all}
    for (size_t i = 0; i < Q.size(); ++i) {
        QuadShape qs = quad_shape(X, Q[i]); st[i] = qs.stretch; ln[i] = qs.lean;
        s2 += qs.stretch > 2; s3 += qs.stretch > 3;
        l25 += qs.lean > 25; l35 += qs.lean > 35; l50 += qs.lean > 50;
        auto& pp = per[i < qpatch.size() ? qpatch[i] : -1];
        pp[1]++; pp[0] += qs.stretch > 2 || qs.lean > 35;
    }
    auto pct = [&](size_t n) { return 100.0 * double(n) / double(Q.size()); };
    auto p95 = [](std::vector<double> v) { size_t k = v.size() * 95 / 100; std::nth_element(v.begin(), v.begin() + long(k), v.end()); return v[k]; };
    std::printf("%s shape: stretch >2x %.1f%%, >3x %.1f%%, p95 %.2f | lean >25 %.1f%%, >35 %.1f%%, >50 %.1f%%, p95 %.0f deg\n",
                tag, pct(s2), pct(s3), p95(st), pct(l25), pct(l35), pct(l50), p95(ln));
    std::vector<std::pair<size_t, int>> worst;
    for (const auto& kv : per) if (kv.second[0]) worst.push_back({kv.second[0], kv.first});
    std::sort(worst.rbegin(), worst.rend());
    if (!worst.empty()) {
        std::printf("   bad quads by patch (patch: bad/all, corners):");
        for (size_t i = 0; i < worst.size() && i < 8; ++i) {
            int r = worst[i].second;
            std::printf(" %d: %zu/%zu %dc", r, worst[i].first, per[r][1], r >= 0 ? corners_of(r) : 0);
        }
        std::printf("\n");
    }
}

// Every patch a grid / middle-pole n-gon / row pattern, shared border points welded, then
// relaxed on the sculpt. False when the counts can't be solved.
// ---- pulled tips (local Patch Layout C5) -------------------------------------------------------------------------
// The relax slides points over the sculpt toward their neighbours, and on a pulled tip that is down, off it: the horn
// came out blunt and a third short. Pinning the laid point nearest the tip made a needle. So a tip gets:
//  - a flat end: the laid quad nearest it is set square, one quad wide, centred on the tip and facing out along it,
//    its corners held, so the pull ends on a quad, not a vertex (it needs the horn's rows, local_lay_once 2c: with
//    too few the quads round it are slivers and the end still reads as a point);
//  - a Lloyd pull: free points within 8 h are also pulled toward the middle of the sculpt nearest them (area
//    samples of the triangles round the tip, ~4 per quad, each owned by its nearest point), so the rows below the
//    end climb up to it instead of draining. Only points and samples within 12 h take part: it costs little.
struct TipPull {
    std::vector<V3> smp; std::vector<double> smw;   // samples round the tips
    std::vector<int> pts; std::vector<double> w;     // the points that take part, and each one's pull
    std::vector<V3> lc; std::vector<double> lw;      // per round: each point's samples' middle (sum) and weight
    std::vector<V3> P;
    bool empty() const { return smp.empty(); }
    // tips: sculpt points; faces: the sculpt's triangles to sample (one side only: normals along the tip's)
    void init(const Surf& S, const std::vector<V3>& tips, const std::vector<V3>& tipn, const std::vector<int>& faces,
              double h, const std::vector<V3>& X, const std::vector<int>& movable) {
        auto tipd = [&](const V3& x) { double d = 1e300; for (const V3& t : tips) d = std::min(d, norm(x - t)); return d; };
        for (int f : faces) {
            const V3 A0 = S.V[size_t(S.F[size_t(f)][0])], A1 = S.V[size_t(S.F[size_t(f)][1])], A2 = S.V[size_t(S.F[size_t(f)][2])];
            const V3 c = (A0 + A1 + A2) * (1.0 / 3);
            size_t ti = 0; double td = 1e300;
            for (size_t i = 0; i < tips.size(); ++i) { const double d = norm(c - tips[i]); if (d < td) { td = d; ti = i; } }
            if (td > 12 * h || dot(S.fn[size_t(f)], tipn[ti]) <= 0) continue;
            const double ar = 0.5 * norm(cross(A1 - A0, A2 - A0));
            const int k = std::max(1, int(std::ceil(std::sqrt(ar / (0.25 * h * h)))));
            const double wt = ar / (0.5 * k * (k + 1));
            for (int i = 0; i < k; ++i) for (int j = 0; j < k - i; ++j) {
                const double u = (i + 1.0 / 3) / k, v = (j + 1.0 / 3) / k;
                smp.push_back(A0 + (A1 - A0) * u + (A2 - A0) * v); smw.push_back(wt);
            }
        }
        if (smp.empty()) return;
        for (int v : movable) {
            const double d = tipd(X[size_t(v)]);
            if (d > 12 * h) continue;
            pts.push_back(v); w.push_back(std::max(0.0, std::min(1.0, (8 * h - d) / (4 * h))));
        }
        lc.resize(pts.size()); lw.resize(pts.size()); P.resize(pts.size());
    }
    // once a round, before the moves
    void assign(const std::vector<V3>& X) {
        for (size_t i = 0; i < pts.size(); ++i) P[i] = X[size_t(pts[i])];
        KdTree t; t.build(P.data(), int(P.size()));
        std::fill(lc.begin(), lc.end(), V3{}); std::fill(lw.begin(), lw.end(), 0.0);
        for (size_t si = 0; si < smp.size(); ++si) {
            const int pi = t.nearest(smp[si]);
            if (pi < 0) continue;
            lc[size_t(pi)] = lc[size_t(pi)] + smp[si] * smw[si]; lw[size_t(pi)] += smw[si];
        }
    }
};

// The laid quads' median edge: what a tip's end and pull are sized by (a fill's h and a border's edge can be far off)
static double quad_edge_median(const std::vector<V3>& X, const std::vector<std::array<int, 4>>& quads) {
    std::vector<double> e; e.reserve(quads.size());
    for (const auto& q : quads) e.push_back(0.5 * (norm(X[size_t(q[1])] - X[size_t(q[0])]) + norm(X[size_t(q[2])] - X[size_t(q[1])])));
    if (e.empty()) return 0;
    std::nth_element(e.begin(), e.begin() + long(e.size() / 2), e.end());
    return e[e.size() / 2];
}

// The sculpt's outward direction at a tip: its triangles' normals within 2 h, by area, those along ref only.
static V3 tip_normal(const Surf& S, const V3& tip, const V3& ref, const std::vector<int>& faces, double h) {
    V3 a{};
    for (int f : faces) {
        const V3 A0 = S.V[size_t(S.F[size_t(f)][0])], A1 = S.V[size_t(S.F[size_t(f)][1])], A2 = S.V[size_t(S.F[size_t(f)][2])];
        if (norm((A0 + A1 + A2) * (1.0 / 3) - tip) > 2 * h || dot(S.fn[size_t(f)], ref) <= 0) continue;
        a = a + S.fn[size_t(f)] * (0.5 * norm(cross(A1 - A0, A2 - A0)));
    }
    const double l = norm(a);
    return l > 0 ? a * (1.0 / l) : ref;
}

// The flat end: the quad of free points nearest tip (within 3 h) is set square, h wide, centred on the tip and facing
// along nrm, each corner put on the sculpt. Its corners' held marks are set. False if none is near.
static bool tip_cap(const Surf& S, const V3& tip, const V3& nrm, double h, const std::vector<std::array<int, 4>>& quads,
                    const std::vector<char>& movable, std::vector<V3>& X, std::vector<SP>& sp, std::vector<char>& held,
                    int only_q = -1) {
    int bq = -1; double bd = 9 * h * h;
    if (only_q >= 0) { bq = only_q; bd = 0; }
    for (size_t qi = 0; qi < quads.size() && only_q < 0; ++qi) {
        const auto& q = quads[qi];
        bool ok = true;
        for (int v : q) if (!movable[size_t(v)] || held[size_t(v)]) { ok = false; break; }
        if (!ok) continue;
        const V3 c = (X[size_t(q[0])] + X[size_t(q[1])] + X[size_t(q[2])] + X[size_t(q[3])]) * 0.25 - tip;
        const double d = dot(c, c);
        if (d < bd) { bd = d; bq = int(qi); }
    }
    if (std::getenv("CHISEL_LOCAL_DEBUG")) std::printf("[local-debug] tip end: quad %d, %.2f quad edges off the tip\n", bq, bq >= 0 ? std::sqrt(bd) / h : -1.0);
    if (bq < 0) return false;
    const auto& q = quads[size_t(bq)];
    V3 u = X[size_t(q[1])] - X[size_t(q[0])] + X[size_t(q[2])] - X[size_t(q[3])];
    u = u - nrm * dot(u, nrm);
    if (norm(u) <= 0) return false;
    u = u * (1.0 / norm(u));
    V3 v = cross(nrm, u);
    const V3 qn = cross(X[size_t(q[2])] - X[size_t(q[0])], X[size_t(q[3])] - X[size_t(q[1])]);
    if (dot(qn, nrm) < 0) v = v * -1.0;
    const double cu[4] = {-1, 1, 1, -1}, cv[4] = {-1, -1, 1, 1};
    for (int k = 0; k < 4; ++k) {
        const V3 t = tip + (u * cu[k] + v * cv[k]) * (0.5 * h);
        const int c = q[size_t(k)];
        sp[size_t(c)] = S.locate_exact(t);
        X[size_t(c)] = sp[size_t(c)].f >= 0 ? S.at(sp[size_t(c)]) : S.project_exact(t);
        held[size_t(c)] = 1;
    }
    return true;
}

bool fill(Layout& L, double h, int relax, bool sym, double area_w, double pair_price, Filled& out, bool verbose = true,
          bool relax_all = false) {
    const Surf& S = L.S;
    using V2 = chords::V2;
    // fill domains: the unit square for 4 sides (B[0] bottom, B[1] right, B[2] top, B[3] left, round
    // counter-clockwise, as grid() and the row patterns lay them), a regular n-gon otherwise
    auto dcorner = [](int n, int i) -> V2 {
        i %= n;
        if (n == 4) { static const V2 c4[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}}; return c4[i]; }
        double a = 2.0 * kPi * i / n;
        return {std::cos(a), std::sin(a)};
    };
    auto dside = [&](int n, int k, double s) { V2 a = dcorner(n, k), b = dcorner(n, k + 1); return a + (b - a) * s; };
    std::vector<std::vector<int>> regf(size_t(L.nreg));
    for (size_t f = 0; f < S.F.size(); ++f) regf[size_t(L.reg[f])].push_back(int(f));
    for (;;) {                                   // a region with no row pattern gets banned, then retry
        L.mismatched.clear();
        Quant q;
        const auto tq0 = std::chrono::steady_clock::now();
        if (!L.quantize(h, sym, pair_price, q)) return false;
        if (verbose) std::printf("   [fill] cell counts %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - tq0).count());
        // Dev: CHISEL_LAYOUT_SIDES=r1,r2,... prints those patches' sides: length, cells, length per cell.
        // Facing sides get equal cells, so unequal lengths per cell there = squashed / leaning quads.
        // Dev: CHISEL_LAYOUT_COUNTS_DUMP=file writes every arc (id regs len want cells) and every patch's sides
        // (r: arc lists per side, "|" between sides; spokes after "s"), last fill wins: chains are followed offline.
        if (const char* path = std::getenv("CHISEL_LAYOUT_COUNTS_DUMP")) {
            if (FILE* f = std::fopen(path, "w")) {
                const std::vector<double> tg = L.arc_targets(h);
                for (size_t a = 0; a < L.arcs.size(); ++a)
                    std::fprintf(f, "a %zu %d %d %.5f %.3f %d\n", a, L.arcs[a].regs[0], L.arcs[a].regs[1], L.arcs[a].len, tg[a], q.cnt[a]);
                for (int r : q.order) {
                    std::fprintf(f, "r %d", r);
                    for (const Side& sd : q.sides[size_t(r)]) { std::fprintf(f, " |"); for (const auto& ab : sd) std::fprintf(f, " %d", ab.first); }
                    auto sp = q.spokes.find(r);
                    if (sp != q.spokes.end()) { std::fprintf(f, " s"); for (int k : sp->second) std::fprintf(f, " %d", k); }
                    std::fprintf(f, "\n");
                }
                std::fclose(f);
            }
        }
        if (const char* env = std::getenv("CHISEL_LAYOUT_SIDES")) {
            std::set<int> want; for (const char* c = env; *c;) { want.insert(std::atoi(c)); while (*c && *c != ',') ++c; if (*c) ++c; }
            const std::vector<double> tg = L.arc_targets(h);
            for (int r : q.order) {
                if (!want.count(r) || size_t(r) >= q.sides.size()) continue;
                std::printf("   [sides] patch %d, %zu sides:", r, q.sides[size_t(r)].size());
                for (const Side& sd : q.sides[size_t(r)]) {
                    double len = 0, want_c = 0; int c = 0;
                    for (const auto& ab : sd) { len += L.arcs[size_t(ab.first)].len; c += q.cnt[size_t(ab.first)]; want_c += tg[size_t(ab.first)]; }
                    std::printf("  [%zu arcs len %.3f cells %d want %.1f -> %.4f/cell; arcs", sd.size(), len, c, want_c, c ? len / c : 0.0);
                    for (const auto& ab : sd) std::printf(" %d", ab.first);
                    std::printf("]");
                }
                auto sp = q.spokes.find(r);
                if (sp != q.spokes.end()) { std::printf("  spokes"); for (int k : sp->second) std::printf(" %d", k); }
                std::printf("\n");
            }
        }
        // every patch flattened onto its domain; a border vertex sits where its share of the side's
        // cells puts it, so border point i of a side lands exactly on domain point i / n
        std::vector<Chart> charts(size_t(L.nreg));
        // biggest first: a giant patch picked up last would leave every other thread idle while it ran
        std::vector<int> big(q.order);
        std::stable_sort(big.begin(), big.end(), [&](int a, int b) { return regf[size_t(a)].size() > regf[size_t(b)].size(); });
        par_each(int(big.size()), [&](int oi) {
            const int r = big[size_t(oi)];
            const auto& sides = q.sides[size_t(r)];
            const int n = int(sides.size());
            if (n < 3) return;
            std::vector<std::pair<int, V2>> border;
            for (int k = 0; k < n; ++k) {
                int nk = 0;
                for (const auto& e : sides[size_t(k)]) nk += q.cnt[size_t(e.first)];
                if (nk <= 0) return;
                int o = 0;
                for (const auto& e : sides[size_t(k)]) {
                    const Arc& a = L.arcs[size_t(e.first)]; const std::vector<double> d = cumlen(a.P);
                    const double len = d.back(); const int c = q.cnt[size_t(e.first)], np = int(a.path.size());
                    const bool pin = L.pinned(a);     // a pinned border: its vertices are the points, evenly
                    for (int p = 0; p < np; ++p) {
                        const int idx = e.second ? np - 1 - p : p;
                        const double t = e.second ? len - d[size_t(idx)] : d[size_t(idx)];
                        border.push_back({a.path[size_t(idx)], dside(n, k, (o + (pin ? double(c) * p / std::max(1, np - 1) : len > 0 ? c * t / len : 0.0)) / nk)});
                    }
                    o += c;
                }
            }
            charts[size_t(r)].build(S, regf[size_t(r)], border);
        });
        if (verbose) {
            int nok = 0, mx = 0; double w0 = 0, w1 = 0, wa = 0, m0 = 0, m1 = 0;
            for (int r : q.order) {
                const Chart& c = charts[size_t(r)];
                nok += c.ok; mx = std::max(mx, c.iters);
                if (!c.ok) continue;
                double a = 0; for (int f : c.tris) a += S.farea[size_t(f)];
                w0 += a * c.stretch0; w1 += a * c.stretch1; wa += a; m0 = std::max(m0, c.stretch0); m1 = std::max(m1, c.stretch1);
            }
            std::printf("   [fill] patches flattened %d of %zu (most solve rounds %d), stretch %.3f -> %.3f (worst patch %.2f -> %.2f), %.1f s\n",
                        nok, q.order.size(), mx, wa > 0 ? w0 / wa : 0.0, wa > 0 ? w1 / wa : 0.0, m0, m1,
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - tq0).count());
        }
        std::vector<V3> verts; std::vector<int> inner;
        std::vector<SP> sp;                       // each point as a spot on the sculpt (f < 0: not known yet)
        std::vector<V2> dom; std::vector<int> dom_r;   // its domain point in patch dom_r
        auto newv = [&](V3 p) { verts.push_back(p); sp.push_back(SP{}); dom.push_back(V2{0, 0}); dom_r.push_back(-1); return int(verts.size()) - 1; };
        auto newsp = [&](const SP& s) {
            if (s.f < 0) return newv(V3{});
            int id = newv(S.at(s)); sp[size_t(id)] = s; return id;
        };
        auto newdom = [&](const Chart* ch, V2 x, int r) {
            int id = newsp(ch->eval(x)); dom[size_t(id)] = x; dom_r[size_t(id)] = r; return id;
        };
        std::unordered_map<int, int> node_id;
        std::vector<std::vector<int>> arc_ids(L.arcs.size());
        std::vector<std::pair<int, int>> pinned_pts;     // (point, graph vertex) on a pinned border
        // A pinned border loop: its arcs' cells add up to its edges, but each arc's count may miss its own edges
        // (Layout::fix_pin_totals), so the nodes on it slide: node k to the loop vertex its arcs' cells so far
        // reach, the whole loop shifted to move them least. Every point on the loop is then one of its vertices.
        std::unordered_map<int, int> slid;               // node (graph vertex) -> its loop vertex's place
        for (size_t li = 0; li < L.pin_loops.size(); ++li) {
            const auto& PL = L.pin_loops[li];
            const int n = int(PL.size());
            const auto first = L.arc_firsts();
            std::vector<int> ni, cum; int run = 0;
            for (int i = 0; i < n; ++i) {
                auto it = first.find(dkey(PL[size_t(i)], PL[size_t((i + 1) % n)]));
                if (it == first.end()) continue;
                const Arc& a = L.arcs[size_t(it->second)];
                if (!L.pinned(a) || (a.path.front() != PL[size_t(i)] && a.path.back() != PL[size_t(i)])) continue;
                ni.push_back(i); cum.push_back(run); run += q.cnt[size_t(it->second)];
            }
            if (ni.empty() || run != n) continue;        // fix_pin_totals made it n
            std::vector<int> dd;
            for (size_t k = 0; k < ni.size(); ++k) { int x = ((ni[k] - cum[k]) % n + n) % n; if (x > n / 2) x -= n; dd.push_back(x); }
            std::vector<int> ds = dd; std::nth_element(ds.begin(), ds.begin() + long(ds.size() / 2), ds.end());
            const int sh = ds[ds.size() / 2];
            for (size_t k = 0; k < ni.size(); ++k) {
                const int to = ((cum[k] + sh) % n + n) % n;
                slid[PL[size_t(ni[k])]] = to;
                const int pt = newsp(S.at_vertex(PL[size_t(to)]));
                node_id[PL[size_t(ni[k])]] = pt; pinned_pts.push_back({pt, PL[size_t(to)]});
            }
        }
        for (size_t ai = 0; ai < L.arcs.size(); ++ai) {
            const Arc& a = L.arcs[ai]; std::vector<double> d = cumlen(a.P);
            int c = q.cnt[ai];
            const bool pin = L.pinned(a) && slid.count(a.path.front()) && slid.count(a.path.back());
            const auto& PL = pin ? L.pin_loops[size_t(L.pin_lid[size_t(a.path[0])])] : L.pin_loops.empty() ? std::vector<int>() : L.pin_loops[0];
            const int pn = int(PL.size());
            const int dir = pin && L.pin_idx[size_t(a.path[1])] == (L.pin_idx[size_t(a.path[0])] + 1) % pn ? 1 : -1;
            for (int j = 0; j <= c; ++j) {
                if (pin && (j == 0 || j == c)) {
                    arc_ids[ai].push_back(node_id.at(j == 0 ? a.path.front() : a.path.back()));
                } else if (pin) {
                    const int v = PL[size_t(((slid.at(a.path.front()) + dir * j) % pn + pn) % pn)];
                    const int pt = newsp(S.at_vertex(v));
                    arc_ids[ai].push_back(pt); pinned_pts.push_back({pt, v});
                } else if (j == 0 || j == c) {
                    int v = j == 0 ? a.path.front() : a.path.back();
                    auto it = node_id.find(v);
                    if (it == node_id.end()) it = node_id.emplace(v, newsp(S.at_vertex(v))).first;
                    arc_ids[ai].push_back(it->second);
                } else {
                    // placed once: exact, on the triangles round the path vertex it's beside (not
                    // round the nearest vertex, which in a narrow pocket can be on the far wall)
                    double t = j == c ? d.back() : j * (d.back() / c);
                    size_t k = size_t(std::max<long>(0, long(std::upper_bound(d.begin(), d.end(), t) - d.begin()) - 1));
                    k = std::min(k, d.size() - 1);
                    int seed = k + 1 < d.size() && d[k + 1] - t < t - d[k] ? a.path[k + 1] : a.path[k];
                    SP s = S.locate(interp(t, d, a.P), seed);
                    arc_ids[ai].push_back(s.f >= 0 ? newsp(s) : newv(S.project_exact(interp(t, d, a.P))));
                }
            }
        }
        std::vector<std::array<int, 4>> quads; std::vector<int> qpatch;
        auto grid = [&](const std::vector<int>& bot, const std::vector<int>& right, const std::vector<int>& top,
                        const std::vector<int>& left, int r, const Chart* ch) {
            int n = int(bot.size()) - 1, m = int(left.size()) - 1;
            std::vector<int> G(size_t((m + 1) * (n + 1)), -1);
            auto g = [&](int j, int i) -> int& { return G[size_t(j * (n + 1) + i)]; };
            for (int i = 0; i <= n; ++i) { g(0, i) = bot[size_t(i)]; g(m, i) = top[size_t(i)]; }
            for (int j = 0; j <= m; ++j) { g(j, n) = right[size_t(j)]; g(j, 0) = left[size_t(j)]; }
            if (ch) {
                for (const auto* b : {&bot, &right, &top, &left})
                    for (int id : *b) if (dom_r[size_t(id)] != r) ch = nullptr;
            }
            if (n > 1 && m > 1 && ch) {
                // Coons blend in the flat domain, then read off the sculpt
                const V2 b0 = dom[size_t(bot[0])], b1 = dom[size_t(bot[size_t(n)])];
                const V2 t0 = dom[size_t(top[0])], t1 = dom[size_t(top[size_t(n)])];
                for (int j = 1; j < m; ++j)
                    for (int i = 1; i < n; ++i) {
                        double u = double(i) / n, v = double(j) / m;
                        V2 x = dom[size_t(bot[size_t(i)])] * (1 - v) + dom[size_t(top[size_t(i)])] * v
                             + dom[size_t(left[size_t(j)])] * (1 - u) + dom[size_t(right[size_t(j)])] * u
                             - (b0 * ((1 - u) * (1 - v)) + b1 * (u * (1 - v)) + t0 * ((1 - u) * v) + t1 * (u * v));
                        int id = newdom(ch, x, r); inner.push_back(id); g(j, i) = id;
                    }
            } else if (n > 1 && m > 1) {
                const V3 b0 = verts[size_t(bot[0])], b1 = verts[size_t(bot[size_t(n)])];
                const V3 t0 = verts[size_t(top[0])], t1 = verts[size_t(top[size_t(n)])];
                std::vector<V3> Xi;
                for (int j = 1; j < m; ++j)
                    for (int i = 1; i < n; ++i) {
                        double u = double(i) / n, v = double(j) / m;
                        V3 x = (1 - v) * verts[size_t(bot[size_t(i)])] + v * verts[size_t(top[size_t(i)])]
                             + (1 - u) * verts[size_t(left[size_t(j)])] + u * verts[size_t(right[size_t(j)])]
                             - ((1 - u) * (1 - v) * b0 + u * (1 - v) * b1 + (1 - u) * v * t0 + u * v * t1);
                        Xi.push_back(x);
                    }
                for (int j = 1; j < m; ++j)
                    for (int i = 1; i < n; ++i) {
                        int id = newv(S.project(Xi[size_t((j - 1) * (n - 1) + (i - 1))])); inner.push_back(id); g(j, i) = id;
                    }
            }
            for (int j = 0; j < m; ++j)
                for (int i = 0; i < n; ++i) { quads.push_back({g(j, i), g(j, i + 1), g(j + 1, i + 1), g(j + 1, i)}); qpatch.push_back(r); }
        };
        auto rev = [](std::vector<int> v) { std::reverse(v.begin(), v.end()); return v; };
        auto ngon = [&](const std::vector<std::vector<int>>& B, const std::vector<int>& q_, int r, const Chart* ch) {
            int n = int(B.size());
            std::vector<int> mids(static_cast<size_t>(n));
            V3 c{};
            for (int i = 0; i < n; ++i) { mids[size_t(i)] = B[size_t(i)][size_t(q_[size_t((i + n - 1) % n)])]; c = c + verts[size_t(mids[size_t(i)])]; }
            if (ch) for (int m_ : mids) if (dom_r[size_t(m_)] != r) ch = nullptr;
            // flat: centre = the domain's centre, spokes straight in the domain
            int ctr = ch ? newdom(ch, V2{0, 0}, r) : newv(S.project(c * (1.0 / n)));
            inner.push_back(ctr);
            std::vector<std::vector<int>> spk(static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) {
                std::vector<int> ids{mids[size_t(i)]};
                V3 m0 = verts[size_t(mids[size_t(i)])], cc = verts[size_t(ctr)];
                const V2 d0 = dom[size_t(mids[size_t(i)])], dc = dom[size_t(ctr)];
                for (int t = 1; t < q_[size_t(i)]; ++t) {
                    const double f = double(t) / q_[size_t(i)];
                    ids.push_back(ch ? newdom(ch, d0 + (dc - d0) * f, r) : newv(S.project(m0 + (cc - m0) * f)));
                    inner.push_back(ids.back());
                }
                ids.push_back(ctr); spk[size_t(i)] = ids;
            }
            for (int i = 0; i < n; ++i) {
                int a_i = q_[size_t((i + n - 1) % n)];
                std::vector<int> bot(B[size_t(i)].begin(), B[size_t(i)].begin() + a_i + 1);
                std::vector<int> lf = rev(B[size_t((i + n - 1) % n)]); lf.resize(size_t(q_[size_t(i)] + 1));
                grid(bot, spk[size_t(i)], spk[size_t((i + n - 1) % n)], lf, r, ch);
            }
        };
        std::set<int> mis(L.mismatched.begin(), L.mismatched.end());
        struct DonePatch { std::vector<std::array<int, 4>> q; std::set<int> in; std::vector<std::vector<int>> B; };
        std::map<int, DonePatch> done;
        // Border points of a filled patch -> its mirror twin's, the two outlines walked in step (one runs the other way
        // round), the turn that lies closest. By nearest point, two could land on one where the halves aren't exact
        // mirrors (a pinned mask edge): a quad with a doubled corner, and the whole layout refused.
        // False = the sides don't have the same counts: nothing to copy.
        auto pair_outline = [&](const std::vector<std::vector<int>>& A, const std::vector<std::vector<int>>& B, std::map<int, int>& to) {
            double best = kInf;
            for (int s = 0; s < 4; ++s) {
                std::map<int, int> t; std::set<int> hit; double cost = 0; bool ok = true;
                for (int k = 0; k < 4 && ok; ++k) {
                    const auto& a = A[size_t(k)]; const auto& b = B[size_t((s - k + 4) % 4)];
                    if (a.size() != b.size()) { ok = false; break; }
                    for (size_t i = 0; i < a.size() && ok; ++i) {
                        const int v = a[i], w = b[b.size() - 1 - i];
                        const auto ins = t.insert({v, w});
                        if (!ins.second) { ok = ins.first->second == w; continue; }
                        ok = hit.insert(w).second;
                        cost += norm(mirror(verts[size_t(v)]) - verts[size_t(w)]);
                    }
                }
                if (ok && cost < best) { best = cost; to = std::move(t); }
            }
            return best < kInf;
        };
        std::vector<int> rt; if (!mis.empty()) rt = L.region_twins();
        L.split_poles.clear();
        bool retry = false;
        for (int r : q.order) {
            const auto& sides = q.sides[size_t(r)];
            std::vector<std::vector<int>> B;
            for (const auto& side : sides) {
                std::vector<int> ids;
                for (const auto& e : side) {
                    std::vector<int> seq = arc_ids[size_t(e.first)];
                    if (e.second) std::reverse(seq.begin(), seq.end());
                    ids.insert(ids.end(), seq.begin() + (ids.empty() ? 0 : 1), seq.end());
                }
                B.push_back(ids);
            }
            int n = int(B.size());
            const Chart* ch = n >= 3 && charts[size_t(r)].ok ? &charts[size_t(r)] : nullptr;
            if (ch)
                for (int k = 0; k < n; ++k) {
                    const auto& b = B[size_t(k)]; const int nk = int(b.size()) - 1;
                    for (int i = 0; i <= nk; ++i) { dom[size_t(b[size_t(i)])] = dside(n, k, double(i) / nk); dom_r[size_t(b[size_t(i)])] = r; }
                }
            if (n == 4 && mis.count(r)) {
                int tw = rt.empty() ? -1 : rt[size_t(r)];
                std::map<int, int> m_;
                if (tw >= 0 && done.count(tw) && !S.tw.empty() && pair_outline(done[tw].B, B, m_)) {
                    // mirror twin already filled: copy it point for point, reflected
                    const auto& gq = done[tw].q; const auto& gin = done[tw].in;
                    std::set<int> gs; for (const auto& qq : gq) gs.insert(qq.begin(), qq.end());
                    for (int g : gs) {
                        if (gin.count(g)) {
                            SP ms; m_[g] = S.mirror_sp(sp[size_t(g)], ms) ? newsp(ms) : newv(mirror(verts[size_t(g)]));
                            inner.push_back(m_[g]);
                        }
                    }
                    for (const auto& qq : gq) { quads.push_back({m_[qq[3]], m_[qq[2]], m_[qq[1]], m_[qq[0]]}); qpatch.push_back(r); }
                    L.split_poles.push_back(r); continue;
                }
                if (tw >= 0 && tw != r && done.count(tw) && !S.tw.empty())
                    std::printf("   patch %d: its sides don't match its mirror twin %d's, filled on its own\n", r, tw);
                chords::N4 cmap{0, 1, 2, 3}; bool has_sym = false;
                if (tw == r && !S.tw.empty()) {
                    // patch is its own mirror image: which side lands on which (by each side's middle point)
                    std::vector<std::pair<int, int>> allb; std::vector<V3> ap;
                    for (int k = 0; k < 4; ++k) for (int v : B[size_t(k)]) { allb.push_back({k, v}); ap.push_back(verts[size_t(v)]); }
                    KdTree bt; bt.build(ap.data(), int(ap.size()));
                    int sig[4];
                    for (int k = 0; k < 4; ++k) sig[k] = allb[size_t(bt.nearest(mirror(verts[size_t(B[size_t(k)][B[size_t(k)].size() / 2])])))].first;
                    int ss[4] = {sig[0], sig[1], sig[2], sig[3]}; std::sort(ss, ss + 4);
                    if (ss[0] == 0 && ss[1] == 1 && ss[2] == 2 && ss[3] == 3) {
                        for (int k = 0; k < 4; ++k) cmap[size_t(k)] = sig[(k + 1) % 4];
                        has_sym = true;
                    }
                }
                chords::N4 cn{int(B[0].size()) - 1, int(B[1].size()) - 1, int(B[2].size()) - 1, int(B[3].size()) - 1};
                const chords::Best& res = chords::fill_patch(cn, cmap, has_sym);
                if (!res.ok) {
                    std::printf("region %d: no row pattern for counts [%d, %d, %d, %d], kept as a plain grid next time\n",
                                r, cn[0], cn[1], cn[2], cn[3]);
                    L.banned.insert(r); retry = true; break;
                }
                const auto& cf = res.fill;
                std::vector<int> loc(cf.UV.size(), -1);
                for (const auto& kv : cf.bnd) loc[size_t(kv.second)] = B[size_t(kv.first.first)][size_t(kv.first.second)];
                auto side_at = [&](int k, double f) {
                    const auto& b = B[size_t(k)]; double x = f * double(b.size() - 1);
                    int i0 = std::max(0, std::min(int(b.size()) - 2, int(std::floor(x)))); double w = x - i0;
                    return (1 - w) * verts[size_t(b[size_t(i0)])] + w * verts[size_t(b[size_t(i0 + 1)])];
                };
                V3 c0 = verts[size_t(B[0][0])], c1 = verts[size_t(B[1][0])], c2 = verts[size_t(B[2][0])], c3 = verts[size_t(B[3][0])];
                std::set<int> gin;
                for (size_t lv = 0; lv < cf.UV.size(); ++lv) {
                    if (loc[lv] >= 0) continue;
                    double u = cf.UV[lv].x, v = cf.UV[lv].y;
                    if (ch) { loc[lv] = newdom(ch, V2{u, v}, r); inner.push_back(loc[lv]); gin.insert(loc[lv]); continue; }
                    V3 X3 = (1 - v) * side_at(0, u) + v * side_at(2, 1 - u) + (1 - u) * side_at(3, 1 - v) + u * side_at(1, v)
                          - ((1 - u) * (1 - v) * c0 + u * (1 - v) * c1 + u * v * c2 + (1 - u) * v * c3);
                    loc[lv] = newv(S.project(X3)); inner.push_back(loc[lv]); gin.insert(loc[lv]);
                }
                std::vector<std::array<int, 4>> gq;
                for (const auto& qq : cf.Q) gq.push_back({loc[size_t(qq[0])], loc[size_t(qq[1])], loc[size_t(qq[2])], loc[size_t(qq[3])]});
                for (const auto& qq : gq) { quads.push_back(qq); qpatch.push_back(r); }
                done[r] = {gq, gin, B}; L.split_poles.push_back(r);
                continue;
            }
            if (n == 4) { grid(B[0], B[1], rev(B[2]), rev(B[3]), r, ch); continue; }
            ngon(B, q.spokes[r], r, ch);
        }
        if (retry) continue;
        std::vector<V3>& X = verts;
        const size_t nx = X.size();
        // points placed the old way (no flat patch) get a spot on the sculpt too: the nearest one
        par_for(int(nx), [&](int a, int b) {
            for (int i = a; i < b; ++i) {
                if (sp[size_t(i)].f >= 0) continue;
                sp[size_t(i)] = S.locate_exact(X[size_t(i)]);
                if (sp[size_t(i)].f >= 0) X[size_t(i)] = S.at(sp[size_t(i)]);
            }
        });
        // mirror twin of every point, taken while the halves are still exact copies
        std::vector<int> twv;
        if (sym && !S.tw.empty() && !quads.empty()) {
            std::vector<double> el; for (const auto& qq : quads) el.push_back(norm(X[size_t(qq[1])] - X[size_t(qq[0])]));
            double el_ = median(el);
            KdTree xt; xt.build(X.data(), int(nx));
            yield_point();
            std::vector<int> im(nx); std::vector<double> dm(nx);
            par_for(int(nx), [&](int a, int b) { for (int i = a; i < b; ++i) im[size_t(i)] = xt.nearest(mirror(X[size_t(i)]), &dm[size_t(i)]); });
            twv.assign(nx, -1); size_t ok = 0;
            for (size_t i = 0; i < nx; ++i)
                if (dm[i] < 0.5 * el_ && im[size_t(im[i])] == int(i)) { twv[i] = im[i]; ++ok; }
            if (verbose) std::printf("   points with an exact mirror twin before relax: %.1f%%\n", 100.0 * double(ok) / double(nx));
        }
        if (verbose) std::printf("   [fill] patches filled %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - tq0).count());
        // relax the inside points (border points stay); each move is walked along the sculpt, so a
        // point on a pocket wall stays on it (snapping to the nearest point jumped it to the rim)
        std::vector<int> free_(inner.begin(), inner.end()); std::sort(free_.begin(), free_.end());
        // relax_all (traced layouts, no landmark lines): border points and corners move too, as in the
        // paper's last smoothing; pinned borders kept a density step at every patch border (orc v3:
        // 22.5% of quads over 2:1 vs 0% for Crests)
        if (relax_all) { free_.resize(verts.size()); std::iota(free_.begin(), free_.end(), 0); }
        std::vector<int> pt_vert(verts.size(), -1);      // a pinned border (Options::pin_loops) never moves
        for (const auto& pv : pinned_pts) pt_vert[size_t(pv.first)] = pv.second;
        if (!pinned_pts.empty())
            free_.erase(std::remove_if(free_.begin(), free_.end(), [&](int v) { return pt_vert[size_t(v)] >= 0; }), free_.end());
        // tips (Options::hold_verts): a flat end and a Lloyd pull (TipPull); the relax runs on the CPU then
        TipPull tp;
        if (!L.hold.empty() && !free_.empty()) {
            std::vector<V3> tips, tipn;
            std::vector<int> allf(S.F.size()); std::iota(allf.begin(), allf.end(), 0);
            std::vector<char> mov(nx, 0), held(nx, 0);
            for (int v : free_) mov[size_t(v)] = 1;
            const double hq = quad_edge_median(X, quads);
            for (int hv : L.hold) {
                if (hv < 0 || hv >= int(S.V.size())) continue;
                tips.push_back(S.V[size_t(hv)]);
                tipn.push_back(tip_normal(S, S.V[size_t(hv)], S.N[size_t(hv)], allf, hq));
                if (!std::getenv("CHISEL_LOCAL_NOCAP")) tip_cap(S, tips.back(), tipn.back(), hq, quads, mov, X, sp, held);
            }
            free_.erase(std::remove_if(free_.begin(), free_.end(), [&](int v) { return held[size_t(v)] != 0; }), free_.end());
            tp.init(S, tips, tipn, allf, hq, X, free_);
            if (verbose) std::printf("   [fill] %zu tip(s): flat end + pull, quad edge %.4f (h %.4f)\n", tips.size(), hq, h);
        }
        if (!free_.empty() && relax > 0) {
            const auto tr0 = std::chrono::steady_clock::now();
            std::vector<std::vector<int>> nb(nx);
            for (const auto& qq : quads)
                for (int k = 0; k < 4; ++k) {
                    int a = qq[size_t(k)], b = qq[size_t((k + 1) % 4)];
                    nb[size_t(a)].push_back(b); nb[size_t(b)].push_back(a);
                }
            yield_point();
            for (auto& l : nb) { std::sort(l.begin(), l.end()); l.erase(std::unique(l.begin(), l.end()), l.end()); }
            yield_point();
            std::vector<std::vector<int>> vq(nx);
            for (size_t qi = 0; qi < quads.size(); ++qi) for (int v : quads[qi]) vq[size_t(v)].push_back(int(qi));
            yield_point();
            // the GPU first (the same rounds in floats, layout_gpu.cpp); every point needs its spot for it
            auto on_gpu = [&](const std::vector<int>& movers, int rounds, int more) {
                if (!L.relax_solver || !std::all_of(sp.begin(), sp.end(), [](const SP& p) { return p.f >= 0; })) return false;
                RelaxProblem R;
                R.V.resize(3 * S.V.size()); R.fn.resize(3 * S.F.size());
                R.F.resize(3 * S.F.size()); R.fadj.resize(3 * S.F.size());
                for (size_t i = 0; i < S.V.size(); ++i) { R.V[3 * i] = float(S.V[i].x); R.V[3 * i + 1] = float(S.V[i].y); R.V[3 * i + 2] = float(S.V[i].z); }
                for (size_t f = 0; f < S.F.size(); ++f)
                    for (int k = 0; k < 3; ++k) {
                        R.F[3 * f + size_t(k)] = S.F[f][size_t(k)]; R.fadj[3 * f + size_t(k)] = S.fadj[f][size_t(k)];
                        R.fn[3 * f + size_t(k)] = float(k == 0 ? S.fn[f].x : k == 1 ? S.fn[f].y : S.fn[f].z);
                    }
                yield_point();
                R.tw = S.tw; R.ftw = S.ftw;
                R.quads.reserve(4 * quads.size());
                for (const auto& qq : quads) R.quads.insert(R.quads.end(), qq.begin(), qq.end());
                R.nb_off.assign(nx + 1, 0); R.vq_off.assign(nx + 1, 0);
                for (size_t i = 0; i < nx; ++i) { R.nb_off[i + 1] = R.nb_off[i] + int(nb[i].size()); R.vq_off[i + 1] = R.vq_off[i] + int(vq[i].size()); }
                R.nb.reserve(size_t(R.nb_off[nx])); R.vq.reserve(size_t(R.vq_off[nx]));
                for (size_t i = 0; i < nx; ++i) { R.nb.insert(R.nb.end(), nb[i].begin(), nb[i].end()); R.vq.insert(R.vq.end(), vq[i].begin(), vq[i].end()); }
                yield_point();
                R.twin = twv;
                R.free_.assign(nx, 0);
                for (int v : movers) R.free_[size_t(v)] = 1;
                R.rounds = rounds; R.more = more; R.area_w = area_w; R.step = 0.6;
                std::vector<double> Xf(3 * nx), pb(3 * nx); std::vector<int> pf(nx);
                for (size_t i = 0; i < nx; ++i) {
                    Xf[3 * i] = X[i].x; Xf[3 * i + 1] = X[i].y; Xf[3 * i + 2] = X[i].z;
                    pf[i] = sp[i].f; for (int k = 0; k < 3; ++k) pb[3 * i + size_t(k)] = sp[i].b[k];
                }
                yield_point();
                if (L.relax_solver(R, Xf, pf, pb) && pf.size() == nx) {
                    for (size_t i = 0; i < nx; ++i) {
                        X[i] = {Xf[3 * i], Xf[3 * i + 1], Xf[3 * i + 2]};
                        sp[i].f = pf[i]; for (int k = 0; k < 3; ++k) sp[i].b[k] = pb[3 * i + size_t(k)];
                    }
                    return true;
                }
                if (verbose) std::printf("   [fill] GPU relax gave up: the CPU relaxes\n");
                return false;
            };
            const bool gpu_done = tp.empty() && on_gpu(free_, relax, L.relax_more);
            std::vector<double> A(quads.size()); std::vector<V3> cq(quads.size()), Xn(free_.size());
            std::vector<SP> spn(free_.size());
            std::vector<int> tpi(tp.empty() ? 0 : nx, -1);   // point -> its slot in tp
            for (size_t i = 0; i < tp.pts.size(); ++i) tpi[size_t(tp.pts[i])] = int(i);
            for (int it = 0; it < (gpu_done ? 0 : relax); ++it) {
                if (!tp.empty()) { if ((it & 7) == 0) yield_point(); tp.assign(X); }
                par_for(int(quads.size()), [&](int a, int b) {
                    for (int i = a; i < b; ++i) {
                        const auto& qq = quads[size_t(i)];
                        A[size_t(i)] = quad_area(X, qq);
                        cq[size_t(i)] = (X[size_t(qq[0])] + X[size_t(qq[1])] + X[size_t(qq[2])] + X[size_t(qq[3])]) * 0.25;
                    }
                });
                par_for(int(free_.size()), [&](int a, int b) {
                    for (int fi = a; fi < b; ++fi) {
                        int v = free_[size_t(fi)]; const V3 x = X[size_t(v)];
                        const SP& p = sp[size_t(v)];
                        const V3& n = p.f >= 0 ? S.fn[size_t(p.f)] : S.N[size_t(S.tree.nearest(x))];
                        V3 s{}; for (int w : nb[size_t(v)]) s = s + X[size_t(w)];
                        V3 mv = s * (1.0 / double(nb[size_t(v)].size())) - x;
                        if (area_w > 0) {
                            V3 ws{}; double wa = 0;
                            for (int qi : vq[size_t(v)]) { ws = ws + cq[size_t(qi)] * A[size_t(qi)]; wa += A[size_t(qi)]; }
                            mv = (1 - area_w) * mv + area_w * (ws * (1.0 / wa) - x);
                        }
                        if (!tp.empty() && tpi[size_t(v)] >= 0) {
                            const size_t i = size_t(tpi[size_t(v)]);
                            if (tp.w[i] > 0 && tp.lw[i] > 0) mv = (1 - tp.w[i]) * mv + tp.w[i] * (tp.lc[i] * (1.0 / tp.lw[i]) - x);
                        }
                        mv = mv - n * dot(mv, n);
                        if (p.f >= 0) { spn[size_t(fi)] = S.walk(p, mv * 0.6); Xn[size_t(fi)] = S.at(spn[size_t(fi)]); }
                        else { spn[size_t(fi)] = p; Xn[size_t(fi)] = S.project(x + mv * 0.6); }
                    }
                });
                for (size_t fi = 0; fi < free_.size(); ++fi) { X[size_t(free_[fi])] = Xn[fi]; sp[size_t(free_[fi])] = spn[fi]; }
                if (!twv.empty()) {
                    // twins meet halfway; the second half then takes the first's exact mirror spot
                    std::vector<V3> Y = X;
                    par_for(int(nx), [&](int a, int b) {
                        for (int i = a; i < b; ++i) {
                            const int j = twv[size_t(i)];
                            if (j < i) continue;
                            const V3 avg = (Y[size_t(i)] + mirror(Y[size_t(j)])) * 0.5;
                            if (sp[size_t(i)].f < 0) { X[size_t(i)] = avg; if (j != i) X[size_t(j)] = mirror(avg); continue; }
                            sp[size_t(i)] = S.walk(sp[size_t(i)], avg - Y[size_t(i)]); X[size_t(i)] = S.at(sp[size_t(i)]);
                            if (j == i) continue;
                            SP m;
                            if (S.mirror_sp(sp[size_t(i)], m)) sp[size_t(j)] = m;
                            else if (sp[size_t(j)].f >= 0) sp[size_t(j)] = S.walk(sp[size_t(j)], mirror(X[size_t(i)]) - Y[size_t(j)]);
                            X[size_t(j)] = sp[size_t(j)].f >= 0 ? S.at(sp[size_t(j)]) : mirror(X[size_t(i)]);
                        }
                    });
                }
            }
            if (!tp.empty() && L.relax_more > 0) {   // the tip pull is the CPU's alone: the tips hold still, the rest settles
                std::vector<char> tip(nx, 0);
                for (size_t i = 0; i < tp.pts.size(); ++i) if (tp.w[i] > 0) tip[size_t(tp.pts[i])] = 1;
                std::vector<int> rest;
                for (int v : free_) if (!tip[size_t(v)]) rest.push_back(v);
                if (!rest.empty()) on_gpu(rest, 8, L.relax_more);
            }
            if (verbose) std::printf("   [fill] relax %d rounds %.1f s%s\n", relax,
                                     std::chrono::duration<double>(std::chrono::steady_clock::now() - tr0).count(), gpu_done ? " (GPU)" : "");
        }
        // last pass: a point without a spot on the sculpt goes exactly onto it (the rest are on it)
        par_for(int(verts.size()), [&](int a, int b) {
            for (int i = a; i < b; ++i) if (sp[size_t(i)].f < 0) verts[size_t(i)] = S.project_exact(verts[size_t(i)]);
        });
        for (const auto& pv : pinned_pts) verts[size_t(pv.first)] = S.V[size_t(pv.second)];   // the mirror pass moves twins
        out.X = std::move(verts); out.Q = std::move(quads); out.qpatch = std::move(qpatch); out.cnt = q.cnt;
        out.pt_vert = std::move(pt_vert);
        return true;
    }
}


// =====================================================================================
// ---- graph building: layout.py islands .. cross_cuts (build_graph) ----------------------
// The surface is split into islands (calm patches by facing + ridge / valley features),
// the island borders become arcs, then sharp bends, landmark lines, ring cuts and cuts
// across narrow necks are added. Same order and names as the prototype; ties between
// equal-length edge paths may break differently (the prototype's set / heap order), so
// the graph matches the prototype's in substance, not always arc for arc.

using Edges = std::vector<std::array<int, 2>>;

// sorted unique edges (u < v), like find_lines.edges_of
Edges mesh_edges(const Surf& S) {
    std::vector<uint64_t> k; k.reserve(S.ed.size());
    for (const auto& kv : S.ed) k.push_back(kv.first);
    std::sort(k.begin(), k.end());
    Edges E(k.size());
    for (size_t i = 0; i < k.size(); ++i) E[i] = {int(k[i] >> 32), int(uint32_t(k[i]))};
    return E;
}

// labels of the connected pieces of the "same" edges, numbered by their lowest member
// (scipy connected_components order)
std::vector<int> components(size_t n, const Edges& E, const std::function<bool(int, int)>& same, int* count = nullptr) {
    std::vector<int> par(n); std::iota(par.begin(), par.end(), 0);
    auto find = [&](int x) {
        while (par[size_t(x)] != x) { par[size_t(x)] = par[size_t(par[size_t(x)])]; x = par[size_t(x)]; }
        return x;
    };
    for (const auto& e : E) {
        if (!same(e[0], e[1])) continue;
        int a = find(e[0]), b = find(e[1]);
        if (a != b) par[size_t(std::max(a, b))] = std::min(a, b);
    }
    std::vector<int> lab(n, -1), out(n); int nc = 0;
    for (size_t i = 0; i < n; ++i) {
        int r = find(int(i));
        if (lab[size_t(r)] < 0) lab[size_t(r)] = nc++;
        out[i] = lab[size_t(r)];
    }
    if (count) *count = nc;
    return out;
}

// Counter(vals).most_common(1): ties go to the value seen first
int most_common(const std::vector<int>& vals) {
    std::vector<std::pair<int, int>> cnt;                      // (value, count) in first-seen order
    std::unordered_map<int, size_t> at;
    for (int v : vals) {
        auto it = at.find(v);
        if (it == at.end()) { at[v] = cnt.size(); cnt.push_back({v, 1}); }
        else cnt[it->second].second++;
    }
    int best = -1, bc = -1;
    for (const auto& c : cnt) if (c.second > bc) { bc = c.second; best = c.first; }
    return best;
}

template <class T> void smooth_vals(std::vector<T>& X, const Edges& E, int iters) {
    const size_t n = X.size();
    std::vector<double> deg(n, 0.0);
    for (const auto& e : E) { deg[size_t(e[0])] += 1; deg[size_t(e[1])] += 1; }
    std::vector<T> acc;
    for (int it = 0; it < iters; ++it) {
        acc = X;
        for (const auto& e : E) acc[size_t(e[0])] += X[size_t(e[1])];
        for (const auto& e : E) acc[size_t(e[1])] += X[size_t(e[0])];
        for (size_t i = 0; i < n; ++i) X[i] = acc[i] / (deg[i] + 1);
    }
}
struct M3 {
    double m[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
    M3& operator+=(const M3& o) { for (int i = 0; i < 9; ++i) m[i] += o.m[i]; return *this; }
    M3 operator/(double s) const { M3 r; for (int i = 0; i < 9; ++i) r.m[i] = m[i] / s; return r; }
};

// eigen pairs of a symmetric 3x3 (cyclic Jacobi); columns of Q are the vectors
void eig_sym3(const double A_[9], double w[3], double Q[9]) {
    double A[9]; std::memcpy(A, A_, sizeof A);
    for (int i = 0; i < 9; ++i) Q[i] = (i % 4 == 0) ? 1.0 : 0.0;
    for (int sweep = 0; sweep < 50; ++sweep) {
        double off = A[1] * A[1] + A[2] * A[2] + A[5] * A[5];
        double scale = A[0] * A[0] + A[4] * A[4] + A[8] * A[8] + 2 * off;
        if (off <= 1e-30 * scale || off == 0) break;
        for (int p = 0; p < 2; ++p)
            for (int q = p + 1; q < 3; ++q) {
                double apq = A[3 * p + q];
                if (apq == 0) continue;
                double app = A[3 * p + p], aqq = A[3 * q + q];
                double th = 0.5 * (aqq - app) / apq;
                double t = (th >= 0 ? 1.0 : -1.0) / (std::fabs(th) + std::sqrt(th * th + 1));
                double c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < 3; ++k) {          // A = J^T A J
                    double akp = A[3 * k + p], akq = A[3 * k + q];
                    A[3 * k + p] = c * akp - s * akq; A[3 * k + q] = s * akp + c * akq;
                }
                for (int k = 0; k < 3; ++k) {
                    double apk = A[3 * p + k], aqk = A[3 * q + k];
                    A[3 * p + k] = c * apk - s * aqk; A[3 * q + k] = s * apk + c * aqk;
                }
                for (int k = 0; k < 3; ++k) {
                    double qkp = Q[3 * k + p], qkq = Q[3 * k + q];
                    Q[3 * k + p] = c * qkp - s * qkq; Q[3 * k + q] = s * qkp + c * qkq;
                }
            }
    }
    w[0] = A[0]; w[1] = A[4]; w[2] = A[8];
}

// find_lines.vertex_normals, summed in the prototype's order (corner 0 of every face, then 1, 2)
std::vector<V3> normals_np(const Surf& S) {
    std::vector<V3> fn(S.F.size()), N(S.V.size());
    for (size_t f = 0; f < S.F.size(); ++f) {
        const auto& t = S.F[f];
        fn[f] = cross(S.V[size_t(t[1])] - S.V[size_t(t[0])], S.V[size_t(t[2])] - S.V[size_t(t[0])]);
    }
    for (int k = 0; k < 3; ++k)
        for (size_t f = 0; f < S.F.size(); ++f) N[size_t(S.F[f][size_t(k)])] = N[size_t(S.F[f][size_t(k)])] + fn[f];
    for (auto& n : N) { double l = norm(n) + 1e-30; n = {n.x / l, n.y / l, n.z / l}; }
    return N;
}

// principal curvatures per vertex (find_lines.curvature): only their sum and absolute sum are used
void curvature(const Surf& S, const std::vector<V3>& N, const Edges& E, std::vector<double>& ksum, std::vector<double>& kabs) {
    const size_t n = S.V.size();
    std::vector<V3> U(n), W(n);
    for (size_t i = 0; i < n; ++i) {
        V3 a = std::fabs(N[i].x) < 0.9 ? V3{1, 0, 0} : V3{0, 1, 0};
        V3 u = cross(N[i], a); double l = norm(u); u = {u.x / l, u.y / l, u.z / l};
        U[i] = u; W[i] = cross(N[i], u);
    }
    std::vector<M3> ATA(n); std::vector<V3> ATb(n);
    for (int dir = 0; dir < 2; ++dir)
        for (int row = 0; row < 2; ++row)
            for (const auto& e : E) {
                int i = dir == 0 ? e[0] : e[1], j = dir == 0 ? e[1] : e[0];
                V3 dp = S.V[size_t(j)] - S.V[size_t(i)], dn = N[size_t(j)] - N[size_t(i)];
                double x = dot(dp, U[size_t(i)]), y = dot(dp, W[size_t(i)]);
                double r[3], b;
                if (row == 0) { r[0] = x; r[1] = y; r[2] = 0; b = dot(dn, U[size_t(i)]); }
                else          { r[0] = 0; r[1] = x; r[2] = y; b = dot(dn, W[size_t(i)]); }
                auto& M = ATA[size_t(i)].m;
                for (int p = 0; p < 3; ++p) for (int q = 0; q < 3; ++q) M[3 * p + q] += r[p] * r[q];
                for (int p = 0; p < 3; ++p) ATb[size_t(i)][p] += r[p] * b;
            }
    std::vector<M3> T(n);
    par_for(int(n), [&](int a0, int b0) {
        for (int i = a0; i < b0; ++i) {
            double A[9]; std::memcpy(A, ATA[size_t(i)].m, sizeof A);
            A[0] += 1e-12; A[4] += 1e-12; A[8] += 1e-12;
            double x[3] = {ATb[size_t(i)].x, ATb[size_t(i)].y, ATb[size_t(i)].z};
            int piv[3] = {0, 1, 2};
            for (int c = 0; c < 3; ++c) {                  // LU, partial pivoting
                int p = c;
                for (int r = c + 1; r < 3; ++r) if (std::fabs(A[3 * r + c]) > std::fabs(A[3 * p + c])) p = r;
                if (p != c) { for (int k = 0; k < 3; ++k) std::swap(A[3 * c + k], A[3 * p + k]); std::swap(x[c], x[p]); std::swap(piv[c], piv[p]); }
                for (int r = c + 1; r < 3; ++r) {
                    double f = A[3 * c + c] != 0 ? A[3 * r + c] / A[3 * c + c] : 0.0;
                    for (int k = c; k < 3; ++k) A[3 * r + k] -= f * A[3 * c + k];
                    x[r] -= f * x[c];
                }
            }
            double abc[3];
            for (int r = 2; r >= 0; --r) {
                double s = x[r];
                for (int k = r + 1; k < 3; ++k) s -= A[3 * r + k] * abc[k];
                abc[r] = A[3 * r + r] != 0 ? s / A[3 * r + r] : 0.0;
            }
            const V3& u = U[size_t(i)]; const V3& v = W[size_t(i)];
            for (int p = 0; p < 3; ++p)
                for (int q = 0; q < 3; ++q)
                    T[size_t(i)].m[3 * p + q] = abc[0] * u[p] * u[q] + abc[1] * (u[p] * v[q] + v[p] * u[q]) + abc[2] * v[p] * v[q];
        }
    });
    smooth_vals(T, E, 2);
    ksum.assign(n, 0.0); kabs.assign(n, 0.0);
    par_for(int(n), [&](int a0, int b0) {
        for (int i = a0; i < b0; ++i) {
            const V3& nn = N[size_t(i)];
            double P[9], PT[9], B[9];
            for (int p = 0; p < 3; ++p) for (int q = 0; q < 3; ++q) P[3 * p + q] = (p == q ? 1.0 : 0.0) - nn[p] * nn[q];
            for (int p = 0; p < 3; ++p) for (int q = 0; q < 3; ++q) {
                double s = 0; for (int k = 0; k < 3; ++k) s += P[3 * p + k] * T[size_t(i)].m[3 * k + q];
                PT[3 * p + q] = s;
            }
            for (int p = 0; p < 3; ++p) for (int q = 0; q < 3; ++q) {
                double s = 0; for (int k = 0; k < 3; ++k) s += PT[3 * p + k] * P[3 * k + q];
                B[3 * p + q] = s;
            }
            double Sy[9];
            for (int p = 0; p < 3; ++p) for (int q = 0; q < 3; ++q) Sy[3 * p + q] = 0.5 * (B[3 * p + q] + B[3 * q + p]);
            double w[3], Q[9];
            eig_sym3(Sy, w, Q);
            int drop = 0; double bd = -1;                    // the eigenvector closest to the normal
            for (int c = 0; c < 3; ++c) {
                double al = std::fabs(Q[c] * nn.x + Q[3 + c] * nn.y + Q[6 + c] * nn.z);
                if (al > bd) { bd = al; drop = c; }
            }
            double k1 = w[(drop + 1) % 3], k2 = w[(drop + 2) % 3];
            ksum[size_t(i)] = k1 + k2; kabs[size_t(i)] = std::fabs(k1) + std::fabs(k2);
        }
    });
}

// Per-vertex label: 0..5 = calm surface by facing (+z -z +y -y +x -x), 6+ = feature islands.
std::vector<int> islands(const Surf& S, const Edges& E, int kind_count[3], double kthr = 3.0, int smooth = 6, int minpts = 300, int iters = 12) {
    const size_t n = S.V.size();
    std::vector<V3> N = normals_np(S);
    std::vector<double> ksum, kabs;
    curvature(S, N, E, ksum, kabs);
    double R = 0;
    for (int a = 0; a < 3; ++a) {
        double lo = kInf, hi = -kInf;
        for (const auto& v : S.V) { lo = std::min(lo, v[a]); hi = std::max(hi, v[a]); }
        R = std::max(R, hi - lo);
    }
    R *= 0.5;
    std::vector<double> cv(n), H(n);
    for (size_t i = 0; i < n; ++i) { cv[i] = kabs[i] * R / 2.0; H[i] = -ksum[i] * R / 2.0; }
    smooth_vals(cv, E, smooth); smooth_vals(H, E, smooth);
    std::vector<int> tw(n);                                  // always mirrored here, like the prototype
    par_for(int(n), [&](int a, int b) { for (int i = a; i < b; ++i) tw[size_t(i)] = S.tree.nearest(mirror(S.V[size_t(i)])); });
    {
        std::vector<double> c2 = cv, h2 = H;
        for (size_t i = 0; i < n; ++i) { cv[i] = 0.5 * (c2[i] + c2[size_t(tw[i])]); H[i] = 0.5 * (h2[i] + h2[size_t(tw[i])]); }
    }
    std::vector<int> lab(n);
    for (size_t i = 0; i < n; ++i) lab[i] = cv[i] < kthr ? 0 : (H[i] > 0 ? 1 : 2);
    auto comps = [&]() { return components(n, E, [&](int a, int b) { return lab[size_t(a)] == lab[size_t(b)]; }); };
    std::vector<int> comp = comps();
    {
        std::vector<int> size(n, 0);
        for (int c : comp) size[size_t(c)]++;
        std::vector<char> small(n);
        for (size_t i = 0; i < n; ++i) small[i] = size[size_t(comp[i])] < minpts;
        std::vector<int> mi, mv;
        for (int it = 0; it < 200; ++it) {
            bool any = false; for (char c : small) if (c) { any = true; break; }
            if (!any) break;
            for (int dir = 0; dir < 2; ++dir) {          // gather first, then write (numpy fancy indexing)
                mi.clear(); mv.clear();
                for (const auto& e : E) {
                    int i = dir == 0 ? e[0] : e[1], j = dir == 0 ? e[1] : e[0];
                    if (small[size_t(i)] && !small[size_t(j)]) { mi.push_back(i); mv.push_back(lab[size_t(j)]); }
                }
                for (size_t k = 0; k < mi.size(); ++k) lab[size_t(mi[k])] = mv[k];
                for (int i : mi) small[size_t(i)] = 0;
            }
        }
    }
    {
        std::vector<int> l2 = lab;
        for (size_t i = 0; i < n; ++i) if (!(S.V[i].x >= 0)) lab[i] = l2[size_t(tw[i])];
    }
    kind_count[0] = kind_count[1] = kind_count[2] = 0;
    for (int l : lab) kind_count[l]++;
    comp = comps();
    std::vector<char> calm(n);
    for (size_t i = 0; i < n; ++i) calm[i] = lab[i] == 0;
    // the calm surface grown into six facing patches from their best-facing seeds
    std::vector<std::vector<int>> nb(n);
    for (const auto& e : E) { nb[size_t(e[0])].push_back(e[1]); nb[size_t(e[1])].push_back(e[0]); }
    V3 prox[6] = {{0, 0, 1}, {0, 0, -1}, {0, 1, 0}, {0, -1, 0}, {1, 0, 0}, {-1, 0, 0}};
    std::vector<int> patch(n, -1);
    using HE = std::tuple<double, int, int>;
    for (int it = 0; it < iters; ++it) {
        int seeds[6];
        for (int q = 0; q < 6; ++q) {
            int best = 0; double bs = -kInf;
            for (size_t i = 0; i < n; ++i) {
                double sc = calm[i] ? dot(N[i], prox[q]) : -9.0;
                if (sc > bs) { bs = sc; best = int(i); }
            }
            seeds[q] = best;
        }
        std::fill(patch.begin(), patch.end(), -1);
        std::priority_queue<HE, std::vector<HE>, std::greater<HE>> hp;
        for (int q = 0; q < 6; ++q) {
            int s0 = seeds[q]; patch[size_t(s0)] = q;
            for (int j : nb[size_t(s0)]) if (calm[size_t(j)]) hp.push({1 - dot(N[size_t(j)], prox[q]), j, q});
        }
        while (!hp.empty()) {
            auto [d, j, q] = hp.top(); hp.pop(); (void)d;
            if (patch[size_t(j)] >= 0) continue;
            patch[size_t(j)] = q;
            for (int m : nb[size_t(j)]) if (calm[size_t(m)] && patch[size_t(m)] < 0) hp.push({1 - dot(N[size_t(m)], prox[q]), m, q});
        }
        V3 sum[6];
        for (size_t i = 0; i < n; ++i) if (patch[i] >= 0) sum[patch[i]] = sum[patch[i]] + N[i];
        for (int q = 0; q < 6; ++q) { double l = norm(sum[q]) + 1e-30; prox[q] = {sum[q].x / l, sum[q].y / l, sum[q].z / l}; }
        for (int q = 0; q < 4; ++q) prox[q].x = 0;            // keep the six directions mirrored
        V3 m = 0.5 * (prox[4] + mirror(prox[5]));
        prox[4] = m; prox[5] = mirror(m);
        for (auto& p : prox) { double l = norm(p); p = {p.x / l, p.y / l, p.z / l}; }
    }
    {
        static const int swap_[6] = {0, 1, 2, 3, 5, 4};
        std::vector<int> p2 = patch;
        for (size_t i = 0; i < n; ++i)
            if (!(S.V[i].x >= 0)) { int t = p2[size_t(tw[i])]; patch[i] = t < 0 ? -1 : swap_[t]; }
    }
    std::vector<int> L(n);
    for (size_t i = 0; i < n; ++i) {
        if (calm[i] && patch[i] < 0) patch[i] = 0;
        L[i] = calm[i] ? patch[i] : 6 + comp[i];
    }
    return L;
}

// Everything the graph stages share: mesh adjacency, edge paths, scratch marks.
struct GraphBuilder {
    const Surf& S;
    Edges E;
    std::vector<std::array<int, 3>> epairs;               // (edge key index, face a, face b), prototype dict order
    std::vector<uint64_t> ekeys;
    std::vector<int> gs, gn; std::vector<double> gw;     // weighted adjacency (CSR)
    std::vector<double> dist; std::vector<int> pred, touched;
    std::vector<int> mark; int stamp = 0;
    std::vector<int> mark2; int stamp2 = 0;
    double R = 1;

    explicit GraphBuilder(const Surf& s) : S(s) {
        E = mesh_edges(S);
        const size_t nv = S.V.size();
        gs.assign(nv + 1, 0);
        for (const auto& e : E) { gs[size_t(e[0]) + 1]++; gs[size_t(e[1]) + 1]++; }
        for (size_t i = 0; i < nv; ++i) gs[i + 1] += gs[i];
        gn.resize(size_t(gs[nv])); gw.resize(gn.size());
        std::vector<int> f(gs.begin(), gs.end() - 1);
        for (const auto& e : E) {                           // ascending neighbour order, like csr
            double w = norm(S.V[size_t(e[0])] - S.V[size_t(e[1])]);
            gn[size_t(f[size_t(e[0])])] = e[1]; gw[size_t(f[size_t(e[0])]++)] = w;
        }
        for (const auto& e : E) { gn[size_t(f[size_t(e[1])])] = e[0]; gw[size_t(f[size_t(e[1])]++)] = norm(S.V[size_t(e[0])] - S.V[size_t(e[1])]); }
        for (size_t i = 0; i < nv; ++i) {
            std::vector<std::pair<int, double>> t;
            for (int k = gs[i]; k < gs[i + 1]; ++k) t.push_back({gn[size_t(k)], gw[size_t(k)]});
            std::sort(t.begin(), t.end());
            for (int k = gs[i]; k < gs[i + 1]; ++k) { gn[size_t(k)] = t[size_t(k - gs[i])].first; gw[size_t(k)] = t[size_t(k - gs[i])].second; }
        }
        // interior edges in the order the prototype's edge dict first met them
        std::unordered_map<uint64_t, int> seen; seen.reserve(S.F.size() * 2);
        for (size_t fi = 0; fi < S.F.size(); ++fi)
            for (int i = 0; i < 3; ++i) {
                uint64_t k = ekey(S.F[fi][size_t(i)], S.F[fi][size_t((i + 1) % 3)]);
                if (seen.emplace(k, int(ekeys.size())).second) ekeys.push_back(k);
            }
        for (size_t i = 0; i < ekeys.size(); ++i) {
            const auto& fs = S.ed.at(ekeys[i]);
            if (fs[1] >= 0) epairs.push_back({int(i), fs[0], fs[1]});
        }
        dist.assign(nv, kInf); pred.assign(nv, -1);
        mark.assign(nv, 0); mark2.assign(nv, 0);
        double ext = 0;
        for (int a = 0; a < 3; ++a) {
            double lo = kInf, hi = -kInf;
            for (const auto& v : S.V) { lo = std::min(lo, v[a]); hi = std::max(hi, v[a]); }
            ext = std::max(ext, hi - lo);
        }
        R = 0.5 * ext;
    }
    bool adjacent(int a, int b) const {
        for (int k = gs[size_t(a)]; k < gs[size_t(a) + 1]; ++k) if (gn[size_t(k)] == b) return true;
        return false;
    }
    // Dijkstra from src over edges ok(u, w) allows; nothing further than limit
    template <class Ok> void dijkstra(int src, double limit, Ok ok) {
        for (int v : touched) { dist[size_t(v)] = kInf; pred[size_t(v)] = -1; }
        touched.clear();
        using QE = std::pair<double, int>;
        std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
        dist[size_t(src)] = 0; touched.push_back(src); pq.push({0.0, src});
        while (!pq.empty()) {
            auto [d, u] = pq.top(); pq.pop();
            if (d > dist[size_t(u)]) continue;
            for (int k = gs[size_t(u)]; k < gs[size_t(u) + 1]; ++k) {
                int w = gn[size_t(k)];
                double nd = d + gw[size_t(k)];
                if (nd > limit || nd >= dist[size_t(w)] || !ok(u, w)) continue;
                if (dist[size_t(w)] == kInf) touched.push_back(w);
                dist[size_t(w)] = nd; pred[size_t(w)] = u; pq.push({nd, w});
            }
        }
    }
    std::vector<int> path_to(int src, int t) const {
        std::vector<int> p{t};
        while (p.back() != src && pred[size_t(p.back())] >= 0) p.push_back(pred[size_t(p.back())]);
        std::reverse(p.begin(), p.end());
        return p;
    }

    // ---- label maps ------------------------------------------------------------------
    // layout.face_labels: majority label per face; every label one connected piece, crumbs join a neighbour
    std::vector<int> face_labels(const std::vector<int>& L, int& nreg, int minfaces = 150) const {
        const size_t nf = S.F.size();
        std::vector<int> fl(nf);
        for (size_t f = 0; f < nf; ++f) {
            const auto& t = S.F[f];
            int a = L[size_t(t[0])], b = L[size_t(t[1])], c = L[size_t(t[2])];
            int pk = 0; double bk = kInf;
            for (int k = 0; k < 3; ++k) {          // a face and its mirror image pick the same corner
                const V3& p = S.V[size_t(t[size_t(k)])];
                double key = p.y * 1e3 + p.z + std::fabs(p.x) * 1e-3;
                if (key < bk) { bk = key; pk = k; }
            }
            fl[f] = b == c ? b : ((a == b || a == c) ? a : L[size_t(t[size_t(pk)])]);
        }
        std::vector<int> comp; int nc = 0;
        auto fcomps = [&]() {
            std::vector<int> par(nf); std::iota(par.begin(), par.end(), 0);
            auto find = [&](int x) {
                while (par[size_t(x)] != x) { par[size_t(x)] = par[size_t(par[size_t(x)])]; x = par[size_t(x)]; }
                return x;
            };
            for (const auto& p : epairs) {
                if (fl[size_t(p[1])] != fl[size_t(p[2])]) continue;
                int a = find(p[1]), b = find(p[2]);
                if (a != b) par[size_t(std::max(a, b))] = std::min(a, b);
            }
            std::vector<int> lab(nf, -1); comp.assign(nf, 0); nc = 0;
            for (size_t i = 0; i < nf; ++i) {
                int r = find(int(i));
                if (lab[size_t(r)] < 0) lab[size_t(r)] = nc++;
                comp[i] = lab[size_t(r)];
            }
        };
        for (int it = 0; it < 50; ++it) {
            fcomps();
            std::vector<int> size(size_t(nc), 0);
            for (int c : comp) size[size_t(c)]++;
            bool any = false;
            for (int s : size) if (s < minfaces) { any = true; break; }
            if (!any) break;
            // each crumb takes the label it shares the most border with
            std::map<int, std::vector<int>> vote;
            for (const auto& p : epairs) {
                int x = p[1], y = p[2];
                if (fl[size_t(x)] == fl[size_t(y)]) continue;
                bool sx = size[size_t(comp[size_t(x)])] < minfaces, sy = size[size_t(comp[size_t(y)])] < minfaces;
                if (sx && !sy) vote[comp[size_t(x)]].push_back(fl[size_t(y)]);
                if (sy && !sx) vote[comp[size_t(y)]].push_back(fl[size_t(x)]);
            }
            if (vote.empty()) break;
            std::vector<int> to(size_t(nc), -1);
            for (const auto& kv : vote) to[size_t(kv.first)] = most_common(kv.second);
            for (size_t f = 0; f < nf; ++f) if (to[size_t(comp[f])] >= 0) fl[f] = to[size_t(comp[f])];
        }
        fcomps();
        nreg = nc;
        return comp;
    }

    // Big patches split into round pieces (orc, 2026-12-01). Six facing directions are
    // enough for a compact head; on the orc one "facing front" patch ran from the ear tip
    // round the eye to the jaw (9.5% of the surface, median 1.2%), and no corner pick
    // gives a shape like that equal facing sides: rows fanned 4:1 and the counts overshot
    // by 40%. Any same-label piece over cap (share of the surface) is cut into k pieces
    // grown over the surface from spread seeds (farthest-point picks, a few Lloyd rounds).
    // Mirrored: only the x >= 0 half is cut, the x < 0 half copies its twin's labels, so a
    // piece touching the middle joins its own mirror image into one.
    bool split_big(std::vector<int>& L, double cap, double max_shape) {
        const size_t n = S.V.size();
        std::vector<int> tw = S.tw;
        if (tw.size() != n) {
            tw.resize(n);
            par_for(int(n), [&](int a, int b) { for (int i = a; i < b; ++i) tw[size_t(i)] = S.tree.nearest(mirror(S.V[size_t(i)])); });
        }
        std::vector<double> va(n, 0.0);
        for (size_t f = 0; f < S.F.size(); ++f) for (int k = 0; k < 3; ++k) va[size_t(S.F[f][size_t(k)])] += S.farea[f] / 3.0;
        const double total = S.area, lim = cap * total;
        int nc = 0;
        std::vector<int> comp = components(n, E, [&](int a, int b) { return L[size_t(a)] == L[size_t(b)]; }, &nc);
        std::vector<double> carea(size_t(nc), 0.0);
        std::vector<char> neg(size_t(nc), 0);
        for (size_t i = 0; i < n; ++i) { carea[size_t(comp[i])] += va[i]; if (S.V[i].x < 0) neg[size_t(comp[i])] = 1; }
        int next = 0; for (int l : L) next = std::max(next, l + 1);
        std::vector<int> out = L;
        std::vector<char> cut(size_t(nc), 0);
        std::vector<int> owner(n, -1);                    // piece per vertex (seed index), -1 = not in the set
        std::vector<double> d(n, kInf);
        int pieces_total = 0;
        for (int c = 0; c < nc; ++c) {
            if (carea[size_t(c)] <= lim) continue;
            std::vector<int> mem; double half = 0;
            for (size_t i = 0; i < n; ++i) if (comp[i] == c && S.V[i].x >= 0) { mem.push_back(int(i)); half += va[i]; }
            if (mem.empty()) continue;                    // the x < 0 twin: copied below
            {   // Shape: (longest walk across)^2 / area: a disc ~1.3. Smiley's big patches (17-18%) are
                // round, 1.8-2.1, and lay fine whole (cutting them cost 56 -> 312 poles); every orc
                // patch over 4% scored 2.45-11.5 (the cheek L 5.6). Only big AND out-of-round ones go.
                std::vector<int> all; for (size_t i = 0; i < n; ++i) if (comp[i] == c) all.push_back(int(i));
                std::vector<char> inn(n, 0); for (int v : all) inn[size_t(v)] = 1;
                auto far_from = [&](int src, double& dmax) {
                    for (int v : all) d[size_t(v)] = kInf;
                    using QE = std::pair<double, int>;
                    std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
                    d[size_t(src)] = 0; pq.push({0.0, src}); int best = src; dmax = 0;
                    while (!pq.empty()) {
                        auto [du, u] = pq.top(); pq.pop();
                        if (du > d[size_t(u)]) continue;
                        if (du > dmax) { dmax = du; best = u; }
                        for (int e = gs[size_t(u)]; e < gs[size_t(u) + 1]; ++e) {
                            const int w = gn[size_t(e)];
                            if (!inn[size_t(w)]) continue;
                            const double nd = du + gw[size_t(e)];
                            if (nd < d[size_t(w)]) { d[size_t(w)] = nd; pq.push({nd, w}); }
                        }
                    }
                    return best;
                };
                double D = 0; int a0 = far_from(all[0], D); far_from(a0, D);
                V3 cc; for (int v : all) cc = cc + S.V[size_t(v)]; cc = (1.0 / double(all.size())) * cc;
                const double shp = D * D / carea[size_t(c)];
                if (shp < max_shape) continue;
                std::printf("[split_big] patch %.1f%% at (%+.2f %+.2f %+.2f), walk^2/area %.2f: cut\n", 100 * carea[size_t(c)] / total,
                            cc.x, cc.y, cc.z, shp);
            }
            const bool self = neg[size_t(c)] != 0;        // crosses the middle: pieces there double up
            int k = self ? int(std::ceil(half / (0.7 * lim))) : int(std::ceil(carea[size_t(c)] / lim));
            k = std::max(k, 2);
            std::vector<char> in(n, 0); for (int v : mem) in[size_t(v)] = 1;
            // multi-source Dijkstra inside the piece; owner = nearest seed
            auto grow = [&](const std::vector<int>& seeds) {
                for (int v : mem) { d[size_t(v)] = kInf; owner[size_t(v)] = -1; }
                using QE = std::pair<double, int>;
                std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
                for (size_t s = 0; s < seeds.size(); ++s) { d[size_t(seeds[s])] = 0; owner[size_t(seeds[s])] = int(s); pq.push({0.0, seeds[s]}); }
                while (!pq.empty()) {
                    auto [du, u] = pq.top(); pq.pop();
                    if (du > d[size_t(u)]) continue;
                    for (int e = gs[size_t(u)]; e < gs[size_t(u) + 1]; ++e) {
                        const int w = gn[size_t(e)];
                        if (!in[size_t(w)]) continue;
                        const double nd = du + gw[size_t(e)];
                        if (nd < d[size_t(w)]) { d[size_t(w)] = nd; owner[size_t(w)] = owner[size_t(u)]; pq.push({nd, w}); }
                    }
                }
            };
            std::vector<int> seeds = { mem[0] };
            grow(seeds);                                   // farthest from an arbitrary start = an end
            auto farthest = [&]() { int b = mem[0]; for (int v : mem) if (d[size_t(v)] < kInf && d[size_t(v)] > d[size_t(b)]) b = v; return b; };
            seeds[0] = farthest();
            for (int s = 1; s < k; ++s) { grow(seeds); seeds.push_back(farthest()); }
            for (int it = 0; it < 6; ++it) {               // Lloyd: each seed to the vertex nearest its piece's centre
                grow(seeds);
                std::vector<V3> sum(seeds.size()); std::vector<double> w(seeds.size(), 0.0);
                for (int v : mem) if (owner[size_t(v)] >= 0) { sum[size_t(owner[size_t(v)])] = sum[size_t(owner[size_t(v)])] + va[size_t(v)] * S.V[size_t(v)]; w[size_t(owner[size_t(v)])] += va[size_t(v)]; }
                std::vector<double> bd(seeds.size(), kInf);
                std::vector<int> ns = seeds;
                for (int v : mem) {
                    const int o = owner[size_t(v)]; if (o < 0 || w[size_t(o)] <= 0) continue;
                    const double dd = norm(S.V[size_t(v)] - (1.0 / w[size_t(o)]) * sum[size_t(o)]);
                    if (dd < bd[size_t(o)]) { bd[size_t(o)] = dd; ns[size_t(o)] = v; }
                }
                seeds = ns;
            }
            grow(seeds);
            for (int v : mem) out[size_t(v)] = next + std::max(owner[size_t(v)], 0);
            next += k; pieces_total += k; cut[size_t(c)] = 1;
        }
        if (!pieces_total) return false;
        for (size_t i = 0; i < n; ++i)
            if (S.V[i].x < 0 && cut[size_t(comp[size_t(tw[i])])]) out[i] = out[size_t(tw[i])];
        int ncut = 0; for (char c : cut) ncut += c;
        std::printf("[split_big] %d patch(es) over %.1f%% of the surface and out of round cut into %d pieces (per half)\n", ncut, 100 * cap, pieces_total);
        L.swap(out);
        return true;
    }

    // Layout.__init__: arcs = the borders between regions, walked node to node
    void init_arcs(Layout& C, const std::vector<int>& reg) {
        std::vector<uint64_t> bedge;
        for (const auto& kv : S.ed)
            if (kv.second[1] >= 0 && reg[size_t(kv.second[0])] != reg[size_t(kv.second[1])]) bedge.push_back(kv.first);
        std::sort(bedge.begin(), bedge.end());
        std::unordered_map<int, std::vector<int>> vb;
        for (uint64_t k : bedge) { int u = int(k >> 32), v = int(uint32_t(k)); vb[u].push_back(v); vb[v].push_back(u); }
        std::vector<int> nodes;
        for (auto& kv : vb) { std::sort(kv.second.begin(), kv.second.end()); if (kv.second.size() != 2) nodes.push_back(kv.first); }
        std::sort(nodes.begin(), nodes.end());
        std::unordered_set<int> isnode(nodes.begin(), nodes.end());
        std::unordered_set<uint64_t> used;
        auto walk = [&](int u, int v) {
            std::vector<int> path{u, v}; used.insert(ekey(u, v));
            while (!isnode.count(path.back())) {
                int nx = -1;
                for (int x : vb[path.back()]) if (!used.count(ekey(x, path.back()))) { nx = x; break; }
                if (nx < 0) break;
                used.insert(ekey(nx, path.back())); path.push_back(nx);
            }
            return path;
        };
        C.arcs.clear();
        for (int u : nodes)
            for (int v : vb[u])
                if (!used.count(ekey(u, v))) { Arc a; a.path = walk(u, v); C.arcs.push_back(a); }
        for (uint64_t k : bedge) {
            if (used.count(k)) continue;
            // closed loop: put a node on it (highest point, x >= 0 side; on the mirror line if it crosses)
            std::vector<int> loop = walk(int(k >> 32), int(uint32_t(k)));
            loop.pop_back();
            const double el = 0.012;
            double xmin = kInf;
            for (int v : loop) xmin = std::min(xmin, std::fabs(S.V[size_t(v)].x));
            size_t kk = 0;
            if (xmin < el) {
                double by = -kInf;
                for (size_t i = 0; i < loop.size(); ++i)
                    if (std::fabs(S.V[size_t(loop[i])].x) < el && S.V[size_t(loop[i])].y > by) { by = S.V[size_t(loop[i])].y; kk = i; }
            } else {
                for (size_t i = 1; i < loop.size(); ++i) {
                    const V3 &a = S.V[size_t(loop[i])], &b = S.V[size_t(loop[kk])];
                    if (a.y > b.y || (a.y == b.y && a.x > b.x)) kk = i;
                }
            }
            std::rotate(loop.begin(), loop.begin() + long(kk), loop.end());
            loop.push_back(loop[0]);
            Arc a; a.path = loop; C.arcs.push_back(a);
        }
        C.refresh();
        rv_gen = -1;                                   // a fresh Layout: its gen numbers start over
    }

    // per region: its vertices, cached for one refresh
    std::vector<std::vector<int>> rv; int rv_gen = -1;
    const std::vector<int>& rverts(const Layout& C, int r) {
        if (rv_gen != C.gen) {
            rv.assign(size_t(C.nreg), {});
            for (size_t f = 0; f < S.F.size(); ++f)
                for (int v : S.F[f]) rv[size_t(C.reg[f])].push_back(v);
            for (auto& l : rv) { std::sort(l.begin(), l.end()); l.erase(std::unique(l.begin(), l.end()), l.end()); }
            rv_gen = C.gen;
        }
        return rv[size_t(r)];
    }
    // most common label among a region's vertices (lowest vertex first on ties)
    int region_label(Layout& C, const std::vector<int>& L, int r) {
        std::vector<int> vals;
        for (int v : rverts(C, r)) vals.push_back(L[size_t(v)]);
        return most_common(vals);
    }

    // layout.close_short_arcs
    int close_short_arcs(std::vector<int>& L, const std::vector<int>& reg, double tol) {
        Layout C(S); init_arcs(C, reg);
        int n = 0;
        for (const auto& a : C.arcs) {
            const auto& p = a.path;
            if (a.len > tol || p.front() == p.back()) continue;
            std::set<int> third[2];
            for (int e = 0; e < 2; ++e) {
                int end = e == 0 ? p.front() : p.back();
                for (int i = S.vf_start[size_t(end)]; i < S.vf_start[size_t(end) + 1]; ++i) {
                    int r = C.reg[size_t(S.vf[size_t(i)])];
                    if (r != a.regs[0] && r != a.regs[1]) third[e].insert(r);
                }
            }
            std::vector<int> common;
            for (int r : third[0]) if (third[1].count(r)) common.push_back(r);
            if (common.size() != 1) continue;
            int lab = region_label(C, L, common[0]);
            V3 mid;
            for (int v : p) mid = mid + S.V[size_t(v)];
            mid = mid * (1.0 / double(p.size()));
            double rad = 0.5 * a.len + 0.6 * tol;
            for (size_t i = 0; i < S.V.size(); ++i) if (norm(S.V[i] - mid) < rad) L[i] = lab;
            n++;
        }
        return n;
    }

    // layout.merge_landmark_islands
    int merge_landmark_islands(std::vector<int>& L, const std::vector<std::vector<V3>>& lines) const {
        int n = 0;
        for (const auto& P : lines) {
            std::vector<int> vals;
            for (const auto& q : P) vals.push_back(L[size_t(S.tree.nearest(q))]);
            int lab = most_common(vals);
            if (lab < 6) continue;
            std::set<int> labs;
            for (const auto& e : E) {
                bool a = L[size_t(e[0])] == lab, b = L[size_t(e[1])] == lab;
                if (a != b) labs.insert(a ? L[size_t(e[1])] : L[size_t(e[0])]);
            }
            if (labs.size() == 1 && *labs.begin() >= 6) {
                int to = *labs.begin();
                for (auto& l : L) if (l == lab) l = to;
                n++;
            }
        }
        return n;
    }

    // layout.min_width: no feature island thinner than 2r
    int min_width(std::vector<int>& L, double r) const {
        const size_t n = S.V.size();
        std::vector<char> gone(n, 0);
        std::set<int> labs;
        for (int l : L) if (l >= 6) labs.insert(l);
        for (int lab : labs) {
            std::vector<int> in, out;
            for (size_t i = 0; i < n; ++i) (L[i] == lab ? in : out).push_back(int(i));
            if (in.empty() || out.empty()) continue;
            std::vector<V3> po(out.size()); for (size_t i = 0; i < out.size(); ++i) po[i] = S.V[size_t(out[i])];
            KdTree to; to.build(po.data(), int(po.size()));
            std::vector<V3> core;
            for (int v : in) { double d; to.nearest(S.V[size_t(v)], &d); if (d >= r) core.push_back(S.V[size_t(v)]); }
            if (core.empty()) { for (int v : in) gone[size_t(v)] = 1; continue; }
            KdTree tc; tc.build(core.data(), int(core.size()));
            for (int v : in) { double d; tc.nearest(S.V[size_t(v)], &d); if (!(d <= 1.05 * r)) gone[size_t(v)] = 1; }
        }
        const bool mirrored = !S.tw.empty();
        if (mirrored) { std::vector<char> g2 = gone; for (size_t i = 0; i < n; ++i) if (g2[size_t(S.tw[i])]) gone[i] = 1; }
        std::vector<int> calm;
        int ng = 0;
        for (size_t i = 0; i < n; ++i) { if (L[i] < 6 && !gone[i]) calm.push_back(int(i)); ng += gone[i]; }
        if (ng && !calm.empty()) {
            std::vector<V3> pc(calm.size()); for (size_t i = 0; i < calm.size(); ++i) pc[i] = S.V[size_t(calm[i])];
            KdTree tc; tc.build(pc.data(), int(pc.size()));
            std::vector<int> L0 = L;
            for (size_t i = 0; i < n; ++i) if (gone[i]) L[i] = L0[size_t(calm[size_t(tc.nearest(S.V[i]))])];
            if (mirrored) {                                // the left half copies the right half's answer
                static const int swap_[6] = {0, 1, 2, 3, 5, 4};
                std::vector<int> L1 = L;
                for (size_t i = 0; i < n; ++i)
                    if (gone[i] && S.V[i].x < -1e-9) L[i] = swap_[L1[size_t(S.tw[i])]];
            }
        }
        return ng;
    }

    // layout.enclose: an island mostly wrapped by another feature island gets wrapped completely
    int enclose(std::vector<int>& L, const std::vector<int>& reg, double collar, double share = 0.6) {
        Layout C(S); init_arcs(C, reg);
        std::vector<int> L0 = L, lab_of(size_t(C.nreg));
        for (int r = 0; r < C.nreg; ++r) lab_of[size_t(r)] = region_label(C, L0, r);
        std::vector<std::vector<std::pair<int, double>>> per(size_t(C.nreg));   // insertion order
        auto add = [&](int r, int o, double l) {
            for (auto& q : per[size_t(r)]) if (q.first == o) { q.second += l; return; }
            per[size_t(r)].push_back({o, l});
        };
        for (const auto& a : C.arcs) { add(a.regs[0], a.regs[1], a.len); add(a.regs[1], a.regs[0], a.len); }
        int n = 0;
        for (int r = 0; r < C.nreg; ++r) {
            if (lab_of[size_t(r)] < 6 || per[size_t(r)].size() < 2) continue;
            double tot = 0; int b = -1; double lb = -kInf;
            for (const auto& q : per[size_t(r)]) { tot += q.second; if (q.second > lb) { lb = q.second; b = q.first; } }
            if (lab_of[size_t(b)] < 6 || lb < share * tot) continue;
            std::vector<V3> pts;
            for (const auto& a : C.arcs) {
                bool hasr = a.regs[0] == r || a.regs[1] == r, hasb = a.regs[0] == b || a.regs[1] == b;
                if (hasr && !hasb) for (int v : a.path) pts.push_back(S.V[size_t(v)]);
            }
            if (pts.empty()) continue;
            KdTree tp; tp.build(pts.data(), int(pts.size()));
            ++stamp;
            for (int v : rverts(C, r)) mark[size_t(v)] = stamp;
            for (size_t i = 0; i < S.V.size(); ++i) {
                double d; tp.nearest(S.V[i], &d);
                if (d < collar && mark[i] != stamp) L[i] = lab_of[size_t(b)];
            }
            n++;
        }
        return n;
    }

    // ---- editing the graph -------------------------------------------------------------
    std::vector<std::vector<int>> region_border_verts(const Layout& C, int r) const {
        std::vector<std::vector<int>> out;
        for (const auto& loop : C.loops[size_t(r)]) {
            std::vector<int> vs;
            for (int i : loop) { const auto& p = C.arcs[size_t(C.sec[size_t(i)].out_a)].path; vs.insert(vs.end(), p.begin(), p.end()); }
            std::sort(vs.begin(), vs.end()); vs.erase(std::unique(vs.begin(), vs.end()), vs.end());
            out.push_back(vs);
        }
        return out;
    }
    static bool has(const std::vector<int>& sorted, int v) { return std::binary_search(sorted.begin(), sorted.end(), v); }
    bool is_node(const Layout& C, int v) const { return has(C.nodes, v); }

    // shortest edge path from src through region r's inside to the nearest of targets (sorted)
    std::vector<int> path_in_region(Layout& C, int r, int src, const std::vector<int>& tg) {
        ++stamp;
        for (int v : rverts(C, r)) if (!C.onarc[size_t(v)]) mark[size_t(v)] = stamp;
        mark[size_t(src)] = stamp;
        for (int t : tg) mark[size_t(t)] = stamp;
        ++stamp2;
        for (int t : tg) mark2[size_t(t)] = stamp2;
        mark2[size_t(src)] = stamp2;
        const int st = stamp, st2 = stamp2;
        dijkstra(src, kInf, [&](int u, int w) {
            if (mark[size_t(w)] != st) return false;
            if (mark2[size_t(u)] == st2 && mark2[size_t(w)] == st2) {
                // no travelling along the border; a single inside edge from border to border is fine
                uint64_t k = ekey(u, w);
                if (C.aedge.count(k)) return false;
                const auto& fs = S.ed.at(k);
                if (C.reg[size_t(fs[0])] != r || (fs[1] >= 0 && C.reg[size_t(fs[1])] != r)) return false;
            }
            return true;
        });
        int t = -1; double bd = kInf;
        for (int q : tg) if (dist[size_t(q)] < bd) { bd = dist[size_t(q)]; t = q; }
        if (t < 0) return {};
        return path_to(src, t);
    }
    bool flat_here(const Layout& C, int v, int r, double flat = 130.0) const {
        auto it = C.node_sec.find(v);
        if (it == C.node_sec.end()) return false;
        for (int j : it->second) if (C.sec[size_t(j)].reg == r && C.sec[size_t(j)].ang >= flat) return true;
        return false;
    }
    std::vector<int> node_set_now(const Layout& C) const {
        std::vector<int> ns;
        for (const auto& a : C.arcs) { ns.push_back(a.path.front()); ns.push_back(a.path.back()); }
        std::sort(ns.begin(), ns.end()); ns.erase(std::unique(ns.begin(), ns.end()), ns.end());
        return ns;
    }

    bool add_cut(Layout& C, int r, int src, const std::vector<int>& targets, double snap = 0.0) {
        std::vector<int> path = path_in_region(C, r, src, targets);
        if (path.size() < 2) return false;
        int end = path.back();
        if (snap > 0 && !is_node(C, end)) {    // land on a node close by, if the region runs straight past it
            int best = -1; double bd = kInf;
            for (int v : C.nodes) {
                if (!has(targets, v) || v == src) continue;
                double d = norm(S.V[size_t(v)] - S.V[size_t(end)]);
                if (d < snap && flat_here(C, v, r) && d < bd) { bd = d; best = v; }
            }
            if (best >= 0) {
                std::vector<int> p2 = path_in_region(C, r, src, {best});
                if (p2.size() >= 2) { path = p2; end = best; }
            }
        } else if (is_node(C, end) && !flat_here(C, end, r)) return false;
        for (size_t k = 0; k + 1 < path.size(); ++k) if (C.aedge.count(ekey(path[k], path[k + 1]))) return false;
        for (int v : {src, end}) if (!is_node(C, v)) C.split_arc_at(v);
        { Arc a; a.path = path; C.arcs.push_back(a); }
        if (!S.tw.empty()) {                       // the same cut on the other side, vert for vert
            std::vector<int> mp; for (int v : path) mp.push_back(S.tw[size_t(v)]);
            std::set<int> sp(path.begin(), path.end()), sm(mp.begin(), mp.end());
            std::set<int> pin(path.begin() + 1, path.end() - 1), min_(mp.begin() + 1, mp.end() - 1);
            bool overlap = false;
            for (int v : min_) if (sp.count(v)) overlap = true;
            for (int v : sm) if (pin.count(v)) overlap = true;
            if (!overlap && !C.aedge.count(ekey(mp[0], mp[1])) && sm != sp) {
                std::vector<int> now = node_set_now(C);
                for (int v : {mp.front(), mp.back()}) if (!has(now, v)) C.split_arc_at(v);
                Arc a; a.path = mp; C.arcs.push_back(a);
            }
        }
        C.refresh();
        return true;
    }

    // layout.outline_corners: a node where a border bends sharply
    int outline_corners(Layout& C, double win = 0.05, double sharp = 55.0) {
        int n = 0; const bool sym = !S.tw.empty();
        const size_t na = C.arcs.size();
        for (size_t ai = 0; ai < na; ++ai) {
            const std::vector<V3> P = C.arcs[ai].P;            // shape from the last refresh
            const std::vector<int> p = C.arcs[ai].path;         // path as it is now (may be cut short)
            std::vector<double> d = cumlen(P);
            if (d.back() < 4 * win) continue;
            std::vector<double> ang(P.size(), 0.0);
            for (size_t k = 0; k < P.size(); ++k) {
                if (d[k] < win || d.back() - d[k] < win) continue;
                size_t i0 = size_t(std::lower_bound(d.begin(), d.end(), d[k] - win) - d.begin());
                size_t i1 = std::min(P.size() - 1, size_t(std::lower_bound(d.begin(), d.end(), d[k] + win) - d.begin()));
                V3 t0 = P[k] - P[i0], t1 = P[i1] - P[k];
                double c = dot(t0, t1) / (norm(t0) * norm(t1) + 1e-30);
                ang[k] = std::acos(std::min(1.0, std::max(-1.0, c))) * 180.0 / kPi;
            }
            std::vector<size_t> picks;
            for (;;) {
                size_t k = size_t(std::max_element(ang.begin(), ang.end()) - ang.begin());
                if (ang[k] < sharp) break;
                picks.push_back(k);
                double dk = d[k];
                for (size_t q = 0; q < ang.size(); ++q) if (std::fabs(d[q] - dk) < 2 * win) ang[q] = 0;
            }
            for (size_t k : picks) {
                if (k >= p.size()) continue;
                if (sym && std::fabs(S.V[size_t(p[k])].x) < 0.03) {   // a bend next to the mirror line belongs on it
                    long q = -1; double bx = kInf;
                    for (size_t qq = 1; qq + 1 < p.size() && qq < d.size(); ++qq)
                        if (std::fabs(d[qq] - d[k]) < 0.05 && std::fabs(S.V[size_t(p[qq])].x) < bx) { bx = std::fabs(S.V[size_t(p[qq])].x); q = long(qq); }
                    if (q >= 0 && bx < 1e-6) k = size_t(q);
                }
                if (sym && S.V[size_t(p[k])].x < -1e-6) continue;
                C.split_arc_at(p[k]); n++;
                if (sym && S.tw[size_t(p[k])] != p[k]) { C.split_arc_at(S.tw[size_t(p[k])]); n++; }
            }
        }
        if (n) C.refresh();
        return n;
    }

    // layout.add_line: a landmark line becomes an arc, each end carried on to the nearest border
    int add_line(Layout& C, const std::vector<V3>& P, double snap = 0.08) {
        const bool sym = !S.tw.empty();
        std::vector<int> ids;
        for (const auto& q : P) { int v = S.tree.nearest(q); if (ids.empty() || v != ids.back()) ids.push_back(v); }
        // nearest-vertex ids can repeat non-consecutively; the prototype only drops consecutive repeats
        auto hop = [&](int a, int b) -> std::vector<int> {
            if (adjacent(a, b)) return {a, b};
            dijkstra(a, 0.2, [](int, int) { return true; });
            std::vector<int> p = path_to(a, b);
            if (p.front() == a) return p;
            return {a, b};
        };
        std::vector<int> chain{ids[0]};
        for (size_t k = 1; k < ids.size(); ++k) { auto h = hop(chain.back(), ids[k]); chain.insert(chain.end(), h.begin() + 1, h.end()); }
        {
            std::unordered_map<int, size_t> seen; std::vector<int> out;
            for (int v : chain) {                       // drop any loop the snapping made
                auto it = seen.find(v);
                if (it != seen.end()) {
                    out.resize(it->second + 1); seen.clear();
                    for (size_t k = 0; k < out.size(); ++k) seen[out[k]] = k;
                } else { seen[v] = out.size(); out.push_back(v); }
            }
            chain = out;
        }
        auto X = [&](int v) { return S.V[size_t(v)].x; };
        double xmin = kInf, xmax = -kInf, xsum = 0;
        for (int v : chain) { xmin = std::min(xmin, X(v)); xmax = std::max(xmax, X(v)); xsum += X(v); }
        const bool cross = sym && xmin < -0.02 && xmax > 0.02;
        if (sym && !cross && xsum / double(chain.size()) < 0) return 0;       // the right-hand twin gets mirrored
        if (cross) {                                    // keep the x > 0 part, start it on the mirror line
            if (X(chain.front()) > X(chain.back())) std::reverse(chain.begin(), chain.end());
            size_t k0 = 0;
            for (size_t k = 0; k < chain.size(); ++k) if (X(chain[k]) <= 1e-9) k0 = k;
            std::vector<int> half(chain.begin() + long(k0), chain.end());
            if (std::fabs(X(half[0])) > 1e-9) {
                int a0 = -1; double bd = kInf;
                for (size_t i = 0; i < S.V.size(); ++i)
                    if (std::fabs(S.V[i].x) < 1e-9) { double d = norm(S.V[i] - S.V[size_t(half[0])]); if (d < bd) { bd = d; a0 = int(i); } }
                if (a0 >= 0) { auto h = hop(a0, half[0]); h.pop_back(); half.insert(half.begin(), h.begin(), h.end()); }
            }
            std::vector<int> h2{half[0]};
            for (size_t k = 1; k < half.size(); ++k) if (X(half[k]) > 1e-9) h2.push_back(half[k]);
            chain = h2;
        }
        // keep the longest run that stays off existing borders
        std::vector<int> bestrun, cur;
        auto close_run = [&]() { if (cur.size() > bestrun.size()) bestrun = cur; cur.clear(); };
        for (size_t k = 0; k < chain.size(); ++k) {
            int v = chain[k];
            if (C.onarc[size_t(v)] && !(cross && k == 0)) close_run();
            else cur.push_back(v);
        }
        close_run();
        chain = bestrun;
        if (chain.size() < 4) return 0;
        const int r = C.reg[size_t(S.vf[size_t(S.vf_start[size_t(chain[chain.size() / 2])])])];
        std::vector<int> border;
        for (const auto& b : region_border_verts(C, r)) border.insert(border.end(), b.begin(), b.end());
        std::sort(border.begin(), border.end()); border.erase(std::unique(border.begin(), border.end()), border.end());
        auto extend = [&](int end, const std::vector<int>& block) {
            std::vector<char> keep = C.onarc;
            for (int v : block) C.onarc[size_t(v)] = 1;
            C.onarc[size_t(end)] = 0;
            std::vector<int> p = path_in_region(C, r, end, border);
            if (!p.empty() && !is_node(C, p.back())) {
                int best = -1; double bd = kInf;
                for (int v : C.nodes) {
                    if (!has(border, v)) continue;
                    double d = norm(S.V[size_t(v)] - S.V[size_t(p.back())]);
                    if (d < snap && flat_here(C, v, r) && d < bd) { bd = d; best = v; }
                }
                if (best >= 0) { auto p2 = path_in_region(C, r, end, {best}); if (!p2.empty()) p = p2; }
            }
            C.onarc = keep;
            return p;
        };
        std::vector<int> tail = extend(chain.back(), chain);
        if (tail.empty()) return 0;
        std::vector<int> full = chain; full.insert(full.end(), tail.begin() + 1, tail.end());
        if (cross) {
            std::vector<int> m;
            for (auto it = full.rbegin(); it != full.rend(); ++it) m.push_back(S.tw[size_t(*it)]);
            m.pop_back(); m.insert(m.end(), full.begin(), full.end()); full = m;
        } else {
            std::vector<int> head = extend(chain.front(), full);
            if (head.empty()) return 0;
            std::reverse(head.begin(), head.end()); head.pop_back();
            head.insert(head.end(), full.begin(), full.end()); full = head;
        }
        { std::set<int> u(full.begin(), full.end()); if (u.size() != full.size()) return 0; }
        std::vector<std::vector<int>> paths{full};
        if (sym && !cross) { std::vector<int> m; for (int v : full) m.push_back(S.tw[size_t(v)]); paths.push_back(m); }
        for (const auto& p : paths) {
            for (int v : {p.front(), p.back()}) { auto now = node_set_now(C); if (!has(now, v)) C.split_arc_at(v); }
            Arc a; a.path = p; a.landmark = true; C.arcs.push_back(a);
        }
        C.refresh();
        return int(paths.size());
    }

    // layout.cut_holes: a ring region gets four cuts per hole, along the hole's main axes
    int cut_holes(Layout& C, double snap = 0.1) {
        int ncut = 0;
        std::vector<std::pair<int, std::vector<int>>> jobs;
        for (int r = 0; r < C.nreg; ++r) {
            const auto& lp = C.loops[size_t(r)];
            if (lp.size() < 2) continue;
            auto bv = region_border_verts(C, r);
            std::vector<double> lens;
            for (const auto& loop : lp) { double s = 0; for (int i : loop) s += C.arcs[size_t(C.sec[size_t(i)].out_a)].len; lens.push_back(s); }
            double lmax = *std::max_element(lens.begin(), lens.end());
            for (size_t li = 0; li < bv.size(); ++li) {
                if (lens[li] == lmax) continue;
                const auto& pts = bv[li];
                V3 mean;
                for (int v : pts) mean = mean + S.V[size_t(v)];
                mean = mean * (1.0 / double(pts.size()));
                double Cv[9] = {0};
                for (int v : pts) { V3 x = S.V[size_t(v)] - mean; for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b) Cv[3 * a + b] += x[a] * x[b]; }
                double w[3], Q[9]; eig_sym3(Cv, w, Q);
                int ord[3] = {0, 1, 2};
                std::sort(ord, ord + 3, [&](int a, int b) { return w[a] > w[b]; });
                std::vector<int> other;
                for (size_t q = 0; q < bv.size(); ++q) if (q != li) other.insert(other.end(), bv[q].begin(), bv[q].end());
                std::sort(other.begin(), other.end()); other.erase(std::unique(other.begin(), other.end()), other.end());
                std::vector<int> onloop;
                for (int q : C.nodes) if (has(pts, q)) onloop.push_back(q);
                for (int ax = 0; ax < 2; ++ax) {
                    // the prototype's SVD sign is arbitrary; fix it so the order of the four cuts is stable
                    V3 d{Q[ord[ax]], Q[3 + ord[ax]], Q[6 + ord[ax]]};
                    int big = 0; for (int a = 1; a < 3; ++a) if (std::fabs(d[a]) > std::fabs(d[big])) big = a;
                    if (d[big] < 0) d = d * -1.0;
                    for (int sg = 0; sg < 2; ++sg) {
                        V3 dd = sg ? d * -1.0 : d;
                        int v = -1; double bp = -kInf;
                        for (int q : pts) { double s = dot(S.V[size_t(q)] - mean, dd); if (s > bp) { bp = s; v = q; } }
                        int nv_ = -1; double bd = kInf;               // a bend node close by is the better corner
                        for (int q : onloop) { double dq = norm(S.V[size_t(q)] - S.V[size_t(v)]); if (dq < 0.1 * lens[li] && dq < bd) { bd = dq; nv_ = q; } }
                        if (nv_ >= 0) v = nv_;
                        bool dup = false; for (const auto& j : jobs) if (j.first == v) dup = true;
                        if (!dup) jobs.push_back({v, other});
                    }
                }
            }
        }
        for (const auto& job : jobs) {
            int v = job.first;
            if (!S.tw.empty() && S.V[size_t(v)].x < -1e-6) continue;          // its twin's cut gets mirrored
            std::set<int> rs;
            for (int i = S.vf_start[size_t(v)]; i < S.vf_start[size_t(v) + 1]; ++i) rs.insert(C.reg[size_t(S.vf[size_t(i)])]);
            for (int r2 : rs) {
                auto bvs = region_border_verts(C, r2);
                std::vector<int> all;
                for (const auto& b : bvs) all.insert(all.end(), b.begin(), b.end());
                std::sort(all.begin(), all.end()); all.erase(std::unique(all.begin(), all.end()), all.end());
                std::vector<int> t2;
                for (int q : job.second) if (q != v && has(all, q)) t2.push_back(q);
                if (t2.empty()) continue;
                if (add_cut(C, r2, v, t2, snap)) ncut++;
                break;
            }
        }
        return ncut;
    }

    // layout.cross_cuts: carry a border straight across a narrow region (a band, a neck)
    int cross_cuts(Layout& C, double width, double flat = 130.0, double ratio = 2.2, double snap = 0.08, int maxcuts = 60, double min_area = 1.5) {
        int ncut = 0;
        std::set<std::pair<int, int>> banned;
        auto first_faces = [&]() {
            std::vector<int> ff(size_t(C.nreg), -1);
            for (size_t f = 0; f < S.F.size(); ++f) if (ff[size_t(C.reg[f])] < 0) ff[size_t(C.reg[f])] = int(f);
            return ff;
        };
        for (int round = 0; round < 4 * maxcuts; ++round) {
            if (ncut >= maxcuts) break;
            std::vector<int> rkey = first_faces();       // a region's name that survives re-numbering: its first face
            bool have = false; double bdt = kInf; int bv = -1, br = -1, bt = -1;
            std::set<std::pair<int, int>> tried;
            for (size_t i = 0; i < C.sec.size(); ++i) {
                const Sector& sc = C.sec[i];
                int v = sc.node, r = sc.reg;
                if (sc.ang < flat || tried.count({v, r}) || banned.count({v, rkey[size_t(r)]})) continue;
                if (!S.tw.empty() && S.V[size_t(v)].x < -1e-6) continue;
                if (C.node_sec.at(v).size() < 3 && sc.ang < 215) continue;
                tried.insert({v, r});
                ++stamp;
                for (int q : rverts(C, r)) if (!C.onarc[size_t(q)]) mark[size_t(q)] = stamp;
                mark[size_t(v)] = stamp;
                const int st = stamp;
                dijkstra(v, width, [&](int, int w) { return mark[size_t(w)] == st; });
                std::vector<std::pair<double, int>> cand;
                // the border as walked, per loop
                for (const auto& loop : C.loops[size_t(r)]) {
                    std::vector<int> vs;
                    for (int si : loop) {
                        const Sector& s2 = C.sec[size_t(si)];
                        const auto& p = C.arcs[size_t(s2.out_a)].path;
                        if (s2.out_e == 0) vs.insert(vs.end(), p.begin(), p.end() - 1);
                        else vs.insert(vs.end(), p.rbegin(), p.rend() - 1);
                    }
                    const size_t m = vs.size();
                    std::vector<double> pos(m, 0.0); double tot = 0;
                    for (size_t q = 0; q < m; ++q) {
                        double seg = norm(S.V[size_t(vs[(q + 1) % m])] - S.V[size_t(vs[q])]);
                        pos[q] = tot; tot += seg;
                    }
                    std::vector<size_t> mine;
                    for (size_t q = 0; q < m; ++q) if (vs[q] == v) mine.push_back(q);
                    for (size_t q = 0; q < m; ++q) {
                        int t = vs[q];
                        if (t == v) continue;
                        // t is a border vert: reached through an inside neighbour
                        double dt = kInf;
                        for (int k = gs[size_t(t)]; k < gs[size_t(t) + 1]; ++k) {
                            int nb = gn[size_t(k)];
                            if (dist[size_t(nb)] < kInf && !C.onarc[size_t(nb)]) dt = std::min(dt, dist[size_t(nb)] + gw[size_t(k)]);
                        }
                        if (!(dt <= width)) continue;
                        if (!mine.empty()) {
                            double along = kInf;
                            for (size_t k : mine) { double a = std::fabs(pos[q] - pos[k]); along = std::min(along, std::min(a, tot - a)); }
                            if (along < ratio * dt) continue;
                        }
                        cand.push_back({dt, t});
                    }
                }
                if (!cand.empty() && !S.tw.empty() && std::fabs(S.V[size_t(v)].x) < 1e-6) {   // from the mirror line, stay on it
                    std::vector<std::pair<double, int>> onax;
                    for (const auto& c : cand) if (std::fabs(S.V[size_t(c.second)].x) < 1e-6) onax.push_back(c);
                    if (!onax.empty()) cand = onax;
                }
                if (!cand.empty()) {
                    auto c = *std::min_element(cand.begin(), cand.end());
                    if (!have || c.first < bdt) { have = true; bdt = c.first; bv = v; br = r; bt = c.second; }
                    tried.erase({v, r});
                }
            }
            if (!have) break;
            int t = bt;
            {
                int best = -1; double bd = kInf;
                for (int q : C.nodes) {
                    if (q == bv) continue;
                    double d = norm(S.V[size_t(q)] - S.V[size_t(bt)]);
                    if (d < snap && flat_here(C, q, br) && d < bd) { bd = d; best = q; }
                }
                if (best >= 0) t = best;
            }
            banned.insert({bv, rkey[size_t(br)]});
            std::vector<Arc> keep = C.arcs;
            const size_t nkeep = keep.size();
            if (is_node(C, t) && !flat_here(C, t, br)) continue;      // lands on a corner
            if (add_cut(C, br, bv, {t})) {
                std::vector<double> ra = C.region_area();
                double mn = kInf;
                for (size_t a = nkeep; a < C.arcs.size(); ++a) for (int q : C.arcs[a].regs) mn = std::min(mn, ra[size_t(q)]);
                if (mn < min_area * bdt * bdt) {          // would chop off a crumb: undo
                    C.arcs.clear();
                    for (const auto& a : keep) { Arc b; b.path = a.path; b.landmark = a.landmark; C.arcs.push_back(b); }
                    C.refresh();
                } else ncut++;
            }
        }
        return ncut;
    }
};

void graph_line(const char* tag, const Layout& C) {
    double sq = 0, ls = 0;
    for (const auto& s : C.sec) sq += s.ang * s.ang;
    for (const auto& a : C.arcs) ls += a.len;
    std::printf("[gstage] %s: regions %d arcs %zu nodes %zu sectors %zu | angle sq sum %.2f | arc length sum %.6f\n",
                tag, C.nreg, C.arcs.size(), C.nodes.size(), C.sec.size(), sq, ls);
    std::fflush(stdout);
}

} // namespace

// ---- I/O ----------------------------------------------------------------------------
bool load_graph_text(const std::string& path, Graph& g, std::string& err) {
    std::ifstream f(path);
    if (!f) { err = "can't open " + path; return false; }
    std::string tag; int ver = 0;
    f >> tag >> ver;
    if (tag != "chisel-layout-graph" || ver != 1) { err = "not a layout graph v1"; return false; }
    std::string w; size_t nv = 0, nf = 0, na = 0, nl = 0;
    f >> w >> nv >> w >> nf >> w >> na;
    if (nv * 3 != g.V.size() || nf * 3 != g.F.size()) { err = "graph was made on a different mesh"; return false; }
    g.arcs.resize(na);
    for (auto& a : g.arcs) {
        int lmk = 0; size_t n = 0; f >> lmk >> n;
        a.landmark = lmk != 0; a.path.resize(n);
        for (auto& v : a.path) f >> v;
    }
    f >> w >> nl; g.lm_pts.resize(nl * 3);
    for (auto& x : g.lm_pts) f >> x;
    if (!f) { err = "graph file truncated"; return false; }
    return true;
}

bool load_obj_tris(const std::string& path, std::vector<double>& V, std::vector<int32_t>& F, std::string& err) {
    std::ifstream f(path);
    if (!f) { err = "can't open " + path; return false; }
    std::string line;
    V.clear(); F.clear();
    while (std::getline(f, line)) {
        if (line.size() > 2 && line[0] == 'v' && line[1] == ' ') {
            std::istringstream s(line.substr(2)); double x, y, z; s >> x >> y >> z;
            V.push_back(x); V.push_back(y); V.push_back(z);
        } else if (line.size() > 2 && line[0] == 'f' && line[1] == ' ') {
            std::istringstream s(line.substr(2)); std::string t; std::vector<int> ids;
            while (s >> t) ids.push_back(std::atoi(t.c_str()) - 1);
            for (size_t k = 1; k + 1 < ids.size(); ++k) { F.push_back(ids[0]); F.push_back(ids[k]); F.push_back(ids[k + 1]); }
        }
    }
    return true;
}

bool save_obj_quads(const std::string& path, const Result& r) {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    for (size_t i = 0; i + 2 < r.X.size(); i += 3) std::fprintf(f, "v %.6f %.6f %.6f\n", r.X[i], r.X[i + 1], r.X[i + 2]);
    for (size_t i = 0; i + 3 < r.Q.size(); i += 4)
        std::fprintf(f, "f %d %d %d %d\n", r.Q[i] + 1, r.Q[i + 1] + 1, r.Q[i + 2] + 1, r.Q[i + 3] + 1);
    std::fclose(f);
    return true;
}

// ---- graph building ---------------------------------------------------------------------
bool build_graph(const std::vector<double>& V, const std::vector<int32_t>& F,
                 const std::vector<std::vector<double>>& lines_in, const GraphOptions& o, Graph& out) {
    auto T0 = std::chrono::steady_clock::now();
    auto secs = [&]() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - T0).count(); };
    Graph g0; g0.V = V; g0.F = F;
    Surf S; S.init(g0);
    if (S.V.empty() || S.F.empty()) return false;
    GraphBuilder B(S);
    const double R = B.R;
    std::vector<std::vector<V3>> lines;
    for (const auto& l : lines_in) {
        std::vector<V3> P;
        for (size_t i = 0; i + 2 < l.size(); i += 3) P.push_back({l[i], l[i + 1], l[i + 2]});
        if (P.size() >= 2) lines.push_back(P);
    }
    auto stage = [&](const std::string& tag, const std::vector<int>& L, int nreg) {
        std::map<int, long long> c; for (int l : L) c[l]++;
        long long sq = 0; for (const auto& kv : c) sq += kv.second * kv.second;
        std::printf("[gstage] %s: labels %zu nreg %d | label hist sq %lld  (%.1f s)\n", tag.c_str(), c.size(), nreg, sq, secs());
        std::fflush(stdout);
        if (!o.dump_prefix.empty()) {
            FILE* f = std::fopen((o.dump_prefix + "-L-" + tag + ".txt").c_str(), "w");
            if (f) { for (int l : L) std::fprintf(f, "%d\n", l); std::fclose(f); }
        }
    };
    int kc[3];
    std::vector<int> L = islands(S, B.E, kc);
    std::printf("[gstage] kind: flat %d ridge %d valley %d  (%.1f s)\n", kc[0], kc[1], kc[2], secs());
    int nreg = 0;
    std::vector<int> reg = B.face_labels(L, nreg); stage("islands", L, nreg);
    for (int i = 0; i < 4; ++i) {
        if (!B.close_short_arcs(L, reg, o.close * R)) break;
        reg = B.face_labels(L, nreg); stage("close" + std::to_string(i), L, nreg);
    }
    if (!lines.empty()) {
        if (B.merge_landmark_islands(L, lines)) reg = B.face_labels(L, nreg);
        stage("lmmerge", L, nreg);
    }
    if (o.min_width > 0) {
        if (B.min_width(L, 0.5 * o.min_width * R)) reg = B.face_labels(L, nreg);
        stage("minwidth", L, nreg);
    }
    if (B.enclose(L, reg, o.collar * R)) reg = B.face_labels(L, nreg);
    stage("enclose", L, nreg);
    if (o.max_region > 0) {
        // Repeat: a piece touching the middle joins its mirror image and can come out at up to
        // twice the cap (orc: the back of the head and neck stayed at 5-8%).
        for (int pass = 0; pass < 3 && B.split_big(L, o.max_region, o.max_shape); ++pass) reg = B.face_labels(L, nreg);
        stage("split", L, nreg);
    }
    Layout C(S);
    B.init_arcs(C, reg); graph_line("complex", C);
    std::printf("[gstage] outline_corners %d\n", B.outline_corners(C)); graph_line("outline", C);
    if (!lines.empty()) {
        for (const auto& P : lines) {
            std::vector<double> d = cumlen(P);
            size_t n = size_t(std::ceil(d.back() / 0.002));
            for (size_t k = 0; k < n; ++k) C.lm.push_back(interp(double(k) * 0.002, d, P));
        }
        if (!S.tw.empty()) { size_t n = C.lm.size(); for (size_t k = 0; k < n; ++k) C.lm.push_back(mirror(C.lm[k])); }
        C.lm_tree.build(C.lm.data(), int(C.lm.size()));
    }
    int nl = 0;
    for (const auto& P : lines) nl += B.add_line(C, P);
    std::printf("[gstage] add_line %d\n", nl); graph_line("lines", C);
    std::printf("[gstage] cut_holes %d\n", B.cut_holes(C)); graph_line("holes", C);
    std::printf("[gstage] cross_cuts %d\n", B.cross_cuts(C, o.width * R)); graph_line("cross", C);
    std::printf("[gstage] graph built in %.1f s\n", secs()); std::fflush(stdout);
    out.V = V; out.F = F; out.arcs.clear(); out.lm_pts.clear();
    for (const auto& a : C.arcs) { Graph::Arc A; A.path.assign(a.path.begin(), a.path.end()); A.landmark = a.landmark; out.arcs.push_back(A); }
    for (const auto& q : C.lm) { out.lm_pts.push_back(q.x); out.lm_pts.push_back(q.y); out.lm_pts.push_back(q.z); }
    return true;
}

bool load_landmark_lines(const std::string& path, std::vector<std::vector<double>>& lines, std::string& err) {
    std::ifstream f(path);
    if (!f) { err = "can't open " + path; return false; }
    lines.clear(); std::vector<double> cur; std::string line;
    while (std::getline(f, line)) {
        size_t h = line.find('#'); if (h != std::string::npos) line.resize(h);
        std::istringstream s(line); std::vector<double> t; double x;
        while (s >> x) t.push_back(x);
        if (t.size() >= 3) { cur.push_back(t[0]); cur.push_back(t[1]); cur.push_back(t[2]); }
        else if (!cur.empty()) { lines.push_back(cur); cur.clear(); }
    }
    if (!cur.empty()) lines.push_back(cur);
    return true;
}

bool save_graph_text(const std::string& path, const Graph& g) {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    std::fprintf(f, "chisel-layout-graph 1\nverts %zu faces %zu\narcs %zu\n", g.V.size() / 3, g.F.size() / 3, g.arcs.size());
    for (const auto& a : g.arcs) {
        std::fprintf(f, "%d %zu", a.landmark ? 1 : 0, a.path.size());
        for (int v : a.path) std::fprintf(f, " %d", v);
        std::fprintf(f, "\n");
    }
    std::fprintf(f, "lm %zu\n", g.lm_pts.size() / 3);
    for (size_t i = 0; i + 2 < g.lm_pts.size(); i += 3) std::fprintf(f, "%.17g %.17g %.17g\n", g.lm_pts[i], g.lm_pts[i + 1], g.lm_pts[i + 2]);
    std::fclose(f);
    return true;
}

// ---- the whole pipeline ---------------------------------------------------------------
bool build(const Graph& g, const Options& o, Result& out) {
    // The row counts come from count_solver (the GPU), and corners must be given (the traced layout): the graph
    // layout's own corner pick + repair were HiGHS solves, removed with it on 2026-12-04.
    if (!o.count_solver) {
        std::printf("[layout] no count solver: the row counts need the GPU (layout_gpu.cpp)\n");
        return false;
    }
    if (!o.quad_corners && o.corners_file.empty() && o.corners.empty()) {
        std::printf("[layout] no corners given: the graph layout's corner pick went with HiGHS (trace, --quad-corners 1 or --corners FILE)\n");
        return false;
    }
    auto T0 = std::chrono::steady_clock::now();
    auto secs = [&]() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - T0).count(); };
    Surf S; S.init(g);
    yield_point();
    Layout C(S);
    yield_point();
    C.self_sym_pairs = o.self_sym_pairs; C.spoke_ratio = o.spoke_ratio; C.mis_w_fill = o.mis_w; C.len_mode = o.len_mode;
    C.count_solver = o.count_solver; C.relax_solver = o.relax_solver; C.relax_more = o.relax_more;
    const bool open = !o.pin_loops.empty();
    if (open) {
        C.pin_v.assign(S.V.size(), 0); C.pin_lid.assign(S.V.size(), -1); C.pin_idx.assign(S.V.size(), -1);
        C.pin_loops = o.pin_loops;
        C.hold = o.hold_verts;
        for (size_t li = 0; li < o.pin_loops.size(); ++li) {
            const auto& L = o.pin_loops[li];
            for (size_t i = 0; i < L.size(); ++i) {
                C.pin_e.insert(ekey(L[i], L[(i + 1) % L.size()])); C.pin_v[size_t(L[i])] = 1;
                C.pin_lid[size_t(L[i])] = int(li); C.pin_idx[size_t(L[i])] = int(i);
            }
        }
    }
    for (size_t i = 0; i + 2 < g.lm_pts.size(); i += 3) C.lm.push_back({g.lm_pts[i], g.lm_pts[i + 1], g.lm_pts[i + 2]});
    if (!C.lm.empty()) C.lm_tree.build(C.lm.data(), int(C.lm.size()));
    for (const auto& a : g.arcs) { Arc A; A.path.assign(a.path.begin(), a.path.end()); A.landmark = a.landmark; C.arcs.push_back(A); }
    auto graph_line = [&]() {
        double sq = 0, ls = 0;
        for (const auto& s : C.sec) sq += s.ang * s.ang;
        for (const auto& a : C.arcs) ls += a.len;
        int unpaired = 0;          // arcs with no mirror twin: the mirrored cell count can't be met (one is enough)
        if (!S.tw.empty()) for (int t : C.arc_twin_map()) unpaired += t < 0;
        std::printf("[graph] regions %d arcs %zu nodes %zu sectors %zu | angle sq sum %.2f | arc length sum %.6f | twin %s",
                    C.nreg, C.arcs.size(), C.nodes.size(), C.sec.size(), sq, ls, S.tw.empty() ? "no" : "yes");
        if (unpaired) std::printf(", %d arcs WITHOUT a twin", unpaired);
        std::printf("\n");
        std::fflush(stdout);
    };
    C.refresh(); graph_line();
    yield_point();
    // A patch right round a small island of mask has a hole, and one such patch stops the whole layout: cut from the
    // hole to its outline. The cuts' ends get their corners by angle, like the pinned border's.
    std::set<int> cut_nodes;
    if (open) {
        bool holed = false;
        for (const auto& l : C.loops) holed = holed || l.size() > 1;
        if (holed) {
            const std::set<int> before(C.nodes.begin(), C.nodes.end());
            GraphBuilder gb(S);
            const int nc = gb.cut_holes(C);
            for (int v : C.nodes) if (!before.count(v)) cut_nodes.insert(v);
            std::printf("[holes] %d cut(s) from islands of mask inside a patch\n", nc); graph_line();
        }
        yield_point();
    }
    const bool use_list = !o.corners_file.empty() || !o.corners.empty();   // corners listed as (vert, face)
    {
        int en = C.enough_nodes();
        std::printf("[enough_nodes] %d\n", en); graph_line();
        if (en < 0) { std::printf("[layout] a piece of the surface has no layout border (separate shell?): refused\n"); return false; }
    }
    yield_point();
    const double h = std::sqrt(S.area / o.quads), hc = std::sqrt(S.area / (o.corner_quads > 0 ? o.corner_quads : o.quads));
    {
        auto tg = C.arc_targets(hc); double s = 0;
        for (double x : tg) s += x;
        std::printf("[targets] hc %.6f sum %.4f min %.4f max %.4f\n", hc, s,
                    *std::min_element(tg.begin(), tg.end()), *std::max_element(tg.begin(), tg.end()));
    }
    yield_point();
    double tc = secs();
    {
        // quad_corners: corner = the sector's region owns one quad at the node (straight = 2, inward = 3+)
        // corners_file: listed (vert, face) pairs; the sector is a corner when its region holds the face
        int inward = 0;
        std::set<std::pair<int, int>> listed;   // (vert, region)
        if (!o.corners_file.empty()) {
            std::ifstream cf(o.corners_file);
            if (!cf) { std::printf("[layout] can't read %s\n", o.corners_file.c_str()); return false; }
            int v = 0, f = 0;
            while (cf >> v >> f) listed.insert({v, C.reg[size_t(f)]});
        }
        for (const auto& vf : o.corners) listed.insert({vf.first, C.reg[size_t(vf.second)]});
        for (auto& sc : C.sec) {
            if (open && (C.pin_v[size_t(sc.node)] || cut_nodes.count(sc.node))) {   // a node on a pinned border: a quad per 90 degrees it has
                sc.k = std::max(1, std::min(3, int(std::lround(sc.ang / 90.0))));
                continue;
            }
            if (use_list) { sc.k = listed.count({sc.node, sc.reg}) ? 1 : 2; continue; }
            std::set<int> qs;
            for (int i = S.vf_start[size_t(sc.node)]; i < S.vf_start[size_t(sc.node) + 1]; ++i) {
                int f = S.vf[size_t(i)];
                if (C.reg[size_t(f)] == sc.reg) qs.insert(f / 2);
            }
            sc.k = qs.size() == 1 ? 1 : 2;
            inward += qs.size() >= 3;
        }
        // One patch without 3-5 corners stops the whole layout (a sliver along a jagged mask edge had two): its sharpest
        // bends become corners, or its flattest corners stop being ones. Costs a pole there at most.
        if (open) {
            int fixed = 0;
            for (int r : C.loop_order) {
                const auto& ll = C.loops[size_t(r)];
                if (ll.size() != 1) continue;
                for (int nk = C.corners_of(r); nk < 3 || nk > 5; nk += nk < 3 ? 1 : -1) {
                    int pick = -1;
                    for (int i : ll[0]) {
                        const auto& sc = C.sec[size_t(i)];
                        if ((sc.k == 1) != (nk > 5)) continue;
                        if (pick < 0 || (nk > 5 ? sc.ang > C.sec[size_t(pick)].ang : sc.ang < C.sec[size_t(pick)].ang)) pick = i;
                    }
                    if (pick < 0) break;
                    C.sec[size_t(pick)].k = nk > 5 ? 2 : 1; ++fixed;
                }
            }
            if (fixed) std::printf("[quad corners] %d corner(s) moved so every patch has 3 to 5\n", fixed);
        }
        std::vector<double> ra = C.region_area(), per(size_t(C.nreg), 0.0);
        for (const auto& a : C.arcs) { per[size_t(a.regs[0])] += a.len; per[size_t(a.regs[1])] += a.len; }
        C.roundness.assign(size_t(C.nreg), 0.0); C.ngon_ok.clear();
        std::map<int, int> types;
        for (int r : C.loop_order) {
            C.roundness[size_t(r)] = 4.0 * std::sqrt(ra[size_t(r)]) / std::max(per[size_t(r)], 1e-9);
            int nk = C.corners_of(r); types[nk]++;
            if (nk == 3 || nk == 5) C.ngon_ok.insert(r);
        }
        std::printf("[quad corners] poles %d, inward corners %d, regions by corners {", C.node_poles(), inward);
        for (const auto& kv : types) std::printf(" %d: %d", kv.first, kv.second);
        std::printf(" }\n"); std::fflush(stdout);
    }
    yield_point();
    if (o.sym && o.midline_span > 0) C.break_midline_wires(h, o.midline_span);
    yield_point();
    std::printf("corner solve: %.1f s (fast)\n", secs() - tc);
    {
        std::map<int, int> val; int poles = 0;
        for (int v : C.nodes) { int s = 0; for (int i : C.node_sec.at(v)) s += C.sec[size_t(i)].k; val[s]++; poles += s != 4; }
        std::map<int, int> types; for (int r : C.loop_order) types[C.corners_of(r)]++;
        std::printf("node valences {");
        for (const auto& kv : val) std::printf(" %d: %d", kv.first, kv.second);
        std::printf(" } -> poles %d | regions by corner count {", poles);
        for (const auto& kv : types) std::printf(" %d: %d", kv.first, kv.second);
        std::printf(" }\n"); std::fflush(stdout);
    }
    yield_point();
    // size fit: rows by surface, not by outline; quad count corrected in the same loop;
    // the best round wins, not the last (the fit swings, it doesn't settle)
    const double pp = o.pair_price > 0 ? o.pair_price : -1.0;
    C.boost.assign(size_t(C.nreg), 1.0);
    double hh = h, bsc = kInf; bool have_best = false, have_res = false;
    Filled best, res; std::vector<int> best_split; std::set<int> best_banned;
    // Fallback when no round lands within 15% of the quad count: the best score anyway. It used
    // to keep the LAST round: orc 2026-12-01 kept spread 2.01 over 1.26.
    double fsc = kInf; Filled fbest; std::vector<int> f_split; std::set<int> f_banned; bool have_fb = false;
    for (int it = 0; it <= o.fit_sizes; ++it) {
        Filled r2;
        if (!fill(C, hh, o.relax, o.sym, o.area_w, pp, r2, true, o.relax_all)) break;
        res = r2; have_res = true;
        const auto& X = res.X; const auto& Q = res.Q;
        std::vector<double> qa(Q.size());
        for (size_t i = 0; i < Q.size(); ++i) qa[i] = quad_area(X, Q[i]);
        double med = median(qa), mean = 0, var = 0, lo = 0, hi = 0;
        for (double a : qa) mean += a;
        mean /= double(qa.size());
        for (double a : qa) { var += (a - mean) * (a - mean); lo += a < 0.5 * med; hi += a > 2 * med; }
        double sd = std::sqrt(var / double(qa.size()));
        lo /= double(qa.size()); hi /= double(qa.size());
        double sc = sd / mean + 2.0 * lo + 2.0 * hi;
        // Poles are priced too (100 x pole share): later rounds even sizes by adding 3/5 pairs,
        // and on the orc that was 118 -> 328 poles, clumped, for spread 0.66 -> 0.49.
        int rpoles = 0; { std::vector<int> vv = unique_valence(Q, X.size()); for (int v : vv) rpoles += v != 4; }
        sc += 100.0 * double(rpoles) / double(std::max<size_t>(Q.size(), 1));
        std::vector<double> rs(size_t(C.nreg), 0.0), rc(size_t(C.nreg), 0.0), ratio(size_t(C.nreg), 0.0);
        for (size_t i = 0; i < Q.size(); ++i) { rs[size_t(res.qpatch[i])] += qa[i]; rc[size_t(res.qpatch[i])] += 1; }
        double rmin = kInf, rmax = -kInf;
        for (int r = 0; r < C.nreg; ++r) {
            ratio[size_t(r)] = rs[size_t(r)] / std::max(rc[size_t(r)], 1.0) / med;
            rmin = std::min(rmin, ratio[size_t(r)]); rmax = std::max(rmax, ratio[size_t(r)]);
        }
        // Count miss is a price, not a gate (orc 2026-12-01: a 4% gate kept spread 0.66 over 0.49 at +6%).
        const double miss = std::fabs(double(Q.size()) / o.quads - 1.0);
        bool ok_n = miss <= 0.15;
        std::printf("size fit %d: spread %.2f, <0.5x %.1f%%, >2x %.1f%%; region cell size vs median %.2f..%.2f; %zu quads, %d poles\n",
                    it, sd / mean, 100 * lo, 100 * hi, rmin, rmax, Q.size(), rpoles);
        if (!S.tw.empty()) {
            KdTree xt; xt.build(X.data(), int(X.size()));
            std::vector<double> el; for (const auto& qq : Q) el.push_back(norm(X[size_t(qq[1])] - X[size_t(qq[0])]));
            double el_ = median(el); std::vector<double> dm(X.size());
            par_for(int(X.size()), [&](int a, int b) { for (int i = a; i < b; ++i) xt.nearest(mirror(X[size_t(i)]), &dm[size_t(i)]); });
            size_t bad = 0; for (double d : dm) bad += d > 0.1 * el_;
            if (bad) std::printf("   MIRROR: %.1f%% of points mirrored\n", 100.0 * (1.0 - double(bad) / double(X.size())));
            else std::printf("   mirror: 100%%\n");
        }
        log_quad_shape("   round", X, Q, res.qpatch, [&](int r) { return C.corners_of(r); });
        std::printf("   [%.1f s]\n", secs()); std::fflush(stdout);
        yield_point();
        if (ok_n && sc + miss < bsc) { bsc = sc + miss; best = res; have_best = true; best_split = C.split_poles; best_banned = C.banned; }
        const double fs = sc + miss;
        if (!have_best && fs < fsc) { fsc = fs; fbest = res; have_fb = true; f_split = C.split_poles; f_banned = C.banned; }
        // Later rounds fix the quad count only. The per-patch size boosts evened sizes out (spread -0.04 on the
        // regression set) but a boosted patch's rows no longer matched its neighbours' along the shared sides,
        // and relax paid for it in stretch and shear: 20 of 27 models better without them, 1 slightly worse
        // (2026-12-05, dinohead R384: biggest swirl 2.9% -> 1.3% of the quads). CHISEL_FIT_BOOST=1 brings them back.
        static const bool fit_boost = std::getenv("CHISEL_FIT_BOOST") && std::atoi(std::getenv("CHISEL_FIT_BOOST")) != 0;
        if (fit_boost) for (int r = 0; r < C.nreg; ++r) {
            double f = rc[size_t(r)] > 0 ? ratio[size_t(r)] : 1.0;
            C.boost[size_t(r)] = std::min(4.0, std::max(0.4, C.boost[size_t(r)] * std::pow(std::sqrt(f), 0.8)));
        }
        hh = hh * std::pow(std::sqrt(double(Q.size()) / o.quads), 0.7);
    }
    if (!have_res) return false;
    if (have_best) { res = best; C.split_poles = best_split; C.banned = best_banned; }
    else if (have_fb) {
        std::printf("size fit: no round within 15%% of %d quads, keeping the best score anyway\n", o.quads);
        res = fbest; C.split_poles = f_split; C.banned = f_banned;
    }
    yield_point();
    const auto& X = res.X; const auto& Q = res.Q;
    std::vector<double> qa(Q.size()); double mean = 0, var = 0, lo = 0, hi = 0;
    for (size_t i = 0; i < Q.size(); ++i) { qa[i] = quad_area(X, Q[i]); mean += qa[i]; }
    mean /= double(Q.size()); double med = median(qa);
    for (double a : qa) { var += (a - mean) * (a - mean); lo += a < 0.5 * med; hi += a > 2 * med; }
    double spread = std::sqrt(var / double(Q.size())) / mean;
    std::vector<int> val = unique_valence(Q, X.size());
    int poles = 0, p3 = 0, p5 = 0;
    for (int v : val) { poles += v != 4; p3 += v == 3; p5 += v >= 5; }
    std::printf("size fit kept: spread %.2f, <0.5x %.1f%%, >2x %.1f%%, %zu quads\n", spread, 100 * lo / double(Q.size()), 100 * hi / double(Q.size()), Q.size());
    log_quad_shape("kept", X, Q, res.qpatch, [&](int r) { return C.corners_of(r); });
    std::printf("patches with unequal facing sides (one 3/5 pair each): %zu; kept plain (no cut fits): %zu\n", C.split_poles.size(), C.banned.size());
    std::printf("total time: %.1f s\n", secs());
    std::printf("mesh: %zu quads, %zu verts, poles %d (3 edges: %d, 5+: %d)\n", Q.size(), X.size(), poles, p3, p5);
    yield_point();
    out.X.clear(); for (const auto& x : X) { out.X.push_back(x.x); out.X.push_back(x.y); out.X.push_back(x.z); }
    out.Q.clear(); for (const auto& q : Q) out.Q.insert(out.Q.end(), q.begin(), q.end());
    out.qpatch = res.qpatch; out.poles = poles; out.spread = spread;
    out.pt_vert = res.pt_vert; if (out.pt_vert.size() != out.X.size() / 3) out.pt_vert.assign(out.X.size() / 3, -1);
    {
        // Doublets: a point held by just two quads that share both its edges (a fill can leave
        // one where a turning row meets a patch side). The two quads fold over the same two
        // corners, so the point goes and they become one quad (a x c y).
        size_t ndb = 0;
        for (int round = 0; round < 8; ++round) {
            yield_point();
            const size_t nq0 = out.Q.size() / 4;
            std::vector<std::vector<int>> vq(out.X.size() / 3);
            for (size_t i = 0; i < nq0; ++i) for (int k = 0; k < 4; ++k) vq[size_t(out.Q[4 * i + size_t(k)])].push_back(int(i));
            std::vector<char> gone(nq0, 0), vgone(vq.size(), 0);
            size_t found = 0;
            for (size_t v = 0; v < vq.size(); ++v) {
                if (vq[v].size() != 2 || out.pt_vert[v] >= 0) continue;   // two quads at a pinned border point: a straight border
                int q1 = vq[v][0], q2 = vq[v][1];
                if (gone[size_t(q1)] || gone[size_t(q2)]) continue;
                auto at = [&](int q) { int k = 0; while (out.Q[4 * size_t(q) + size_t(k)] != int(v)) ++k; return k; };
                int k1 = at(q1), k2 = at(q2);
                int a = out.Q[4 * size_t(q1) + size_t((k1 + 1) % 4)], x = out.Q[4 * size_t(q1) + size_t((k1 + 2) % 4)], c = out.Q[4 * size_t(q1) + size_t((k1 + 3) % 4)];
                int c2 = out.Q[4 * size_t(q2) + size_t((k2 + 1) % 4)], y = out.Q[4 * size_t(q2) + size_t((k2 + 2) % 4)], a2 = out.Q[4 * size_t(q2) + size_t((k2 + 3) % 4)];
                if (c2 != c || a2 != a || x == y) continue;          // not a clean doublet: the checks below decide
                out.Q[4 * size_t(q1)] = a; out.Q[4 * size_t(q1) + 1] = x; out.Q[4 * size_t(q1) + 2] = c; out.Q[4 * size_t(q1) + 3] = y;
                gone[size_t(q2)] = 1; vgone[v] = 1; found++;
            }
            if (!found) break;
            ndb += found;
            std::vector<int32_t> Q2; std::vector<int32_t> qp2;
            for (size_t i = 0; i < nq0; ++i) if (!gone[i]) {
                Q2.insert(Q2.end(), out.Q.begin() + long(4 * i), out.Q.begin() + long(4 * i + 4));
                if (i < out.qpatch.size()) qp2.push_back(out.qpatch[i]);
            }
            std::vector<int> remap(vq.size(), -1); std::vector<double> X2; std::vector<int> pv2;
            for (size_t v = 0; v < vq.size(); ++v) if (!vgone[v]) {
                remap[v] = int(X2.size() / 3); X2.insert(X2.end(), out.X.begin() + long(3 * v), out.X.begin() + long(3 * v + 3));
                pv2.push_back(out.pt_vert[v]);
            }
            for (auto& i : Q2) i = remap[size_t(i)];
            out.Q.swap(Q2); out.X.swap(X2); out.pt_vert.swap(pv2); if (!qp2.empty()) out.qpatch.swap(qp2);
        }
        if (ndb) {
            std::printf("[layout] %zu doublet point(s) dissolved\n", ndb);
            std::vector<int> val(out.X.size() / 3, 0);
            std::set<uint64_t> es;
            for (size_t i = 0; i + 3 < out.Q.size(); i += 4) for (int k = 0; k < 4; ++k) es.insert(ekey(out.Q[i + size_t(k)], out.Q[i + size_t((k + 1) % 4)]));
            for (uint64_t e : es) { val[size_t(e >> 32)]++; val[size_t(uint32_t(e))]++; }
            out.poles = 0; for (int v : val) out.poles += v != 4;
        }
    }
    yield_point();
    {
        // A patch that filled wrong can leave the quads open or folded; that must never reach
        // the scene. Every edge must join exactly two quads. A quad wound backwards (seen at a
        // 3/5 pair on the smiley, in the prototype too) is turned round: windings are spread
        // quad to quad from the first, then the whole shell made to face out.
        const size_t nq = out.Q.size() / 4;
        std::unordered_map<uint64_t, std::vector<int>> eq; eq.reserve(nq * 4);
        // web: these whole-mesh passes run on the page's thread, so each hands the frame its turn
        // (yield_point) every few thousand quads; a no-op on native
        for (size_t i = 0; i < nq; ++i) {
            for (int k = 0; k < 4; ++k) eq[ekey(out.Q[4 * i + size_t(k)], out.Q[4 * i + size_t((k + 1) % 4)])].push_back(int(i));
            if ((i & 4095) == 0) yield_point();
        }
        yield_point();
        size_t bad = 0, badq = 0, badv = 0;
        auto pin_edge = [&](uint64_t k) {          // an edge of a pinned border: it ends the open surface
            const int a = int(k >> 32), b = int(uint32_t(k));
            return open && out.pt_vert[size_t(a)] >= 0 && out.pt_vert[size_t(b)] >= 0 && C.pin_e.count(ekey(out.pt_vert[size_t(a)], out.pt_vert[size_t(b)]));
        };
        for (const auto& kv : eq) {
            if (kv.second.size() == 2) continue;
            if (kv.second.size() == 1 && pin_edge(kv.first)) continue;
            if (bad < 6) {
                const int a = int(kv.first >> 32), b = int(uint32_t(kv.first));
                const double* P = &out.X[3 * size_t(a)];
                std::printf("[layout]   bad edge %d-%d at (%+.3f %+.3f %+.3f) in %zu quad(s), regions", a, b, P[0], P[1], P[2], kv.second.size());
                for (int q : kv.second) std::printf(" %d", size_t(q) < out.qpatch.size() ? out.qpatch[size_t(q)] : -1);
                std::printf("\n");
            }
            bad++;
        }
        // four different corners; the diagonal the app splits along (0-2) is neither an edge nor
        // shared with another quad (two quads over the same two corners = a fold)
        yield_point();
        std::unordered_map<uint64_t, int> diag; diag.reserve(nq);
        for (size_t i = 0; i < nq; ++i) diag[ekey(out.Q[4 * i], out.Q[4 * i + 2])]++;
        yield_point();
        // Two quads that touch only at two opposite corners are a fine quad mesh, but split along
        // that same diagonal their tris would stack: the second one splits along its other one.
        for (size_t i = 0; i < nq; ++i) {
            int* c = &out.Q[4 * i];
            uint64_t d0 = ekey(c[0], c[2]), d1 = ekey(c[1], c[3]);
            if (diag[d0] < 2 || eq.count(d1) || diag.count(d1)) continue;
            diag[d0]--; diag[d1]++;
            int t = c[0]; c[0] = c[1]; c[1] = c[2]; c[2] = c[3]; c[3] = t;
        }
        yield_point();
        for (size_t i = 0; i < nq; ++i) {
            const int* c = &out.Q[4 * i];
            bool dup = c[0] == c[1] || c[0] == c[2] || c[0] == c[3] || c[1] == c[2] || c[1] == c[3] || c[2] == c[3];
            const bool de = eq.count(ekey(c[0], c[2])) > 0, sd = diag[ekey(c[0], c[2])] > 1;
            if (dup || de || sd) {
                if (badq < 6) {
                    const double* P = &out.X[3 * size_t(c[0])];
                    std::printf("[layout]   bad quad %zu (region %d) at (%+.3f %+.3f %+.3f): %s\n", i, i < out.qpatch.size() ? out.qpatch[i] : -1,
                                P[0], P[1], P[2], dup ? "repeated corner" : de ? "diagonal is an edge" : "diagonal shared with another quad");
                }
                badq++;
            }
        }
        yield_point();
        {                                      // the quads round each point make one fan
            std::unordered_map<int, std::vector<std::pair<int, int>>> fan;
            for (size_t i = 0; i < nq; ++i) {
                for (int k = 0; k < 4; ++k)
                    fan[out.Q[4 * i + size_t(k)]].push_back({out.Q[4 * i + size_t((k + 1) % 4)], out.Q[4 * i + size_t((k + 3) % 4)]});
                if ((i & 4095) == 0) yield_point();
            }
            size_t nfan = 0;
            for (const auto& kv : fan) {
                if ((++nfan & 4095) == 0) yield_point();
                // its ring (the far ends of each quad's two spokes, joined) must be one closed loop
                const auto& f = kv.second;
                std::unordered_map<int, std::vector<int>> ring;
                for (const auto& e : f) { ring[e.first].push_back(e.second); ring[e.second].push_back(e.first); }
                if (open && out.pt_vert[size_t(kv.first)] >= 0) {   // on a pinned border: one open chain
                    int ends = 0; bool ok = ring.size() == f.size() + 1;
                    for (const auto& r : ring) { ends += r.second.size() == 1; ok = ok && r.second.size() <= 2; }
                    badv += !(ok && ends == 2);
                    continue;
                }
                bool ok = ring.size() == f.size();
                for (const auto& r : ring) ok = ok && r.second.size() == 2;
                if (ok) {
                    int start = f[0].first, prev = -1, cur = start; size_t n = 0;
                    do { const auto& nb = ring[cur]; int nx = nb[0] != prev ? nb[0] : nb[1]; prev = cur; cur = nx; ++n; }
                    while (cur != start && n <= f.size());
                    ok = n == f.size();
                }
                badv += !ok;
            }
        }
        if (bad || badq || badv) {
            std::printf("[layout] result not a clean closed surface (%zu bad edges, %zu bad quads, %zu pinched points): refused\n", bad, badq, badv);
            return false;
        }
        auto has_dir = [&](size_t q, int a, int b) {
            for (int k = 0; k < 4; ++k) if (out.Q[4 * q + size_t(k)] == a && out.Q[4 * q + size_t((k + 1) % 4)] == b) return true;
            return false;
        };
        yield_point();
        std::vector<signed char> done(nq, 0); size_t flipped = 0, nvis = 0;
        for (size_t s0 = 0; s0 < nq; ++s0) {
            if (done[s0]) continue;
            done[s0] = 1; std::vector<size_t> st{s0};
            while (!st.empty()) {
                if ((++nvis & 4095) == 0) yield_point();
                size_t q = st.back(); st.pop_back();
                for (int k = 0; k < 4; ++k) {
                    int a = out.Q[4 * q + size_t(k)], b = out.Q[4 * q + size_t((k + 1) % 4)];
                    for (int o2 : eq[ekey(a, b)]) {
                        size_t o = size_t(o2);
                        if (o == q || done[o]) continue;
                        if (has_dir(o, a, b)) { std::swap(out.Q[4 * o + 1], out.Q[4 * o + 3]); flipped++; }   // same way round = backwards
                        done[o] = 1; st.push_back(o);
                    }
                }
            }
        }
        double vol = 0;
        for (size_t i = 0; i < nq; ++i) {
            auto P = [&](int k) { size_t v = size_t(out.Q[4 * i + size_t(k)]); return V3{out.X[3 * v], out.X[3 * v + 1], out.X[3 * v + 2]}; };
            vol += dot(P(0), cross(P(1), P(2))) + dot(P(0), cross(P(2), P(3)));
        }
        if (vol < 0 && !open) for (size_t i = 0; i < nq; ++i) std::swap(out.Q[4 * i + 1], out.Q[4 * i + 3]);
        if (flipped) std::printf("[layout] %zu quad(s) were wound backwards: turned round\n", flipped);
    }
    return true;
}


// Tips of a piece (LocalOptions::tip_deficit), mesh vertex ids, strongest first: where the surface closes round a
// point. Each vertex's angle deficit (2 pi less its triangles' angles there; the piece's border vertices count 0) is
// summed over the vertices within 2 hb of it (hb = the border's edge, about the laid quads' size), so a cone reads
// the same however finely it was cut; the sums at least min_def and the biggest within 4 hb are tips.
static std::vector<int> piece_tips(const LocalMesh& m, const Surf& S, const std::vector<int>& tris, double hb, double min_def) {
    std::unordered_map<int, int> li;
    std::vector<int> vid;
    for (int t : tris) for (int k = 0; k < 3; ++k) {
        const int v = m.F[size_t(3 * t + k)];
        if (li.emplace(v, int(vid.size())).second) vid.push_back(v);
    }
    const int nv = int(vid.size());
    std::vector<double> ang(static_cast<size_t>(nv), 0.0);
    std::vector<std::vector<int>> nb(static_cast<size_t>(nv));
    std::unordered_map<uint64_t, int> ecount;
    for (int t : tris) {
        int l[3]; V3 p[3];
        for (int k = 0; k < 3; ++k) { l[k] = li[m.F[size_t(3 * t + k)]]; p[k] = S.V[size_t(m.F[size_t(3 * t + k)])]; }
        for (int k = 0; k < 3; ++k) {
            const V3 a = p[(k + 1) % 3] - p[k], c = p[(k + 2) % 3] - p[k];
            const double na = norm(a), nc = norm(c);
            if (na > 0 && nc > 0) ang[size_t(l[k])] += std::acos(std::max(-1.0, std::min(1.0, dot(a, c) / (na * nc))));
            const int u = std::min(l[k], l[(k + 1) % 3]), w = std::max(l[k], l[(k + 1) % 3]);
            if (++ecount[ekey(u, w)] == 1) { nb[size_t(u)].push_back(w); nb[size_t(w)].push_back(u); }
        }
    }
    std::vector<char> bnd(static_cast<size_t>(nv), 0);
    for (const auto& kv : ecount) if (kv.second == 1) { bnd[size_t(kv.first >> 32)] = 1; bnd[size_t(uint32_t(kv.first))] = 1; }
    std::vector<double> def(static_cast<size_t>(nv), 0.0), score(static_cast<size_t>(nv), 0.0);
    for (int i = 0; i < nv; ++i) if (!bnd[size_t(i)]) def[size_t(i)] = 2 * kPi - ang[size_t(i)];
    auto within = [&](int i, double r, auto&& visit) {   // the vertices joined to i within r of it
        std::vector<int> st{i}; std::unordered_set<int> seen{i};
        const V3 c = S.V[size_t(vid[size_t(i)])];
        while (!st.empty()) {
            const int u = st.back(); st.pop_back();
            visit(u);
            for (int w : nb[size_t(u)])
                if (!seen.count(w) && norm(S.V[size_t(vid[size_t(w)])] - c) <= r) { seen.insert(w); st.push_back(w); }
        }
    };
    std::vector<int> cand;
    for (int i = 0; i < nv; ++i) {
        if (bnd[size_t(i)]) continue;
        double sum = 0;
        within(i, 2 * hb, [&](int u) { sum += def[size_t(u)]; });
        score[size_t(i)] = sum;
        if (sum >= min_def) cand.push_back(i);
    }
    std::sort(cand.begin(), cand.end(), [&](int a, int b) { return score[size_t(a)] != score[size_t(b)] ? score[size_t(a)] > score[size_t(b)] : a < b; });
    std::vector<char> taken(static_cast<size_t>(nv), 0);
    std::vector<int> tips;
    for (int i : cand) {
        if (taken[size_t(i)]) continue;
        tips.push_back(vid[size_t(i)]);
        within(i, 4 * hb, [&](int u) { taken[size_t(u)] = 1; });
        if (std::getenv("CHISEL_LOCAL_DEBUG"))
            std::printf("[local-debug] tip at vertex %d: deficit %.2f rad within %.3f\n", vid[size_t(i)], score[size_t(i)], 2 * hb);
    }
    return tips;
}

// ---- Local Patch Layout, C2: a piece traced (local-patch-layout-spec.md) --------------------------------------
// The tracer wants a closed surface, so it gets the piece as a slab: R, a copy of it one border edge under it, and a
// wall joining them along B (a disc makes a ball, a ring a doughnut). B goes in as a path laid first and never
// dropped, so every patch ends at it, and the rim is a sharp edge the field runs along. The traced paths on R plus B
// make the layout; build() fills it with B pinned (its vertices are the points, one cell an edge, never relaxed).
// B is smoothed for the trace only: on a quad mesh it is a staircase, and every step would bend the rim.
// An interior edge with both ends on B would make a sliver of the wall: it is split first, in this copy only.
// Out: points 0..bv.size()-1 = B's vertices (bv, the loops in order), the rest new (spt: their spots on S).
static bool local_trace_piece(const LocalMesh& m, const Surf& S, const std::vector<int>& tris,
                              const std::vector<const LocalBorder::Loop*>& loops, const LocalOptions& o, int want,
                              const std::vector<int>& tips, std::vector<int32_t>& bv, std::vector<V3>& X, std::vector<SP>& spt,
                              std::vector<std::array<int, 4>>& quads, int& patches, std::string& why) {
    std::unordered_map<int, int> loc;
    std::vector<V3> P; std::vector<std::array<int, 3>> T;
    auto lid = [&](int v) {
        auto it = loc.find(v);
        if (it != loc.end()) return it->second;
        loc.emplace(v, int(P.size())); P.push_back(S.V[size_t(v)]); return int(P.size()) - 1;
    };
    for (int t : tris) T.push_back({lid(m.F[size_t(3 * t)]), lid(m.F[size_t(3 * t + 1)]), lid(m.F[size_t(3 * t + 2)])});
    // old flow: each triangle's quad direction (LocalOptions::guide_old), carried to the pieces it is split into
    std::vector<V3> gdir;
    bool guide_on = o.guide_old; double guide_w = o.guide_w;   // dev: CHISEL_LOCAL_GUIDE=0/1, CHISEL_LOCAL_GUIDE_W=x
    if (const char* e = std::getenv("CHISEL_LOCAL_GUIDE")) guide_on = std::atoi(e) != 0;
    if (const char* e = std::getenv("CHISEL_LOCAL_GUIDE_W")) guide_w = std::atof(e);
    if (guide_on && m.quad_diag.size() == m.F.size() / 3) {
        const double c30 = std::cos(60.0 * kPi / 180.0);   // corner within 30 degrees of square
        for (int t : tris) {
            V3 d{};
            const int k = m.quad_diag[size_t(t)];
            if (k < 3) {   // a quad half: its two quad sides meet at the corner off the diagonal
                const V3 a0 = S.V[size_t(m.F[size_t(3 * t + k)])], a1 = S.V[size_t(m.F[size_t(3 * t + (k + 1) % 3)])];
                const V3 c = S.V[size_t(m.F[size_t(3 * t + (k + 2) % 3)])];
                const V3 e1 = a1 - c, e2 = a0 - c;
                const double l1 = norm(e1), l2 = norm(e2);
                if (l1 > 0 && l2 > 0 && std::abs(dot(e1, e2)) < c30 * l1 * l2 && std::max(l1, l2) < 3.0 * std::min(l1, l2))
                    d = e1 * (1.0 / l1);
            }
            gdir.push_back(d);
        }
    }
    std::vector<int> tpar;   // per T: its triangle of tris
    if (!gdir.empty()) for (int i = 0; i < int(T.size()); ++i) tpar.push_back(i);
    std::vector<std::vector<int>> LL;          // B's loops, local ids
    for (const auto* L : loops) {
        LL.emplace_back();
        for (int v : L->v) {
            auto it = loc.find(v);
            if (it == loc.end()) { why = "a border vertex off the piece"; return false; }
            LL.back().push_back(it->second);
        }
    }
    std::vector<char> onB(P.size(), 0);
    std::unordered_set<uint64_t> Be;
    for (const auto& L : LL) for (size_t i = 0; i < L.size(); ++i) { onB[size_t(L[i])] = 1; Be.insert(ekey(L[i], L[(i + 1) % L.size()])); }
    for (int round = 0; round < 8; ++round) {      // split interior edges with both ends on B
        std::unordered_map<uint64_t, int> cnt, mid;
        for (const auto& t : T) for (int k = 0; k < 3; ++k) cnt[ekey(t[size_t(k)], t[size_t((k + 1) % 3)])]++;
        for (const auto& kv : cnt) {
            const int a = int(kv.first >> 32), b2 = int(uint32_t(kv.first));
            if (kv.second == 2 && onB[size_t(a)] && onB[size_t(b2)] && !Be.count(kv.first)) {
                mid[kv.first] = int(P.size()); P.push_back((P[size_t(a)] + P[size_t(b2)]) * 0.5); onB.push_back(0);
            }
        }
        if (mid.empty()) break;
        std::vector<std::array<int, 3>> T2; std::vector<int> tpar2;
        for (const auto& t : T) {   // every split edge of a triangle at once (one at a time left the other's twin open)
            int mk[3], nh = 0;
            for (int k = 0; k < 3; ++k) {
                auto it = mid.find(ekey(t[size_t(k)], t[size_t((k + 1) % 3)]));
                mk[k] = it == mid.end() ? -1 : it->second; nh += mk[k] >= 0;
            }
            const int par = tpar.empty() ? -1 : tpar[size_t(&t - T.data())];
            const size_t n2 = T2.size();
            auto add_par = [&]() { if (!tpar.empty()) for (size_t i = n2; i < T2.size(); ++i) tpar2.push_back(par); };
            if (!nh) { T2.push_back(t); add_par(); continue; }
            if (nh == 3) {
                T2.push_back({t[0], mk[0], mk[2]}); T2.push_back({mk[0], t[1], mk[1]});
                T2.push_back({mk[2], mk[1], t[2]}); T2.push_back({mk[0], mk[1], mk[2]});
                add_par(); continue;
            }
            int k0 = 0;   // nh 1: the split edge; nh 2: the edge that isn't split, its far corner gets the fan
            if (nh == 1) { while (mk[k0] < 0) ++k0; }
            else { while (mk[k0] >= 0) ++k0; }
            const int a = t[size_t(k0)], b2 = t[size_t((k0 + 1) % 3)], c = t[size_t((k0 + 2) % 3)];
            if (nh == 1) { T2.push_back({a, mk[k0], c}); T2.push_back({mk[k0], b2, c}); add_par(); continue; }
            const int m1 = mk[(k0 + 1) % 3], m2 = mk[(k0 + 2) % 3];   // on b->c and c->a
            T2.push_back({a, b2, m1}); T2.push_back({a, m1, m2}); T2.push_back({m2, m1, c});
            add_par();
        }
        T.swap(T2);
        if (!tpar.empty()) tpar.swap(tpar2);
    }
    const int nl = int(P.size()), nt1 = int(T.size());
    // the doubled surface: R's points (B smoothed), then the copy's own (B is shared), its faces wound the other way
    std::vector<V3> Ps = P;
    for (const auto& L : LL) {
        const size_t n = L.size();
        for (int r = 0; r < 4; ++r) {
            std::vector<V3> Q(n);
            for (size_t i = 0; i < n; ++i) Q[i] = Ps[size_t(L[i])] * 0.5 + (Ps[size_t(L[(i + n - 1) % n])] + Ps[size_t(L[(i + 1) % n])]) * 0.25;
            for (size_t i = 0; i < n; ++i) Ps[size_t(L[i])] = Q[i];
        }
    }
    // The copy sits one border edge under R, joined to it by a wall along B: a closed slab, its rim a 90 degree
    // edge the field follows (glued straight onto R the two sheets' normals cancel on the seam, and the field's
    // frame with them; half an edge apart the frame stood on end there and no path left the seam)
    std::vector<V3> Nv(static_cast<size_t>(nl), V3{});
    for (const auto& t : T) {
        const V3 fn = cross(Ps[size_t(t[1])] - Ps[size_t(t[0])], Ps[size_t(t[2])] - Ps[size_t(t[0])]);
        for (int k = 0; k < 3; ++k) Nv[size_t(t[size_t(k)])] = Nv[size_t(t[size_t(k)])] + fn;
    }
    double bl = 0; int bc = 0;
    for (const auto& L : LL) for (size_t i = 0; i < L.size(); ++i) { bl += norm(P[size_t(L[i])] - P[size_t(L[(i + 1) % L.size()])]); ++bc; }
    const double dz = bl / std::max(1, bc);
    std::vector<double> Vd; Vd.reserve(size_t(6 * nl));
    for (const V3& p : Ps) { Vd.push_back(p.x); Vd.push_back(p.y); Vd.push_back(p.z); }
    for (int v = 0; v < nl; ++v) {
        const double nn = norm(Nv[size_t(v)]);
        const V3 q = nn > 0 ? Ps[size_t(v)] - Nv[size_t(v)] * (dz / nn) : Ps[size_t(v)];
        Vd.push_back(q.x); Vd.push_back(q.y); Vd.push_back(q.z);
    }
    std::vector<int32_t> Fd; Fd.reserve(size_t(6 * nt1 + 6 * bc));
    for (const auto& t : T) Fd.insert(Fd.end(), {t[0], t[1], t[2]});
    for (const auto& t : T) Fd.insert(Fd.end(), {nl + t[0], nl + t[2], nl + t[1]});
    for (const auto& L : LL)                    // R has a -> b (on its left), the copy b' -> a': the wall b -> a, a' -> b'
        for (size_t i = 0; i < L.size(); ++i) {
            const int a = L[i], b2 = L[(i + 1) % L.size()];
            Fd.insert(Fd.end(), {b2, a, nl + a, b2, nl + a, nl + b2});
        }
    {   // the slab must be closed and manifold: say which part isn't (R itself, or B's walk against R's winding)
        std::unordered_map<uint64_t, int> he;
        for (size_t f = 0; f + 2 < Fd.size(); f += 3)
            for (int k = 0; k < 3; ++k) he[(uint64_t(uint32_t(Fd[f + size_t(k)])) << 32) | uint32_t(Fd[f + size_t((k + 1) % 3)])]++;
        int open = 0, dup = 0, degen = 0, shown = 0;
        for (size_t f = 0; f + 2 < Fd.size(); f += 3)
            if (Fd[f] == Fd[f + 1] || Fd[f + 1] == Fd[f + 2] || Fd[f] == Fd[f + 2]) ++degen;
        for (const auto& kv : he) {
            const int a = int(kv.first >> 32), b2 = int(uint32_t(kv.first));
            const bool tw = he.count((uint64_t(uint32_t(b2)) << 32) | uint32_t(a)) > 0;
            if (kv.second > 1) ++dup;
            if (!tw) {
                ++open;
                if (shown++ < 4 && std::getenv("CHISEL_LOCAL_DEBUG"))
                    std::printf("[local-debug] slab open half-edge %d -> %d (%s%s), at (%.3f %.3f %.3f)\n", a, b2,
                                a < nl && b2 < nl ? "R" : a >= nl && b2 >= nl ? "copy" : "wall",
                                a < nl && b2 < nl && onB[size_t(a)] && onB[size_t(b2)] ? ", both on B" : "",
                                Vd[size_t(3 * (a % nl))], Vd[size_t(3 * (a % nl) + 1)], Vd[size_t(3 * (a % nl) + 2)]);
            }
        }
        if (open || dup || degen) {
            char buf[160]; std::snprintf(buf, sizeof buf, "R isn't a clean surface here (%d open, %d doubled half-edges, %d degenerate tris)", open, dup, degen);
            why = buf; return false;
        }
    }
    TraceOptions to;
    to.aniso_ref = 0.5; to.keep_tunnels = true; to.fixed_loops = LL;
    // the size rules see the slab (R twice over): its cells as R's, and patches up to ~600 quads (the whole-mesh
    // 3% cut a small region into dozens: 49 patches on a 1.4k-quad disk)
    to.quads = 2 * std::max(want, 16);
    to.max_area = std::min(0.25, std::max(0.03, 600.0 / double(to.quads)));
    to.field_solver = o.field_solver; to.loop_solver = o.loop_solver;
    to.retries = o.trace_retries;
    if (const char* e = std::getenv("CHISEL_LOCAL_RETRIES")) to.retries = std::atoi(e);
    if (!tpar.empty()) {   // R's faces and the copy's (the same direction, the sheet under it), none on the wall
        to.guide.assign(Fd.size(), 0.0); to.guide_w = guide_w;
        for (int i = 0; i < nt1; ++i) {
            const V3 d = gdir[size_t(tpar[size_t(i)])];
            for (int sh : {0, nt1}) {
                to.guide[3 * size_t(i + sh)] = d.x; to.guide[3 * size_t(i + sh) + 1] = d.y; to.guide[3 * size_t(i + sh) + 2] = d.z;
            }
        }
    }
    Graph gt; std::vector<std::pair<int, int>> tc;
    if (!trace_layout(Vd, Fd, to, gt, tc)) { why = "the trace failed"; return false; }
    // R's half of the traced paths, + B
    std::unordered_set<uint64_t> E(Be.begin(), Be.end());
    size_t traced_e = 0;
    for (const auto& a : gt.arcs)
        for (size_t k = 0; k + 1 < a.path.size(); ++k) {
            const int u = a.path[k], w = a.path[k + 1];
            if (u < nl && w < nl && !Be.count(ekey(u, w))) { E.insert(ekey(u, w)); ++traced_e; }
        }
    if (std::getenv("CHISEL_LOCAL_DEBUG")) {
        size_t e1 = 0, e2 = 0, ew = 0;
        for (const auto& a : gt.arcs)
            for (size_t k = 0; k + 1 < a.path.size(); ++k) {
                const bool u1 = a.path[k] < nl, w1 = a.path[k + 1] < nl;
                (u1 && w1 ? e1 : !u1 && !w1 ? e2 : ew)++;
            }
        std::printf("[local-debug] trace: %zu arcs; edges on R %zu (B %zu), on the copy %zu, on the wall %zu\n", gt.arcs.size(), e1, e1 - traced_e, e2, ew);
    }
    if (!traced_e) { why = "no traced path crosses the region"; return false; }
    std::vector<std::vector<int>> adj(static_cast<size_t>(nl));
    for (uint64_t e : E) { const int a = int(e >> 32), b2 = int(uint32_t(e)); adj[size_t(a)].push_back(b2); adj[size_t(b2)].push_back(a); }
    std::vector<char> node(static_cast<size_t>(nl), 0);
    for (int v = 0; v < nl; ++v) node[size_t(v)] = !adj[size_t(v)].empty() && adj[size_t(v)].size() != 2;
    std::vector<std::pair<int, int>> corners;
    for (const auto& vf : tc)
        if (vf.first < nl && vf.second < nt1 && !adj[size_t(vf.first)].empty()) { corners.push_back(vf); node[size_t(vf.first)] = 1; }
    Graph g;
    for (const V3& p : P) { g.V.push_back(p.x); g.V.push_back(p.y); g.V.push_back(p.z); }
    for (const auto& t : T) g.F.insert(g.F.end(), {t[0], t[1], t[2]});
    std::unordered_set<uint64_t> used;
    for (int s0 = 0; s0 < nl; ++s0) {
        if (!node[size_t(s0)]) continue;
        for (int n0 : adj[size_t(s0)]) {
            if (used.count(ekey(s0, n0))) continue;
            std::vector<int32_t> path{s0, n0}; used.insert(ekey(s0, n0));
            while (!node[size_t(path.back())]) {
                const int cv = path.back(), pv = path[path.size() - 2];
                const int nx = adj[size_t(cv)][0] != pv ? adj[size_t(cv)][0] : adj[size_t(cv)][1];
                used.insert(ekey(cv, nx)); path.push_back(nx);
            }
            g.arcs.push_back({path, false});
        }
    }
    for (int a = 0; a < nl; ++a)                 // node-less loops (a border nothing reached)
        for (int b2 : adj[size_t(a)]) {
            if (used.count(ekey(a, b2))) continue;
            std::vector<int32_t> path{a, b2}; used.insert(ekey(a, b2));
            while (path.back() != a) {
                const int cv = path.back(), pv = path[path.size() - 2];
                const int nx = adj[size_t(cv)][0] != pv ? adj[size_t(cv)][0] : adj[size_t(cv)][1];
                used.insert(ekey(cv, nx)); path.push_back(nx);
            }
            g.arcs.push_back({path, false});
        }
    // dev: CHISEL_LOCAL_GRAPH=PREFIX writes the piece (PREFIX-r.obj), its layout graph and corners, as chisel-layout reads them
    if (const char* gp = std::getenv("CHISEL_LOCAL_GRAPH")) {
        save_graph_text(std::string(gp) + "-graph.txt", g);
        if (FILE* f = std::fopen((std::string(gp) + "-r.obj").c_str(), "w")) {
            for (const V3& p : P) std::fprintf(f, "v %.7f %.7f %.7f\n", p.x, p.y, p.z);
            for (const auto& t : T) std::fprintf(f, "f %d %d %d\n", t[0] + 1, t[1] + 1, t[2] + 1);
            std::fclose(f);
        }
        if (FILE* f = std::fopen((std::string(gp) + "-corners.txt").c_str(), "w")) {
            for (const auto& vf : corners) std::fprintf(f, "%d %d\n", vf.first, vf.second);
            std::fclose(f);
        }
    }
    // = the app's Patch Layout (quick preset), aimed at the piece's own quad count, B pinned
    Options bo;
    bo.quads = std::max(want, 16); bo.corner_quads = bo.quads;
    bo.fit_sizes = o.fit_sizes; bo.len_mode = 2; bo.relax_all = true;
    if (const char* e = std::getenv("CHISEL_LOCAL_FIT")) bo.fit_sizes = std::atoi(e);
    // Rings = Even (the app's row): a ring of patches parallel to B carries B's count all the way in unless a 3/5
    // pole pair lets it shed cells (a flat disk came out 2.2x the quads it wanted, all of them inside)
    bo.pair_price = 5; bo.mis_w = 1;
    if (const char* e = std::getenv("CHISEL_LOCAL_RINGS")) { if (std::atoi(e) == 0) { bo.pair_price = 0; bo.mis_w = 20; } }
    bo.relax = o.relax >= 0 ? o.relax : relax_rounds(bo.quads);
    bo.count_solver = o.count_solver; bo.relax_solver = o.relax_solver; bo.relax_more = o.relax_more;
    bo.corners = corners; bo.pin_loops = LL;
    for (int v : tips) { auto it = loc.find(v); if (it != loc.end()) bo.hold_verts.push_back(it->second); }
    Result r;
    bool built = build(g, bo, r);
    if (!built && bo.pair_price > 0) {         // as the app's Rings row: pole pairs left no row counts, so without
        std::printf("[local-lay] no layout with ring pole pairs: trying again without\n");
        bo.pair_price = 0; bo.mis_w = 20; r = Result();
        built = build(g, bo, r);
    }
    if (!built) { why = "the traced layout didn't fill"; return false; }
    // points: B's first (loop order), then the new ones
    std::vector<int> bpos(static_cast<size_t>(nl), -1);
    bv.clear();
    for (size_t li = 0; li < LL.size(); ++li)
        for (size_t i = 0; i < LL[li].size(); ++i) { bpos[size_t(LL[li][i])] = int(bv.size()); bv.push_back(loops[li]->v[i]); }
    const int np0 = int(r.X.size() / 3), nb = int(bv.size());
    std::vector<int> pid(static_cast<size_t>(np0), -1), hit(static_cast<size_t>(nb), 0);
    int nn = nb;
    for (int i = 0; i < np0; ++i) {
        const int gv = r.pt_vert[size_t(i)];
        if (gv >= 0) {
            if (gv >= nl || bpos[size_t(gv)] < 0) { why = "a pinned point off the border"; return false; }
            pid[size_t(i)] = bpos[size_t(gv)]; hit[size_t(bpos[size_t(gv)])]++;
        } else pid[size_t(i)] = nn++;
    }
    for (int h : hit) if (h != 1) { why = "the fill didn't keep the border as it was"; return false; }
    X.assign(size_t(nn), V3{}); spt.assign(size_t(nn), SP{});
    for (int i = 0; i < nb; ++i) X[size_t(i)] = S.V[size_t(bv[size_t(i)])];
    for (int i = 0; i < np0; ++i)
        if (pid[size_t(i)] >= nb) {
            const V3 x{r.X[size_t(3 * i)], r.X[size_t(3 * i + 1)], r.X[size_t(3 * i + 2)]};
            spt[size_t(pid[size_t(i)])] = S.locate_exact(x);
            X[size_t(pid[size_t(i)])] = x;
        }
    quads.clear();
    for (size_t q = 0; q + 3 < r.Q.size(); q += 4)
        quads.push_back({pid[size_t(r.Q[q])], pid[size_t(r.Q[q + 1])], pid[size_t(r.Q[q + 2])], pid[size_t(r.Q[q + 3])]});
    // Every border edge on exactly one quad, or the stitch leaves a hole: the fill can cut a sharp inward corner of B
    // (a kept quad notched into R: its border point slid off, a new point joined its neighbours directly; quad
    // dyntopo lay 0012, 2026-12-14, 8 open edges in the mesh). Such a piece falls back to one patch.
    {
        std::unordered_map<uint64_t, int> qe;   // undirected edge -> quads on it
        for (const auto& qq : quads)
            for (int k = 0; k < 4; ++k) {
                const int x = qq[size_t(k)], y = qq[size_t((k + 1) % 4)];
                qe[ekey(std::min(x, y), std::max(x, y))]++;
            }
        int at = 0;
        for (size_t li = 0; li < LL.size(); ++li) {
            const int n = int(LL[li].size());
            for (int i = 0; i < n; ++i) {
                const int x = at + i, y = at + (i + 1) % n;
                auto it = qe.find(ekey(std::min(x, y), std::max(x, y)));
                if (it == qe.end() || it->second != 1) {
                    why = "the fill cut a corner of the border (a border edge on " + std::to_string(it == qe.end() ? 0 : it->second) + " quads)";
                    return false;
                }
            }
            at += n;
        }
    }
    // ...and no quad folded onto a kept face: at a notch of B (R round three sides of a kept quad) the fill once put
    // one quad over the corner, the kept quad's own two edges and its diagonal, the same triangle back to back
    // (quad dyntopo lay 0012, 2026-12-14: a pocket, then a hole). Two B points a kept triangle joins, not
    // neighbours on B, must never share an edge of a new quad's two triangles (it can stay manifold and still be a
    // flap laid flat over the kept quad, so the audit doesn't always catch it).
    {
        std::vector<char> inp(m.F.size() / 3, 0);
        for (int t : tris) inp[size_t(t)] = 1;
        std::unordered_map<int, int> bid;   // m vertex -> B point
        for (int i = 0; i < nb; ++i) bid[bv[size_t(i)]] = i;
        std::set<std::pair<int, int>> kept;   // B point pairs a kept triangle joins
        for (size_t t = 0; t < inp.size(); ++t) {
            if (inp[t]) continue;
            int p3[3];
            for (int k = 0; k < 3; ++k) { auto it = bid.find(m.F[3 * t + size_t(k)]); p3[k] = it == bid.end() ? -1 : it->second; }
            for (int k = 0; k < 3; ++k) {
                const int x = p3[k], y = p3[(k + 1) % 3];
                if (x >= 0 && y >= 0) kept.insert({std::min(x, y), std::max(x, y)});
            }
        }
        std::vector<int> loop_n(static_cast<size_t>(nb), 0), loop_at(static_cast<size_t>(nb), 0);
        for (size_t li = 0, at = 0; li < LL.size(); at += LL[li].size(), ++li)
            for (size_t i = 0; i < LL[li].size(); ++i) { loop_n[at + i] = int(LL[li].size()); loop_at[at + i] = int(at); }
        auto b_nbrs = [&](int x, int y) {
            if (loop_at[size_t(x)] != loop_at[size_t(y)]) return false;
            const int n = loop_n[size_t(x)], d = std::abs(x - y);
            return d == 1 || d == n - 1;
        };
        // the quad's edges and the diagonal it is split on (stitch: a b c + a c d); the other diagonal is no edge
        static const int kPairs[5][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {0, 2}};
        for (const auto& qq : quads)
            for (const auto& pr : kPairs) {
                const int x = std::min(qq[size_t(pr[0])], qq[size_t(pr[1])]), y = std::max(qq[size_t(pr[0])], qq[size_t(pr[1])]);
                if (x >= nb || y >= nb || b_nbrs(x, y) || !kept.count({x, y})) continue;
                why = "the fill folded a quad onto a kept one at a notch of the border (points " + std::to_string(bv[size_t(x)])
                      + " and " + std::to_string(bv[size_t(y)]) + ")";
                return false;
            }
    }
    // wound as R: B's v[0] -> v[1] runs round a quad the way the loop goes (R on its left)
    {
        const int a = 0, b2 = 1;
        int dir = 0;
        for (const auto& qq : quads)
            for (int k = 0; k < 4; ++k) {
                if (qq[size_t(k)] == a && qq[size_t((k + 1) % 4)] == b2) dir = 1;
                if (qq[size_t(k)] == b2 && qq[size_t((k + 1) % 4)] == a) dir = -1;
            }
        if (!dir) { why = "no quad on the border's first edge"; return false; }
        if (dir < 0) for (auto& qq : quads) std::swap(qq[1], qq[3]);
    }
    std::set<int> pp(r.qpatch.begin(), r.qpatch.end());
    patches = int(pp.size());
    return true;
}

// The quads a piece holds now, as a share of what B's edge length would lay over it. A clearly stretched face counts at
// its short side (a pull keeps the size across it), though never finer than B when B is the finer one. Within 1.4x
// either way it's taken as the same, 1.
static double own_density_ratio(const LocalMesh& m, const Surf& S, const std::vector<int>& mate, const std::vector<int>& tris,
                                const LocalBorder& b, int c) {
    double area = 0, own = 0, now = 0, blen = 0; int bn = 0;
    auto at = [&](int t, int k) { return S.V[size_t(m.F[size_t(3 * t + k % 3)])]; };
    for (int t : tris) {
        const double a = 0.5 * norm(cross(at(t, 1) - at(t, 0), at(t, 2) - at(t, 0)));
        area += a; own += 0.5;
        // short side: a quad's half has two of its sides, the longest edge of a lone triangle stands for its diagonal
        double e[3]; for (int k = 0; k < 3; ++k) e[k] = norm(at(t, k + 1) - at(t, k));
        int dk = int(std::max_element(e, e + 3) - e);
        if (mate[size_t(t)] >= 0 && m.quad_diag.size() > size_t(t) && m.quad_diag[size_t(t)] < 3) dk = m.quad_diag[size_t(t)];
        const double s0 = std::min(e[(dk + 1) % 3], e[(dk + 2) % 3]), s1 = std::max(e[(dk + 1) % 3], e[(dk + 2) % 3]);
        now += s0 > 0 && s1 > 2.0 * s0 ? std::max(0.5, a / (s0 * s0)) : 0.5;
    }
    for (const auto& L : b.loops) if (L.comp == c) { blen += L.length; bn += int(L.v.size()); }
    if (!bn || area <= 0 || blen <= 0) return 1.0;
    const double hb = blen / bn, rim = area / (hb * hb);
    const double r = std::min(4.0, std::max(own, std::min(now, rim)) / rim);
    if (r > 1.0 / 1.4 && r < 1.4) return 1.0;
    std::printf("[local-lay] piece %d: %.0f quads now, %.0f counting stretched ones, %.0f at the mask edge's size: laid at %.2fx that\n",
                c, own, now, rim, r);
    return r;
}

// ---- Local Patch Layout, C1: one patch per disc piece of R (local-patch-layout-spec.md) ----------------------
// Point ids while a piece is built: 0..n-1 = B's vertices (loop order), then the new points.
static bool local_lay_once(const LocalMesh& m, const std::vector<char>& in_r, const LocalBorder& b, const LocalOptions& o,
                           LocalMesh& out, LocalStats& st) {
    const auto T0 = std::chrono::steady_clock::now();
    st = LocalStats();
    const int nt = int(m.F.size() / 3), nv0 = int(m.V.size() / 3);
    if (!b.ok || int(in_r.size()) != nt) { st.why = b.ok ? "region size mismatch" : b.why; return false; }
    Graph g; g.V = m.V; g.F = m.F;
    // Iron only a broken region: share of R's inside edges creased past 25 degrees (the dihedral between their two
    // triangles), what a pull over too few polygons leaves: a bumpy, faceted skin. Stretched but smooth (the band,
    // 67% slivers) lays better as it is, and ironing a clean region costs (2026-12-06: a belt stopped laying).
    int iron = 0;
    {
        std::unordered_map<uint64_t, int> first;
        int ne = 0, cr = 0;
        const double c25 = std::cos(25.0 * kPi / 180.0);
        auto fnorm = [&](int t) {
            V3 p[3];
            for (int k = 0; k < 3; ++k) { const int v = m.F[size_t(3 * t + k)]; p[k] = {m.V[size_t(3 * v)], m.V[size_t(3 * v + 1)], m.V[size_t(3 * v + 2)]}; }
            const V3 n = cross(p[1] - p[0], p[2] - p[0]); const double l = norm(n);
            return l > 0 ? n * (1.0 / l) : n;
        };
        for (int t = 0; t < nt; ++t) {
            if (!in_r[size_t(t)]) continue;
            for (int k = 0; k < 3; ++k) {
                const uint64_t key = ekey(m.F[size_t(3 * t + k)], m.F[size_t(3 * t + (k + 1) % 3)]);
                auto it = first.find(key);
                if (it == first.end()) { first.emplace(key, t); continue; }
                ++ne;
                const V3 a = fnorm(it->second), b2 = fnorm(t);
                cr += a.x * b2.x + a.y * b2.y + a.z * b2.z < c25;
            }
        }
        const double share = ne ? double(cr) / ne : 0.0;
        if (share > 0.05) iron = o.iron;
        if (const char* e = std::getenv("CHISEL_LOCAL_IRON")) iron = std::atoi(e);
        std::printf("[local-lay] %.1f%% of the unmasked edges are creased: %s\n", 100.0 * share,
                    iron > 0 ? "ironing first" : "laid onto the surface as it is");
    }
    if (iron > 0) {   // R's own points only: a point on any K face (B, or K) stays put
        std::vector<char> inK(static_cast<size_t>(nv0), 0), inR(static_cast<size_t>(nv0), 0);
        for (int t = 0; t < nt; ++t)
            for (int k = 0; k < 3; ++k) (in_r[size_t(t)] ? inR : inK)[size_t(m.F[size_t(3 * t + k)])] = 1;
        std::vector<std::vector<int>> nb(static_cast<size_t>(nv0));
        for (int t = 0; t < nt; ++t) {
            if (!in_r[size_t(t)]) continue;
            for (int k = 0; k < 3; ++k) {
                const int a = m.F[size_t(3 * t + k)], c = m.F[size_t(3 * t + (k + 1) % 3)];
                if (!inK[size_t(a)]) nb[size_t(a)].push_back(c);
                if (!inK[size_t(c)]) nb[size_t(c)].push_back(a);
            }
        }
        std::vector<int> mv;
        for (int v = 0; v < nv0; ++v)
            if (!nb[size_t(v)].empty()) {
                auto& n = nb[size_t(v)]; std::sort(n.begin(), n.end()); n.erase(std::unique(n.begin(), n.end()), n.end());
                mv.push_back(v);
            }
        std::vector<double> D(static_cast<size_t>(3 * nv0));
        for (int r = 0; r < 2 * iron; ++r) {
            const double f = (r & 1) ? -0.53 : 0.5;
            for (int v : mv) {
                double c[3] = {0, 0, 0};
                for (int u : nb[size_t(v)]) for (int k = 0; k < 3; ++k) c[k] += g.V[size_t(3 * u + k)];
                const double w = 1.0 / double(nb[size_t(v)].size());
                for (int k = 0; k < 3; ++k) D[size_t(3 * v + k)] = c[k] * w - g.V[size_t(3 * v + k)];
            }
            for (int v : mv) for (int k = 0; k < 3; ++k) g.V[size_t(3 * v + k)] += f * D[size_t(3 * v + k)];
        }
        std::printf("[local-lay] ironed: %zu unmasked points smoothed %d rounds, the mask edge held\n", mv.size(), iron);
    }
    Surf S; S.init(g);
    std::vector<int> mate; local_mates(m, mate);
    const int npc = int(b.comps.size());
    std::vector<std::vector<int>> pfaces(static_cast<size_t>(npc));
    for (int t = 0; t < nt; ++t) if (b.comp[size_t(t)] >= 0) pfaces[size_t(b.comp[size_t(t)])].push_back(t);
    std::vector<int> loop_of(static_cast<size_t>(npc), -1);
    for (size_t i = 0; i < b.loops.size(); ++i) if (loop_of[size_t(b.loops[i].comp)] < 0) loop_of[size_t(b.loops[i].comp)] = int(i);

    std::vector<double> Vout = m.V;
    std::vector<int32_t> Fnew; std::vector<uint8_t> Dnew;
    std::vector<double> stretches, leans, sizes;
    std::vector<int> new_pts_all, b_pts_all;   // output ids, for the pole count
    const double sharp = o.sharp * kPi / 180.0;
    std::vector<char> laidp(static_cast<size_t>(npc), 0);
    // a laid piece into the output: points 0..bv.size()-1 are B's vertices bv (they keep their ids), the rest new:
    // they take R's old inside ids first (lowest first), then append
    auto stitch = [&](int c, const std::vector<int32_t>& bv, const std::vector<V3>& X, const std::vector<SP>& spt,
                      const std::vector<std::array<int, 4>>& quads, double hb) {
        const int nb = int(bv.size()), np = int(X.size());
        std::vector<int> pool;
        {
            std::vector<char> seen(static_cast<size_t>(nv0), 0);
            for (int i = 0; i < nb; ++i) seen[size_t(bv[size_t(i)])] = 1;
            for (int t : pfaces[size_t(c)])
                for (int k = 0; k < 3; ++k) {
                    const int v = m.F[size_t(3 * t + k)];
                    if (!seen[size_t(v)]) { seen[size_t(v)] = 1; pool.push_back(v); }
                }
            std::sort(pool.begin(), pool.end());
        }
        std::vector<int> oid(static_cast<size_t>(np));
        for (int i = 0; i < nb; ++i) { oid[size_t(i)] = bv[size_t(i)]; b_pts_all.push_back(oid[size_t(i)]); }
        size_t used = 0;
        for (int i = nb; i < np; ++i) {
            int id;
            if (used < pool.size()) id = pool[used++];
            else { id = int(Vout.size() / 3); Vout.insert(Vout.end(), {0.0, 0.0, 0.0}); }
            oid[size_t(i)] = id;
            Vout[size_t(3 * id)] = X[size_t(i)].x; Vout[size_t(3 * id + 1)] = X[size_t(i)].y; Vout[size_t(3 * id + 2)] = X[size_t(i)].z;
            new_pts_all.push_back(id);
            st.new_ids.push_back(id); st.src_tri.push_back(spt[size_t(i)].f);
            for (int k = 0; k < 3; ++k) st.src_bary.push_back(float(spt[size_t(i)].b[k]));
        }
        st.reused_ids += int(used); st.spare_ids += int(pool.size() - used); st.new_verts += np - nb;
        for (const auto& qq : quads) {
            const int a = oid[size_t(qq[0])], b1 = oid[size_t(qq[1])], c1 = oid[size_t(qq[2])], d = oid[size_t(qq[3])];
            Fnew.insert(Fnew.end(), {a, b1, c1, a, c1, d});
            Dnew.push_back(2); Dnew.push_back(0);
            const QuadShape qs = quad_shape(X, qq);
            stretches.push_back(qs.stretch); leans.push_back(qs.lean);
            double el = 0; for (int k = 0; k < 4; ++k) el += norm(X[size_t(qq[size_t((k + 1) % 4)])] - X[size_t(qq[size_t(k)])]);
            sizes.push_back(0.25 * el / hb);
        }
        st.quads += int(quads.size());
        ++st.pieces; laidp[size_t(c)] = 1;
    };

    double tip_def = o.tip_deficit;
    if (const char* e = std::getenv("CHISEL_LOCAL_TIP")) tip_def = std::atof(e);
    const LocalOptions& opt = o;
    for (int c = 0; c < npc; ++c) {
        const auto& C = b.comps[size_t(c)];
        char why[200];
        LocalOptions o = opt;
        if (opt.own_density) o.detail = (opt.detail > 0 ? opt.detail : 1.0) * own_density_ratio(m, S, mate, pfaces[size_t(c)], b, c);
        // tips the relax would drain (LocalOptions::tip_deficit), sized by the piece's border edge
        std::vector<int> tips;
        if (tip_def > 0) {
            double bl = 0; int bn0 = 0;
            for (const auto& L : b.loops) if (L.comp == c) { bl += L.length; bn0 += int(L.v.size()); }
            if (bn0) tips = piece_tips(m, S, pfaces[size_t(c)], bl / bn0, tip_def);
            if (!tips.empty()) std::printf("[local-lay] piece %d: %zu tip(s), the relax pulled into them\n", c, tips.size());
            st.tips += int(tips.size());
        }
        // C2: the piece traced, as the whole-mesh Patch Layout would; C1's one patch below when that fails
        if (o.trace && o.count_solver && C.genus == 0) {
            std::vector<const LocalBorder::Loop*> pl;
            for (const auto& L : b.loops) if (L.comp == c) pl.push_back(&L);
            double area = 0, blen = 0; int bn = 0;
            for (int t : pfaces[size_t(c)]) {
                const V3 A0 = S.V[size_t(m.F[size_t(3 * t)])], A1 = S.V[size_t(m.F[size_t(3 * t + 1)])], A2 = S.V[size_t(m.F[size_t(3 * t + 2)])];
                area += 0.5 * norm(cross(A1 - A0, A2 - A0));
            }
            for (const auto* L : pl) { blen += L->length; bn += int(L->v.size()); }
            const double hb = blen / std::max(1, bn);
            const int want = int((o.detail > 0 ? o.detail : 1.0) * area / (hb * hb));
            std::vector<int32_t> bv; std::vector<V3> X; std::vector<SP> spt; std::vector<std::array<int, 4>> quads;
            int npat = 0; std::string tw;
            const auto tc0 = std::chrono::steady_clock::now();
            if (local_trace_piece(m, S, pfaces[size_t(c)], pl, o, want, tips, bv, X, spt, quads, npat, tw)) {
                stitch(c, bv, X, spt, quads, hb);
                st.target_quads += want; ++st.traced; st.patches += npat;
                std::printf("[local-lay] piece %d: traced, %zu border loop(s) (%d edges), %d patches, %zu quads (wanted %d), %zu new points [%.1f s]\n",
                            c, pl.size(), bn, npat, quads.size(), want, X.size() - bv.size(),
                            std::chrono::duration<double>(std::chrono::steady_clock::now() - tc0).count());
                continue;
            }
            std::printf("[local-lay] piece %d: trace didn't lay it (%s)%s\n", c, tw.c_str(),
                        C.loops == 1 ? ": one patch instead" : "");
            if (C.loops != 1) {
                ++st.skipped;
                std::snprintf(why, sizeof why, "piece %d: %d mask edges, the trace didn't lay it (%s)", c, C.loops, tw.c_str());
                st.why += (st.why.empty() ? "" : "; ") + std::string(why);
                continue;
            }
        }
        if (C.loops != 1 || C.genus > 0) {
            ++st.skipped;
            std::string ls;
            for (const auto& L : b.loops) if (L.comp == c) ls += (ls.empty() ? "" : " + ") + std::to_string(L.v.size());
            std::snprintf(why, sizeof why, "piece %d: %d mask edges (%s edges long), not a disc (C2)", c, C.loops, ls.c_str());
            st.why += (st.why.empty() ? "" : "; ") + std::string(why);
            continue;
        }
        const auto& Lp = b.loops[size_t(loop_of[size_t(c)])];
        const int n = int(Lp.v.size());
        std::unordered_map<int, int> bidx;
        for (int i = 0; i < n; ++i) bidx[Lp.v[size_t(i)]] = i;
        // R's angle at each B vertex (its triangles' corners there); turn = pi - angle, > 0 where B bends round R
        std::vector<double> turn(static_cast<size_t>(n), kPi);
        for (int t : pfaces[size_t(c)])
            for (int k = 0; k < 3; ++k) {
                auto it = bidx.find(m.F[size_t(3 * t + k)]);
                if (it == bidx.end()) continue;
                const V3 P = S.V[size_t(m.F[size_t(3 * t + k)])];
                const V3 u = S.V[size_t(m.F[size_t(3 * t + (k + 1) % 3)])] - P, w = S.V[size_t(m.F[size_t(3 * t + (k + 2) % 3)])] - P;
                const double cu = dot(u, w) / std::max(1e-300, norm(u) * norm(w));
                turn[size_t(it->second)] -= std::acos(std::max(-1.0, std::min(1.0, cu)));
            }
        // B's shape turn: a mask edge on a quad mesh is a staircase wherever it runs across the grid, every step a
        // 90 degree turn, so a vertex's own angle says nothing about the shape. Smooth the loop (3D, a few rounds),
        // take each vertex's signed turn in its tangent plane (> 0: bending round R), sum it over 5 vertices.
        std::vector<double> shape(static_cast<size_t>(n), 0.0);
        {
            std::vector<V3> P(static_cast<size_t>(n)), Q;
            for (int i = 0; i < n; ++i) P[size_t(i)] = S.V[size_t(Lp.v[size_t(i)])];
            for (int r = 0; r < 4; ++r) {
                Q = P;
                for (int i = 0; i < n; ++i) P[size_t(i)] = Q[size_t(i)] * 0.5 + (Q[size_t((i + n - 1) % n)] + Q[size_t((i + 1) % n)]) * 0.25;
            }
            std::vector<double> th(static_cast<size_t>(n), 0.0);
            for (int i = 0; i < n; ++i) {
                const V3 e0 = P[size_t(i)] - P[size_t((i + n - 1) % n)], e1 = P[size_t((i + 1) % n)] - P[size_t(i)];
                const V3& nn = S.N[size_t(Lp.v[size_t(i)])];
                th[size_t(i)] = std::atan2(dot(cross(e0, e1), nn), dot(e0, e1));
            }
            for (int i = 0; i < n; ++i)
                for (int d = -2; d <= 2; ++d) shape[size_t(i)] += th[size_t(((i + d) % n + n) % n)];
        }
        std::vector<double> cum(static_cast<size_t>(n) + 1, 0.0);
        for (int i = 0; i < n; ++i) cum[size_t(i) + 1] = cum[size_t(i)] + norm(S.V[size_t(Lp.v[size_t((i + 1) % n)])] - S.V[size_t(Lp.v[size_t(i)])]);
        const double tot = cum[size_t(n)];
        auto arc = [&](int a, int bb) { double d = cum[size_t(bb)] - cum[size_t(a)]; return d < 0 ? d + tot : d; };   // a -> bb forward
        auto W = [&](int j) { return ((j % n) + n) % n; };
        // the point on B half way along len from vertex a
        auto arc_mid = [&](int a, double len) {
            double t = cum[size_t(a)] + 0.5 * len;
            if (t >= tot) t -= tot;
            int i = int(std::upper_bound(cum.begin(), cum.end(), t) - cum.begin()) - 1;
            i = std::max(0, std::min(n - 1, i));
            const double e = cum[size_t(i) + 1] - cum[size_t(i)], u = e > 0 ? (t - cum[size_t(i)]) / e : 0.0;
            return S.V[size_t(Lp.v[size_t(i)])] * (1 - u) + S.V[size_t(Lp.v[size_t((i + 1) % n)])] * u;
        };

        // 1. the support loop: spokes per B vertex (0 at a sharp outward corner: one quad turns it; 2 at a sharp
        //    inward one: an extra quad fills it; else 1), the inner loop as it comes out, the ring's quads
        std::vector<int> sp(static_cast<size_t>(n), 1);
        std::vector<int> ipar;                         // inner loop: each point's B vertex (its corner, for a turn)
        // With Pi joins, a second ring: the support ring's inner loop (ring 1, n1 points, ids encoded -1 - e until
        // the fill's ids are known) carries the joins, and ring 2's inner loop is what the patch fills.
        std::vector<int> l1par;                        // ring 1's points' B vertices
        std::vector<std::array<int, 3>> l1kids;        // ring 1 point -> its ring 2 points (first, last, -)
        int n1 = 0;
        std::vector<std::array<int, 4>> quads;
        int c_out = 0, c_in = 0;
        if (o.support) {
            // a corner of the loop: B's shape bends that sharply there AND the vertex itself turns that way (on a
            // grid: the step where the turn actually happens; its neighbours share the shape, not the turn)
            if (o.corners.size() == 12) {
                // Corners wanted (a band along a stroke): B's sides between them are staircases wherever the band
                // runs across the grid, one step per quad each way, so a side has up to 1.4x the points its length
                // wants. Each side gets its count back to its smoothed length / B's mean edge, facing sides the same:
                // a spoke-0 (two B edges into one inner edge: the corner quad, a 3 on B's side) where it has too many,
                // a spoke-2 (one into two) where too few, spread evenly along it, on the steps that turn that way.
                int cb[4];
                for (int k = 0; k < 4; ++k) {
                    double bd = kInf;
                    for (int i = 0; i < n; ++i) {
                        const double* x = &m.V[3 * size_t(Lp.v[size_t(i)])]; const double* y = &o.corners[3 * size_t(k)];
                        const double d = (x[0] - y[0]) * (x[0] - y[0]) + (x[1] - y[1]) * (x[1] - y[1]) + (x[2] - y[2]) * (x[2] - y[2]);
                        if (d < bd) { bd = d; cb[k] = i; }
                    }
                }
                std::sort(cb, cb + 4);
                // a side's length without its stairs: every 4th point (a 45 degree staircase's 4 steps are one
                // straight diagonal); smoothing the loop instead shrinks its short sides to nothing
                auto BP = [&](int i) { return S.V[size_t(Lp.v[size_t(W(i))])]; };
                const double hb = tot / n;
                int cnt[4]; double len4[4];
                for (int k = 0; k < 4; ++k) {
                    const int a0 = cb[k], a1 = k < 3 ? cb[k + 1] : cb[0] + n;
                    cnt[k] = a1 - a0; len4[k] = 0;
                    int prev = a0;
                    for (int i = a0 + 4; ; i += 4) {
                        const int j = std::min(i, a1);
                        len4[k] += norm(BP(j) - BP(prev)); prev = j;
                        if (j == a1) break;
                    }
                }
                // the corners must sit round the band as asked: every side a few points, facing sides alike
                // (2026-12-09: a side of 0 points, or 7 facing 57, laid a knot at the rim)
                bool fit = true;
                for (int k = 0; k < 4; ++k) fit &= cnt[k] >= 3;
                for (int k = 0; k < 2; ++k) fit &= std::min(len4[k], len4[k + 2]) >= 0.6 * std::max(len4[k], len4[k + 2]);
                if (!fit) {
                    ++st.skipped;
                    std::snprintf(why, sizeof why, "piece %d: the band's corners don't fit its border (sides %d %d %d %d points)", c, cnt[0], cnt[1], cnt[2], cnt[3]);
                    st.why += (st.why.empty() ? "" : "; ") + std::string(why);
                    continue;
                }
                // The long sides (along the band) get their stairs merged out to their length; the ends are left as
                // they are (merges stacked on a short end knot the support quads, 2026-12-09), the shorter one split
                // up to the longer.
                const int lng = len4[0] + len4[2] >= len4[1] + len4[3] ? 0 : 1;
                int want4[4];
                want4[lng] = want4[lng + 2] = std::max(1, int(std::lround(0.5 * (len4[lng] + len4[lng + 2]) / hb)));
                want4[1 - lng] = want4[3 - lng] = std::max(cnt[1 - lng], cnt[3 - lng]);
                int nred = 0, nadd = 0;
                for (int k = 0; k < 4; ++k) {
                    const int a0 = cb[k], a1 = k < 3 ? cb[k + 1] : cb[0] + n;
                    // > 0: too many points on this side. A spoke-0's corner quad takes 2 B edges' worth out of the
                    // inner loop (3 B points share one inner point), so half as many of them.
                    int diff = cnt[k] - want4[k];
                    diff = diff > 0 ? diff / 2 : diff;
                    const int room = std::max(0, (a1 - a0 - 4) / 4);
                    diff = std::max(-room, std::min(room, diff));
                    for (int j = 0; j < std::abs(diff); ++j) {
                        // the j-th even slot along the side (off its ends), then the nearest step turning the right way
                        const int slot = a0 + 2 + int((j + 0.5) * (a1 - a0 - 4) / std::abs(diff));
                        int pick = -1;
                        for (int d = 0; d <= 2 && pick < 0; ++d) for (int sgn = -1; sgn <= 1 && pick < 0; sgn += 2) {
                            const int i = slot + sgn * d;
                            if (i <= a0 + 1 || i >= a1 - 1) continue;
                            const int wi = W(i);
                            if (sp[size_t(wi)] != 1 || sp[size_t(W(i - 1))] != 1 || sp[size_t(W(i + 1))] != 1) continue;
                            if (diff > 0 ? turn[size_t(wi)] > 0.25 : turn[size_t(wi)] < -0.25) pick = wi;
                        }
                        if (pick < 0) { const int wi = W(slot); if (sp[size_t(wi)] == 1 && sp[size_t(W(slot - 1))] == 1 && sp[size_t(W(slot + 1))] == 1) pick = wi; }
                        if (pick < 0) continue;
                        sp[size_t(pick)] = diff > 0 ? 0 : 2;
                        (diff > 0 ? nred : nadd)++;
                    }
                }
                std::printf("[local-lay] piece %d: band sides %d %d %d %d points, want %d %d %d %d: %d merged, %d split at the support loop\n",
                            c, cnt[0], cnt[1], cnt[2], cnt[3], want4[0], want4[1], want4[2], want4[3], nred, nadd);
            } else {
            for (int i = 0; i < n; ++i)
                if (shape[size_t(i)] <= -sharp && turn[size_t(i)] <= -sharp) sp[size_t(i)] = 2;
            std::vector<int> ord(static_cast<size_t>(n)); std::iota(ord.begin(), ord.end(), 0);
            std::sort(ord.begin(), ord.end(), [&](int x, int y) { return shape[size_t(x)] > shape[size_t(y)]; });
            for (int i : ord) {
                if (shape[size_t(i)] < sharp) break;
                if (turn[size_t(i)] < sharp) continue;
                bool near = false;
                for (int d = -2; d <= 2; ++d) if (d && sp[size_t(W(i + d))] == 0) near = true;
                if (!near && sp[size_t(W(i - 1))] && sp[size_t(W(i + 1))]) sp[size_t(i)] = 0;
            }
            }
            if (std::getenv("CHISEL_LOCAL_DEBUG"))
                for (int i = 0; i < n; ++i)
                    if (std::fabs(turn[size_t(i)]) > sharp)
                        std::printf("[local-debug] B %d: turn %.0f shape %.0f spokes %d\n", i, turn[size_t(i)] * 180 / kPi, shape[size_t(i)] * 180 / kPi, sp[size_t(i)]);
            int j0 = -1;
            for (int j = 0; j < n && j0 < 0; ++j) if (sp[size_t(j)] && sp[size_t(W(j - 1))]) j0 = j;
            if (j0 < 0) { ++st.skipped; std::snprintf(why, sizeof why, "piece %d: border all corners", c); st.why += (st.why.empty() ? "" : "; ") + std::string(why); continue; }
            std::vector<int> f(static_cast<size_t>(n), -1), l(static_cast<size_t>(n), -1);
            auto newI = [&](int par) { ipar.push_back(par); return n + int(ipar.size()) - 1; };
            int lastL = -1; bool zero = false;
            for (int q = 0; q < n; ++q) {
                const int j = W(j0 + q);
                if (sp[size_t(j)] == 0) { zero = true; ipar[size_t(lastL - n)] = j; continue; }   // X turns the corner at j
                if (zero) { f[size_t(j)] = lastL; quads.push_back({W(j - 2), W(j - 1), j, lastL}); ++c_out; zero = false; }
                else { f[size_t(j)] = newI(j); if (q > 0) quads.push_back({W(j - 1), j, f[size_t(j)], lastL}); }
                if (sp[size_t(j)] == 1) l[size_t(j)] = f[size_t(j)];
                else { const int Y = newI(j), Ib = newI(j); quads.push_back({f[size_t(j)], j, Ib, Y}); l[size_t(j)] = Ib; ++c_in; }
                lastL = l[size_t(j)];
            }
            quads.push_back({W(j0 - 1), j0, f[size_t(j0)], lastL});
        } else {
            for (int i = 0; i < n; ++i) ipar.push_back(i);
        }
        int ni = int(ipar.size());   // grows with the Pi joins' ring (2a)
        auto inner_id = [&](int e) { return o.support ? n + e : e; };
        if (ni < 4 || (ni & 1)) {
            ++st.skipped; std::snprintf(why, sizeof why, "piece %d: inner loop of %d points", c, ni);
            st.why += (st.why.empty() ? "" : "; ") + std::string(why); continue;
        }
        // 2. the patch's four corners on the inner loop. Scored on: facing sides as long as each other, square
        //    cells both ways (along a side: its length / its count; across: the distance between the facing
        //    sides' middles / the rows between them; along the border alone every split of a round region looks
        //    the same, a 6 x 25 grid on the tri cap), corners where the edge turns round R (the vertex's own turn:
        //    on a staircase edge a corner at an outward step lines the grid up with the kept quads), and facing
        //    counts that differ (each cell of difference = half a 3/5 pole pair inside the patch).
        auto corner_cost = [&](const int q[4]) {
            double L[4]; int cnt[4];
            for (int k = 0; k < 4; ++k) {
                const int pa = ipar[size_t(q[k])], pb = ipar[size_t(q[(k + 1) % 4])];
                if (pa == pb) return kInf;
                L[k] = arc(pa, pb);
                cnt[k] = ((q[(k + 1) % 4] - q[k]) % ni + ni) % ni;
                if (cnt[k] < 1) return kInf;
            }
            if (std::fabs(L[0] + L[1] + L[2] + L[3] - tot) > 1e-6 * tot) return kInf;
            double cost = std::pow((L[0] - L[2]) / (L[0] + L[2]), 2) + std::pow((L[1] - L[3]) / (L[1] + L[3]), 2);
            const double ra = 0.5 * (cnt[0] + cnt[2]) + (o.support ? (n1 ? 4 : 2) : 0), rb = 0.5 * (cnt[1] + cnt[3]) + (o.support ? (n1 ? 4 : 2) : 0);
            const V3 M0 = arc_mid(ipar[size_t(q[0])], L[0]), M1 = arc_mid(ipar[size_t(q[1])], L[1]);
            const V3 M2 = arc_mid(ipar[size_t(q[2])], L[2]), M3 = arc_mid(ipar[size_t(q[3])], L[3]);
            const double c02 = std::log(((L[0] + L[2]) / (2 * ra)) / std::max(1e-300, norm(M0 - M2) / rb));
            const double c13 = std::log(((L[1] + L[3]) / (2 * rb)) / std::max(1e-300, norm(M1 - M3) / ra));
            cost += c02 * c02 + c13 * c13;
            for (int k = 0; k < 4; ++k) {
                const double tk = std::max(-kPi / 2, std::min(kPi / 2, turn[size_t(ipar[size_t(q[k])])]));
                cost += 0.5 * std::pow(1.0 - tk / (kPi / 2), 2);
            }
            cost += 0.15 * (std::abs(cnt[0] - cnt[2]) + std::abs(cnt[1] - cnt[3]));
            return cost;
        };
        int half = ni / 2;
        double bestc = kInf; int Q[4] = {-1, -1, -1, -1};
        // corners wanted (LocalOptions::corners): how far the 4 points sit from them, best of the 8 ways round
        auto want_cost = [&](const int q[4]) {
            double best = kInf;
            for (int rot = 0; rot < 4; ++rot) for (int dir = -1; dir <= 1; dir += 2) {
                double sum = 0;
                for (int k = 0; k < 4; ++k) {
                    const int w = ((rot + dir * k) % 4 + 4) % 4;
                    const double* x = &m.V[3 * size_t(Lp.v[size_t(ipar[size_t(q[k])])])];
                    const double* y = &o.corners[3 * size_t(w)];
                    sum += std::sqrt((x[0] - y[0]) * (x[0] - y[0]) + (x[1] - y[1]) * (x[1] - y[1]) + (x[2] - y[2]) * (x[2] - y[2]));
                }
                best = std::min(best, sum);
            }
            return best;
        };
        const bool wanted = o.corners.size() == 12;
        for (int q0 = 0; q0 < ni; ++q0)          // facing sides equal: a plain grid
            for (int a = 1; a < half; ++a) {
                const int q[4] = {q0, (q0 + a) % ni, (q0 + half) % ni, (q0 + half + a) % ni};
                const double cst = wanted ? want_cost(q) : corner_cost(q);
                if (cst < bestc) { bestc = cst; std::copy(q, q + 4, Q); }
            }
        int Qg[4]; std::copy(Q, Q + 4, Qg);      // the best plain grid: the one extra rows go into
        {   // the region's own corners (a sharp outward turn, one point each), any four of up to 16 in loop order
            std::vector<int> cand;
            for (int e2 = 0; e2 < ni; ++e2) {
                const int pr = ipar[size_t(e2)];
                if (turn[size_t(pr)] < sharp || shape[size_t(pr)] < sharp) continue;
                if (!cand.empty() && ipar[size_t(cand.back())] == pr) continue;
                cand.push_back(e2);
            }
            const int nc2 = int(cand.size());
            if (!wanted && nc2 >= 4 && nc2 <= 16)
                for (int i0 = 0; i0 < nc2; ++i0) for (int i1 = i0 + 1; i1 < nc2; ++i1)
                for (int i2 = i1 + 1; i2 < nc2; ++i2) for (int i3 = i2 + 1; i3 < nc2; ++i3) {
                    const int q[4] = {cand[size_t(i0)], cand[size_t(i1)], cand[size_t(i2)], cand[size_t(i3)]};
                    const double cst = corner_cost(q);
                    if (cst < bestc) { bestc = cst; std::copy(q, q + 4, Q); }
                }
        }
        if (Q[0] < 0) {
            ++st.skipped; std::snprintf(why, sizeof why, "piece %d: no patch corners fit", c);
            st.why += (st.why.empty() ? "" : "; ") + std::string(why); continue;
        }
        // 2a. Pi joins: a lay finer than B (detail > 1) gets its extra rows from a second ring here, not from rings
        //     inside the patch (2b), whose pole pairs all sit at its corners, stacked there or strung down its
        //     diagonals (user, 2026-12-08: "the poles get the brunt"). The support ring's inner loop (ring 1)
        //     plays B for ring 2: one point in per ring-1 point, three at a join (a fan quad: the ring-1 point and
        //     its three; 2 fine edges where 1 was, a 5 on ring 1 and a 3 on ring 2 once relaxed). Picked per side
        //     of the patch just chosen, so its corners stay where they are and facing sides come out the same
        //     count (a plain grid); evenly along each side, 2 or more apart, off the corners. Ring 1's points get
        //     their ids once the fill's are known (encoded -1 - e till then).
        if (o.support && o.detail > 1.05 && !std::getenv("CHISEL_LOCAL_NOJOINS")) {
            const double ratio = std::sqrt(o.detail);
            int cn[4];
            for (int k = 0; k < 4; ++k) cn[k] = ((Q[(k + 1) % 4] - Q[k]) % ni + ni) % ni;
            std::vector<char> jn(static_cast<size_t>(ni), 0);
            int nj = 0, nwant = 0;
            for (int pr = 0; pr < 2; ++pr) {
                const int tgt = int(std::lround(0.5 * (cn[pr] + cn[pr + 2]) * ratio));
                for (int k : {pr, pr + 2}) {
                    const int w = std::max(0, int(std::lround(0.5 * (tgt - cn[k]))));
                    const int jk = std::min(w, (cn[k] - 1) / 2);
                    nwant += w;
                    for (int i = 0; i < jk; ++i) {
                        const int e = (Q[k] + 1 + int((i + 0.5) * (cn[k] - 1) / jk)) % ni;
                        if (!jn[size_t(e)]) { jn[size_t(e)] = 1; ++nj; }
                    }
                }
            }
            if (nj > 0) {
                l1par = ipar; n1 = ni;
                for (auto& qd : quads) for (int& v : qd) if (v >= n) v = -1 - (v - n);
                ipar.clear();
                l1kids.assign(static_cast<size_t>(n1), {-1, -1, -1});
                auto newI2 = [&](int par) { ipar.push_back(par); return n + int(ipar.size()) - 1; };
                auto L1 = [&](int e) { return -1 - ((e % n1 + n1) % n1); };
                for (int e = 0; e < n1; ++e) {
                    const int par = l1par[size_t(e)];
                    const int a = newI2(par);
                    int z = a;
                    if (jn[size_t(e)]) { const int mid = newI2(par); z = newI2(par); quads.push_back({a, L1(e), z, mid}); }
                    l1kids[size_t(e)] = {a, z, 0};
                    if (e > 0) quads.push_back({L1(e - 1), L1(e), a, l1kids[size_t(e - 1)][1]});
                }
                quads.push_back({L1(n1 - 1), L1(0), l1kids[0][0], l1kids[size_t(n1 - 1)][1]});
                for (int k = 0; k < 4; ++k) Q[k] = l1kids[size_t(Q[k])][0] - n;   // the corners, one ring in
                ni = int(ipar.size()); half = ni / 2;
                std::copy(Q, Q + 4, Qg);
                std::printf("[local-lay] piece %d: %d Pi joins (wanted %d; patch sides %d %d %d %d one ring out, detail %.2f)\n",
                            c, nj, nwant, cn[0], cn[1], cn[2], cn[3], o.detail);
            }
        }
        // 2b. size (C3): how many quads the region wants at B's own spacing; the border alone gives the support loop
        //     plus a x b. Short of that, the patch is a plain grid with closed rows added inside it: rings (a row
        //     both ways round the middle, 4 pole pairs at its corners) and racetracks (two rows one way round a
        //     grid line, 4 pole pairs at its ends), set in the outer band so the middle comes out even.
        double area = 0;
        for (int t : pfaces[size_t(c)]) {
            const V3 A0 = S.V[size_t(m.F[size_t(3 * t)])], A1 = S.V[size_t(m.F[size_t(3 * t + 1)])], A2 = S.V[size_t(m.F[size_t(3 * t + 2)])];
            area += 0.5 * norm(cross(A1 - A0, A2 - A0));
        }
        const double hb = tot / n;
        const int want = o.detail > 0 ? int(o.detail * area / (hb * hb)) : 0;
        st.target_quads += std::max(want, 0);
        int ga = ((Qg[1] - Qg[0]) % ni + ni) % ni, gb = ((Qg[2] - Qg[1]) % ni + ni) % ni;
        double core_want = double(want) - double(quads.size());
        const bool horn_try = !tips.empty() && want > 0 && Qg[0] >= 0 && ga >= 7 && gb >= 7 && !std::getenv("CHISEL_LOCAL_NOHORN");
        if (horn_try) std::copy(Qg, Qg + 4, Q);
        int ex = 0, ey = 0;
        if (Qg[0] >= 0 && ga >= 3 && gb >= 3 && core_want > 1.15 * ga * gb) {
            const double sc = std::sqrt(core_want / (double(ga) * gb));
            ex = 2 * int(std::lround(0.5 * ga * (sc - 1))); ey = 2 * int(std::lround(0.5 * gb * (sc - 1)));
            if (!std::getenv("CHISEL_LOCAL_TRACKS")) {
                // rings only: (a + 2K)(b + 2K) = the core's want
                const double s2 = 0.5 * (ga + gb), Kf = 0.5 * (-s2 + std::sqrt(s2 * s2 - double(ga) * gb + core_want));
                ex = ey = 2 * std::max(0, int(std::lround(Kf)));
            }
            if (ex + ey > 0) std::copy(Qg, Qg + 4, Q);
        }
        // Corner turns (LocalOptions::turns), the rings' opposite: when the region wants FEWER quads than B's
        // spacing gives, K rows at every corner turn from one side out of the next instead of crossing, so the
        // core is (a - 2K) x (b - 2K) and its rows fan out from B. A 3/5 pole pair at each turn, stacked along the
        // four diagonals (step-downs strung the same poles along the rim, 2026-12-08).
        int kturn = 0;
        {
            bool turns = o.turns;
            if (const char* e = std::getenv("CHISEL_LOCAL_TURNS")) turns = std::atoi(e) != 0;
            if (turns && !horn_try && tips.empty() && ex + ey == 0 && Qg[0] >= 0 && ga >= 7 && gb >= 7
                && core_want > 0 && core_want < 0.87 * ga * gb) {
                // (a - 2K)(b - 2K) = the core's want
                const double s2 = 0.5 * (ga + gb), disc = s2 * s2 - double(ga) * gb + core_want;
                kturn = int(std::lround(0.5 * (s2 - std::sqrt(std::max(0.0, disc)))));
                kturn = std::max(0, std::min(kturn, (std::min(ga, gb) - 3) / 2));   // a core of 3+ rows, room for the offsets
                if (kturn > 0) std::copy(Qg, Qg + 4, Q);
            }
        }
        chords::N4 cnt;
        for (int k = 0; k < 4; ++k) cnt[size_t(k)] = ((Q[(k + 1) % 4] - Q[k]) % ni + ni) % ni;
        const chords::Best& fb = chords::fill_patch(cnt, chords::N4{-1, -1, -1, -1}, false);
        if (!fb.ok) {
            ++st.skipped; std::snprintf(why, sizeof why, "piece %d: no fill for sides %d %d %d %d", c, cnt[0], cnt[1], cnt[2], cnt[3]);
            st.why += (st.why.empty() ? "" : "; ") + std::string(why); continue;
        }
        chords::Fill turned;   // the corner-turn fill: every offset that fits tried, the best score kept
        int turn_offs = -1;
        if (kturn > 0) {
            const chords::N4 t{kturn, kturn, kturn, kturn};
            const int omax = (std::min(cnt[0], cnt[1]) - 2 * kturn) / 2;   // the two corners' turns on a side mustn't meet
            int oforce = -1;
            if (const char* e = std::getenv("CHISEL_LOCAL_TURN_OFFS")) oforce = std::atoi(e);
            std::tuple<int, int, double> bs{0, 0, 0.0};
            for (int off = 1; off <= omax; ++off) {
                if (oforce >= 0 && off != std::min(oforce, omax)) continue;
                std::vector<chords::Chord> chs;
                if (!chords::chord_plan(cnt, t, chords::N4{off, off, off, off}, chs)) continue;
                chords::Fill tf;
                if (!chords::build(cnt, chs, tf)) continue;
                const auto sc = chords::score(tf);
                if (turn_offs < 0 || sc < bs) { bs = sc; turned = std::move(tf); turn_offs = off; }
            }
            if (turn_offs < 0) {
                std::printf("[local-lay] piece %d: %d corner turns didn't build, plain grid instead\n", c, kturn);
                kturn = 0;
            }
        }
        // 3. the domain and the flattening (here, before the rows: a tip's rows are placed by it)
        double SL[4];
        for (int k = 0; k < 4; ++k) SL[k] = arc(ipar[size_t(Q[k])], ipar[size_t(Q[(k + 1) % 4])]);
        //    the domain: a rectangle as long as the facing sides; B round its edge by length, the ring one cell
        //    deep, the fill (made in the unit square) scaled inside it
        const double DW = 0.5 * (SL[0] + SL[2]), DH = 0.5 * (SL[1] + SL[3]);
        const int rr = n1 ? 2 : 1;   // rings between B and the fill (2 with Pi joins)
        const double del = o.support ? rr * 0.5 * (DW / (0.5 * (cnt[0] + cnt[2]) + 2 * rr) + DH / (0.5 * (cnt[1] + cnt[3]) + 2 * rr)) : 0.0;
        using V2 = chords::V2;
        const V2 corner[4] = {{0, 0}, {DW, 0}, {DW, DH}, {0, DH}};
        std::vector<std::pair<int, V2>> border;
        border.reserve(size_t(n));
        for (int k = 0; k < 4; ++k) {
            const int pa = ipar[size_t(Q[k])], pb = ipar[size_t(Q[(k + 1) % 4])];
            for (int i = pa; i != pb; i = W(i + 1)) {
                const double t = arc(pa, i) / SL[k];
                border.push_back({Lp.v[size_t(i)], corner[k] + (corner[(k + 1) % 4] - corner[k]) * t});
            }
        }
        Chart ch;
        if (!ch.build(S, pfaces[size_t(c)], border)) {
            ++st.skipped; std::snprintf(why, sizeof why, "piece %d: flattening failed", c);
            st.why += (st.why.empty() ? "" : "; ") + std::string(why); continue;
        }
        // 2c. a pulled tip (C5): the grid rows round it are its loops, far too few for a horn (the chart packs the
        //     horn into a few cells round the tip, so its quads came out long slivers meeting at a point). Extra
        //     loops go in as ONE stack of rings round the tip's cell, r_c cells out: rings in the same rectangle
        //     are a cylinder (the horn's shaft) and cost 4 pole pairs however many; the odd block of cells inside
        //     is the end, a quad on the tip. All the loops are then spread evenly along the horn (the warp in 3b).
        const int ga2 = cnt[0], gb2 = cnt[1];
        const double cw = (DW - 2 * del) / ga2, chh = (DH - 2 * del) / gb2;
        int hcx = -1, hcy = -1, hE = 0, hlev = 0;
        std::vector<int> hring;   // per level j (the square of 2j+1 cells round the tip's cell): rings hugging it
        double rho_f = 0;
        V2 tipd{0, 0}, hc0{0, 0};
        std::vector<double> prof_r, prof_s;    // chart radius (cells, from the tip) -> surface length out from the tip
        if (horn_try && ga2 == cnt[2] && gb2 == cnt[3]) {
            const int tv0 = tips[0];
            bool found = false;
            for (size_t i = 0; i < ch.tris.size() && !found; ++i)
                for (int k = 0; k < 3; ++k)
                    if (S.F[size_t(ch.tris[i])][size_t(k)] == tv0) { tipd = ch.uv[size_t(ch.lt[i][size_t(k)])]; found = true; break; }
            if (found) {
                hcx = std::max(0, std::min(ga2 - 1, int(std::floor((tipd.x - del) / cw))));
                hcy = std::max(0, std::min(gb2 - 1, int(std::floor((tipd.y - del) / chh))));
                hc0 = V2{del + (hcx + 0.5) * cw, del + (hcy + 0.5) * chh};
                const double rho_max = std::min(std::min(hcx, ga2 - 1 - hcx), std::min(hcy, gb2 - 1 - hcy)) - 0.5;
                const int M = 64; const double dr = 0.25;
                auto sq = [&](double t) {   // the unit Chebyshev square, by perimeter
                    t *= 4; const int side = std::min(3, int(t)); const double f = 2 * (t - side) - 1;
                    return side == 0 ? V2{f, -1} : side == 1 ? V2{1, f} : side == 2 ? V2{-f, 1} : V2{-1, -f};
                };
                std::vector<V3> prev(M); std::vector<char> pok(M, 0);
                double s_acc = 0;
                std::vector<double> circ;
                for (double r = 0; r <= rho_max + 1e-9; r += dr) {
                    std::vector<V3> cur(M); std::vector<char> cok(M, 0);
                    for (int t = 0; t < M; ++t) {
                        const V2 q = sq((t + 0.5) / M);
                        const SP sp0 = ch.eval(V2{tipd.x + q.x * cw * r, tipd.y + q.y * chh * r});
                        if (sp0.f >= 0) { cur[size_t(t)] = S.at(sp0); cok[size_t(t)] = 1; }
                    }
                    if (r > 0) {
                        double sum = 0; int cntv = 0;
                        for (int t = 0; t < M; ++t) if (cok[size_t(t)] && pok[size_t(t)]) { sum += norm(cur[size_t(t)] - prev[size_t(t)]); ++cntv; }
                        if (!cntv) break;
                        s_acc += sum / cntv;
                    }
                    double cl = 0; int cv = 0;
                    for (int t = 0; t < M; ++t) if (cok[size_t(t)] && cok[size_t((t + 1) % M)]) { cl += norm(cur[size_t((t + 1) % M)] - cur[size_t(t)]); ++cv; }
                    prof_r.push_back(r); prof_s.push_back(s_acc); circ.push_back(cv ? cl * M / cv : 0);
                    prev = cur; pok = cok;
                }
                // the footprint: out to where the chart stops packing surface in (1.3x a flat cell), plus a cell
                const double cell = 0.5 * (cw + chh);
                int last = -1;
                for (size_t i = 1; i < prof_r.size(); ++i)
                    if ((prof_s[i] - prof_s[i - 1]) / (dr * cell) > 1.3) last = int(i);
                if (last > 0) rho_f = std::min(rho_max, prof_r[size_t(last)] + 1.0);
                if (std::getenv("CHISEL_LOCAL_DEBUG"))
                    for (size_t i = 0; i < prof_r.size(); i += 4)
                        std::printf("[local-debug] tip profile: %.1f cells -> %.3f out, girth %.3f (%.1f cells' worth)\n",
                                    prof_r[i], prof_s[i], circ[i], circ[i] / (0.5 * (cw + chh)));
                const double hb_t = hb / std::sqrt(o.detail > 0 ? o.detail : 1.0);
                if (rho_f >= 3.5) {
                    auto s_at = [&](double r) {   // surface length at chart radius r
                        size_t i = 1; while (i + 1 < prof_r.size() && prof_r[i] < r) ++i;
                        const double f = std::max(0.0, std::min(1.0, (r - prof_r[i - 1]) / (prof_r[i] - prof_r[i - 1])));
                        return prof_s[i - 1] + f * (prof_s[i] - prof_s[i - 1]);
                    };
                    const double s_f = s_at(rho_f);
                    // loops out from the tip, about hb_t apart on the sculpt: grid square j (2j+1 cells round the tip's
                    // cell) stays where the chart has it, s(j + 0.5) out; the gap to the next square gets the rings
                    // that space it out. Rings round one square stack for free, each square with some costs 4 pole
                    // pairs, so they are gathered into a few stacks (CHISEL_LOCAL_STACKS, default 2: 1 left the end coarse, 3+ crammed it), each at the
                    // square in the middle of its share. Squares past the patch's room squash against its edge.
                    const int J = int(std::floor(rho_f - 0.5));            // grid squares 0..J inside the footprint
                    hring.assign(size_t(J + 1), 0);
                    std::vector<int> want_r(size_t(J + 1), 0);
                    int tot_r = 0;
                    for (int j = 0; j <= J; ++j) {
                        const double gap = (j < J ? s_at(j + 1.5) : s_f) - s_at(j + 0.5);
                        want_r[size_t(j)] = std::max(0, int(std::lround(gap / hb_t)) - 1);
                        tot_r += want_r[size_t(j)];
                    }
                    const int P = std::max(1, std::min(J + 1, std::getenv("CHISEL_LOCAL_STACKS") ? std::atoi(std::getenv("CHISEL_LOCAL_STACKS")) : 2));
                    // where the rings go: loop k (k hb_t out) wants the square whose girth (8j + 6 quads) is the
                    // horn's there; each square's share = the loops that want it, less its own grid loop. The
                    // squares are cut into P runs of equal share; each run's rings stack on its best-wanted square
                    // (an average square could be far too wide for the narrow end: its cells crumpled there).
                    const bool by_girth = std::getenv("CHISEL_LOCAL_STACKGIRTH") != nullptr;   // dev: off, it sent them all out
                    if (tot_r > 0 && !by_girth) {   // each run's rings on the square at its middle, by ring count
                        int acc = 0, j0 = 0;
                        for (int p2 = 0; p2 < P; ++p2) {
                            const int end = int(std::lround(double(tot_r) * (p2 + 1) / P));
                            int j1 = j0, cnt2 = 0; double wsum = 0;
                            while (j1 <= J && (acc + cnt2 < end || p2 == P - 1)) { cnt2 += want_r[size_t(j1)]; wsum += double(j1) * want_r[size_t(j1)]; ++j1; }
                            if (cnt2 > 0) { hring[size_t(std::lround(wsum / cnt2))] += cnt2; hE += cnt2; }
                            acc += cnt2; j0 = j1;
                            if (j0 > J) break;
                        }
                    }
                    if (tot_r > 0 && by_girth) {
                        std::vector<double> share(size_t(J + 1), 0.0);
                        const int Nk = int(std::lround(s_f / hb_t));
                        for (int k = 1; k <= Nk; ++k) {
                            const double sk = std::min(s_f, k * hb_t);
                            size_t i = 1; while (i + 1 < prof_s.size() && prof_s[i] < sk) ++i;
                            const double f = std::max(0.0, std::min(1.0, (sk - prof_s[i - 1]) / std::max(1e-12, prof_s[i] - prof_s[i - 1])));
                            const double g = (circ[i - 1] + f * (circ[i] - circ[i - 1])) / hb_t;
                            share[size_t(std::max(0, std::min(J, int(std::lround((g - 6) / 8)))))] += 1;
                        }
                        double tot_s = 0;
                        for (auto& v : share) { v = std::max(0.0, v - 1); tot_s += v; }
                        if (tot_s <= 0) for (int j = 0; j <= J; ++j) { share[size_t(j)] = want_r[size_t(j)]; tot_s += want_r[size_t(j)]; }
                        double acc = 0; int j0 = 0, given = 0;
                        for (int p2 = 0; p2 < P && j0 <= J; ++p2) {
                            const double end = tot_s * (p2 + 1) / P;
                            int j1 = j0, best = j0; double got = 0;
                            while (j1 <= J && (acc + got < end - 1e-9 || p2 == P - 1)) {
                                if (share[size_t(j1)] > share[size_t(best)]) best = j1;
                                got += share[size_t(j1)]; ++j1;
                            }
                            const int n_r = p2 == P - 1 ? tot_r - given : int(std::lround(tot_r * got / tot_s));
                            if (n_r > 0) { hring[size_t(best)] += n_r; hE += n_r; given += n_r; }
                            acc += got; j0 = j1;
                        }
                    }
                    const int Nl = int(std::lround(s_f / hb_t));
                    for (int j = 0; j <= J; ++j) if (hring[size_t(j)]) { hlev++; core_want -= double(hring[size_t(j)]) * (8 * j + 8); }
                    std::printf("[local-lay] piece %d: tip in cell (%d %d), %.2f surface out to %.1f cells: %d loops wanted, %d grid squares + %d rings in %d stacks\n",
                                c, hcx, hcy, s_f, rho_f, Nl, J + 1, hE, hlev);
                    if (std::getenv("CHISEL_LOCAL_DEBUG")) {
                        std::printf("[local-debug] rings per square:");
                        for (int j = 0; j <= J; ++j) std::printf(" %d", hring[size_t(j)]);
                        std::printf("\n");
                    }
                } else rho_f = 0;
            }
        }
        if (hE > 0) ex = ey = 0;   // the tip's stacks are the piece's extra rows (the horn was what was short)
        chords::Fill dense;
        int nring = 0, ntrack = 0;
        if (ex + ey > 0 || hE > 0) {
            using V2c = chords::V2;
            const int a = cnt[0], bq = cnt[1];
            const int K = std::min(ex, ey) / 2, rv = (ex - 2 * K) / 2, rh = (ey - 2 * K) / 2;
            // gap g of a side with N lines sits between line g-1 and line g (g = 1..N-1); lines sharing a gap are
            // spread inside it in the order they were added (outer before inner where they nest)
            std::vector<std::vector<V2c>> loops;
            // per gap: (loop, point, 0/1 = x/y, 0/1 = the loop's low/high side, its width in gaps)
            using GE = std::array<int, 5>;
            std::vector<std::vector<GE>> gx(static_cast<size_t>(a)), gy(static_cast<size_t>(bq));
            auto put2 = [&](std::vector<std::vector<GE>>& G, int glo, int ghi, int loop, int p0, int p1, int p2, int p3, int xy) {
                G[size_t(glo)].push_back({loop, p0, xy, 0, ghi - glo}); G[size_t(glo)].push_back({loop, p1, xy, 0, ghi - glo});
                G[size_t(ghi)].push_back({loop, p2, xy, 1, ghi - glo}); G[size_t(ghi)].push_back({loop, p3, xy, 1, ghi - glo});
            };
            const int Gx = (a - 1) / 2, Gy = (bq - 1) / 2;
            // rings: ring k (outer first) in the k-th gap in from each side, a band K gaps wide; when the band would
            // pass the middle, several share a gap
            const double bandf = std::getenv("CHISEL_LOCAL_BAND") ? std::atof(std::getenv("CHISEL_LOCAL_BAND")) : 0.1;
            const int Bw = std::max(1, int(std::ceil(K * bandf)));
            const int Bx = std::min(Gx, Bw), By = std::min(Gy, Bw);
            for (int k = 0; k < K; ++k) {
                const int ix = 1 + int(int64_t(k) * Bx / std::max(1, K)), iy = 1 + int(int64_t(k) * By / std::max(1, K));
                if (ix > Gx || iy > Gy) break;
                const int L = int(loops.size());
                loops.push_back(std::vector<V2c>(4));
                // corners: 0 (left, bottom) 1 (right, bottom) 2 (right, top) 3 (left, top)
                put2(gx, ix, a - ix, L, 0, 3, 1, 2, 0);
                put2(gy, iy, bq - iy, L, 0, 1, 2, 3, 1);
                ++nring;
            }
            const int bandx = nring ? 1 + int(int64_t(nring - 1) * Bx / std::max(1, K)) + 1 : 1;
            const int bandy = nring ? 1 + int(int64_t(nring - 1) * By / std::max(1, K)) + 1 : 1;
            // racetracks round grid line p (sides in gaps p and p+1), their ends just inside the rings, nested ones
            // ending further out; spread over the lines away from the corners
            auto tracks = [&](int r, int N, int band, int Nother, int bandother, bool vert) {
                if (r <= 0 || N < 4) return;
                const int lo = std::max(1, band - 1), hi = N - 1 - lo;      // lines lo..hi-1 (gaps lo..hi stay inside)
                if (hi <= lo) return;
                std::vector<int> per(static_cast<size_t>(N), 0);
                for (int t = 0; t < r; ++t) per[size_t(lo + int(int64_t(2 * t + 1) * (hi - lo) / (2 * r)))]++;
                const int G2 = (Nother - 1) / 2;
                for (int p2 = lo; p2 < hi; ++p2)
                    for (int l = per[size_t(p2)] - 1; l >= 0; --l) {          // outer first
                        const int ge = std::min(G2, bandother + l + (p2 & 1));
                        if (ge < 1) continue;
                        const int L = int(loops.size());
                        loops.push_back(std::vector<V2c>(4));
                        auto& GA = vert ? gx : gy; auto& GB = vert ? gy : gx;
                        const int ca = vert ? 0 : 1, cb = vert ? 1 : 0;
                        // around line p2: low side in gap p2 - l, high side in gap p2 + 1 + l
                        const int glo = std::max(1, p2 - l), ghi = std::min(N - 1, p2 + 1 + l);
                        put2(GA, glo, ghi, L, 0, 3, 1, 2, ca);
                        put2(GB, ge, Nother - ge, L, 0, 1, 2, 3, cb);
                        ++ntrack;
                    }
            };
            if (!hE) {
                tracks(rv, a, bandx, bq, bandy, true);
                tracks(rh, bq, bandy, a, bandx, false);
            }
            for (int j = int(hring.size()) - 1; j >= 0; --j)   // the tip's rings (2c), outer squares first
                for (int r = 0; r < hring[size_t(j)]; ++r) {
                    const int L = int(loops.size());
                    loops.push_back(std::vector<V2c>(4));
                    put2(gx, std::max(1, hcx - j), std::min(a - 1, hcx + j + 1), L, 0, 3, 1, 2, 0);
                    put2(gy, std::max(1, hcy - j), std::min(bq - 1, hcy + j + 1), L, 0, 1, 2, 3, 1);
                }
            for (int pass = 0; pass < 2; ++pass) {
                auto& G = pass ? gy : gx; const int N = pass ? bq : a;
                for (int g = 1; g < N; ++g) {
                    // loops ending here (high sides) below loops starting here (low sides), so neighbours don't
                    // overlap; nested ones: the wider loop outside on both sides
                    auto& v = G[size_t(g)];
                    std::vector<std::array<int, 3>> owners;   // (side, +-width, +-loop: loops nest in the order made)
                    for (const auto& e : v) {
                        const std::array<int, 3> k{e[3], e[3] ? e[4] : -e[4], e[3] ? -e[0] : e[0]};
                        if (std::find(owners.begin(), owners.end(), k) == owners.end()) owners.push_back(k);
                    }
                    std::sort(owners.begin(), owners.end());
                    const int cntg = int(owners.size());
                    for (int j = 0; j < cntg; ++j) {
                        const double crd = ((g - 0.5) + (j + 1.0) / (cntg + 1.0)) / N;
                        for (const auto& e : v) if (e[0] == std::abs(owners[size_t(j)][2]) && e[3] == owners[size_t(j)][0]) {
                            V2c& P = loops[size_t(e[0])][size_t(e[1])];
                            (e[2] ? P.y : P.x) = crd;
                        }
                    }
                }
            }
            for (auto& L : loops) {   // counter-clockwise: corners 0..3 = (lo,lo) (hi,lo) (hi,hi) (lo,hi)
                double ar = 0;
                for (size_t i = 0; i < L.size(); ++i) ar += L[i].x * L[(i + 1) % L.size()].y - L[(i + 1) % L.size()].x * L[i].y;
                if (ar < 0) std::reverse(L.begin(), L.end());
            }
            std::vector<chords::Chord> base;
            chords::chord_plan(cnt, chords::N4{0, 0, 0, 0}, chords::N4{0, 0, 0, 0}, base);
            bool okd = chords::build(cnt, base, dense, &loops);
            int bad_b = 0, bad_i = 0;
            if (okd) {
                const auto sc = chords::score(dense);
                bad_b = std::get<0>(sc);
                std::vector<char> isb(dense.UV.size(), 0);
                for (const auto& kv : dense.bnd) isb[size_t(kv.second)] = 1;
                for (size_t v = 0; v < dense.UV.size(); ++v) if (!isb[v] && (dense.val[v] < 3 || dense.val[v] > 5)) ++bad_i;
                okd = bad_b + bad_i == 0;
            }
            if (std::getenv("CHISEL_LOCAL_DEBUG")) {
                std::printf("[local-debug] build %s, bad border %d, bad inside %d\n", okd ? "ok" : "FAILED", bad_b, bad_i);
                for (size_t L = 0; L < loops.size(); ++L) {
                    std::printf("[local-debug] loop %zu:", L);
                    for (const auto& P : loops[L]) std::printf(" (%.4f %.4f)", P.x, P.y);
                    std::printf("\n");
                }
            }
            if (!okd) {
                std::printf("[local-lay] piece %d: %d rings + %d racetracks + %d tip rings didn't build, plain grid instead\n", c, nring, ntrack, hE);
                nring = ntrack = hE = 0; dense = chords::Fill();
            }
        }
        const chords::Fill& fl = !dense.UV.empty() ? dense : kturn > 0 ? turned : fb.fill;
        st.rings += nring + hE; st.tracks += ntrack;
        // the fill's points: its border is the inner loop, the rest new
        std::vector<int> fid(fl.UV.size(), -1);
        for (const auto& kv : fl.bnd) {
            const int k = kv.first.first, i = kv.first.second;
            fid[size_t(kv.second)] = inner_id((Q[k] + i) % ni);
        }
        int np = o.support ? n + ni : n;
        for (size_t i = 0; i < fid.size(); ++i) if (fid[i] < 0) fid[i] = np++;
        std::vector<V2> dom(static_cast<size_t>(np));
        for (size_t i = 0; i < fid.size(); ++i)
            if (fid[i] >= n) dom[size_t(fid[i])] = V2{del + (DW - 2 * del) * fl.UV[i].x, del + (DH - 2 * del) * fl.UV[i].y};
        // 3b. a tip's loops (2c), evenly along the horn: every loop round the tip's cell inside the footprint (grid
        //     and stack alike, each a Chebyshev square) is moved out or in on the chart so that, on the sculpt, they
        //     are evenly spaced from the tip; the middle cell lands on the tip; outside the footprint nothing moves
        if (rho_f > 0 && std::getenv("CHISEL_LOCAL_WARP")) {   // dev: off (the relax spreads them better)
            auto rho_of = [&](const V2& d) { return std::max(std::fabs(d.x - hc0.x) / cw, std::fabs(d.y - hc0.y) / chh); };
            std::vector<double> lv;
            for (int i = n; i < np; ++i) { const double r = rho_of(dom[size_t(i)]); if (r > 1e-9 && r < rho_f) lv.push_back(r); }
            std::sort(lv.begin(), lv.end());
            std::vector<double> lev;
            for (double r : lv) if (lev.empty() || r - lev.back() > 1e-6) lev.push_back(r);
            const double s_f = [&] {
                size_t i = 1; while (i + 1 < prof_r.size() && prof_r[i] < rho_f) ++i;
                const double f = std::max(0.0, std::min(1.0, (rho_f - prof_r[i - 1]) / (prof_r[i] - prof_r[i - 1])));
                return prof_s[i - 1] + f * (prof_s[i] - prof_s[i - 1]);
            }();
            const int mL = int(lev.size());
            std::vector<double> lev2(lev.size());
            for (int i = 0; i < mL; ++i) {   // level i's surface length, back to a chart radius
                const double st_ = s_f * (i + 0.5) / (mL + 0.5);
                size_t j = 1; while (j + 1 < prof_s.size() && prof_s[j] < st_) ++j;
                const double f = std::max(0.0, std::min(1.0, (st_ - prof_s[j - 1]) / std::max(1e-12, prof_s[j] - prof_s[j - 1])));
                lev2[size_t(i)] = prof_r[j - 1] + f * (prof_r[j] - prof_r[j - 1]);
            }
            for (int i = 1; i < mL; ++i) lev2[size_t(i)] = std::max(lev2[size_t(i)], lev2[size_t(i - 1)] + 1e-4);
            auto W = [&](double r) {
                if (r >= rho_f) return r;
                const auto it = std::lower_bound(lev.begin(), lev.end(), r - 1e-9);
                const size_t i = size_t(it - lev.begin());
                const double r0 = i ? lev[i - 1] : 0.0, r1 = i < lev.size() ? lev[i] : rho_f;
                const double w0 = i ? lev2[i - 1] : 0.0, w1 = i < lev.size() ? lev2[i] : rho_f;
                return w0 + (w1 - w0) * (r - r0) / std::max(1e-12, r1 - r0);
            };
            const V2 shift{tipd.x - hc0.x, tipd.y - hc0.y};
            for (int i = n; i < np; ++i) {
                V2& d = dom[size_t(i)];
                const double r = rho_of(d);
                if (r >= rho_f) continue;
                const double r2 = W(r), k = r > 1e-12 ? r2 / r : 0.0, t = 1.0 - r2 / rho_f;
                d = V2{hc0.x + (d.x - hc0.x) * k + shift.x * t, hc0.y + (d.y - hc0.y) * k + shift.y * t};
            }
        }
        for (const auto& fq : fl.Q) quads.push_back({fid[size_t(fq[0])], fid[size_t(fq[1])], fid[size_t(fq[2])], fid[size_t(fq[3])]});
        if (n1) {
            std::vector<V2> bdom(static_cast<size_t>(n));
            for (const auto& bp : border) {
                const auto it = bidx.find(bp.first);
                if (it != bidx.end()) bdom[size_t(it->second)] = bp.second;
            }
            const int base = np;
            np += n1;
            dom.resize(size_t(np));
            for (int e = 0; e < n1; ++e) {
                const auto& kk = l1kids[size_t(e)];
                const V2 a = dom[size_t(kk[0])], z = dom[size_t(kk[1])], b = bdom[size_t(l1par[size_t(e)])];
                dom[size_t(base + e)] = V2{0.5 * b.x + 0.25 * (a.x + z.x), 0.5 * b.y + 0.25 * (a.y + z.y)};
            }
            for (auto& qd : quads) for (int& v : qd) if (v < 0) v = base + (-1 - v);
        }
        // 4. onto the old surface, then relax there with B pinned
        std::vector<V3> X(static_cast<size_t>(np));
        std::vector<SP> spt(static_cast<size_t>(np));
        for (int i = 0; i < n; ++i) X[size_t(i)] = S.V[size_t(Lp.v[size_t(i)])];
        for (int i = n; i < np; ++i) {
            spt[size_t(i)] = ch.eval(dom[size_t(i)]);
            X[size_t(i)] = spt[size_t(i)].f >= 0 ? S.at(spt[size_t(i)]) : S.project_exact(X[size_t(i)]);
        }
        {
            std::vector<std::vector<int>> nb(static_cast<size_t>(np)), vq(static_cast<size_t>(np));
            for (size_t qi = 0; qi < quads.size(); ++qi)
                for (int k = 0; k < 4; ++k) {
                    const int a = quads[qi][size_t(k)], c2 = quads[qi][size_t((k + 1) % 4)];
                    nb[size_t(a)].push_back(c2); nb[size_t(c2)].push_back(a); vq[size_t(a)].push_back(int(qi));
                }
            for (auto& v : nb) { std::sort(v.begin(), v.end()); v.erase(std::unique(v.begin(), v.end()), v.end()); }
            const int rounds = o.relax >= 0 ? o.relax : relax_rounds(int(quads.size()));
            // tips (LocalOptions::tip_deficit): a flat end and a Lloyd pull (TipPull)
            TipPull tp;
            std::vector<char> held(static_cast<size_t>(np), 0);
            if (!tips.empty()) {
                std::vector<V3> tv, tvn;
                std::vector<char> mov(static_cast<size_t>(np), 0);
                for (int v = n; v < np; ++v) mov[size_t(v)] = 1;
                const double hq = quad_edge_median(X, quads);
                // with the tip's rows (2c) the end is the middle cell of its squares: the quad holding that cell's
                // middle on the domain (the nearest laid quad can be one of a stack's, and pinning that tangles it)
                int mid_q = -1;
                if (rho_f > 0)
                    for (size_t qi = 0; qi < quads.size() && mid_q < 0; ++qi) {
                        const auto& q = quads[qi];
                        bool in = true, anyb = false;
                        for (int k = 0; k < 4 && in; ++k) {
                            if (q[size_t(k)] < n) { anyb = true; break; }
                            const V2 a = dom[size_t(q[size_t(k)])], b2 = dom[size_t(q[size_t((k + 1) % 4)])];
                            const double cr = (b2.x - a.x) * (hc0.y - a.y) - (b2.y - a.y) * (hc0.x - a.x);
                            in = cr >= 0;
                        }
                        if (!anyb && in) mid_q = int(qi);
                    }
                for (size_t ti = 0; ti < tips.size(); ++ti) {
                    const int t = tips[ti];
                    tv.push_back(S.V[size_t(t)]);
                    tvn.push_back(tip_normal(S, tv.back(), S.N[size_t(t)], pfaces[size_t(c)], hq));
                    if (!std::getenv("CHISEL_LOCAL_NOCAP")) tip_cap(S, tv.back(), tvn.back(), hq, quads, mov, X, spt, held, ti == 0 ? mid_q : -1);
                }
                std::vector<int> movable;
                for (int v = n; v < np; ++v) if (!held[size_t(v)]) movable.push_back(v);
                // with the tip's rows the flat end alone holds the length and the pull tangled the end (margins 0-3
                // of the diagonal pull: 40-76 folded quads round the end with it, 7 without), so it is for tips
                // without rows only
                if (rho_f <= 0 && !std::getenv("CHISEL_LOCAL_NOPULL")) tp.init(S, tv, tvn, pfaces[size_t(c)], hq, X, movable);
            }
            std::vector<int> tpi(tp.empty() ? 0 : static_cast<size_t>(np), -1);
            for (size_t i = 0; i < tp.pts.size(); ++i) tpi[size_t(tp.pts[i])] = int(i);
            std::vector<double> Aq(quads.size()); std::vector<V3> cq(quads.size()), Xn(static_cast<size_t>(np));
            std::vector<SP> spn(static_cast<size_t>(np));
            // Sized relax (LocalOptions::sized = D rings): each quad's area pull divided by its target area, B's cell
            // by B up to the lay's cell D rings in
            std::vector<double> Tq(quads.size(), 1.0);
            {
                const double sz = o.detail > 0 && o.detail < 1 ? 1.0 / std::sqrt(o.detail) : 1.0;
                int D = o.sized;
                if (const char* e = std::getenv("CHISEL_LOCAL_SIZED")) D = std::atoi(e);
                if (D > 0 && sz > 1.05) {
                    std::vector<int> dv(static_cast<size_t>(np), -1), fr;
                    for (int v = 0; v < n; ++v) { dv[size_t(v)] = 0; fr.push_back(v); }
                    for (size_t h = 0; h < fr.size(); ++h)
                        for (int w : nb[size_t(fr[h])]) if (dv[size_t(w)] < 0) { dv[size_t(w)] = dv[size_t(fr[h])] + 1; fr.push_back(w); }
                    for (size_t i = 0; i < quads.size(); ++i) {
                        double d = 0; for (int v : quads[i]) d += std::max(0, dv[size_t(v)]);
                        const double t = std::min(1.0, std::max(0.0, (0.25 * d - 0.5) / D));
                        Tq[i] = 1.0 + (sz * sz - 1.0) * t;
                    }
                }
            }
            for (int it = 0; it < rounds; ++it) {
                if ((it & 7) == 0) yield_point();
                if (!tp.empty()) tp.assign(X);
                par_for(int(quads.size()), [&](int a0, int a1) {
                    for (int i = a0; i < a1; ++i) {
                        const auto& qq = quads[size_t(i)];
                        Aq[size_t(i)] = quad_area(X, qq);
                        cq[size_t(i)] = (X[size_t(qq[0])] + X[size_t(qq[1])] + X[size_t(qq[2])] + X[size_t(qq[3])]) * 0.25;
                    }
                });
                par_for(np - n, [&](int a0, int a1) {
                    for (int v = n + a0; v < n + a1; ++v) {
                        const V3 x = X[size_t(v)];
                        const SP& p = spt[size_t(v)];
                        if (held[size_t(v)]) { Xn[size_t(v)] = x; spn[size_t(v)] = p; continue; }
                        const V3& nn = p.f >= 0 ? S.fn[size_t(p.f)] : S.N[size_t(S.tree.nearest(x))];
                        V3 s{}; for (int w : nb[size_t(v)]) s = s + X[size_t(w)];
                        V3 mv = s * (1.0 / double(nb[size_t(v)].size())) - x;
                        if (o.area_w > 0) {
                            V3 ws{}; double wa = 0;
                            for (int qi : vq[size_t(v)]) { const double aw = Aq[size_t(qi)] / Tq[size_t(qi)]; ws = ws + cq[size_t(qi)] * aw; wa += aw; }
                            if (wa > 0) mv = (1 - o.area_w) * mv + o.area_w * (ws * (1.0 / wa) - x);
                        }
                        if (!tp.empty() && tpi[size_t(v)] >= 0) {
                            const size_t i = size_t(tpi[size_t(v)]);
                            if (tp.w[i] > 0 && tp.lw[i] > 0) mv = (1 - tp.w[i]) * mv + tp.w[i] * (tp.lc[i] * (1.0 / tp.lw[i]) - x);
                        }
                        mv = mv - nn * dot(mv, nn);
                        if (p.f >= 0) { spn[size_t(v)] = S.walk(p, mv * 0.6); Xn[size_t(v)] = S.at(spn[size_t(v)]); }
                        else { spn[size_t(v)] = p; Xn[size_t(v)] = S.project(x + mv * 0.6); }
                    }
                });
                for (int v = n; v < np; ++v) { X[size_t(v)] = Xn[size_t(v)]; spt[size_t(v)] = spn[size_t(v)]; }
            }
        }
        // 4b. the traced lay's notch check, here too: its trace rejected for that fold, a piece came here and
        //     folded the same way (2026-12-14). A piece that does is left as the stroke left it. (Folds inside the
        //     fill aren't judged here: most straighten in the seam relax after; quad dyntopo checks after it.)
        {
            std::string fw;
            // a quad over a kept triangle at a notch of B: two B points a kept triangle joins, not B neighbours,
            // on one edge (or the split diagonal) of a new quad
            std::unordered_map<int, int> bid;
            for (int j = 0; j < n; ++j) bid[Lp.v[size_t(j)]] = j;
            std::vector<char> inp(m.F.size() / 3, 0);
            for (int t : pfaces[size_t(c)]) inp[size_t(t)] = 1;
            std::set<std::pair<int, int>> kept;
            for (size_t t = 0; t < inp.size(); ++t) {
                if (inp[t]) continue;
                int p3[3];
                for (int k = 0; k < 3; ++k) { auto it = bid.find(m.F[3 * t + size_t(k)]); p3[k] = it == bid.end() ? -1 : it->second; }
                for (int k = 0; k < 3; ++k)
                    if (p3[k] >= 0 && p3[(k + 1) % 3] >= 0) kept.insert({std::min(p3[k], p3[(k + 1) % 3]), std::max(p3[k], p3[(k + 1) % 3])});
            }
            static const int kPairs[5][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {0, 2}};
            for (size_t qi = 0; qi < quads.size() && fw.empty(); ++qi)
                for (const auto& pr : kPairs) {
                    const int x = std::min(quads[qi][size_t(pr[0])], quads[qi][size_t(pr[1])]), y = std::max(quads[qi][size_t(pr[0])], quads[qi][size_t(pr[1])]);
                    if (y >= n || y - x == 1 || y - x == n - 1 || !kept.count({x, y})) continue;
                    fw = "a quad folded onto a kept one at a notch of the border";
                    break;
                }
            if (!fw.empty()) {
                ++st.skipped;
                std::snprintf(why, sizeof why, "piece %d: one patch folds (%s), left as it is", c, fw.c_str());
                std::printf("[local-lay] %s\n", why);
                st.why += (st.why.empty() ? "" : "; ") + std::string(why);
                continue;
            }
        }
        // 5. stitch (B keeps its ids, new points take R's old inside ids first, then append)
        stitch(c, Lp.v, X, spt, quads, hb);
        st.corners_out += c_out; st.corners_in += c_in;
        if (kturn) std::printf("[local-lay] piece %d: %d rows turn at each corner (%d in from it), core %d x %d\n", c, kturn, turn_offs, cnt[0] - 2 * kturn, cnt[1] - 2 * kturn);
        std::printf("[local-lay] piece %d: border %d -> support loop %s (%d out / %d in corner quads), inner loop %d, patch sides %d %d %d %d (%s), %d rings + %d racetracks inside, %zu quads (wanted %d), %d new points\n",
                    c, n, o.support ? "on" : "off", c_out, c_in, ni, cnt[0], cnt[1], cnt[2], cnt[3],
                    cnt[0] == cnt[2] && cnt[1] == cnt[3] ? "grid" : "with pole pairs", nring, ntrack, quads.size(), want, np - n);
    }
    // output, slot-stable: new triangles into the laid pieces' old slots, then appended; with fewer, the last
    // triangles move down into the gaps (their content unchanged)
    out.V = std::move(Vout);
    out.F = m.F; out.quad_diag = m.quad_diag;
    std::vector<int> freed;
    for (int t = 0; t < nt; ++t) { const int cc = b.comp[size_t(t)]; if (cc >= 0 && laidp[size_t(cc)]) freed.push_back(t); }
    std::vector<char> is_new;
    {
        const size_t nn = Dnew.size();
        size_t k = 0;
        for (; k < nn && k < freed.size(); ++k) {
            const int t = freed[k];
            for (int j = 0; j < 3; ++j) out.F[size_t(3 * t + j)] = Fnew[3 * k + size_t(j)];
            out.quad_diag[size_t(t)] = Dnew[k];
        }
        for (; k < nn; ++k) {
            out.F.insert(out.F.end(), Fnew.begin() + 3 * long(k), Fnew.begin() + 3 * long(k) + 3);
            out.quad_diag.push_back(Dnew[k]);
        }
        is_new.assign(out.quad_diag.size(), 0);
        for (size_t j = 0; j < nn && j < freed.size(); ++j) is_new[size_t(freed[j])] = 1;
        for (size_t j = freed.size(); j < out.quad_diag.size(); ++j) if (j >= size_t(nt)) is_new[j] = 1;
        if (nn < freed.size()) {   // gaps: fill each (lowest first) with the last triangle, dropping gaps at the end
            std::vector<char> gap(out.quad_diag.size(), 0);
            for (size_t j = nn; j < freed.size(); ++j) gap[size_t(freed[j])] = 1;
            size_t lo = nn;
            while (true) {
                while (!out.quad_diag.empty() && gap[out.quad_diag.size() - 1]) {
                    gap.pop_back(); is_new.pop_back(); out.quad_diag.pop_back(); out.F.resize(out.F.size() - 3);
                }
                while (lo < freed.size() && (size_t(freed[lo]) >= out.quad_diag.size() || !gap[size_t(freed[lo])])) ++lo;
                if (lo >= freed.size()) break;
                const size_t dst = size_t(freed[lo]), src = out.quad_diag.size() - 1;
                for (int j = 0; j < 3; ++j) out.F[3 * dst + size_t(j)] = out.F[3 * src + size_t(j)];
                out.quad_diag[dst] = out.quad_diag[src]; is_new[dst] = is_new[src]; gap[dst] = 0;
                gap.pop_back(); is_new.pop_back(); out.quad_diag.pop_back(); out.F.resize(out.F.size() - 3);
            }
        }
    }
    {   // the laid quads as OBJ faces (save_obj_local writes a quad at its lower half)
        std::vector<int> om; local_mates(out, om);
        int face = 0;
        for (size_t t = 0; t < om.size(); ++t) {
            if (om[t] >= 0 && om[t] < int(t)) continue;
            if (is_new[t]) st.new_faces.push_back(face);
            ++face;
        }
    }
    // poles: faces round each vertex of the new quads (B's only means something when the whole mesh is quads)
    {
        std::vector<int> deg(out.V.size() / 3, 0);
        std::vector<int> om; local_mates(out, om);
        for (size_t t = 0; t < om.size(); ++t) if (om[t] < 0 || om[t] > int(t)) {
            for (int k = 0; k < 3; ++k) deg[size_t(out.F[3 * t + size_t(k)])]++;
            if (om[t] >= 0) for (int k = 0; k < 3; ++k) {   // the mate's corner off the diagonal
                const int w = out.F[3 * size_t(om[t]) + size_t(k)];
                bool shared = false;
                for (int j = 0; j < 3; ++j) shared |= out.F[3 * t + size_t(j)] == w;
                if (!shared) deg[size_t(w)]++;
            }
        }
        bool all_quads = true;
        for (int t = 0; t < nt && all_quads; ++t) all_quads = mate[size_t(t)] >= 0;
        for (int v : new_pts_all) st.poles_in += deg[size_t(v)] != 4;
        if (all_quads) for (int v : b_pts_all) st.poles_b += deg[size_t(v)] != 4;
        else st.poles_b = -1;
    }
    auto pct = [](std::vector<double> v, double q) { if (v.empty()) return 0.0; std::sort(v.begin(), v.end()); return v[size_t(q * double(v.size() - 1))]; };
    st.stretch_med = pct(stretches, 0.5); st.stretch_p90 = pct(stretches, 0.9);
    for (size_t i = 0; i < stretches.size(); ++i) st.bad += stretches[i] > 2.0 || leans[i] > 35.0;
    st.lean_med = pct(leans, 0.5); st.lean_p90 = pct(leans, 0.9);
    st.size_p10 = pct(sizes, 0.1); st.size_med = pct(sizes, 0.5); st.size_p90 = pct(sizes, 0.9);
    st.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - T0).count();
    return st.pieces > 0;
}

} // namespace patch_layout

namespace patch_layout {
// Lower is better: share of quads stretched past 2:1 or leaning past 35 degrees (%), poles inside per sqrt(quads),
// and how far the count is from the one wanted.
double local_score(const LocalStats& s) {
    if (s.quads <= 0) return 1e300;
    const double q = double(s.quads), t = double(std::max(s.target_quads, 1));
    return 100.0 * s.bad / q + 50.0 * s.poles_in / std::sqrt(q) + 30.0 * std::fabs(std::log(q / t));
}
// With the trace on, both ways are laid: the traced one (C2) and one patch per piece (C1/C3). The trace wins rings
// and long shapes; a plain round region comes out cleaner as one patch (2026-12-06: disk 4 poles vs 48). More
// pieces laid wins outright, else the lower local_score. Dev: CHISEL_LOCAL_PICK=1 one patch, 2 traced.
bool local_lay(const LocalMesh& m, const std::vector<char>& in_r, const LocalBorder& b, const LocalOptions& o,
               LocalMesh& out, LocalStats& st) {
    if (!o.trace || !o.count_solver) return local_lay_once(m, in_r, b, o, out, st);
    const int pick = std::getenv("CHISEL_LOCAL_PICK") ? std::atoi(std::getenv("CHISEL_LOCAL_PICK")) : 0;
    LocalOptions o1 = o; o1.trace = false;
    if (pick == 1) return local_lay_once(m, in_r, b, o1, out, st);
    if (pick == 2) return local_lay_once(m, in_r, b, o, out, st);
    LocalMesh out1, out2; LocalStats s1, s2;
    std::printf("[local-lay] one patch per piece:\n");
    const bool ok1 = local_lay_once(m, in_r, b, o1, out1, s1);
    std::printf("[local-lay] traced:\n");
    const bool ok2 = local_lay_once(m, in_r, b, o, out2, s2);
    const double c1 = ok1 ? local_score(s1) : 1e300, c2 = ok2 && s2.traced ? local_score(s2) : 1e300;
    bool two = ok2 && s2.traced && (!ok1 || s2.pieces > s1.pieces || (s2.pieces == s1.pieces && c2 < c1));
    std::printf("[local-lay] pick: one patch %s (score %.1f: %d bad quads of %d, %d poles inside, %d wanted) vs traced %s"
                " (score %.1f: %d bad of %d, %d poles, %d wanted): %s\n",
                ok1 ? "ok" : "failed", ok1 ? c1 : 0.0, s1.bad, s1.quads, s1.poles_in, s1.target_quads,
                ok2 ? (s2.traced ? "ok" : "no piece traced") : "failed", s2.traced ? c2 : 0.0, s2.bad, s2.quads, s2.poles_in, s2.target_quads,
                two ? "TRACED" : "ONE PATCH");
    if (two) { out = std::move(out2); st = std::move(s2); return ok2; }
    out = std::move(out1); st = std::move(s1); return ok1;
}

// The seam blend after a lay (masked remesh; quad dyntopo has its own on the app's mesh): the laid points, B's,
// and `rings` rings of kept points past B are relaxed together, each kept ring moving less, every round back onto
// `before`'s surface. The new topology still stops at B; only points slide, so the first rows either side of the
// seam even out instead of bunching (a masked re-lay's new grid met the kept rows squeezed, 2026-12-14).
// edge_only: the mask edge evened out before a remesh (local_ease_edge): the inside moves by rings too, not all of it.
static int seam_relax(const LocalMesh& before, const std::vector<char>& in_r, LocalMesh& after, int rounds, int rings, bool no_folds, int& left, bool edge_only = false) {
    left = 0;
    const size_t ntb = before.F.size() / 3, nta = after.F.size() / 3, nv = after.V.size() / 3;
    if (rounds <= 0 || in_r.size() != ntb || nta == 0) return 0;
    auto tkey = [](const int32_t* f) {
        int a = f[0], b2 = f[1], c = f[2];
        if (a > b2) std::swap(a, b2);
        if (b2 > c) std::swap(b2, c);
        if (a > b2) std::swap(a, b2);
        return (uint64_t(uint32_t(a)) << 42) ^ (uint64_t(uint32_t(b2)) << 21) ^ uint64_t(uint32_t(c));
    };
    std::unordered_set<uint64_t> keptt;
    for (size_t t = 0; t < ntb; ++t) if (!in_r[t]) keptt.insert(tkey(&before.F[3 * t]));
    // faces: quads (mates paired) and lone triangles, as the app draws them
    std::vector<int> mate; local_mates(after, mate);
    std::vector<std::vector<int>> faces; std::vector<char> laidf;
    for (size_t t = 0; t < nta; ++t) {
        const int u = mate[t];
        if (u >= 0 && size_t(u) < t) continue;
        std::vector<int> f(after.F.begin() + long(3 * t), after.F.begin() + long(3 * t + 3));
        bool laid = !keptt.count(tkey(&after.F[3 * t]));
        if (u >= 0) {
            for (int k = 0; k < 3; ++k) {
                const int v = after.F[3 * size_t(u) + size_t(k)];
                if (std::find(f.begin(), f.end(), v) == f.end()) { f.insert(f.begin() + 2, v); break; }   // order is only for the centroid
            }
            laid = laid || !keptt.count(tkey(&after.F[3 * size_t(u)]));
        }
        faces.push_back(std::move(f)); laidf.push_back(laid ? 1 : 0);
    }
    std::vector<std::vector<int>> vfs(nv);
    for (size_t f = 0; f < faces.size(); ++f) for (int v : faces[f]) vfs[size_t(v)].push_back(int(f));
    std::vector<float> w(nv, -1.f);   // per point: share of the way to the middle each round, < 0 = stays
    std::vector<int> front;
    for (size_t v = 0; v < nv; ++v) {
        bool on_laid = false, on_kept = false;
        for (int f : vfs[v]) (laidf[size_t(f)] ? on_laid : on_kept) = true;
        if (on_laid && (on_kept || !edge_only)) { w[v] = 0.5f; if (on_kept) front.push_back(int(v)); }
    }
    for (int r = 1; r <= rings; ++r) {
        std::vector<int> next;
        for (int v : front) for (int f : vfs[size_t(v)]) for (int u : faces[size_t(f)])
            if (w[size_t(u)] < 0) { w[size_t(u)] = 0.5f * (1.f - float(r) / float(rings + 1)); next.push_back(u); }
        front.swap(next);
    }
    std::vector<int> mv;
    for (size_t v = 0; v < nv; ++v) if (w[v] > 0) mv.push_back(int(v));
    if (mv.empty()) return 0;
    Graph g; g.V = before.V; g.F = before.F;
    Surf S; S.init(g);
    std::vector<V3> nx(mv.size());
    auto P = [&](int v) { return V3{after.V[3 * size_t(v)], after.V[3 * size_t(v) + 1], after.V[3 * size_t(v) + 2]}; };
    // The fold check: the triangle pairs across every edge near a moving point. In a crease the nearest surface can be
    // the opposite wall, and long thin quads cross over each other on their way to the middle.
    std::vector<std::array<int, 2>> pairs; std::vector<char> folded; std::vector<V3> was;
    auto tri_n = [&](int t) {
        const V3 a = P(after.F[3 * size_t(t)]), b = P(after.F[3 * size_t(t) + 1]), c = P(after.F[3 * size_t(t) + 2]);
        return cross(b - a, c - a);
    };
    auto is_fold = [&](const std::array<int, 2>& p) { return dot(tri_n(p[0]), tri_n(p[1])) < 0; };
    {
        std::unordered_map<uint64_t, int> open;
        for (size_t t = 0; t < nta; ++t) {
            bool near = false;
            for (int k = 0; k < 3; ++k) near = near || w[size_t(after.F[3 * t + size_t(k)])] > 0;
            if (!near) for (int k = 0; k < 3 && !near; ++k) for (int f : vfs[size_t(after.F[3 * t + size_t(k)])])
                for (int u : faces[size_t(f)]) near = near || w[size_t(u)] > 0;
            if (!near) continue;
            for (int k = 0; k < 3; ++k) {
                const int a = after.F[3 * t + size_t(k)], b = after.F[3 * t + size_t((k + 1) % 3)];
                const uint64_t key = (uint64_t(uint32_t(std::min(a, b))) << 32) | uint32_t(std::max(a, b));
                const auto it = open.find(key);
                if (it == open.end()) open.emplace(key, int(t));
                else pairs.push_back({it->second, int(t)});
            }
        }
        folded.resize(pairs.size());
        for (size_t i = 0; i < pairs.size(); ++i) folded[i] = is_fold(pairs[i]);
        was.resize(nv);
    }
    for (int round = 0; round < rounds; ++round) {
        if (no_folds) for (int v : mv) was[size_t(v)] = P(v);
        for (size_t i = 0; i < mv.size(); ++i) {
            const int v = mv[i];
            V3 c{}; int nc = 0;
            for (int f : vfs[size_t(v)]) {
                V3 fc{};
                for (int u : faces[size_t(f)]) fc = fc + P(u);
                c = c + fc * (1.0 / double(faces[size_t(f)].size())); ++nc;
            }
            const V3 x = P(v);
            nx[i] = nc ? x + (c * (1.0 / nc) - x) * double(w[size_t(v)]) : x;
        }
        for (size_t i = 0; i < mv.size(); ++i) {
            const SP sp = S.locate_exact(nx[i]);
            if (sp.f < 0) continue;
            const auto& t = S.F[size_t(sp.f)];
            const V3 y = S.V[size_t(t[0])] * sp.b[0] + S.V[size_t(t[1])] * sp.b[1] + S.V[size_t(t[2])] * sp.b[2];
            const int v = mv[i];
            after.V[3 * size_t(v)] = y.x; after.V[3 * size_t(v) + 1] = y.y; after.V[3 * size_t(v) + 2] = y.z;
        }
        if (!no_folds) continue;
        auto back = [&](int v) {
            const V3 o = was[size_t(v)];
            after.V[3 * size_t(v)] = o.x; after.V[3 * size_t(v) + 1] = o.y; after.V[3 * size_t(v) + 2] = o.z;
        };
        bool made = true;
        for (int pass = 0; pass < 12 && made; ++pass) {   // taking one back can fold the next one over
            made = false;
            for (size_t i = 0; i < pairs.size(); ++i) {
                if (folded[i] || !is_fold(pairs[i])) continue;
                made = true;
                for (int t : pairs[i]) for (int k = 0; k < 3; ++k) {
                    const int v = after.F[3 * size_t(t) + size_t(k)];
                    if (w[size_t(v)] > 0) back(v);
                }
            }
        }
        if (made) { for (int v : mv) back(v); break; }
        for (size_t i = 0; i < pairs.size(); ++i) folded[i] = is_fold(pairs[i]);
    }
    for (const auto& p : pairs) left += is_fold(p);
    return int(mv.size());
}

int local_seam_relax(const LocalMesh& before, const std::vector<char>& in_r, LocalMesh& after, int rounds, int rings, bool no_folds) {
    int left = 0;
    if (!no_folds) return seam_relax(before, in_r, after, rounds, rings, false, left);
    // Free first: quads crossing for a round or two is how it irons out most folds of the lay (taking every crossing
    // back left 10-140 of them on lays that come out with none). Only when folds are left, the careful one as well.
    const std::vector<double> v0 = after.V;
    const int n = seam_relax(before, in_r, after, rounds, rings, false, left);
    if (left == 0) return n;
    std::vector<double> v1 = v0;
    v1.swap(after.V);
    int left2 = 0;
    seam_relax(before, in_r, after, rounds, rings, true, left2);
    std::printf("[seam-blend] folds left: %d blended freely, %d with crossings taken back: %s\n", left, left2, left2 < left ? "the second" : "the first");
    if (left2 >= left) after.V.swap(v1);
    return n;
}

int local_ease_edge(size_t nv, const std::function<void(size_t, double*)>& at, const int32_t* F, size_t nt, const uint8_t* quad_diag,
                    const char* in_r, int rounds, int rings, bool hold_x0, std::vector<uint32_t>& moved, std::vector<double>& pos) {
    moved.clear(); pos.clear();
    // Only a band of triangles round the edge is looked at: far more rings than move, so nothing near its own rim does.
    std::vector<uint8_t> side(nv, 0);
    for (size_t t = 0; t < nt; ++t) for (int k = 0; k < 3; ++k) side[size_t(F[3 * t + size_t(k)])] |= in_r[t] ? 1 : 2;
    std::vector<uint8_t> near(nv, 0);
    bool any = false;
    for (size_t v = 0; v < nv; ++v) if (side[v] == 3) { near[v] = 1; any = true; }
    if (!any) return 0;
    std::vector<uint8_t> band(nt, 0);
    std::vector<uint32_t> tris, fresh;
    for (int r = 0; r < 2 * (rings + 1) + 1; ++r) {   // a quad's far corner is two triangles away
        fresh.clear();
        for (size_t t = 0; t < nt; ++t) {
            if (band[t] || !(near[size_t(F[3 * t])] | near[size_t(F[3 * t + 1])] | near[size_t(F[3 * t + 2])])) continue;
            band[t] = 1; fresh.push_back(uint32_t(t));
        }
        for (uint32_t t : fresh) for (int k = 0; k < 3; ++k) near[size_t(F[3 * size_t(t) + size_t(k)])] = 1;
        tris.insert(tris.end(), fresh.begin(), fresh.end());
    }
    std::sort(tris.begin(), tris.end());
    LocalMesh m;
    std::vector<int32_t> id(nv, -1);
    std::vector<uint32_t> gid;
    std::vector<char> in;
    for (uint32_t t : tris) {
        for (int k = 0; k < 3; ++k) {
            const size_t v = size_t(F[3 * size_t(t) + size_t(k)]);
            if (id[v] < 0) {
                id[v] = int32_t(gid.size()); gid.push_back(uint32_t(v));
                double p[3]; at(v, p);
                m.V.insert(m.V.end(), p, p + 3);
            }
            m.F.push_back(id[v]);
        }
        m.quad_diag.push_back(quad_diag ? quad_diag[t] : 0xFF);
        in.push_back(in_r[t]);
    }
    const LocalMesh before = m;
    int left = 0;
    seam_relax(before, in, m, rounds, rings, true, left, true);
    double edge = 0;
    for (size_t t = 0; t < before.F.size() / 3; ++t) {
        const double* a = &before.V[3 * size_t(before.F[3 * t])]; const double* b = &before.V[3 * size_t(before.F[3 * t + 1])];
        edge += norm(V3{a[0] - b[0], a[1] - b[1], a[2] - b[2]});
    }
    edge /= double(std::max<size_t>(1, before.F.size() / 3));
    if (hold_x0) {
        // Mirror on: the slide follows each side's own triangles, and a quad's two halves needn't be split the same way on
        // both. Where every slid point had a twin that slid too, the two share the middle.
        const size_t n = gid.size();
        const double cell = 0.05 * edge;
        auto key = [&](double x, double y, double z) {
            auto q = [&](double c) { return uint64_t(int64_t(std::floor(c / cell)) & 0x1FFFFF); };
            return (q(x) << 42) | (q(y) << 21) | q(z);
        };
        auto slid = [&](size_t v) { return m.V[3 * v] != before.V[3 * v] || m.V[3 * v + 1] != before.V[3 * v + 1] || m.V[3 * v + 2] != before.V[3 * v + 2]; };
        std::unordered_multimap<uint64_t, uint32_t> grid;
        for (size_t v = 0; v < n; ++v) if (slid(v)) grid.emplace(key(before.V[3 * v], before.V[3 * v + 1], before.V[3 * v + 2]), uint32_t(v));
        std::vector<uint32_t> twin(n, UINT32_MAX);
        bool all = true;
        for (size_t v = 0; v < n && all; ++v) {
            if (!slid(v)) continue;
            const double* o = &before.V[3 * v];
            double best = cell * cell;
            for (int c = 0; c < 27; ++c) {
                const auto r = grid.equal_range(key(-o[0] + (c % 3 - 1) * cell, o[1] + (c / 3 % 3 - 1) * cell, o[2] + (c / 9 - 1) * cell));
                for (auto it = r.first; it != r.second; ++it) {
                    const double* q = &before.V[3 * size_t(it->second)];
                    const double d = (q[0] + o[0]) * (q[0] + o[0]) + (q[1] - o[1]) * (q[1] - o[1]) + (q[2] - o[2]) * (q[2] - o[2]);
                    if (d < best) { best = d; twin[v] = it->second; }
                }
            }
            all = twin[v] != UINT32_MAX;
        }
        for (size_t v = 0; v < n && all; ++v) if (twin[v] != UINT32_MAX && twin[twin[v]] != v) all = false;
        if (all) for (size_t v = 0; v < n; ++v) {
            const size_t u = twin[v];
            if (u == UINT32_MAX || u < v) continue;
            double* p = &m.V[3 * v]; double* q = &m.V[3 * u];
            const double x = 0.5 * (p[0] - q[0]), y = 0.5 * (p[1] + q[1]), z = 0.5 * (p[2] + q[2]);
            p[0] = x; q[0] = -x; p[1] = q[1] = y; p[2] = q[2] = z;   // on the plane it is its own twin: x = 0
        }
    }
    for (size_t v = 0; v < gid.size(); ++v) {
        double* p = &m.V[3 * v]; const double* o = &before.V[3 * v];
        if (hold_x0 && std::fabs(o[0]) <= 1e-3 * edge) p[0] = o[0];   // the mirror plane's own points stay on it
        if (p[0] == o[0] && p[1] == o[1] && p[2] == o[2]) continue;
        moved.push_back(gid[v]);
        pos.insert(pos.end(), p, p + 3);
    }
    return int(moved.size());
}

int unfold_spots(std::vector<double>& V, const std::vector<std::array<int, 4>>& faces, const std::vector<char>& may,
                 const std::function<bool(const double*, double*)>& onto, std::vector<int>& moved, double& far) {
    moved.clear(); far = 0;
    const size_t nv = V.size() / 3, nf = faces.size();
    auto P = [&](int v) { return V3{V[3 * size_t(v)], V[3 * size_t(v) + 1], V[3 * size_t(v) + 2]}; };
    auto corners = [&](size_t f) { return faces[f][3] < 0 ? 3 : 4; };
    auto normal = [&](int f) {   // a quad's two halves together, whichever way it is split
        const auto& q = faces[size_t(f)];
        return q[3] < 0 ? cross(P(q[1]) - P(q[0]), P(q[2]) - P(q[0])) : cross(P(q[2]) - P(q[0]), P(q[3]) - P(q[1]));
    };
    std::vector<std::array<int, 2>> pairs;   // faces across an edge
    {
        std::unordered_map<uint64_t, int> open;
        for (size_t f = 0; f < nf; ++f) for (int k = 0, n = corners(f); k < n; ++k) {
            const int a = faces[f][size_t(k)], b = faces[f][size_t((k + 1) % n)];
            const uint64_t key = (uint64_t(uint32_t(std::min(a, b))) << 32) | uint32_t(std::max(a, b));
            const auto it = open.find(key);
            if (it == open.end()) open.emplace(key, int(f)); else pairs.push_back({it->second, int(f)});
        }
    }
    auto folds = [&](std::vector<int>* at) {
        int n = 0;
        for (const auto& p : pairs) {
            const V3 a = normal(p[0]), b = normal(p[1]);
            const double l = std::sqrt(dot(a, a) * dot(b, b));
            if (!(l > 0) || dot(a, b) >= -0.7 * l) continue;
            ++n;
            if (at) { at->push_back(p[0]); at->push_back(p[1]); }
        }
        return n;
    };
    std::vector<int> at;
    int left = folds(&at);
    if (!left) return 0;
    std::vector<std::vector<int>> vf(nv);
    for (size_t f = 0; f < nf; ++f) for (int k = 0; k < corners(f); ++k) vf[size_t(faces[f][size_t(k)])].push_back(int(f));
    const std::vector<double> V0 = V;
    std::vector<double> best = V;
    int best_left = left;
    std::vector<char> hit(nv, 0);
    for (const int rings : {2, 3, 4, 6, 8}) {
        std::vector<float> w(nv, 0.f);
        std::vector<int> front, pts;
        for (int f : at) for (int k = 0; k < corners(size_t(f)); ++k) {
            const int v = faces[size_t(f)][size_t(k)];
            if (may[size_t(v)] && w[size_t(v)] == 0.f) { w[size_t(v)] = 0.5f; front.push_back(v); pts.push_back(v); }
        }
        for (int r = 1; r <= rings; ++r) {
            std::vector<int> next;
            for (int v : front) for (int f : vf[size_t(v)]) for (int k = 0; k < corners(size_t(f)); ++k) {
                const int u = faces[size_t(f)][size_t(k)];
                if (!may[size_t(u)] || w[size_t(u)] > 0.f) continue;
                w[size_t(u)] = 0.5f * (1.f - float(r) / float(rings + 1)); next.push_back(u); pts.push_back(u);
            }
            front.swap(next);
        }
        for (int v : pts) hit[size_t(v)] = 1;
        std::vector<V3> nx(pts.size());
        for (int round = 0; round < 12 * rings && left; ++round) {
            for (size_t i = 0; i < pts.size(); ++i) {
                const int v = pts[i];
                V3 c{};
                for (int f : vf[size_t(v)]) {
                    V3 fc{};
                    const int n = corners(size_t(f));
                    for (int k = 0; k < n; ++k) fc = fc + P(faces[size_t(f)][size_t(k)]);
                    c = c + fc * (1.0 / n);
                }
                nx[i] = P(v) + (c * (1.0 / double(vf[size_t(v)].size())) - P(v)) * double(w[size_t(v)]);
            }
            for (size_t i = 0; i < pts.size(); ++i) {
                const size_t v = size_t(pts[i]);
                V[3 * v] = nx[i].x; V[3 * v + 1] = nx[i].y; V[3 * v + 2] = nx[i].z;
            }
            if (round % 4 != 3) continue;
            left = folds(nullptr);
            if (left < best_left) { best_left = left; best = V; }
        }
        if (!left) break;
        at.clear(); left = folds(&at);
    }
    V.swap(best);
    if (onto) {
        // Back onto the surface: half the way there each round, a step that folds a face over its neighbour taken back
        std::vector<std::vector<int>> fp(nf);
        for (size_t i = 0; i < pairs.size(); ++i) for (int f : pairs[i]) fp[size_t(f)].push_back(int(i));
        auto clean = [&](int v) {
            for (int f : vf[size_t(v)]) for (int i : fp[size_t(f)]) {
                const V3 a = normal(pairs[size_t(i)][0]), b = normal(pairs[size_t(i)][1]);
                if (dot(a, b) < -0.5 * std::sqrt(dot(a, a) * dot(b, b))) return false;
            }
            return true;
        };
        for (int round = 0; round < 8; ++round)
            for (size_t v = 0; v < nv; ++v) {
                if (!hit[v]) continue;
                const double x[3] = {V[3 * v], V[3 * v + 1], V[3 * v + 2]};
                double y[3];
                if (!onto(x, y)) continue;
                const double s = round < 7 ? 0.5 : 1.0;
                for (int k = 0; k < 3; ++k) V[3 * v + size_t(k)] = x[k] + (y[k] - x[k]) * s;
                if (!clean(int(v))) for (int k = 0; k < 3; ++k) V[3 * v + size_t(k)] = x[k];
            }
    }
    for (size_t v = 0; v < nv; ++v) {
        if (!hit[v]) continue;
        const V3 d = P(int(v)) - V3{V0[3 * v], V0[3 * v + 1], V0[3 * v + 2]};
        const double l = norm(d);
        if (l > 0) { moved.push_back(int(v)); far = std::max(far, l); }
    }
    return best_left;
}

std::vector<char> points_off(const std::vector<double>& pts, const LocalMesh& m, const std::vector<char>& use, double reach) {
    const size_t np = pts.size() / 3, nt = m.F.size() / 3;
    std::vector<char> off(np, 1);
    if (!(reach > 0)) return off;
    auto at = [&](double x) { return long(std::floor(x / reach)); };
    auto key = [](long i, long j, long k) { return (uint64_t(i & 0x1FFFFF) << 42) | (uint64_t(j & 0x1FFFFF) << 21) | uint64_t(k & 0x1FFFFF); };
    std::unordered_map<uint64_t, std::vector<int>> cells;   // cells a point sits in; the triangles come to them
    for (size_t p = 0; p < np; ++p) cells[key(at(pts[3 * p]), at(pts[3 * p + 1]), at(pts[3 * p + 2]))].push_back(int(p));
    auto V = [&](int v) { return V3{m.V[3 * size_t(v)], m.V[3 * size_t(v) + 1], m.V[3 * size_t(v) + 2]}; };
    for (size_t t = 0; t < nt; ++t) {
        if (!use[t]) continue;
        const V3 a = V(m.F[3 * t]), b = V(m.F[3 * t + 1]), c = V(m.F[3 * t + 2]);
        const long i0 = at(std::min({a.x, b.x, c.x})) - 1, i1 = at(std::max({a.x, b.x, c.x})) + 1;
        const long j0 = at(std::min({a.y, b.y, c.y})) - 1, j1 = at(std::max({a.y, b.y, c.y})) + 1;
        const long k0 = at(std::min({a.z, b.z, c.z})) - 1, k1 = at(std::max({a.z, b.z, c.z})) + 1;
        const V3 e0 = b - a, e1 = c - a;
        const double d00 = dot(e0, e0), d01 = dot(e0, e1), d11 = dot(e1, e1), den = d00 * d11 - d01 * d01;
        for (long i = i0; i <= i1; ++i) for (long j = j0; j <= j1; ++j) for (long k = k0; k <= k1; ++k) {
            const auto it = cells.find(key(i, j, k));
            if (it == cells.end()) continue;
            for (int p : it->second) {
                if (!off[size_t(p)]) continue;
                const V3 x{pts[3 * size_t(p)], pts[3 * size_t(p) + 1], pts[3 * size_t(p) + 2]}, w = x - a;
                const double d20 = dot(w, e0), d21 = dot(w, e1);
                double u = den != 0 ? (d11 * d20 - d01 * d21) / den : 0, v = den != 0 ? (d00 * d21 - d01 * d20) / den : 0;
                u = std::max(0.0, u); v = std::max(0.0, v);
                if (u + v > 1) { const double s = u + v; u /= s; v /= s; }
                if (norm(a + e0 * u + e1 * v - x) <= reach) off[size_t(p)] = 0;
            }
        }
    }
    return off;
}
} // namespace patch_layout
