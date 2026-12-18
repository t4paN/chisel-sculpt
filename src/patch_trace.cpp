// Traced patch layout from a cross field: C++ port of flowshading/qw_layout.py (2026-12-02).
// Written from the paper ("Reliable Feature-Line Driven Quad-Remeshing", Pietroni et al. 2021),
// no code read. Steps:
//  1. cross field per face: smoothest 4-way field with soft pulls towards the principal curvature
//     directions (power-4 complex values, one sparse Hermitian solve by conjugate gradients);
//     singularities at vertices
//  2. tracing graph: 4 nodes per non-singular vertex (one per field direction); mesh edges within
//     45 deg of a direction link matching directions, cost = |drift| across the field (+ a bit of
//     length), plus two-edge shortcuts costed by the SIGNED drift sum (zigzags cancel)
//  3. rounds: field loops from evenly spread seeds, border-to-border paths (T-junctions), then the
//     same inside each patch that still breaks a rule; candidates farthest from the paths so far go
//     first and stay only when they cut through a patch that breaks a rule
//  4. clean-up: paths dropped newest first wherever no patch loses a rule it met; repair; last-resort
//     corners for patches the paths can't fix
// Patch rules: disc, 3..max_sides sides (turns counted in field quarter turns), no inward turn;
// quality: facing sides about equal (the paper's eq. 1, tolerance = shortest side), its singularity
// matches its side count, not too big / too far from a grid, not tiny. Mirrored: every path goes in
// with its twin. The Python prototype re-built its graph for every path and re-checked every patch
// after every change in Python: 2..9 minutes. Same steps here, graph built once.
#include "patch_layout.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <deque>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#ifndef __EMSCRIPTEN__
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#endif

namespace patch_layout {
namespace {

using cplx = std::complex<double>;
constexpr double kPi = 3.14159265358979323846;
constexpr double kInf = std::numeric_limits<double>::infinity();

struct P3 { double x = 0, y = 0, z = 0; };
inline P3 operator+(P3 a, P3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline P3 operator-(P3 a, P3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline P3 operator*(P3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double dot(P3 a, P3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline P3 cross(P3 a, P3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double len(P3 a) { return std::sqrt(dot(a, a)); }
inline P3 unit(P3 a) { return a * (1.0 / (len(a) + 1e-30)); }
inline P3 mirx(P3 a) { return {-a.x, a.y, a.z}; }

// nearest point by a uniform grid (mirror twins, face twins)
struct NearGrid {
    std::vector<P3> pts; double h = 1; P3 lo; int nx = 1, ny = 1, nz = 1;
    std::vector<int> start, ids;
    void build(const std::vector<P3>& p, double cell) {
        pts = p; P3 hi{-1e300, -1e300, -1e300}; lo = {1e300, 1e300, 1e300};
        for (const P3& q : p) {
            lo = {std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z)};
            hi = {std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z)};
        }
        h = std::max(cell, 1e-12);
        for (;;) {
            nx = int((hi.x - lo.x) / h) + 1; ny = int((hi.y - lo.y) / h) + 1; nz = int((hi.z - lo.z) / h) + 1;
            if (double(nx) * ny * nz <= 4.0 * double(p.size()) + 64) break;
            h *= 1.5;
        }
        start.assign(size_t(nx) * ny * nz + 1, 0); ids.assign(p.size(), 0);
        for (const P3& q : p) start[size_t(cell_of(q)) + 1]++;
        for (size_t i = 1; i < start.size(); ++i) start[i] += start[i - 1];
        std::vector<int> fill(start.begin(), start.end() - 1);
        for (size_t i = 0; i < p.size(); ++i) ids[size_t(fill[size_t(cell_of(p[i]))]++)] = int(i);
    }
    int cl(double v, double l, int n) const { int c = int(std::floor((v - l) / h)); return std::max(0, std::min(n - 1, c)); }
    int cell_of(P3 q) const { return (cl(q.z, lo.z, nz) * ny + cl(q.y, lo.y, ny)) * nx + cl(q.x, lo.x, nx); }
    // max_d: give up past this distance (-1, *dist = kInf). Without it a query far from every
    // point (a mirrored vertex of an asymmetric mesh lands in empty space) grows the shell
    // across the whole grid: 92 s for the mirror test on a 33k-vert belt, 2026-12-18.
    int nearest(P3 q, double* dist = nullptr, double max_d = kInf) const {
        const int cx = cl(q.x, lo.x, nx), cy = cl(q.y, lo.y, ny), cz = cl(q.z, lo.z, nz);
        int best = -1; double bd = kInf;
        auto visit = [&](int x, int y, int z) {
            if (x < 0 || y < 0 || z < 0 || x >= nx || y >= ny || z >= nz) return;
            const int c = (z * ny + y) * nx + x;
            for (int k = start[size_t(c)]; k < start[size_t(c) + 1]; ++k) {
                const double d = len(pts[size_t(ids[size_t(k)])] - q);
                if (d < bd) { bd = d; best = ids[size_t(k)]; }
            }
        };
        const int rmax = std::max(nx, std::max(ny, nz));
        for (int r = 0; r <= rmax; ++r) {
            // Only the shell at Chebyshev distance r, in the order the full-cube scan met it
            // (dz, dy, dx ascending), so ties land on the same point as before.
            for (int dz = -r; dz <= r; ++dz) for (int dy = -r; dy <= r; ++dy) {
                if (std::abs(dz) == r || std::abs(dy) == r) {
                    for (int dx = -r; dx <= r; ++dx) visit(cx + dx, cy + dy, cz + dz);
                } else {
                    visit(cx - r, cy + dy, cz + dz);
                    if (r > 0) visit(cx + r, cy + dy, cz + dz);
                }
            }
            if (best >= 0 && bd <= double(r) * h) break;
            if (double(r) * h > max_d) break;   // the next shell is at least r*h away
        }
        if (bd > max_d) { best = -1; bd = kInf; }
        if (dist) *dist = bd;
        return best;
    }
};

struct Path { std::vector<int> nodes; bool closed = false; double cost = 0; };

struct PInfo {
    bool valid = false, geom = false, vm = false, size = false, small = false;
    int n = 0; double area = 0; std::string why;
    double bal = 1;                                   // 3/5 sides: shortest spoke over the mean side (proportion repair)
    std::vector<std::pair<int, int>> corners;        // (vert, face)
    std::vector<std::array<int, 3>> inward;           // (vert, label in, label out + 2)
    bool has_loop = false; std::vector<int> loop, cq; std::vector<double> ln;
};
// A read-only array several States share: analyse() hands out the same one until the labels change, so a
// State costs nothing to make (it copied ~6 MB a call at 570k faces: 4 s of a 15 s trace, 2026-12-02).
// Writing (mut) copies it first if anyone else holds it.
template <class T> struct Shared {
    std::shared_ptr<std::vector<T>> p = std::make_shared<std::vector<T>>();
    const T& operator[](size_t i) const { return (*p)[i]; }
    T& mut(size_t i) { if (p.use_count() > 1) p = std::make_shared<std::vector<T>>(*p); return (*p)[i]; }
    size_t size() const { return p->size(); }
    typename std::vector<T>::const_iterator begin() const { return p->cbegin(); }
    typename std::vector<T>::const_iterator end() const { return p->cend(); }
};
struct State { Shared<int> lab; Shared<PInfo> info; Shared<int> pe; };
inline bool ok_all(const PInfo& s) { return s.valid && s.geom && s.vm && s.size; }

// Worker threads kept alive across many short jobs (the field solve runs ~1000 steps of a few ms each:
// starting threads per step would eat the gain). run(n, fn) calls fn(0..n-1) spread over the threads and
// returns when all are done. Serial on the web (no pthreads there).
struct Pool {
#ifdef __EMSCRIPTEN__
    explicit Pool(int) {}
    template <class Fn> void run(int n, Fn fn) { for (int i = 0; i < n; ++i) { fn(i); yield_point(); } }
#else
    std::vector<std::thread> th;
    std::mutex mu; std::condition_variable cv_go, cv_idle;
    const std::function<void(int)>* job = nullptr;
    int njobs = 0, active = 0; uint64_t gen = 0; bool quit = false;
    std::atomic<int> next{0}, done{0};
    explicit Pool(int want) {
        for (int t = 1; t < want; ++t)
            th.emplace_back([this] {
                uint64_t seen = 0;
                for (;;) {
                    const std::function<void(int)>* fn; int n;
                    {
                        std::unique_lock<std::mutex> lk(mu);
                        cv_go.wait(lk, [&] { return quit || gen != seen; });
                        if (quit) return;
                        seen = gen; fn = job; n = njobs; ++active;
                    }
                    for (int i; (i = next++) < n;) { (*fn)(i); ++done; }
                    { std::lock_guard<std::mutex> lk(mu); --active; }
                    cv_idle.notify_all();
                }
            });
    }
    ~Pool() { { std::lock_guard<std::mutex> lk(mu); quit = true; } cv_go.notify_all(); for (auto& t : th) t.join(); }
    template <class Fn> void run(int n, Fn f) {
        const std::function<void(int)> fn(f);
        {   // a worker still inside the last job would take this job's numbers with the old job
            std::unique_lock<std::mutex> lk(mu);
            cv_idle.wait(lk, [&] { return active == 0; });
            job = &fn; njobs = n; next = 0; done = 0; ++gen;
        }
        cv_go.notify_all();
        for (int i; (i = next++) < n;) { fn(i); ++done; }
        while (done.load() < n) std::this_thread::yield();
        std::unique_lock<std::mutex> lk(mu);           // fn dies with this call: no worker may still hold it
        cv_idle.wait(lk, [&] { return active == 0; });
    }
#endif
};

// Faces wound against their neighbours: every edge still has two faces, so a merge calls the surface
// watertight, but the half-edge twins don't pair up (a bird's claw tip, 2026-12-02). Each connected piece
// is made to agree with its majority, so a surface that was already consistent comes out untouched.
// Returns the number of faces flipped, -1 if an edge has more than two faces.
// Each face's neighbour across each side is looked up first, on the pool, among the faces round one end
// (ascending, a face counted once per side it has on the edge, as the edge-keyed hash map before it was
// filled): that map and the walk's lookups in it were 0.5 s on 1.2M faces (2026-12-03).
int orient_faces(std::vector<int32_t>& F, Pool& pool) {
    const int nf = int(F.size() / 3);
    int nv = 0;
    for (int32_t x : F) nv = std::max(nv, int(x) + 1);
    std::vector<int> vf_start(size_t(nv) + 1, 0), vf(F.size());
    for (int32_t x : F) vf_start[size_t(x) + 1]++;
    for (int v = 0; v < nv; ++v) vf_start[size_t(v) + 1] += vf_start[size_t(v)];
    { std::vector<int> fl(vf_start.begin(), vf_start.end() - 1); for (size_t i = 0; i < F.size(); ++i) vf[size_t(fl[size_t(F[i])]++)] = int(i / 3); }
    std::vector<int> nbf(F.size(), -1);        // face across side k of face f (-1: none)
    std::atomic<bool> three{false};
    pool.run(64, [&](int c) {
        const int f0 = int(int64_t(nf) * c / 64), f1 = int(int64_t(nf) * (c + 1) / 64);
        for (int f = f0; f < f1; ++f)
            for (int k = 0; k < 3; ++k) {
                const int a = F[3 * size_t(f) + size_t(k)], b = F[3 * size_t(f) + size_t((k + 1) % 3)];
                int n = 0, e[2] = {-1, -1};
                for (int j = vf_start[size_t(a)]; j < vf_start[size_t(a) + 1]; ++j) {
                    const int g = vf[size_t(j)];
                    if (j > vf_start[size_t(a)] && vf[size_t(j - 1)] == g) continue;     // a twice in one face: listed twice
                    for (int m = 0; m < 3; ++m) {
                        const int p = F[3 * size_t(g) + size_t(m)], q = F[3 * size_t(g) + size_t((m + 1) % 3)];
                        if ((p == a && q == b) || (p == b && q == a)) { if (n < 2) e[n] = g; ++n; }
                    }
                }
                if (n > 2) three = true;
                nbf[3 * size_t(f) + size_t(k)] = e[0] == f ? e[1] : e[0];
            }
    });
    if (three) return -1;
    auto has = [&](int f, int a, int b) {       // face f runs a -> b
        for (int k = 0; k < 3; ++k) if (F[3 * size_t(f) + size_t(k)] == a && F[3 * size_t(f) + size_t((k + 1) % 3)] == b) return true;
        return false;
    };
    std::vector<int> flip(size_t(nf), -1), piece, q;
    int total = 0;
    for (int f0 = 0; f0 < nf; ++f0) {
        if (flip[size_t(f0)] >= 0) continue;
        piece.clear(); q.assign(1, f0); flip[size_t(f0)] = 0;
        while (!q.empty()) {
            const int f = q.back(); q.pop_back(); piece.push_back(f);
            for (int k = 0; k < 3; ++k) {
                int a = F[3 * size_t(f) + size_t(k)], b = F[3 * size_t(f) + size_t((k + 1) % 3)];
                if (flip[size_t(f)]) std::swap(a, b);
                const int g = nbf[3 * size_t(f) + size_t(k)];
                if (g < 0 || flip[size_t(g)] >= 0) continue;
                flip[size_t(g)] = has(g, a, b) ? 1 : 0;      // g must run b -> a once it agrees with f
                q.push_back(g);
            }
        }
        int nflip = 0; for (int f : piece) nflip += flip[size_t(f)];
        const bool minority = 2 * nflip <= int(piece.size());
        for (int f : piece)
            if ((flip[size_t(f)] == 1) == minority) { std::swap(F[3 * size_t(f) + 1], F[3 * size_t(f) + 2]); ++total; }
    }
    return total;
}

// Tiny tunnels (2026-12-04): the merge's marching cubes can bridge two surfaces a voxel or two apart, leaving a
// handle a few edges round. No patch round one can be a disc, so the whole layout failed (gogginz-new1_007,
// spiderfacemf, thefloater: 3 of 18 fresh sculpts; no retried trace helped). Each is found as a ball of up to
// kRings edge rings round a vertex that stops being a disc, cut out, and its border loops capped with fans,
// kept only when that lowers the genus: a ball round a thin limb separates the surface when cut (left alone), and
// holes wider than the ball are real (left alone). A mirrored surface closes a tunnel with its twin (one region
// when they touch, as on the mirror line), so the trace still finds every vertex's twin. F must be wound
// consistently (orient_faces first). Returns the number of cuts; only then are F rewritten and Vout filled
// (V plus the cap centres, unused vertices dropped).
int close_tiny_tunnels(const std::vector<double>& V, std::vector<int32_t>& F, std::vector<double>& Vout) {
    constexpr int kRings = 6;
    const auto T0 = std::chrono::steady_clock::now();
    int nv = int(V.size() / 3);
    std::vector<double> X = V;                                  // V plus cap centres
    std::vector<char> dead(F.size() / 3, 0);                    // faces cut out
    // genus of a closed surface: (2 * shells - euler) / 2
    auto genus = [&]() {
        const int nf = int(F.size() / 3);
        std::vector<int> par(static_cast<size_t>(nv)); std::iota(par.begin(), par.end(), 0);
        auto find = [&](int x) { while (par[size_t(x)] != x) x = par[size_t(x)] = par[size_t(par[size_t(x)])]; return x; };
        std::vector<char> used(size_t(nv), 0); int nfl = 0;
        for (int f = 0; f < nf; ++f) {
            if (dead[size_t(f)]) continue;
            ++nfl;
            const int a = F[3 * size_t(f)], b = F[3 * size_t(f) + 1], c = F[3 * size_t(f) + 2];
            used[size_t(a)] = used[size_t(b)] = used[size_t(c)] = 1;
            par[size_t(find(a))] = find(b); par[size_t(find(b))] = find(c);
        }
        int nvu = 0, shells = 0;
        for (int v = 0; v < nv; ++v) if (used[size_t(v)]) { ++nvu; shells += find(v) == v; }
        const int euler = nvu - 3 * nfl / 2 + nfl;
        return std::make_pair((2 * shells - euler) / 2, shells);
    };
    const auto g0 = genus();
    if (g0.first <= 0) return 0;
    // mirror twins by exact position (the merge reflects the +x half, so twins are bit-exact); -0 counts as 0
    std::vector<int> tw(size_t(nv), -1);
    {
        auto key = [&](double x, double y, double z) {
            uint64_t h = 1469598103934665603ull;
            for (double d : {x + 0.0, y + 0.0, z + 0.0}) { uint64_t u; std::memcpy(&u, &d, 8); h = (h ^ u) * 1099511628211ull; }
            return h;
        };
        std::unordered_map<uint64_t, int> at; at.reserve(size_t(nv));
        for (int v = 0; v < nv; ++v) at[key(X[3 * size_t(v)], X[3 * size_t(v) + 1], X[3 * size_t(v) + 2])] = v;
        int hit = 0;
        for (int v = 0; v < nv; ++v) {
            auto it = at.find(key(-X[3 * size_t(v)], X[3 * size_t(v) + 1], X[3 * size_t(v) + 2]));
            if (it != at.end()) { tw[size_t(v)] = it->second; ++hit; }
        }
        if (hit < nv) tw.assign(size_t(nv), -1);                // not mirrored (every vertex needs its twin)
    }
    const bool sym = nv > 0 && tw[0] >= 0;
    int cuts = 0, g = g0.first;
    std::vector<int> vf_start, vf, dist(size_t(nv), -1), touched;
    auto build_vf = [&]() {
        const int nf = int(F.size() / 3);
        vf_start.assign(size_t(nv) + 1, 0);
        for (int f = 0; f < nf; ++f) if (!dead[size_t(f)]) for (int k = 0; k < 3; ++k) vf_start[size_t(F[3 * size_t(f) + size_t(k)]) + 1]++;
        for (int v = 0; v < nv; ++v) vf_start[size_t(v) + 1] += vf_start[size_t(v)];
        vf.assign(size_t(vf_start[size_t(nv)]), 0);
        std::vector<int> fl(vf_start.begin(), vf_start.end() - 1);
        for (int f = 0; f < nf; ++f) if (!dead[size_t(f)]) for (int k = 0; k < 3; ++k) vf[size_t(fl[size_t(F[3 * size_t(f) + size_t(k)])]++)] = f;
    };
    auto face_of = [&](int a, int b, int c) {                   // the live face on these three vertices, or -1
        if (a < 0 || b < 0 || c < 0) return -1;                 // a cap centre: no twin known
        for (int j = vf_start[size_t(a)]; j < vf_start[size_t(a) + 1]; ++j) {
            const int f = vf[size_t(j)]; int m = 0;
            for (int k = 0; k < 3; ++k) { const int x = F[3 * size_t(f) + size_t(k)]; m += x == a || x == b || x == c; }
            if (m == 3) return f;
        }
        return -1;
    };
    // cut out these faces and cap each border loop with a fan, if every border vertex has one border edge out,
    // the surface stays in one piece per shell, and the genus drops; else change nothing
    int ring_k = 0;                                             // the ball's rings, for the log
    auto try_close = [&](const std::vector<int>& R) -> bool {
        std::unordered_set<int> in(R.begin(), R.end());
        std::unordered_map<int, int> nxt;                       // border half-edge of a kept face: start -> end
        std::vector<std::pair<int, int>> outer;                 // (border vertex, the kept face on that border edge)
        for (int f : R)
            for (int k = 0; k < 3; ++k) {
                const int a = F[3 * size_t(f) + size_t(k)], b = F[3 * size_t(f) + size_t((k + 1) % 3)];
                const int o = [&] {                             // the kept face running b -> a
                    for (int j = vf_start[size_t(b)]; j < vf_start[size_t(b) + 1]; ++j) {
                        const int h = vf[size_t(j)];
                        if (in.count(h)) continue;
                        for (int m = 0; m < 3; ++m)
                            if (F[3 * size_t(h) + size_t(m)] == b && F[3 * size_t(h) + size_t((m + 1) % 3)] == a) return h;
                    }
                    return -1;
                }();
                if (o < 0) continue;                            // inside the region
                if (nxt.count(b)) return false;                 // two border edges out of one vertex: a pinch
                nxt[b] = a; outer.push_back({b, o});
            }
        if (nxt.empty()) return false;
        std::vector<std::vector<int>> loops;
        std::unordered_set<int> seen;
        for (const auto& kv : nxt) {
            if (seen.count(kv.first)) continue;
            std::vector<int> lp; int v = kv.first;
            while (!seen.count(v)) { seen.insert(v); lp.push_back(v); auto it = nxt.find(v); if (it == nxt.end()) return false; v = it->second; }
            if (v != kv.first || lp.size() < 3) return false;
            loops.push_back(lp);
        }
        std::set<std::pair<int, int>> e; std::unordered_set<int> rv;
        for (int f : R)
            for (int k = 0; k < 3; ++k) {
                const int a = F[3 * size_t(f) + size_t(k)], b = F[3 * size_t(f) + size_t((k + 1) % 3)];
                e.insert({std::min(a, b), std::max(a, b)}); rv.insert(a);
            }
        const int euler_r = int(rv.size()) - int(e.size()) + int(R.size());
        const int gain = int(loops.size()) - euler_r;           // euler gained by the cut + caps = 2 x genus lost
        if (gain <= 0 || (gain & 1)) return false;
        // still one piece? Searches out from every loop at once over the kept faces, joined where they meet. One
        // that runs dry while loops are still apart has cut a piece off (a thin limb's tip): stopping there costs
        // that piece only, where a whole-surface count per try took 3.4 s on gogginz (2026-12-04)
        {
            const int L = int(loops.size());
            std::unordered_map<int, int> loop_of;
            for (int i = 0; i < L; ++i) for (int v : loops[size_t(i)]) loop_of[v] = i;
            std::vector<int> up(static_cast<size_t>(L)); std::iota(up.begin(), up.end(), 0);
            auto fr = [&](int x) { while (up[size_t(x)] != x) x = up[size_t(x)] = up[size_t(up[size_t(x)])]; return x; };
            std::vector<long> act(size_t(L), 0); int roots = L;
            std::unordered_map<int, int> fl; std::deque<int> q;
            auto join = [&](int a, int b) { a = fr(a); b = fr(b); if (a == b) return; up[size_t(b)] = a; act[size_t(a)] += act[size_t(b)]; --roots; };
            for (const auto& bo : outer) {
                const int li = loop_of[bo.first];
                auto it = fl.find(bo.second);
                if (it == fl.end()) { fl[bo.second] = li; q.push_back(bo.second); ++act[size_t(li)]; }
                else join(it->second, li);
            }
            bool cut_off = false;
            while (!q.empty() && roots > 1 && !cut_off) {
                const int f = q.front(); q.pop_front();
                const int r = fr(fl[f]); --act[size_t(r)];
                for (int k = 0; k < 3; ++k) {
                    const int a = F[3 * size_t(f) + size_t(k)], b = F[3 * size_t(f) + size_t((k + 1) % 3)];
                    int nb = -1;
                    for (int j = vf_start[size_t(b)]; j < vf_start[size_t(b) + 1] && nb < 0; ++j) {
                        const int h = vf[size_t(j)];
                        if (in.count(h)) continue;
                        for (int m = 0; m < 3; ++m)
                            if (F[3 * size_t(h) + size_t(m)] == b && F[3 * size_t(h) + size_t((m + 1) % 3)] == a) { nb = h; break; }
                    }
                    if (nb < 0) continue;
                    auto it = fl.find(nb);
                    if (it == fl.end()) { const int rr = fr(r); fl[nb] = rr; q.push_back(nb); ++act[size_t(rr)]; }
                    else join(r, it->second);
                }
                if (roots > 1 && act[size_t(fr(r))] == 0) cut_off = true;
            }
            if (cut_off || roots > 1) return false;
        }
        for (int f : R) dead[size_t(f)] = 1;
        for (const auto& lp : loops) {
            double c[3] = {0, 0, 0};
            for (int v : lp) for (int d = 0; d < 3; ++d) c[d] += X[3 * size_t(v) + size_t(d)];
            const int cv = nv++;
            for (int d = 0; d < 3; ++d) X.push_back(c[d] / double(lp.size()));
            for (int v : lp) { F.push_back(nxt[v]); F.push_back(v); F.push_back(cv); }   // a kept face runs v -> nxt[v]: the cap the other way
            dead.resize(F.size() / 3, 0);
        }
        tw.resize(size_t(nv), -1); dist.resize(size_t(nv), -1);
        g -= gain / 2;
        {   // where, for the log (the region's middle, +x half when mirrored)
            double c[3] = {0, 0, 0}; int n = 0;
            for (int f : R) for (int m = 0; m < 3; ++m) {
                const int v = F[3 * size_t(f) + size_t(m)];
                if (sym && X[3 * size_t(v)] < 0) continue;
                for (int d = 0; d < 3; ++d) c[d] += X[3 * size_t(v) + size_t(d)];
                ++n;
            }
            if (n) std::printf("[trace]   tunnel %d edge rings across at (%+.2f %+.2f %+.2f)\n", ring_k, c[0] / n, c[1] / n, c[2] / n);
        }
        return true;
    };
    build_vf();
    std::vector<char> tried(size_t(nv), 0);   // in a region that was no tunnel (a thin limb): no seed again
    // each ball's faces and vertices carry its stamp (hash sets here were 3.4 s on gogginz, 2026-12-04)
    std::vector<int> fst(F.size() / 3, 0), vst(size_t(nv), 0), ring, nr, R;
    int stamp = 0;
    auto across = [&](int a, int b) {                           // the live face running b -> a, or -1
        for (int j = vf_start[size_t(b)]; j < vf_start[size_t(b) + 1]; ++j) {
            const int h = vf[size_t(j)];
            for (int m = 0; m < 3; ++m)
                if (F[3 * size_t(h) + size_t(m)] == b && F[3 * size_t(h) + size_t((m + 1) % 3)] == a) return h;
        }
        return -1;
    };
    // no scan again from the start after a cut: closing a tunnel can't open one elsewhere
    for (int s = 0; s < nv && g > 0; ++s) {
        if (vf_start[size_t(s) + 1] == vf_start[size_t(s)]) continue;      // cut out already
        if (s < int(tried.size()) && tried[size_t(s)]) continue;
        if (sym && X[3 * size_t(s)] < 0) continue;                         // the +x twin finds it
        // grow the ball ring by ring; faces join when all three corners are in; euler kept as they join
        for (int v : touched) dist[size_t(v)] = -1;
        touched.assign(1, s); dist[size_t(s)] = 0;
        ++stamp; ring.assign(1, s); R.clear();
        int nvr = 0, ner = 0;
        bool found = false;
        for (int k = 1; k <= kRings && !found; ++k) {
            nr.clear();
            for (int u : ring)
                for (int j = vf_start[size_t(u)]; j < vf_start[size_t(u) + 1]; ++j)
                    for (int m = 0; m < 3; ++m) {
                        const int w = F[3 * size_t(vf[size_t(j)]) + size_t(m)];
                        if (dist[size_t(w)] < 0) { dist[size_t(w)] = k; touched.push_back(w); nr.push_back(w); }
                    }
            ring.swap(nr);
            for (int u : ring)
                for (int j = vf_start[size_t(u)]; j < vf_start[size_t(u) + 1]; ++j) {
                    const int f = vf[size_t(j)];
                    if (fst[size_t(f)] == stamp) continue;
                    bool all = true;
                    for (int m = 0; m < 3; ++m) all = all && dist[size_t(F[3 * size_t(f) + size_t(m)])] >= 0;
                    if (!all) continue;
                    fst[size_t(f)] = stamp; R.push_back(f);
                    for (int m = 0; m < 3; ++m) {
                        const int a = F[3 * size_t(f) + size_t(m)], b = F[3 * size_t(f) + size_t((m + 1) % 3)];
                        if (vst[size_t(a)] != stamp) { vst[size_t(a)] = stamp; ++nvr; }
                        const int o = across(a, b);
                        if (o < 0 || fst[size_t(o)] != stamp) ++ner;     // not shared with a face already in
                    }
                }
            ring_k = k;
            if (R.empty() || nvr - ner + int(R.size()) == 1) continue;     // still a disc
            found = true;
        }
        if (!found) continue;
        if (sym) {                                                          // the twin region too
            const size_t n0 = R.size();
            bool ok = true;
            for (size_t i = 0; i < n0 && ok; ++i) {
                const int f = R[i];
                const int t = face_of(tw[size_t(F[3 * size_t(f)])], tw[size_t(F[3 * size_t(f) + 1])], tw[size_t(F[3 * size_t(f) + 2])]);
                if (t < 0) ok = false;
                else if (fst[size_t(t)] != stamp) { fst[size_t(t)] = stamp; R.push_back(t); }
            }
            if (!ok) continue;
        }
        if (!try_close(R)) {
            for (int f : R) for (int m = 0; m < 3; ++m) { const int v = F[3 * size_t(f) + size_t(m)]; if (v < int(tried.size())) tried[size_t(v)] = 1; }
            continue;
        }
        ++cuts;
        build_vf();
        fst.resize(F.size() / 3, 0); vst.resize(size_t(nv), 0);
    }
    if (!cuts) return 0;
    // drop the cut-out faces and the vertices nothing uses any more
    std::vector<int32_t> F2; std::vector<int> remap(size_t(nv), -1); Vout.clear();
    for (size_t f = 0; f < F.size() / 3; ++f) {
        if (dead[f]) continue;
        for (int k = 0; k < 3; ++k) {
            int& r = remap[size_t(F[3 * f + size_t(k)])];
            if (r < 0) { r = int(Vout.size() / 3); for (int d = 0; d < 3; ++d) Vout.push_back(X[3 * size_t(F[3 * f + size_t(k)]) + size_t(d)]); }
            F2.push_back(r);
        }
    }
    F.swap(F2);
    nv = int(Vout.size() / 3); dead.assign(F.size() / 3, 0);
    g = genus().first;                                          // counted again on the result, not trusted from the sums
    std::printf("[trace] closed %d tiny tunnel(s)%s: genus %d -> %d [%.2f s]\n", cuts, sym ? " (with their mirror twins)" : "", g0.first, g,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - T0).count());
    return cuts;
}

} // namespace

// One trace. broken = patches still breaking a validity rule after the clean-up (the fill can't use those).
static bool trace_once(const std::vector<double>& Vin, const std::vector<int32_t>& Fd_in, const TraceOptions& o,
                       Graph& out, std::vector<std::pair<int, int>>& corners_out, int& broken) {
    broken = 0;
    const auto T0 = std::chrono::steady_clock::now();
    auto secs = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - T0).count(); };
#ifdef __EMSCRIPTEN__
    Pool pool(1);
#else
    Pool pool(int(std::min(std::max(1u, std::thread::hardware_concurrency()), 16u)));
#endif
    const std::vector<int32_t>& Fd = Fd_in;    // wound consistently and tunnels closed by trace_layout; out.F carries it
    const std::vector<double>& Vd = Vin;
    const int nv = int(Vd.size() / 3), nf = int(Fd.size() / 3), nh = 3 * nf;
    std::vector<P3> V(static_cast<size_t>(nv));
    for (int i = 0; i < nv; ++i) V[size_t(i)] = {Vd[3 * size_t(i)], Vd[3 * size_t(i) + 1], Vd[3 * size_t(i) + 2]};
    // The set-up's loops over every face / half-edge / vertex, in 64 fixed slices on the pool: each item writes
    // only its own slot, and a sum into a vertex or face gathers its terms in the order the old scatter loop
    // added them, so every number comes out as before (2026-12-03: the chameleon's set-up, field solve aside, 3.7 -> 0.6 s).
    auto pfor = [&](int n, const auto& fn) {
        pool.run(64, [&](int c) {
            const int a = int(int64_t(n) * c / 64), b = int(int64_t(n) * (c + 1) / 64);
            for (int i = a; i < b; ++i) fn(i);
        });
    };

