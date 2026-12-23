// Tri dyntopo (tri_dyntopo.h): the stroke's triangles cut out, remeshed with the tri remesher's rules, handed back
// as a diff. The remesher itself (remesh.cpp) works on a whole-mesh copy and rebuilds its edge table every pass;
// a stroke touches a few thousand triangles of maybe millions, so this runs the same four steps on the cut-out
// alone: per-vertex triangle lists, no edge table, everything sized to the stroke.
#include "tri_dyntopo.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace tri_dyntopo {
namespace {

using Clock = std::chrono::steady_clock;
static double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

struct V3 { float x, y, z; };
static inline V3 sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static inline V3 add(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static inline V3 mul(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
static inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static inline float len(V3 a) { return std::sqrt(dot(a, a)); }

// Closest point on triangle abc to p (Ericson, Real-Time Collision Detection 5.1.5), with its barycentrics.
// A triangle squashed to a line or a point has no inside to land in, and the divisions below would be by zero (a NaN
// passes every "is this worse" test after it): that one answers with the closest of its three sides.
static V3 closest_on_tri(V3 p, V3 a, V3 b, V3 c, float w[3]) {
    V3 ab = sub(b, a), ac = sub(c, a), ap = sub(p, a);
    {
        const V3 bc = sub(c, b), n = cross(ab, ac);
        const float e2 = std::max(dot(ab, ab), std::max(dot(ac, ac), dot(bc, bc)));
        if (!(dot(n, n) > 1e-10f * e2 * e2)) {
            const V3 at[3] = {a, b, c}, along[3] = {ab, bc, mul(ac, -1.0f)};
            V3 best = a; float best_d = -1.0f;
            for (int k = 0; k < 3; ++k) {
                const float l2 = dot(along[k], along[k]);
                const float s = l2 > 0 ? std::min(1.0f, std::max(0.0f, dot(sub(p, at[k]), along[k]) / l2)) : 0.0f;
                const V3 q = add(at[k], mul(along[k], s)), d = sub(q, p);
                if (best_d >= 0 && dot(d, d) >= best_d) continue;
                best = q; best_d = dot(d, d);
                w[k] = 1.0f - s; w[(k + 1) % 3] = s; w[(k + 2) % 3] = 0.0f;
            }
            return best;
        }
    }
    float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) { w[0] = 1; w[1] = w[2] = 0; return a; }
    V3 bp = sub(p, b);
    float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) { w[1] = 1; w[0] = w[2] = 0; return b; }
    float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) { float v = d1 / (d1 - d3); w[0] = 1 - v; w[1] = v; w[2] = 0; return add(a, mul(ab, v)); }
    V3 cp = sub(p, c);
    float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) { w[2] = 1; w[0] = w[1] = 0; return c; }
    float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) { float t = d2 / (d2 - d6); w[0] = 1 - t; w[2] = t; w[1] = 0; return add(a, mul(ac, t)); }
    float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
        float t = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        w[1] = 1 - t; w[2] = t; w[0] = 0; return add(b, mul(sub(c, b), t));
    }
    float den = 1.0f / (va + vb + vc);
    float v = vb * den, u = vc * den;
    w[0] = 1 - v - u; w[1] = v; w[2] = u;
    return add(a, add(mul(ab, v), mul(ac, u)));
}

// The sculpted surface as the stroke left it: the cut-out's triangles before any remeshing. A vertex finds its
// closest point by walking from the triangle it was last on across neighbours, as the remesher snaps (remesh.cpp's
// project_to_ref walks from each vertex's source triangle): a few steps each, and never a jump through to the
// other side of a thin wall the way a nearest-in-space search can.
struct RefSurface {
    std::vector<V3> P;                 // corners, 3 per triangle
    std::vector<uint32_t> gid;         // their global ids
    std::vector<int> nbr;              // per triangle edge k (corner k -> k+1): the triangle across, -1 = the rim
    void build() {
        const size_t nt = P.size() / 3;
        nbr.assign(nt * 3, -1);
        std::unordered_map<uint64_t, int> half;
        half.reserve(nt * 3);
        for (size_t t = 0; t < nt; ++t)
            for (int k = 0; k < 3; ++k)
                half[(uint64_t(gid[3 * t + k]) << 32) | gid[3 * t + (k + 1) % 3]] = int(3 * t + k);
        for (size_t t = 0; t < nt; ++t)
            for (int k = 0; k < 3; ++k) {
                auto it = half.find((uint64_t(gid[3 * t + (k + 1) % 3]) << 32) | gid[3 * t + k]);
                if (it != half.end()) nbr[3 * t + k] = it->second / 3;
            }
    }
    float closest(int t, V3 p, V3& q, float w[3]) const {
        q = closest_on_tri(p, P[3 * t], P[3 * t + 1], P[3 * t + 2], w);
        V3 d = sub(q, p);
        return dot(d, d);
    }
    // from triangle `t`: the closest point, its triangle and barycentrics
    void walk(V3 p, int& t, V3& out, float w[3]) const {
        float best = closest(t, p, out, w);
        for (int step = 0; step < 64; ++step) {
            // the closest point is on an edge (one weight 0) or a corner (two): the triangle across may be closer
            int go = -1; float go_d = best; V3 go_q{}; float go_w[3] = {};
            for (int k = 0; k < 3; ++k) {
                if (w[k] > 1e-6f) continue;
                const int e = (k + 1) % 3;   // the edge opposite corner k
                const int n = nbr[3 * t + e];
                if (n < 0) continue;
                V3 q; float ww[3];
                const float d = closest(n, p, q, ww);
                if (d < go_d) { go_d = d; go = n; go_q = q; go_w[0] = ww[0]; go_w[1] = ww[1]; go_w[2] = ww[2]; }
            }
            if (go < 0) return;
            t = go; best = go_d; out = go_q; w[0] = go_w[0]; w[1] = go_w[1]; w[2] = go_w[2];
        }
    }
};

// The cut-out.
struct Local {
    std::vector<V3> P;
    std::vector<uint32_t> gid;          // global id, UINT32_MAX = new
    std::vector<float> ref;
    std::vector<uint8_t> pin, alive, dirty;
    std::vector<uint8_t> full;          // masked all the way: an edge between two of these is the masked surface's own
    std::vector<uint8_t> seam;          // on x = 0 of a mirrored half (Params::half): its triangles count twice
    std::vector<int> home;              // the sculpted-surface triangle it was last on (RefSurface)
    std::vector<int> ext;               // triangles round it outside the cut-out (valence there)
    std::vector<std::vector<int>> vt;   // per vertex: its live triangles
    std::vector<int> T;                 // 3 per triangle
    std::vector<uint8_t> talive;
    std::unordered_set<uint64_t> outer;   // edges outside the cut-out between two of its rim vertices

