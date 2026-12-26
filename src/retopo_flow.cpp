// The Wand's Flow fill: a hole laid by the Patch Layout's local engine (patch_layout::local_lay, what masked remesh
// and partial retopo lay with), the hole's loop held point for point. Three steps:
//   1. the sculpt inside the loop, cut out along it: a path over the sculpt's edges from each loop point to the next,
//      pulled straight onto the loop's own sides, its in-between points collapsed away, so the piece's border is
//      exactly the loop;
//   2. that piece coarsened to about the loop's spacing (the lay meets a border at the border's own size);
//   3. the lay. On the GPU stages (native GL) the piece is traced along a direction field that follows the loop and
//      the shape, poles only where they're needed; without them it is one grid behind a ring of quads.
// An odd loop can't be all quads: it gets one triangle, touching the loop.
// Never a guess: anything that doesn't come out clean on the same loop is no fill at all.
#include "retopo.h"
#include "mesh.h"
#include "patch_layout.h"
#include "tri_dyntopo.h"
#if defined(CHISEL_LAYOUT_GPU_APP)
#include "layout_gpu.h"
#include <thread>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <queue>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

struct Piece {                 // triangles, welded as given
    std::vector<Vec3> v;
    std::vector<uint32_t> t;
    uint32_t tris() const { return (uint32_t)(t.size() / 3); }
};

uint64_t ukey(uint32_t a, uint32_t b) { return a < b ? ((uint64_t)a << 32) | b : ((uint64_t)b << 32) | a; }
uint64_t dkey(uint32_t a, uint32_t b) { return ((uint64_t)a << 32) | b; }

// Every triangle in four, its edges halved.
void halve(Piece& p) {
    std::unordered_map<uint64_t, uint32_t> mid;
    mid.reserve(p.t.size());
    auto half = [&](uint32_t a, uint32_t b) {
        auto it = mid.emplace(ukey(a, b), (uint32_t)p.v.size());
        if (it.second) p.v.push_back((p.v[a] + p.v[b]) * 0.5f);
        return it.first->second;
    };
    std::vector<uint32_t> out;
    out.reserve(p.t.size() * 4);
    for (size_t i = 0; i < p.t.size(); i += 3) {
        const uint32_t a = p.t[i], b = p.t[i + 1], c = p.t[i + 2];
        const uint32_t ab = half(a, b), bc = half(b, c), ca = half(c, a);
        for (uint32_t x : {a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca}) out.push_back(x);
    }
    p.t.swap(out);
}

void vert_tris(const Piece& p, std::vector<uint32_t>& off, std::vector<uint32_t>& list) {
    off.assign(p.v.size() + 1, 0);
    for (uint32_t i : p.t) off[i + 1]++;
    for (size_t i = 0; i < p.v.size(); i++) off[i + 1] += off[i];
    list.resize(p.t.size());
    std::vector<uint32_t> at(off.begin(), off.end() - 1);
    for (size_t i = 0; i < p.t.size(); i++) list[at[p.t[i]]++] = (uint32_t)(i / 3);
}