    // ---- half-edges: h = 3f + k runs F[f,k] -> F[f,k+1] ----
    std::vector<int> HA(static_cast<size_t>(nh)), HB(static_cast<size_t>(nh)), HF(static_cast<size_t>(nh)), TW(static_cast<size_t>(nh)), PRV(static_cast<size_t>(nh)), EID(size_t(nh), -1);
    auto hkey = [](int a, int b) { return (uint64_t(uint32_t(a)) << 32) | uint32_t(b); };
    pfor(nf, [&](int f) {
        for (int k = 0; k < 3; ++k) {
            const int h = 3 * f + k;
            HA[size_t(h)] = Fd[3 * size_t(f) + size_t(k)]; HB[size_t(h)] = Fd[3 * size_t(f) + size_t((k + 1) % 3)];
            HF[size_t(h)] = f; PRV[size_t(h)] = 3 * f + (k + 2) % 3;
        }
    });
    std::vector<int> vs_start(size_t(nv) + 1, 0), vs_h(static_cast<size_t>(nh));    // half-edges out of each vertex, ascending
    for (int h = 0; h < nh; ++h) vs_start[size_t(HA[size_t(h)]) + 1]++;
    for (int v = 0; v < nv; ++v) vs_start[size_t(v) + 1] += vs_start[size_t(v)];
    { std::vector<int> fl(vs_start.begin(), vs_start.end() - 1); for (int h = 0; h < nh; ++h) vs_h[size_t(fl[size_t(HA[size_t(h)])]++)] = h; }
    // the half-edge a -> b, looked up among a's (the highest numbered when there are two, as the hash map filled
    // in order kept it); the map itself was 0.5 s on 1.2M faces
    auto hedge = [&](int a, int b) {
        for (int k = vs_start[size_t(a) + 1] - 1; k >= vs_start[size_t(a)]; --k) if (HB[size_t(vs_h[size_t(k)])] == b) return vs_h[size_t(k)];
        return -1;
    };
    std::atomic<bool> open_edge{false};
    pfor(nh, [&](int h) { TW[size_t(h)] = hedge(HB[size_t(h)], HA[size_t(h)]); if (TW[size_t(h)] < 0) open_edge = true; });
    if (open_edge) { std::printf("[trace] the surface must be closed and manifold\n"); return false; }
    int NE = 0;
    for (int h = 0; h < nh; ++h) if (HA[size_t(h)] < HB[size_t(h)]) EID[size_t(h)] = NE++;
    for (int h = 0; h < nh; ++h) if (HA[size_t(h)] > HB[size_t(h)]) EID[size_t(h)] = EID[size_t(TW[size_t(h)])];

    std::vector<P3> FN(static_cast<size_t>(nf)), E1(static_cast<size_t>(nf)), E2(static_cast<size_t>(nf)), VN(static_cast<size_t>(nv)), HV(static_cast<size_t>(nh));
    std::vector<double> FAR(static_cast<size_t>(nf)), HTH(static_cast<size_t>(nh)), CA(static_cast<size_t>(nh)), KV(size_t(nv), 2 * kPi);
    auto fv = [&](int f, int k) { return V[size_t(Fd[3 * size_t(f) + size_t(k)])]; };
    pfor(nf, [&](int f) {
        const P3 n = cross(fv(f, 1) - fv(f, 0), fv(f, 2) - fv(f, 0));
        FAR[size_t(f)] = 0.5 * len(n); FN[size_t(f)] = unit(n);
        E1[size_t(f)] = unit(fv(f, 1) - fv(f, 0)); E2[size_t(f)] = cross(FN[size_t(f)], E1[size_t(f)]);
    });
    pfor(nv, [&](int v) {                 // the faces round v in face order (its half-edges out are ascending)
        P3 vn = VN[size_t(v)];
        for (int k = vs_start[size_t(v)]; k < vs_start[size_t(v) + 1]; ++k) { const int f = HF[size_t(vs_h[size_t(k)])]; vn = vn + FN[size_t(f)] * FAR[size_t(f)]; }
        VN[size_t(v)] = unit(vn);
    });
    double EL = 0, TOTA = 0;
    pfor(nh, [&](int h) {
        HV[size_t(h)] = V[size_t(HB[size_t(h)])] - V[size_t(HA[size_t(h)])];
        const int f = HF[size_t(h)];
        HTH[size_t(h)] = std::atan2(dot(HV[size_t(h)], E2[size_t(f)]), dot(HV[size_t(h)], E1[size_t(f)]));
    });
    for (int h = 0; h < nh; ++h) EL += len(HV[size_t(h)]);
    pfor(nh, [&](int h) {
        const P3 a = unit(HV[size_t(h)]), b = unit(HV[size_t(PRV[size_t(h)])] * -1.0);
        CA[size_t(h)] = std::acos(std::max(-1.0, std::min(1.0, dot(a, b))));
    });
    pfor(nv, [&](int v) { for (int k = vs_start[size_t(v)]; k < vs_start[size_t(v) + 1]; ++k) KV[size_t(v)] -= CA[size_t(vs_h[size_t(k)])]; });
    EL /= nh;
    for (double a : FAR) TOTA += a;
    const double HQ = std::sqrt(TOTA / (o.quads > 0 ? o.quads : nv));
    std::vector<cplx> R4(static_cast<size_t>(nh)), R2(static_cast<size_t>(nh));     // carry a power-4 / power-2 value from HF[h] to HF[TW[h]]
    pfor(nh, [&](int h) {
        const double d = HTH[size_t(TW[size_t(h)])] - HTH[size_t(h)];
        R4[size_t(h)] = std::polar(1.0, 4 * d); R2[size_t(h)] = std::polar(1.0, 2 * d);
    });