    int nv() const { return int(P.size()); }
    int nt() const { return int(T.size() / 3); }
    int valence(int v) const { return int(vt[v].size()) * (seam[v] ? 2 : 1) + ext[v]; }
    static uint64_t pair(int a, int b) { return (uint64_t(uint32_t(std::min(a, b))) << 32) | uint32_t(std::max(a, b)); }
    // Already joined on the far side of the rim: an edge between them inside would be that edge a second time.
    bool joined_outside(int a, int b) const { return pin[a] && pin[b] && outer.count(pair(a, b)); }
    bool has(int t, int v) const { return T[3 * t] == v || T[3 * t + 1] == v || T[3 * t + 2] == v; }
    // the (up to two) live triangles on edge a-b; returns how many (3 = non-manifold, leave alone)
    int edge_tris(int a, int b, int out[2]) const {
        int n = 0;
        for (int t : vt[a]) if (has(t, b)) { if (n < 2) out[n] = t; ++n; }
        return n;
    }
    int other(int t, int a, int b) const {
        for (int k = 0; k < 3; ++k) { int v = T[3 * t + k]; if (v != a && v != b) return v; }
        return -1;
    }
    // k such that T[3t+k] == a and T[3t+(k+1)%3] == b, or -1
    int dir(int t, int a, int b) const {
        for (int k = 0; k < 3; ++k) if (T[3 * t + k] == a && T[3 * t + (k + 1) % 3] == b) return k;
        return -1;
    }
    V3 tnormal(int t) const {
        V3 a = P[T[3 * t]], b = P[T[3 * t + 1]], c = P[T[3 * t + 2]];
        return cross(sub(b, a), sub(c, a));
    }
    void unlink(int v, int t) {
        auto& l = vt[v];
        for (size_t i = 0; i < l.size(); ++i) if (l[i] == t) { l[i] = l.back(); l.pop_back(); return; }
    }
    int add_tri(int a, int b, int c) {
        int t = nt();
        T.push_back(a); T.push_back(b); T.push_back(c); talive.push_back(1);
        vt[a].push_back(t); vt[b].push_back(t); vt[c].push_back(t);
        return t;
    }
    int add_vert(V3 p, float r) {
        P.push_back(p); gid.push_back(UINT32_MAX); ref.push_back(r);
        pin.push_back(0); full.push_back(0); alive.push_back(1); dirty.push_back(1);
        seam.push_back(0); ext.push_back(0); home.push_back(0); vt.emplace_back();
        return nv() - 1;
    }
    // neighbour vertices (each once)
    void ring(int v, std::vector<int>& out) const {
        out.clear();
        for (int t : vt[v]) for (int k = 0; k < 3; ++k) {
            int u = T[3 * t + k];
            if (u != v && std::find(out.begin(), out.end(), u) == out.end()) out.push_back(u);
        }
    }
};

static float target(const Local& L, const Params& p, int a, int b) { return p.size * 0.5f * (L.ref[a] + L.ref[b]); }

// ---- split ----
static int split_pass(Local& L, const Params& p, int budget) {
    struct E { float l2; int a, b; };
    std::vector<E> es;
    for (int t = 0; t < L.nt(); ++t) {
        if (!L.talive[t]) continue;
        for (int k = 0; k < 3; ++k) {
            int a = L.T[3 * t + k], b = L.T[3 * t + (k + 1) % 3];
            const bool on_seam = L.seam[a] && L.seam[b];   // the half's own border: one triangle, met once
            if (a > b && !on_seam) continue;   // an inside edge shows up once each way: keep one
            if (L.full[a] && L.full[b]) continue;
            float lim = p.split_hi * target(L, p, a, b);
            V3 d = sub(L.P[a], L.P[b]); float l2 = dot(d, d);
            if (l2 > lim * lim) es.push_back({l2, a, b});
        }
    }
    std::sort(es.begin(), es.end(), [](const E& x, const E& y) { return x.l2 > y.l2; });
    int n = 0;
    for (const E& e : es) {
        if (n >= budget) break;
        int tt[2];
        const int nt2 = L.edge_tris(e.a, e.b, tt);
        const bool on_seam = L.seam[e.a] && L.seam[e.b];
        if (nt2 != (on_seam ? 1 : 2)) continue;   // the rim (one side is outside) or gone
        int m = L.add_vert(mul(add(L.P[e.a], L.P[e.b]), 0.5f), 0.5f * (L.ref[e.a] + L.ref[e.b]));
        L.home[m] = L.home[e.a];
        if (on_seam) { L.seam[m] = 1; L.P[m].x = 0; }
        for (int ti = 0; ti < nt2; ++ti) {
            const int t = tt[ti];
            int c = L.other(t, e.a, e.b);
            // t keeps a, its b becomes m; the new triangle is t with a -> m. Order (winding) is kept both times.
            int nb[3], na[3];
            for (int k = 0; k < 3; ++k) {
                int v = L.T[3 * t + k];
                nb[k] = v == e.b ? m : v;
                na[k] = v == e.a ? m : v;
            }
            for (int k = 0; k < 3; ++k) L.T[3 * t + k] = nb[k];
            L.unlink(e.b, t); L.vt[m].push_back(t);
            L.add_tri(na[0], na[1], na[2]);
            L.dirty[c] = 1;
        }
        L.dirty[e.a] = L.dirty[e.b] = 1;
        ++n;
    }
    return n;
}

// ---- collapse ----
static bool tri_ok_after(const Local& L, int t, int from, V3 to, float min_cos) {
    V3 q[3];
    for (int k = 0; k < 3; ++k) { int v = L.T[3 * t + k]; q[k] = v == from ? to : L.P[v]; }
    V3 n1 = cross(sub(q[1], q[0]), sub(q[2], q[0]));
    V3 n0 = L.tnormal(t);
    float l0 = len(n0), l1 = len(n1);
    if (l1 < 1e-12f) return false;
    if (l0 < 1e-12f) return true;
    return dot(n0, n1) > min_cos * l0 * l1;
}