// Step 1. `rim`: the loop, the hole on its left seen from outside. out: the sculpt inside it, out.v[0 .. N) the
// loop's own points and its border exactly them. nullptr, or why not. `finer`: a finer sculpt might do it.
const char* cut_out(const Piece& s, const std::vector<Vec3>& rim, float h, Piece& out, bool& finer) {
    finer = false;
    const uint32_t N = (uint32_t)rim.size(), nv = (uint32_t)s.v.size();
    std::vector<uint32_t> off, list;
    vert_tris(s, off, list);

    std::vector<uint32_t> seed(N);
    std::vector<uint8_t> taken(nv, 0);
    for (uint32_t k = 0; k < N; k++) {
        float bd = 1e30f;
        uint32_t b = ~0u;
        for (uint32_t i = 0; i < nv; i++) {
            const Vec3 d = s.v[i] - rim[k];
            const float dd = d.dot(d);
            if (dd < bd && off[i + 1] > off[i]) { bd = dd; b = i; }
        }
        if (b == ~0u || std::sqrt(bd) > h) return "the loop is off the sculpt";
        if (taken[b]) { finer = true; return "two loop points on one sculpt point"; }
        taken[b] = 1;
        seed[k] = b;
    }

    // From each loop point to the next over the sculpt's edges, keeping near the straight side, never twice
    // through one point.
    std::vector<uint32_t> loop, side_at(N);   // the whole walk; where each side starts in it
    std::vector<float> dist(nv, 0.0f);
    std::vector<uint32_t> from(nv, 0), stamp(nv, 0);
    for (uint32_t k = 0; k < N; k++) {
        const uint32_t a = seed[k], b = seed[(k + 1) % N];
        const Vec3 A = rim[k], ab = rim[(k + 1) % N] - A;
        const float len = std::max(ab.length(), 1e-9f);
        auto stray = [&](uint32_t i) {   // how far off the side, in side lengths
            const Vec3 d = s.v[i] - A;
            const float u = std::max(0.0f, std::min(1.0f, d.dot(ab) / (len * len)));
            return (d - ab * u).length() / len;
        };
        using Q = std::pair<float, uint32_t>;
        std::priority_queue<Q, std::vector<Q>, std::greater<Q>> q;
        dist[a] = 0.0f; stamp[a] = k + 1; from[a] = a;
        q.push({0.0f, a});
        bool got = false;
        while (!q.empty()) {
            const auto [d, x] = q.top();
            q.pop();
            if (d > dist[x]) continue;
            if (x == b) { got = true; break; }
            if (d > 40.0f * len) break;
            for (uint32_t j = off[x]; j < off[x + 1]; j++)
                for (int c = 0; c < 3; c++) {
                    const uint32_t y = s.t[list[j] * 3 + c];
                    if (y == x || (taken[y] && y != b)) continue;
                    const float w = stray(y);
                    const float nd = d + (s.v[y] - s.v[x]).length() * (1.0f + 16.0f * w * w);
                    if (stamp[y] == k + 1 && nd >= dist[y]) continue;
                    stamp[y] = k + 1; dist[y] = nd; from[y] = x;
                    q.push({nd, y});
                }
        }
        if (!got) { finer = true; return "no way over the sculpt along a side"; }
        std::vector<uint32_t> way;
        for (uint32_t x = b; x != a; x = from[x]) way.push_back(x);
        side_at[k] = (uint32_t)loop.size();
        loop.push_back(a);
        for (size_t i = way.size(); i-- > 1;) { loop.push_back(way[i]); taken[way[i]] = 1; }
    }

    // Everything on the walk's left.
    const uint32_t M = (uint32_t)loop.size();
    std::unordered_set<uint64_t> wall;
    for (uint32_t i = 0; i < M; i++) wall.insert(dkey(loop[i], loop[(i + 1) % M]));
    auto tri_at = [&](uint32_t a, uint32_t b) {   // the triangle running a -> b
        for (uint32_t j = off[a]; j < off[a + 1]; j++) {
            const uint32_t* c = &s.t[list[j] * 3];
            for (int k = 0; k < 3; k++) if (c[k] == a && c[(k + 1) % 3] == b) return list[j];
        }
        return ~0u;
    };
    std::vector<uint8_t> in(s.tris(), 0);
    std::vector<uint32_t> stack;
    for (uint32_t i = 0; i < M; i++) {
        const uint32_t t = tri_at(loop[i], loop[(i + 1) % M]);
        if (t == ~0u) return "the sculpt is open there";
        if (!in[t]) { in[t] = 1; stack.push_back(t); }
    }
    uint32_t nt = 0;
    while (!stack.empty()) {
        const uint32_t t = stack.back();
        stack.pop_back();
        nt++;
        for (int k = 0; k < 3; k++) {
            const uint32_t a = s.t[t * 3 + k], b = s.t[t * 3 + (k + 1) % 3];
            if (wall.count(dkey(a, b))) continue;
            if (wall.count(dkey(b, a))) return "the loop doesn't close the hole off";
            const uint32_t u = tri_at(b, a);
            if (u == ~0u) return "the hole runs on past its loop";
            if (!in[u]) { in[u] = 1; stack.push_back(u); }
        }
    }

    // On its own ids, the loop's points first; the walk pulled straight.
    out = Piece{};
    std::vector<uint32_t> id(nv, ~0u);
    auto use = [&](uint32_t g) {
        if (id[g] == ~0u) { id[g] = (uint32_t)out.v.size(); out.v.push_back(s.v[g]); }
        return id[g];
    };
    for (uint32_t k = 0; k < N; k++) out.v[use(seed[k])] = rim[k];
    for (uint32_t k = 0; k < N; k++) {
        const uint32_t i0 = side_at[k], i1 = k + 1 < N ? side_at[k + 1] : M;
        float len = 0.0f;
        for (uint32_t i = i0; i < i1; i++) len += (s.v[loop[(i + 1) % M]] - s.v[loop[i]]).length();
        float at = 0.0f;
        for (uint32_t i = i0 + 1; i < i1; i++) {
            at += (s.v[loop[i]] - s.v[loop[i - 1]]).length();
            out.v[use(loop[i])] = rim[k] + (rim[(k + 1) % N] - rim[k]) * (at / std::max(len, 1e-12f));
        }
    }
    out.t.reserve(nt * 3);
    for (uint32_t t = 0; t < s.tris(); t++)
        if (in[t]) for (int k = 0; k < 3; k++) out.t.push_back(use(s.t[t * 3 + k]));
    const long E = (3l * nt + M) / 2;
    if ((long)out.v.size() - E + (long)nt != 1) return "more than one hole in there, or a handle";

    // The rows beside the walk follow it over (pulled straight it may have crossed them).
    const uint32_t on = (uint32_t)out.v.size();
    std::vector<std::vector<uint32_t>> vt(on);
    for (uint32_t t = 0; t < nt; t++) for (int k = 0; k < 3; k++) vt[out.t[t * 3 + k]].push_back(t);
    {
        std::vector<int> ring(on, -1);
        std::vector<uint32_t> near;
        for (uint32_t i = 0; i < M; i++) { ring[id[loop[i]]] = 0; near.push_back(id[loop[i]]); }
        for (size_t i = 0; i < near.size(); i++) {
            if (ring[near[i]] >= 4) break;
            for (uint32_t t : vt[near[i]]) for (int k = 0; k < 3; k++) {
                const uint32_t y = out.t[t * 3 + k];
                if (ring[y] < 0) { ring[y] = ring[near[i]] + 1; near.push_back(y); }
            }
        }
        for (int pass = 0; pass < 12; pass++)
            for (size_t i = M; i < near.size(); i++) {
                Vec3 c(0, 0, 0);
                int n = 0;
                for (uint32_t t : vt[near[i]]) for (int k = 0; k < 3; k++)
                    if (out.t[t * 3 + k] != near[i]) { c = c + out.v[out.t[t * 3 + k]]; n++; }
                if (n) out.v[near[i]] = out.v[near[i]] * 0.4f + c * (0.6f / (float)n);
            }
    }

    // The walk's in-between points go, each into the loop point at its nearer end.
    std::vector<uint8_t> dead(nt, 0);
    auto nbs = [&](uint32_t x) {
        std::vector<uint32_t> r;
        for (uint32_t t : vt[x]) if (!dead[t]) for (int k = 0; k < 3; k++) if (out.t[t * 3 + k] != x) r.push_back(out.t[t * 3 + k]);
        std::sort(r.begin(), r.end());
        r.erase(std::unique(r.begin(), r.end()), r.end());
        return r;
    };
    auto melt = [&](uint32_t w, uint32_t p) {   // w into p, neighbours along the border
        const std::vector<uint32_t> a = nbs(w), b = nbs(p);
        if (!std::binary_search(a.begin(), a.end(), p)) return false;
        std::vector<uint32_t> both;
        std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(both));
        if (both.size() != 1) return false;
        for (uint32_t t : vt[w]) {
            if (dead[t]) continue;
            uint32_t* c = &out.t[t * 3];
            if (c[0] == p || c[1] == p || c[2] == p) { dead[t] = 1; continue; }
            for (int k = 0; k < 3; k++) if (c[k] == w) c[k] = p;
            vt[p].push_back(t);
        }
        vt[w].clear();
        return true;
    };
    for (uint32_t k = 0; k < N; k++) {
        const uint32_t i0 = side_at[k], i1 = k + 1 < N ? side_at[k + 1] : M;
        std::vector<uint32_t> mid;
        for (uint32_t i = i0 + 1; i < i1; i++) mid.push_back(id[loop[i]]);
        size_t lo = 0, hi = mid.size();
        bool left = true;
        while (lo < hi) {
            if (left ? melt(mid[lo], k) : melt(mid[hi - 1], (k + 1) % N)) { left ? lo++ : hi--; left = !left; continue; }
            if (left ? melt(mid[hi - 1], (k + 1) % N) : melt(mid[lo], k)) { left ? hi-- : lo++; continue; }
            finer = true;
            return "a side is too tight for the sculpt's triangles";
        }
    }
    std::vector<uint32_t> nid(on, ~0u), T;
    std::vector<Vec3> V(out.v.begin(), out.v.begin() + N);
    for (uint32_t k = 0; k < N; k++) nid[k] = k;
    for (uint32_t t = 0; t < nt; t++)
        if (!dead[t]) for (int k = 0; k < 3; k++) {
            const uint32_t g = out.t[t * 3 + k];
            if (nid[g] == ~0u) { nid[g] = (uint32_t)V.size(); V.push_back(out.v[g]); }
            T.push_back(nid[g]);
        }
    out.v.swap(V);
    out.t.swap(T);
    return nullptr;
}