    // ---- 1. field ----
    std::vector<cplx> z(static_cast<size_t>(nf)); std::vector<double> Hm(static_cast<size_t>(nf));   // anisotropy (power 2), mean curvature
    pfor(nf, [&](int f) {                   // curvature per face: dn = [a b; b c] e, least squares on the 3 edges
        double M[3][3] = {{0}}, y[3] = {0};
        for (int k = 0; k < 3; ++k) {
            const int i0 = Fd[3 * size_t(f) + size_t((k + 1) % 3)], i1 = Fd[3 * size_t(f) + size_t((k + 2) % 3)];
            const P3 e = V[size_t(i1)] - V[size_t(i0)], dn = VN[size_t(i1)] - VN[size_t(i0)];
            const double u = dot(e, E1[size_t(f)]), w = dot(e, E2[size_t(f)]);
            const double du = dot(dn, E1[size_t(f)]), dw = dot(dn, E2[size_t(f)]);
            const double r1[3] = {u, w, 0}, r2[3] = {0, u, w};
            for (int a = 0; a < 3; ++a) {
                for (int b = 0; b < 3; ++b) M[a][b] += r1[a] * r1[b] + r2[a] * r2[b];
                y[a] += r1[a] * du + r2[a] * dw;
            }
        }
        for (int a = 0; a < 3; ++a) M[a][a] += 1e-12;
        // 3x3 solve, partial pivoting
        int p[3] = {0, 1, 2};
        for (int c = 0; c < 3; ++c) {
            int piv = c;
            for (int r = c + 1; r < 3; ++r) if (std::abs(M[p[r]][c]) > std::abs(M[p[piv]][c])) piv = r;
            std::swap(p[c], p[piv]);
            for (int r = c + 1; r < 3; ++r) {
                const double m = M[p[r]][c] / M[p[c]][c];
                for (int k = c; k < 3; ++k) M[p[r]][k] -= m * M[p[c]][k];
                y[p[r]] -= m * y[p[c]];
            }
        }
        double abc[3];
        for (int c = 2; c >= 0; --c) {
            double s = y[p[c]];
            for (int k = c + 1; k < 3; ++k) s -= M[p[c]][k] * abc[k];
            abc[c] = s / M[p[c]][c];
        }
        z[size_t(f)] = cplx((abc[0] - abc[2]) / 2, abc[1]);
        Hm[size_t(f)] = (abc[0] + abc[2]) / 2;
    });
    {   // smoothing: each face gathers from the half-edges whose twin is on it, in half-edge order
        std::vector<int> in_start(size_t(nf) + 1, 0), in_h(static_cast<size_t>(nh));
        for (int h = 0; h < nh; ++h) in_start[size_t(HF[size_t(TW[size_t(h)])]) + 1]++;
        for (int f = 0; f < nf; ++f) in_start[size_t(f) + 1] += in_start[size_t(f)];
        { std::vector<int> fl(in_start.begin(), in_start.end() - 1); for (int h = 0; h < nh; ++h) in_h[size_t(fl[size_t(HF[size_t(TW[size_t(h)])])]++)] = h; }
        std::vector<cplx> sz(static_cast<size_t>(nf)); std::vector<double> sh(static_cast<size_t>(nf));
        for (int it = 0; it < o.ksmooth; ++it) {
            pfor(nf, [&](int f) {
                cplx t(0, 0); double u = 0.0;
                for (int k = in_start[size_t(f)]; k < in_start[size_t(f) + 1]; ++k) {
                    const int h = in_h[size_t(k)];
                    t += R2[size_t(h)] * z[size_t(HF[size_t(h)])]; u += Hm[size_t(HF[size_t(h)])];
                }
                sz[size_t(f)] = t; sh[size_t(f)] = u;
            });
            pfor(nf, [&](int f) { z[size_t(f)] = (z[size_t(f)] + sz[size_t(f)]) * 0.25; Hm[size_t(f)] = (Hm[size_t(f)] + sh[size_t(f)]) * 0.25; });
        }
    }
    std::vector<double> wgt(static_cast<size_t>(nf)); std::vector<cplx> rhs(static_cast<size_t>(nf));
    {
        std::vector<double> an(static_cast<size_t>(nf));
        for (int f = 0; f < nf; ++f) an[size_t(f)] = std::abs(z[size_t(f)]);
        std::vector<double> tmp = an; std::nth_element(tmp.begin(), tmp.begin() + nf / 2, tmp.end());
        double med = tmp[size_t(nf / 2)];
        if (nf % 2 == 0) { med = 0.5 * (med + *std::max_element(tmp.begin(), tmp.begin() + nf / 2)); }
        med = std::max(med, 1e-30);
        // aniso_ref > 0: pull by how one-way the bend is, |k1 - k2| against the whole bend (a ridge ~1, a ball
        // ~0) instead of against the median face. Median weighting gave a mostly-ball sculpt's plain sphere full
        // pull towards directions that are only noise there (voxel-grid aligned: rings round the poles, smiley).
        std::vector<double> rho(static_cast<size_t>(nf), 0.0);
        if (o.aniso_ref > 0) {
            std::vector<double> tot(static_cast<size_t>(nf));
            for (int f = 0; f < nf; ++f) tot[size_t(f)] = an[size_t(f)] + std::abs(Hm[size_t(f)]);
            std::vector<double> t2 = tot; std::nth_element(t2.begin(), t2.begin() + nf / 2, t2.end());
            const double floor_ = 0.5 * t2[size_t(nf / 2)] + 1e-30;
            for (int f = 0; f < nf; ++f) rho[size_t(f)] = an[size_t(f)] / (tot[size_t(f)] + floor_);
        }
        for (int f = 0; f < nf; ++f) {
            const double w = std::min(o.aniso_ref > 0 ? rho[size_t(f)] / o.aniso_ref : an[size_t(f)] / med, o.wcap);
            wgt[size_t(f)] = w * w;
            const cplx c = z[size_t(f)] / (an[size_t(f)] + 1e-30);
            rhs[size_t(f)] = o.lam * wgt[size_t(f)] * c * c;
        }
        if (o.guide.size() == 3 * size_t(nf)) {   // old flow: the given direction instead of the curvature's
            int ng = 0;
            for (int f = 0; f < nf; ++f) {
                const P3 d{o.guide[3 * size_t(f)], o.guide[3 * size_t(f) + 1], o.guide[3 * size_t(f) + 2]};
                const double u = dot(d, E1[size_t(f)]), w = dot(d, E2[size_t(f)]);
                if (u * u + w * w < 1e-24) continue;
                wgt[size_t(f)] = o.guide_w;
                rhs[size_t(f)] = o.lam * o.guide_w * std::polar(1.0, 4.0 * std::atan2(w, u));
                ++ng;
            }
            std::printf("[field] old flow guides %d of %d faces (weight %g)\n", ng, nf, o.guide_w);
        }
    }
    // (L + lam W - shift) U = lam W c, L the connection Laplacian: Hermitian positive definite -> CG, Jacobi.
    // shift = field_shift x L's smallest eigenvalue (the smoothest field's energy), after "Globally Optimal
    // Direction Fields" (Knoeppel et al. 2013): 0 = plain (the field fades where nothing pulls it, and its
    // singularities bunch up there: smiley, rings round the poles, 2026-12-02); towards 1 the smoothest field
    // fills the empty parts, singularities spread out (a ball: cube corners) and the features still steer it.
    // Threaded: each step's loops run over 64 fixed slices of the faces and the sums are added slice by
    // slice in order, so the answer doesn't depend on the thread count. 1.2M faces: 29 s on one core
    // (chameleon at R384, 2026-12-02).
    static constexpr int NCH = 64;      // static: MSVC wants a plain local captured before a lambda may size an array with it
    auto slice = [&](int c, int& f0, int& f1) { f0 = int(int64_t(nf) * c / NCH); f1 = int(int64_t(nf) * (c + 1) / NCH); };
    auto cg = [&](const std::vector<double>& dg, const std::vector<cplx>& b, std::vector<cplx>& x, double tol, int& its, double& rel) {
        std::vector<cplx> r(b), zz(static_cast<size_t>(nf)), pp(static_cast<size_t>(nf)), Ap(static_cast<size_t>(nf));
        std::array<double, NCH> s1{}, s2{};
        auto total = [](const std::array<double, NCH>& a) { double t = 0; for (double v : a) t += v; return t; };
        x.assign(static_cast<size_t>(nf), cplx(0, 0));
        double bn = 0; for (const cplx& c : b) bn += std::norm(c); bn = std::sqrt(bn);
        pool.run(NCH, [&](int c) {
            int f0, f1; slice(c, f0, f1); double t = 0;
            for (int f = f0; f < f1; ++f) {
                zz[size_t(f)] = r[size_t(f)] / (3.0 + dg[size_t(f)]); pp[size_t(f)] = zz[size_t(f)];
                t += std::real(std::conj(r[size_t(f)]) * zz[size_t(f)]);
            }
            s1[size_t(c)] = t;
        });
        double rz = total(s1);
        its = 0; rel = 1;
        for (; its < 200000 && bn > 0; ++its) {
            pool.run(NCH, [&](int c) {          // Ap = A pp, and pp.Ap
                int f0, f1; slice(c, f0, f1); double t = 0;
                for (int f = f0; f < f1; ++f) {
                    cplx sm = (3.0 + dg[size_t(f)]) * pp[size_t(f)];
                    for (int k = 0; k < 3; ++k) { const int h = 3 * f + k; sm -= std::conj(R4[size_t(h)]) * pp[size_t(HF[size_t(TW[size_t(h)])])]; }
                    Ap[size_t(f)] = sm;
                    t += std::real(std::conj(pp[size_t(f)]) * sm);
                }
                s1[size_t(c)] = t;
            });
            const double al = rz / total(s1);
            pool.run(NCH, [&](int c) {          // step x and r; precondition; |r|^2 and r.z
                int f0, f1; slice(c, f0, f1); double t1 = 0, t2 = 0;
                for (int f = f0; f < f1; ++f) {
                    x[size_t(f)] += al * pp[size_t(f)]; r[size_t(f)] -= al * Ap[size_t(f)];
                    t1 += std::norm(r[size_t(f)]);
                    zz[size_t(f)] = r[size_t(f)] / (3.0 + dg[size_t(f)]);
                    t2 += std::real(std::conj(r[size_t(f)]) * zz[size_t(f)]);
                }
                s1[size_t(c)] = t1; s2[size_t(c)] = t2;
            });
            rel = std::sqrt(total(s1)) / bn;
            if (rel < tol) { ++its; break; }
            const double rz2 = total(s2);
            const double be = rz2 / rz; rz = rz2;
            pool.run(NCH, [&](int c) {
                int f0, f1; slice(c, f0, f1);
                for (int f = f0; f < f1; ++f) pp[size_t(f)] = zz[size_t(f)] + be * pp[size_t(f)];
            });
        }
    };
    double lam1 = 0; int cg_it = 0, ev_it = 0; double rel = 1;
    if (o.field_shift > 0) {                    // L's smallest eigenvalue by inverse iteration
        std::vector<double> zero(static_cast<size_t>(nf), 0.0);
        std::vector<cplx> xv = rhs, yv;
        for (int k = 0; k < 30; ++k) {
            double xn = 0; for (const cplx& c : xv) xn += std::norm(c); xn = std::sqrt(xn);
            for (auto& c : xv) c /= xn;
            int it_ = 0; double rl = 1;
            cg(zero, xv, yv, 1e-8, it_, rl); ev_it += it_;
            double yn = 0; for (const cplx& c : yv) yn += std::norm(c); yn = std::sqrt(yn);
            const double l_new = 1.0 / yn;
            const bool done = k > 2 && std::abs(l_new - lam1) < 1e-4 * l_new;
            lam1 = l_new; xv = yv;
            if (done) break;
        }
    }
    std::vector<double> dg(static_cast<size_t>(nf));
    for (int f = 0; f < nf; ++f) dg[size_t(f)] = o.lam * wgt[size_t(f)] - o.field_shift * lam1;
    std::vector<cplx> U;
    bool on_gpu = false;
    if (o.field_solver) {               // the same system on the GPU (layout_gpu.cpp); the CPU below if it gives up
        FieldSystem A;
        A.nf = nf; A.nbr.resize(size_t(nh)); A.coef.resize(size_t(nh)); A.diag.resize(size_t(nf));
        for (int h = 0; h < nh; ++h) { A.nbr[size_t(h)] = HF[size_t(TW[size_t(h)])]; A.coef[size_t(h)] = std::conj(R4[size_t(h)]); }
        for (int f = 0; f < nf; ++f) A.diag[size_t(f)] = 3.0 + dg[size_t(f)];
        on_gpu = o.field_solver(A, rhs, U, 1e-10, cg_it);
        if (on_gpu) {
            double bn = 0, rn = 0;
            for (int f = 0; f < nf; ++f) {
                cplx sm = A.diag[size_t(f)] * U[size_t(f)];
                for (int k = 0; k < 3; ++k) sm -= A.coef[3 * size_t(f) + size_t(k)] * U[size_t(A.nbr[3 * size_t(f) + size_t(k)])];
                rn += std::norm(rhs[size_t(f)] - sm); bn += std::norm(rhs[size_t(f)]);
            }
            rel = bn > 0 ? std::sqrt(rn / bn) : 0.0;
        }
    }
    if (!on_gpu) cg(dg, rhs, U, 1e-10, cg_it, rel);
    for (auto& u : U) u /= (std::abs(u) + 1e-30);
    // singularities: matched jumps round each vertex + its angle defect
    std::vector<double> Js(size_t(nv), 0.0);
    pfor(nv, [&](int v) {
        for (int k = vs_start[size_t(v)]; k < vs_start[size_t(v) + 1]; ++k) {
            const int h = vs_h[size_t(k)], nx = TW[size_t(PRV[size_t(h)])];
            Js[size_t(v)] += std::arg(U[size_t(HF[size_t(nx)])] * std::conj(R4[size_t(PRV[size_t(h)])] * U[size_t(HF[size_t(h)])])) / 4;
        }
    });
    std::vector<double> idx(static_cast<size_t>(nv)); double isum = 0;
    // the indices sum to the Euler characteristic (2 for a sphere); the jumps' sign is whichever gets there. Was
    // tested against 2 alone: right for every closed sculpt so far (tunnels get closed first), wrong for a torus
    // (the local layout's doubled ring, 2026-12-06)
    const int euler = nv - NE + nf;
    for (int v = 0; v < nv; ++v) { idx[size_t(v)] = (Js[size_t(v)] + KV[size_t(v)]) / (2 * kPi); isum += idx[size_t(v)]; }
    if (std::abs(isum - euler) > 0.5) for (int v = 0; v < nv; ++v) idx[size_t(v)] = (-Js[size_t(v)] + KV[size_t(v)]) / (2 * kPi);
    std::vector<int> Q4(static_cast<size_t>(nv)); std::vector<uint8_t> sing(static_cast<size_t>(nv));
    std::vector<int> sv; double qfit = 0; int q3 = 0, q5 = 0, qo = 0, qsum = 0;
    for (int v = 0; v < nv; ++v) {
        Q4[size_t(v)] = int(std::nearbyint(idx[size_t(v)] * 4)); sing[size_t(v)] = Q4[size_t(v)] != 0;
        qfit = std::max(qfit, std::abs(idx[size_t(v)] * 4 - Q4[size_t(v)])); qsum += Q4[size_t(v)];
        if (sing[size_t(v)]) { sv.push_back(v); q3 += Q4[size_t(v)] == 1; q5 += Q4[size_t(v)] == -1; qo += std::abs(Q4[size_t(v)]) > 1; }
    }
    NearGrid vgrid; vgrid.build(V, 2 * EL);
    std::vector<int> TWV(static_cast<size_t>(nv)); double symd = 0;
    {
        std::vector<double> dv(static_cast<size_t>(nv), 0.0);
        // Symmetric = every vertex has a twin within 0.05 EL, so a search may stop there: a
        // vertex without one (-1, kInf) already decides "no", as the far twin it used to find did.
        pfor(nv, [&](int v) { TWV[size_t(v)] = vgrid.nearest(mirx(V[size_t(v)]), &dv[size_t(v)], 0.05 * EL); });
        for (double d : dv) symd = std::max(symd, d);
    }
    const bool SYM = symd < 0.05 * EL;
    {
        int tw = 0; for (int v : sv) tw += TWV[size_t(v)] >= 0 && sing[size_t(TWV[size_t(v)])];
        std::printf("[field] lam %g: %zu singularities (valence 3: %d, 5: %d, other: %d), index sum %.2f, quarter-fit %.3f, "
                    "solve %d steps (residual %.1e), shift %.2f x %.2e (%d steps); mirror %s", o.lam, sv.size(), q3, q5, qo, qsum / 4.0, qfit, cg_it, rel,
                    o.field_shift, lam1, ev_it, SYM ? "yes" : "no");
        if (SYM) std::printf(", twins singular %.0f%%", sv.empty() ? 100.0 : 100.0 * tw / double(sv.size()));
        std::printf(" [%.1f s]\n", secs()); std::fflush(stdout);
    }
    if (!o.dump_prefix.empty())
        if (FILE* f = std::fopen((o.dump_prefix + "-sing.txt").c_str(), "w")) {
            for (int v : sv) std::fprintf(f, "%.6f %.6f %.6f %d\n", V[size_t(v)].x, V[size_t(v)].y, V[size_t(v)].z, Q4[size_t(v)]);
            std::fclose(f);
        }