static int collapse_pass(Local& L, const Params& p, int& refused) {
    struct E { float l2; int a, b; };
    std::vector<E> es;
    for (int t = 0; t < L.nt(); ++t) {
        if (!L.talive[t]) continue;
        for (int k = 0; k < 3; ++k) {
            int a = L.T[3 * t + k], b = L.T[3 * t + (k + 1) % 3];
            if (a > b && !(L.seam[a] && L.seam[b])) continue;
            if (L.pin[a] && L.pin[b]) continue;
            // ...and well under half the split bar: halving an edge must never leave pieces this collapses again
            // (at fine detail it did: a split, its two halves collapsed, split again, every round)
            float lim = std::min(p.collapse_lo * 0.5f * (L.ref[a] + L.ref[b]), p.collapse_cap * target(L, p, a, b));
            V3 d = sub(L.P[a], L.P[b]); float l2 = dot(d, d);
            if (l2 < lim * lim) es.push_back({l2, a, b});
        }
    }
    std::sort(es.begin(), es.end(), [](const E& x, const E& y) { return x.l2 < y.l2; });
    std::vector<int> ra, rb;
    int n = 0;
    for (const E& e0 : es) {
        int a = e0.a, b = e0.b;   // a goes, b stays
        if (!L.alive[a] || !L.alive[b]) continue;
        if (L.pin[a]) std::swap(a, b);
        if (L.pin[a]) continue;
        const bool on_seam = L.seam[a] && L.seam[b];
        if (L.seam[a] && !on_seam) {   // the seam vertex stays, on its line
            if (L.pin[b]) continue;
            std::swap(a, b);
        }
        int tt[2];
        const int nt2 = L.edge_tris(a, b, tt);
        if (nt2 != (on_seam ? 1 : 2)) continue;
        if (on_seam) tt[1] = tt[0];
        int c = L.other(tt[0], a, b), d = L.other(tt[1], a, b);
        if (c == d && !on_seam) continue;
        // link condition: a and b share exactly the two opposite vertices (one, along the seam)
        L.ring(a, ra); L.ring(b, rb);
        int common = 0;
        bool chord = false;
        for (int u : ra) {
            if (std::find(rb.begin(), rb.end(), u) != rb.end()) ++common;
            else if (u != b && L.joined_outside(u, b)) chord = true;
            else if (u != b && L.seam[u] && L.seam[b] && !on_seam) chord = true;   // two seam vertices joined through the inside: its mirror image would be the same edge
        }
        if (common != (on_seam ? 1 : 2) || chord) { ++refused; continue; }
        if (L.valence(c) <= 3 || L.valence(d) <= 3) { ++refused; continue; }
        if (on_seam ? int(L.vt[a].size()) + int(L.vt[b].size()) - 2 < 2
                    : int(ra.size()) + int(rb.size()) - 4 < 3) { ++refused; continue; }
        V3 to = L.pin[b] || (L.seam[b] && !on_seam) ? L.P[b] : mul(add(L.P[a], L.P[b]), 0.5f);
        // no folds, and no new edge past the split bar (or the next round splits it again)
        bool ok = true;
        // A crumpled pocket (surface pulled out, pushed back in) is folds all through, so the fold check would keep it,
        // knot and all. Over a whole area, an edge this short may go whatever it does to the triangles round it.
        const float speck = 0.2f * target(L, p, a, b);
        const bool tiny = p.even_all && e0.l2 < speck * speck;
        if (!tiny) for (int t : L.vt[a]) {
            if (t == tt[0] || t == tt[1]) continue;
            if (!tri_ok_after(L, t, a, to, 0.3f)) { ok = false; break; }
        }
        if (ok && !tiny && !L.pin[b] && !(L.seam[b] && !on_seam)) for (int t : L.vt[b]) {
            if (t == tt[0] || t == tt[1]) continue;
            if (!tri_ok_after(L, t, b, to, 0.3f)) { ok = false; break; }
        }
        if (ok) for (int u : ra) {
            if (u == b) continue;
            float lim = p.split_hi * target(L, p, b, u);
            V3 dd = sub(to, L.P[u]);
            if (dot(dd, dd) > lim * lim) { ok = false; break; }
        }
        if (!ok) { ++refused; continue; }
        // do it
        for (int ti = 0; ti < nt2; ++ti) {
            const int t = tt[ti];
            L.talive[t] = 0;
            for (int k = 0; k < 3; ++k) L.unlink(L.T[3 * t + k], t);
        }
        for (int t : L.vt[a]) {
            for (int k = 0; k < 3; ++k) if (L.T[3 * t + k] == a) L.T[3 * t + k] = b;
            L.vt[b].push_back(t);
        }
        L.vt[a].clear();
        L.alive[a] = 0;
        L.P[b] = to;
        L.ref[b] = 0.5f * (L.ref[a] + L.ref[b]);
        L.dirty[b] = L.dirty[c] = L.dirty[d] = 1;
        for (int u : ra) L.dirty[u] = 1;
        ++n;
    }
    return n;
}