// The piece's border is the loop 0 -> 1 -> ... -> N - 1 and nothing else, two triangles on every other edge.
bool border_is_loop(const Piece& p, uint32_t N) {
    std::unordered_set<uint64_t> e;
    e.reserve(p.t.size() * 2);
    for (size_t i = 0; i < p.t.size(); i += 3)
        for (int k = 0; k < 3; k++)
            if (!e.insert(dkey(p.t[i + k], p.t[i + (k + 1) % 3])).second) return false;
    uint32_t open = 0;
    for (uint64_t k : e) {
        const uint32_t a = (uint32_t)(k >> 32), b = (uint32_t)k;
        if (e.count(dkey(b, a))) continue;
        if (a >= N || b != (a + 1) % N) return false;
        open++;
    }
    return open == N;
}

// Step 2: evened out to edge length `want`, the border untouched. As it was when that breaks something.
void coarsen(Piece& p, uint32_t N, float want) {
    std::vector<uint32_t> off, list;
    vert_tris(p, off, list);
    const uint32_t nv = (uint32_t)p.v.size();
    std::vector<float> x(nv), y(nv), z(nv), ref(nv, want);
    std::vector<uint32_t> all(nv);
    for (uint32_t i = 0; i < nv; i++) { x[i] = p.v[i].x; y[i] = p.v[i].y; z[i] = p.v[i].z; all[i] = i; }
    tri_dyntopo::MeshView mv;
    mv.x = x.data(); mv.y = y.data(); mv.z = z.data(); mv.vc = nv;
    mv.idx = p.t.data(); mv.tc = p.tris(); mv.vt_off = off.data(); mv.vt_list = list.data();
    tri_dyntopo::Params par;
    par.collapse_lo = 1.0f;
    par.rounds = 40;
    tri_dyntopo::Result r;
    tri_dyntopo::Stats st;
    if (!tri_dyntopo::remesh_region(mv, ref, all, par, r, st)) return;
    Piece q;
    q.v = p.v;
    for (size_t i = 0; i < r.moved.size(); i++) q.v[r.moved[i]] = Vec3(r.moved_pos[3 * i], r.moved_pos[3 * i + 1], r.moved_pos[3 * i + 2]);
    for (size_t i = 0; i + 2 < r.add_pos.size(); i += 3) q.v.push_back(Vec3(r.add_pos[i], r.add_pos[i + 1], r.add_pos[i + 2]));
    std::vector<uint8_t> gone(p.tris(), 0);
    for (uint32_t t : r.removed_slots) gone[t] = 1;
    for (uint32_t t = 0; t < p.tris(); t++) if (!gone[t]) q.t.insert(q.t.end(), &p.t[t * 3], &p.t[t * 3] + 3);
    q.t.insert(q.t.end(), r.tris.begin(), r.tris.end());
    std::vector<uint32_t> id(q.v.size(), ~0u);
    Piece o;
    for (uint32_t k = 0; k < N; k++) {
        id[k] = k;
        if ((q.v[k] - p.v[k]).length() > 0.0f) return;
        o.v.push_back(p.v[k]);
    }
    for (uint32_t g : q.t) {
        if (id[g] == ~0u) { id[g] = (uint32_t)o.v.size(); o.v.push_back(q.v[g]); }
        o.t.push_back(id[g]);
    }
    if (border_is_loop(o, N)) p = std::move(o);
}