    // ---- vertex field + tracing graph ----
    std::vector<int> hv(size_t(nv), 0);
    for (int h = 0; h < nh; ++h) hv[size_t(HA[size_t(h)])] = h;
    std::vector<P3> e1v(static_cast<size_t>(nv)), e2v(static_cast<size_t>(nv));
    pfor(nv, [&](int v) {
        const P3 e = HV[size_t(hv[size_t(v)])];
        e1v[size_t(v)] = unit(e - VN[size_t(v)] * dot(e, VN[size_t(v)])); e2v[size_t(v)] = cross(VN[size_t(v)], e1v[size_t(v)]);
    });
    std::vector<double> ALF(static_cast<size_t>(nv));
    {
        std::vector<P3> D(static_cast<size_t>(nf));
        pfor(nf, [&](int f) { const double ps = std::arg(U[size_t(f)]) / 4; D[size_t(f)] = E1[size_t(f)] * std::cos(ps) + E2[size_t(f)] * std::sin(ps); });
        pfor(nv, [&](int v) {
            cplx acc(0, 0);
            for (int k = vs_start[size_t(v)]; k < vs_start[size_t(v) + 1]; ++k) {
                const int h = vs_h[size_t(k)]; const P3 d = D[size_t(HF[size_t(h)])];
                const double be = std::atan2(dot(d, e2v[size_t(v)]), dot(d, e1v[size_t(v)]));
                acc += CA[size_t(h)] * std::polar(1.0, 4 * be);
            }
            ALF[size_t(v)] = std::arg(acc) / 4;
        });
    }
    auto DIR = [&](int v, int d) {
        const double a = ALF[size_t(v)] + d * kPi / 2;
        return e1v[size_t(v)] * std::cos(a) + e2v[size_t(v)] * std::sin(a);
    };
    auto label = [&](int v, P3 vec) {
        const double g = std::atan2(dot(vec, e2v[size_t(v)]), dot(vec, e1v[size_t(v)]));
        const int k = int(std::nearbyint(std::arg(std::polar(1.0, g - ALF[size_t(v)])) / (kPi / 2)));
        return ((k % 4) + 4) % 4;
    };
    const int NN = 4 * nv;
    struct L1 { int s, d; double dr, l; };
    std::vector<L1> l1;
    std::vector<int> l1s(size_t(NN) + 1, 0);
    {   // one link per half-edge off the singularities, then grouped by start node keeping half-edge order (a
        // counting sort: the same order as the stable sort it replaces)
        std::vector<L1> lh(static_cast<size_t>(nh)); std::vector<uint8_t> keep(static_cast<size_t>(nh), 0);
        pfor(nh, [&](int h) {
            const int i = HA[size_t(h)], j = HB[size_t(h)];
            if (sing[size_t(i)] || sing[size_t(j)]) return;
            const P3 t = V[size_t(j)] - V[size_t(i)], tt = t - VN[size_t(i)] * dot(t, VN[size_t(i)]);
            const int d = label(i, tt); const P3 fd = DIR(i, d);
            lh[size_t(h)] = {4 * i + d, 4 * j + label(j, fd), dot(t, cross(VN[size_t(i)], fd)), len(t)}; keep[size_t(h)] = 1;
        });
        for (int h = 0; h < nh; ++h) if (keep[size_t(h)]) l1s[size_t(lh[size_t(h)].s) + 1]++;
        for (int i = 0; i < NN; ++i) l1s[size_t(i) + 1] += l1s[size_t(i)];
        l1.resize(size_t(l1s[size_t(NN)]));
        std::vector<int> fl(l1s.begin(), l1s.end() - 1);
        for (int h = 0; h < nh; ++h) if (keep[size_t(h)]) l1[size_t(fl[size_t(lh[size_t(h)].s)]++)] = lh[size_t(h)];
    }
    // Each node's links: its one-step ones, then its two-step ones (through each one-step end), sorted by (end,
    // weight) keeping that order on ties, the first per end kept. Node by node on the pool, this is the same list
    // one stable sort of every node's links gave, without the 14M-entry sort (0.7 s on the chameleon, 2026-12-03).
    std::vector<int> gstart(size_t(NN) + 1, 0), gsrc, gdst, gmid; std::vector<double> gw;
    {
        struct GL { int d, m; double w; };
        struct Chunk { std::vector<int> src, dst, mid; std::vector<double> w; };
        std::vector<Chunk> ck(64);
        pool.run(64, [&](int c) {
            const int s0 = int(int64_t(NN) * c / 64), s1 = int(int64_t(NN) * (c + 1) / 64);
            Chunk& C = ck[size_t(c)];
            std::vector<GL> loc;
            for (int sn = s0; sn < s1; ++sn) {
                loc.clear();
                for (int k = l1s[size_t(sn)]; k < l1s[size_t(sn) + 1]; ++k) { const L1& e = l1[size_t(k)]; loc.push_back({e.d, -1, std::abs(e.dr) + o.eps * e.l}); }
                for (int k = l1s[size_t(sn)]; k < l1s[size_t(sn) + 1]; ++k) {
                    const L1& e = l1[size_t(k)];
                    for (int k2 = l1s[size_t(e.d)]; k2 < l1s[size_t(e.d) + 1]; ++k2) {
                        const L1& e2 = l1[size_t(k2)];
                        if (e.s / 4 == e2.d / 4) continue;
                        loc.push_back({e2.d, e.d, std::abs(e.dr + e2.dr) + o.eps * (e.l + e2.l)});
                    }
                }
                std::stable_sort(loc.begin(), loc.end(), [](const GL& a, const GL& b) { return a.d != b.d ? a.d < b.d : a.w < b.w; });
                for (size_t k = 0; k < loc.size(); ++k) {
                    if (k > 0 && loc[k].d == loc[k - 1].d) continue;
                    C.src.push_back(sn); C.dst.push_back(loc[k].d); C.mid.push_back(loc[k].m); C.w.push_back(loc[k].w + 1e-9);
                }
            }
        });
        size_t tot = 0; for (const Chunk& C : ck) tot += C.dst.size();
        gsrc.reserve(tot); gdst.reserve(tot); gmid.reserve(tot); gw.reserve(tot);
        for (Chunk& C : ck) {
            for (int sn : C.src) gstart[size_t(sn) + 1]++;
            gsrc.insert(gsrc.end(), C.src.begin(), C.src.end()); gdst.insert(gdst.end(), C.dst.begin(), C.dst.end());
            gmid.insert(gmid.end(), C.mid.begin(), C.mid.end()); gw.insert(gw.end(), C.w.begin(), C.w.end());
            C = Chunk{};
        }
        for (int i = 0; i < NN; ++i) gstart[size_t(i) + 1] += gstart[size_t(i)];
    }
    std::printf("[graph] %d nodes, %zu links [%.1f s]\n", NN, gdst.size(), secs()); std::fflush(stdout);
    std::vector<int> MIRN;
    if (SYM) {
        MIRN.resize(size_t(NN));
        pfor(nv, [&](int v) { for (int d = 0; d < 4; ++d) MIRN[size_t(4 * v + d)] = 4 * TWV[size_t(v)] + label(TWV[size_t(v)], mirx(DIR(v, d))); });
    }
    yield_point();
    std::vector<uint8_t> SEAM(static_cast<size_t>(nv));
    for (int v = 0; v < nv; ++v) SEAM[size_t(v)] = std::abs(V[size_t(v)].x) < 1e-6;
    yield_point();

    // ---- trace: shortest field path from node s, back to s (loop) or to the nearest terminal ----
    // search scratch, one per thread that traces: distances and links reset only where a search went
    struct Scratch { std::vector<double> dist; std::vector<int> plink, touched, vstamp; int vstamp_n = 0; };
    auto scratch = [&](Scratch& t) { if (t.dist.empty()) { t.dist.assign(size_t(NN), kInf); t.plink.assign(size_t(NN), -1); t.vstamp.assign(size_t(nv), 0); } };
    Scratch main_ts; scratch(main_ts);
    std::vector<int>& vstamp = main_ts.vstamp; int& vstamp_n = main_ts.vstamp_n;
    auto trace_ts = [&](Scratch& T, int s, const std::vector<uint8_t>& blocked, const std::vector<uint8_t>& terminal, bool loop) -> std::optional<Path> {
        std::vector<double>& dist = T.dist; std::vector<int>& plink = T.plink; std::vector<int>& touched = T.touched;
        for (int t : touched) { dist[size_t(t)] = kInf; plink[size_t(t)] = -1; }
        touched.clear();
        using QE = std::pair<double, int>;
        std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
        dist[size_t(s)] = 0; touched.push_back(s); pq.push({0.0, s});
        double best = kInf; int bestlink = -1, end = -1;
        while (!pq.empty()) {
            const auto [du, u] = pq.top(); pq.pop();
            if (du > dist[size_t(u)]) continue;
            if (loop) { if (du >= best) break; }
            else if (terminal[size_t(u)] && u / 4 != s / 4) { end = u; break; }
            if (terminal[size_t(u)] && u != s) continue;
            for (int e = gstart[size_t(u)]; e < gstart[size_t(u) + 1]; ++e) {
                const int v = gdst[size_t(e)];
                if (blocked[size_t(v)]) continue;
                const int m = gmid[size_t(e)];
                if (m >= 0 && (blocked[size_t(m)] || terminal[size_t(m)])) continue;
                const double nd = du + gw[size_t(e)];
                if (loop && v == s) { if (nd < best) { best = nd; bestlink = e; } continue; }
                if (nd < dist[size_t(v)]) {
                    if (dist[size_t(v)] == kInf) touched.push_back(v);
                    dist[size_t(v)] = nd; plink[size_t(v)] = e; pq.push({nd, v});
                }
            }
        }
        std::vector<int> links;
        int cur;
        if (loop) { if (bestlink < 0) return std::nullopt; cur = gsrc[size_t(bestlink)]; }
        else { if (end < 0) return std::nullopt; cur = end; }
        Path p; p.closed = loop; p.cost = dist[size_t(cur)];
        while (cur != s) {
            const int e = plink[size_t(cur)];
            if (e < 0) return std::nullopt;
            links.push_back(e); cur = gsrc[size_t(e)];
        }
        std::reverse(links.begin(), links.end());
        if (loop) links.push_back(bestlink);
        p.nodes.push_back(s);
        for (int e : links) { if (gmid[size_t(e)] >= 0) p.nodes.push_back(gmid[size_t(e)]); p.nodes.push_back(gdst[size_t(e)]); }
        if (loop) p.nodes.pop_back();
        ++T.vstamp_n;
        for (int nd : p.nodes) { if (T.vstamp[size_t(nd / 4)] == T.vstamp_n) return std::nullopt; T.vstamp[size_t(nd / 4)] = T.vstamp_n; }
        return p;
    };
    auto trace = [&](int s, const std::vector<uint8_t>& blocked, const std::vector<uint8_t>& terminal, bool loop) {
        return trace_ts(main_ts, s, blocked, terminal, loop);
    };
    // many independent searches at once (same blocks for all), answers in the order asked: the loops round
    // ran ~60 whole-surface searches one after another, half the trace on big merges (2026-12-02). At most 8
    // scratches: each is ~12 bytes a field node (~30 MB at 600k verts).
    std::vector<Scratch> par_ts;
    auto trace_many = [&](const std::vector<std::pair<int, bool>>& jobs, const std::vector<uint8_t>& blocked, const std::vector<uint8_t>& terminal) {
        std::vector<std::optional<Path>> out(jobs.size());
        const int K = int(std::min<size_t>(jobs.size(), 8));
        if (int(par_ts.size()) < K) par_ts.resize(size_t(K));
        pool.run(K, [&](int k) {
            scratch(par_ts[size_t(k)]);
            for (size_t j = size_t(k); j < jobs.size(); j += size_t(K)) out[j] = trace_ts(par_ts[size_t(k)], jobs[j].first, blocked, terminal, jobs[j].second);
        });
        return out;
    };

    // ---- layout state + analysis ----
    std::map<int, Path> paths; int next_id = 0;
    auto add = [&](const Path& p) { const int id = next_id++; paths[id] = p; return id; };
    auto vlab = [&]() {                           // per vertex: bit k = a path runs through it along axis k
        std::vector<uint8_t> vl(size_t(nv), 0);
        for (const auto& kv : paths) for (int nd : kv.second.nodes) vl[size_t(nd / 4)] |= uint8_t(1 << (nd % 2));
        return vl;
    };
    auto conflicts = [&](const std::vector<int>& nodes, const std::vector<uint8_t>& vl) {
        for (int nd : nodes) if (vl[size_t(nd / 4)] & (1 << (nd % 2))) return true;
        return false;
    };
    auto mirror_of = [&](const Path& p) { Path q = p; for (int& nd : q.nodes) nd = MIRN[size_t(nd)]; return q; };
    auto vset = [&](const std::vector<int>& nodes) {
        std::vector<int> s; s.reserve(nodes.size());
        for (int nd : nodes) s.push_back(nd / 4);
        std::sort(s.begin(), s.end()); s.erase(std::unique(s.begin(), s.end()), s.end()); return s;
    };
    auto flip = [](int x) { return 4 * (x / 4) + (x % 4 + 2) % 4; };
    auto symmetrize = [&](const Path& p) -> std::optional<Path> {
        // a path crossing the mirror line rebuilt from its +x part and that part's mirror, so it is exactly its
        // own twin; none when it can't be (crosses at a slant, or more than once / twice)
        std::vector<int> nd = p.nodes, ks;
        for (size_t k = 0; k < nd.size(); ++k) if (SEAM[size_t(nd[k] / 4)]) ks.push_back(int(k));
        auto rmir = [&](const std::vector<int>& seg) {
            std::vector<int> m; for (auto it = seg.rbegin(); it != seg.rend(); ++it) m.push_back(flip(MIRN[size_t(*it)]));
            return m;
        };
        std::vector<int> o2;
        if (!p.closed) {
            if (ks.size() != 1 || ks[0] == 0 || ks[0] == int(nd.size()) - 1) return std::nullopt;
            int k = ks[0];
            if (V[size_t(nd[0] / 4)].x < 0) {
                std::vector<int> r2; for (auto it = nd.rbegin(); it != nd.rend(); ++it) r2.push_back(flip(*it));
                nd = r2; k = int(nd.size()) - 1 - k;
            }
            o2.assign(nd.begin(), nd.begin() + k + 1);
            const auto m = rmir(std::vector<int>(nd.begin(), nd.begin() + k));
            o2.insert(o2.end(), m.begin(), m.end());
        } else {
            if (ks.size() != 2) return std::nullopt;
            const int a = ks[0], b = ks[1];
            std::vector<int> s1(nd.begin() + a, nd.begin() + b + 1), s2(nd.begin() + b, nd.end());
            s2.insert(s2.end(), nd.begin(), nd.begin() + a + 1);
            double m1 = 0; for (int x : s1) m1 += V[size_t(x / 4)].x;
            const std::vector<int>& seg = m1 / double(s1.size()) >= 0 ? s1 : s2;
            o2 = seg;
            const auto m = rmir(std::vector<int>(seg.begin() + 1, seg.end() - 1));
            o2.insert(o2.end(), m.begin(), m.end());
        }
        const int cnt = int(o2.size()) - (p.closed ? 0 : 1);
        for (int k = 0; k < cnt; ++k) {
            const int a_ = o2[size_t(k)], b_ = o2[size_t((k + 1) % int(o2.size()))];
            if (SEAM[size_t(a_ / 4)] && label(a_ / 4, V[size_t(b_ / 4)] - V[size_t(a_ / 4)]) != a_ % 4) return std::nullopt;
        }
        ++vstamp_n;
        for (int x : o2) { if (vstamp[size_t(x / 4)] == vstamp_n) return std::nullopt; vstamp[size_t(x / 4)] = vstamp_n; }
        Path q = p; q.nodes = o2; return q;
    };
    auto hugs_twin = [&](const Path& p, const Path& q) {
        // a path running close beside its own mirror twin leaves a sliver patch on the mirror line
        int close = 0;
        for (int a : p.nodes) {
            double bd = kInf;
            for (int b : q.nodes) bd = std::min(bd, len(V[size_t(a / 4)] - V[size_t(b / 4)]));
            close += bd < 4 * EL;
        }
        return close > 0.2 * double(p.nodes.size());
    };