// ---- flip ----
static int flip_pass(Local& L) {
    int n = 0;
    std::vector<int> rc;
    for (int t = 0; t < L.nt(); ++t) {
        if (!L.talive[t]) continue;
        for (int k = 0; k < 3; ++k) {
            if (!L.talive[t]) break;
            int a = L.T[3 * t + k], b = L.T[3 * t + (k + 1) % 3];
            if (a > b) continue;
            if (!L.dirty[a] && !L.dirty[b]) continue;
            int tt[2];
            if (L.edge_tris(a, b, tt) != 2) continue;
            // t1 runs a->b, t2 b->a
            int t1 = tt[0], t2 = tt[1];
            if (L.dir(t1, a, b) < 0) std::swap(t1, t2);
            if (L.dir(t1, a, b) < 0 || L.dir(t2, b, a) < 0) continue;
            int c = L.other(t1, a, b), d = L.other(t2, a, b);
            if (c == d) continue;
            if ((L.full[a] && L.full[b]) || (L.full[c] && L.full[d])) continue;
            int va = L.valence(a), vb = L.valence(b), vc = L.valence(c), vd = L.valence(d);
            const int sa = L.seam[a] ? 2 : 1, sb = L.seam[b] ? 2 : 1, sc = L.seam[c] ? 2 : 1, sd = L.seam[d] ? 2 : 1;
            if (va - sa < 3 || vb - sb < 3) continue;
            if (L.seam[c] && L.seam[d]) continue;   // a chord between two seam vertices (collapse_pass)
            if (L.joined_outside(c, d)) continue;
            auto dev = [](int v) { return std::abs(v - 6); };
            int before = dev(va) + dev(vb) + dev(vc) + dev(vd);
            int after = dev(va - sa) + dev(vb - sb) + dev(vc + sc) + dev(vd + sd);
            if (after >= before) continue;
            // c-d must not be an edge already
            L.ring(c, rc);
            if (std::find(rc.begin(), rc.end(), d) != rc.end()) continue;
            // new triangles (a,d,c) and (b,c,d): no folds against the old pair, and not much worse in shape
            V3 n0 = add(L.tnormal(t1), L.tnormal(t2));
            V3 na = cross(sub(L.P[d], L.P[a]), sub(L.P[c], L.P[a]));
            V3 nb = cross(sub(L.P[c], L.P[b]), sub(L.P[d], L.P[b]));
            float l0 = len(n0), la = len(na), lb = len(nb);
            if (la < 1e-12f || lb < 1e-12f || l0 < 1e-12f) continue;
            if (dot(na, n0) < 0.5f * la * l0 || dot(nb, n0) < 0.5f * lb * l0) continue;
            // the old pair is near flat across a-b, or the flip would carve the surface: a crease edge stays
            V3 m1 = L.tnormal(t1), m2 = L.tnormal(t2);
            if (dot(m1, m2) < 0.85f * len(m1) * len(m2)) continue;
            L.T[3 * t1] = a; L.T[3 * t1 + 1] = d; L.T[3 * t1 + 2] = c;
            L.T[3 * t2] = b; L.T[3 * t2 + 1] = c; L.T[3 * t2 + 2] = d;
            L.unlink(b, t1); L.unlink(a, t2);
            L.vt[d].push_back(t1); L.vt[c].push_back(t2);
            L.dirty[a] = L.dirty[b] = L.dirty[c] = L.dirty[d] = 1;
            ++n;
        }
    }
    return n;
}

// ---- tangential relax + snap back ----
static void relax(Local& L, const RefSurface& R, const Params& p, int iters, double& ms_project) {
    std::vector<int> rr;
    std::vector<V3> np(L.P.size());
    std::vector<int> todo;
    for (int v = 0; v < L.nv(); ++v) if (L.alive[v] && !L.pin[v] && (L.dirty[v] || p.even_all)) todo.push_back(v);
    // and one ring round them, so the change fades out instead of stopping at a line
    {
        std::vector<uint8_t> in(L.nv(), 0);
        for (int v : todo) in[v] = 1;
        size_t n0 = todo.size();
        for (size_t i = 0; i < n0; ++i) {
            L.ring(todo[i], rr);
            for (int u : rr) if (!in[u] && !L.pin[u] && L.alive[u]) { in[u] = 1; todo.push_back(u); }
        }
    }
    for (int it = 0; it < iters; ++it) {
        for (int v : todo) {
            L.ring(v, rr);
            if (rr.size() < 3) { np[v] = L.P[v]; continue; }
            V3 c{0, 0, 0}, n{0, 0, 0};
            float wsum = 0;
            for (int t : L.vt[v]) {
                V3 tn = L.tnormal(t);
                n = add(n, tn);
                // area-weighted centroid of the fan: big triangles pull, slivers don't
                float a = len(tn);
                V3 tc = mul(add(add(L.P[L.T[3 * t]], L.P[L.T[3 * t + 1]]), L.P[L.T[3 * t + 2]]), 1.0f / 3.0f);
                c = add(c, mul(tc, a)); wsum += a;
            }
            if (wsum <= 0) { np[v] = L.P[v]; continue; }
            c = mul(c, 1.0f / wsum);
            if (L.seam[v]) { c.x = 0; n.x = 0; }   // the whole fan is this half and its reflection
            float nl = len(n);
            V3 d = sub(c, L.P[v]);
            if (nl > 0) { n = mul(n, 1.0f / nl); d = sub(d, mul(n, dot(d, n))); }
            np[v] = add(L.P[v], mul(d, 0.5f));
            // an inside vertex of a half stays clear of the seam, or it would sit on its own reflection
            if (p.half && !L.seam[v] && np[v].x < 0.1f * L.ref[v]) np[v] = L.P[v];
        }
        for (int v : todo) L.P[v] = np[v];
        if (p.project && it == iters - 1) {
            auto t0 = Clock::now();
            for (int v : todo) {
                V3 q; float w[3];
                int home = L.home[v];
                R.walk(L.P[v], home, q, w);
                L.dirty[v] = 0;
                if (L.seam[v]) q.x = 0;
                else if (p.half && q.x < 0.1f * L.ref[v]) continue;
                // Snapping onto a faceted surface can pile neighbours onto one corner or crease line of it: only
                // take the snap if no triangle round v flips or collapses to a sliver
                bool ok = true;
                for (int t : L.vt[v]) {
                    V3 c[3];
                    for (int k = 0; k < 3; ++k) { int u = L.T[3 * t + k]; c[k] = u == v ? q : L.P[u]; }
                    V3 n1 = cross(sub(c[1], c[0]), sub(c[2], c[0]));
                    V3 n0 = L.tnormal(t);
                    float l0 = len(n0), l1 = len(n1);
                    float e2 = std::max({dot(sub(c[1], c[0]), sub(c[1], c[0])), dot(sub(c[2], c[1]), sub(c[2], c[1])),
                                         dot(sub(c[0], c[2]), sub(c[0], c[2]))});
                    if (l1 < 0.05f * e2 || dot(n0, n1) < 0.2f * l0 * l1) { ok = false; break; }
                }
                if (ok) { L.P[v] = q; L.home[v] = home; }
            }
            ms_project += ms_since(t0);
        }
    }
}

}  // namespace