// Step 3. The engine wants a closed mesh with a kept part round the region: the piece's own copy one loop side
// under it, joined by a wall along the loop.
const char* lay(const Piece& p, uint32_t N, float h, bool gpu, bool ring, RetopoFlow& out, std::string& note) {
    namespace pl = patch_layout;
    pl::LocalMesh in;
    const uint32_t nv = (uint32_t)p.v.size(), nt = p.tris();
    std::vector<Vec3> n(nv, Vec3(0, 0, 0));
    for (size_t i = 0; i < p.t.size(); i += 3) {
        const Vec3 a = p.v[p.t[i]], c = (p.v[p.t[i + 1]] - a).cross(p.v[p.t[i + 2]] - a);
        for (int k = 0; k < 3; k++) n[p.t[i + k]] = n[p.t[i + k]] + c;
    }
    for (const Vec3& a : p.v) in.V.insert(in.V.end(), {a.x, a.y, a.z});
    for (uint32_t i = 0; i < nv; i++) {
        const Vec3 a = p.v[i] - n[i].normalized() * h;
        in.V.insert(in.V.end(), {a.x, a.y, a.z});
    }
    for (uint32_t i : p.t) in.F.push_back((int32_t)i);
    for (uint32_t t = 0; t < nt; t++)
        in.F.insert(in.F.end(), {int32_t(nv + p.t[t * 3]), int32_t(nv + p.t[t * 3 + 2]), int32_t(nv + p.t[t * 3 + 1])});
    for (uint32_t k = 0; k < N; k++) {
        const int32_t a = (int32_t)k, b = int32_t((k + 1) % N), c = int32_t(nv);
        in.F.insert(in.F.end(), {b, a, c + a, b, c + a, c + b});
    }
    const size_t all = in.F.size() / 3;
    in.quad_diag.assign(all, 0xFF);
    std::vector<char> in_r(all, 0);
    std::fill(in_r.begin(), in_r.begin() + nt, 1);
    pl::LocalBorder b;
    if (!pl::local_border(in, in_r, b) || !b.ok || b.loops.size() != 1 || b.loops[0].v.size() != N) { note = b.why; return "its border won't do"; }
    pl::LocalOptions o;
    o.trace = false;
    o.support = ring;
#if defined(CHISEL_LAYOUT_GPU_APP)
    if (gpu) {
        o.trace = true;
        o.count_solver = layout_gpu::solve_counts; o.field_solver = layout_gpu::solve_field;
        o.loop_solver = layout_gpu::trace_loops; o.relax_solver = layout_gpu::relax;
    }
#else
    (void)gpu;
#endif
    pl::LocalMesh res;
    pl::LocalStats st;
    if (!pl::local_lay(in, in_r, b, o, res, st) || !st.pieces) { note = st.why; return "nothing laid"; }
    std::string audit;
    if (!pl::local_audit(in, in_r, res, audit)) { note = audit; return "the lay came out broken"; }

    // The laid quads: the only paired triangles there are.
    std::vector<int> mate;
    pl::local_mates(res, mate);
    out = RetopoFlow{};
    out.v.assign(p.v.begin(), p.v.begin() + N);
    std::vector<uint32_t> id(res.V.size() / 3, ~0u);
    for (uint32_t k = 0; k < N; k++) id[k] = k;
    size_t lone = 0;
    for (int t = 0; t < (int)mate.size(); t++) {
        if (mate[t] < 0) { lone++; continue; }
        if (mate[t] < t) continue;
        const int d = res.quad_diag[t];
        const int32_t* f = &res.F[3 * size_t(t)];
        const int32_t x = f[d], y = f[(d + 1) % 3], c = f[(d + 2) % 3];
        int32_t far = x;
        for (int k = 0; k < 3; k++) { const int32_t g = res.F[3 * size_t(mate[t]) + k]; if (g != x && g != y) far = g; }
        for (int32_t g : {y, c, x, far}) {
            if (id[g] == ~0u) {
                id[g] = (uint32_t)out.v.size();
                out.v.push_back(Vec3((float)res.V[3 * size_t(g)], (float)res.V[3 * size_t(g) + 1], (float)res.V[3 * size_t(g) + 2]));
            }
            out.quads.push_back(id[g]);
        }
    }
    if (lone != all - nt || out.quads.empty()) return "not all quads";
    char w[96];
    std::snprintf(w, sizeof w, "%s, %d pole(s) inside", st.traced ? "traced" : ring ? "a grid in a ring" : "one grid", st.poles_in);
    note = w;
    return nullptr;
}