    // ---- patch labelling, updated in place between calls ----
    // A path's nodes never change after add(), so the set of path ids pins the whole state. Each call diffs
    // that set against the last call's and re-floods only the patches a path came or went from. Inside, a patch
    // keeps a slot for its life (a_lab = slot per face; a_faces / a_info per slot, empty = free): numbering by
    // lowest face here shifted every later patch on each change and rewrote half the faces each time (1.3 s of
    // the chameleon, 2026-12-03). analyse() numbers them by lowest face, as a full pass does, so callers of a
    // State see the same answer as ever.
    State s_snap; bool s_fresh = false;                       // what analyse() hands out, until the labels change
    std::vector<int> a_ids;                                   // the path ids the state is for
    std::unordered_map<int, std::vector<int>> a_he;           // per path: the half-edges it runs along, by step
    std::vector<int> a_pe(size_t(NE), -1), a_pk(size_t(NE), -1), a_lab(size_t(nf), -1);
    std::vector<std::vector<int>> a_faces;                    // per slot: its faces, ascending (empty: slot free)
    std::vector<PInfo> a_info;
    std::unordered_map<int, std::vector<std::pair<int, int>>> a_multi;   // edge two+ paths run along: every (id, step); the highest id owns it
    bool a_have = false;
    std::vector<int> a_fst(size_t(nf), 0), a_vst(size_t(nv), 0); int a_st = 0;
    auto lab_at = [&](int h, int end) {      // field label of travel along h at its start (0) / end (1)
        const int e = EID[size_t(h)]; const auto& nd = paths.at(a_pe[size_t(e)]).nodes; const int k = a_pk[size_t(e)], m = int(nd.size());
        const bool fwd = nd[size_t(k)] / 4 == HA[size_t(h)];
        if (end == 0) return fwd ? nd[size_t(k)] % 4 : (nd[size_t((k + 1) % m)] % 4 + 2) % 4;
        return fwd ? nd[size_t((k + 1) % m)] % 4 : (nd[size_t(k)] % 4 + 2) % 4;
    };
    std::unordered_map<int, int> outh;
    auto patch_info = [&](const std::vector<int>& hs, int nvp, int nfp, double area, std::vector<int> sg) {
        PInfo st; st.area = area;
        if (hs.empty()) { st.why = "no border"; return st; }
        const int eul = nvp - (3 * nfp + int(hs.size())) / 2 + nfp;
        outh.clear(); bool pinch = false;
        for (int h : hs) { if (outh.count(HA[size_t(h)])) pinch = true; outh[HA[size_t(h)]] = h; }
        if (pinch || eul != 1) { st.why = pinch ? "not a disc (border touches itself)" : "not a disc (euler " + std::to_string(eul) + ")"; return st; }
        std::vector<int> loop{hs[0]};
        for (;;) {
            auto it = outh.find(HB[size_t(loop.back())]);
            if (it == outh.end() || it->second == loop[0]) break;
            loop.push_back(it->second);
            if (loop.size() > hs.size()) break;
        }
        if (loop.size() != hs.size()) { st.why = "two borders"; return st; }
        const int m = int(loop.size());
        std::vector<int> turns(static_cast<size_t>(m));
        bool inward = false;
        for (int q = 0; q < m; ++q) {
            turns[size_t(q)] = ((lab_at(loop[size_t((q + 1) % m)], 0) - lab_at(loop[size_t(q)], 1)) % 4 + 4) % 4;
            inward = inward || turns[size_t(q)] >= 2;
        }
        if (inward) {
            st.n = -1; st.why = "inward turn";
            for (int q = 0; q < m; ++q)
                if (turns[size_t(q)] >= 2)
                    st.inward.push_back({HB[size_t(loop[size_t(q)])], lab_at(loop[size_t(q)], 1), (lab_at(loop[size_t((q + 1) % m)], 0) + 2) % 4});
            return st;
        }
        for (int q = 0; q < m; ++q) if (turns[size_t(q)] == 1) st.cq.push_back(q);
        const int nn = int(st.cq.size()); st.n = nn;
        for (int q : st.cq) st.corners.push_back({HB[size_t(loop[size_t(q)])], HF[size_t(loop[size_t(q)])]});
        st.ln.resize(size_t(m));
        for (int q = 0; q < m; ++q) { const int h = loop[size_t(q)]; st.ln[size_t(q)] = std::abs(dot(HV[size_t(h)], DIR(HA[size_t(h)], lab_at(h, 0)))); }
        st.loop = loop; st.has_loop = true;
        if (nn < 3 || nn > o.max_sides) { st.why = std::to_string(nn) + " sides"; return st; }
        st.valid = true;
        std::vector<double> e_;
        for (int a = 0; a < nn; ++a) {
            const int q0 = st.cq[size_t(a)], q1 = st.cq[size_t((a + 1) % nn)];
            int q = (q0 + 1) % m; double sm = 0;
            for (;;) { sm += st.ln[size_t(q)]; if (q == q1) break; q = (q + 1) % m; }
            e_.push_back(sm);
        }
        const double tol = *std::min_element(e_.begin(), e_.end());
        auto E = [&](int i) { return e_[size_t(((i % nn) + nn) % nn)]; };
        bool g = true;
        if (nn == 4) g = std::abs(E(0) - E(2)) <= tol && std::abs(E(1) - E(3)) <= tol;
        else if (nn == 3) { for (int q = 0; q < 3; ++q) g = g && E(q) <= E(q + 1) + E(q + 2) + tol; }
        else if (nn == 5) { for (int q = 0; q < 5; ++q) g = g && E(q) + E(q + 1) + E(q + 4) + tol >= E(q + 2) + E(q + 3); }
        else { for (int q = 0; q < nn; ++q) g = g && E(q) <= E(q + 2) + E(q + 4) + tol; }
        st.geom = g;
        // Balance: a 3- or 5-sided patch is filled from a middle pole, one spoke per corner gap; each spoke's
        // length follows from the sides (a 5-sided side is the sum of its two spokes, so spoke q =
        // (E(q) + E(q+1) + E(q+4) - E(q+2) - E(q+3)) / 2, the same sums as the rule above). A spoke near
        // zero leaves one wedge a sliver even when the rule passes (goggs brow 2026-12-05: about one cell).
        if (nn == 3 || nn == 5) {
            double mean = 0; for (double x : e_) mean += x; mean /= nn;
            double sp = kInf;
            for (int q = 0; q < nn; ++q)
                sp = std::min(sp, nn == 3 ? 0.5 * (E(q + 1) + E(q + 2) - E(q))
                                          : 0.5 * (E(q) + E(q + 1) + E(q + 4) - E(q + 2) - E(q + 3)));
            st.bal = sp / std::max(mean, 1e-12);
        }
        bool big = area > o.max_area * TOTA;
        if (nn == 4) {
            const double pa = 0.25 * (E(0) + E(2)) * (E(1) + E(3)), q = area / std::max(pa, 1e-12);
            big = big || !(1.0 / o.iso <= q && q <= o.iso);
        }
        st.size = !big;
        st.small = area >= o.min_cells * HQ * HQ;
        std::sort(sg.begin(), sg.end());
        std::vector<int> want;
        if (nn == 3) want = {1}; else if (nn == 5) want = {-1}; else if (nn == 6) want = {-2};
        st.vm = sg == want;
        return st;
    };
    // a path's edges into a_pe / a_pk. An edge two paths share is owned by the higher id, as a full pass
    // writing them in id order leaves it; a_multi remembers the others for when the owner goes.
    auto put = [&](int id) {
        const auto& nd = paths.at(id).nodes; const int m = int(nd.size()), cnt = paths.at(id).closed ? m : m - 1;
        auto& he = a_he[id]; he.clear();
        for (int k = 0; k < cnt; ++k) {
            const int h = hedge(nd[size_t(k)] / 4, nd[size_t((k + 1) % m)] / 4), e = EID[size_t(h)];
            he.push_back(h);
            if (a_pe[size_t(e)] >= 0) {
                auto& ml = a_multi[e];
                if (ml.empty()) ml.push_back({a_pe[size_t(e)], a_pk[size_t(e)]});
                ml.push_back({id, k});
                if (id < a_pe[size_t(e)]) continue;
            }
            a_pe[size_t(e)] = id; a_pk[size_t(e)] = k;
        }
    };
    auto unput = [&](int id, int e) {
        auto it = a_multi.find(e);
        if (it == a_multi.end()) { a_pe[size_t(e)] = -1; a_pk[size_t(e)] = -1; return; }
        auto& ml = it->second;
        ml.erase(std::remove_if(ml.begin(), ml.end(), [&](const std::pair<int, int>& x) { return x.first == id; }), ml.end());
        const auto top = *std::max_element(ml.begin(), ml.end());
        a_pe[size_t(e)] = top.first; a_pk[size_t(e)] = top.second;
        if (ml.size() < 2) a_multi.erase(it);
    };
    // a_new: the slots the last update_labels() flooded afresh; empty when nothing changed
    std::vector<int> a_new;
    bool a_full_last = false;                                 // the last update_labels() that did anything flooded every face
    std::vector<int> a_comp(size_t(nf), 0);                   // flood scratch: each re-flooded face's piece
    auto update_labels = [&]() {
        yield_point();
        std::vector<int> ids; ids.reserve(paths.size());
        for (const auto& kv : paths) ids.push_back(kv.first);
        if (a_have && ids == a_ids) { a_new.clear(); return; }
        for (bool full = !a_have;; full = true) {
            s_fresh = false;
            std::vector<int> grow, dead;          // faces to re-flood (ascending); the slots they leave
            if (!full) {
                std::vector<int> gone, came;
                std::set_difference(a_ids.begin(), a_ids.end(), ids.begin(), ids.end(), std::back_inserter(gone));
                std::set_difference(ids.begin(), ids.end(), a_ids.begin(), a_ids.end(), std::back_inserter(came));
                std::vector<char> hit(a_faces.size(), 0);
                for (int id : gone) {
                    for (int h : a_he[id]) {
                        unput(id, EID[size_t(h)]);
                        hit[size_t(a_lab[size_t(HF[size_t(h)])])] = 1; hit[size_t(a_lab[size_t(HF[size_t(TW[size_t(h)])])])] = 1;
                    }
                    a_he.erase(id);
                }
                for (int id : came) {
                    put(id);
                    for (int h : a_he[id]) { hit[size_t(a_lab[size_t(HF[size_t(h)])])] = 1; hit[size_t(a_lab[size_t(HF[size_t(TW[size_t(h)])])])] = 1; }
                }
                // the hit patches' face lists are each ascending: merged, not sorted
                for (int r = 0; r < int(a_faces.size()); ++r) {
                    if (!hit[size_t(r)]) continue;
                    dead.push_back(r);
                    const size_t mid = grow.size();
                    grow.insert(grow.end(), a_faces[size_t(r)].begin(), a_faces[size_t(r)].end());
                    std::inplace_merge(grow.begin(), grow.begin() + std::ptrdiff_t(mid), grow.end());
                }
            }
            if (full) {
                std::fill(a_pe.begin(), a_pe.end(), -1); std::fill(a_pk.begin(), a_pk.end(), -1); a_he.clear(); a_multi.clear();
                for (int id : ids) put(id);
                grow.resize(size_t(nf)); std::iota(grow.begin(), grow.end(), 0);
                a_faces.clear(); a_info.clear();
            }
            // flood the re-labelled faces, lowest face first: pieces come out in order of their lowest face
            const int pend = ++a_st, done = ++a_st; bool leak = false;
            for (int f : grow) a_fst[size_t(f)] = pend;
            int npc = 0; std::vector<int> stk, csize;
            for (int f0 : grow) {
                if (a_fst[size_t(f0)] != pend) continue;
                yield_point();
                const int c = npc++; csize.push_back(0);
                a_fst[size_t(f0)] = done; stk.assign(1, f0);
                while (!stk.empty()) {
                    const int f = stk.back(); stk.pop_back(); a_comp[size_t(f)] = c; ++csize[size_t(c)];
                    for (int k = 0; k < 3; ++k) {
                        const int h = 3 * f + k;
                        if (a_pe[size_t(EID[size_t(h)])] >= 0) continue;
                        const int g = HF[size_t(TW[size_t(h)])];
                        if (a_fst[size_t(g)] == pend) { a_fst[size_t(g)] = done; stk.push_back(g); }
                        else if (a_fst[size_t(g)] != done) leak = true;   // reached a patch thought untouched
                    }
                }
            }
            if (leak) { std::printf("[trace] patch labels drifted, full pass\n"); continue; }
            // each piece's faces, ascending (grow is), into a slot: the lowest free one
            std::vector<std::vector<int>> comps(static_cast<size_t>(npc));
            for (int c = 0; c < npc; ++c) comps[size_t(c)].reserve(size_t(csize[size_t(c)]));
            for (int f : grow) comps[size_t(a_comp[size_t(f)])].push_back(f);
            for (int r : dead) { a_faces[size_t(r)].clear(); a_faces[size_t(r)].shrink_to_fit(); a_info[size_t(r)] = PInfo{}; }
            a_new.clear();
            size_t scan = 0;
            for (int c = 0; c < npc; ++c) {
                while (scan < a_faces.size() && !a_faces[scan].empty()) ++scan;
                if (scan == a_faces.size()) { a_faces.emplace_back(); a_info.emplace_back(); }
                const int r = int(scan);
                a_faces[size_t(r)] = std::move(comps[size_t(c)]);
                for (int f : a_faces[size_t(r)]) a_lab[size_t(f)] = r;
                a_new.push_back(r);
            }
            std::vector<int> newi(a_faces.size(), -1);
            for (size_t i = 0; i < a_new.size(); ++i) newi[size_t(a_new[i])] = int(i);
            std::vector<std::vector<int>> sp(a_new.size());
            for (int v : sv) { const int i = newi[size_t(a_lab[size_t(HF[size_t(hv[size_t(v)])])])]; if (i >= 0) sp[size_t(i)].push_back(Q4[size_t(v)]); }
            std::vector<int> hs;
            for (size_t i = 0; i < a_new.size(); ++i) {
                yield_point();
                const int r = a_new[i];
                hs.clear(); double area = 0; int nvp = 0; const int vst = ++a_st;
                for (int f : a_faces[size_t(r)]) {
                    area += FAR[size_t(f)];
                    for (int k = 0; k < 3; ++k) {
                        const int h = 3 * f + k, v = HA[size_t(h)];
                        if (a_lab[size_t(HF[size_t(TW[size_t(h)])])] != r) hs.push_back(h);
                        if (a_vst[size_t(v)] != vst) { a_vst[size_t(v)] = vst; ++nvp; }
                    }
                }
                a_info[size_t(r)] = patch_info(hs, nvp, int(a_faces[size_t(r)].size()), area, std::move(sp[i]));
            }
            a_ids = ids; a_have = true; a_full_last = full;
            break;
        }
    };
    // the State callers read: patches numbered by their lowest face (a full pass's numbering)
    auto analyse = [&]() {
        yield_point();   // web: hand the frame its turn before each whole-mesh relabel
        update_labels();
        if (!s_fresh) {
            std::vector<std::pair<int, int>> ord;     // (lowest face, slot)
            for (int r = 0; r < int(a_faces.size()); ++r) if (!a_faces[size_t(r)].empty()) ord.push_back({a_faces[size_t(r)][0], r});
            std::sort(ord.begin(), ord.end());
            std::vector<int> rank(a_faces.size(), -1);
            auto info = std::make_shared<std::vector<PInfo>>(); info->reserve(ord.size());
            for (size_t i = 0; i < ord.size(); ++i) { rank[size_t(ord[i].second)] = int(i); info->push_back(a_info[size_t(ord[i].second)]); }
            auto lab = std::make_shared<std::vector<int>>(size_t(nf));
            for (int f = 0; f < nf; ++f) (*lab)[size_t(f)] = rank[size_t(a_lab[size_t(f)])];
            s_snap.lab.p = std::move(lab); s_snap.pe.p = std::make_shared<std::vector<int>>(a_pe);
            s_snap.info.p = std::move(info); s_fresh = true;
        }
        return s_snap;
    };
    auto count_bad = [](const State& S) { int b = 0; for (const auto& s : S.info) b += !s.valid; return b; };
    // the same count, straight off the live slots: no State built. A State copies the whole face labelling
    // and edge owners (two mesh-sized arrays) for callers that read them; the repair's trial cuts only want
    // this number, and a big patch tries thousands of them (goggins at R512: minutes a repair step, 2026-12-05).
    auto live_bad = [&]() {
        update_labels();
        int b = 0;
        for (size_t r = 0; r < a_faces.size(); ++r) b += !a_faces[r].empty() && !a_info[r].valid;
        return b;
    };
    // sides past max_sides, summed over the patches that have too many (after live_bad(): the slots are current)
    auto live_excess = [&]() {
        int x = 0;
        for (size_t r = 0; r < a_faces.size(); ++r)
            if (!a_faces[r].empty() && !a_info[r].valid && a_info[r].has_loop && a_info[r].n > o.max_sides) x += a_info[r].n - o.max_sides;
        return x;
    };
    auto patch_of_vert = [&](const State& S, int v) { return S.lab[size_t(HF[size_t(hv[size_t(v)])])]; };

    // distance to the paths so far, on the mesh edges
    auto vdist_update = [&](const std::vector<int>& src, std::vector<double>& d) {
        using QE = std::pair<double, int>;
        std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
        for (int s : src) if (d[size_t(s)] > 0) { d[size_t(s)] = 0; pq.push({0.0, s}); }
        while (!pq.empty()) {
            const auto [du, u] = pq.top(); pq.pop();
            if (du > d[size_t(u)]) continue;
            for (int k = vs_start[size_t(u)]; k < vs_start[size_t(u) + 1]; ++k) {
                const int h = vs_h[size_t(k)], v = HB[size_t(h)]; const double nd = du + len(HV[size_t(h)]);
                if (nd < d[size_t(v)]) { d[size_t(v)] = nd; pq.push({nd, v}); }
            }
        }
    };

    // distance to the paths so far, kept from round to round: paths only get added until the clean-up, so
    // each round extends it from the new paths instead of starting over (a path gone = start over)
    std::vector<double> dd; std::set<int> dd_ids;
    auto run_round = [&](std::vector<Path>& cands, const std::string& tag) {
        if (cands.empty()) return 0;
        // reads update_labels()' own arrays: a State snapshot per kept path copied ~10 MB each time (2026-12-03)
        update_labels();
        auto info_of_vert = [&](int v) -> const PInfo& { return a_info[size_t(a_lab[size_t(HF[size_t(hv[size_t(v)])])])]; };
        {
            bool gone = dd.empty();
            for (int id : dd_ids) if (!paths.count(id)) { gone = true; break; }
            if (gone) { dd.assign(size_t(nv), kInf); dd_ids.clear(); }
            std::vector<int> pv;
            for (const auto& kv : paths) if (dd_ids.insert(kv.first).second) for (int nd : kv.second.nodes) pv.push_back(nd / 4);
            vdist_update(pv, dd);
        }
        std::vector<double>& d = dd;
        auto score = [&](const Path& p) { double s = kInf; for (int nd : p.nodes) s = std::min(s, d[size_t(nd / 4)]); return s; };
        std::priority_queue<std::pair<double, int>> heap;
        for (int k = 0; k < int(cands.size()); ++k) heap.push({score(cands[size_t(k)]), -k});
        int n_in = 0;
        while (!heap.empty()) {
            yield_point();
            const int k = -heap.top().second; heap.pop();
            Path p = cands[size_t(k)];
            const double sc = score(p);
            if (!heap.empty() && sc < heap.top().first - 1e-12) { heap.push({sc, -k}); continue; }
            auto vl = vlab();
            if (conflicts(p.nodes, vl)) continue;
            bool any_inner = false, need = false;
            for (int nd : p.nodes) {
                const int v = nd / 4;
                if (vl[size_t(v)]) continue;
                any_inner = true;
                need = need || !ok_all(info_of_vert(v));
            }
            if (!any_inner || !need) continue;
            bool same = true; Path q;
            if (SYM) {
                q = mirror_of(p);
                same = vset(q.nodes) == vset(p.nodes);
                if (!same && hugs_twin(p, q)) {
                    auto ps = symmetrize(p);
                    if (!ps) continue;
                    p = *ps; q = p; same = true;
                    vl = vlab();
                    if (conflicts(p.nodes, vl)) continue;
                }
                if (!same) {
                    auto vl2 = vl;
                    for (int nd : p.nodes) vl2[size_t(nd / 4)] |= uint8_t(1 << (nd % 2));
                    if (conflicts(q.nodes, vl2)) continue;
                }
            }
            dd_ids.insert(add(p));
            if (SYM && !same) dd_ids.insert(add(q));
            ++n_in;
            update_labels();
            std::vector<int> nvx;
            for (int nd : p.nodes) nvx.push_back(nd / 4);
            if (SYM && !same) for (int nd : q.nodes) nvx.push_back(nd / 4);
            vdist_update(nvx, d);
        }
        int bad = 0, unq = 0;
        int npat = 0;
        for (size_t r = 0; r < a_info.size(); ++r) {
            if (a_faces[r].empty()) continue;
            ++npat; bad += !a_info[r].valid; unq += !ok_all(a_info[r]);
        }
        std::printf("[%s] %zu candidates, %d kept%s -> %zu paths, %zu patches, %d break a validity rule, %d break any rule [%.1f s]\n",
                    tag.c_str(), cands.size(), n_in, SYM ? " (x2 mirrored)" : "", paths.size(), size_t(npat), bad, unq, secs());
        std::fflush(stdout);
        return n_in;
    };

    auto seeds = [&](const std::vector<int>& pool, int n) {
        std::vector<int> outs;
        if (pool.empty()) return outs;
        int first = pool[0];
        for (int v : pool) if (V[size_t(v)].x > V[size_t(first)].x) first = v;
        outs.push_back(first);
        std::vector<double> dd(pool.size());
        for (size_t i = 0; i < pool.size(); ++i) dd[i] = len(V[size_t(pool[i])] - V[size_t(first)]);
        while (int(outs.size()) < n) {
            yield_point();
            const size_t k = size_t(std::max_element(dd.begin(), dd.end()) - dd.begin());
            if (dd[k] <= 2 * EL) break;
            outs.push_back(pool[k]);
            for (size_t i = 0; i < pool.size(); ++i) dd[i] = std::min(dd[i], len(V[size_t(pool[i])] - V[size_t(pool[k])]));
        }
        return outs;
    };
    // Where a repair tries its cuts from: the patch's verts a path runs through. Every one used to be tried,
    // each try re-flooding the patch, so a big patch cost its border times its area: minutes a repair step on
    // goggins at R512 (2026-12-05). Past kCutSeeds they're thinned to that many, spread evenly (seeds() above:
    // farthest first). A smaller patch keeps them all, so small models come out as before.
    static constexpr int kCutSeeds = 256;
    auto cut_from = [&](const std::vector<int>& vs, const auto& vl) {
        std::vector<int> pool; for (int v : vs) if (vl[size_t(v)]) pool.push_back(v);
        if (int(pool.size()) > kCutSeeds) { pool = seeds(pool, kCutSeeds); std::sort(pool.begin(), pool.end()); }
        return pool;
    };

    std::vector<uint8_t> blocked0(size_t(NN), 0), none(size_t(NN), 0);
    for (int v : sv) for (int d = 0; d < 4; ++d) blocked0[size_t(4 * v + d)] = 1;
    auto blocks = [&](std::vector<uint8_t>& b, std::vector<uint8_t>& term) {
        b = blocked0; term.assign(size_t(NN), 0);
        const auto vl = vlab();
        for (int v = 0; v < nv; ++v) {
            if (!vl[size_t(v)]) continue;
            for (int par = 0; par < 2; ++par) if (vl[size_t(v)] & (1 << par)) { b[size_t(4 * v + par)] = 1; b[size_t(4 * v + par + 2)] = 1; }
            for (int d = 0; d < 4; ++d) term[size_t(4 * v + d)] = 1;
        }
    };
    auto plus_half = [&](int v) { return !SYM || V[size_t(v)].x >= -1e-6; };