void measure_ref(const MeshView& m, std::vector<float>& ref) {
    ref.assign(m.vc, 0.0f);
    std::vector<uint16_t> cnt(m.vc, 0);
    for (uint32_t t = 0; t < m.tc; ++t) {
        const uint32_t* i = &m.idx[3 * size_t(t)];
        for (int k = 0; k < 3; ++k) {
            uint32_t a = i[k], b = i[(k + 1) % 3];
            float dx = m.x[a] - m.x[b], dy = m.y[a] - m.y[b], dz = m.z[a] - m.z[b];
            float l = std::sqrt(dx * dx + dy * dy + dz * dz);
            // each inside edge is met twice (once per triangle), which weights every vertex's edges alike
            ref[a] += l; ref[b] += l;
            if (cnt[a] < 65535) ++cnt[a];
            if (cnt[b] < 65535) ++cnt[b];
        }
    }
    for (uint32_t v = 0; v < m.vc; ++v) ref[v] = cnt[v] ? ref[v] / cnt[v] : 0.0f;
}

float measure_ref_at(const MeshView& m, uint32_t v) {
    float sum = 0.0f;
    int n = 0;
    for (uint32_t j = m.vt_off[v]; j < m.vt_off[v + 1]; ++j) {
        const uint32_t* i = &m.idx[3 * size_t(m.vt_list[j])];
        for (int k = 0; k < 3; ++k) {
            if (i[k] == v) continue;
            const float dx = m.x[i[k]] - m.x[v], dy = m.y[i[k]] - m.y[v], dz = m.z[i[k]] - m.z[v];
            sum += std::sqrt(dx * dx + dy * dy + dz * dz);
            ++n;
        }
    }
    return n ? sum / float(n) : 0.0f;
}

bool remesh_region(const MeshView& m, const std::vector<float>& ref, const std::vector<uint32_t>& touched,
                   const Params& p, Result& out, Stats& st) {
    auto t0 = Clock::now();
    out = Result{};
    st = Stats{};
    if (touched.empty() || m.tc == 0) return false;
    auto masked = [&](uint32_t v) { return m.mask && m.mask[v] >= 0.5f; };
    auto full = [&](uint32_t v) { return m.mask && m.mask[v] >= kFullMask; };
    // A stroke leaves out what is masked all through; an area (`only`) is whole unmasked triangles to begin with.
    auto left_out = [&](const uint32_t* c) {
        return p.only ? masked(c[0]) || masked(c[1]) || masked(c[2]) : full(c[0]) && full(c[1]) && full(c[2]);
    };

    // the stroke's triangles: any with a touched vertex, but for the masked ones
    std::vector<uint32_t> tris;
    {
        std::vector<uint8_t> seen;   // per triangle, only grown as far as needed
        std::unordered_map<uint32_t, uint8_t> seen_map;
        seen_map.reserve(touched.size() * 8);
        for (uint32_t v : touched) {
            if (v >= m.vc) continue;
            for (uint32_t k = m.vt_off[v]; k < m.vt_off[v + 1]; ++k) {
                uint32_t t = m.vt_list[k];
                if (!seen_map.emplace(t, 1).second) continue;
                const uint32_t* i = &m.idx[3 * size_t(t)];
                if (left_out(i)) continue;
                if (p.only && !(*p.only)[t]) continue;
                tris.push_back(t);
            }
        }
    }
    if (tris.empty()) return false;
    // ...grown by the triangles across any rim edge the stroke stretched past the split bar: a rim edge is never
    // split (its other side is outside), and the stroke's edge would keep a row of long thin teeth along it
    {
        std::unordered_map<uint32_t, uint8_t> in;
        in.reserve(tris.size() * 2);
        for (uint32_t t : tris) in.emplace(t, 1);
        const size_t n0 = tris.size();
        for (size_t i = 0; i < n0; ++i) {
            const uint32_t* c = &m.idx[3 * size_t(tris[i])];
            for (int k = 0; k < 3; ++k) {
                const uint32_t a = c[k], b = c[(k + 1) % 3];
                const float dx = m.x[a] - m.x[b], dy = m.y[a] - m.y[b], dz = m.z[a] - m.z[b];
                const float ra = a < ref.size() ? ref[a] : 0.0f, rb = b < ref.size() ? ref[b] : 0.0f;
                const float lim = p.split_hi * p.size * 0.5f * (ra + rb);
                if (dx * dx + dy * dy + dz * dz <= lim * lim) continue;
                for (uint32_t j = m.vt_off[a]; j < m.vt_off[a + 1]; ++j) {
                    const uint32_t t = m.vt_list[j];
                    const uint32_t* d = &m.idx[3 * size_t(t)];
                    if (d[0] != b && d[1] != b && d[2] != b) continue;
                    if (left_out(d)) continue;
                    if (p.only && !(*p.only)[t]) continue;
                    if (in.emplace(t, 1).second) tris.push_back(t);
                }
            }
        }
    }
    std::sort(tris.begin(), tris.end());

    Local L;
    std::unordered_map<uint32_t, int> lid;
    lid.reserve(tris.size() * 2);
    RefSurface R;
    R.P.reserve(tris.size() * 3); R.gid.reserve(tris.size() * 3);
    double ref_sum = 0; int ref_n = 0;
    for (uint32_t t : tris) {
        int lv[3];
        for (int k = 0; k < 3; ++k) {
            uint32_t g = m.idx[3 * size_t(t) + k];
            auto it = lid.find(g);
            if (it == lid.end()) {
                int v = L.add_vert({m.x[g], m.y[g], m.z[g]}, g < ref.size() && ref[g] > 0 ? ref[g] : 0.0f);
                L.gid[v] = g; L.dirty[v] = 0; L.full[v] = full(g);
                it = lid.emplace(g, v).first;
                if (L.ref[v] > 0) { ref_sum += L.ref[v]; ++ref_n; }
            }
            lv[k] = it->second;
            R.P.push_back({m.x[g], m.y[g], m.z[g]}); R.gid.push_back(g);
        }
        const int lt = L.add_tri(lv[0], lv[1], lv[2]);
        for (int k = 0; k < 3; ++k) L.home[lv[k]] = lt;   // the local triangles start as the sculpted surface's
    }
    // a vertex with no ref (shouldn't happen) takes the cut-out's mean
    const float ref_mean = ref_n ? float(ref_sum / ref_n) : 1.0f;
    for (float& r : L.ref) if (r <= 0) r = ref_mean;
    // the rim: vertices with triangles outside the cut-out. Pinned, and their outside triangles count toward valence.
    for (int v = 0; v < L.nv(); ++v) {
        uint32_t g = L.gid[v];
        int all = int(m.vt_off[g + 1] - m.vt_off[g]);
        if (p.half && L.P[v].x == 0) L.seam[v] = 1;
        L.ext[v] = all - int(L.vt[v].size()) * (L.seam[v] ? 2 : 1);
        if (L.ext[v] > 0 || masked(g)) { L.pin[v] = 1; ++st.pinned; }
    }
    for (int v = 0; v < L.nv(); ++v) {
        if (L.ext[v] <= 0) continue;
        const uint32_t g = L.gid[v];
        for (uint32_t j = m.vt_off[g]; j < m.vt_off[g + 1]; ++j) {
            const uint32_t t = m.vt_list[j];
            if (std::binary_search(tris.begin(), tris.end(), t)) continue;
            for (int k = 0; k < 3; ++k) {
                const auto it = lid.find(m.idx[3 * size_t(t) + k]);
                if (it != lid.end() && it->second > v && L.pin[it->second]) L.outer.insert(Local::pair(v, it->second));
            }
        }
    }
    st.region_tris = int(tris.size()); st.region_verts = L.nv();
    const int nv0 = L.nv();
    R.build();
    // an open mesh's own border: nothing lies across it to hold it, and sliding would draw it inward
    for (int t = 0; t < L.nt(); ++t)
        for (int k = 0; k < 3; ++k) {
            const int a = L.T[3 * t + k], b = L.T[3 * t + (k + 1) % 3];
            if (R.nbr[3 * size_t(t) + k] >= 0 || (L.seam[a] && L.seam[b])) continue;
            for (int v : {a, b}) if (!L.pin[v]) { L.pin[v] = 1; ++st.pinned; }
        }
    st.ms_cut = ms_since(t0);

    auto t1 = Clock::now();
    int budget = p.max_new;
    for (int r = 0; r < p.rounds; ++r) {
        int s = 0;
        for (int pass = 0; pass < 8; ++pass) {   // a stroke can stretch an edge many times over: keep halving
            int k = split_pass(L, p, budget - (L.nv() - nv0));
            s += k;
            if (!k) break;
            if (L.nv() - nv0 >= budget) { st.capped = true; break; }
        }
        int c = collapse_pass(L, p, st.refused_collapse);
        int f = flip_pass(L);
        st.splits += s; st.collapses += c; st.flips += f;
        relax(L, R, p, p.relax_iters, st.ms_project);
        if (p.progress) p.progress->store(float(r + 1) / float(p.rounds));
        if (!s && !c && !f && r > 0) break;
        // a whole area never quite settles: past a few hundred changes in a hundred thousand it only trades places
        if (p.even_all && r >= 4 && s + c + f < std::max(8, st.region_tris / 500)) break;
        if (st.capped) break;
    }
    if (!st.splits && !st.collapses) { st.ms_remesh = ms_since(t1); st.ms = ms_since(t0); return false; }
    // let the change settle: a last flip + relax over everything the rounds touched
    st.flips += flip_pass(L);
    relax(L, R, p, p.relax_iters, st.ms_project);
    st.ms_remesh = ms_since(t1);

    // ---- the diff ----
    out.removed_slots = tris;
    std::vector<uint32_t> g_of(L.nv(), UINT32_MAX);
    uint32_t next = m.vc;
    for (int v = 0; v < L.nv(); ++v) {
        if (L.gid[v] != UINT32_MAX) {
            g_of[v] = L.gid[v];
            if (!L.alive[v]) { out.gone.push_back(L.gid[v]); continue; }
            const uint32_t g = L.gid[v];
            if (L.P[v].x != m.x[g] || L.P[v].y != m.y[g] || L.P[v].z != m.z[g]) {
                out.moved.push_back(g);
                out.moved_pos.insert(out.moved_pos.end(), {L.P[v].x, L.P[v].y, L.P[v].z});
            }
            continue;
        }
        if (!L.alive[v]) continue;
        g_of[v] = next++;
        out.add_pos.insert(out.add_pos.end(), {L.P[v].x, L.P[v].y, L.P[v].z});
        out.add_ref.push_back(L.ref[v]);
        // where it sits on the old surface: colour / mask / density come from there
        V3 q; float w[3] = {1, 0, 0};
        int tri = L.home[v];
        R.walk(L.P[v], tri, q, w);
        for (int k = 0; k < 3; ++k) { out.add_src.push_back(R.gid[3 * size_t(tri) + k]); out.add_bary.push_back(w[k]); }
    }
    for (int t = 0; t < L.nt(); ++t) {
        if (!L.talive[t]) continue;
        for (int k = 0; k < 3; ++k) out.tris.push_back(g_of[L.T[3 * t + k]]);
    }
    st.tris_out = int(out.tris.size() / 3);
    st.verts_added = int(out.add_pos.size() / 3);
    st.verts_gone = int(out.gone.size());
    st.ms = ms_since(t0);
    return true;
}