float area_of(const Piece& p) {
    double a = 0;
    for (size_t i = 0; i < p.t.size(); i += 3) a += 0.5 * (p.v[p.t[i + 1]] - p.v[p.t[i]]).cross(p.v[p.t[i + 2]] - p.v[p.t[i]]).length();
    return (float)a;
}

// A skin straight across the loop: rings in to its middle, then pulled tight.
Piece across(const std::vector<Vec3>& rim, Vec3 cen, float rad, float h) {
    const uint32_t N = (uint32_t)rim.size(), J = std::max(3u, (uint32_t)std::ceil(2.0f * rad / h));
    Piece p;
    for (uint32_t j = 0; j < J; j++)
        for (uint32_t k = 0; k < N; k++) p.v.push_back(rim[k] + (cen - rim[k]) * ((float)j / (float)J));
    const uint32_t c = (uint32_t)p.v.size();
    p.v.push_back(cen);
    for (uint32_t j = 0; j < J; j++)
        for (uint32_t k = 0; k < N; k++) {
            const uint32_t a = j * N + k, b = j * N + (k + 1) % N;
            if (j + 1 == J) { p.t.insert(p.t.end(), {a, b, c}); continue; }
            p.t.insert(p.t.end(), {a, b, b + N, a, b + N, a + N});
        }
    std::vector<Vec3> sum(p.v.size());
    std::vector<int> n(p.v.size());
    for (int pass = 0; pass < 200; pass++) {
        std::fill(sum.begin(), sum.end(), Vec3(0, 0, 0));
        std::fill(n.begin(), n.end(), 0);
        for (size_t i = 0; i < p.t.size(); i += 3)
            for (int k = 0; k < 3; k++) {
                const uint32_t a = p.t[i + k], b = p.t[i + (k + 1) % 3];
                sum[a] = sum[a] + p.v[b]; n[a]++;
                sum[b] = sum[b] + p.v[a]; n[b]++;
            }
        for (size_t i = N; i < p.v.size(); i++) p.v[i] = sum[i] * (1.0f / (float)n[i]);
    }
    return p;
}