    // the given paths first (TraceOptions::fixed_loops), ids 0..nfixed-1: nothing drops them
    int nfixed = 0;
    for (const auto& L : o.fixed_loops) {
        Path p; p.closed = true;
        for (size_t i = 0; i < L.size(); ++i) {
            const int v = L[i], w = L[(i + 1) % L.size()];
            if (v < 0 || v >= nv || w < 0 || w >= nv) { p.nodes.clear(); break; }
            p.nodes.push_back(4 * v + label(v, V[size_t(w)] - V[size_t(v)]));
        }
        if (p.nodes.size() >= 3) { add(p); ++nfixed; }
    }
    if (nfixed) std::printf("[trace] %d fixed path(s) laid first\n", nfixed);
    // round A: loops from evenly spread seeds
    {
        std::vector<int> half;
        for (int v = 0; v < nv; ++v) if (plus_half(v) && !sing[size_t(v)]) half.push_back(v);
        std::vector<Path> cands; std::vector<std::pair<int, bool>> jobs;
        for (int v : seeds(half, o.seeds))
            for (int dd = 0; dd < 2; ++dd) jobs.push_back({4 * v + dd, true});
        std::vector<std::optional<Path>> got;
        yield_point();
        if (o.loop_solver) {        // the same searches on the GPU (layout_gpu.cpp); the CPU below if it gives up
            LoopGraph lg;
            lg.nn = NN; lg.nl = int(gdst.size());
            lg.start = gstart.data(); lg.src = gsrc.data(); lg.dst = gdst.data(); lg.mid = gmid.data(); lg.w = gw.data();
            lg.blocked = blocked0.data();
            std::vector<int> st;
            for (const auto& j : jobs) st.push_back(j.first);
            std::vector<std::vector<int>> lk;
            if (o.loop_solver(lg, st, lk) && lk.size() == jobs.size()) {
                got.resize(jobs.size());
                for (size_t j = 0; j < jobs.size(); ++j) {
                    const std::vector<int>& L = lk[j];
                    if (L.empty()) continue;
                    // as trace_ts builds it: cost up to the closing link, nodes from the start, no vertex twice
                    Path p; p.closed = true; p.cost = 0;
                    for (size_t i = 0; i + 1 < L.size(); ++i) p.cost += gw[size_t(L[i])];
                    p.nodes.push_back(jobs[j].first);
                    for (int e : L) { if (gmid[size_t(e)] >= 0) p.nodes.push_back(gmid[size_t(e)]); p.nodes.push_back(gdst[size_t(e)]); }
                    p.nodes.pop_back();
                    ++vstamp_n;
                    bool twice = false;
                    for (int nd : p.nodes) { if (vstamp[size_t(nd / 4)] == vstamp_n) { twice = true; break; } vstamp[size_t(nd / 4)] = vstamp_n; }
                    if (!twice) got[j] = std::move(p);
                }
            }
        }
        if (got.empty()) got = trace_many(jobs, blocked0, none);
        for (auto& p : got) if (p) cands.push_back(*p);
        run_round(cands, "loops");
    }

    // Searches inside one patch (restrict_: its vertices, ascending) see every node outside it blocked; rb / rt hold
    // that, set up and torn down over the patch's own vertices. Whole-surface copies per call cost ~20x the searches
    // themselves on the chameleon (1.8 s vs 0.09 s, 2026-12-03). Outside nodes' terminal flags never matter: a
    // blocked node is never reached, nor taken as a link's middle.
    std::vector<uint8_t> rb(size_t(NN), 1), rt(size_t(NN), 0);
    auto b2b = [&](const std::vector<int>* restrict_, int n, const std::string& tag, const std::vector<std::array<int, 3>>& extra) {
        std::vector<uint8_t> bw, tw_;
        if (!restrict_) blocks(bw, tw_);
        const auto vl = vlab();
        if (restrict_)
            for (int v : *restrict_)
                for (int d = 0; d < 4; ++d) {
                    const size_t nd = size_t(4 * v + d);
                    rb[nd] = blocked0[nd] || (vl[size_t(v)] & (1 << (d % 2))); rt[nd] = vl[size_t(v)] ? 1 : 0;
                }
        std::vector<uint8_t>& b = restrict_ ? rb : bw;
        const std::vector<uint8_t>& term = restrict_ ? rt : tw_;
        std::vector<int> pv;
        if (restrict_) { for (int v : *restrict_) if (vl[size_t(v)] && plus_half(v)) pv.push_back(v); }
        else for (int v = 0; v < nv; ++v) if (vl[size_t(v)] && plus_half(v)) pv.push_back(v);
        std::vector<Path> cands;
        auto try_from = [&](int node) {
            const uint8_t sv_ = b[size_t(node)]; b[size_t(node)] = 0;
            auto p = trace(node, b, term, false);
            b[size_t(node)] = sv_;
            return p;
        };
        for (int v : seeds(pv, n))
            for (int par = 0; par < 2; ++par) {
                if (!(vl[size_t(v)] & (1 << par))) continue;
                for (int dd : {par + 1, par + 3}) { auto p = try_from(4 * v + dd % 4); if (p && p->nodes.size() > 2) cands.push_back(*p); }
            }
        for (const auto& ex : extra)
            for (int dd : {ex[1], ex[2]}) {
                auto p = try_from(4 * ex[0] + dd);
                std::printf("   [inward] vert %d at (%+.2f %+.2f %+.2f) dir %d: %s\n", ex[0], V[size_t(ex[0])].x, V[size_t(ex[0])].y, V[size_t(ex[0])].z,
                            dd, p ? (std::to_string(p->nodes.size()) + " nodes").c_str() : "no path");
                if (p && p->nodes.size() > 2) cands.push_back(*p);
            }
        if (restrict_) {                       // loops inside the patch too
            std::vector<int> inner;
            for (int v : *restrict_) if (!vl[size_t(v)] && plus_half(v)) inner.push_back(v);
            for (int v : seeds(inner, 3)) {
                if (sing[size_t(v)]) continue;
                for (int dd = 0; dd < 2; ++dd) { auto p = trace(4 * v + dd, b, term, true); if (p) cands.push_back(*p); }
            }
            for (int v : *restrict_) for (int d = 0; d < 4; ++d) { rb[size_t(4 * v + d)] = 1; rt[size_t(4 * v + d)] = 0; }
        }
        return run_round(cands, tag);
    };

    b2b(nullptr, o.b2b, "b2b", {});
    // the passes read update_labels()' own arrays: a State snapshot per patch tried was 0.4 s of the
    // chameleon (2026-12-03). Patches go by lowest face, the order a State numbers them, and print that number.
    auto rank_of = [&](int r) {
        const int f0 = a_faces[size_t(r)][0]; int k = 0;
        for (const auto& fs : a_faces) k += !fs.empty() && fs[0] < f0;
        return k;
    };
    for (int it = 0; it < o.recur; ++it) {
        update_labels();
        std::vector<int> seedf;     // each patch breaking a rule, by its lowest face
        for (size_t r = 0; r < a_faces.size(); ++r) if (!a_faces[r].empty() && !ok_all(a_info[r])) seedf.push_back(a_faces[r][0]);
        std::sort(seedf.begin(), seedf.end());
        if (seedf.empty()) break;
        int got = 0;
        for (int f0 : seedf) {
            yield_point();
            update_labels(); const int r = a_lab[size_t(f0)];
            if (ok_all(a_info[size_t(r)])) continue;
            std::vector<int> vs; double mx = 0;
            {   // from the patch's own face list, not a scan of every face
                const int st = ++a_st;
                for (int f : a_faces[size_t(r)])
                    for (int k = 0; k < 3; ++k) {
                        const int v = Fd[3 * size_t(f) + size_t(k)];
                        if (a_vst[size_t(v)] != st) { a_vst[size_t(v)] = st; vs.push_back(v); }
                    }
                std::sort(vs.begin(), vs.end());
                for (int v : vs) mx += V[size_t(v)].x;
                mx /= std::max<size_t>(1, vs.size());
            }
            const int rk = rank_of(r);
            if (!a_info[size_t(r)].valid) std::printf("   [invalid] patch %d: %s\n", rk, a_info[size_t(r)].why.c_str());
            if (SYM && mx < -1e-3) continue;
            const auto inward = a_info[size_t(r)].inward;     // b2b's round re-labels: a copy, not a reference
            got += b2b(&vs, 12, "patch " + std::to_string(rk) + " pass " + std::to_string(it), inward);
        }
        if (!got) break;
    }