void take_spare(const MeshView& m, Result& r, std::vector<uint32_t>& spare) {
    const size_t na = r.add_pos.size() / 3;
    r.add_id.resize(na);
    size_t own = 0;
    uint32_t end = m.vc;
    for (size_t i = 0; i < na; ++i) {
        uint32_t id = UINT32_MAX;
        if (own < r.gone.size()) id = r.gone[own++];
        while (id == UINT32_MAX && !spare.empty()) {
            const uint32_t v = spare.back();
            spare.pop_back();
            if (v < m.vc && m.vt_off[v] == m.vt_off[v + 1]) id = v;
        }
        r.add_id[i] = id != UINT32_MAX ? id : end++;
    }
    for (uint32_t& v : r.tris) if (v >= m.vc) v = r.add_id[v - m.vc];
    spare.insert(spare.end(), r.gone.begin() + std::ptrdiff_t(own), r.gone.end());
    r.gone.erase(r.gone.begin(), r.gone.begin() + std::ptrdiff_t(own));
}

bool remesh_area(const MeshView& m, const std::vector<uint8_t>& area, const std::vector<float>& size, float detail,
                 bool mirror, std::atomic<float>* progress, Result& out, AreaStats& as) {
    out = Result{};
    as = AreaStats{};
    auto edge = [&](uint32_t a, uint32_t b) {
        const float dx = m.x[a] - m.x[b], dy = m.y[a] - m.y[b], dz = m.z[a] - m.z[b];
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    };
    // A triangle in even ones: itself, or when it's clearly stretched, as many as its width gives (a pull keeps the
    // size across it).
    struct Even { double area, n; };
    auto even = [&](const uint32_t* c) {
        const float e0 = edge(c[0], c[1]), e1 = edge(c[1], c[2]), e2 = edge(c[2], c[0]);
        const double hs = 0.5 * (double(e0) + e1 + e2);
        const double ar = std::sqrt(std::max(0.0, hs * (hs - e0) * (hs - e1) * (hs - e2)));
        const double wd = 2.0 * ar / std::max(1e-20, double(std::max(e0, std::max(e1, e2)))) / 0.8660254;   // as an edge length
        return Even{ar, wd > 0 && ar > 4.0 * 0.4330127 * wd * wd ? ar / (0.4330127 * wd * wd) : 1.0};
    };
    // ---- pieces: connected areas, each with its own edge length ----
    std::vector<uint32_t> par(m.vc);
    for (uint32_t v = 0; v < m.vc; ++v) par[v] = v;
    auto find = [&](uint32_t v) { while (par[v] != v) { par[v] = par[par[v]]; v = par[v]; } return v; };
    std::vector<uint8_t> in_v(m.vc, 0);
    std::vector<uint32_t> tris;
    for (uint32_t t = 0; t < m.tc; ++t) {
        if (!area[t]) continue;
        tris.push_back(t);
        const uint32_t* c = &m.idx[3 * size_t(t)];
        for (int k = 0; k < 3; ++k) {
            in_v[c[k]] = 1;
            const uint32_t a = find(c[k]), b = find(c[(k + 1) % 3]);
            if (a != b) par[b] = a;
        }
    }
    if (tris.empty()) return false;
    std::vector<int32_t> piece(m.vc, -1);
    struct Piece { double rim = 0, area = 0, tris = 0; int nrim = 0; std::vector<float> own; float L = 0; };
    std::vector<Piece> ps;
    std::vector<uint8_t> rim_v(m.vc, 0);
    for (uint32_t t : tris) {
        const uint32_t* c = &m.idx[3 * size_t(t)];
        const uint32_t r = find(c[0]);
        if (piece[r] < 0) { piece[r] = int32_t(ps.size()); ps.emplace_back(); }
        Piece& p = ps[size_t(piece[r])];
        const Even ev = even(c);   // how many even triangles this one asks for
        p.area += ev.area;
        p.tris += ev.n;
        for (int k = 0; k < 3; ++k) {
            const uint32_t a = c[k], b = c[(k + 1) % 3];
            const float l = edge(a, b);
            p.own.push_back(l);
            for (uint32_t j = m.vt_off[a]; j < m.vt_off[a + 1]; ++j) {   // the triangle across, if it stays
                const uint32_t u = m.vt_list[j];
                if (area[u]) continue;
                const uint32_t* d = &m.idx[3 * size_t(u)];
                if (d[0] == b || d[1] == b || d[2] == b) { p.rim += l; ++p.nrim; rim_v[a] = rim_v[b] = 1; break; }
            }
        }
    }
    as.pieces = int(ps.size());
    const float fine = 1.0f / std::sqrt(std::max(0.01f, detail));
    // The mesh's typical edge: half its surface is on finer triangles, half on coarser. By surface, not by count, so a
    // small patch gone very dense doesn't drag it down.
    float typical = 0.0f;
    {
        std::vector<std::pair<float, float>> le(m.tc);   // edge length as an even triangle, area
        double all = 0;
        for (uint32_t t = 0; t < m.tc; ++t) {
            const Even ev = even(&m.idx[3 * size_t(t)]);
            le[t] = {float(std::sqrt(ev.area / (0.4330127 * ev.n))), float(ev.area)};
            all += ev.area;
        }
        std::sort(le.begin(), le.end());
        double sum = 0;
        for (const auto& x : le) if ((sum += x.second) >= 0.5 * all) { typical = x.first; break; }
    }
    as.typical = typical;
    as.edge_min = 1e30f;
    for (Piece& p : ps) {
        std::nth_element(p.own.begin(), p.own.begin() + p.own.size() / 2, p.own.end());
        p.L = p.own[p.own.size() / 2];
        // Finer than that where the area is stretched, but no finer than the mask edge: its own density otherwise (a
        // coarse body masked at a dense neck stays coarse and only grades into it).
        if (p.nrim) p.L = std::min(p.L, std::max(float(p.rim / p.nrim), float(std::sqrt(p.area / (0.4330127 * std::max(1.0, p.tris))))));
        // Over twice as dense as the mesh typically is: it gets the typical size. A patch that strokes made very dense
        // asked for its own density back, so remeshing it could only add to it. Milder differences are kept.
        if (p.L < 0.7f * typical) p.L = typical;
        p.L *= fine;
        as.edge_min = std::min(as.edge_min, p.L); as.edge_max = std::max(as.edge_max, p.L);
        std::vector<float>().swap(p.own);
    }
    // ---- each vertex's edge length: its piece's, the rim's own along the rim, no neighbour over 1.3x another ----
    std::vector<float> ref(m.vc, 0.0f), own;
    measure_ref(m, own);
    for (uint32_t v = 0; v < m.vc; ++v) {
        if (!in_v[v]) continue;
        ref[v] = rim_v[v] ? own[v] : ps[size_t(piece[find(v)])].L * (v < size.size() ? size[v] : 1.0f);
        if (!(ref[v] > 0)) ref[v] = ps[size_t(piece[find(v)])].L;
    }
    for (int sweep = 0; sweep < 64; ++sweep) {
        bool changed = false;
        for (uint32_t t : tris) for (int k = 0; k < 3; ++k) {
            float& a = ref[m.idx[3 * size_t(t) + k]]; float& b = ref[m.idx[3 * size_t(t) + (k + 1) % 3]];
            if (a > 1.3f * b)      { a = 1.3f * b; changed = true; }
            else if (b > 1.3f * a) { b = 1.3f * a; changed = true; }
        }
        if (!changed) break;
    }
    // ---- twins: every vertex's reflection, then every triangle's ----
    std::vector<uint32_t> twin_v, twin_t;
    std::vector<float> sx;   // x with the seam exactly on 0
    std::vector<uint8_t> half;
    if (mirror) {
        const float cell = as.edge_min, tol = 0.1f * as.edge_min;   // a tenth of an edge: below what the mesh can show
        auto key = [&](float x, float y, float z, int dx, int dy, int dz) {
            const int64_t X = int64_t(std::floor(x / cell)) + dx, Y = int64_t(std::floor(y / cell)) + dy, Z = int64_t(std::floor(z / cell)) + dz;
            return uint64_t(X * 73856093) ^ uint64_t(Y * 19349663) ^ uint64_t(Z * 83492791);
        };
        std::vector<std::pair<uint64_t, uint32_t>> grid;
        for (uint32_t v = 0; v < m.vc; ++v) if (in_v[v]) grid.push_back({key(m.x[v], m.y[v], m.z[v], 0, 0, 0), v});
        std::sort(grid.begin(), grid.end());
        twin_v.assign(m.vc, UINT32_MAX);
        bool ok = true;
        for (uint32_t v = 0; v < m.vc && ok; ++v) {
            if (!in_v[v]) continue;
            if (std::fabs(m.x[v]) <= 1e-3f * cell) { twin_v[v] = v; continue; }
            float best = tol * tol;
            for (int n = 0; n < 27; ++n) {
                const uint64_t h = key(-m.x[v], m.y[v], m.z[v], n % 3 - 1, (n / 3) % 3 - 1, n / 9 - 1);
                for (auto it = std::lower_bound(grid.begin(), grid.end(), std::make_pair(h, 0u)); it != grid.end() && it->first == h; ++it) {
                    const uint32_t u = it->second;
                    const float dx = m.x[u] + m.x[v], dy = m.y[u] - m.y[v], dz = m.z[u] - m.z[v];
                    const float d2 = dx * dx + dy * dy + dz * dz;
                    if (d2 <= best && u != v) { best = d2; twin_v[v] = u; }
                }
            }
            ok = twin_v[v] != UINT32_MAX;
        }
        for (uint32_t v = 0; v < m.vc && ok; ++v) if (in_v[v] && twin_v[twin_v[v]] != v) ok = false;
        if (ok) {
            twin_t.assign(m.tc, UINT32_MAX); half.assign(m.tc, 0);
            for (uint32_t t : tris) {
                const uint32_t* c = &m.idx[3 * size_t(t)];
                const uint32_t w[3] = {twin_v[c[0]], twin_v[c[1]], twin_v[c[2]]};
                int side = 0;
                for (int k = 0; k < 3; ++k) if (w[k] != c[k]) {
                    const int s = m.x[c[k]] > 0 ? 1 : -1;
                    if (side && s != side) ok = false;   // it crosses the plane: no clean half
                    side = s;
                }
                for (uint32_t j = m.vt_off[w[0]]; j < m.vt_off[w[0] + 1]; ++j) {
                    const uint32_t u = m.vt_list[j];
                    const uint32_t* d = &m.idx[3 * size_t(u)];
                    int hit = 0;
                    for (int k = 0; k < 3; ++k) hit += d[k] == w[0] || d[k] == w[1] || d[k] == w[2];
                    if (hit == 3 && area[u] && u != t) { twin_t[t] = u; break; }
                }
                if (!side || twin_t[t] == UINT32_MAX) ok = false;
                if (!ok) break;
                half[t] = side > 0;
            }
        }
        as.mirrored = ok;
        if (ok) {
            sx.assign(m.x, m.x + m.vc);
            for (uint32_t v = 0; v < m.vc; ++v) if (in_v[v] && twin_v[v] == v) sx[v] = 0;
        }
    }
    // ---- remesh ----
    Params p;
    p.rounds = 12; p.relax_iters = 3; p.max_new = 8000000;
    p.collapse_lo = 1.0f; p.collapse_cap = 0.8f; p.even_all = true;
    p.progress = progress;
    MeshView mv = m;
    p.only = as.mirrored ? &half : &area;
    if (as.mirrored) { p.half = true; mv.x = sx.data(); }
    std::vector<uint32_t> touched;
    for (uint32_t v = 0; v < m.vc; ++v) if (in_v[v]) touched.push_back(v);
    if (!remesh_region(mv, ref, touched, p, out, as.st)) return false;
    if (!as.mirrored) return true;
    // ---- the other half: every new vertex, moved vertex and triangle reflected ----
    {
        const size_t na = out.add_pos.size() / 3, nm = out.moved.size(), ng = out.gone.size(), nt = out.tris.size() / 3, ns = out.removed_slots.size();
        for (size_t i = 0; i < ns; ++i) out.removed_slots.push_back(twin_t[out.removed_slots[i]]);
        std::sort(out.removed_slots.begin(), out.removed_slots.end());
        std::vector<uint32_t> tw(na);
        uint32_t next = m.vc + uint32_t(na);
        for (size_t i = 0; i < na; ++i) {
            if (out.add_pos[3 * i] == 0) { tw[i] = m.vc + uint32_t(i); continue; }   // on the seam: its own twin
            tw[i] = next++;
            out.add_pos.insert(out.add_pos.end(), {-out.add_pos[3 * i], out.add_pos[3 * i + 1], out.add_pos[3 * i + 2]});
            for (int k = 0; k < 3; ++k) { out.add_src.push_back(twin_v[out.add_src[3 * i + k]]); out.add_bary.push_back(float(out.add_bary[3 * i + k])); }
            out.add_ref.push_back(float(out.add_ref[i]));
        }
        for (size_t i = 0; i < nm; ++i) {
            const uint32_t v = out.moved[i], w = twin_v[v];
            if (w == v) continue;
            out.moved.push_back(w);
            out.moved_pos.insert(out.moved_pos.end(), {-out.moved_pos[3 * i], out.moved_pos[3 * i + 1], out.moved_pos[3 * i + 2]});
        }
        for (size_t i = 0; i < ng; ++i) if (twin_v[out.gone[i]] != out.gone[i]) out.gone.push_back(twin_v[out.gone[i]]);
        auto refl = [&](uint32_t v) { return v < m.vc ? twin_v[v] : tw[v - m.vc]; };
        for (size_t t = 0; t < nt; ++t) {   // the winding turns with the reflection
            const uint32_t a = refl(out.tris[3 * t]), b = refl(out.tris[3 * t + 1]), c = refl(out.tris[3 * t + 2]);
            out.tris.insert(out.tris.end(), {a, c, b});
        }
        as.st.tris_out = int(out.tris.size() / 3); as.st.verts_added = int(out.add_pos.size() / 3); as.st.verts_gone = int(out.gone.size());
        as.st.region_tris *= 2;
    }
    return true;
}

}  // namespace tri_dyntopo