// How bad a fill is, 0 = every quad a square of the loop's size: corners off square, quads longer than wide, bent
// over (worst), a little for each pole, and for far more quads than the hole wants.
float badness(const RetopoFlow& f, uint32_t N, float wanted) {
    const size_t nq = f.quads.size() / 4;
    double sum = 0;
    std::vector<int> val(f.v.size(), 0);
    std::vector<Vec3> vn(f.v.size(), Vec3(0, 0, 0));
    for (size_t i = 0; i < nq; i++) {
        const uint32_t* q = &f.quads[4 * i];
        const Vec3 n = (f.v[q[2]] - f.v[q[0]]).cross(f.v[q[3]] - f.v[q[1]]);
        for (int k = 0; k < 4; k++) vn[q[k]] = vn[q[k]] + n;
    }
    for (size_t i = 0; i < nq; i++) {
        const uint32_t* q = &f.quads[4 * i];
        Vec3 e[4];
        float l[4];
        for (int k = 0; k < 4; k++) { e[k] = f.v[q[(k + 1) % 4]] - f.v[q[k]]; l[k] = std::max(e[k].length(), 1e-12f); val[q[k]]++; }
        const Vec3 n = (f.v[q[2]] - f.v[q[0]]).cross(f.v[q[3]] - f.v[q[1]]);
        double worst = 0;
        bool bent = n.dot(vn[q[0]] + vn[q[1]] + vn[q[2]] + vn[q[3]]) <= 0.0f;   // folded over against the quads round it
        for (int k = 0; k < 4; k++) {
            const Vec3 a = e[(k + 3) % 4], b = e[k];
            worst = std::max(worst, (double)std::fabs(a.dot(b)) / (l[(k + 3) % 4] * l[k]));   // cos: 0 at a right angle
            bent |= a.cross(b).dot(n) <= 0.0f;
        }
        const double as = std::log((l[0] + l[2]) / (l[1] + l[3]));
        sum += worst * worst + 0.5 * as * as + (bent ? 5.0 : 0.0);
    }
    for (size_t i = 0; i < f.tris.size(); i += 3) {
        const uint32_t* q = &f.tris[i];
        double worst = 0;
        for (int k = 0; k < 3; k++) {
            const Vec3 a = (f.v[q[(k + 1) % 3]] - f.v[q[k]]).normalized(), b = (f.v[q[(k + 2) % 3]] - f.v[q[k]]).normalized();
            worst = std::max(worst, std::fabs((double)a.dot(b) - 0.5));   // cos: 0.5 at 60 degrees
            val[q[k]]++;
        }
        const Vec3 n = (f.v[q[1]] - f.v[q[0]]).cross(f.v[q[2]] - f.v[q[0]]);
        sum += 2.0 * worst * worst + (n.dot(vn[q[0]] + vn[q[1]] + vn[q[2]]) <= 0.0f ? 5.0 : 0.0);
    }
    int poles = 0;
    for (size_t i = N; i < f.v.size(); i++) poles += val[i] != 4;
    const double over = std::max(0.0, std::log((double)nq / std::max(1.0f, wanted)));
    return (float)(sum / (double)std::max<size_t>(1, nq) + 0.5 * poles / std::sqrt((double)std::max<size_t>(1, nq)) * 0.3 + 0.15 * over);
}

// The piece with one more border point, halfway along its side k -> k + 1: the border is 0 .. N in order again.
Piece with_point(const Piece& p, uint32_t N, uint32_t k) {
    Piece o;
    const uint32_t l = (k + 1) % N, M = k + 1;
    auto id = [&](uint32_t g) { return g <= k ? g : g + 1; };
    o.v.assign(p.v.begin(), p.v.begin() + M);
    o.v.push_back((p.v[k] + p.v[l]) * 0.5f);
    o.v.insert(o.v.end(), p.v.begin() + M, p.v.end());
    for (size_t i = 0; i < p.t.size(); i += 3) {
        const uint32_t* c = &p.t[i];
        int at = -1;
        for (int j = 0; j < 3; j++) if (c[j] == k && c[(j + 1) % 3] == l) at = j;
        if (at < 0) { for (int j = 0; j < 3; j++) o.t.push_back(id(c[j])); continue; }
        const uint32_t far = id(c[(at + 2) % 3]);
        for (uint32_t x : {id(k), M, far, M, id(l), far}) o.t.push_back(x);
    }
    return o;
}