    // ---- clean-up: newest first, drop a path (and twin) when no patch loses a rule ----
    // each path's vertex set, sorted once: a path's nodes never change after add(), and re-sorting every path
    // for every candidate's twin was 0.5 s of the chameleon's clean-up (2026-12-03)
    std::unordered_map<int, std::vector<int>> vset_of;
    auto vset_id = [&](int id) -> const std::vector<int>& {
        auto it = vset_of.find(id);
        if (it == vset_of.end()) it = vset_of.emplace(id, vset(paths.at(id).nodes)).first;
        return it->second;
    };
    auto twin_group = [&](int pid) {
        std::vector<int> grp{pid};
        if (SYM) {
            const auto qs = vset(mirror_of(paths.at(pid)).nodes);
            for (const auto& kv : paths) {
                if (kv.first == pid) continue;
                const auto& s2 = vset_id(kv.first);
                if (s2.size() == qs.size() && s2 == qs) { grp.push_back(kv.first); break; }
            }
        }
        return grp;
    };
    int removed = 0;
    {
        // Works on update_labels()' own arrays, not State copies: a State per candidate copied the labels, the
        // edge owners and every patch's info (~2 ms each), and the old check then walked every face to find the
        // merged patches (~2.4 ms): 6 s of the chameleon's 1332 candidates (2026-12-03). Only the patches beside
        // the dropped paths can merge, so only their faces and flags are noted before, and only the patches
        // flooded afresh are checked after. Same decisions as before.
        struct Flags { bool valid, geom, vm, size, small; };
        std::vector<int> oldlab(size_t(nf), -1), oldst(size_t(nf), 0);
        int ost = 0;
        std::unordered_map<int, Flags> oldf;
        // A refused drop puts its patches back as they were (faces, info, slot), not re-flooded: the same
        // patches, edges and owners as before the drop, so the same info (0.4 s of re-floods, 2026-12-03).
        struct Saved { int r; std::vector<int> faces; PInfo info; };
        std::vector<Saved> saved;
        std::vector<int> ids; for (const auto& kv : paths) ids.push_back(kv.first);
        for (auto it = ids.rbegin(); it != ids.rend(); ++it) {
            if (!paths.count(*it) || *it < nfixed) continue;
            update_labels();                                   // only after a full pass: catch up
            const auto grp = twin_group(*it);
            // the patches either side of the paths going, before
            ++ost; oldf.clear(); saved.clear();
            for (int g : grp)
                for (int h : a_he.at(g))
                    for (int f : {HF[size_t(h)], HF[size_t(TW[size_t(h)])]}) {
                        const int r = a_lab[size_t(f)];
                        if (oldf.count(r)) continue;
                        const PInfo& oi = a_info[size_t(r)];
                        oldf[r] = Flags{oi.valid, oi.geom, oi.vm, oi.size, oi.small};
                        for (int ff : a_faces[size_t(r)]) { oldlab[size_t(ff)] = r; oldst[size_t(ff)] = ost; }
                        saved.push_back({r, a_faces[size_t(r)], oi});
                    }
            std::map<int, Path> keep; for (int g : grp) { keep[g] = paths.at(g); paths.erase(g); }
            update_labels();
            bool good = true;
            for (int r : a_new) {
                const auto& fs = a_faces[size_t(r)];
                if (fs.empty() || oldst[size_t(fs[0])] != ost) continue;     // not beside the paths (a full pass)
                const int first = oldlab[size_t(fs[0])];
                bool multi = false, ag = true, av = true, as = true, asm_ = true;
                for (int f : fs) {
                    if (oldst[size_t(f)] != ost) continue;
                    const int o0 = oldlab[size_t(f)];
                    if (o0 != first) multi = true;
                    const Flags& fl = oldf[o0];
                    ag &= fl.geom; av &= fl.vm; as &= fl.size; asm_ &= fl.small;
                }
                if (!multi) continue;
                const PInfo& si = a_info[size_t(r)];
                if (!si.valid || (ag && !si.geom) || (av && !si.vm) || (as && !si.size) || (asm_ && !si.small)) { good = false; break; }
            }
            if (good) { removed += int(grp.size()); continue; }
            for (auto& kv : keep) paths[kv.first] = kv.second;
            if (a_full_last) continue;                         // slots renumbered: the next update_labels() re-floods
            for (int r : a_new) { a_faces[size_t(r)].clear(); a_faces[size_t(r)].shrink_to_fit(); a_info[size_t(r)] = PInfo{}; }
            for (Saved& sd : saved) {
                for (int f : sd.faces) a_lab[size_t(f)] = sd.r;
                a_faces[size_t(sd.r)] = std::move(sd.faces); a_info[size_t(sd.r)] = std::move(sd.info);
            }
            for (const auto& kv : keep) put(kv.first);          // ascending ids, as update_labels() puts them
            a_ids.clear(); for (const auto& kv : paths) a_ids.push_back(kv.first);
            a_new.clear(); s_fresh = false;
        }
    }
    // ---- proportion repair (2026-12-05) ----
    // A valid patch whose sides are out of proportion (geom off) leans and stretches in the fill, and no row
    // counts can save it: goggs' temple, a 5-sided patch with sides 0.07 / 1.04 / 0.43 / 0.76 / 0.43, has no
    // honest spoke counts at all. The passes keep a cut for where it runs (through a patch breaking a rule), not
    // for what it leaves, and the clean-up only refuses to make things worse. Here each such patch tries a cut
    // from every border point, both ways, kept only when every piece it leaves is valid, in proportion,
    // singularity-matched and not tiny. A mirrored cut goes in with its twin, as everywhere else.
    {
        // shortest spoke a 3/5-sided patch may have, as a share of its mean side; CHISEL_TRACE_BAL overrides (dev)
        double kBal = 0.05;
        if (const char* e = std::getenv("CHISEL_TRACE_BAL")) kBal = std::atof(e);
        int fixed = 0, tried = 0;
        for (int round = 0; round < 3 && kBal >= 0; ++round) {   // < 0: repair off (dev A/B)
            update_labels();
            std::vector<int> seedf;
            for (size_t r = 0; r < a_faces.size(); ++r)
                if (!a_faces[r].empty() && a_info[r].valid && (!a_info[r].geom || a_info[r].bal < kBal)) seedf.push_back(a_faces[r][0]);
            if (seedf.empty()) break;
            int got = 0;
            for (int f0 : seedf) {
                yield_point();
                update_labels();
                const int r = a_lab[size_t(f0)];
                if (!a_info[size_t(r)].valid || (a_info[size_t(r)].geom && a_info[size_t(r)].bal >= kBal)) continue;
                std::vector<int> vs; double mx = 0;
                {
                    const int st = ++a_st;
                    for (int f : a_faces[size_t(r)])
                        for (int k = 0; k < 3; ++k) {
                            const int v = Fd[3 * size_t(f) + size_t(k)];
                            if (a_vst[size_t(v)] != st) { a_vst[size_t(v)] = st; vs.push_back(v); }
                        }
                    for (int v : vs) mx += V[size_t(v)].x;
                    mx /= std::max<size_t>(1, vs.size());
                }
                if (SYM && mx < -1e-3) continue;        // its twin on +x does it
                ++tried;
                std::vector<uint8_t> b, term; blocks(b, term);
                const auto vl = vlab();
                std::vector<uint8_t> in(size_t(nv), 0); for (int v : vs) in[size_t(v)] = 1;
                for (int v = 0; v < nv; ++v) if (!in[size_t(v)]) for (int d = 0; d < 4; ++d) b[size_t(4 * v + d)] = 1;
                // every cut from every border point, both ways; the best one kept: the one whose worst piece is the most
                // balanced (4-sided pieces count as 1), and only when that beats the patch itself by a margin
                const double bal0 = a_info[size_t(r)].geom ? a_info[size_t(r)].bal : std::min(a_info[size_t(r)].bal, -1.0);
                const double need = std::min(kBal, std::max(0.0, bal0) + 0.05);
                double best = -kInf; std::vector<Path> best_grp;
                for (int v : cut_from(vs, vl)) {
                    for (int par = 0; par < 2; ++par) {
                        if (!(vl[size_t(v)] & (1 << par))) continue;
                        for (int dd : {par + 1, par + 3}) {
                            yield_point();
                            const int node = 4 * v + dd % 4; const uint8_t s_ = b[size_t(node)]; b[size_t(node)] = 0;
                            auto p = trace(node, b, term, false);
                            b[size_t(node)] = s_;
                            if (!p || p->nodes.size() < 3) continue;
                            std::vector<Path> grp{*p};
                            if (SYM) {
                                Path q = mirror_of(*p);
                                if (vset(q.nodes) != vset(p->nodes)) {
                                    if (hugs_twin(*p, q)) { auto ps = symmetrize(*p); if (!ps) continue; grp = {*ps}; }
                                    else grp.push_back(q);
                                }
                            }
                            std::vector<int> ids; for (const auto& g : grp) ids.push_back(add(g));
                            update_labels();
                            bool ok = !a_new.empty(); double worst = kInf;
                            for (int rn : a_new) {
                                const PInfo& si = a_info[size_t(rn)];
                                ok = ok && si.valid && si.geom && si.vm && si.small;
                                worst = std::min(worst, si.n == 4 ? 1.0 : si.bal);
                            }
                            if (ok && worst >= need && worst > best) { best = worst; best_grp = grp; }
                            for (int k : ids) paths.erase(k);
                            update_labels();
                        }
                    }
                }
                if (!best_grp.empty()) {
                    for (const auto& g : best_grp) add(g);
                    ++fixed; ++got;
                    if (std::getenv("CHISEL_TRACE_DBG"))
                        std::printf("   [proportion] patch at (%+.2f ...) balance %.2f -> pieces >= %.2f\n", mx, bal0, best);
                }
            }
            if (!got) break;
        }
        std::printf("[proportion] %d patch(es) out of proportion tried, %d cut into pieces that fit [%.1f s]\n", tried, fixed, secs());
    }
    // repair: a patch still breaking a validity rule gets a cut across, or loses a border path (and twin),
    // when that lowers the number of such patches
    auto patch_verts = [&](const State& S, int r) {
        std::vector<uint8_t> in(size_t(nv), 0); std::vector<int> vs;
        for (int f = 0; f < nf; ++f) if (S.lab[size_t(f)] == r) for (int k = 0; k < 3; ++k) in[size_t(Fd[3 * size_t(f) + size_t(k)])] = 1;
        for (int v = 0; v < nv; ++v) if (in[size_t(v)]) vs.push_back(v);
        return vs;
    };
    std::vector<std::array<int, 4>> ring_ends;   // the four cut ends of each ring opened into two strips
    auto try_split = [&](int r, const State& S, int nbad0) {
        const auto vs = patch_verts(S, r);
        // A patch with too many sides (8, say) is cut into honest pieces one cut at a time: 8 -> 4 + 6 leaves as
        // many broken patches as before, so a cut that only takes sides off counts too. Without it such a patch
        // reached the last resort below, which calls three of its corners straight sides, and the fill twisted
        // its quads into an S to meet the corners it lost (goggins at R512, back of the head, 2026-12-05).
        int ex0 = 0;
        for (const auto& si : S.info) if (!si.valid && si.has_loop && si.n > o.max_sides) ex0 += si.n - o.max_sides;
        std::vector<uint8_t> b, term; blocks(b, term);
        const auto vl = vlab();
        std::vector<uint8_t> in(size_t(nv), 0); for (int v : vs) in[size_t(v)] = 1;
        for (int v = 0; v < nv; ++v) if (!in[size_t(v)]) for (int d = 0; d < 4; ++d) b[size_t(4 * v + d)] = 1;
        // a ring (two border loops, round a fin or a horn): a cut that ends on the loop it started from only
        // splits a piece off, so it must end on the other one; then the ring opens into a 4-sided strip
        std::vector<int> ring(size_t(nv), -1); std::vector<uint8_t> term_ring[2]; std::vector<Path> ring_cuts;
        if (S.info[size_t(r)].why == "not a disc (euler 0)") {
            std::unordered_map<int, int> oh; std::vector<int> bh;
            for (int h = 0; h < nh; ++h)
                if (S.lab[size_t(HF[size_t(h)])] == r && S.lab[size_t(HF[size_t(TW[size_t(h)])])] != r) { bh.push_back(h); oh[HA[size_t(h)]] = h; }
            int id = 0;
            for (int h0 : bh) {
                if (ring[size_t(HA[size_t(h0)])] >= 0) continue;
                for (int h = h0, g = 0; g <= int(bh.size()); ++g) {
                    ring[size_t(HA[size_t(h)])] = id;
                    auto it = oh.find(HB[size_t(h)]);
                    if (it == oh.end() || it->second == h0) break;
                    h = it->second;
                }
                ++id;
            }
            if (id == 2)
                for (int k = 0; k < 2; ++k) {
                    term_ring[k] = term;
                    for (int v : vs) if (ring[size_t(v)] == k) for (int d = 0; d < 4; ++d) term_ring[k][size_t(4 * v + d)] = 0;
                }
        }
        // an inward turn's corner first: carrying its border on into the patch squares the corner off, and
        // with the seeds thinned the corner itself might not be among them
        std::vector<int> cand;
        for (const auto& iw : S.info[size_t(r)].inward) if (vl[size_t(iw[0])] && !std::count(cand.begin(), cand.end(), iw[0])) cand.push_back(iw[0]);
        for (int v : cut_from(vs, vl)) if (!std::count(cand.begin(), cand.end(), v)) cand.push_back(v);
        for (int v : cand) {
            yield_point();
            const bool rc = ring[size_t(v)] >= 0 && !term_ring[0].empty();
            for (int par = 0; par < 2; ++par) {
                if (!(vl[size_t(v)] & (1 << par))) continue;
                for (int dd : {par + 1, par + 3}) {
                    const int node = 4 * v + dd % 4; const uint8_t s_ = b[size_t(node)]; b[size_t(node)] = 0;
                    auto p = trace(node, b, rc ? term_ring[ring[size_t(v)]] : term, false);
                    b[size_t(node)] = s_;
                    if (!p || p->nodes.size() < 3) continue;
                    std::vector<Path> grp{*p};
                    if (SYM) {
                        Path q = mirror_of(*p);
                        if (vset(q.nodes) != vset(p->nodes)) {
                            if (hugs_twin(*p, q)) { auto ps = symmetrize(*p); if (!ps) continue; grp = {*ps}; }
                            else grp.push_back(q);
                        }
                    }
                    std::vector<int> ids; for (const auto& g : grp) ids.push_back(add(g));
                    const int n1 = live_bad();
                    if (n1 < nbad0) { std::printf("   [repair] cut across patch %d: %d -> %d broken patches\n", r, nbad0, n1); return true; }
                    if (n1 == nbad0 && ex0 > 0) {
                        const int ex1 = live_excess();
                        // and every piece valid or just many-sided: a piece with an inward turn or a hole is a worse
                        // break than sides (gogginz at R128 traded its 7 sides for an L, then every retry, 2026-12-05)
                        bool tame = true;
                        for (int rn : a_new) { const PInfo& si = a_info[size_t(rn)]; tame = tame && (si.valid || (si.has_loop && si.n > o.max_sides)); }
                        if (ex1 < ex0 && tame) { std::printf("   [repair] cut across patch %d: sides over the limit %d -> %d\n", r, ex0, ex1); return true; }
                    }
                    for (int k : ids) paths.erase(k);
                    if (rc) ring_cuts.push_back(*p);
                }
            }
        }
        // one cut leaves a ring one patch (both sides of the cut are still joined round the ring): two cuts,
        // the second starting as far from the first as the ring allows, make two 4-sided strips
        // one cut leaves a ring one patch (both sides of the cut are still joined round the ring): two cuts far
        // apart make two 4-sided strips. The field rarely runs straight across a thin ring, so when it gives
        // fewer than two, the rest are walked along mesh edges (shortest way to the other loop, away from
        // singularities and the other cut) and labelled by the field.
        if (!term_ring[0].empty()) {
            auto edge_cut = [&](int s0, const std::vector<int>& avoid, bool seam_only = false) -> std::optional<Path> {
                const int to = 1 - ring[size_t(s0)];
                std::unordered_map<int, double> dist; std::unordered_map<int, int> prev;
                std::set<int> bad(avoid.begin(), avoid.end());
                using QE = std::pair<double, int>;
                std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
                dist[s0] = 0; pq.push({0.0, s0}); int end = -1;
                while (!pq.empty()) {
                    const auto [du, u] = pq.top(); pq.pop();
                    if (du > dist[u]) continue;
                    if (ring[size_t(u)] == to) { end = u; break; }
                    for (int k = vs_start[size_t(u)]; k < vs_start[size_t(u) + 1]; ++k) {
                        const int w = HB[size_t(vs_h[size_t(k)])];
                        if (!in[size_t(w)] || bad.count(w) || sing[size_t(w)] || (seam_only && !SEAM[size_t(w)])) continue;
                        if (ring[size_t(w)] >= 0 && ring[size_t(w)] != to) continue;      // no running along the start loop
                        const double nd = du + len(HV[size_t(vs_h[size_t(k)])]);
                        auto it = dist.find(w);
                        if (it == dist.end() || nd < it->second) { dist[w] = nd; prev[w] = u; pq.push({nd, w}); }
                    }
                }
                if (end < 0) return std::nullopt;
                std::vector<int> vv{end}; while (vv.back() != s0) vv.push_back(prev[vv.back()]);
                std::reverse(vv.begin(), vv.end());
                if (vv.size() < 2) return std::nullopt;
                Path p;
                for (size_t i = 0; i < vv.size(); ++i) {
                    const P3 dv = i + 1 < vv.size() ? V[size_t(vv[i + 1])] - V[size_t(vv[i])] : V[size_t(vv[i])] - V[size_t(vv[i - 1])];
                    p.nodes.push_back(4 * vv[i] + label(vv[i], dv));
                }
                return p;
            };
            auto far_on_loop = [&](int lp, int from, const std::vector<int>& avoid) {
                int best = -1; double bd = -1;
                for (int v : vs)
                    if (ring[size_t(v)] == lp && !std::count(avoid.begin(), avoid.end(), v)) {
                        const double d = from >= 0 ? len(V[size_t(v)] - V[size_t(from)]) : 0.0;
                        if (d > bd) { bd = d; best = v; }
                    }
                return best;
            };
            auto verts_of = [](const Path& p) { std::vector<int> o_; for (int nd : p.nodes) o_.push_back(nd / 4); return o_; };
            while (ring_cuts.size() < 2) {
                const int s0 = ring_cuts.empty() ? far_on_loop(0, -1, {}) : far_on_loop(ring[size_t(ring_cuts[0].nodes[0] / 4)], ring_cuts[0].nodes[0] / 4, verts_of(ring_cuts[0]));
                if (s0 < 0) break;
                auto p = edge_cut(s0, ring_cuts.empty() ? std::vector<int>{} : verts_of(ring_cuts[0]));
                if (!p) break;
                ring_cuts.push_back(*p);
            }
            auto try_pair = [&](std::vector<Path> grp) {
                {   // the two must not share a vertex
                    const auto a_ = verts_of(grp[0]), b_ = verts_of(grp[1]);
                    for (int x : a_) if (std::count(b_.begin(), b_.end(), x)) return false;
                }
                if (SYM) for (size_t i = 0; i < 2; ++i) { Path q = mirror_of(grp[i]); if (vset(q.nodes) != vset(grp[i].nodes)) grp.push_back(q); }
                std::vector<int> ids; for (const auto& g : grp) ids.push_back(add(g));
                const int n1 = live_bad();
                if (n1 < nbad0) {
                    std::printf("   [repair] two cuts across ring patch %d: %d -> %d broken patches\n", r, nbad0, n1);
                    for (size_t i = 0; i + 1 < grp.size(); i += 2)
                        ring_ends.push_back({grp[i].nodes.front() / 4, grp[i].nodes.back() / 4, grp[i + 1].nodes.front() / 4, grp[i + 1].nodes.back() / 4});
                    return true;
                }
                for (int k : ids) paths.erase(k);
                return false;
            };
            // a ring on the mirror line (round a fin on the middle): cuts that are their own mirror image run along it
            double mx = 0; for (int v : vs) mx += V[size_t(v)].x;
            if (SYM && std::abs(mx / double(vs.size())) <= 1e-3) {
                std::vector<int> st0; for (int v : vs) if (ring[size_t(v)] == 0 && SEAM[size_t(v)] && !sing[size_t(v)]) st0.push_back(v);
                int sa = -1, sb = -1; double bd = -1;
                for (size_t i = 0; i < st0.size(); ++i)
                    for (size_t j = i + 1; j < st0.size(); ++j)
                        if (const double d = len(V[size_t(st0[i])] - V[size_t(st0[j])]); d > bd) { bd = d; sa = st0[i]; sb = st0[j]; }
                if (sa >= 0) {
                    auto pa = edge_cut(sa, {}, true);
                    auto pb = pa ? edge_cut(sb, verts_of(*pa), true) : std::nullopt;
                    if (pa && pb && try_pair({*pa, *pb})) return true;
                }
            }
            std::vector<std::array<double, 3>> pairs;   // (-distance, i, j): farthest starts first
            for (size_t i = 0; i < ring_cuts.size(); ++i)
                for (size_t j = i + 1; j < ring_cuts.size(); ++j)
                    pairs.push_back({-len(V[size_t(ring_cuts[i].nodes[0] / 4)] - V[size_t(ring_cuts[j].nodes[0] / 4)]), double(i), double(j)});
            std::sort(pairs.begin(), pairs.end());
            for (size_t t = 0; t < pairs.size() && t < 8; ++t)
                if (try_pair({ring_cuts[size_t(pairs[t][1])], ring_cuts[size_t(pairs[t][2])]})) return true;
        }
        return false;
    };
    auto patch_mean_x = [&](const State& S, int r) {
        double s = 0; int c = 0;
        for (int f = 0; f < nf; ++f) if (S.lab[size_t(f)] == r) { for (int k = 0; k < 3; ++k) s += fv(f, k).x; c += 3; }
        return c ? s / c : 0.0;
    };
    for (int rnd = 0; rnd < 20; ++rnd) {
        State S = analyse();
        const int nbad0 = count_bad(S);
        if (!nbad0) break;
        bool fixed = false;
        for (int r = 0; r < int(S.info.size()) && !fixed; ++r) {
            if (S.info[size_t(r)].valid) continue;
            if (SYM && patch_mean_x(S, r) < -1e-3) continue;
            if (try_split(r, S, nbad0)) { fixed = true; break; }
            std::vector<int> pids;
            for (int h = 0; h < nh; ++h)
                if (S.lab[size_t(HF[size_t(h)])] == r && S.lab[size_t(HF[size_t(TW[size_t(h)])])] != r && S.pe[size_t(EID[size_t(h)])] >= 0)
                    pids.push_back(S.pe[size_t(EID[size_t(h)])]);
            std::sort(pids.begin(), pids.end()); pids.erase(std::unique(pids.begin(), pids.end()), pids.end());
            for (auto it = pids.rbegin(); it != pids.rend(); ++it) {
                yield_point();
                if (!paths.count(*it) || *it < nfixed) continue;
                const auto grp = twin_group(*it);
                std::map<int, Path> keep; for (int g : grp) { keep[g] = paths.at(g); paths.erase(g); }
                const int n1 = live_bad();
                // Two broken patches merged into one broken one also lower the count. On a small model that's
                // harmless (a retrace then often finds a better layout), but on a dense one it snowballed into a
                // giant L-shape that every later cut and retrace ground over for minutes (goggins at R512: 7k ->
                // 35k verts in four drops, 2026-12-05). So a merge that comes out broken must stay under
                // kSnowFaces; one that comes out valid may be any size.
                static constexpr size_t kSnowFaces = 20000;
                bool merged_ok = true; size_t merged_faces = 0;
                for (int rn : a_new) { merged_ok = merged_ok && a_info[size_t(rn)].valid; merged_faces += a_faces[size_t(rn)].size(); }
                if (n1 < nbad0 && (merged_ok || merged_faces <= kSnowFaces)) { fixed = true; std::printf("   [repair] dropped path %d (+twin): %d -> %d broken patches\n", *it, nbad0, n1); break; }
                for (auto& kv : keep) paths[kv.first] = kv.second;
            }
        }
        if (!fixed) break;
    }
    // a ring no cut could open (round a thin tip: sharkface's fin at R180, 2026-12-03) swallows the smaller
    // side it wraps, so ring + tip are one disc; the corner fixes below give it 3..5 sides. One bad patch
    // used to throw the whole layout away. The paths on that side go, with their mirror twins; none can
    // reach past the ring without cutting it, and a ring that has one is left alone (as is a big side).
    {
        std::set<int> skip;                                   // rings left alone, by their lowest face
        for (int guard = 0; guard < 16; ++guard) {
            yield_point();
            const State S = analyse();
            int r = -1, f_lo = -1;
            std::vector<uint8_t> seen(S.info.size(), 0);
            for (int f = 0; f < nf && r < 0; ++f) {
                const int l = S.lab[size_t(f)];
                if (seen[size_t(l)]) continue;
                seen[size_t(l)] = 1;
                if (S.info[size_t(l)].why == "not a disc (euler 0)" && !skip.count(f)) { r = l; f_lo = f; }
            }
            if (r < 0) break;
            std::vector<int> side(size_t(nf), -1), stk; std::vector<double> sarea;   // -2 = the ring
            for (int f = 0; f < nf; ++f) if (S.lab[size_t(f)] == r) side[size_t(f)] = -2;
            for (int f0 = 0; f0 < nf; ++f0) {
                if (side[size_t(f0)] != -1) continue;
                const int c = int(sarea.size()); sarea.push_back(0.0);
                side[size_t(f0)] = c; stk.assign(1, f0);
                while (!stk.empty()) {
                    const int f = stk.back(); stk.pop_back(); sarea[size_t(c)] += FAR[size_t(f)];
                    for (int k = 0; k < 3; ++k) {
                        const int g = HF[size_t(TW[size_t(3 * f + k)])];
                        if (side[size_t(g)] == -1) { side[size_t(g)] = c; stk.push_back(g); }
                    }
                }
            }
            const int sm = sarea.size() == 2 && sarea[1] < sarea[0] ? 1 : 0;
            if (sarea.size() != 2 || sarea[size_t(sm)] > o.max_area * TOTA) {
                std::printf("   [ring] patch %d left alone (%zu sides off it, smaller %.1f%% of the surface)\n", r, sarea.size(),
                            sarea.empty() ? 0.0 : 100.0 * sarea[size_t(sm)] / TOTA);
                skip.insert(f_lo); continue;
            }
            std::vector<uint8_t> inE(size_t(NE), 0);
            for (int f = 0; f < nf; ++f) if (side[size_t(f)] == sm) for (int k = 0; k < 3; ++k) inE[size_t(EID[size_t(3 * f + k)])] = 1;
            std::set<int> drop; bool leaks = false;
            for (const auto& kv : a_he) {
                bool any = false, all = true;
                for (int h : kv.second) { const bool i = inE[size_t(EID[size_t(h)])]; any = any || i; all = all && i; }
                if (!any) continue;
                if (!all) { leaks = true; break; }
                drop.insert(kv.first);
            }
            if (leaks || drop.empty()) {
                std::printf("   [ring] patch %d left alone (%s)\n", r, leaks ? "a path runs out past it" : "nothing inside to drop");
                skip.insert(f_lo); continue;
            }
            if (SYM) { const std::set<int> d0 = drop; for (int id : d0) for (int g : twin_group(id)) drop.insert(g); }
            if (!drop.empty() && *drop.begin() < nfixed) {
                std::printf("   [ring] patch %d left alone (a fixed path inside)\n", r);
                skip.insert(f_lo); continue;
            }
            for (int id : drop) paths.erase(id);
            std::printf("   [ring] patch %d swallows the tip it wraps (%.2f%% of the surface): %zu paths dropped\n", r,
                        100.0 * sarea[size_t(sm)] / TOTA, drop.size());
        }
    }

    State S = analyse();
    const int np_ = int(S.info.size());
    std::vector<double> px(size_t(np_), 0.0); std::vector<int> pcnt(size_t(np_), 0), firstf(size_t(np_), -1);
    for (int f = 0; f < nf; ++f) {
        const int r = S.lab[size_t(f)];
        px[size_t(r)] += (fv(f, 0).x + fv(f, 1).x + fv(f, 2).x) / 3; pcnt[size_t(r)]++;
        if (firstf[size_t(r)] < 0) firstf[size_t(r)] = f;
    }
    for (int r = 0; r < np_; ++r) px[size_t(r)] /= std::max(1, pcnt[size_t(r)]);
    std::vector<int> mirror_after;
    // a strip from an opened ring: its corners are the four cut ends. The turns can miss one, since a cut
    // walked along mesh edges needn't meet the border square (sharkface, 2026-12-02: a strip with a cut and a
    // border piece on one side, and its neighbour strip's counts could never match)
    for (const auto& re : ring_ends)
        for (int r = 0; r < np_; ++r) {
            PInfo& st = S.info.mut(size_t(r));
            if (!st.has_loop) continue;
            std::vector<int> cs;
            for (int q = 0; q < int(st.loop.size()); ++q)
                if (std::count(re.begin(), re.end(), HB[size_t(st.loop[size_t(q)])])) cs.push_back(q);
            if (cs.size() != 4) continue;
            std::set<int> now; for (int q : st.cq) now.insert(q);
            if (st.valid && now == std::set<int>(cs.begin(), cs.end())) continue;
            std::printf("   [ring strip] patch %d: corners at the cut ends (%d -> 4 sides)\n", r, st.n);
            st.corners.clear();
            for (int q : cs) st.corners.push_back({HB[size_t(st.loop[size_t(q)])], HF[size_t(st.loop[size_t(q)])]});
            st.cq = cs; st.n = 4; st.valid = true; st.why.clear();
        }
    // last resort for 0-2 sided patches (two singularities an edge apart: no path fits between them; or a
    // cap round a thin tip whose border bends nowhere): extra corners halfway along the longest sides, or a
    // third of the way round a cap; the patch next door gets a 3-pole at each
    for (int r = 0; r < np_; ++r) {
        yield_point();
        PInfo& st = S.info.mut(size_t(r));
        if (st.valid || !st.has_loop || st.n < 0 || st.n > 2) continue;
        const int m = int(st.loop.size()); std::vector<int> cs = st.cq;
        if (SYM && px[size_t(r)] < -1e-3) { mirror_after.push_back(r); continue; }
        if (cs.empty()) {                       // the cap: a 3-sided patch with its pole at the tip, as a quad mesh closes one
            const bool self_twin = SYM && std::abs(px[size_t(r)]) <= 1e-3;
            int q0 = 0;
            if (self_twin) for (int q = 0; q < m; ++q) if (SEAM[size_t(HB[size_t(st.loop[size_t(q)])])]) { q0 = q; break; }
            double L = 0; for (double l : st.ln) L += l;
            cs.push_back(q0); double acc = 0;
            for (int i = 1; i < m && cs.size() < 3; ++i) {
                const int q = (q0 + i) % m; acc += st.ln[size_t(q)];
                if (acc >= double(cs.size()) * L / 3) cs.push_back(q);
            }
            if (self_twin && cs.size() == 3) {  // the third is the second's mirror image, exactly
                const int tv = TWV[size_t(HB[size_t(st.loop[size_t(cs[1])])])];
                for (int q = 0; q < m; ++q) if (HB[size_t(st.loop[size_t(q)])] == tv && q != cs[1]) { cs[2] = q; break; }
            }
            std::sort(cs.begin(), cs.end()); cs.erase(std::unique(cs.begin(), cs.end()), cs.end());
        }
        if (SYM && std::abs(px[size_t(r)]) <= 1e-3) {         // its own twin: the extra corner on the mirror line
            int bq = -1, bd = -1;
            for (int q = 0; q < m; ++q) {
                if (!SEAM[size_t(HB[size_t(st.loop[size_t(q)])])] || std::count(cs.begin(), cs.end(), q)) continue;
                int dm = 1 << 30; for (int c : cs) dm = std::min(dm, std::abs(q - c));
                if (dm > bd) { bd = dm; bq = q; }
            }
            if (cs.size() == 2 && bq >= 0) { cs.push_back(bq); std::sort(cs.begin(), cs.end()); }
        }
        while (cs.size() < 3) {
            double bt = -1; int bx = -1;
            for (size_t a = 0; a < cs.size(); ++a) {
                const int q0 = cs[a], q1 = cs.size() > 1 ? cs[(a + 1) % cs.size()] : q0;
                std::vector<int> seq; int q = (q0 + 1) % m;
                for (;;) { seq.push_back(q); if (q == q1) break; q = (q + 1) % m; }
                double tot = 0; for (int x : seq) tot += st.ln[size_t(x)];
                double acc = 0;
                for (size_t i = 0; i + 1 < seq.size(); ++i) {
                    acc += st.ln[size_t(seq[i])];
                    if (acc >= tot / 2) { if (tot > bt) { bt = tot; bx = seq[i]; } break; }
                }
            }
            if (bx < 0) break;
            cs.push_back(bx); std::sort(cs.begin(), cs.end());
        }
        if (cs.size() >= 3) {
            std::printf("   [extra corners] patch %d: %d -> %zu sides\n", r, st.n, cs.size());
            st.corners.clear();
            for (int q : cs) st.corners.push_back({HB[size_t(st.loop[size_t(q)])], HF[size_t(st.loop[size_t(q)])]});
            st.n = int(cs.size()); st.valid = true; st.why.clear();
        }
    }
    // too many sides for the fill (a 6-sided patch round a 5-pole pair the paths couldn't split; an 8-sided
    // one on the mirror line of a smoothed sharkface, 2026-12-03): drop the flattest corners until 5 are left
    // (on the mirror line when there is one, else the flattest mirrored pair); each node dropped becomes a
    // pole of the patches next door. One such patch used to throw the whole layout away.
    for (int r = 0; r < np_; ++r) {
        yield_point();
        PInfo& st = S.info.mut(size_t(r));
        if (st.valid || !st.has_loop || st.n <= o.max_sides) continue;
        if (SYM && px[size_t(r)] < -1e-3) { mirror_after.push_back(r); continue; }
        const int m = int(st.loop.size());
        auto turn = [&](int q) {                // bend of the border at corner q, over two edges each way
            const int c = HB[size_t(st.loop[size_t(q)])];
            const int b0 = HA[size_t(st.loop[size_t((q - 1 + m) % m)])], f0 = HB[size_t(st.loop[size_t((q + 2) % m)])];
            const P3 a = unit(V[size_t(c)] - V[size_t(b0)]), b = unit(V[size_t(f0)] - V[size_t(c)]);
            return std::acos(std::max(-1.0, std::min(1.0, dot(a, b))));
        };
        const bool self_twin = SYM && std::abs(px[size_t(r)]) <= 1e-3;
        std::vector<int> cs = st.cq;
        auto on_seam = [&](int q) { return SEAM[size_t(HB[size_t(st.loop[size_t(q)])])] != 0; };
        auto twin_q = [&](int q) {
            const int tv = TWV[size_t(HB[size_t(st.loop[size_t(q)])])];
            for (int x : cs) if (x != q && HB[size_t(st.loop[size_t(x)])] == tv) return x;
            return -1;
        };
        while (int(cs.size()) > o.max_sides) {
            std::vector<int> drop;
            if (!self_twin) {
                int flat = -1;
                for (int q : cs) if (flat < 0 || turn(q) < turn(flat)) flat = q;
                drop = {flat};
            } else {                            // its own twin: one on the mirror line, or a mirrored pair
                int fs = -1, fp = -1;
                for (int q : cs) {
                    if (on_seam(q)) { if (fs < 0 || turn(q) < turn(fs)) fs = q; }
                    else if (twin_q(q) >= 0 && (fp < 0 || turn(q) < turn(fp))) fp = q;
                }
                const int over = int(cs.size()) - o.max_sides;
                if (fs >= 0 && (over == 1 || fp < 0)) drop = {fs};
                else if (fp >= 0 && int(cs.size()) >= 5) drop = {fp, twin_q(fp)};
                else if (fs >= 0) drop = {fs};
            }
            if (drop.empty()) break;
            cs.erase(std::remove_if(cs.begin(), cs.end(), [&](int q) { return std::count(drop.begin(), drop.end(), q) > 0; }), cs.end());
        }
        if (int(cs.size()) > o.max_sides || int(cs.size()) < 3) continue;
        std::printf("   [too many sides] patch %d: %d -> %zu sides\n", r, st.n, cs.size());
        st.corners.clear();
        for (int q : cs) st.corners.push_back({HB[size_t(st.loop[size_t(q)])], HF[size_t(st.loop[size_t(q)])]});
        st.cq = cs; st.n = int(cs.size()); st.valid = true; st.why.clear();
    }
    // the -x twins take their +x twin's corners, mirrored: the repaired ones above, and every other one
    // too, since a turn right on the edge of two labels can round one way on a side and the other way on
    // its mirror (pepe, 2026-12-02: twin patches cornered at opposite ends of a one-edge stretch of the
    // mirror line, and the mirrored cell count had no answer)
    if (SYM) {
        std::vector<P3> cen(static_cast<size_t>(nf));
        for (int f = 0; f < nf; ++f) cen[size_t(f)] = (fv(f, 0) + fv(f, 1) + fv(f, 2)) * (1.0 / 3);
        NearGrid fg; fg.build(cen, 2 * EL);
        int evened = 0;
        for (int r = 0; r < np_; ++r) {
            if (px[size_t(r)] >= -1e-3) continue;
            const bool repaired = std::count(mirror_after.begin(), mirror_after.end(), r) > 0;
            PInfo& st = S.info.mut(size_t(r));
            if (!repaired && !st.valid) continue;
            const int ftw = fg.nearest(mirx(cen[size_t(firstf[size_t(r)])]));
            const PInfo& src = S.info[size_t(S.lab[size_t(ftw)])];
            if (!src.valid) continue;
            std::vector<std::pair<int, int>> cs;
            for (const auto& vf : src.corners) {
                const int tv = TWV[size_t(vf.first)];
                for (int k = vs_start[size_t(tv)]; k < vs_start[size_t(tv) + 1]; ++k) {
                    const int f = HF[size_t(vs_h[size_t(k)])];
                    if (S.lab[size_t(f)] == r) { cs.push_back({tv, f}); break; }
                }
            }
            if (cs.size() != src.corners.size()) continue;
            if (!repaired) {
                std::set<int> a_, b_;
                for (const auto& vf : st.corners) a_.insert(vf.first);
                for (const auto& vf : cs) b_.insert(vf.first);
                if (a_ == b_) continue;
                ++evened;
            }
            st.corners = cs; st.n = int(cs.size()); st.valid = true; st.why.clear();
            if (repaired) std::printf("   [mirrored corners] patch %d: from patch %d\n", r, S.lab[size_t(ftw)]);
        }
        if (evened) std::printf("   [mirrored corners] %d more patches took their twin's corners (a turn rounded the other way)\n", evened);
        // a patch on the mirror line is its own twin: its corners must be too (scullhead, 2026-12-02). The
        // +x half's corners and their mirror images, else the -x half's; left alone if neither gives 3..max sides
        for (int r = 0; r < np_; ++r) {
            PInfo& st = S.info.mut(size_t(r));
            if (!st.valid || std::abs(px[size_t(r)]) > 1e-3) continue;
            const int m = int(st.loop.size());
            std::map<int, int> at;                           // vertex -> loop index
            for (int q = 0; q < m; ++q) at[HB[size_t(st.loop[size_t(q)])]] = q;
            std::set<int> cv; for (int q : st.cq) cv.insert(HB[size_t(st.loop[size_t(q)])]);
            bool closed = true; for (int v : cv) closed = closed && cv.count(TWV[size_t(v)]);
            if (closed) continue;
            for (int side : {1, -1}) {
                std::set<int> nv_;
                for (int v : cv) if (side * V[size_t(v)].x >= -1e-6) { nv_.insert(v); nv_.insert(TWV[size_t(v)]); }
                std::vector<int> cs; bool all = true;
                for (int v : nv_) { auto it = at.find(v); if (it == at.end()) { all = false; break; } cs.push_back(it->second); }
                if (!all || int(cs.size()) < 3 || int(cs.size()) > o.max_sides) continue;
                std::sort(cs.begin(), cs.end());
                std::printf("   [mirrored corners] patch %d on the mirror line: %d -> %zu sides, even both ways\n", r, st.n, cs.size());
                st.corners.clear();
                for (int q : cs) st.corners.push_back({HB[size_t(st.loop[size_t(q)])], HF[size_t(st.loop[size_t(q)])]});
                st.cq = cs; st.n = int(cs.size());
                break;
            }
        }
    }
    for (int r = 0; r < np_; ++r) {
        yield_point();
        const PInfo& st = S.info[size_t(r)];
        if (st.valid) continue;
        P3 c; int k = 0;
        for (int f = 0; f < nf; ++f) if (S.lab[size_t(f)] == r) { c = c + fv(f, 0) + fv(f, 1) + fv(f, 2); k += 3; }
        c = c * (1.0 / std::max(1, k));
        std::printf("   [invalid after clean-up] patch %d: %s, %d faces at (%+.2f %+.2f %+.2f)\n", r, st.why.c_str(), pcnt[size_t(r)], c.x, c.y, c.z);
        ++broken;
    }
    // Valid but out of proportion: these become the leaning/stretched patches of the fill (goggs temple,
    // 2026-12-05). Side lengths are the trace's own (along the field), corner to corner.
    for (int r = 0; r < np_; ++r) {
        const PInfo& st = S.info[size_t(r)];
        if (!st.valid || (st.geom && st.bal >= 0.15)) continue;
        P3 c; int k = 0;
        for (int f = 0; f < nf; ++f) if (S.lab[size_t(f)] == r) { c = c + fv(f, 0) + fv(f, 1) + fv(f, 2); k += 3; }
        c = c * (1.0 / std::max(1, k));
        std::printf("   [%s] patch %d: %d sides, %d faces at (%+.2f %+.2f %+.2f), balance %.2f, sides", st.geom ? "lopsided" : "facing sides off",
                    r, st.n, pcnt[size_t(r)], c.x, c.y, c.z, st.bal);
        const int m = int(st.loop.size()), nn = int(st.cq.size());
        for (int a = 0; a < nn; ++a) {
            const int q0 = st.cq[size_t(a)], q1 = st.cq[size_t((a + 1) % nn)];
            int q = (q0 + 1) % m; double sm = 0;
            for (;;) { sm += st.ln[size_t(q)]; if (q == q1) break; q = (q + 1) % m; }
            std::printf(" %.3f", sm);
        }
        std::printf("\n");
        if (std::getenv("CHISEL_TRACE_DBG")) {
            // where its corners and poles are: a pole far from the patch's middle can't be balanced by cuts
            std::printf("      corners");
            for (const auto& cv : st.corners) std::printf(" (%+.3f %+.3f %+.3f)", V[size_t(cv.first)].x, V[size_t(cv.first)].y, V[size_t(cv.first)].z);
            std::printf("\n      poles");
            std::set<int> seen;
            for (int f = 0; f < nf; ++f) if (S.lab[size_t(f)] == r)
                for (int k = 0; k < 3; ++k) {
                    const int v = Fd[3 * size_t(f) + size_t(k)];
                    if (sing[size_t(v)] && seen.insert(v).second)
                        std::printf(" (%+.3f %+.3f %+.3f q%d)", V[size_t(v)].x, V[size_t(v)].y, V[size_t(v)].z, Q4[size_t(v)]);
                }
            std::printf("\n");
        }
    }
    {
        std::map<int, int> ns; int nbad = 0, g = 0, vm = 0, sz = 0, sm = 0; double amax = 0;
        for (const auto& s : S.info) {
            ns[s.n]++; nbad += !s.valid; g += s.geom; vm += s.vm; sz += s.size; sm += s.small; amax = std::max(amax, s.area);
        }
        std::printf("[clean-up] %d paths dropped -> %zu paths, %d patches [%.1f s]\n", removed, paths.size(), np_, secs());
        std::printf("[patches] %d; sides {", np_);
        bool first = true;
        for (const auto& kv : ns) { std::printf("%s%d: %d", first ? "" : ", ", kv.first, kv.second); first = false; }
        std::printf("}; %d break a validity rule; quality: facing sides %d, singularity match %d, size %d, not tiny %d; biggest %.1f%% [%.1f s]\n",
                    nbad, g, vm, sz, sm, 100.0 * amax / TOTA, secs());
        std::fflush(stdout);
    }

    // ---- output: patch borders as arcs, node to node ----
    std::vector<std::vector<int>> adj(static_cast<size_t>(nv));
    for (int h = 0; h < nh; ++h)
        if (HA[size_t(h)] < HB[size_t(h)] && S.lab[size_t(HF[size_t(h)])] != S.lab[size_t(HF[size_t(TW[size_t(h)])])]) {
            adj[size_t(HA[size_t(h)])].push_back(HB[size_t(h)]); adj[size_t(HB[size_t(h)])].push_back(HA[size_t(h)]);
        }
    std::vector<uint8_t> node(size_t(nv), 0);
    for (int v = 0; v < nv; ++v) node[size_t(v)] = !adj[size_t(v)].empty() && adj[size_t(v)].size() != 2;
    corners_out.clear();
    for (const auto& s : S.info)
        for (const auto& vf : s.corners) { corners_out.push_back(vf); if (!adj[size_t(vf.first)].empty()) node[size_t(vf.first)] = 1; }
    std::unordered_map<uint64_t, uint8_t> used;
    auto ek = [&](int a, int b) { return hkey(std::min(a, b), std::max(a, b)); };
    out.V = Vd; out.F = Fd; out.arcs.clear(); out.lm_pts.clear();
    int nnodes = 0;
    for (int s0 = 0; s0 < nv; ++s0) {
        if ((s0 & 4095) == 0) yield_point();
        if (!node[size_t(s0)]) continue;
        ++nnodes;
        for (int n0 : adj[size_t(s0)]) {
            if (used.count(ek(s0, n0))) continue;
            std::vector<int32_t> path{s0, n0}; used[ek(s0, n0)] = 1;
            while (!node[size_t(path.back())]) {
                const int cv = path.back(), pv = path[path.size() - 2];
                const int nx = adj[size_t(cv)][0] != pv ? adj[size_t(cv)][0] : adj[size_t(cv)][1];
                used[ek(cv, nx)] = 1; path.push_back(nx);
            }
            out.arcs.push_back({path, false});
        }
    }
    for (int a = 0; a < nv; ++a)               // node-less loops
        for (int b : adj[size_t(a)]) {
            if (used.count(ek(a, b))) continue;
            std::vector<int32_t> path{a, b}; used[ek(a, b)] = 1;
            while (path.back() != a) {
                const int cv = path.back(), pv = path[path.size() - 2];
                const int nx = adj[size_t(cv)][0] != pv ? adj[size_t(cv)][0] : adj[size_t(cv)][1];
                used[ek(cv, nx)] = 1; path.push_back(nx);
            }
            out.arcs.push_back({path, false});
        }
    if (!o.dump_prefix.empty()) {
        save_graph_text(o.dump_prefix + "-graph.txt", out);
        if (FILE* f = std::fopen((o.dump_prefix + "-corners.txt").c_str(), "w")) {
            for (const auto& vf : corners_out) std::fprintf(f, "%d %d\n", vf.first, vf.second);
            std::fclose(f);
        }
        if (FILE* f = std::fopen((o.dump_prefix + "-labels.txt").c_str(), "w")) {
            for (int l : S.lab) std::fprintf(f, "%d\n", l);
            std::fclose(f);
        }
    }
    std::printf("[out] %zu arcs, %d nodes, %zu corners [%.1f s]\n", out.arcs.size(), nnodes, corners_out.size(), secs());
    std::fflush(stdout);
    return true;
}

// A patch left broken after the clean-up used to throw the whole layout away. Some are just unlucky: dinohead's
// mirror-line patch with an inward turn (grid +0.3%, 2026-12-04) survived 114 repair cuts, but 3 of 5 traces with
// other seeds or curvature pull came out clean (spread 0.19-0.20, the unnudged run 0.17). So a broken trace is
// traced again with those, and the first clean one kept; none clean: the first, as before (the fill refuses it).
// Wolfie at +0.3% (a midline patch round two islands, inward turns at the ears) wanted less pull, or 24/40 seeds.
// 20 seeds stays first: the models it rescued keep their layout.
bool trace_layout(const std::vector<double>& Vd, const std::vector<int32_t>& Fd_in, const TraceOptions& o,
                  Graph& out, std::vector<std::pair<int, int>>& corners_out) {
    std::vector<int32_t> F = Fd_in;            // out.F carries this copy, so the fill sees the same winding
    {
#ifdef __EMSCRIPTEN__
        Pool pool(1);
#else
        Pool pool(int(std::min(std::max(1u, std::thread::hardware_concurrency()), 16u)));
#endif
        if (const int nfl = orient_faces(F, pool); nfl > 0) std::printf("[trace] %d faces were wound against their neighbours: flipped\n", nfl);
    }
    std::vector<double> Vclosed;               // the input with its tiny tunnels closed (out.V carries it); empty: none
    if (!o.keep_tunnels) close_tiny_tunnels(Vd, F, Vclosed);
    const std::vector<double>& V = Vclosed.empty() ? Vd : Vclosed;
    int broken = 0;
    if (!trace_once(V, F, o, out, corners_out, broken)) return false;
    if (!broken) return true;
    struct Alt { int seeds; double lam_k; };
    static const Alt alts[] = {{20, 1.0}, {0, 0.8}, {34, 1.0}, {24, 1.0}, {0, 1.2}};     // 0 seeds: as given
    int tries = 0;
    for (const Alt& a : alts) {
        if (tries++ >= o.retries) break;
        TraceOptions o2 = o;
        if (a.seeds) o2.seeds = a.seeds;
        o2.lam = o.lam * a.lam_k;
        o2.dump_prefix.clear();
        std::printf("[trace] %d patch(es) still broken: tracing again with %d seeds, curvature pull %g\n", broken, o2.seeds, o2.lam);
        Graph g2; std::vector<std::pair<int, int>> c2; int b2 = 0;
        if (trace_once(V, F, o2, g2, c2, b2) && b2 == 0) {
            std::printf("[trace] clean on the retry\n");
            out = std::move(g2); corners_out = std::move(c2);
            return true;
        }
    }
    if (o.retries > 0) std::printf("[trace] no retry came out clean: keeping the first trace\n");
    else std::printf("[trace] %d patch(es) still break a rule: kept as traced (no retries)\n", broken);
    return true;
}

} // namespace patch_layout