// The fill without its border point m again, slid into its neighbour on the border (`into`): the quad between them
// becomes a triangle, the others on it stay quads, and the points round it settle. False = it would break something.
bool without_point(const RetopoFlow& f, uint32_t N1, uint32_t m, uint32_t into, RetopoFlow& o) {
    auto id = [&](uint32_t g) { if (g == m) g = into; return g < m ? g : g - 1; };
    o = RetopoFlow{};
    for (uint32_t i = 0; i < f.v.size(); i++) if (i != m) o.v.push_back(f.v[i]);
    for (size_t i = 0; i < f.quads.size(); i += 4) {
        uint32_t q[4];
        for (int k = 0; k < 4; k++) q[k] = id(f.quads[i + k]);
        if (q[0] == q[2] || q[1] == q[3]) return false;
        int twice = -1;
        for (int k = 0; k < 4; k++) if (q[k] == q[(k + 1) % 4]) twice = k;
        if (twice < 0) { o.quads.insert(o.quads.end(), q, q + 4); continue; }
        for (int k = 1; k < 4; k++) o.tris.push_back(q[(twice + k) % 4]);
    }
    if (o.tris.size() != 3) return false;
    const uint32_t N = N1 - 1;
    std::vector<std::vector<uint32_t>> nb(o.v.size());
    std::vector<Vec3> n(o.v.size(), Vec3(0, 0, 0));
    std::unordered_set<uint64_t> once;
    bool ok = true;
    auto face = [&](const uint32_t* q, int k) {
        const Vec3 c = (o.v[q[2]] - o.v[q[0]]).cross(o.v[q[k - 1]] - o.v[q[1]]);
        for (int j = 0; j < k; j++) {
            const uint32_t a = q[j], b = q[(j + 1) % k];
            ok &= once.insert(dkey(a, b)).second;
            nb[a].push_back(b); nb[b].push_back(a);
            n[a] = n[a] + (k == 3 ? (o.v[q[1]] - o.v[q[0]]).cross(o.v[q[2]] - o.v[q[0]]) : c);
        }
    };
    for (size_t i = 0; i < o.quads.size(); i += 4) face(&o.quads[i], 4);
    face(&o.tris[0], 3);
    if (!ok) return false;
    // Two rings round the triangle even out along the surface; the loop holds.
    std::vector<uint32_t> near(o.tris.begin(), o.tris.end());
    for (int ring = 0; ring < 2; ring++)
        for (size_t i = 0, e = near.size(); i < e; i++) near.insert(near.end(), nb[near[i]].begin(), nb[near[i]].end());
    std::sort(near.begin(), near.end());
    near.erase(std::unique(near.begin(), near.end()), near.end());
    for (int pass = 0; pass < 6; pass++)
        for (uint32_t v : near) {
            if (v < N) continue;
            Vec3 c(0, 0, 0);
            for (uint32_t w : nb[v]) c = c + o.v[w];
            Vec3 d = c * (1.0f / (float)nb[v].size()) - o.v[v];
            const Vec3 nn = n[v].normalized();
            o.v[v] = o.v[v] + (d - nn * d.dot(nn)) * 0.5f;
        }
    return true;
}

bool flow(const Mesh& m, const std::vector<Vec3>& rim, bool gpu, RetopoFlow& out) {
    const auto t0 = std::chrono::steady_clock::now();
    const uint32_t N = (uint32_t)rim.size();
    if (N < 5) return false;
    Vec3 cen(0, 0, 0);
    float h = 0.0f, rad = 0.0f;
    for (uint32_t k = 0; k < N; k++) { cen = cen + rim[k]; h += (rim[(k + 1) % N] - rim[k]).length(); }
    cen = cen * (1.0f / (float)N);
    h /= (float)N;
    for (const Vec3& p : rim) rad = std::max(rad, (p - cen).length());
    if (h <= 0.0f) return false;

    // The sculpt round the hole (a fill that wants to leave this ball isn't this hole's).
    Piece s;
    {
        const float r2 = (2.5f * rad + 2.0f * h) * (2.5f * rad + 2.0f * h);
        std::vector<uint32_t> id(m.vertex_count(), ~0u);
        auto P = [&](uint32_t i) { return Vec3(m.pos_x[i], m.pos_y[i], m.pos_z[i]); };
        for (uint32_t t = 0; t < m.tri_count(); t++) {
            const uint32_t* c = &m.indices[t * 3];
            bool near = false;
            for (int k = 0; k < 3 && !near; k++) { const Vec3 d = P(c[k]) - cen; near = d.dot(d) < r2; }
            if (!near) continue;
            for (int k = 0; k < 3; k++) {
                if (id[c[k]] == ~0u) { id[c[k]] = (uint32_t)s.v.size(); s.v.push_back(P(c[k])); }
                s.t.push_back(id[c[k]]);
            }
        }
    }
    constexpr uint32_t kMost = 1500000;   // triangles, halving included
    auto mean_edge = [&] {
        double sum = 0; size_t n = 0;
        for (size_t i = 0; i < s.t.size(); i += 3)
            if ((s.v[s.t[i]] - cen).length() < rad + h) { sum += (s.v[s.t[i]] - s.v[s.t[i + 1]]).length(); n++; }
        return n ? (float)(sum / (double)n) : 0.0f;
    };
    while (mean_edge() > h / 5.0f && s.tris() * 4 <= kMost) halve(s);

    Piece p;
    const char* why = nullptr;
    for (int go = 0; go < 3; go++) {
        bool finer = false;
        why = cut_out(s, rim, h, p, finer);
        if (!why || !finer || s.tris() * 4 > kMost) break;
        halve(s);
    }
    if (!why && !border_is_loop(p, N)) why = "the cut-out's border isn't the loop";
    // A deep pocket (an eye socket) inside a small loop: lined with quads the loop's size it comes out hundreds of
    // cramped ones. That hole is closed straight across instead.
    const Piece skin = across(rim, cen, rad, h);
    const float flat = area_of(skin), deep = why ? 0.0f : area_of(p) / std::max(flat, 1e-12f);
    const uint32_t cut = p.tris();
    out.across = !why && deep > kRetopoFlowDeep;
    if (out.across) p = skin;
    // Laid each way, the best kept: traced (or a grid in a ring), and one plain grid from corner to corner. An odd
    // loop is laid with one more point, halfway along one of its two longest sides, which then goes again: that
    // leaves one triangle, touching the loop.
    std::string note;
    if (!why) {
        const float wanted = area_of(p) / (h * h);
        float best = 1e30f;
        const bool is_across = out.across;
        const char* last = nullptr;
        std::vector<uint32_t> sides{0};
        if (N % 2) {
            sides.resize(N);
            for (uint32_t k = 0; k < N; k++) sides[k] = k;
            auto len = [&](uint32_t k) { return (rim[(k + 1) % N] - rim[k]).length(); };
            std::stable_sort(sides.begin(), sides.end(), [&](uint32_t a, uint32_t b) { return len(a) > len(b); });
            sides.resize(2);
        }
        for (uint32_t side : sides) {
            Piece q = N % 2 ? with_point(p, N, side) : p;
            const uint32_t Q = N + N % 2;
            coarsen(q, Q, kRetopoFlowDetail * h);
            for (bool ring : {true, false}) {
                RetopoFlow f;
                std::string nt;
                last = lay(q, Q, h, gpu && ring, ring, f, nt);
                float b = 1e30f;
                if (!last && N % 2) {   // into the point at either end of its side
                    RetopoFlow keep;
                    for (uint32_t into : {side, (side + 2) % Q}) {
                        RetopoFlow g;
                        if (!without_point(f, Q, side + 1, into, g)) continue;
                        const float c = badness(g, N, wanted);
                        if (c < b) { b = c; keep = std::move(g); }
                    }
                    f = std::move(keep);
                    if (b >= 1e30f) last = "no single triangle takes the odd side";
                } else if (!last) b = badness(f, N, wanted);
                std::printf("[retopo] flow: %s: %s, %zu quads and %zu tri for %.0f wanted, badness %.2f\n", ring ? "traced / ring" : "plain grid",
                            last ? last : nt.c_str(), f.quads.size() / 4, f.tris.size() / 3, wanted, last ? 0.0f : b);
                // an even loop's plain grid is much like the menu's own: only when it's clearly better
                if (!last && !ring && N % 2 == 0) b *= 1.4f;
                if (last || b >= best) {
                    if (note.empty()) note = nt;
                    continue;
                }
                best = b;
                note = nt;
                out = std::move(f);
            }
        }
        out.across = is_across;
        why = best >= 1e30f ? last : nullptr;
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (why) std::printf("[retopo] flow: no fill for the rim of %u sides: %s%s%s (%.0f ms)\n", N, why, note.empty() ? "" : ": ", note.c_str(), ms);
    else std::printf("[retopo] flow: rim of %u sides, %u sculpt triangles inside (%.1fx the opening%s) -> %zu quads, %zu tri, %s (%.0f ms)\n",
                     N, cut, deep, out.across ? ": straight across" : "", out.quads.size() / 4, out.tris.size() / 3, note.c_str(), ms);
    return !why;
}
}  // namespace

bool retopo_flow_lay(const Mesh& m, const std::vector<Vec3>& rim, RetopoFlow& out) {
#if defined(CHISEL_LAYOUT_GPU_APP)
    if (layout_gpu::app_context()) {   // its GL context is a thread's own (layout_gpu.h); under half a second, so waited for
        bool ok = false;
        std::thread([&] {
            const bool on = layout_gpu::app_begin();
            ok = flow(m, rim, on, out);
            if (on) layout_gpu::app_end();
        }).join();
        return ok;
    }
#endif
    return flow(m, rim, false, out);
}
