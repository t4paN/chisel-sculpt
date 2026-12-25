#include "quad_dyntopo.h"

#ifndef QDT_STANDALONE
#include "mesh.h"
#endif
#if !defined(QDT_STANDALONE) || defined(QDT_LOCAL_LAY)
#include "patch_layout.h"
#endif

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <atomic>
#include <thread>
#include <functional>
#include <cmath>
#include <cstdio>
#include <map>
#include <queue>
#include <unordered_map>
#include <unordered_set>

namespace quad_dyntopo {

namespace {

struct V3 { float x, y, z; };
inline V3 P(const Mesh& m, int v) { return { m.V[3 * v], m.V[3 * v + 1], m.V[3 * v + 2] }; }
inline V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline V3 operator*(V3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
inline float len(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 unit(V3 a) { float l = len(a); return l > 1e-30f ? a * (1.0f / l) : V3{ 0, 0, 0 }; }

// Slots of the four corners, in order.
inline void cpos(const Face& f, int c[4]) {
    int k = 0;
    for (int i = 0; i < f.n; ++i) if (f.cm >> i & 1) c[k++] = i;
}
inline int corner(const Face& f, int k) {
    if (f.n == 4) return f.v[k & 3];
    int c[4]; cpos(f, c); return f.v[c[k & 3]];
}
// Side k (corner k -> corner k+1) carries a midpoint?
inline bool split(const Face& f, int k) {
    int c[4]; cpos(f, c);
    return (c[(k + 1) & 3] - c[k & 3] + f.n) % f.n == 2;
}
inline int nsplit(const Face& f) { return f.n - 4; }
inline bool opposite_pair(const Face& f) { return (split(f, 0) && split(f, 2)) || (split(f, 1) && split(f, 3)); }

V3 face_cross(const Mesh& m, const Face& f) {
    return cross(P(m, corner(f, 2)) - P(m, corner(f, 0)), P(m, corner(f, 3)) - P(m, corner(f, 1)));
}

V3 vnormal(const Mesh& m, int v) {
    V3 n{ 0, 0, 0 };
    for (int f : m.vf[v]) n = n + face_cross(m, m.F[f]);
    return unit(n);
}

// Edge midpoint bent onto the surface the end normals describe (a circle through both ends, to second order).
V3 curved_mid(const Mesh& m, int a, int b) {
    V3 pa = P(m, a), pb = P(m, b), na = vnormal(m, a), nb = vnormal(m, b);
    V3 d = pb - pa;
    float s = (dot(d, nb) - dot(d, na)) * 0.125f;
    return (pa + pb) * 0.5f + unit(na + nb) * s;
}

inline float side_len(const Mesh& m, const Face& f, int k) { return len(P(m, corner(f, k + 1)) - P(m, corner(f, k))); }
// the same, read where the session judges from (see Session::judge)
// A face is judged on those positions only if they cover all of it: a fresh piece mixes old corners with new ones,
// and half one picture, half the other, its size is nonsense (it over-cut 4x in the fin test).
inline bool judged(const Session& s, const Face& f) {
    if (!s.judge) return false;
    for (int i = 0; i < f.n; ++i) if (size_t(f.v[i]) * 3 + 2 >= s.judge->size()) return false;
    return true;
}
inline V3 JP(const Mesh& m, const Session& s, bool j, int v) {
    if (j) { const float* p = &(*s.judge)[size_t(v) * 3]; return V3{ p[0], p[1], p[2] }; }
    return P(m, v);
}
inline float side_len_j(const Mesh& m, const Session& s, const Face& f, int k) {
    const bool j = judged(s, f);
    return len(JP(m, s, j, corner(f, k + 1)) - JP(m, s, j, corner(f, k)));
}
inline float area_j(const Mesh& m, const Session& s, const Face& f) {
    const bool j = judged(s, f);
    V3 r{ 0, 0, 0 };
    for (int i = 0; i < f.n; ++i) r = r + cross(JP(m, s, j, f.v[i]), JP(m, s, j, f.v[(i + 1) % f.n]));
    return 0.5f * len(r);
}

// The face across boundary edge a->b of face fi (it runs b->a there), and the slot of b in it.
int across(const Mesh& m, int fi, int a, int b, int& slot_b) {
    for (int g : m.vf[a]) {
        if (g == fi) continue;
        const Face& G = m.F[g];
        for (int i = 0; i < G.n; ++i)
            if (G.v[i] == b && G.v[(i + 1) % G.n] == a) { slot_b = i; return g; }
    }
    return -1;
}

void insert_after(Face& f, int slot, int v) {
    for (int i = f.n; i > slot + 1; --i) f.v[i] = f.v[i - 1];
    f.v[slot + 1] = v;
    uint8_t lo = f.cm & uint8_t((1u << (slot + 1)) - 1), hi = f.cm & uint8_t(~((1u << (slot + 1)) - 1));
    f.cm = uint8_t(lo | (hi << 1));
    ++f.n;
}

int add_vert(Mesh& m, V3 v, int p0, int p1, int p2 = -1, int p3 = -1) {
    m.V.push_back(v.x); m.V.push_back(v.y); m.V.push_back(v.z);
    m.vf.emplace_back();
    m.par.insert(m.par.end(), { p0, p1, p2, p3 });
    m.parw.insert(m.parw.end(), { 0.0f, 0.0f, 0.0f, 0.0f });
    return m.nv() - 1;
}

// Put a midpoint on side k of face fi and on the same side of its neighbour. -1 if refused: open edge, or the
// neighbour's side is already split there (the edge is half of its side: a finer level next to a waiting face).
int split_side(Mesh& m, Session& s, int fi, int k, Stats& st) {
    Face& f = m.F[fi];
    if (split(f, k)) return 0;
    int c[4]; cpos(f, c);
    int a = f.v[c[k & 3]], b = f.v[c[(k + 1) & 3]];
    int sb;
    int g = across(m, fi, a, b, sb);
    if (g < 0) { ++st.refused; return -1; }
    Face& G = m.F[g];
    int sa = (sb + 1) % G.n;
    if (!(G.cm >> sb & 1) || !(G.cm >> sa & 1)) { ++st.refused; return -1; }
    int mv = add_vert(m, curved_mid(m, a, b), a, b);
    insert_after(m.F[fi], c[k & 3], mv);
    insert_after(m.F[g], sb, mv);
    m.vf[mv] = { fi, g };
    s.waiting.insert(fi); s.waiting.insert(g);
    ++st.splits;
    return mv;
}

// Fill a face with an even split count by quads. Pieces keep the face's ref; the first takes its slot.
void fill(Mesh& m, Session& s, int fi, Stats& st) {
    Face f = m.F[fi];
    int n = nsplit(f);
    if (n == 0 || (n & 1)) return;
    int c[4], cv[4], mv[4];
    cpos(f, c);
    for (int k = 0; k < 4; ++k) {
        cv[k] = f.v[c[k]];
        mv[k] = split(f, k) ? f.v[(c[k] + 1) % f.n] : -1;
    }
    auto centre = [&]() {
        // 2 x mean of the (bent) side midpoints - mean of the corners: the face's middle, bulged with the surface
        V3 sm{ 0, 0, 0 }, sc{ 0, 0, 0 };
        for (int k = 0; k < 4; ++k) {
            sm = sm + (mv[k] >= 0 ? P(m, mv[k]) : curved_mid(m, cv[k], cv[(k + 1) & 3]));
            sc = sc + P(m, cv[k]);
        }
        return sm * 0.5f - sc * 0.25f;
    };
    for (int i = 0; i < f.n; ++i) {
        auto& l = m.vf[f.v[i]];
        l.erase(std::remove(l.begin(), l.end(), fi), l.end());
    }
    bool first = true;
    auto emit = [&](int a, int b, int cc, int d) {
        Face q;
        q.v[0] = a; q.v[1] = b; q.v[2] = cc; q.v[3] = d; q.n = 4; q.cm = 0xF; q.ref = f.ref;
        q.a0 = f.a0 / float(n == 4 ? 4 : opposite_pair(f) ? 2 : 3);
        int id;
        if (first) { id = fi; m.F[fi] = q; first = false; }
        else { id = m.nf(); m.F.push_back(q); }
        for (int v : { a, b, cc, d }) m.vf[v].push_back(id);
        s.made.insert(id);
    };
    if (n == 4) {
        int X = add_vert(m, centre(), cv[0], cv[1], cv[2], cv[3]);
        emit(cv[0], mv[0], X, mv[3]);
        emit(mv[0], cv[1], mv[1], X);
        emit(X, mv[1], cv[2], mv[2]);
        emit(mv[3], X, mv[2], cv[3]);
    } else if (opposite_pair(f)) {
        int k = mv[0] >= 0 ? 0 : 1;
        emit(cv[k], mv[k], mv[(k + 2) & 3], cv[(k + 3) & 3]);
        emit(mv[k], cv[(k + 1) & 3], cv[(k + 2) & 3], mv[(k + 2) & 3]);
    } else {
        int k = 0;
        while (!(mv[k] >= 0 && mv[(k + 3) & 3] >= 0)) ++k;   // the splits on sides k and k+3 meet at corner k
        int a = cv[k], b = cv[(k + 1) & 3], cc = cv[(k + 2) & 3], d = cv[(k + 3) & 3];
        int C = add_vert(m, centre(), cv[0], cv[1], cv[2], cv[3]);
        emit(a, mv[k], C, mv[(k + 3) & 3]);
        emit(mv[k], b, cc, C);
        emit(C, cc, d, mv[(k + 3) & 3]);
        ++st.turns;
    }
    s.waiting.erase(fi);
}

// Tangential relax of the corners of `faces` whose every face the stroke made (the rest holds the old mesh).
void relax(Mesh& m, const Session& s, const std::vector<int>& verts, int rounds, bool ring) {
    (void)s;
    // the new quads' corners plus one ring of old ones (all tangential, so the sculpted shape stays put): the old
    // corner a turn's valence 5 sits on has to move too or the turn comes out a kite. Never on a waiting face.
    std::vector<int> movers;
    {
        std::unordered_set<int> seen;
        auto ok = [&](int v) {
            if (m.vf[v].empty()) return false;
            for (int f : m.vf[v]) if (m.F[f].n != 4) return false;
            return true;
        };
        for (int v : verts) {
            if (seen.insert(v).second && ok(v)) movers.push_back(v);
            if (!ring) continue;
            for (int f : m.vf[v]) for (int i = 0; i < m.F[f].n; ++i) {
                int u = m.F[f].v[i];
                if (seen.insert(u).second && ok(u)) movers.push_back(u);
            }
        }
    }
    std::vector<V3> next(movers.size());
    for (int r = 0; r < rounds; ++r) {
        for (size_t i = 0; i < movers.size(); ++i) {
            int v = movers[i];
            V3 pv = P(m, v), acc{ 0, 0, 0 };
            float ws = 0;
            for (int fi : m.vf[v]) {
                const Face& f = m.F[fi];
                V3 cen = (P(m, f.v[0]) + P(m, f.v[1]) + P(m, f.v[2]) + P(m, f.v[3])) * 0.25f;
                float w = len(face_cross(m, f)) + 1e-12f;
                acc = acc + cen * w; ws += w;
            }
            V3 d = acc * (1.0f / ws) - pv, n = vnormal(m, v);
            next[i] = pv + (d - n * dot(d, n)) * 0.5f;
        }
        for (size_t i = 0; i < movers.size(); ++i) {
            int v = movers[i];
            m.V[3 * v] = next[i].x; m.V[3 * v + 1] = next[i].y; m.V[3 * v + 2] = next[i].z;
        }
    }
}

// Turn the edge two quads share to the other diagonal of their hexagon when that brings the four corners it touches
// closer to valence 4 (the quad twin of flipping triangles toward valence 6). Both new quads must stay convex
// against the old surface. Returns rotations made.
int rotate_edges(Mesh& m, const std::vector<int>& faces) {
    auto val = [&](int v) { return int(m.vf[v].size()); };
    auto convex = [&](const int q[4], V3 n) {
        for (int i = 0; i < 4; ++i) {
            V3 a = P(m, q[i]), b = P(m, q[(i + 1) & 3]), c = P(m, q[(i + 3) & 3]);
            if (dot(cross(b - a, c - a), n) <= 0) return false;
        }
        return true;
    };
    int done = 0;
    for (int f1 : faces) {
        if (f1 >= m.nf() || m.F[f1].n != 4) continue;
        for (int k = 0; k < 4; ++k) {
            Face& A = m.F[f1];
            if (A.n != 4) break;
            int a = A.v[k], b = A.v[(k + 1) & 3];
            int sb, f2 = across(m, f1, a, b, sb);
            if (f2 < 0 || m.F[f2].n != 4) continue;
            Face& B = m.F[f2];
            // hexagon b, x1, x2, a, y1, y2 (the shared edge is H0-H3)
            int H[6] = { b, A.v[(k + 2) & 3], A.v[(k + 3) & 3], a, B.v[(sb + 2) & 3], B.v[(sb + 3) & 3] };
            bool dup = false;
            for (int i = 0; i < 6; ++i) for (int j = i + 1; j < 6; ++j) dup |= H[i] == H[j];
            if (dup) continue;
            V3 n = unit(face_cross(m, A) + face_cross(m, B));
            int sa = val(a), sbv = val(b);
            auto cost = [](int v) { return (v - 4) * (v - 4); };
            int best = 0, bi = -1;
            for (int i : { 1, 2 }) {
                int p0 = H[i], p1 = H[i + 3];
                if (p0 == p1) continue;
                bool linked = false;
                for (int f : m.vf[p0]) { const Face& G = m.F[f]; for (int t = 0; t < G.n; ++t) if (G.v[t] == p1 && (G.v[(t + 1) % G.n] == p0 || G.v[(t + G.n - 1) % G.n] == p0)) linked = true; }
                if (linked) continue;
                int before = cost(sa) + cost(sbv) + cost(val(p0)) + cost(val(p1));
                int after = cost(sa - 1) + cost(sbv - 1) + cost(val(p0) + 1) + cost(val(p1) + 1);
                int q1[4] = { H[i], H[(i + 1) % 6], H[(i + 2) % 6], H[(i + 3) % 6] };
                int q2[4] = { H[(i + 3) % 6], H[(i + 4) % 6], H[(i + 5) % 6], H[i] };
                if (before - after > best && convex(q1, n) && convex(q2, n)) { best = before - after; bi = i; }
            }
            if (bi < 0) continue;
            for (int v : H) {
                auto& l = m.vf[v];
                l.erase(std::remove_if(l.begin(), l.end(), [&](int f) { return f == f1 || f == f2; }), l.end());
            }
            int i = bi;
            Face na = A, nb = B;
            na.v[0] = H[i]; na.v[1] = H[(i + 1) % 6]; na.v[2] = H[(i + 2) % 6]; na.v[3] = H[(i + 3) % 6];
            nb.v[0] = H[(i + 3) % 6]; nb.v[1] = H[(i + 4) % 6]; nb.v[2] = H[(i + 5) % 6]; nb.v[3] = H[i];
            m.F[f1] = na; m.F[f2] = nb;
            for (int t = 0; t < 4; ++t) { m.vf[na.v[t]].push_back(f1); m.vf[nb.v[t]].push_back(f2); }
            ++done;
            break;
        }
    }
    return done;
}

// Pull every quad toward a square of its own size: fit the closest square to its corners in its own plane (a
// rotation and a scale, least squares), then move each corner toward the average of where its quads' squares put
// it, along the surface only. Unlike an average-of-neighbours relax, which keeps a shear exactly as it is, this
// undoes the diamonds a pull makes where the grid runs diagonal to it. Only `verts` move (and only those whose
// faces are all quads).
// Closest point on triangle abc to p (Ericson, Real-Time Collision Detection 5.1.5).
V3 closest_on_tri(V3 p, V3 a, V3 b, V3 c) {
    V3 ab = b - a, ac = c - a, ap = p - a;
    float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    V3 bp = p - b; float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    V3 cp = p - c; float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    float den = 1.0f / (va + vb + vc);
    return a + ab * (vb * den) + ac * (vc * den);
}

// The surface as it was before a relax, kept to put moved vertices back on it: the faces round the movers (two
// rings out), each vertex's home face, found again each time by walking to a neighbouring face while that is closer.
struct Shell {
    std::vector<std::array<V3, 4>> quad;          // corner positions as they were
    std::vector<std::array<int, 4>> ids;
    std::unordered_map<int, std::vector<int>> at; // vertex id -> shell faces on it
    std::vector<int> home;                        // per mover
    V3 on_face(int s, V3 p, float& d2) const {
        const auto& c = quad[s];
        V3 a = closest_on_tri(p, c[0], c[1], c[2]), b = closest_on_tri(p, c[0], c[2], c[3]);
        float da = dot(a - p, a - p), db = dot(b - p, b - p);
        d2 = std::min(da, db);
        return da <= db ? a : b;
    }
    V3 project(int i, V3 p) {
        float best;
        V3 q = on_face(home[i], p, best);
        for (int step = 0; step < 16; ++step) {
            int next = -1;
            for (int k = 0; k < 4; ++k) {
                auto it = at.find(ids[home[i]][k]);
                if (it == at.end()) continue;
                for (int s : it->second) {
                    if (s == home[i]) continue;
                    float d; V3 r = on_face(s, p, d);
                    if (d < best - 1e-14f) { best = d; q = r; next = s; }
                }
            }
            if (next < 0) break;
            home[i] = next;
        }
        return q;
    }
};

void square_relax(Mesh& m, const std::vector<int>& verts, int rounds, float step, float settle = 0) {
    auto prof0 = std::chrono::steady_clock::now();
    std::vector<int> movers;
    for (int v : verts) {
        bool ok = !m.vf[v].empty();
        for (int f : m.vf[v]) if (m.F[f].n != 4) { ok = false; break; }
        if (ok) movers.push_back(v);
    }
    std::unordered_map<int, int> slot;
    for (size_t i = 0; i < movers.size(); ++i) slot[movers[i]] = int(i);
    std::vector<int> faces;
    {
        std::unordered_set<int> seen;
        for (int v : movers) for (int f : m.vf[v]) if (seen.insert(f).second) faces.push_back(f);
    }
    // the shell: faces within two rings of the movers, as they are now
    Shell sh;
    {
        std::unordered_set<int> fs(faces.begin(), faces.end());
        std::vector<int> ring(faces.begin(), faces.end());
        for (int pass = 0; pass < 2; ++pass) {
            std::vector<int> grow;
            for (int f : ring) for (int i = 0; i < m.F[f].n; ++i) for (int g : m.vf[m.F[f].v[i]])
                if (m.F[g].n == 4 && fs.insert(g).second) grow.push_back(g);
            ring.swap(grow);
        }
        std::unordered_map<int, int> idx;
        for (int f : fs) {
            int s = int(sh.quad.size());
            idx[f] = s;
            std::array<V3, 4> c; std::array<int, 4> id;
            for (int k = 0; k < 4; ++k) { c[k] = P(m, m.F[f].v[k]); id[k] = m.F[f].v[k]; sh.at[id[k]].push_back(s); }
            sh.quad.push_back(c); sh.ids.push_back(id);
        }
        sh.home.resize(movers.size());
        for (size_t i = 0; i < movers.size(); ++i) sh.home[i] = idx[m.vf[movers[i]][0]];
    }
    // Per face (as fit each round): where its square wants each corner, as an offset, and its area normal.
    // Per mover: which (face, corner) it reads, flat. Two phases a round, faces then movers, so threads never
    // write what another reads in the same phase.
    std::vector<std::array<V3, 4>> want(faces.size());
    std::vector<V3> fnorm(faces.size());
    std::vector<int> rd_off(movers.size() + 1, 0), rd;
    {
        std::unordered_map<int, int> fidx;
        for (size_t j = 0; j < faces.size(); ++j) fidx[faces[j]] = int(j);
        for (size_t i = 0; i < movers.size(); ++i) {
            for (int f : m.vf[movers[i]]) {
                const Face& F = m.F[f];
                for (int k = 0; k < 4; ++k) if (F.v[k] == movers[i]) rd.push_back(fidx[f] * 4 + k);
            }
            rd_off[i + 1] = int(rd.size());
        }
    }
    auto fit = [&](size_t j) {
        const Face& f = m.F[faces[j]];
        V3 p[4], c{ 0, 0, 0 };
        for (int k = 0; k < 4; ++k) { p[k] = P(m, f.v[k]); c = c + p[k] * 0.25f; }
        V3 nraw = cross(p[2] - p[0], p[3] - p[1]);
        V3 n = unit(nraw);
        V3 t = unit(p[0] - c);
        t = unit(t - n * dot(t, n));
        V3 b = cross(n, t);
        // z = (1/4) sum q_k (-i)^k : the square's centre-to-corner-0 vector (rotation and scale in one)
        float zr = 0, zi = 0;
        for (int k = 0; k < 4; ++k) {
            float rr = dot(p[k] - c, t), ii = dot(p[k] - c, b);
            for (int q = 0; q < k; ++q) { float tmp = rr; rr = ii; ii = -tmp; }   // times (-i)^k
            zr += rr * 0.25f; zi += ii * 0.25f;
        }
        float tr = zr, ti = zi;   // target_k = c + z * i^k
        for (int k = 0; k < 4; ++k) {
            want[j][k] = c + t * tr + b * ti - p[k];
            float tmp = tr; tr = -ti; ti = tmp;
        }
        fnorm[j] = nraw;   // a mover's faces are all in `faces`: their sum is its vertex normal
    };
    // returns the squared length of its unscaled move (for the settle test)
    auto move = [&](size_t i, bool snap) {
        if (rd_off[i] == rd_off[i + 1]) return 0.0f;
        V3 d{ 0, 0, 0 }, nn{ 0, 0, 0 };
        for (int r = rd_off[i]; r < rd_off[i + 1]; ++r) { d = d + want[rd[r] >> 2][rd[r] & 3]; nn = nn + fnorm[rd[r] >> 2]; }
        d = d * (1.0f / float(rd_off[i + 1] - rd_off[i]));
        nn = unit(nn);
        const float mv = dot(d, d);
        d = d - nn * dot(d, nn);
        const int v = movers[i];
        V3 q = P(m, v) + d * step;
        if (snap) q = sh.project(int(i), q);
        m.V[3 * v] = q.x; m.V[3 * v + 1] = q.y; m.V[3 * v + 2] = q.z;
        return mv;
    };
    auto snap_all = [&](size_t i0, size_t i1) {
        for (size_t i = i0; i < i1; ++i) {
            const int v = movers[i];
            V3 q = sh.project(int(i), P(m, v));
            m.V[3 * v] = q.x; m.V[3 * v + 1] = q.y; m.V[3 * v + 2] = q.z;
        }
    };
    // Threads: started once for all the rounds, meeting at a barrier between phases (a fresh set each round cost
    // more than the work). Small jobs stay on this thread.
    unsigned nt = 1;
#ifndef __EMSCRIPTEN__   // the web build has no threads
    if (movers.size() >= 256)   // ~100 movers a thread at least, or the meeting costs more than the work
        nt = std::max(1u, std::min({ std::thread::hardware_concurrency(), 12u, unsigned(movers.size() / 100) }));
#endif
    std::vector<float> mx(nt, 0.0f);
    // A spinning barrier: the phases are tens of microseconds, and waking sleeping threads takes about as long.
    std::atomic<unsigned> arrived{ 0 }, generation{ 0 };
    auto barrier = [&]() {
        const unsigned gen = generation.load(std::memory_order_acquire);
        if (arrived.fetch_add(1, std::memory_order_acq_rel) + 1 == nt) {
            arrived.store(0, std::memory_order_relaxed);
            generation.fetch_add(1, std::memory_order_acq_rel);
        } else {
            while (generation.load(std::memory_order_acquire) == gen) std::this_thread::yield();
        }
    };
    auto worker = [&](unsigned w) {
        const size_t f0 = faces.size() * w / nt, f1 = faces.size() * (w + 1) / nt;
        const size_t m0 = movers.size() * w / nt, m1 = movers.size() * (w + 1) / nt;
        for (int r = 0; r < rounds; ++r) {
            for (size_t j = f0; j < f1; ++j) fit(j);
            if (nt > 1) barrier();
            // Back onto the surface as it was every 4th round: between snaps a vertex only drifts by its steps'
            // curvature error, and the snap (a walk over nearby faces) is most of the cost.
            const bool snap = (r & 3) == 3 || r == rounds - 1;
            float local = 0;
            for (size_t i = m0; i < m1; ++i) local = std::max(local, move(i, snap));
            mx[w] = local;
            if (nt > 1) barrier();
            float moved = 0;
            for (float x : mx) moved = std::max(moved, x);
            if (moved < settle * settle) {   // nothing is going anywhere any more: snap and stop (all threads agree)
                if (!snap) snap_all(m0, m1);
                return;
            }
        }
    };
    auto prof1 = std::chrono::steady_clock::now();
    if (nt == 1) worker(0);
#ifndef __EMSCRIPTEN__
    else {
        std::vector<std::thread> pool;
        for (unsigned w = 1; w < nt; ++w) pool.emplace_back(worker, w);
        worker(0);
        for (std::thread& th : pool) th.join();
    }
#endif
    if (std::getenv("QDT_SQPROF"))
        std::printf("    square_relax: %zu movers, %zu faces, %u threads | setup %.1f ms, rounds %.1f ms\n", movers.size(), faces.size(), nt,
                    std::chrono::duration<double, std::milli>(prof1 - prof0).count(),
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - prof1).count());
}

// The cost of a face's fill once these sides are split: a turn leaves a pole pair.
float shape_cost(bool sp[4], float turn) {
    int n = sp[0] + sp[1] + sp[2] + sp[3];
    if (n == 2 && !((sp[0] && sp[2]) || (sp[1] && sp[3]))) return turn;
    return 1.0f;
}

}  // namespace

void Mesh::build(const std::vector<int>& quads, const std::vector<Face>& extra) {
    F.clear();
    for (size_t i = 0; i + 3 < quads.size(); i += 4) {
        Face f;
        for (int k = 0; k < 4; ++k) f.v[k] = quads[i + k];
        F.push_back(f);
    }
    F.insert(F.end(), extra.begin(), extra.end());
    vf.assign(nv(), {});
    par.assign(size_t(nv()) * 4, -1);
    parw.assign(size_t(nv()) * 4, 0.0f);
    for (int fi = 0; fi < nf(); ++fi) {
        for (int k = 0; k < F[fi].n; ++k) vf[F[fi].v[k]].push_back(fi);
        F[fi].a0 = len(face_cross(*this, F[fi])) * 0.5f;
        F[fi].ref = std::sqrt(F[fi].a0);
    }
    // The bar is the neighbourhood's density, not the quad's own: a layout has small quads beside big ones (round
    // poles, density changes), and smoothing evens them out. Measured against itself such a quad "grew" with no
    // change of shape, and got cut (dotted pockets of fine quads, user 2026-12-05). Own size if that is bigger.
#ifndef QDT_OWN_REF
    std::vector<float> own(nf());
    for (int fi = 0; fi < nf(); ++fi) own[fi] = F[fi].ref;
    for (int fi = 0; fi < nf(); ++fi) {
        double sum = 0; int n = 0;
        for (int k = 0; k < F[fi].n; ++k) for (int g : vf[F[fi].v[k]]) { sum += own[g]; ++n; }
        if (n) F[fi].ref = std::max(own[fi], float(sum / n));
    }
#endif
}

void square_up(Mesh& m, const std::vector<int>& verts, int rounds, float step) { square_relax(m, verts, rounds, step); }

// Aspect and worst corner lean (degrees) of a quad, from 4 corner positions
static void quad_shape(const V3 p[4], float& asp, float& lean, float& size) {
    float a = len(p[1] - p[0]) + len(p[3] - p[2]), b = len(p[2] - p[1]) + len(p[0] - p[3]);
    float d1 = len(p[2] - p[0]), d2 = len(p[3] - p[1]);
    asp = std::max(std::max(a, b) / std::max(std::min(a, b), 1e-12f), std::max(d1, d2) / std::max(std::min(d1, d2), 1e-12f));
    lean = 0;
    for (int k = 0; k < 4; ++k) {
        V3 u = p[(k + 1) & 3] - p[k], w = p[(k + 3) & 3] - p[k];
        float c = dot(u, w) / (len(u) * len(w) + 1e-30f);
        lean = std::max(lean, std::fabs(std::acos(std::max(-1.0f, std::min(1.0f, c))) * 57.29578f - 90.0f));
    }
    size = std::sqrt(0.25f * a * b);
}

std::vector<int> out_of_shape(const Mesh& m, const std::vector<int>& region, float max_aspect, float max_lean_deg, float& mean_size,
                              const std::vector<float>* before) {
    // inside the region and not on its rim (a rim vertex has a neighbour outside: it holds the untouched mesh)
    std::unordered_set<int> in(region.begin(), region.end());
    auto inner = [&](int v) {
        for (int f : m.vf[v]) { const Face& F = m.F[f]; if (F.n != 4) return false; for (int i = 0; i < 4; ++i) if (!in.count(F.v[i])) return false; }
        return !m.vf[v].empty();
    };
    std::unordered_set<int> bad_faces;
    double size_sum = 0; int size_n = 0;
    for (int v : region) for (int f : m.vf[v]) {
        const Face& F = m.F[f];
        if (F.n != 4 || bad_faces.count(f)) continue;
        V3 p[4]; for (int k = 0; k < 4; ++k) p[k] = P(m, F.v[k]);
        float asp, lean, size;
        quad_shape(p, asp, lean, size);
        size_sum += size; ++size_n;
        if (!(asp > max_aspect || lean > max_lean_deg)) continue;
        // Only what the stroke bent: a layout is full of quads that were never square (round poles, density
        // changes), and squaring all of them under a big brush cost seconds and reshuffled the grid for nothing.
        if (before) {
            bool old = true;
            V3 o[4];
            for (int k = 0; k < 4; ++k) {
                const size_t i = size_t(F.v[k]) * 3;
                if (i + 2 >= before->size()) { old = false; break; }   // a new vertex: the stroke made this quad
                o[k] = V3{ (*before)[i], (*before)[i + 1], (*before)[i + 2] };
            }
            if (old) {
                float asp0, lean0, size0;
                quad_shape(o, asp0, lean0, size0);
                if (asp < asp0 * 1.15f && lean < lean0 + 8.0f) continue;   // no worse than it was
            }
        }
        bad_faces.insert(f);
    }
    mean_size = size_n ? float(size_sum / size_n) : 0;
    // their corners, two rings out, kept inside the region
    std::unordered_set<int> pick;
    for (int f : bad_faces) for (int k = 0; k < 4; ++k) pick.insert(m.F[f].v[k]);
    for (int ring = 0; ring < 2; ++ring) {
        std::vector<int> grow;
        for (int v : pick) for (int f : m.vf[v]) for (int i = 0; i < m.F[f].n; ++i) grow.push_back(m.F[f].v[i]);
        for (int v : grow) pick.insert(v);
    }
    std::vector<int> out;
    for (int v : pick) if (in.count(v) && inner(v)) out.push_back(v);
    return out;
}

void square_up_settled(Mesh& m, const std::vector<int>& verts, int rounds, float settle) { square_relax(m, verts, rounds, 1.0f, settle); }

void vertex_normal(const Mesh& m, int v, float n[3]) {
    V3 r = vnormal(m, v);
    n[0] = r.x; n[1] = r.y; n[2] = r.z;
}

// Decide the cuts a row of quads at a time. A cut across sides k and k+2 of a quad runs on into the quads across
// those sides: a whole row of quads (a chord) is cut, or the cut stops, and every stop is an odd face that close()
// must pair up, at the price of a pole pair or two. Decided quad by quad, a stretch diagonal to the grid (both
// directions near the bar) cut a patchwork: rows stopping and starting every few quads, neighbours cut the other
// way, then the stops paired up across each other (user's diagonal horn, 2026-12-06: 204 -> 1245 poles).
// So: walk each row through the quads that are over the bar, cut the run while it stays over chord_lo x the bar
// (hysteresis: a row doesn't stop for a quad just under), close gaps of up to 2 quads, and skip a run of a single
// quad that is only just over (two stops side by side for one cut).
static void chord_cuts(const Mesh& m, const std::unordered_map<int, std::array<float, 2>>& val, const Params& p,
                       std::vector<std::pair<int, int>>& todo) {
    std::unordered_set<int64_t> seen;   // face * 2 + direction
    // the quad across side k of fi, and its side that is: -1 if none (open edge, a side split already)
    auto step = [&](int fi, int k, int& gk) {
        const Face& f = m.F[fi];
        if (split(f, k)) return -1;
        int c[4]; cpos(f, c);
        int sb, g = across(m, fi, f.v[c[k & 3]], f.v[c[(k + 1) & 3]], sb);
        if (g < 0) return -1;
        const Face& G = m.F[g];
        if (!(G.cm >> sb & 1) || !(G.cm >> ((sb + 1) % G.n) & 1)) return -1;
        int gc[4]; cpos(G, gc);
        gk = 0;
        while (gk < 4 && gc[gk] != sb) ++gk;
        return gk < 4 ? g : -1;
    };
    std::vector<std::pair<int, int>> row, back;   // (face, direction)
    std::vector<float> r;
    std::vector<char> cut;
    for (const auto& [f0, v0] : val) for (int d0 = 0; d0 < 2; ++d0) {
        if (v0[d0] <= 1.0f || seen.count(int64_t(f0) * 2 + d0)) continue;
        // walk both ways out of (f0, d0): out through side d+2, then back out through side d
        row.clear(); back.clear();
        seen.insert(int64_t(f0) * 2 + d0);
        for (int way = 0; way < 2; ++way) {
            auto& out = way == 0 ? row : back;
            int f = f0, k = way == 0 ? d0 + 2 : d0;
            for (;;) {
                int gk, g = step(f, k, gk);
                if (g < 0) break;
                auto it = val.find(g);
                if (it == val.end()) break;
                const int gd = gk & 1;
                if (!seen.insert(int64_t(g) * 2 + gd).second) break;   // round on itself, or met another row
                out.push_back({ g, gd });
                f = g; k = (gk + 2) & 3;
            }
        }
        std::reverse(back.begin(), back.end());
        back.push_back({ f0, d0 });
        back.insert(back.end(), row.begin(), row.end());
        const int n = int(back.size());
        r.resize(n); cut.assign(n, 0);
        for (int i = 0; i < n; ++i) { r[i] = val.at(back[i].first)[back[i].second]; cut[i] = r[i] > 1.0f; }
        // hysteresis: runs grow out over quads still past chord_lo
        for (int i = 1; i < n; ++i) if (!cut[i] && cut[i - 1] && r[i] > p.chord_lo) cut[i] = 1;
        for (int i = n - 2; i >= 0; --i) if (!cut[i] && cut[i + 1] && r[i] > p.chord_lo) cut[i] = 1;
        // gaps of 1 or 2 between runs
        for (int i = 1; i < n - 1; ++i) {
            if (cut[i] || !cut[i - 1]) continue;
            if (cut[i + 1]) cut[i] = 1;
            else if (i + 2 < n && cut[i + 2]) cut[i] = cut[i + 1] = 1;
        }
        // a run of one, only just over
        for (int i = 0; i < n; ++i)
            if (cut[i] && (i == 0 || !cut[i - 1]) && (i == n - 1 || !cut[i + 1]) && r[i] < 1.25f) cut[i] = 0;
        for (int i = 0; i < n; ++i) if (cut[i]) {
            todo.push_back({ back[i].first, back[i].second });
            todo.push_back({ back[i].first, back[i].second + 2 });
        }
    }
}

Stats refine(Mesh& m, Session& s, const std::vector<int>& region, const Params& p) {
    auto t0 = std::chrono::steady_clock::now();
    Stats st;
    int nv0 = m.nv(), nf0 = m.nf();
    std::vector<int> cand;
    {
        std::unordered_set<int> seen;
        for (int v : region) for (int f : m.vf[v]) if (seen.insert(f).second) cand.push_back(f);
    }
    // decide on the shapes as they are, then split
    std::vector<std::pair<int, int>> todo;
    std::unordered_map<int, std::array<float, 2>> val;   // chords: per face, each direction's extent / bar
    for (int fi : cand) {
        const Face& f = m.F[fi];
        float e[4];
        for (int k = 0; k < 4; ++k) e[k] = side_len_j(m, s, f, k);
        float bar = p.grow * f.ref;
        float x0 = (e[0] + e[2]) * 0.5f, x1 = (e[1] + e[3]) * 0.5f;
        if (std::max(x0, x1) <= bar) continue;
        if (p.area_gate > 0) {   // has the patch around it grown, or did area just move about?
            double now = 0, was = 0;
            std::unordered_set<int> ring;
            for (int i = 0; i < f.n; ++i) for (int g : m.vf[f.v[i]]) ring.insert(g);
            for (int g : ring) { now += area_j(m, s, m.F[g]); was += m.F[g].a0; }
            if (was > 0 && now < p.area_gate * was) { ++st.gated; continue; }
        }
        if (p.mode == Split::Both) {
            float x = std::max(x0, x1);
            if (x > bar && x > p.min_len) for (int k = 0; k < 4; ++k) todo.push_back({ fi, k });
        } else if (p.chord_lo > 0) {
            val[fi] = { x0 > p.min_len ? x0 / bar : 0.0f, x1 > p.min_len ? x1 / bar : 0.0f };
        } else {
            if (x0 > bar && x0 > p.min_len) { todo.push_back({ fi, 0 }); todo.push_back({ fi, 2 }); }
            if (x1 > bar && x1 > p.min_len) { todo.push_back({ fi, 1 }); todo.push_back({ fi, 3 }); }
        }
    }
    if (!val.empty()) chord_cuts(m, val, p, todo);
    for (auto [fi, k] : todo) split_side(m, s, fi, k, st);
    // fill now what can't change its mind: a straight cut or a full split. Turns and odd ends wait for pen-up.
    std::vector<int> w(s.waiting.begin(), s.waiting.end());
    for (int fi : w) {
        const Face& f = m.F[fi];
        if (nsplit(f) == 4 || (nsplit(f) == 2 && opposite_pair(f))) fill(m, s, fi, st);
    }
    st.waiting = int(s.waiting.size());
    st.faces_added = m.nf() - nf0;
    st.verts_added = m.nv() - nv0;
    if (p.relax_rounds > 0 && st.verts_added) {
        std::vector<int> vs;
        std::unordered_set<int> seen;
        for (int v = nv0; v < m.nv(); ++v)
            for (int f : m.vf[v]) for (int i = 0; i < m.F[f].n; ++i) if (seen.insert(m.F[f].v[i]).second) vs.push_back(m.F[f].v[i]);
        relax(m, s, vs, p.relax_rounds, false);
    }
    st.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return st;
}

Stats close(Mesh& m, Session& s, const Params& p) {
    auto t0 = std::chrono::steady_clock::now();
    Stats st;
    int nv0 = m.nv(), nf0 = m.nf();
    auto is_odd = [&](int fi) { return (nsplit(m.F[fi]) & 1) != 0; };

    std::vector<int> ends;
    for (int fi : s.waiting) if (is_odd(fi)) ends.push_back(fi);
    std::unordered_set<int> open(ends.begin(), ends.end());

    for (int src : ends) {
        if (!open.count(src) || !is_odd(src)) { open.erase(src); continue; }
        // states (face, side it was entered by); src is entered by -1
        struct From { float d; int pf, pk, side_out; };
        std::unordered_map<int64_t, From> best;
        using Item = std::pair<float, int64_t>;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> pq;
        auto key = [](int f, int k) { return int64_t(f) * 5 + (k + 1); };
        best[key(src, -1)] = { 0, -1, -1, -1 };
        pq.push({ 0, key(src, -1) });
        std::unordered_set<int64_t> done;
        int64_t goal = -1; float goal_d = 1e30f; int settled = 0;
        while (!pq.empty() && settled < p.pair_reach) {
            auto [d, kk] = pq.top(); pq.pop();
            if (d >= goal_d) break;
            if (!done.insert(kk).second) continue;
            ++settled;
            int q = int(kk / 5), kin = int(kk % 5) - 1;
            const Face& Q = m.F[q];
            bool sp[4];
            for (int k = 0; k < 4; ++k) sp[k] = split(Q, k);
            if (q != src && open.count(q) && is_odd(q)) {
                // an end: entering it closes its count
                sp[kin] = true;
                float total = d + shape_cost(sp, p.turn_cost);
                if (total < goal_d) { goal_d = total; goal = kk; }
                continue;
            }
            if (q != src && (nsplit(Q) & 1)) continue;   // another odd face that isn't free: don't pass through
            int c[4]; cpos(Q, c);
            for (int t = 0; t < 4; ++t) {
                if (t == kin || sp[t]) continue;
                int a = Q.v[c[t]], b = Q.v[c[(t + 1) & 3]], sb;
                int g = across(m, q, a, b, sb);
                if (g < 0) continue;
                const Face& G = m.F[g];
                int sa = (sb + 1) % G.n;
                if (!(G.cm >> sb & 1) || !(G.cm >> sa & 1)) continue;
                int gk = 0, gc[4]; cpos(G, gc);
                while (gk < 4 && gc[gk] != sb) ++gk;   // side gk of g runs b -> a
                bool sp2[4] = { sp[0], sp[1], sp[2], sp[3] };
                sp2[t] = true;
                if (kin >= 0) sp2[kin] = true;
                int n2 = sp2[0] + sp2[1] + sp2[2] + sp2[3];
                if (n2 & 1) continue;   // the face it leaves must come out even
                float nd = d + shape_cost(sp2, p.turn_cost);
                int64_t nk = key(g, gk);
                auto it = best.find(nk);
                if (it == best.end() || nd < it->second.d) {
                    best[nk] = { nd, q, kin, t };
                    pq.push({ nd, nk });
                }
            }
        }
        if (goal < 0) { ++st.stuck; open.erase(src); continue; }
        // walk back: each step split side `side_out` of the face it left
        std::vector<std::pair<int, int>> steps;
        int64_t cur = goal;
        while (true) {
            const From& fr = best[cur];
            if (fr.pf < 0) break;
            steps.push_back({ fr.pf, fr.side_out });
            cur = key(fr.pf, fr.pk);
        }
        int qend = int(goal / 5);
        for (auto [f, t] : steps) split_side(m, s, f, t, st);
        st.paths++; st.path_len += int(steps.size());
        open.erase(src); open.erase(qend);
    }
    std::vector<int> w(s.waiting.begin(), s.waiting.end());
    for (int fi : w) if (!is_odd(fi)) fill(m, s, fi, st);
    st.waiting = int(s.waiting.size());   // odd faces nothing could pair: left as 5- or 7-gons
    std::vector<int> vs;
    {
        std::unordered_set<int> seen;
        for (int f : s.made) for (int i = 0; i < m.F[f].n; ++i) if (seen.insert(m.F[f].v[i]).second) vs.push_back(m.F[f].v[i]);
    }
    if (p.rotate_rounds > 0) {
        // the made faces and the ring of old ones round them
        std::vector<int> fs;
        {
            std::unordered_set<int> seen;
            for (int f : s.made) for (int i = 0; i < m.F[f].n; ++i) for (int g : m.vf[m.F[f].v[i]]) if (seen.insert(g).second) fs.push_back(g);
        }
        for (int r = 0; r < p.rotate_rounds; ++r) {
            st.rotations += rotate_edges(m, fs);
            relax(m, s, vs, std::max(1, p.close_relax / p.rotate_rounds), p.relax_ring);
        }
    } else
        relax(m, s, vs, p.close_relax, p.relax_ring);
    st.faces_added = m.nf() - nf0;
    st.verts_added = m.nv() - nv0;
    s.made.clear();
    s.waiting.clear();
    st.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return st;
}

// ---- Tube regrid ----------------------------------------------------------------------------------------------
// A horn pulled out of a quad grid stretches the same few dozen quads ten or twenty times along the pull. Cutting
// them back to size leaves a pole pair wherever a cut line ends and zigzags where the grid ran diagonal to the pull.
// Instead the stretched patch is thrown away and laid again as a tube: distance from its opening (over the surface)
// gives the rings, a flattening of the patch onto a disk gives each vertex an angle round the tip, and every opening
// vertex starts a column. Ring spacing follows ring width, so the quads stay square as the horn narrows; where a ring
// gets too small a rectangular cap closes the tip.
namespace {
struct UvTri { int a, b, c; };
struct Sample { V3 pos; float d; int par[3]; float w[3]; bool ok; };
}

RegridStats regrid_tube(Mesh& m, std::vector<int>& region, const std::vector<float>& pre, const Params& p,
                        const std::vector<char>* laid) {
    RegridStats rs;
    const auto t0 = std::chrono::steady_clock::now();
    auto done = [&](const char* why) {
        rs.why = why;
        rs.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return rs;
    };
    if (!p.regrid) return done("off");
    const int nold = int(pre.size() / 3);
    auto PP = [&](int v) { return V3{ pre[3 * size_t(v)], pre[3 * size_t(v) + 1], pre[3 * size_t(v) + 2] }; };
    auto qarea = [](V3 a, V3 b, V3 c, V3 d) { return 0.5f * len(cross(c - a, d - b)); };

    // 1. the stretched quads: every corner touched and old, area grown past regrid_growth
    std::unordered_set<int> rset(region.begin(), region.end());
    std::unordered_set<int> regf;   // faces with any corner touched
    for (int v : region) for (int f : m.vf[v]) regf.insert(f);
    std::vector<char> inT(m.nf(), 0);
    std::vector<int> cand;
    for (int f : regf) {
        const Face& F = m.F[f];
        if (F.n != 4) continue;
        // any corner touched (the quads straddling the brush's edge are the most sheared: half on the head, half
        // pulled up the horn), every corner old
        bool ok = true, any = false;
        for (int k = 0; k < 4; ++k) {
            ok &= F.v[k] < nold && !(laid && F.v[k] < int(laid->size()) && (*laid)[F.v[k]]);
            any |= rset.count(F.v[k]) > 0;
        }
        if (!ok || !any) continue;
        const float a0 = qarea(PP(F.v[0]), PP(F.v[1]), PP(F.v[2]), PP(F.v[3]));
        const float a1 = qarea(P(m, F.v[0]), P(m, F.v[1]), P(m, F.v[2]), P(m, F.v[3]));
        if (a0 > 0 && a1 > p.regrid_growth * a0) { inT[f] = 1; cand.push_back(f); }
    }
    if (cand.empty()) return done("nothing stretched that far");
    auto nbr = [&](int f, int k) { int sb; const Face& F = m.F[f]; return across(m, f, F.v[k], F.v[(k + 1) % F.n], sb); };
    // the biggest connected piece (by area now)
    {
        std::vector<int> comp(m.nf(), -1);
        std::vector<double> carea;
        for (int s : cand) {
            if (comp[s] >= 0) continue;
            const int id = int(carea.size());
            carea.push_back(0);
            std::vector<int> st{ s }; comp[s] = id;
            while (!st.empty()) {
                const int f = st.back(); st.pop_back();
                const Face& F = m.F[f];
                carea[id] += qarea(P(m, F.v[0]), P(m, F.v[1]), P(m, F.v[2]), P(m, F.v[3]));
                for (int k = 0; k < 4; ++k) { const int g = nbr(f, k); if (g >= 0 && inT[g] && comp[g] < 0) { comp[g] = id; st.push_back(g); } }
            }
        }
        const int best = int(std::max_element(carea.begin(), carea.end()) - carea.begin());
        for (int f : cand) if (comp[f] != best) inT[f] = 0;
    }
    // fill its holes: pieces of other faces that T surrounds (they can't reach past the touched faces)
    {
        std::vector<char> seen(m.nf(), 0);
        std::vector<int> Tl;
        for (int f : cand) if (inT[f]) Tl.push_back(f);
        for (int f : Tl) for (int k = 0; k < 4; ++k) {
            const int g0 = nbr(f, k);
            if (g0 < 0 || inT[g0] || seen[g0]) continue;
            std::vector<int> piece, st{ g0 };
            seen[g0] = 1;
            bool outside = false;
            while (!st.empty()) {
                const int g = st.back(); st.pop_back();
                piece.push_back(g);
                if (!regf.count(g) || m.F[g].n != 4) outside = true;
                if (outside && piece.size() > 64) break;
                for (int kk = 0; kk < m.F[g].n; ++kk) {
                    const int h2 = nbr(g, kk);
                    if (h2 < 0) { outside = true; continue; }
                    if (!inT[h2] && !seen[h2]) { seen[h2] = 1; st.push_back(h2); }
                }
            }
            if (!outside) for (int g : piece) inT[g] = 1;
        }
    }
    std::vector<int> T;
    for (int f = 0; f < m.nf(); ++f) if (inT[f]) T.push_back(f);
    for (int f : T) for (int k = 0; k < 4; ++k) if (m.F[f].v[k] >= nold || m.F[f].n != 4) return done("a hole held new or odd faces");

    // 2. one opening
    std::unordered_map<int, int> nxt;
    for (int f : T) for (int k = 0; k < 4; ++k) {
        const int g = nbr(f, k);
        if (g >= 0 && inT[g]) continue;
        const int a = m.F[f].v[k], b = m.F[f].v[(k + 1) & 3];
        if (nxt.count(a)) return done("the patch pinches at a vertex");
        nxt[a] = b;
    }
    std::vector<int> B;
    {
        const int s = nxt.begin()->first;
        int v = s;
        do { B.push_back(v); auto it = nxt.find(v); if (it == nxt.end()) return done("open outline"); v = it->second; }
        while (v != s && B.size() <= nxt.size());
        if (v != s || B.size() != nxt.size()) return done("more than one opening");
    }
    const int N = int(B.size());
    if (N < 8 || (N & 1)) return done("opening too small");
    // local numbering of the patch's vertices
    std::unordered_map<int, int> loc;
    std::vector<int> gv;
    for (int v : B) { loc[v] = int(gv.size()); gv.push_back(v); }
    for (int f : T) for (int k = 0; k < 4; ++k) if (!loc.count(m.F[f].v[k])) { loc[m.F[f].v[k]] = int(gv.size()); gv.push_back(m.F[f].v[k]); }
    const int nl = int(gv.size());
    if (nl - N < 1) return done("no inside vertices");
    {   // a disk: V - E + F = 1
        const long E = (4L * long(T.size()) + N) / 2;
        if (long(nl) - E + long(T.size()) != 1) return done("the patch is not a disk");
    }
    std::vector<std::vector<int>> nb(nl), nbd(nl);   // quad sides / sides + diagonals
    for (int f : T) {
        int l[4]; for (int k = 0; k < 4; ++k) l[k] = loc[m.F[f].v[k]];
        for (int k = 0; k < 4; ++k) {
            nb[l[k]].push_back(l[(k + 1) & 3]); nb[l[k]].push_back(l[(k + 3) & 3]);
            nbd[l[k]].push_back(l[(k + 1) & 3]); nbd[l[k]].push_back(l[(k + 2) & 3]);
        }
    }
    for (auto* L : { &nb, &nbd }) for (auto& l : *L) { std::sort(l.begin(), l.end()); l.erase(std::unique(l.begin(), l.end()), l.end()); }

    // 3. distance from the opening over the surface (sides and diagonals)
    std::vector<float> d(nl, 1e30f);
    {
        using QE = std::pair<float, int>;
        std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
        for (int i = 0; i < N; ++i) { d[i] = 0; pq.push({ 0.0f, i }); }
        while (!pq.empty()) {
            auto [dv, i] = pq.top(); pq.pop();
            if (dv > d[i]) continue;
            for (int j : nbd[i]) {
                const float nd = dv + len(P(m, gv[j]) - P(m, gv[i]));
                if (nd < d[j]) { d[j] = nd; pq.push({ nd, j }); }
            }
        }
    }
    float Lb = 0;
    for (int i = 0; i < N; ++i) Lb += len(P(m, B[(i + 1) % N]) - P(m, B[i]));
    const float rb = Lb / 6.2831853f;
    // the density to keep: the patch's quads as they were before the pull
    float h0 = 0;
    for (int f : T) h0 += std::sqrt(qarea(PP(m.F[f].v[0]), PP(m.F[f].v[1]), PP(m.F[f].v[2]), PP(m.F[f].v[3])));
    h0 /= float(T.size());
    int tip = 0;
    for (int i = 0; i < nl; ++i) if (d[i] > d[tip]) tip = i;
    const float D = d[tip];
    rs.length = D; rs.opening_radius = rb;
    if (D < p.regrid_length * rb) return done("not a tube (short for its width)");

    // 4. flatten onto a disk: opening on the unit circle by length, the inside by even averaging (Tutte)
    std::vector<float> u(nl, 0), w(nl, 0);
    {
        float acc = 0;
        for (int i = 0; i < N; ++i) {
            const float a = 6.2831853f * acc / Lb;
            u[i] = std::cos(a); w[i] = std::sin(a);
            acc += len(P(m, B[(i + 1) % N]) - P(m, B[i]));
        }
        for (int it = 0; it < 20000; ++it) {
            float ch = 0;
            for (int i = N; i < nl; ++i) {
                float su = 0, sw = 0;
                for (int j : nb[i]) { su += u[j]; sw += w[j]; }
                const float nu = su / nb[i].size(), nw = sw / nb[i].size();
                const float du = (nu - u[i]) * 1.8f, dw = (nw - w[i]) * 1.8f;   // over-relaxed Gauss-Seidel
                u[i] += du; w[i] += dw;
                ch = std::max(ch, std::fabs(du) + std::fabs(dw));
            }
            if (ch < 1e-6f) break;
        }
    }
    // the patch's triangles in the flat, binned for lookup
    std::vector<UvTri> tris;
    for (int f : T) {
        int l[4]; for (int k = 0; k < 4; ++k) l[k] = loc[m.F[f].v[k]];
        tris.push_back({ l[0], l[1], l[2] }); tris.push_back({ l[0], l[2], l[3] });
    }
    const int G = std::max(4, int(std::sqrt(double(tris.size()))));
    std::vector<std::vector<int>> bin(size_t(G) * G);
    auto cell = [&](float x) { return std::min(G - 1, std::max(0, int((x + 1.0f) * 0.5f * G))); };
    for (int t = 0; t < int(tris.size()); ++t) {
        const UvTri& tr = tris[t];
        const float x0 = std::min({ u[tr.a], u[tr.b], u[tr.c] }), x1 = std::max({ u[tr.a], u[tr.b], u[tr.c] });
        const float y0 = std::min({ w[tr.a], w[tr.b], w[tr.c] }), y1 = std::max({ w[tr.a], w[tr.b], w[tr.c] });
        for (int gx = cell(x0); gx <= cell(x1); ++gx) for (int gy = cell(y0); gy <= cell(y1); ++gy) bin[size_t(gy) * G + gx].push_back(t);
    }
    auto bary = [&](const UvTri& tr, float x, float y, float b[3]) {
        const float ax = u[tr.a], ay = w[tr.a], bx = u[tr.b], by = w[tr.b], cx = u[tr.c], cy = w[tr.c];
        const float den = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
        if (std::fabs(den) < 1e-20f) return false;
        b[0] = ((by - cy) * (x - cx) + (cx - bx) * (y - cy)) / den;
        b[1] = ((cy - ay) * (x - cx) + (ax - cx) * (y - cy)) / den;
        b[2] = 1 - b[0] - b[1];
        return true;
    };
    auto eval = [&](float x, float y) {
        Sample s; s.ok = false;
        const auto& lst = bin[size_t(cell(y)) * G + cell(x)];
        int bt = -1; float bb[3] = { 0, 0, 0 }, worst_best = -1e30f;
        for (int t : lst) {
            float b[3];
            if (!bary(tris[t], x, y, b)) continue;
            const float mn = std::min({ b[0], b[1], b[2] });
            if (mn > worst_best) { worst_best = mn; bt = t; bb[0] = b[0]; bb[1] = b[1]; bb[2] = b[2]; }
            if (mn >= 0) break;
        }
        if (bt < 0 || worst_best < -0.05f) return s;
        for (float& b : bb) b = std::max(0.0f, b);
        const float sum = bb[0] + bb[1] + bb[2];
        for (float& b : bb) b /= sum;
        const UvTri& tr = tris[bt];
        s.pos = P(m, gv[tr.a]) * bb[0] + P(m, gv[tr.b]) * bb[1] + P(m, gv[tr.c]) * bb[2];
        s.d = d[tr.a] * bb[0] + d[tr.b] * bb[1] + d[tr.c] * bb[2];
        s.par[0] = gv[tr.a]; s.par[1] = gv[tr.b]; s.par[2] = gv[tr.c];
        s.w[0] = bb[0]; s.w[1] = bb[1]; s.w[2] = bb[2];
        s.ok = true;
        return s;
    };

    // 5. rings: each column is a straight line in the flat from a point on the opening (phi, in opening vertices) to
    // the tip; a ring is the points at distance `target` along them. A horn tapers, so as a ring gets narrow a band
    // of 3-into-1 units (two poles each, spread evenly) drops columns, keeping the quads near the size they had.
    const float cx = u[tip], cy = w[tip];
    struct RP { float phi, s; Sample smp; };
    struct Ring { std::vector<RP> p; std::vector<int> units; std::vector<RP> mids; };   // units: bottom edges, 2 mids each
    std::vector<Ring> rings(1);
    for (int j = 0; j < N; ++j) {
        RP q; q.phi = float(j); q.s = 0; q.smp.pos = P(m, B[j]); q.smp.d = 0; q.smp.ok = true;
        rings[0].p.push_back(q);
    }
    auto line_at = [&](float phi, float s) {
        const int j0 = int(std::floor(phi)) % N, j1 = (j0 + 1) % N;
        const float f = phi - std::floor(phi);
        const float x0 = u[j0] * (1 - f) + u[j1] * f, y0 = w[j0] * (1 - f) + w[j1] * f;
        return eval(x0 + (cx - x0) * s, y0 + (cy - y0) * s);
    };
    auto sample = [&](float phi, float target, float hint, RP& out) {
        float lo = std::max(0.0f, hint - 0.02f), hi = lo;
        { Sample s0 = line_at(phi, lo); if (!s0.ok || s0.d >= target) lo = 0; }
        Sample sh{};
        bool found = false;
        for (int step = 0; step < 1024; ++step) {
            hi = std::min(1.0f, lo + 1.0f / 256.0f);
            sh = line_at(phi, hi);
            if (!sh.ok) return false;
            if (sh.d >= target) { found = true; break; }
            if (hi >= 1.0f) break;
            lo = hi;
        }
        if (!found) return false;
        for (int it = 0; it < 14; ++it) {   // 1/256 / 2^14: far below a vertex spacing
            const float mid = 0.5f * (lo + hi);
            Sample sm = line_at(phi, mid);
            if (!sm.ok) break;
            if (sm.d >= target) { hi = mid; sh = sm; } else lo = mid;
        }
        out.phi = phi; out.s = hi; out.smp = sh;
        return true;
    };
    auto circ = [](const std::vector<RP>& r) {
        float C = 0;
        for (size_t j = 0; j < r.size(); ++j) C += len(r[(j + 1) % r.size()].smp.pos - r[j].smp.pos);
        return C;
    };
    float dcur = 0;
    int reductions = 0;
    for (int guard = 0; guard < 4096; ++guard) {
        const std::vector<RP>& last = rings.back().p;
        const int Nb = int(last.size());
        const float C = circ(last), wb = C / Nb;
        int Nn = Nb;
        if (wb < 0.65f * h0 && Nb > 8) {
            const int want = 2 * int(std::lround(C / h0 * 0.5f));
            const int floor3 = ((Nb + 2) / 3 + 1) & ~1;   // a unit takes 3 edges: at most a third of them
            Nn = std::clamp(want, std::max(8, floor3), Nb - 2);
        }
        if (Nn == Nb && wb < 0.35f * h0) break;   // can't drop columns any more: cap it
        const float h = std::max(0.3f * h0, 0.5f * (wb + C / Nn));   // as far apart as the ring is wide: square quads
        const float target = dcur + h;
        if (target > D - 0.5f * h) break;
        Ring nr;
        bool ok = true;
        auto hint = [&](float phi) { return last[int(std::lround(phi * Nb / N)) % Nb].s; };
        for (int k = 0; k < Nn && ok; ++k) {   // first try: the columns where they were (or evenly, when dropping some)
            RP q; const float phi = Nn == Nb ? last[k].phi : float(k) * N / Nn;
            ok = sample(phi, target, hint(phi), q);
            nr.p.push_back(q);
        }
        // Then even them out by length round the ring: the flattening squeezes parts of a big patch, and straight
        // lines through a squeezed part bunch up on the surface (columns of slivers). Column 0 stays put.
        for (int pass = 0; pass < 1 && ok; ++pass) {
            std::vector<float> acc(Nn + 1, 0.0f);
            for (int k = 0; k < Nn; ++k) acc[k + 1] = acc[k] + len(nr.p[(k + 1) % Nn].smp.pos - nr.p[k].smp.pos);
            const float Ct = acc[Nn];
            if (Ct <= 0) break;
            std::vector<RP> ev(Nn);
            ev[0] = nr.p[0];
            int seg = 0;
            for (int k = 1; k < Nn && ok; ++k) {
                const float want = Ct * k / Nn;
                while (seg + 1 < Nn && acc[seg + 1] < want) ++seg;
                const float f = (want - acc[seg]) / std::max(1e-20f, acc[seg + 1] - acc[seg]);
                const float pa = nr.p[seg].phi;
                float pb = nr.p[(seg + 1) % Nn].phi;
                if (pb <= pa) pb += float(N);   // round past the start
                float phi = pa + (pb - pa) * f;
                if (phi >= float(N)) phi -= float(N);
                ok = sample(phi, target, nr.p[seg].s, ev[k]);
            }
            if (ok) nr.p = std::move(ev);
        }
        if (ok && Nn < Nb) {
            const int nu = (Nb - Nn) / 2;
            for (int k = 0; k < nu && ok; ++k) {
                // staggered band to band (golden-ratio steps), or every band's poles would line up in one column
                const int e = int((long(k) * Nb) / nu + long(std::fmod(0.618034 * reductions, 1.0) * Nb / nu)) % Nb;
                nr.units.push_back(e);
                for (int t = 1; t <= 2 && ok; ++t) {
                    RP q; const float phi = last[(e + t) % Nb].phi;
                    ok = sample(phi, dcur + 0.5f * h, last[(e + t) % Nb].s, q);
                    nr.mids.push_back(q);
                }
            }
            ++reductions;
        }
        if (!ok) {
            if (std::getenv("QDT_RGDBG")) std::printf("  ring %zu: a column ran off the patch\n", rings.size());
            break;
        }
        rings.push_back(std::move(nr));
        dcur = target;
        if (std::getenv("QDT_RGDBG")) std::printf("  ring %zu: d %.4f / %.4f, h %.4f, width %.4f -> %d columns (h0 %.4f)\n", rings.size() - 1, dcur, D, h, wb, Nn, h0);
    }
    const int K = int(rings.size()) - 1;
    if (K < 2) return done("too short for rings");
    const int Nt = int(rings.back().p.size());

    // 6. the cap: an a x b grid (a + b = N/2) whose outline is the last ring, Coons-blended in 3D from it, then
    // pushed out along the tube's axis onto the old surface. (Blending in the flat sheared it: the flattening is
    // squeezed and lopsided at the far end of a long tube. The nearest surface point doesn't do either: from inside
    // a cone that is the side wall, and the whole cap piles up against the last ring.)
    const int ca = Nt / 4, cb = Nt / 2 - ca;
    std::vector<std::vector<int>> Gv(ca + 1, std::vector<int>(cb + 1, -1));   // vertex ids (filled below)
    std::vector<std::vector<Sample>> Gs(ca + 1, std::vector<Sample>(cb + 1));
    {
        const std::vector<RP>& r = rings.back().p;
        auto bottom = [&](int s) { return &r[s]; };                       // t = 0, s = 0..ca
        auto right  = [&](int t) { return &r[ca + t]; };                  // s = ca, t = 0..cb
        auto top    = [&](int s) { return &r[ca + cb + (ca - s)]; };      // t = cb, s = ca..0
        auto left   = [&](int t) { return &r[(2 * ca + cb + (cb - t)) % Nt]; };   // s = 0, t = cb..0
        // the axis: from the middle of the last ring to the far end
        V3 mid{ 0, 0, 0 };
        for (int j = 0; j < Nt; ++j) mid = mid + r[j].smp.pos;
        mid = mid * (1.0f / Nt);
        V3 axis = P(m, gv[tip]) - mid;
        if (len(axis) < 1e-12f) return done("no axis for the cap");
        axis = axis * (1.0f / len(axis));
        // the old triangles past the last ring, less a margin: what the cap can land on
        const float dcut = dcur - 2.0f * h0;
        std::vector<int> near;
        for (int t = 0; t < int(tris.size()); ++t)
            if (std::max({ d[tris[t].a], d[tris[t].b], d[tris[t].c] }) >= dcut) near.push_back(t);
        for (int s = 1; s < ca; ++s) for (int t = 1; t < cb; ++t) {
            const float U = float(s) / ca, W = float(t) / cb;
            auto g = [](const RP* q) { return q->smp.pos; };
            const V3 x = g(bottom(s)) * (1 - W) + g(top(s)) * W + g(left(t)) * (1 - U) + g(right(t)) * U
                       - (g(bottom(0)) * ((1 - U) * (1 - W)) + g(bottom(ca)) * (U * (1 - W)) + g(top(0)) * ((1 - U) * W) + g(top(ca)) * (U * W));
            float bestd = 1e30f; Sample sm{}; sm.ok = false;
            for (int ti : near) {
                const UvTri& tr = tris[ti];
                const V3 a = P(m, gv[tr.a]), b = P(m, gv[tr.b]), cc = P(m, gv[tr.c]);
                // the line x + s * axis through the triangle (Moller-Trumbore), either way along it
                const V3 e1 = b - a, e2 = cc - a, pv = cross(axis, e2);
                const float det = dot(e1, pv);
                if (std::fabs(det) < 1e-20f) continue;
                const V3 tv = x - a;
                const float bu = dot(tv, pv) / det;
                if (bu < -1e-4f || bu > 1 + 1e-4f) continue;
                const V3 qv = cross(tv, e1);
                const float bv = dot(axis, qv) / det;
                if (bv < -1e-4f || bu + bv > 1 + 1e-4f) continue;
                const float sl = dot(e2, qv) / det;
                const float dd = std::fabs(sl);
                if (dd >= bestd) continue;
                bestd = dd;
                const V3 q = x + axis * sl;
                // barycentrics of q in (a, b, cc)
                const V3 v0 = b - a, v1 = cc - a, v2 = q - a;
                const float d00 = dot(v0, v0), d01 = dot(v0, v1), d11 = dot(v1, v1), d20 = dot(v2, v0), d21 = dot(v2, v1);
                const float den = d00 * d11 - d01 * d01;
                float wb = den > 0 ? (d11 * d20 - d01 * d21) / den : 0, wc = den > 0 ? (d00 * d21 - d01 * d20) / den : 0;
                wb = std::clamp(wb, 0.0f, 1.0f); wc = std::clamp(wc, 0.0f, 1.0f - wb);
                sm.pos = q; sm.d = 0; sm.ok = true;
                sm.par[0] = gv[tr.a]; sm.par[1] = gv[tr.b]; sm.par[2] = gv[tr.c];
                sm.w[0] = 1 - wb - wc; sm.w[1] = wb; sm.w[2] = wc;
            }
            if (!sm.ok) return done("no surface under the cap");
            Gs[s][t] = sm;
        }
    }

    // 7. swap: old faces out, new vertices and faces in
    std::vector<int> newv;
    std::vector<int> pool(gv.begin() + N, gv.end());   // the inner vertices: their ids get used again first
    std::reverse(pool.begin(), pool.end());
    auto addw = [&](const Sample& s) {
        int v;
        if (!pool.empty()) {
            v = pool.back(); pool.pop_back();
            m.V[3 * size_t(v)] = s.pos.x; m.V[3 * size_t(v) + 1] = s.pos.y; m.V[3 * size_t(v) + 2] = s.pos.z;
            int* pp = &m.par[4 * size_t(v)];
            pp[0] = s.par[0]; pp[1] = s.par[1]; pp[2] = s.par[2]; pp[3] = -1;
            rs.reused.push_back(v);
        } else {
            v = add_vert(m, s.pos, s.par[0], s.par[1], s.par[2], -1);
        }
        for (int k = 0; k < 3; ++k) m.parw[4 * size_t(v) + k] = s.w[k];
        m.parw[4 * size_t(v) + 3] = 0;
        newv.push_back(v);
        return v;
    };
    std::vector<std::vector<int>> ids(K + 1);
    ids[0] = B;
    std::vector<std::array<int, 4>> nf;
    for (int i = 1; i <= K; ++i) {
        for (const RP& q : rings[i].p) ids[i].push_back(addw(q.smp));
        const std::vector<int>& b = ids[i - 1];
        const std::vector<int>& t = ids[i];
        const int Nb = int(b.size()), Nn = int(t.size());
        std::vector<int> mid;
        for (const RP& q : rings[i].mids) mid.push_back(addw(q.smp));
        size_t nextu = 0;
        // walk the band from its first unit (units are staggered off column 0), the top ring from the column over it
        const int e0 = rings[i].units.empty() ? 0 : rings[i].units[0];
        const int t0i = int(std::lround(double(e0) * Nn / Nb));
        int ti = t0i;
        for (int e = e0; e < e0 + Nb;) {
            auto B_ = [&](int k) { return b[k % Nb]; };
            auto T_ = [&](int k) { return t[k % Nn]; };
            if (nextu < rings[i].units.size() && rings[i].units[nextu] == e) {
                const int m1 = mid[2 * nextu], m2 = mid[2 * nextu + 1];
                nf.push_back({ B_(e), B_(e + 1), m1, T_(ti) });
                nf.push_back({ B_(e + 1), B_(e + 2), m2, m1 });
                nf.push_back({ B_(e + 2), B_(e + 3), T_(ti + 1), m2 });
                nf.push_back({ m1, m2, T_(ti + 1), T_(ti) });
                e += 3; ++nextu;
            } else {
                nf.push_back({ B_(e), B_(e + 1), T_(ti + 1), T_(ti) });
                ++e;
            }
            ++ti;
        }
        // (by construction ti - t0i == Nn: (Nb - 3u) single steps + u units)
    }
    auto ringK = [&](int j) { return ids[K][((j % Nt) + Nt) % Nt]; };
    for (int s = 0; s <= ca; ++s) { Gv[s][0] = ringK(s); Gv[s][cb] = ringK(ca + cb + (ca - s)); }
    for (int t = 0; t <= cb; ++t) { Gv[ca][t] = ringK(ca + t); Gv[0][t] = ringK(2 * ca + cb + (cb - t)); }
    for (int s = 1; s < ca; ++s) for (int t = 1; t < cb; ++t) Gv[s][t] = addw(Gs[s][t]);
    for (int s = 0; s < ca; ++s) for (int t = 0; t < cb; ++t)
        nf.push_back({ Gv[s][t], Gv[s + 1][t], Gv[s + 1][t + 1], Gv[s][t + 1] });

    // the old faces leave their corners' lists; their inside vertices are left with none
    for (int f : T) for (int k = 0; k < 4; ++k) {
        auto& l = m.vf[m.F[f].v[k]];
        l.erase(std::remove(l.begin(), l.end(), f), l.end());
    }
    std::vector<int> slots_free(T.begin(), T.end());   // ascending
    std::reverse(slots_free.begin(), slots_free.end());
    for (const auto& q4 : nf) {
        Face F;
        for (int k = 0; k < 4; ++k) F.v[k] = q4[k];
        F.n = 4; F.cm = 0xF;
        // laid as wanted: judged against its own size, so it only gets cut if a later stroke stretches it
        const float ar = qarea(P(m, q4[0]), P(m, q4[1]), P(m, q4[2]), P(m, q4[3]));
        F.ref = std::sqrt(std::max(ar, 1e-20f)); F.a0 = ar;
        int id;
        if (!slots_free.empty()) { id = slots_free.back(); slots_free.pop_back(); m.F[id] = F; }
        else { id = m.nf(); m.F.push_back(F); }
        for (int k = 0; k < 4; ++k) m.vf[q4[k]].push_back(id);
    }
    // fewer new faces than old: fill the holes from the end of the face list
    std::sort(slots_free.begin(), slots_free.end());
    while (!slots_free.empty()) {
        const int hole = slots_free.front();
        const int lastf = m.nf() - 1;
        auto it = std::find(slots_free.begin(), slots_free.end(), lastf);
        if (it != slots_free.end()) { slots_free.erase(it); m.F.pop_back(); continue; }
        slots_free.erase(slots_free.begin());
        m.F[hole] = m.F[lastf];
        for (int k = 0; k < m.F[hole].n; ++k) for (int& g : m.vf[m.F[hole].v[k]]) if (g == lastf) g = hole;
        m.F.pop_back();
    }
    rs.orphans = pool;
    rs.made = newv;
    {
        std::unordered_set<int> gone(rs.orphans.begin(), rs.orphans.end());
        region.erase(std::remove_if(region.begin(), region.end(), [&](int v) { return gone.count(v) > 0; }), region.end());
        region.insert(region.end(), newv.begin(), newv.end());
    }
    rs.rings = K; rs.columns = N; rs.cap_a = ca; rs.cap_b = cb; rs.reductions = reductions; rs.tip_columns = Nt;
    rs.faces_removed = int(T.size()); rs.faces_added = int(nf.size());
    rs.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return rs;
}


// ---- Coarsen: take out strips a stroke narrowed ----------------------------------------------------------------
// A chord = the strip of quads you get by walking across opposite sides; in a closed quad mesh it always closes on
// itself. Removing it (each rung, the side the walk crosses, shrinks to its midpoint; the strip's two rails merge)
// keeps every face a quad. Only chords that close inside the stroke, with every quad narrower than p.coarsen x its
// ref, and only if the merge leaves a valid mesh (distinct corners, one face per directed edge, valence >= 3).
namespace {
void remove_faces(Mesh& m, std::vector<int> ids) {
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    std::vector<char> dead(m.nf(), 0);
    for (int f : ids) dead[f] = 1;
    for (int f : ids) for (int k = 0; k < m.F[f].n; ++k) {
        auto& l = m.vf[m.F[f].v[k]];
        l.erase(std::remove(l.begin(), l.end(), f), l.end());
    }
    // fill holes from the end
    size_t lo = 0;
    while (lo < ids.size()) {
        const int lastf = m.nf() - 1;
        if (dead[lastf]) { m.F.pop_back(); dead.pop_back(); continue; }
        while (lo < ids.size() && (ids[lo] >= m.nf() || !dead[ids[lo]])) ++lo;
        if (lo >= ids.size()) break;
        const int hole = ids[lo++];
        m.F[hole] = m.F[lastf];
        dead[hole] = 0;
        for (int k = 0; k < m.F[hole].n; ++k) for (int& g : m.vf[m.F[hole].v[k]]) if (g == lastf) g = hole;
        m.F.pop_back(); dead.pop_back();
    }
}
}  // namespace

// Merge each vertex in `rep` (vertex -> its survivor; survivors map to themselves) and drop the faces `dead`. Checks
// first that every face left round it keeps distinct corners, one face per directed edge, closed edges, valence
// >= 3 and <= max_val at the survivors and >= 3 at the dead faces' other corners; false (nothing changed) if not.
// Survivors go to their group's middle; the others sit on them with no faces and are appended to `gone`.
static bool merge_verts(Mesh& m, const std::vector<int>& dead, const std::unordered_map<int, int>& rep,
                        std::vector<int>& gone, int max_val) {
    std::unordered_set<int> deadset(dead.begin(), dead.end());
    auto R = [&](int v) { auto it = rep.find(v); return it == rep.end() ? v : it->second; };
    std::unordered_set<int> aff;
    for (auto& [x, _] : rep) for (int f : m.vf[x]) if (!deadset.count(f)) aff.insert(f);
    std::unordered_map<long long, int> dir;
    std::unordered_map<int, int> val;
    for (int f : aff) {
        const Face& F = m.F[f];
        int r[8];
        for (int k = 0; k < F.n; ++k) r[k] = R(F.v[k]);
        for (int k = 0; k < F.n; ++k) for (int l = k + 1; l < F.n; ++l) if (r[k] == r[l]) return false;
        for (int k = 0; k < F.n; ++k) {
            if (++dir[(long long)r[k] << 32 | (unsigned)r[(k + 1) % F.n]] > 1) return false;
            if (rep.count(F.v[k])) ++val[r[k]];
        }
    }
    for (auto& [e, n] : dir) {
        const int a = int(e >> 32), b = int(e & 0xffffffff);
        const bool touches = (rep.count(a) && R(a) == a) || (rep.count(b) && R(b) == b);
        if (touches && !dir.count((long long)b << 32 | (unsigned)a)) return false;   // an edge left open
    }
    for (auto& [v, n] : val) if (n < 3 || n > max_val) return false;
    for (int f : dead) for (int k = 0; k < m.F[f].n; ++k) {
        const int v = m.F[f].v[k];
        if (rep.count(v)) continue;
        int left = 0;
        for (int g : m.vf[v]) left += !deadset.count(g);
        if (left < 3) return false;
    }
    // apply
    std::unordered_map<int, std::pair<V3, int>> mid;
    for (auto& [x, r] : rep) { auto& e = mid[r]; e.first = e.first + P(m, x); ++e.second; }
    for (auto& [r, e] : mid) {
        const V3 c = e.first * (1.0f / e.second);
        m.V[3 * size_t(r)] = c.x; m.V[3 * size_t(r) + 1] = c.y; m.V[3 * size_t(r) + 2] = c.z;
    }
    for (auto& [x, r] : rep) if (r != x) for (int k = 0; k < 3; ++k) m.V[3 * size_t(x) + k] = m.V[3 * size_t(r) + k];
    for (int f : aff) { Face& F = m.F[f]; for (int k = 0; k < F.n; ++k) F.v[k] = R(F.v[k]); }
    for (auto& [x, _] : rep) m.vf[x].clear();
    for (int f : aff) for (int k = 0; k < m.F[f].n; ++k) if (rep.count(m.F[f].v[k])) m.vf[m.F[f].v[k]].push_back(f);
    remove_faces(m, dead);   // also takes them off the other corners' lists
    for (auto& [x, r] : rep) if (r != x) gone.push_back(x);
    return true;
}

static void coarsen(Mesh& m, std::vector<int>& region, const Params& p, PenUp& st) {
    const auto t0 = std::chrono::steady_clock::now();
    std::unordered_set<int> rset(region.begin(), region.end());
    auto allowed = [&](int f) {
        const Face& F = m.F[f];
        if (F.n != 4) return false;
        for (int k = 0; k < 4; ++k) if (rset.count(F.v[k])) return true;
        return false;
    };
    auto L = [&](int a, int b) { return len(P(m, a) - P(m, b)); };
    // how narrow face f is across the rung pair (sides d, d+2), against its size before any stroke
    auto narrow = [&](int f, int d) {
        const Face& F = m.F[f];
        const float w = 0.5f * (L(F.v[d & 3], F.v[(d + 1) & 3]) + L(F.v[(d + 2) & 3], F.v[(d + 3) & 3]));
        return w / std::max(F.ref, 1e-20f);
    };
    std::unordered_set<long> tried;   // (face, direction) chords already refused this pass
    // the strip as a whole must be under p.coarsen; one quad of it may be wider, up to this (contraction is uneven)
    const float cap = std::max(p.coarsen, 0.8f);
    for (int round = 0; round < 256; ++round) {
        std::vector<std::pair<float, std::pair<int, int>>> cand;
        {
            std::unordered_set<int> fs;
            for (int v : region) for (int f : m.vf[v]) fs.insert(f);
            for (int f : fs) {
                if (!allowed(f)) continue;
                for (int d = 0; d < 2; ++d) {
                    const float r = narrow(f, d);
                    if (r < p.coarsen && !tried.count(long(f) * 2 + d)) cand.push_back({ r, { f, d } });
                }
            }
        }
        if (cand.empty()) break;
        std::sort(cand.begin(), cand.end());
        bool did = false;
        for (const auto& cd : cand) {
            const int f0 = cd.second.first, d0 = cd.second.second;
            // walk the chord
            std::vector<int> qf, qd;
            std::unordered_set<int> seen;
            int cur = f0, din = d0;
            bool ok = true;
            float sum = 0;
            for (;;) {
                const float nw = allowed(cur) ? narrow(cur, din) : 1e9f;
                if (!allowed(cur) || seen.count(cur) || nw >= cap || qf.size() > 4000) {
                    ok = false; break;
                }
                seen.insert(cur); qf.push_back(cur); qd.push_back(din); sum += nw;
                const Face& F = m.F[cur];
                const int ex = (din + 2) & 3;
                int sb;
                const int g = across(m, cur, F.v[ex], F.v[(ex + 1) & 3], sb);
                if (g < 0) { ok = false; break; }
                if (g == f0) {
                    ok = sb == d0 && sum / qf.size() < p.coarsen;
                    break;
                }
                cur = g; din = sb;
            }
            if (!ok) {
                for (size_t i = 0; i < qf.size(); ++i) tried.insert(long(qf[i]) * 2 + (qd[i] & 1));
                tried.insert(long(f0) * 2 + d0);
                ++st.chords_refused;
                continue;
            }
            // merge each rung's ends (union-find; rungs can share a vertex where the chord passes a pole)
            std::unordered_map<int, int> uf;
            std::function<int(int)> find = [&](int x) { auto it = uf.find(x); if (it == uf.end()) { uf[x] = x; return x; } if (it->second == x) return x; return it->second = find(it->second); };
            for (size_t i = 0; i < qf.size(); ++i) {
                const Face& F = m.F[qf[i]];
                const int a = find(F.v[qd[i] & 3]), b = find(F.v[(qd[i] + 1) & 3]);
                if (a != b) uf[std::max(a, b)] = std::min(a, b);   // the oldest id survives
            }
            // a rail must not fold onto itself
            bool valid = true;
            for (size_t i = 0; i < qf.size() && valid; ++i) {
                const Face& F = m.F[qf[i]];
                valid = find(F.v[qd[i] & 3]) != find(F.v[(qd[i] + 2) & 3]);
            }
            std::unordered_map<int, int> rep;
            if (valid) for (auto& [x, _] : uf) rep[x] = find(x);
            if (!valid || !merge_verts(m, qf, rep, st.gone, 6)) {
                for (size_t i = 0; i < qf.size(); ++i) tried.insert(long(qf[i]) * 2 + (qd[i] & 1));
                ++st.chords_refused;
                continue;
            }
            for (auto& [x, r] : rep) if (r != x) rset.erase(x);
            ++st.chords; st.chord_quads += int(qf.size());
            did = true;
            tried.clear();
            break;
        }
        if (!did) break;
    }
    // Then single quads shrunk both ways (a bulb smoothed into a cone point: every strip through there runs out of
    // the stroke): merge two opposite corners. Makes a pole trio (3-6-3 on a plain grid) that square-up relaxes.
    // Off by default: it clears the bunching but leaves pole clumps (valence 6 too) at a smoothed-away tip.
    const float tiny = p.coarsen * 0.8f;
    for (int round = 0; p.coarsen_corners && round < 4096; ++round) {
        std::vector<std::pair<float, int>> cand;
        {
            std::unordered_set<int> fs;
            for (int v : region) if (rset.count(v)) for (int f : m.vf[v]) fs.insert(f);
            for (int f : fs) {
                if (!allowed(f)) continue;
                const float r = std::max(narrow(f, 0), narrow(f, 1));
                if (r < tiny && !tried.count(long(f) * 2 + 1000000000L)) cand.push_back({ r, f });
            }
        }
        if (cand.empty()) break;
        std::sort(cand.begin(), cand.end());
        bool did = false;
        for (const auto& cd : cand) {
            const int f = cd.second;
            const Face& F = m.F[f];
            // the pair whose merge makes the lower valence; on a tie the shorter diagonal
            const int va = int(m.vf[F.v[0]].size() + m.vf[F.v[2]].size()), vb = int(m.vf[F.v[1]].size() + m.vf[F.v[3]].size());
            const float da = L(F.v[0], F.v[2]), db = L(F.v[1], F.v[3]);
            const int k = (va < vb || (va == vb && da <= db)) ? 0 : 1;
            const int a = F.v[k], c = F.v[k + 2];
            std::unordered_map<int, int> rep{ { a, std::min(a, c) }, { c, std::min(a, c) } };
            if (!merge_verts(m, { f }, rep, st.gone, 6)) {
                tried.insert(long(f) * 2 + 1000000000L);
                ++st.chords_refused;
                continue;
            }
            rset.erase(std::max(a, c));
            ++st.diag; did = true;
            tried.clear();
            break;
        }
        if (!did) break;
    }
    if (!st.gone.empty()) {
        std::unordered_set<int> g(st.gone.begin(), st.gone.end());
        region.erase(std::remove_if(region.begin(), region.end(), [&](int v) { return g.count(v) > 0; }), region.end());
    }
    st.ms_coarsen = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

#if !defined(QDT_STANDALONE) || defined(QDT_LOCAL_LAY)
// ---- Local Patch Layout at pen-up (C5) --------------------------------------------------------------------------
// The stretched quads, each piece grown to a rectangle of the grid, laid again by patch_layout's local lay. It works
// on a cut-out: the stretched quads and enough rings round them for the rectangle; the result's laid quads replace
// the region's in m the way a tube regrid's do (old inside ids first, the rest appended, each new vertex's parents
// the old triangle it was laid on, for colour / mask / density).
// The chop's blocks (patch_layout::local_chop_region), laid a wave at a time: blocks that share a vertex never go in
// the same wave (the shared point would pinch the border), and a mirrored block goes in its twin's wave so the two
// are laid once and copied. A wall between two laid blocks is old edges the stroke stretched, and a lay keeps its
// border as it is, so first each such edge gets points added along the surface its end normals describe, as many as
// bring it back to its length before the stroke (one block's border must stay even: a wall's total is). Each wave
// then lays on the last one's output, the waves before it kept, so neighbours meet on the same points.
static uint64_t tri_order_key(int a, int b, int c) {   // a triangle, any rotation
    int v[3] = { a, b, c }; const int r = int(std::min_element(v, v + 3) - v);
    return (uint64_t(uint32_t(v[r])) << 42) ^ (uint64_t(uint32_t(v[(r + 1) % 3])) << 21) ^ uint64_t(uint32_t(v[(r + 2) % 3]));
}
// The lay's own "bad" (patch_layout::quad_shape): stretched past 2:1 (side pairs) or a corner more than 35 degrees off square.
static bool quad_bad(const V3 q[4]) {
    float e[4];
    for (int k = 0; k < 4; ++k) e[k] = len(q[(k + 1) % 4] - q[k]);
    const float a = e[0] + e[2], b = e[1] + e[3];
    if (std::max(a, b) > 2.f * std::max(1e-30f, std::min(a, b))) return true;
    for (int k = 0; k < 4; ++k) {
        const V3 u = q[(k + 1) % 4] - q[k], v = q[(k + 3) % 4] - q[k];
        const float nu = len(u), nv = len(v);
        if (nu < 1e-30f || nv < 1e-30f) return true;
        if (std::fabs(dot(u, v) / (nu * nv)) > 0.5736f) return true;   // cos(55): off square by more than 35
    }
    return false;
}

static bool lay_blocks(const patch_layout::LocalMesh& sub, const std::vector<std::vector<char>>& rects,
                       const std::vector<int>& gv, const std::vector<float>& pre, int nold, const Params& p, bool tips,
                       const std::vector<signed char>& tbad, std::chrono::steady_clock::time_point t_start,
                       patch_layout::LocalMesh& out, patch_layout::LocalStats& lst, std::string& why) {
    const int nt = int(sub.F.size() / 3), nv = int(sub.V.size() / 3), nr = int(rects.size());
    // per triangle its block; overlapping rectangles (two pieces' margins) merge and lay as one
    std::vector<int> uf(static_cast<size_t>(nr));
    for (int r = 0; r < nr; ++r) uf[size_t(r)] = r;
    std::function<int(int)> root = [&](int r) { return uf[size_t(r)] == r ? r : uf[size_t(r)] = root(uf[size_t(r)]); };
    std::vector<int> rid(size_t(nt), -1);
    for (int r = 0; r < nr; ++r) for (int t = 0; t < nt; ++t) if (rects[size_t(r)][size_t(t)]) {
        if (rid[size_t(t)] < 0) rid[size_t(t)] = r; else uf[size_t(root(r))] = root(rid[size_t(t)]);
    }
    for (int& r : rid) if (r >= 0) r = root(r);
    auto SV = [&](int v) { return V3{ float(sub.V[3 * size_t(v)]), float(sub.V[3 * size_t(v) + 1]), float(sub.V[3 * size_t(v) + 2]) }; };
    // walls: edges with a different block each side, and how many pieces each becomes
    std::unordered_map<uint64_t, int> he;
    auto ek = [](int x, int y) { return (uint64_t(uint32_t(x)) << 32) | uint32_t(y); };
    for (int t = 0; t < nt; ++t) for (int k = 0; k < 3; ++k) he[ek(sub.F[3 * t + k], sub.F[3 * t + (k + 1) % 3])] = t;
    struct Wall { int a, b, n; float ratio; };   // a < b
    std::unordered_map<uint64_t, size_t> wall_of;
    std::vector<Wall> walls;
    std::map<std::pair<int, int>, std::vector<size_t>> by_pair;
    for (int t = 0; t < nt; ++t) for (int k = 0; k < 3; ++k) {
        const int a = sub.F[3 * t + k], b = sub.F[3 * t + (k + 1) % 3];
        if (a > b) continue;
        auto it = he.find(ek(b, a));
        if (it == he.end()) continue;
        const int r0 = rid[size_t(t)], r1 = rid[size_t(it->second)];
        if (r0 < 0 || r1 < 0 || r0 == r1) continue;
        const float now = len(SV(b) - SV(a));
        float was = 0;
        const int ga = gv[size_t(a)], gb = gv[size_t(b)];
        if (ga >= 0 && gb >= 0 && ga < nold && gb < nold) {
            const V3 pa{ pre[3 * size_t(ga)], pre[3 * size_t(ga) + 1], pre[3 * size_t(ga) + 2] };
            const V3 pb{ pre[3 * size_t(gb)], pre[3 * size_t(gb) + 1], pre[3 * size_t(gb) + 2] };
            was = len(pb - pa);
        }
        const int n = was > 0 ? std::clamp(int(std::lround(now / was)), 1, 8) : 1;
        wall_of[ek(a, b)] = walls.size();
        by_pair[{ std::min(r0, r1), std::max(r0, r1) }].push_back(walls.size());
        walls.push_back({ a, b, n, was > 0 ? now / was : 1.f });
    }
    int added = 0;
    for (auto& kv : by_pair) {
        int extra = 0; size_t worst = kv.second[0];
        for (size_t w : kv.second) {
            extra += walls[w].n - 1;
            if (walls[w].ratio / walls[w].n > walls[worst].ratio / walls[worst].n) worst = w;
        }
        if (extra & 1) { walls[worst].n++; ++extra; }
        added += extra;
    }
    if (std::getenv("CHISEL_CHOP_DEBUG")) for (const Wall& W : walls) if (W.n > 1) {
        const V3 c = (SV(W.a) + SV(W.b)) * 0.5f;
        std::printf("[chop-debug] wall %+.4f %.4f %.4f n %d ratio %.3f\n", c.x, c.y, c.z, W.n, W.ratio);
    }
    // the points: a cubic from a to b leaving each end along its tangent plane (normals: the triangles round it)
    patch_layout::LocalMesh s = sub;
    std::vector<V3> vn(size_t(nv), V3{ 0, 0, 0 });
    for (int t = 0; t < nt; ++t) {
        const int a = sub.F[3 * t], b = sub.F[3 * t + 1], c = sub.F[3 * t + 2];
        const V3 n = cross(SV(b) - SV(a), SV(c) - SV(a));
        vn[size_t(a)] = vn[size_t(a)] + n; vn[size_t(b)] = vn[size_t(b)] + n; vn[size_t(c)] = vn[size_t(c)] + n;
    }
    std::vector<std::vector<int>> pts(walls.size());   // from a to b
    for (size_t w = 0; w < walls.size(); ++w) {
        const Wall& W = walls[w];
        if (W.n < 2) continue;
        const V3 pa = SV(W.a), pb = SV(W.b), d = pb - pa;
        const float L = len(d);
        const V3 na = unit(vn[size_t(W.a)]), nb = unit(vn[size_t(W.b)]);
        V3 ta = d - na * dot(d, na), tb = d - nb * dot(d, nb);
        ta = len(ta) > 1e-12f ? unit(ta) * L : d; tb = len(tb) > 1e-12f ? unit(tb) * L : d;
        for (int i = 1; i < W.n; ++i) {
            const float u = float(i) / float(W.n), u2 = u * u, u3 = u2 * u;
            const V3 x = pa * (2 * u3 - 3 * u2 + 1) + ta * (u3 - 2 * u2 + u) + pb * (-2 * u3 + 3 * u2) + tb * (u3 - u2);
            pts[w].push_back(int(s.V.size() / 3));
            s.V.push_back(x.x); s.V.push_back(x.y); s.V.push_back(x.z);
        }
    }
    // each face on a split wall (a quad: both its triangles, so which diagonal it had doesn't matter and mirrored
    // twins stay twins): its outline with the points in, fanned round its middle
    std::vector<int> srid = rid;
    std::vector<int> mate; patch_layout::local_mates(sub, mate);
    for (int t = 0; t < nt; ++t) {
        const int u = mate[size_t(t)];
        if (u >= 0 && u < t) continue;
        std::vector<int> corner;
        if (u >= 0) {   // the quad's corners in order, as patch_local's QuadView takes them
            const int d = sub.quad_diag[size_t(t)];
            const int32_t* a = &sub.F[3 * size_t(t)];
            int x = -1;
            for (int k = 0; k < 3; ++k) { const int w = sub.F[3 * size_t(u) + k]; if (w != a[d] && w != a[(d + 1) % 3]) x = w; }
            corner = { a[(d + 1) % 3], a[(d + 2) % 3], a[d], x };
        } else corner = { sub.F[3 * size_t(t)], sub.F[3 * size_t(t) + 1], sub.F[3 * size_t(t) + 2] };
        std::vector<int> poly;
        bool split = false;
        for (size_t k = 0; k < corner.size(); ++k) {
            const int a = corner[k], b = corner[(k + 1) % corner.size()];
            poly.push_back(a);
            auto it = wall_of.find(ek(std::min(a, b), std::max(a, b)));
            if (it == wall_of.end() || pts[it->second].empty()) continue;
            split = true;
            const auto& P = pts[it->second];
            if (a < b) poly.insert(poly.end(), P.begin(), P.end()); else poly.insert(poly.end(), P.rbegin(), P.rend());
        }
        if (!split) continue;
        V3 c{ 0, 0, 0 };
        for (int v : poly) c = c + V3{ float(s.V[3 * size_t(v)]), float(s.V[3 * size_t(v) + 1]), float(s.V[3 * size_t(v) + 2]) };
        c = c * (1.f / float(poly.size()));
        const int cv = int(s.V.size() / 3);
        s.V.push_back(c.x); s.V.push_back(c.y); s.V.push_back(c.z);
        for (size_t i = 0; i < poly.size(); ++i) {
            const int f3[3] = { poly[i], poly[(i + 1) % poly.size()], cv };
            const int slot = i == 0 ? t : (i == 1 && u >= 0) ? u : -1;   // the face's own slots first
            if (slot >= 0) { for (int k = 0; k < 3; ++k) s.F[3 * size_t(slot) + k] = f3[k]; s.quad_diag[size_t(slot)] = 0xFF; continue; }
            s.F.insert(s.F.end(), f3, f3 + 3); s.quad_diag.push_back(0xFF); srid.push_back(rid[size_t(t)]);
        }
    }
    const int ns = int(s.F.size() / 3), nsv = int(s.V.size() / 3);
    // blocks: their triangles by key, who touches whom, mirror twins, waves
    std::vector<int> gid(size_t(nr), -1);
    int ng = 0;
    for (int t = 0; t < ns; ++t) if (srid[size_t(t)] >= 0 && gid[size_t(srid[size_t(t)])] < 0) gid[size_t(srid[size_t(t)])] = ng++;
    std::unordered_map<uint64_t, int> key_g;
    std::vector<V3> cen(size_t(ng), V3{ 0, 0, 0 });
    std::vector<int> cnt(size_t(ng), 0);
    std::vector<std::vector<int>> vg(static_cast<size_t>(nsv));
    double esum = 0; int ecnt = 0;
    for (int t = 0; t < ns; ++t) {
        if (srid[size_t(t)] < 0) continue;
        const int g = gid[size_t(srid[size_t(t)])];
        const int a = s.F[3 * t], b = s.F[3 * t + 1], c = s.F[3 * t + 2];
        key_g[tri_order_key(a, b, c)] = g;
        for (int v : { a, b, c }) {
            const V3 x{ float(s.V[3 * size_t(v)]), float(s.V[3 * size_t(v) + 1]), float(s.V[3 * size_t(v) + 2]) };
            cen[size_t(g)] = cen[size_t(g)] + x; ++cnt[size_t(g)];
            if (std::find(vg[size_t(v)].begin(), vg[size_t(v)].end(), g) == vg[size_t(v)].end()) vg[size_t(v)].push_back(g);
        }
        esum += len(SV(b) - SV(a)) * (a < nv && b < nv); ecnt += a < nv && b < nv;
    }
    for (int g = 0; g < ng; ++g) cen[size_t(g)] = cen[size_t(g)] * (1.f / float(std::max(1, cnt[size_t(g)])));
    // each block's quads as the stroke left them, and how many of those were bad (triangles, two to a quad)
    std::vector<int> raw_n(size_t(ng), 0), raw_bad(size_t(ng), 0);
    for (int t = 0; t < nt; ++t) {
        if (rid[size_t(t)] < 0 || tbad[size_t(t)] < 0 || gid[size_t(rid[size_t(t)])] < 0) continue;
        const int g = gid[size_t(rid[size_t(t)])];
        ++raw_n[size_t(g)]; raw_bad[size_t(g)] += tbad[size_t(t)];
    }
    std::vector<std::vector<char>> touch(size_t(ng), std::vector<char>(size_t(ng), 0));
    for (const auto& l : vg) for (int x : l) for (int y : l) if (x != y) touch[size_t(x)][size_t(y)] = 1;
    const float tol = 2.f * float(esum / std::max(1, ecnt));
    std::vector<int> twin(size_t(ng), -1);
    if (p.local_mirror) for (int g = 0; g < ng; ++g) {
        const V3 mc{ -cen[size_t(g)].x, cen[size_t(g)].y, cen[size_t(g)].z };
        float bd = tol; int bt = -1;
        for (int h = 0; h < ng; ++h) { const float d = len(cen[size_t(h)] - mc); if (d < bd) { bd = d; bt = h; } }
        twin[size_t(g)] = bt;
    }
    std::vector<int> colour(size_t(ng), -1);
    int nwaves = 0;
    for (int g = 0; g < ng; ++g) {
        if (colour[size_t(g)] >= 0) continue;
        int tw = twin[size_t(g)];
        if (tw == g || (tw >= 0 && (twin[size_t(tw)] != g || colour[size_t(tw)] >= 0 || touch[size_t(g)][size_t(tw)]))) tw = -1;
        for (int c = 0;; ++c) {
            bool clash = false;
            for (int h = 0; h < ng && !clash; ++h)
                clash = colour[size_t(h)] == c && (touch[size_t(g)][size_t(h)] || (tw >= 0 && touch[size_t(tw)][size_t(h)]));
            if (clash) continue;
            colour[size_t(g)] = c; if (tw >= 0) colour[size_t(tw)] = c;
            nwaves = std::max(nwaves, c + 1);
            break;
        }
    }
    std::printf("[quad-dyntopo]   chop: %d blocks, %zu wall edges, %d points added on them, %d waves\n", ng, walls.size(), added, nwaves);
    // the waves
    patch_layout::LocalMesh cur = std::move(s);
    lst = patch_layout::LocalStats();
    double stretch_w = 0, size_w = 0, last_wave_ms = 0;
    for (int c = 0; c < nwaves; ++c) {
        // the time limit: a wave costs about what the last one did (they all lay on the whole cut-out)
        const auto tw = std::chrono::steady_clock::now();
        const double used = std::chrono::duration<double, std::milli>(tw - t_start).count();
        if (p.local_budget_ms > 0 && used + last_wave_ms > p.local_budget_ms) {
            char b[160];
            std::snprintf(b, sizeof b, "out of time before wave %d of %d (%.0f ms used, the last wave took %.0f, limit %.0f)",
                          c, nwaves, used, last_wave_ms, double(p.local_budget_ms));
            why = b; return false;
        }
        const int ntc = int(cur.F.size() / 3);
        std::vector<char> in_w(size_t(ntc), 0);
        int nin = 0;
        for (int t = 0; t < ntc; ++t) {
            auto it = key_g.find(tri_order_key(cur.F[3 * t], cur.F[3 * t + 1], cur.F[3 * t + 2]));
            if (it != key_g.end() && colour[size_t(it->second)] == c) { in_w[size_t(t)] = 1; ++nin; }
        }
        if (!nin) continue;
        int wraw = 0, wraw_bad = 0;
        for (int g = 0; g < ng; ++g) if (colour[size_t(g)] == c) { wraw += raw_n[size_t(g)]; wraw_bad += raw_bad[size_t(g)]; }
        patch_layout::LocalBorder b;
        if (!patch_layout::local_border(cur, in_w, b) || !b.ok) { why = "wave " + std::to_string(c) + " border: " + b.why; return false; }
        patch_layout::LocalOptions o;
        o.detail = 1.0 / (double(p.local_size) * p.local_size);
        o.sized = 6;   // grade from B's cells to the lay's over 6 rings, not squeezed into the rows by B
        if (!tips) { o.tip_deficit = 0; o.iron = 0; }   // ironing is for a pull's jagged sides: on a ridge or a Clay wall the creases ARE the shape
        o.trace = false;
        patch_layout::LocalMesh o_w; patch_layout::LocalStats s_w;
        bool ok;
        if (p.local_mirror) { patch_layout::MirrorStats msx; ok = patch_layout::local_lay_mirrored(cur, in_w, b, o, o_w, s_w, msx); }
        else ok = patch_layout::local_lay(cur, in_w, b, o, o_w, s_w);
        if (!ok || s_w.quads <= 0) { why = "wave " + std::to_string(c) + " lay: " + (s_w.why.empty() ? std::string("nothing laid") : s_w.why); return false; }
        std::printf("[quad-dyntopo]   chop wave %d: %d quads, %d tips, %d rings, %d poles inside, stretch %.2f/%.2f, lean %.0f/%.0f (median/p90), %d bad (%.0f%%; the stroke left %.0f%% of its %d bad)\n",
                    c, s_w.quads, s_w.tips, s_w.rings, s_w.poles_in, s_w.stretch_med, s_w.stretch_p90, s_w.lean_med, s_w.lean_p90, s_w.bad,
                    100.0 * s_w.bad / std::max(1, s_w.quads), 100.0 * wraw_bad / std::max(1, wraw), wraw / 2);
        if (p.local_bad > 0 && s_w.bad >= 8 && s_w.bad > p.local_bad * s_w.quads
            && !(wraw > 0 && double(s_w.bad) / s_w.quads <= p.local_better * double(wraw_bad) / wraw)) {
            why = "wave " + std::to_string(c) + " came out " + std::to_string(s_w.bad) + " of " + std::to_string(s_w.quads) + " quads bad";
            return false;
        }
        lst.quads += s_w.quads; lst.tips += s_w.tips; lst.rings += s_w.rings; lst.poles_in += s_w.poles_in; lst.bad += s_w.bad;
        stretch_w += s_w.stretch_med * s_w.quads; size_w += s_w.size_med * s_w.quads;
        cur = std::move(o_w);
        last_wave_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tw).count();
    }
    lst.stretch_med = stretch_w / std::max(1, lst.quads); lst.size_med = size_w / std::max(1, lst.quads);
    out = std::move(cur);
    return true;
}

// t_start: when the pen-up's first try began (the time limit covers the retries too)
static int g_dump_lay = -1;   // the lay dump this pen-up wrote (CHISEL_QDT_DUMP), for its -final.obj
static RegridStats local_relay(Mesh& m, std::vector<int>& region, const std::vector<float>& pre, const Params& p,
                               std::chrono::steady_clock::time_point t_start) {
    RegridStats rs;
    const auto t0 = std::chrono::steady_clock::now();
    auto over_budget = [&] {
        return p.local_budget_ms > 0
            && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_start).count() > p.local_budget_ms;
    };
    auto done = [&](const std::string& why) {
        rs.note = why; rs.why = "local lay";
        rs.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return rs;
    };
    const int nold = int(pre.size() / 3);
    auto PP = [&](int v) { return V3{ pre[3 * size_t(v)], pre[3 * size_t(v) + 1], pre[3 * size_t(v) + 2] }; };
    auto qarea = [](V3 a, V3 b, V3 c, V3 d) { return 0.5f * len(cross(c - a, d - b)); };
    auto nbr = [&](int f, int k) { int sb; const Face& F = m.F[f]; return across(m, f, F.v[k], F.v[(k + 1) % F.n], sb); };
    // 1. the stretched quads (as the tube regrid picks them: a corner touched, every corner old, area past growth)
    std::unordered_set<int> rset(region.begin(), region.end());
    std::unordered_set<int> regf;
    for (int v : region) for (int f : m.vf[v]) regf.insert(f);
    std::vector<char> inT(m.nf(), 0);
    int nT = 0;
    // the size the lay aims at: the quads round the stroke (untouched, sharing a corner with a touched one), as the
    // lay sizes against its border, x local_size^2. Not the whole mesh's: quad size varies across a model by 2x.
    float big = 0, big_el = 0, med_area = 0;
    int n_grew = 0, n_drawn = 0, n_big = 0, n_long = 0, n_squeezed = 0;
    float squeeze = p.local_squeeze;
    if (const char* e = std::getenv("CHISEL_QDT_SQUEEZE")) squeeze = float(std::atof(e));
    if (p.local_abs > 0) {
        std::vector<float> ar;
        std::unordered_set<int> seen;
        for (int f : regf) {
            const Face& F = m.F[f];
            for (int k = 0; k < F.n; ++k) {
                if (rset.count(F.v[k])) continue;
                for (int g : m.vf[F.v[k]]) {
                    if (regf.count(g) || !seen.insert(g).second) continue;
                    const Face& G = m.F[g];
                    if (G.n == 4) ar.push_back(qarea(P(m, G.v[0]), P(m, G.v[1]), P(m, G.v[2]), P(m, G.v[3])));
                }
            }
        }
        if (ar.size() >= 8) {
            std::nth_element(ar.begin(), ar.begin() + ar.size() / 2, ar.end());
            med_area = ar[ar.size() / 2];
            big = p.local_abs * p.local_size * p.local_size * ar[ar.size() / 2];
            big_el = p.local_abs + 0.7f;
        }
    }
    // How drawn out a quad is: its long side pair over its short one, or its long diagonal over its short one,
    // whichever is worse. Sides alone miss a stretch that runs corner to corner: the squares go diamonds with four
    // equal sides (the front of a pulled neck, 2026-12-08, never re-laid).
    auto elong = [](V3 a, V3 b, V3 c, V3 d) {
        const float s0 = len(b - a) + len(c - d), s1 = len(c - b) + len(d - a);
        const float d0 = len(c - a), d1 = len(d - b);
        return std::max(std::max(s0, s1) / std::max(1e-12f, std::min(s0, s1)),
                        std::max(d0, d1) / std::max(1e-12f, std::min(d0, d1)));
    };
    for (int f : regf) {
        const Face& F = m.F[f];
        if (F.n != 4) continue;
        bool ok = true, any = false;
        for (int k = 0; k < 4; ++k) { ok &= F.v[k] < nold; any |= rset.count(F.v[k]) > 0; }
        if (!ok || !any) continue;
        const float a0 = qarea(PP(F.v[0]), PP(F.v[1]), PP(F.v[2]), PP(F.v[3]));
        const float a1 = qarea(P(m, F.v[0]), P(m, F.v[1]), P(m, F.v[2]), P(m, F.v[3]));
        if (a0 > 0 && a1 > p.regrid_growth * a0) { inT[f] = 1; ++nT; ++n_grew; continue; }
        // ...or squeezed small outright, a little more each stroke (two Draw lobes pushed into the valley between
        // them: no single stroke halved a quad, the valley ended up a crumpled knot, 2026-12-14): under a quarter
        // of the median quad round the stroke, and this stroke shrank it by 10%.
        if (squeeze > 0 && med_area > 0 && a1 < 0.5f * med_area && (a1 * squeeze < a0 || (a1 < 0.25f * med_area && a1 < 0.9f * a0))) {
            inT[f] = 1; ++nT; ++n_squeezed; continue;
        }
        // or drawn out one way and squeezed the other (the rim of a dome where a ridge crosses earlier ones: the
        // area hardly grows, the quads go 2:1)
        if (p.local_elong > 0) {
            const float e0 = elong(PP(F.v[0]), PP(F.v[1]), PP(F.v[2]), PP(F.v[3]));
            const float e1 = elong(P(m, F.v[0]), P(m, F.v[1]), P(m, F.v[2]), P(m, F.v[3]));
            if (e1 > p.local_elong * e0 && e1 > 1.8f) { inT[f] = 1; ++nT; ++n_drawn; continue; }
        }
        if (big > 0) {
            const float el = elong(P(m, F.v[0]), P(m, F.v[1]), P(m, F.v[2]), P(m, F.v[3]));
            // and this stroke added to it: a quad an earlier lay left coarse, next to finer ones, isn't stretched
            const float el0 = elong(PP(F.v[0]), PP(F.v[1]), PP(F.v[2]), PP(F.v[3]));
            if (a1 > big && a1 > 1.1f * a0) { inT[f] = 1; ++nT; ++n_big; }
            else if (el > big_el && el > 1.1f * el0) { inT[f] = 1; ++nT; ++n_long; }
        }
    }
    if (nT > 0)
        std::printf("[quad-dyntopo]   local lay: %d stretched (%d grew this stroke, %d drawn out, %d too big, %d too long, %d squeezed)\n",
                    nT, n_grew, n_drawn, n_big, n_long, n_squeezed);
    if (nT < 8) return done("nothing stretched that far");
    // a pull or not (Params::local_tip_pull): the furthest move vs the stretched area's radius, as a disc, before
    bool tips = true;
    {
        double a0 = 0, maxd = 0;
        for (int f = 0; f < m.nf(); ++f)
            if (inT[f]) a0 += qarea(PP(m.F[f].v[0]), PP(m.F[f].v[1]), PP(m.F[f].v[2]), PP(m.F[f].v[3]));
        for (int v : region) if (v < nold) maxd = std::max(maxd, double(len(P(m, v) - PP(v))));
        const double r0 = std::sqrt(a0 / 3.14159265);
        tips = r0 > 0 && maxd >= p.local_tip_pull * r0;
        std::printf("[quad-dyntopo]   local lay: horn tips %s (moved %.3f, %.2f x the stretched area's radius)\n", tips ? "on" : "off", maxd, maxd / std::max(1e-9, r0));
    }
    // 1b. Band lay (Params::local_band): the spine = where the stroke moved the surface most, binned along its main
    //     axis and smoothed; the crease's half-width = how far out it still moved things by a fifth of its most.
    //     Only for a stroke that is a line: at least twice as long as the crease is wide (a short fat dab gets the
    //     rectangle lay).
    bool band_line = false;
    std::vector<V3> spine;
    float bwp = 0, bwn = 0, bh = 0;                // the band's half-width each side; the quads' mean edge round the stroke
    V3 bs0{}, bt0{}, bs1{}, bt1{}, bsv0{}, bsv1{}, bnrm{};   // its ends: point, outward tangent, sideways (+ side)
    // distance to the spine, and which side of it (+: cross(the spine's direction, its normal))
    auto sdist2 = [&](V3 x, bool& plus) {
        float best = 1e30f; plus = true;
        for (size_t i = 0; i + 1 < spine.size(); ++i) {
            const V3 a0 = spine[i], d = spine[i + 1] - a0;
            const float t = std::max(0.f, std::min(1.f, dot(x - a0, d) / std::max(1e-30f, dot(d, d))));
            const V3 cp = a0 + d * t;
            const float dl = len(x - cp);
            if (dl < best) { best = dl; plus = dot(x - cp, cross(d, bnrm)) >= 0; }
        }
        return best;
    };
    auto sdist = [&](V3 x) { bool pl; return sdist2(x, pl); };
    auto fcent = [&](int f) { V3 c{ 0, 0, 0 }; for (int k = 0; k < m.F[f].n; ++k) c = c + P(m, m.F[f].v[k]); return c * (1.f / float(m.F[f].n)); };
    // a face in the band widened by `pad` each way (sideways and past the ends)
    auto in_band = [&](int f, float pad) {
        const V3 c = fcent(f);
        bool pl; const float d = sdist2(c, pl);
        return dot(c - bs0, bt0) <= pad && dot(c - bs1, bt1) <= pad && d <= (pl ? bwp : bwn) + pad;
    };
    if (p.local_band) {
        double dmax = 0;
        for (int v : region) if (v < nold) dmax = std::max(dmax, double(len(P(m, v) - PP(v))));
        std::vector<int> S;
        for (int v : region) if (v < nold && len(P(m, v) - PP(v)) >= 0.5 * dmax) S.push_back(v);
        double hs = 0; int hn = 0;
        for (int f : regf) if (m.F[f].n == 4) { hs += len(P(m, m.F[f].v[1]) - P(m, m.F[f].v[0])) + len(P(m, m.F[f].v[2]) - P(m, m.F[f].v[1])); hn += 2; }
        bh = float(hs / std::max(1, hn));
        if (S.size() >= 8 && bh > 0) {
            double wsum = 0; V3 c{ 0, 0, 0 };
            for (int v : S) { const float w = len(P(m, v) - PP(v)); c = c + P(m, v) * w; wsum += w; }
            c = c * float(1.0 / wsum);
            double C[3][3] = {};
            for (int v : S) {
                const float w = len(P(m, v) - PP(v)); const V3 d = P(m, v) - c; const float x[3] = { d.x, d.y, d.z };
                for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) C[i][j] += w * x[i] * x[j];
            }
            double a[3] = { 1, 0.7, 0.3 };
            for (int it = 0; it < 60; ++it) {
                double b2[3] = { 0, 0, 0 };
                for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) b2[i] += C[i][j] * a[j];
                const double l = std::sqrt(b2[0] * b2[0] + b2[1] * b2[1] + b2[2] * b2[2]);
                if (l <= 0) break;
                for (int i = 0; i < 3; ++i) a[i] = b2[i] / l;
            }
            const V3 ax{ float(a[0]), float(a[1]), float(a[2]) };
            float tmin = 1e30f, tmax = -1e30f;
            for (int v : S) { const float t = dot(P(m, v) - c, ax); tmin = std::min(tmin, t); tmax = std::max(tmax, t); }
            const int nb = std::max(2, int((tmax - tmin) / (2 * bh)));
            std::vector<V3> acc(size_t(nb), V3{ 0, 0, 0 }); std::vector<float> wb(size_t(nb), 0);
            for (int v : S) {
                const float w = len(P(m, v) - PP(v));
                const int bi = std::min(nb - 1, int((dot(P(m, v) - c, ax) - tmin) / (tmax - tmin + 1e-30f) * nb));
                acc[size_t(bi)] = acc[size_t(bi)] + P(m, v) * w; wb[size_t(bi)] += w;
            }
            for (int bi = 0; bi < nb; ++bi) if (wb[size_t(bi)] > 0) spine.push_back(acc[size_t(bi)] * (1.f / wb[size_t(bi)]));
            for (int it = 0; it < 3 && spine.size() >= 3; ++it) {
                std::vector<V3> sm = spine;
                for (size_t i = 1; i + 1 < spine.size(); ++i) sm[i] = (spine[i - 1] + spine[i] * 2.f + spine[i + 1]) * 0.25f;
                spine = sm;
            }
        }
        if (spine.size() >= 3) {
            for (int v : S) bnrm = bnrm + vnormal(m, v);
            bnrm = unit(bnrm);
            // The crease's core width (moved by 40% of the most) decides whether the stroke is a line. Each side of
            // the band then reaches as far as that side was moved by a fifth of the most, or stretched: a smile's
            // inner wall stretches further out than its outer one and was left as big flat quads (2026-12-09).
            std::vector<float> core, dp, dn;
            for (int v : region) {
                if (v >= nold) continue;
                const float mv = len(P(m, v) - PP(v));
                if (mv < 0.2 * dmax) continue;
                bool pl; const float d = sdist2(P(m, v), pl);
                (pl ? dp : dn).push_back(d);
                if (mv >= 0.4 * dmax) core.push_back(d);
            }
            for (int f : regf) if (inT[f]) { bool pl; const float d = sdist2(fcent(f), pl); (pl ? dp : dn).push_back(d); }
            auto p90 = [](std::vector<float>& x) { if (x.empty()) return 0.f; std::sort(x.begin(), x.end()); return x[x.size() * 9 / 10]; };
            const float wc = p90(core);
            bwp = std::min(p90(dp), 3 * std::max(wc, bh)) + p.local_band_w * bh;
            bwn = std::min(p90(dn), 3 * std::max(wc, bh)) + p.local_band_w * bh;
            float slen = 0; for (size_t i = 0; i + 1 < spine.size(); ++i) slen += len(spine[i + 1] - spine[i]);
            const size_t ns = spine.size(), kk = std::min<size_t>(3, ns - 1);
            bs0 = spine[0]; bt0 = unit(spine[0] - spine[kk]);
            bs1 = spine[ns - 1]; bt1 = unit(spine[ns - 1] - spine[ns - 1 - kk]);
            bsv0 = unit(cross(spine[kk] - spine[0], bnrm)); bsv1 = unit(cross(spine[ns - 1] - spine[ns - 1 - kk], bnrm));
            band_line = slen >= 4 * std::max(wc, bh);
            std::printf("[quad-dyntopo]   local lay: band along the stroke: spine %zu points, %.1f quads long, crease core %.1f quads (band each side %.1f + %.1f)%s\n",
                        spine.size(), slen / bh, wc / bh, bwp / bh, bwn / bh, band_line ? "" : ": not a line (shorter than twice its width), rectangle lay");
            if (const char* path = std::getenv("QDT_BAND_SPINE")) {   // dev: the spine as an OBJ polyline
                if (FILE* sf = std::fopen(path, "w")) {
                    for (const V3& x : spine) std::fprintf(sf, "v %g %g %g\n", x.x, x.y, x.z);
                    std::fprintf(sf, "l"); for (size_t i = 0; i < spine.size(); ++i) std::fprintf(sf, " %zu", i + 1);
                    std::fprintf(sf, "\n"); std::fclose(sf);
                }
            }
        }
    }
    // 2. the cut-out: faces within D rings of the stretched ones (D: their own depth, the margin, room to square)
    std::vector<int> ring(m.nf(), -1), fr;
    {
        std::vector<int> depth(m.nf(), -1), in;
        for (int f = 0; f < m.nf(); ++f) {
            if (!inT[f]) continue;
            bool edge = false;
            for (int k = 0; k < 4 && !edge; ++k) { const int g = nbr(f, k); edge = g < 0 || !inT[g]; }
            if (edge) { depth[f] = 0; in.push_back(f); }
        }
        int dmax = 0;
        for (size_t i = 0; i < in.size(); ++i) {
            const int f = in[i]; dmax = std::max(dmax, depth[f]);
            for (int k = 0; k < 4; ++k) { const int g = nbr(f, k); if (g >= 0 && inT[g] && depth[g] < 0) { depth[g] = depth[f] + 1; in.push_back(g); } }
        }
        // (x3: a diagonal stroke's strips have boxes whose corners stand off the stroke by about its width)
        const int D = band_line ? 6 : 3 * dmax + 2 + p.local_margin + 8;
        if (band_line) {   // the band (2 quads wider each way), flooded from the stroke's own faces, then D rings
            for (int f : regf) if (m.F[f].n == 4 && in_band(f, 2 * bh)) { ring[f] = 0; fr.push_back(f); }
            for (size_t i = 0; i < fr.size(); ++i) for (int k = 0; k < m.F[fr[i]].n; ++k) {
                const int g = nbr(fr[i], k);
                if (g >= 0 && ring[g] < 0 && in_band(g, 2 * bh)) { ring[g] = 0; fr.push_back(g); }
            }
        } else
        for (int f = 0; f < m.nf(); ++f) if (inT[f]) { ring[f] = 0; fr.push_back(f); }
        for (size_t i = 0; i < fr.size(); ++i) {
            const int f = fr[i];
            if (ring[f] >= D) continue;
            for (int k = 0; k < m.F[f].n; ++k) {
                const int g = nbr(f, k);
                if (g >= 0 && ring[g] < 0) { ring[g] = ring[f] + 1; fr.push_back(g); }
            }
        }
        // The flood crosses edges, so its rim can come back and touch itself at one corner (a figure 8): the cap
        // below needs one loop through each rim vertex and used to refuse the whole lay ("the cut-out's rim
        // pinches"), leaving a crease's crushed quads raw. Fill each touch point with the faces round it instead.
        // Faces join at ring D, the outermost, so nothing the rectangle may reach changes.
        for (int round = 0; round < 4; ++round) {
            std::unordered_map<int, int> rim_out;   // vertex -> rim edges leaving it
            for (int f : fr) {
                const Face& F = m.F[f];
                for (int k = 0; k < F.n; ++k) {
                    const int g = nbr(f, k);
                    if (g < 0 || ring[g] < 0) ++rim_out[F.v[k]];
                }
            }
            int filled = 0;
            for (const auto& kv : rim_out) {
                if (kv.second < 2) continue;
                for (int g : m.vf[size_t(kv.first)]) if (ring[g] < 0) { ring[g] = D; fr.push_back(g); ++filled; }
            }
            if (!filled) break;
            std::printf("[quad-dyntopo]   local lay: cut-out rim touched itself, %d face(s) filled in\n", filled);
        }
    }
    patch_layout::LocalMesh sub;
    std::vector<int> gv;                                 // cut-out vertex -> m vertex
    std::unordered_map<int, int> loc;
    std::vector<int> tface;                              // cut-out triangle -> m face
    auto lv = [&](int v) {
        auto it = loc.find(v);
        if (it != loc.end()) return it->second;
        const int id = int(gv.size()); loc.emplace(v, id); gv.push_back(v);
        for (int k = 0; k < 3; ++k) sub.V.push_back(double(m.V[3 * size_t(v) + k]));
        return id;
    };
    for (int f : fr) {
        const Face& F = m.F[f];
        int c[8], nc = 0;
        for (int k = 0; k < F.n; ++k) c[nc++] = lv(F.v[k]);
        if (F.n == 4) {   // (a b c) + (a c d), the diagonal a-c: edge 2 of the first, edge 0 of the second
            const int t[6] = { c[0], c[1], c[2], c[0], c[2], c[3] };
            sub.F.insert(sub.F.end(), t, t + 6);
            sub.quad_diag.push_back(2); sub.quad_diag.push_back(0);
            tface.push_back(f); tface.push_back(f);
        } else for (int k = 1; k + 1 < nc; ++k) {   // a waiting n-gon: lone triangles (the rectangle stops at them)
            sub.F.insert(sub.F.end(), { c[0], c[k], c[k + 1] });
            sub.quad_diag.push_back(0xFF); tface.push_back(f);
        }
    }
    // the cut-out's rim, closed by a fan round each loop's middle (the lay wants a closed mesh; these lone
    // triangles sit D rings out, past anything the rectangle can reach)
    {
        std::unordered_map<uint64_t, int> he;
        auto ek = [](int x, int y) { return (uint64_t(uint32_t(x)) << 32) | uint32_t(y); };
        const int nt0 = int(sub.F.size() / 3);
        for (int t = 0; t < nt0; ++t) for (int k = 0; k < 3; ++k) he[ek(sub.F[3 * t + k], sub.F[3 * t + (k + 1) % 3])] = t;
        std::unordered_map<int, int> nx;   // rim: the cap runs b -> a where a triangle runs a -> b
        for (int t = 0; t < nt0; ++t) for (int k = 0; k < 3; ++k) {
            const int x = sub.F[3 * t + k], y = sub.F[3 * t + (k + 1) % 3];
            if (he.count(ek(y, x))) continue;
            if (!nx.emplace(y, x).second) return done("the cut-out's rim pinches");
        }
        while (!nx.empty()) {
            std::vector<int> loop{ nx.begin()->first };
            for (;;) {
                auto it = nx.find(loop.back());
                if (it == nx.end()) return done("the cut-out's rim doesn't close");
                const int y = it->second; nx.erase(it);
                if (y == loop[0]) break;
                loop.push_back(y);
            }
            double c[3] = { 0, 0, 0 };
            for (int v : loop) for (int k = 0; k < 3; ++k) c[k] += sub.V[3 * size_t(v) + k] / double(loop.size());
            const int cv = int(sub.V.size() / 3);
            sub.V.insert(sub.V.end(), c, c + 3); gv.push_back(-1);
            for (size_t i = 0; i < loop.size(); ++i) {
                sub.F.insert(sub.F.end(), { loop[i], loop[(i + 1) % loop.size()], cv });
                sub.quad_diag.push_back(0xFF); tface.push_back(-1);
            }
        }
    }
    const int nsub = int(gv.size()), ntsub = int(sub.F.size() / 3);
    // 3. each piece of the stretched quads grown to its rectangle (or chopped into several)
    std::vector<char> in_r(size_t(ntsub), 0);
    std::vector<std::vector<char>> rects;
    bool chopped = false;
    // 3b. Band lay (Params::local_band): the band = whole quads of the cut-out within the crease's half-width of the
    //     spine (found before the cut-out, which was grown to hold it), square across at its ends.
    bool banded = false;
    std::vector<double> band_corners;   // the band's 4 corners, in order round it, for the lay (LocalOptions::corners)
    if (band_line) {
        for (const V3& x : { bs0 + bsv0 * bwp, bs0 - bsv0 * bwn, bs1 - bsv1 * bwn, bs1 + bsv1 * bwp })   // in order round it
            band_corners.insert(band_corners.end(), { double(x.x), double(x.y), double(x.z) });
        std::vector<int> tri_of_face0(m.nf(), -1);
        for (int t = 0; t < ntsub; ++t) if (tface[t] >= 0 && tri_of_face0[tface[t]] < 0) tri_of_face0[tface[t]] = t;
        int nq = 0;
        for (int f : fr) {
            if (m.F[f].n != 4 || tri_of_face0[f] < 0 || !in_band(f, 0)) continue;
            const int t = tri_of_face0[f]; in_r[size_t(t)] = in_r[size_t(t) + 1] = 1; ++nq;
        }
        // a clean edge: picked one by one by distance, the band's rim is ragged with single-quad teeth, two
        // stair steps each. Fill quads with 3+ band neighbours, drop those with 1 or less, a few rounds.
        auto inb = [&](int f) { const int t = tri_of_face0[f]; return t >= 0 && in_r[size_t(t)]; };
        for (int round = 0; round < 4; ++round) {
            std::vector<int> flip;
            for (int f : fr) {
                if (m.F[f].n != 4 || tri_of_face0[f] < 0) continue;
                int nb = 0;
                for (int k = 0; k < 4; ++k) { const int g = nbr(f, k); nb += g >= 0 && inb(g); }
                if (inb(f) ? nb <= 1 : nb >= 3) flip.push_back(f);
            }
            if (flip.empty()) break;
            for (int f : flip) { const int t = tri_of_face0[f]; const char x = in_r[size_t(t)] ? 0 : 1; in_r[size_t(t)] = in_r[size_t(t) + 1] = x; nq += x ? 1 : -1; }
        }
        std::printf("[quad-dyntopo]   local lay: band of %d quads\n", nq);
        banded = nq >= 8;
        rs.pieces = 1; rs.tubes = 1; rs.band = true;
    }
    if (!banded) {
        std::vector<int> comp(m.nf(), -1);
        std::vector<int> tri_of_face0(m.nf(), -1);
        for (int t = 0; t < ntsub; ++t) if (tface[t] >= 0 && tri_of_face0[tface[t]] < 0) tri_of_face0[tface[t]] = t;
        int ncomp = 0, nrect = 0;
        struct Piece { std::vector<std::vector<char>> rects; V3 mid; int nq; bool chopped; };
        std::vector<Piece> pieces;
        const auto qidx = patch_layout::local_quad_index(sub);   // sub doesn't change while the pieces are sized up
        int late = 0;   // pieces past the time limit: left to later strokes, unsized
        for (int s0 : fr) {
            if (!inT[s0] || comp[s0] >= 0) continue;
            std::vector<int> pc{ s0 }; comp[s0] = ncomp;
            for (size_t i = 0; i < pc.size(); ++i)
                for (int k = 0; k < 4; ++k) { const int g = nbr(pc[i], k); if (g >= 0 && inT[g] && comp[g] < 0) { comp[g] = ncomp; pc.push_back(g); } }
            ++ncomp;
            if (pc.size() < 8) continue;
            if (over_budget()) { ++late; continue; }
            // two rings more first: the sheared quads round the foot of a pull grew less than 1.5x but still lean
            {
                std::vector<char> inpc(m.nf(), 0);
                for (int f : pc) inpc[f] = 1;
                size_t lo = 0;
                for (int r = 0; r < 2; ++r) {
                    const size_t hi = pc.size();
                    for (size_t i = lo; i < hi; ++i) for (int k = 0; k < m.F[pc[i]].n; ++k) {
                        const int g = nbr(pc[i], k);
                        if (g >= 0 && !inpc[g] && ring[g] >= 0 && m.F[g].n == 4) { inpc[g] = 1; pc.push_back(g); }
                    }
                    lo = hi;
                }
            }
            // and its holes filled (a Draw ridge stretches its flanks, not its crown: the crown is a hole)
            {
                std::vector<char> inpc(m.nf(), 0), seen(m.nf(), 0);
                for (int f : pc) inpc[f] = 1;
                int far_ring = 0; for (int f : fr) far_ring = std::max(far_ring, ring[f]);
                const size_t npc = pc.size();
                for (size_t i = 0; i < npc; ++i) for (int k = 0; k < m.F[pc[i]].n; ++k) {
                    const int g0 = nbr(pc[i], k);
                    if (g0 < 0 || inpc[g0] || seen[g0] || ring[g0] < 0) continue;
                    std::vector<int> hole{ g0 }; seen[g0] = 1;
                    bool open = false;
                    for (size_t j = 0; j < hole.size(); ++j) {
                        const int g = hole[j];
                        if (ring[g] >= far_ring) open = true;
                        for (int kk = 0; kk < m.F[g].n; ++kk) {
                            const int h2 = nbr(g, kk);
                            if (h2 < 0 || ring[h2] < 0) { open = true; continue; }
                            if (!inpc[h2] && !seen[h2]) { seen[h2] = 1; hole.push_back(h2); }
                        }
                    }
                    if (!open) for (int g : hole) if (m.F[g].n == 4) { inpc[g] = 1; pc.push_back(g); }
                }
            }
            // Trace lays: a straighter outline. The piece is picked quad by quad, so its rim is a staircase of grid
            // steps, and the lay's first row has to meet every step: 59-72% of that row came out bad (lay dumps
            // 2026-12-14; rings further in 0-16%), the jagged seam. Notches (3+ sides in the piece) filled, teeth
            // (1 side or none) dropped, a few rounds, as the band lay evened its rim.
            if (p.local_trace && p.trace_counts) {
                std::vector<char> inpc(m.nf(), 0);
                for (int f : pc) inpc[f] = 1;
                int far_ring = 0; for (int f : fr) far_ring = std::max(far_ring, ring[f]);
                int added = 0, dropped = 0;
                for (int round = 0; round < 4; ++round) {
                    std::vector<int> flip;
                    for (int f : fr) {
                        if (m.F[f].n != 4 || ring[f] < 0 || ring[f] >= far_ring - 1) continue;
                        int nb = 0;
                        for (int k = 0; k < 4; ++k) { const int g = nbr(f, k); nb += g >= 0 && inpc[g]; }
                        if (inpc[f] ? nb <= 1 : nb >= 3) flip.push_back(f);
                    }
                    if (flip.empty()) break;
                    for (int f : flip) { inpc[f] = !inpc[f]; (inpc[f] ? added : dropped)++; }
                }
                if (added || dropped) {
                    pc.clear();
                    for (int f : fr) if (inpc[f]) pc.push_back(f);
                    std::printf("[quad-dyntopo]   local lay: outline evened (%d notch quads filled, %d teeth dropped)\n", added, dropped);
                }
            }
            std::vector<char> one(size_t(ntsub), 0);
            for (int f : pc) { const int t = tri_of_face0[f]; one[size_t(t)] = one[size_t(t) + 1] = 1; }
            std::string note;
            // Only rectangles of the grid get laid: a piece that isn't one (a long Draw stroke across a pole, a
            // curve) laid as it stands came out ~5x too dense and stretched 2:1. Such a piece is chopped at the
            // poles into blocks, a rectangle each; one that can't be is left to the cuts.
            std::vector<std::vector<char>> blocks;
            bool chopped_now = false;
            const bool traced = p.local_trace && p.trace_counts;
            if (traced) blocks.push_back(std::move(one));   // the trace lays any shape: the piece as it is
            else if (patch_layout::local_rect_region(sub, one, p.local_margin, note, qidx.get())) blocks.push_back(std::move(one));
            else {
                std::string chop_note = "off";
                if (!p.local_chop || !patch_layout::local_chop_region(sub, one, p.local_margin, blocks, chop_note, qidx.get())) {
                    std::printf("[quad-dyntopo]   local lay: piece of %zu quads left to the cuts (%s; chop: %s)\n", pc.size(), note.c_str(), chop_note.c_str());
                    continue;
                }
                std::printf("[quad-dyntopo]   local lay: piece of %zu quads chopped at the poles (%s)\n", pc.size(), chop_note.c_str());
                chopped_now = true;
            }
            ++nrect;
            V3 c{ 0, 0, 0 };
            for (int f : pc) for (int k = 0; k < 4; ++k) c = c + P(m, m.F[f].v[k]);
            pieces.push_back({ std::move(blocks), c * (1.f / float(4 * pc.size())), int(pc.size()), chopped_now });
        }
        // Mirror: a piece's rectangles are copied onto its twin across x = 0 (the box finder scans in grid order, and
        // a mirrored grid runs the other way round, so each side alone can come out a quad or two different and the
        // twins would no longer be laid once and copied). Faces are matched by their middles.
        if (p.local_mirror && pieces.size() > 1) {
            double hs = 0; int hn = 0;
            for (int f : fr) if (m.F[f].n == 4) { hs += len(P(m, m.F[f].v[1]) - P(m, m.F[f].v[0])); ++hn; }
            const float h = float(hs / std::max(1, hn)), tol = 0.25f * h;
            auto fmid = [&](int f) { V3 c{ 0, 0, 0 }; for (int k = 0; k < m.F[f].n; ++k) c = c + P(m, m.F[f].v[k]); return c * (1.f / float(m.F[f].n)); };
            std::unordered_map<uint64_t, std::vector<int>> grid;
            auto gk = [&](V3 x) { return (uint64_t(int64_t(std::floor(x.x / h)) & 0x1FFFFF) << 42) | (uint64_t(int64_t(std::floor(x.y / h)) & 0x1FFFFF) << 21) | uint64_t(int64_t(std::floor(x.z / h)) & 0x1FFFFF); };
            for (int f : fr) if (m.F[f].n == 4) grid[gk(fmid(f))].push_back(f);
            auto twin_face = [&](int f) {
                V3 x = fmid(f); x.x = -x.x;
                int best = -1; float bd = tol;
                for (int dx = -1; dx <= 1; ++dx) for (int dy = -1; dy <= 1; ++dy) for (int dz = -1; dz <= 1; ++dz) {
                    auto it = grid.find(gk(V3{ x.x + dx * h, x.y + dy * h, x.z + dz * h }));
                    if (it == grid.end()) continue;
                    for (int g : it->second) { const float d = len(fmid(g) - x); if (d < bd) { bd = d; best = g; } }
                }
                return best;
            };
            int copied = 0;
            for (size_t a = 0; a < pieces.size(); ++a) {
                if (pieces[a].mid.x <= 0) continue;
                for (size_t b = 0; b < pieces.size(); ++b) {
                    if (b == a || pieces[b].nq != pieces[a].nq) continue;
                    const V3 mm{ -pieces[a].mid.x, pieces[a].mid.y, pieces[a].mid.z };
                    if (len(pieces[b].mid - mm) > 2 * h) continue;
                    std::vector<std::vector<char>> copy;
                    bool ok = true;
                    for (const auto& r : pieces[a].rects) {
                        std::vector<char> r2(size_t(ntsub), 0);
                        for (int t = 0; t < ntsub && ok; ++t) {
                            if (!r[size_t(t)] || tface[t] < 0) continue;
                            const int g = twin_face(tface[t]);
                            if (g < 0) { ok = false; break; }
                            const int t0 = tri_of_face0[g];
                            r2[size_t(t0)] = r2[size_t(t0) + 1] = 1;
                        }
                        copy.push_back(std::move(r2));
                    }
                    if (ok) { pieces[b].rects = std::move(copy); pieces[b].chopped = pieces[a].chopped; ++copied; }
                    break;
                }
            }
            if (copied) std::printf("[quad-dyntopo]   local lay: %d piece(s) given their twin's rectangles, mirrored\n", copied);
        }
        // Rectangles of two pieces that overlap (their margins) are laid as one block: fine while together they're
        // still a rectangle, but an L or a T laid as one grid comes out twice as dense and swirls under itself (the
        // user's teeth, 2026-12-07: 699 quads where 348 were wanted). Biggest piece first; one that would make such a
        // shape with what's taken is left for a later stroke.
        std::vector<size_t> order(pieces.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return pieces[a].nq > pieces[b].nq; });
        int dropped = 0, dropped_q = 0;
        for (size_t oi : order) {
            auto& pr = pieces[oi];
            bool fits = true;
            // (the trace lays an L or a T as it should: only the one-patch fill needs the union to stay a rectangle)
            if (!(p.local_trace && p.trace_counts)) for (const auto& r : pr.rects) {
                std::vector<char> u = r;
                bool over = false;
                for (const auto& q : rects) {
                    bool hit = false;
                    for (int t = 0; t < ntsub && !hit; ++t) hit = r[size_t(t)] && q[size_t(t)];
                    if (!hit) continue;
                    over = true;
                    for (int t = 0; t < ntsub; ++t) u[size_t(t)] |= q[size_t(t)];
                }
                if (!over) continue;
                std::vector<char> box = u; std::string bn;
                if (!patch_layout::local_rect_region(sub, box, 0, bn, qidx.get()) || box != u) { fits = false; break; }
            }
            if (!fits) { ++dropped; dropped_q += pr.nq; --nrect; continue; }
            chopped |= pr.chopped;
            for (auto& r : pr.rects) {
                for (int t = 0; t < ntsub; ++t) in_r[size_t(t)] |= r[size_t(t)];
                rects.push_back(std::move(r));
            }
        }
        if (dropped)
            std::printf("[quad-dyntopo]   local lay: %d piece(s) (%d quads) left for later: their rectangle overlaps a bigger one's into an L\n",
                        dropped, dropped_q);
        if (late) std::printf("[quad-dyntopo]   local lay: out of time, %d piece(s) not sized up (limit %.0f ms)\n", late, double(p.local_budget_ms));
        rs.pieces = ncomp; rs.tubes = nrect;
        if (nrect == 0) return done(late ? "out of time before any piece made a rectangle" : "no piece makes a rectangle of the grid (poles in the way)");
    }
    // Kept islands the region closes round (two pieces meeting round one, or a notch dropped inside): laid too. Left
    // in, they are a second border, which one patch can't lay at all and the trace often doesn't.
    if (p.local_trace && !chopped && !banded) {
        int far_ring = 0; for (int f : fr) far_ring = std::max(far_ring, ring[f]);
        std::unordered_map<uint64_t, int> he;
        for (int t = 0; t < ntsub; ++t) if (!in_r[size_t(t)]) for (int k = 0; k < 3; ++k)
            he[(uint64_t(uint32_t(sub.F[3 * t + k])) << 32) | uint32_t(sub.F[3 * t + (k + 1) % 3])] = t;
        std::vector<char> seen(size_t(ntsub), 0);
        int nisl = 0, nislq = 0;
        for (int t0i = 0; t0i < ntsub; ++t0i) {
            if (in_r[size_t(t0i)] || seen[size_t(t0i)]) continue;
            std::vector<int> isl{ t0i }; seen[size_t(t0i)] = 1;
            bool open = false;
            for (size_t i = 0; i < isl.size(); ++i) {
                const int t = isl[i];
                open |= tface[t] < 0 || m.F[tface[t]].n != 4 || ring[tface[t]] >= far_ring;
                for (int k = 0; k < 3; ++k) {
                    const auto it = he.find((uint64_t(uint32_t(sub.F[3 * t + (k + 1) % 3])) << 32) | uint32_t(sub.F[3 * t + k]));
                    if (it != he.end() && !seen[size_t(it->second)]) { seen[size_t(it->second)] = 1; isl.push_back(it->second); }
                }
            }
            if (open) continue;
            for (int t : isl) in_r[size_t(t)] = 1;
            ++nisl; nislq += int(isl.size()) / 2;
        }
        if (nisl) std::printf("[quad-dyntopo]   local lay: %d island(s) inside the area laid too (%d quads)\n", nisl, nislq);
    }
    // the region must stay inside the cut-out: none of its faces on the cut-out's edge ring
    {
        int far_ring = 0; for (int f : fr) far_ring = std::max(far_ring, ring[f]);
        for (int t = 0; t < ntsub; ++t) if (in_r[size_t(t)] && (tface[t] < 0 || ring[tface[t]] >= far_ring)) return done("the rectangle reached the edge of the cut-out");
    }
    // which quads the stroke left bad, per triangle (-1 = not one of the stroke's quads): the lay is judged against them
    std::vector<signed char> tbad(static_cast<size_t>(ntsub), -1);
    int raw = 0, raw_bad = 0;
    for (int t = 0; t < ntsub; ++t) {
        if (tface[t] < 0 || m.F[tface[t]].n != 4) continue;
        const Face& F = m.F[tface[t]];
        V3 q[4]; for (int k = 0; k < 4; ++k) q[k] = P(m, F.v[k]);
        tbad[size_t(t)] = quad_bad(q) ? 1 : 0;
        if (in_r[size_t(t)]) { ++raw; raw_bad += tbad[size_t(t)]; }
    }
    std::printf("[quad-dyntopo]   local lay: the stroke left %d%% of its %d quads to re-lay bad\n", 100 * raw_bad / std::max(1, raw), raw / 2);
    if (p.local_skip_bad > 0 && raw >= 16 && raw_bad > p.local_skip_bad * raw)
        return done("the stroke left " + std::to_string(100 * raw_bad / raw) + "% of its quads bad: no lay passes there, none tried");
    if (over_budget()) return done("out of time before the lay (limit " + std::to_string(int(p.local_budget_ms)) + " ms)");
    // where each new point sits on the old surface: its nearest region triangle, by a bucket grid
    std::vector<int> rtri;
    for (int t = 0; t < ntsub; ++t) if (in_r[size_t(t)]) rtri.push_back(t);
    double cs = 0;
    for (int t : rtri) { const double* A = &sub.V[3 * size_t(sub.F[3 * t])]; const double* B2 = &sub.V[3 * size_t(sub.F[3 * t + 1])];
        cs += std::sqrt((A[0] - B2[0]) * (A[0] - B2[0]) + (A[1] - B2[1]) * (A[1] - B2[1]) + (A[2] - B2[2]) * (A[2] - B2[2])); }
    cs = std::max(1e-6, 2 * cs / std::max<size_t>(1, rtri.size()));
    std::unordered_map<uint64_t, std::vector<int>> grid;
    auto gk = [&](long i, long j, long k) { return (uint64_t(i & 0x1FFFFF) << 42) | (uint64_t(j & 0x1FFFFF) << 21) | uint64_t(k & 0x1FFFFF); };
    // (every old triangle of the cut-out, caps aside: 5b's relax puts kept points by the border back on it too)
    std::vector<std::array<double, 4>> ball(size_t(ntsub), { 0, 0, 0, 0 });   // a triangle's middle and reach: too far to be the closest = skipped
    for (int t = 0; t < ntsub; ++t) {
        if (tface[t] < 0) continue;
        double c[3] = { 0, 0, 0 };
        for (int k = 0; k < 3; ++k) for (int e = 0; e < 3; ++e) c[e] += sub.V[3 * size_t(sub.F[3 * t + k]) + e] / 3;
        double r2 = 0;
        for (int k = 0; k < 3; ++k) {
            double d2 = 0;
            for (int e = 0; e < 3; ++e) { const double d = sub.V[3 * size_t(sub.F[3 * t + k]) + e] - c[e]; d2 += d * d; }
            r2 = std::max(r2, d2);
        }
        ball[size_t(t)] = { c[0], c[1], c[2], std::sqrt(r2) * (1 + 1e-9) };
        grid[gk(long(std::floor(c[0] / cs)), long(std::floor(c[1] / cs)), long(std::floor(c[2] / cs)))].push_back(t);
    }
    auto locate = [&](const double* x, int par[3], float w[3], double* cp = nullptr) {   // cp: the closest point itself
        const long gi = long(std::floor(x[0] / cs)), gj = long(std::floor(x[1] / cs)), gk2 = long(std::floor(x[2] / cs));
        double bd = 1e300, bdr = 1e150;   // bdr = the best distance so far (bd is its square)
        for (int r = 1; r <= 4 && bd == 1e300; ++r)
            for (long i = gi - r; i <= gi + r; ++i) for (long j = gj - r; j <= gj + r; ++j) for (long k = gk2 - r; k <= gk2 + r; ++k) {
                auto it = grid.find(gk(i, j, k));
                if (it == grid.end()) continue;
                for (int t : it->second) {
                    const auto& bl = ball[size_t(t)];
                    const double reach = bdr + bl[3], bx = x[0] - bl[0], by = x[1] - bl[1], bz = x[2] - bl[2];
                    if (bx * bx + by * by + bz * bz > reach * reach * (1 + 1e-9)) continue;
                    // closest point on the triangle (by its barycentrics, clamped)
                    const double* A = &sub.V[3 * size_t(sub.F[3 * t])]; const double* B2 = &sub.V[3 * size_t(sub.F[3 * t + 1])];
                    const double* C = &sub.V[3 * size_t(sub.F[3 * t + 2])];
                    double e0[3], e1[3], v2[3];
                    for (int a = 0; a < 3; ++a) { e0[a] = B2[a] - A[a]; e1[a] = C[a] - A[a]; v2[a] = x[a] - A[a]; }
                    const double d00 = e0[0] * e0[0] + e0[1] * e0[1] + e0[2] * e0[2], d01 = e0[0] * e1[0] + e0[1] * e1[1] + e0[2] * e1[2];
                    const double d11 = e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2];
                    const double d20 = v2[0] * e0[0] + v2[1] * e0[1] + v2[2] * e0[2], d21 = v2[0] * e1[0] + v2[1] * e1[1] + v2[2] * e1[2];
                    const double den = d00 * d11 - d01 * d01;
                    double bv = den != 0 ? (d11 * d20 - d01 * d21) / den : 0, bw = den != 0 ? (d00 * d21 - d01 * d20) / den : 0;
                    bv = std::max(0.0, bv); bw = std::max(0.0, bw);
                    if (bv + bw > 1) { const double s2 = bv + bw; bv /= s2; bw /= s2; }
                    const double bu = 1 - bv - bw;
                    double dd = 0;
                    for (int a = 0; a < 3; ++a) { const double q2 = A[a] * bu + B2[a] * bv + C[a] * bw - x[a]; dd += q2 * q2; }
                    if (dd < bd) {
                        bd = dd; bdr = std::sqrt(dd);
                        for (int k2 = 0; k2 < 3; ++k2) par[k2] = gv[size_t(sub.F[3 * t + k2])];
                        w[0] = float(bu); w[1] = float(bv); w[2] = float(bw);
                        if (cp) for (int a = 0; a < 3; ++a) cp[a] = A[a] * bu + B2[a] * bv + C[a] * bw;
                    }
                }
            }
        return bd < 1e300;
    };
    patch_layout::LocalMesh out; patch_layout::LocalStats lst;
    bool traced_lay = false;   // the trace laid it (5b relaxes what it laid)
    std::vector<int> as_is;    // points of pieces given up: they stay as the stroke left them (out of the region below)
    if (chopped) {   // the blocks laid wave by wave (lay_blocks); the rest below reads only sub, in_r and out
        std::string why;
        if (!lay_blocks(sub, rects, gv, pre, nold, p, tips, tbad, t_start, out, lst, why)) return done("chop: " + why);
    } else {
        patch_layout::LocalBorder b;
        if (!patch_layout::local_border(sub, in_r, b) || !b.ok) return done("border: " + b.why);
        patch_layout::LocalOptions o;
        o.detail = 1.0 / (double(p.local_size) * p.local_size);
        o.sized = 6;   // grade from B's cells to the lay's over 6 rings, not squeezed into the rows by B
        if (!tips) { o.tip_deficit = 0; o.iron = 0; }   // ironing is for a pull's jagged sides: on a ridge or a Clay wall the creases ARE the shape
        o.trace = false;   // one patch: the trace wants the GPU solvers, and a pen-up wants it quick
        // ...nor on a big region: the trace is built for stroke-sized spots, and a grab that stretched 7k quads
        // (two ~14k-quad pieces) was still tracing 80 s into its pen-up (2026-12-14). One patch laid 8.5k in 0.35 s.
        // With all of its stages on the GPU it takes a few seconds, in the background (local_trace_max_gpu).
        int trace_max = p.trace_field && p.trace_loops && p.trace_relax ? p.local_trace_max_gpu : p.local_trace_max;
        if (const char* e = std::getenv("CHISEL_QDT_TRACE_MAX")) trace_max = std::atoi(e);
        const bool trace_fits = raw / 2 <= trace_max;
        if (p.local_trace && p.trace_counts && !trace_fits)
            std::printf("[quad-dyntopo]   local lay: %d quads to re-lay, over the trace's %d: one patch per piece\n", raw / 2, trace_max);
        if (p.local_trace && p.trace_counts && trace_fits) {   // ...unless the app handed them over (Params::local_trace)
            o.trace = true; o.guide_old = p.local_guide;
            o.trace_retries = 0;   // a pen-up: the first trace, broken patches and all (the fill copes or one patch wins)
            o.fit_sizes = 0;   // the first fill: each further size-fit round is ~0.2 s at pen-up
            o.count_solver = p.trace_counts; o.field_solver = p.trace_field;
            o.loop_solver = p.trace_loops;   o.relax_solver = p.trace_relax;
            o.relax_more = p.local_relax_more;
            if (const char* e = std::getenv("CHISEL_QDT_RELAX_MORE")) o.relax_more = std::atoi(e);
        }
        if (banded) o.corners = band_corners;   // the band's ends, not a square-ish split of its staircase border
        bool ok;
        if (p.local_mirror) {
            patch_layout::MirrorStats msx; ok = patch_layout::local_lay_mirrored(sub, in_r, b, o, out, lst, msx);
            // how far the halves keep matching: twins are laid once and copied across; a piece laid alone (its twin
            // didn't line up, or is kept) lets the halves' topology drift apart, stroke on stroke
            std::printf("[quad-dyntopo]   mirror: %d twin pair(s) copied across, %d on the seam, %d laid alone\n",
                        msx.pairs, msx.self, msx.alone);
            rs.mirror_points = msx.points; rs.mirror_twinned = msx.twinned;
        }
        else ok = patch_layout::local_lay(sub, in_r, b, o, out, lst);
        // dev: with CHISEL_QDT_DUMP set, a traced lay also saves what it laid, for chisel-layout MESH local --mask
        // headless on the GPU: PREFIX-lay-NNNN-in.obj (the closed cut-out), -mask.txt (per vertex, 1 = kept: no R
        // triangle on it, the masked remesh's format), -r.txt (per triangle, 1 = R, exact) and -out.obj.
        if (o.trace) if (const char* dp = std::getenv("CHISEL_QDT_DUMP")) {
            static int nl = 0;
            g_dump_lay = nl;
            char pre[1024]; std::snprintf(pre, sizeof pre, "%s-lay-%04d", dp, nl++);
            const bool a1 = patch_layout::save_obj_local(std::string(pre) + "-in.obj", sub);
            const bool a2 = ok && patch_layout::save_obj_local(std::string(pre) + "-out.obj", out);
            std::vector<char> onr(size_t(nsub), 0);
            for (int t = 0; t < ntsub; ++t) if (in_r[size_t(t)]) for (int k = 0; k < 3; ++k) onr[size_t(sub.F[3 * t + k])] = 1;
            if (FILE* f = std::fopen((std::string(pre) + "-mask.txt").c_str(), "w")) {
                for (int v = 0; v < nsub; ++v) std::fprintf(f, "%d\n", onr[size_t(v)] ? 0 : 1);
                std::fclose(f);
            }
            if (FILE* f = std::fopen((std::string(pre) + "-r.txt").c_str(), "w")) {
                for (int t = 0; t < ntsub; ++t) std::fprintf(f, "%d\n", int(in_r[size_t(t)]));
                std::fclose(f);
            }
            std::printf("[quad-dyntopo]   lay saved to %s-{in,out}.obj / -mask.txt / -r.txt%s\n", pre, a1 && a2 ? "" : " (obj FAILED)");
        }
        if (!ok || lst.quads <= 0) return done("lay: " + (lst.why.empty() ? std::string("nothing laid") : lst.why));
        traced_lay = o.trace && lst.traced > 0;
        // The masked remesh's audit (kept faces untouched, closed, manifold, no stray points): a traced piece came
        // out with an 8-edge hole once (2026-12-14, lay dump 0012) and the stitch carried it into the mesh. A lay
        // that fails it is thrown away whole; the stroke stays as sculpted.
        {
            std::string aline;
            if (!patch_layout::local_audit(sub, in_r, out, aline)) {
                std::printf("%s\n", aline.c_str());
                return done("the lay failed the audit (" + aline + ")");
            }
        }
        // Folds that outlive the relax (2026-12-14: a thin bent strip got a 30 x 24 grid where its area held 217
        // quads, a crumpled tube of slivers the relax left 7 folded edges in, kept since the lay as a whole beat the
        // stroke). The relax run ahead on a copy (as 5b will: the same rounds and kept rings); a piece with a fold
        // left is dropped from R and the rest laid again, that piece left as the stroke left it. Most lays fold
        // nowhere and pay only the copy's relax; folds a lay keeps are judged mid-fill no better (the seam relax
        // straightens most, 2026-12-14: a mid-fill flip count would have dropped 1 piece in 5).
        if (std::getenv("CHISEL_QDT_FOLD_RELAY") == nullptr || std::atoi(std::getenv("CHISEL_QDT_FOLD_RELAY")) != 0) {
            const auto tf0 = std::chrono::steady_clock::now();
            int rings = p.local_relax_rings;
            if (const char* e = std::getenv("CHISEL_QDT_RELAX_RINGS")) rings = std::max(0, std::atoi(e));
            patch_layout::LocalMesh test = out;
            patch_layout::local_seam_relax(sub, in_r, test, p.local_trace_relax, rings);
            auto tk = [](int a, int b2, int c) {
                int v[3] = { a, b2, c }; const int r = int(std::min_element(v, v + 3) - v);
                return (uint64_t(uint32_t(v[r])) << 42) ^ (uint64_t(uint32_t(v[(r + 1) % 3])) << 21) ^ uint64_t(uint32_t(v[(r + 2) % 3]));
            };
            auto ek = [](int a, int b2) { return (uint64_t(uint32_t(a)) << 32) | uint32_t(b2); };
            std::unordered_set<uint64_t> keptk;
            for (int t = 0; t < ntsub; ++t) if (!in_r[size_t(t)]) keptk.insert(tk(sub.F[3 * t], sub.F[3 * t + 1], sub.F[3 * t + 2]));
            const int nto = int(test.F.size() / 3);
            std::vector<int> tmate; patch_layout::local_mates(test, tmate);
            std::unordered_map<uint64_t, int> half;   // directed edge -> lay triangle
            for (int t = 0; t < nto; ++t) for (int k = 0; k < 3; ++k) half[ek(test.F[3 * t + k], test.F[3 * t + (k + 1) % 3])] = t;
            // Folds: two quads across an edge facing nearly opposite ways (5b's count; by triangles a quad bent along
            // its diagonal read as a fold that 5b doesn't see, and a good lay was dropped). Counted per label of the
            // triangle they are seen from; label -1 = not looked at.
            auto count_folds = [](const patch_layout::LocalMesh& M, const std::vector<int>& mate, const std::unordered_map<uint64_t, int>& he,
                                  const std::vector<int>& label, std::vector<int>& per) {
                auto add = [&](int t, double n[3]) {
                    const double* A = &M.V[3 * size_t(M.F[3 * t])]; const double* B2 = &M.V[3 * size_t(M.F[3 * t + 1])]; const double* C = &M.V[3 * size_t(M.F[3 * t + 2])];
                    const double e0[3] = { B2[0] - A[0], B2[1] - A[1], B2[2] - A[2] }, e1[3] = { C[0] - A[0], C[1] - A[1], C[2] - A[2] };
                    n[0] += e0[1] * e1[2] - e0[2] * e1[1]; n[1] += e0[2] * e1[0] - e0[0] * e1[2]; n[2] += e0[0] * e1[1] - e0[1] * e1[0];
                };
                int all = 0;
                for (int t = 0; t < int(label.size()); ++t) {
                    if (label[size_t(t)] < 0) continue;
                    double n0[3] = { 0, 0, 0 };
                    add(t, n0); if (mate[size_t(t)] >= 0) add(mate[size_t(t)], n0);
                    for (int k = 0; k < 3; ++k) {
                        const auto it = he.find((uint64_t(uint32_t(M.F[3 * t + (k + 1) % 3])) << 32) | uint32_t(M.F[3 * t + k]));
                        if (it == he.end() || it->second == mate[size_t(t)]) continue;
                        double n1[3] = { 0, 0, 0 };
                        add(it->second, n1); if (mate[size_t(it->second)] >= 0) add(mate[size_t(it->second)], n1);
                        const double d = n0[0] * n1[0] + n0[1] * n1[1] + n0[2] * n1[2];
                        const double l = std::sqrt((n0[0] * n0[0] + n0[1] * n0[1] + n0[2] * n0[2]) * (n1[0] * n1[0] + n1[1] * n1[1] + n1[2] * n1[2]));
                        if (l > 0 && d < -0.7 * l) { ++per[size_t(label[size_t(t)])]; ++all; }
                    }
                }
                return all;
            };
            std::vector<int> lp(size_t(nto), -1);   // lay triangle -> its piece (all in one until the first count says there are folds)
            for (int t = 0; t < nto; ++t) if (!keptk.count(tk(test.F[3 * t], test.F[3 * t + 1], test.F[3 * t + 2]))) lp[size_t(t)] = 0;
            std::vector<int> per(1, 0);
            if (count_folds(test, tmate, half, lp, per) > 0) {
                // R's pieces (its triangles joined by edges), and the lay's triangles of each: from the border edges in
                std::vector<int> comp(size_t(ntsub), -1), st2;
                std::unordered_map<uint64_t, int> sh;
                for (int t = 0; t < ntsub; ++t) if (in_r[size_t(t)]) for (int k = 0; k < 3; ++k) sh[ek(sub.F[3 * t + k], sub.F[3 * t + (k + 1) % 3])] = t;
                int nc = 0;
                for (int s0 = 0; s0 < ntsub; ++s0) {
                    if (!in_r[size_t(s0)] || comp[size_t(s0)] >= 0) continue;
                    comp[size_t(s0)] = nc; st2.assign(1, s0);
                    while (!st2.empty()) {
                        const int t = st2.back(); st2.pop_back();
                        for (int k = 0; k < 3; ++k) {
                            const auto it = sh.find(ek(sub.F[3 * t + (k + 1) % 3], sub.F[3 * t + k]));
                            if (it != sh.end() && comp[size_t(it->second)] < 0) { comp[size_t(it->second)] = nc; st2.push_back(it->second); }
                        }
                    }
                    ++nc;
                }
                std::vector<char> isnew(size_t(nto), 0);
                for (int t = 0; t < nto; ++t) { isnew[size_t(t)] = lp[size_t(t)] == 0; lp[size_t(t)] = -1; }
                for (int t = 0; t < nto; ++t) if (isnew[size_t(t)]) for (int k = 0; k < 3 && lp[size_t(t)] < 0; ++k) {
                    const int a = test.F[3 * t + k], b2 = test.F[3 * t + (k + 1) % 3];
                    const auto it = sh.find(ek(a, b2));
                    if (it == sh.end() || sh.count(ek(b2, a))) continue;
                    lp[size_t(t)] = comp[size_t(it->second)]; st2.push_back(t);
                }
                while (!st2.empty()) {
                    const int t = st2.back(); st2.pop_back();
                    for (int k = 0; k < 3; ++k) {
                        const auto it = half.find(ek(test.F[3 * t + (k + 1) % 3], test.F[3 * t + k]));
                        if (it != half.end() && isnew[size_t(it->second)] && lp[size_t(it->second)] < 0) { lp[size_t(it->second)] = lp[size_t(t)]; st2.push_back(it->second); }
                    }
                }
                std::vector<int> f0(size_t(nc), 0), f1(size_t(nc), 0), fs(size_t(nc), 0), lost(size_t(nc), 0);
                std::vector<char> poor(size_t(nc), 0);
                count_folds(test, tmate, half, lp, f0);
                f1 = f0;
                std::vector<char> drop(size_t(nc), 0);
                if (p.local_unfold) {
                    // Ironed out as 5b will (a spot a few quads wide used to cost the whole piece)
                    std::vector<std::array<int, 4>> faces; faces.reserve(size_t(nto));
                    std::vector<char> may(test.V.size() / 3, 0);
                    for (int t = 0; t < nto; ++t) {
                        if (isnew[size_t(t)]) for (int k = 0; k < 3; ++k) may[size_t(test.F[3 * t + k])] = 1;
                        const int u = tmate[size_t(t)];
                        if (u >= 0 && u < t) continue;
                        std::array<int, 4> q{ test.F[3 * t], test.F[3 * t + 1], test.F[3 * t + 2], -1 };
                        if (u >= 0) {
                            const int d = test.quad_diag[size_t(t)];
                            int x = -1;
                            for (int k = 0; k < 3; ++k) { const int w = test.F[3 * u + k]; if (w != test.F[3 * t + d] && w != test.F[3 * t + (d + 1) % 3]) x = w; }
                            q = { test.F[3 * t + (d + 1) % 3], test.F[3 * t + (d + 2) % 3], test.F[3 * t + d], x };
                        }
                        faces.push_back(q);
                    }
                    for (int r = 0; r < rings; ++r) {   // the kept rings the relax reaches
                        std::vector<char> grown = may;
                        for (const auto& q : faces) {
                            bool on = false; for (int v : q) on |= v >= 0 && may[size_t(v)];
                            if (on) for (int v : q) if (v >= 0) grown[size_t(v)] = 1;
                        }
                        may.swap(grown);
                    }
                    for (int v = 0; v < nsub; ++v) if (gv[size_t(v)] < 0) may[size_t(v)] = 0;   // the cut-out's caps
                    std::vector<int> mvd; double far = 0;
                    auto onto = [&](const double* x, double* y) { int par[3]; float w[3]; return locate(x, par, w, y); };
                    patch_layout::unfold_spots(test.V, faces, may, onto, mvd, far);
                    std::fill(f1.begin(), f1.end(), 0);
                    count_folds(test, tmate, half, lp, f1);
                    // A pull through itself leaves folds of its own, and no lay on that surface can have none: a piece may
                    // keep as many as the stroke left it with.
                    std::vector<int> smate; patch_layout::local_mates(sub, smate);
                    std::unordered_map<uint64_t, int> sall;
                    for (int t = 0; t < ntsub; ++t) for (int k = 0; k < 3; ++k) sall[ek(sub.F[3 * t + k], sub.F[3 * t + (k + 1) % 3])] = t;
                    count_folds(sub, smate, sall, comp, fs);
                    // And the shape: a point of the stroke's surface with nothing of the lay near it was shaved off (a thin
                    // horn the lay cut across, or one the ironing shrank). Reach in quads as they are round the piece.
                    double el = 0; int nel = 0;
                    for (int t = 0; t < ntsub; ++t) if (!in_r[size_t(t)] && tface[t] >= 0) for (int k = 0; k < 3; ++k) {
                        const double* A = &sub.V[3 * size_t(sub.F[3 * t + k])]; const double* B2 = &sub.V[3 * size_t(sub.F[3 * t + (k + 1) % 3])];
                        el += std::sqrt((A[0] - B2[0]) * (A[0] - B2[0]) + (A[1] - B2[1]) * (A[1] - B2[1]) + (A[2] - B2[2]) * (A[2] - B2[2])); ++nel;
                    }
                    el /= std::max(1, nel);
                    std::vector<double> pts; std::vector<int> pc;
                    for (int t = 0; t < ntsub; ++t) {
                        const int c = comp[size_t(t)];
                        if (c < 0 || !f0[size_t(c)]) continue;
                        for (int e = 0; e < 3; ++e) { double x = 0; for (int k = 0; k < 3; ++k) x += sub.V[3 * size_t(sub.F[3 * t + k]) + size_t(e)] / 3; pts.push_back(x); }
                        pc.push_back(c);
                    }
                    const std::vector<char> all(size_t(nto), 1);
                    const auto off = patch_layout::points_off(pts, test, all, double(p.local_shape) * el);
                    for (size_t i = 0; i < pc.size(); ++i) lost[size_t(pc[i])] += off[i];
                    // And worth it: a lay that came out crumpled all over irons flat into pinches, and one whose quads
                    // hardly beat the stroke's (share of the area in bad ones) isn't worth the swap. Only pieces that
                    // folded are asked: the others are kept as they come.
                    auto quads_of = [&](const patch_layout::LocalMesh& M, const std::vector<int>& mate, const std::vector<int>& label,
                                        std::vector<double>& bad, std::vector<int>& n) {
                        std::vector<double> area(size_t(nc), 0);
                        bad.assign(size_t(nc), 0); n.assign(size_t(nc), 0);
                        for (int t = 0; t < int(label.size()); ++t) {
                            const int c = label[size_t(t)], u = mate[size_t(t)];
                            if (c < 0 || !f0[size_t(c)] || u < t) continue;
                            const int d = M.quad_diag[size_t(t)];
                            int x = -1;
                            for (int k = 0; k < 3; ++k) { const int w = M.F[3 * u + k]; if (w != M.F[3 * t + d] && w != M.F[3 * t + (d + 1) % 3]) x = w; }
                            const int id[4] = { M.F[3 * t + (d + 1) % 3], M.F[3 * t + (d + 2) % 3], M.F[3 * t + d], x };
                            V3 q[4];
                            for (int k = 0; k < 4; ++k) q[k] = V3{ float(M.V[3 * size_t(id[k])]), float(M.V[3 * size_t(id[k]) + 1]), float(M.V[3 * size_t(id[k]) + 2]) };
                            const double ar = len(cross(q[2] - q[0], q[3] - q[1]));
                            ++n[size_t(c)]; area[size_t(c)] += ar;
                            if (quad_bad(q)) bad[size_t(c)] += ar;
                        }
                        for (int c = 0; c < nc; ++c) bad[size_t(c)] /= std::max(1e-30, area[size_t(c)]);
                    };
                    std::vector<double> bs, bl; std::vector<int> ns, nl;
                    quads_of(sub, smate, comp, bs, ns); quads_of(test, tmate, lp, bl, nl);
                    for (int c = 0; c < nc; ++c)
                        poor[size_t(c)] = f0[size_t(c)] > p.local_crumple * nl[size_t(c)] || bl[size_t(c)] > p.local_beats * bs[size_t(c)];
                }
                int nfold = 0, nshape = 0, npoor = 0, ironed = 0;
                for (int c = 0; c < nc; ++c) {
                    if (!f0[size_t(c)]) continue;
                    const bool folds = f1[size_t(c)] > fs[size_t(c)], shaved = !folds && lost[size_t(c)] > 0;
                    if (folds) nfold += f1[size_t(c)];
                    const bool weak = !folds && !shaved && poor[size_t(c)];
                    nshape += shaved; npoor += weak; ironed += !folds && !shaved && !weak;
                    drop[size_t(c)] = folds || shaved || weak;
                }
                std::vector<char> in_r2 = in_r;
                int ndrop = 0, left = 0;
                for (int c = 0; c < nc; ++c) ndrop += drop[size_t(c)];
                for (int t = 0; t < ntsub; ++t) if (comp[size_t(t)] >= 0) { if (drop[size_t(comp[size_t(t)])]) in_r2[size_t(t)] = 0; else ++left; }
                std::printf("[quad-dyntopo]   lay: %d of %d piece(s) folded: %d ironed out, %d left as the stroke left them (%d folded edges, %d lost the shape, %d no better)%s (%.0f ms)\n",
                            ironed + ndrop, nc, ironed, ndrop, nfold, nshape, npoor, ndrop && left ? ", the rest laid again" : "",
                            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tf0).count());
                if (ndrop > 0) {
                    for (int t = 0; t < ntsub; ++t) if (in_r[size_t(t)] && !in_r2[size_t(t)]) for (int k = 0; k < 3; ++k) as_is.push_back(gv[size_t(sub.F[3 * t + k])]);
                    if (!left) return done(nfold ? "every piece folds" : nshape ? "every piece loses the stroke's shape" : "every piece folds, and ironed out is no better than the stroke");
                    patch_layout::LocalBorder b2;
                    patch_layout::LocalMesh out2; patch_layout::LocalStats lst2;
                    if (!patch_layout::local_border(sub, in_r2, b2) || !b2.ok) return done("border (folds dropped): " + b2.why);
                    bool ok2;
                    if (p.local_mirror) { patch_layout::MirrorStats msx; ok2 = patch_layout::local_lay_mirrored(sub, in_r2, b2, o, out2, lst2, msx); }
                    else ok2 = patch_layout::local_lay(sub, in_r2, b2, o, out2, lst2);
                    if (!ok2 || lst2.quads <= 0) return done("lay (folds dropped): " + (lst2.why.empty() ? std::string("nothing laid") : lst2.why));
                    std::string aline;
                    if (!patch_layout::local_audit(sub, in_r2, out2, aline)) {
                        std::printf("%s\n", aline.c_str());
                        return done("the lay (folds dropped) failed the audit (" + aline + ")");
                    }
                    in_r.swap(in_r2); out = std::move(out2); lst = lst2;
                    traced_lay = o.trace && lst.traced > 0;
                }
            }
        }
        std::printf("[quad-dyntopo]   lay: %d of %d quads bad (%.0f%%); the stroke left %.0f%% of its %d bad | %s: %d of %d piece(s) traced, "
                    "%d patches, poles inside %d | %.0f ms\n", lst.bad, lst.quads,
                    100.0 * lst.bad / std::max(1, lst.quads), 100.0 * raw_bad / std::max(1, raw), raw / 2,
                    o.trace ? "trace" : "one patch", lst.traced, lst.pieces, lst.patches, lst.poles_in, lst.ms);
        if (p.local_bad > 0 && lst.bad >= 8 && lst.bad > p.local_bad * lst.quads
            && !(raw > 0 && double(lst.bad) / lst.quads <= p.local_better * double(raw_bad) / raw))
            return done("the lay came out " + std::to_string(lst.bad) + " of " + std::to_string(lst.quads) + " quads bad");
    }
    // 4. back into m: which of out's triangles are new (not one of the kept ones), paired into quads
    std::unordered_set<uint64_t> kept;
    auto tkey = [](int a, int b2, int c) {   // a triangle, any rotation
        int v[3] = { a, b2, c }; const int r = int(std::min_element(v, v + 3) - v);
        return (uint64_t(uint32_t(v[r])) << 42) ^ (uint64_t(uint32_t(v[(r + 1) % 3])) << 21) ^ uint64_t(uint32_t(v[(r + 2) % 3]));
    };
    for (int t = 0; t < ntsub; ++t) if (!in_r[size_t(t)]) kept.insert(tkey(sub.F[3 * t], sub.F[3 * t + 1], sub.F[3 * t + 2]));
    std::vector<int> omate; patch_layout::local_mates(out, omate);
    const int nto = int(out.F.size() / 3), nvo = int(out.V.size() / 3);
    std::vector<std::array<int, 4>> laidq;
    for (int t = 0; t < nto; ++t) {
        if (kept.count(tkey(out.F[3 * t], out.F[3 * t + 1], out.F[3 * t + 2]))) continue;
        if (omate[t] < 0) return done("the lay left a lone triangle");
        if (omate[t] < t) continue;
        const int d = out.quad_diag[t], u = omate[t];
        const int32_t* a = &out.F[3 * t];
        int x = -1;
        for (int k = 0; k < 3; ++k) { const int w = out.F[3 * u + k]; if (w != a[d] && w != a[(d + 1) % 3]) x = w; }
        laidq.push_back({ a[(d + 1) % 3], a[(d + 2) % 3], a[d], x });
    }
    // the old faces going out, and their inside vertices (no corner on a kept face): ids to use again
    std::vector<int> T;
    std::vector<char> outf(m.nf(), 0);
    for (int t = 0; t < ntsub; ++t) if (in_r[size_t(t)] && !outf[tface[t]]) { outf[tface[t]] = 1; T.push_back(tface[t]); }
    std::sort(T.begin(), T.end());
    // the region's inside vertices (on no kept face): their ids go to new points first
    std::vector<char> on_kept(size_t(nsub), 0);
    for (int t = 0; t < ntsub; ++t) if (!in_r[size_t(t)]) for (int k = 0; k < 3; ++k) on_kept[size_t(sub.F[3 * t + k])] = 1;
    std::vector<int> pool;
    for (int t = 0; t < ntsub; ++t) if (in_r[size_t(t)]) for (int k = 0; k < 3; ++k) {
        const int l = sub.F[3 * t + k];
        if (!on_kept[size_t(l)]) { on_kept[size_t(l)] = 2; pool.push_back(gv[size_t(l)]); }
    }
    std::sort(pool.begin(), pool.end(), std::greater<int>());   // smallest id used first
    // out's vertex ids -> m's: the kept ones are the cut-out's, the laid ones (out moved or added them) get pool
    // ids, then new ones. Which out vertices are laid: corners of laid quads that aren't on a kept face.
    std::vector<int> o2m(size_t(nvo), -1);
    for (int i = 0; i < std::min(nvo, nsub); ++i) if (on_kept[size_t(i)] == 1) o2m[size_t(i)] = gv[size_t(i)];
    // every laid point located first: a failure must leave m as it was (the cuts run on it next)
    struct Put { int ov; int par[3]; float w[3]; };
    std::vector<Put> puts;
    {
        std::vector<char> seen(size_t(nvo), 0);
        for (const auto& q4 : laidq) for (int ov : q4) {
            if (o2m[size_t(ov)] >= 0 || seen[size_t(ov)]) continue;
            seen[size_t(ov)] = 1;
            Put u{ ov, { -1, -1, -1 }, { 1.f / 3, 1.f / 3, 1.f / 3 } };
            if (!locate(&out.V[3 * size_t(ov)], u.par, u.w)) return done("a laid point found no old triangle under it");
            puts.push_back(u);
        }
    }
    std::vector<int> newv;
    for (const Put& u : puts) {
        const int ov = u.ov; const int* par = u.par; const float* w = u.w;
        const double* x = &out.V[3 * size_t(ov)];
        const V3 pos{ float(x[0]), float(x[1]), float(x[2]) };
        int v;
        if (!pool.empty()) {
            v = pool.back(); pool.pop_back();
            m.V[3 * size_t(v)] = pos.x; m.V[3 * size_t(v) + 1] = pos.y; m.V[3 * size_t(v) + 2] = pos.z;
            int* pp = &m.par[4 * size_t(v)];
            pp[0] = par[0]; pp[1] = par[1]; pp[2] = par[2]; pp[3] = -1;
            rs.reused.push_back(v);
        } else v = add_vert(m, pos, par[0], par[1], par[2], -1);
        for (int k = 0; k < 3; ++k) m.parw[4 * size_t(v) + k] = w[k];
        m.parw[4 * size_t(v) + 3] = 0;
        o2m[size_t(ov)] = v; newv.push_back(v);
    }
    // 5. swap faces, as the tube regrid does
    for (int f : T) for (int k = 0; k < m.F[f].n; ++k) {
        auto& l = m.vf[m.F[f].v[k]];
        l.erase(std::remove(l.begin(), l.end(), f), l.end());
    }
    std::vector<int> slots_free(T.rbegin(), T.rend());
    std::vector<int> laid_ids;   // the laid quads' face ids (5b)
    for (const auto& q4o : laidq) {
        Face F;
        int q4[4];
        for (int k = 0; k < 4; ++k) q4[k] = F.v[k] = o2m[size_t(q4o[k])];
        F.n = 4; F.cm = 0xF;
        const float ar = qarea(P(m, q4[0]), P(m, q4[1]), P(m, q4[2]), P(m, q4[3]));
        F.ref = std::sqrt(std::max(ar, 1e-20f)); F.a0 = ar;
        int id;
        if (!slots_free.empty()) { id = slots_free.back(); slots_free.pop_back(); m.F[id] = F; }
        else { id = m.nf(); m.F.push_back(F); }
        for (int k = 0; k < 4; ++k) m.vf[q4[k]].push_back(id);
        laid_ids.push_back(id);
    }
    std::sort(slots_free.begin(), slots_free.end());
    while (!slots_free.empty()) {
        const int hole = slots_free.front();
        const int lastf = m.nf() - 1;
        auto it = std::find(slots_free.begin(), slots_free.end(), lastf);
        if (it != slots_free.end()) { slots_free.erase(it); m.F.pop_back(); continue; }
        slots_free.erase(slots_free.begin());
        m.F[hole] = m.F[lastf];
        for (int k = 0; k < m.F[hole].n; ++k) for (int& g : m.vf[m.F[hole].v[k]]) if (g == lastf) g = hole;
        m.F.pop_back();
    }
    // 5b. Trace lays: relax the laid points, each round halfway to the middle of the quads round it (what the
    // Smooth brush does to them), then back onto the stroke's surface (locate, on the old triangles), so the shape
    // stays as sculpted. The trace on a stroke-sized region leaves leaning and even folded quads where its small
    // patches meet (2026-12-14: 46% bad, a fifth leaning past 50 degrees, crossing edges); a Smooth straightened
    // them out by hand. Border points stay put (the kept faces never change).
    // Every lay, not only traced ones: a one-patch lay over a Clay wall's crease folded a row of quads flat across
    // the mirror line and nothing smoothed it (lay dump 0009, 2026-12-14). The kept points go out local_relax_rings
    // rings from the border, each ring moving less (a Smooth that fades out), so the re-laid spot blends into the
    // quads round it; all of them back onto the stroke's surface every round, so the shape holds.
    (void)traced_lay;
    if (p.local_trace_relax > 0 && !newv.empty()) {
        auto count_bad = [&]() {
            int nb = 0;
            for (const auto& q4o : laidq) {
                V3 q[4]; for (int k = 0; k < 4; ++k) q[k] = P(m, o2m[size_t(q4o[k])]);
                nb += quad_bad(q) ? 1 : 0;
            }
            return nb;
        };
        const int bad0 = count_bad();
        // The movers: the laid points, the border's (its staircase is where the first row comes out bad) and the
        // kept points one ring out, so the seam evens out from both sides, as a Smooth stroke over it does. Kept
        // faces change shape there, not topology. All go back onto the old surface each round.
        std::vector<int> mv = newv;
        std::vector<float> mvw;   // per mover: how far it goes towards the middle each round
        {
            std::vector<char> is_laid(size_t(m.nf()), 0);
            for (int f : laid_ids) if (f < m.nf()) is_laid[size_t(f)] = 1;
            std::unordered_set<int> laidv, inmv(newv.begin(), newv.end());
            for (int f : laid_ids) if (f < m.nf()) for (int k = 0; k < m.F[f].n; ++k) laidv.insert(m.F[f].v[k]);
            std::vector<int> border;
            for (int v : laidv) {
                if (inmv.count(v)) continue;
                bool on_kept = false;
                for (int f : m.vf[v]) on_kept |= !is_laid[size_t(f)];
                if (on_kept) { border.push_back(v); inmv.insert(v); mv.push_back(v); }
            }
            mvw.assign(mv.size(), 0.5f);   // laid and border points: halfway each round
            int rings = p.local_relax_rings;
            if (const char* e = std::getenv("CHISEL_QDT_RELAX_RINGS")) rings = std::max(0, std::atoi(e));
            std::vector<int> front = border;
            for (int r = 1; r <= rings; ++r) {   // kept ring r: 0.5 x (1 - r / (rings + 1))
                std::vector<int> next;
                for (int v : front) for (int f : m.vf[v]) {
                    if (is_laid[size_t(f)]) continue;
                    for (int k = 0; k < m.F[f].n; ++k) {
                        const int w2 = m.F[f].v[k];
                        if (inmv.count(w2)) continue;
                        inmv.insert(w2); mv.push_back(w2); next.push_back(w2);
                        mvw.push_back(0.5f * (1.f - float(r) / float(rings + 1)));
                    }
                }
                front.swap(next);
            }
        }
        const size_t nnew = newv.size();   // mv[0, nnew) are the laid points: only theirs carry a fresh par
        std::vector<V3> nx(mv.size());
        for (int round = 0; round < p.local_trace_relax; ++round) {
            for (size_t i = 0; i < mv.size(); ++i) {
                const int v = mv[i];
                V3 c{ 0, 0, 0 }; int nc = 0;
                for (int f : m.vf[v]) {
                    V3 fc{ 0, 0, 0 };
                    for (int k = 0; k < m.F[f].n; ++k) fc = fc + P(m, m.F[f].v[k]);
                    c = c + fc * (1.f / float(m.F[f].n)); ++nc;
                }
                const V3 x = P(m, v);
                nx[i] = nc ? x + (c * (1.f / float(nc)) - x) * mvw[i] : x;
            }
            auto back_on = [&](size_t i0, size_t i1) {   // each point its own: safe split over threads
                for (size_t i = i0; i < i1; ++i) {
                    const int v = mv[i];
                    const double y[3] = { nx[i].x, nx[i].y, nx[i].z };
                    int par[3]; float w[3]; double cp[3];
                    if (!locate(y, par, w, cp)) continue;   // nothing under it: stays where it is
                    m.V[3 * size_t(v)] = float(cp[0]); m.V[3 * size_t(v) + 1] = float(cp[1]); m.V[3 * size_t(v) + 2] = float(cp[2]);
                    if (i >= nnew) continue;   // an old point keeps its own parents
                    int* pp = &m.par[4 * size_t(v)];
                    pp[0] = par[0]; pp[1] = par[1]; pp[2] = par[2]; pp[3] = -1;
                    for (int k = 0; k < 3; ++k) m.parw[4 * size_t(v) + k] = w[k];
                    m.parw[4 * size_t(v) + 3] = 0;
                }
            };
            size_t nt = 1;
#ifndef __EMSCRIPTEN__   // the web build has no threads
            nt = std::clamp<size_t>(std::min<size_t>(mv.size() / 1000, std::thread::hardware_concurrency()), 1, 12);
            std::vector<std::thread> pool;
            for (size_t k = 1; k < nt; ++k) pool.emplace_back(back_on, mv.size() * k / nt, mv.size() * (k + 1) / nt);
            back_on(0, mv.size() / nt);
            for (std::thread& th : pool) th.join();
#else
            back_on(0, mv.size() / nt);
#endif
        }
        if (p.local_unfold) {   // what's still folded over ironed out, off the stroke's surface (unfold_spots)
            std::unordered_map<int, int> idx; std::vector<int> ids; std::vector<double> X;
            std::vector<std::array<int, 4>> faces; std::unordered_set<int> got;
            auto at = [&](int v) {
                const auto e = idx.emplace(v, int(ids.size()));
                if (e.second) { ids.push_back(v); for (int k = 0; k < 3; ++k) X.push_back(double(m.V[3 * size_t(v) + k])); }
                return e.first->second;
            };
            for (int v : mv) for (int f : m.vf[v]) {
                if (m.F[f].n > 4 || m.F[f].n < 3 || !got.insert(f).second) continue;
                std::array<int, 4> q{ -1, -1, -1, -1 };
                for (int k = 0; k < m.F[f].n; ++k) q[size_t(k)] = at(m.F[f].v[k]);
                faces.push_back(q);
            }
            std::vector<char> may(ids.size(), 0);
            for (int v : mv) {   // not next to a face with more sides: it isn't in the list
                const auto it = idx.find(v);
                if (it == idx.end()) continue;
                bool ok = true; for (int f : m.vf[v]) ok &= m.F[f].n <= 4;
                may[size_t(it->second)] = ok;
            }
            std::vector<int> mvd; double far = 0;
            auto onto = [&](const double* x, double* y) { int par[3]; float w[3]; return locate(x, par, w, y); };
            const int still = patch_layout::unfold_spots(X, faces, may, onto, mvd, far);
            const std::unordered_set<int> fresh(newv.begin(), newv.end());
            for (int i : mvd) {
                const int v = ids[size_t(i)];
                for (int k = 0; k < 3; ++k) m.V[3 * size_t(v) + k] = float(X[3 * size_t(i) + k]);
                int par[3]; float w[3];
                if (!fresh.count(v) || !locate(&X[3 * size_t(i)], par, w)) continue;
                int* pp = &m.par[4 * size_t(v)];
                pp[0] = par[0]; pp[1] = par[1]; pp[2] = par[2]; pp[3] = -1;
                for (int k = 0; k < 3; ++k) m.parw[4 * size_t(v) + k] = w[k];
                m.parw[4 * size_t(v) + 3] = 0;
            }
            if (!mvd.empty()) {
                double el = 0; for (const auto& q : faces) el += std::hypot(X[3 * size_t(q[0])] - X[3 * size_t(q[1])], X[3 * size_t(q[0]) + 1] - X[3 * size_t(q[1]) + 1], X[3 * size_t(q[0]) + 2] - X[3 * size_t(q[1]) + 2]);
                std::printf("[quad-dyntopo]   folds ironed out: %zu points moved, the furthest %.1f quads, %d left\n", mvd.size(), far / std::max(1e-12, el / double(faces.size())), still);
            }
        }
        int folds = 0;   // laid quads whose two halves, or a neighbour across an edge, face the other way
        {
            std::vector<char> is_laid(size_t(m.nf()), 0);
            for (int f : laid_ids) if (f < m.nf()) is_laid[size_t(f)] = 1;
            auto fn = [&](int f) {
                V3 n{ 0, 0, 0 }, c0 = P(m, m.F[f].v[0]);
                for (int k = 1; k + 1 < m.F[f].n; ++k) n = n + cross(P(m, m.F[f].v[k]) - c0, P(m, m.F[f].v[k + 1]) - c0);
                return n;
            };
            for (int f : laid_ids) {
                if (f >= m.nf()) continue;
                const V3 n0 = fn(f);
                for (int k = 0; k < m.F[f].n; ++k) {
                    const int a2 = m.F[f].v[k], b2 = m.F[f].v[(k + 1) % m.F[f].n];
                    for (int g : m.vf[a2]) {
                        if (g == f || (is_laid[size_t(g)] && g < f)) continue;
                        bool has_b = false; for (int j = 0; j < m.F[g].n; ++j) has_b |= m.F[g].v[j] == b2;
                        if (!has_b) continue;
                        const V3 n1 = fn(g); const float l = len(n0) * len(n1);
                        if (l > 0 && dot(n0, n1) < -0.7f * l) ++folds;
                    }
                }
            }
        }
        std::printf("[quad-dyntopo]   relax (%s): %d rounds, %zu laid + %zu border/kept points, bad quads %d -> %d of %zu, folded edges left %d\n",
                    traced_lay ? "traced" : "one patch", p.local_trace_relax, nnew, mv.size() - nnew, bad0, count_bad(), laidq.size(), folds);
        // dev: the finished lay as it goes into the mesh (after the relax), PREFIX-lay-NNNN-final.obj next to the
        // lay's -in/-out: groups "laid", "ring" (kept faces the relax moved a point of) and "kept" (one face further).
        // A tear the user undid over is still on disk (2026-12-14: a Crease tear lost to undo, the dumps held only
        // the lay's input).
        if (g_dump_lay >= 0) if (const char* dp = std::getenv("CHISEL_QDT_DUMP")) {
            char fn2[1024]; std::snprintf(fn2, sizeof fn2, "%s-lay-%04d-final.obj", dp, g_dump_lay);
            g_dump_lay = -1;
            std::vector<char> is_laid(size_t(m.nf()), 0);
            for (int f : laid_ids) if (f < m.nf()) is_laid[size_t(f)] = 1;
            std::unordered_set<int> moved(mv.begin(), mv.end());
            std::vector<int> grp(size_t(m.nf()), -1);   // 0 laid, 1 ring, 2 kept
            for (int f : laid_ids) if (f < m.nf()) grp[size_t(f)] = 0;
            for (int v : mv) for (int f : m.vf[v]) if (grp[size_t(f)] < 0) grp[size_t(f)] = 1;
            for (int f = 0; f < m.nf(); ++f) if (grp[size_t(f)] == 1)
                for (int k = 0; k < m.F[f].n; ++k) for (int g : m.vf[m.F[f].v[k]]) if (grp[size_t(g)] < 0) grp[size_t(g)] = 2;
            if (FILE* fo = std::fopen(fn2, "w")) {
                std::unordered_map<int, int> idx;
                for (int f = 0; f < m.nf(); ++f) if (grp[size_t(f)] >= 0)
                    for (int k = 0; k < m.F[f].n; ++k) {
                        const int v = m.F[f].v[k];
                        if (idx.emplace(v, int(idx.size()) + 1).second) { const V3 x = P(m, v); std::fprintf(fo, "v %.7g %.7g %.7g\n", x.x, x.y, x.z); }
                    }
                static const char* gn[3] = { "laid", "ring", "kept" };
                for (int gi = 0; gi < 3; ++gi) {
                    std::fprintf(fo, "g %s\n", gn[gi]);
                    for (int f = 0; f < m.nf(); ++f) if (grp[size_t(f)] == gi) {
                        std::fprintf(fo, "f");
                        for (int k = 0; k < m.F[f].n; ++k) std::fprintf(fo, " %d", idx[m.F[f].v[k]]);
                        std::fprintf(fo, "\n");
                    }
                }
                std::fclose(fo);
                std::printf("[quad-dyntopo]   lay after the relax saved to %s\n", fn2);
            }
        }
    }
    rs.orphans = pool; rs.made = newv;
    {   // the region: the laid points and the orphans leave it (the cuts and square-up keep off what was laid), and the
        // pieces given up with them: squared up without a lay, a horn's tip came out as a few huge quads
        std::unordered_set<int> gone(rs.orphans.begin(), rs.orphans.end());
        gone.insert(newv.begin(), newv.end());
        if (!p.square_unlaid) gone.insert(as_is.begin(), as_is.end());
        region.erase(std::remove_if(region.begin(), region.end(), [&](int v) { return gone.count(v) > 0; }), region.end());
    }
    rs.faces_removed = int(T.size()); rs.faces_added = int(laidq.size());
    char buf[240];
    std::snprintf(buf, sizeof buf, "%d piece(s), %d as rectangles: %d quads out, %d in, %d tips, %d rings, poles inside %d, "
                  "stretch median %.2f, size vs B %.2f", rs.pieces, rs.tubes, rs.faces_removed, rs.faces_added, lst.tips,
                  lst.rings, lst.poles_in, lst.stretch_med, lst.size_med);
    rs.note = buf;
    rs.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return rs;
}
#endif

PenUp pen_up(Mesh& q, std::vector<int>& region, const std::vector<float>& pre0, const std::vector<float>& before0,
             const Params& p) {
    auto ms = [](std::chrono::steady_clock::time_point t) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    };
    PenUp st;
    // A pull that grew a horn: lay it again as rings first; what follows only tidies the seam round its opening.
    // Ids it used again have no "before": as far as the rest is concerned, they were always where it put them.
    std::vector<float> pre_rg, before_rg;
    const std::vector<float>* prep = &pre0;
    const std::vector<float>* befp = &before0;
#if !defined(QDT_STANDALONE) || defined(QDT_LOCAL_LAY)
    if (p.local_lay) {
        const auto t_lay = std::chrono::steady_clock::now();
        auto in_time = [&] {
            return p.local_budget_ms <= 0
                || std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_lay).count() < p.local_budget_ms;
        };
        RegridStats r = local_relay(q, region, *prep, p, t_lay);
        // A chopped lay the net refused, once more unchopped: small blocks come out sheared where the piece laid
        // whole is clean (2026-12-08: 4 of 23 refused Clay strokes laid this way, 0 of 23 by splitting at creases).
        // Nothing is written to q until a lay is kept, so the retry starts from the same mesh.
        // Only after a chopped lay: an unchopped one was already tried as such, and again was the same lay twice.
        if (r.why && p.local_chop && r.note.rfind("chop: ", 0) == 0 && r.note.find("came out") != std::string::npos && in_time()) {
            Params p2 = p; p2.local_chop = false;
            RegridStats r2 = local_relay(q, region, *prep, p2, t_lay);
            std::printf("[quad-dyntopo]   chopped lay refused (%s); unchopped: %s\n", r.note.c_str(), r2.why ? r2.note.c_str() : "kept");
            if (!r2.why) r = r2;
        }
        // A band lay that didn't come off: the rectangle lay instead (the mesh is untouched until a lay is kept)
        if (r.why && r.band && in_time()) {
            Params p2 = p; p2.local_band = false;
            RegridStats r2 = local_relay(q, region, *prep, p2, t_lay);
            std::printf("[quad-dyntopo]   band lay failed (%s); rectangle lay: %s\n", r.note.c_str(), r2.why ? r2.note.c_str() : "kept");
            if (!r2.why) r = r2;
        }
        st.regrid = r;
        if (!r.why && !r.reused.empty()) {   // ids used again have no "before" (as with the tube regrid)
            pre_rg = pre0; before_rg = before0; prep = &pre_rg; befp = &before_rg;
            for (int v : r.reused) for (int k = 0; k < 3; ++k)
                pre_rg[3 * size_t(v) + k] = before_rg[3 * size_t(v) + k] = q.V[3 * size_t(v) + k];
        }
    } else
#endif
    if (p.regrid) {
        std::vector<char> laid;
        for (int pass = 0; pass < 4; ++pass) {
            RegridStats r = regrid_tube(q, region, *prep, p, &laid);
            if (r.why) { if (pass == 0) st.regrid = r; break; }
            RegridStats& a = st.regrid;
            if (pass == 0) a = RegridStats{};
            a.why = nullptr; ++a.tubes;
            a.rings += r.rings; a.reductions += r.reductions; a.faces_removed += r.faces_removed; a.faces_added += r.faces_added;
            a.columns = std::max(a.columns, r.columns); a.tip_columns = r.tip_columns; a.cap_a = r.cap_a; a.cap_b = r.cap_b;
            a.length = std::max(a.length, r.length); a.opening_radius = std::max(a.opening_radius, r.opening_radius);
            a.ms += r.ms;
            a.made.insert(a.made.end(), r.made.begin(), r.made.end());
            a.reused.insert(a.reused.end(), r.reused.begin(), r.reused.end());
            a.orphans.insert(a.orphans.end(), r.orphans.begin(), r.orphans.end());
            laid.resize(q.nv(), 0);
            for (int v : r.made) laid[v] = 1;
            if (!r.reused.empty()) {
                if (prep != &pre_rg) { pre_rg = pre0; before_rg = before0; prep = &pre_rg; befp = &before_rg; }
                for (int v : r.reused) for (int k = 0; k < 3; ++k)
                    pre_rg[3 * size_t(v) + k] = before_rg[3 * size_t(v) + k] = q.V[3 * size_t(v) + k];
            }
        }
    }
    const std::vector<float>& pre = *prep;
    const std::vector<float>& before = *befp;
#if !defined(QDT_STANDALONE) || defined(QDT_LOCAL_LAY)
    if (p.local_lay && st.regrid.why && !p.square_unlaid) return st;   // no lay kept: the stroke as sculpted (Params)
#endif
    // Square up first: a pull diagonal to the grid makes diamonds, and cutting a diamond only makes smaller
    // diamonds. Squares first, then the cuts restore the density, then square up what the cuts made.
    float qsize = 0;
    Session s;
    s.judge = &before;   // the mesh as sculpted: cut where the stroke stretched, not where square-up moved it
    auto ts = std::chrono::steady_clock::now();
    std::vector<int> sq1 = out_of_shape(q, region, p.square_aspect, p.square_lean, qsize, &pre);
    if (p.square_rounds > 0 && !sq1.empty()) square_up_settled(q, sq1, p.square_rounds, 0.002f * qsize);
    st.squared = int(sq1.size());
    st.ms_square = ms(ts);
    if (p.coarsen > 0) coarsen(q, region, p, st);
    // One pass cuts each quad once; a stroke that stretched it 3x needs more. Repeat on the touched area plus
    // what the last pass made, until nothing is left past the bar (a pen-up pass sees the whole stretch at once).
    for (int pass = 0; pass < (p.cuts ? 4 : 0); ++pass) {
        const int nv_before = q.nv();
        Stats r = refine(q, s, region, p);
        st.refine.splits += r.splits; st.refine.refused += r.refused; st.refine.ms += r.ms;
        st.refine.faces_added += r.faces_added; st.refine.verts_added += r.verts_added; st.refine.gated += r.gated;
        if (r.splits == 0) break;
        for (int v = nv_before; v < q.nv(); ++v) region.push_back(v);
    }
    st.nv_refined = q.nv();
    // faces an earlier stroke left waiting (odd, unpaired) near this one get another chance to pair
    if (p.cuts) {
        for (int v : region) for (int f : q.vf[v]) if (q.F[f].n > 4) s.waiting.insert(f);
        st.close = close(q, s, p);
    }
    if (p.square_rounds > 0) {
        ts = std::chrono::steady_clock::now();
        std::vector<int> sq2 = out_of_shape(q, region, p.square_aspect, p.square_lean, qsize, &pre);
        if (!sq2.empty()) square_up_settled(q, sq2, p.square_rounds, 0.002f * qsize);
        st.squared += int(sq2.size());
        st.ms_square += ms(ts);
    }
    return st;
}

// ---- pen-up input dump (offline replay of a real stroke) ----
namespace {
template <class T> void put(FILE* f, const std::vector<T>& v) {
    const uint64_t n = v.size();
    std::fwrite(&n, 8, 1, f);
    if (n) std::fwrite(v.data(), sizeof(T), n, f);
}
template <class T> bool get(FILE* f, std::vector<T>& v) {
    uint64_t n = 0;
    if (std::fread(&n, 8, 1, f) != 1 || n > (uint64_t(1) << 32)) return false;
    v.resize(size_t(n));
    return !n || std::fread(v.data(), sizeof(T), size_t(n), f) == size_t(n);
}
}  // namespace

bool dump_pen_up(const char* path, const Mesh& q, const std::vector<int>& region, const std::vector<float>& pre,
                 const std::vector<float>& sculpted, const Params& p) {
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    const uint32_t head[3] = { 0x44544451u /* QDTD */, 1u, uint32_t(sizeof(Params)) };
    std::fwrite(head, 4, 3, f);
    std::fwrite(&p, sizeof(Params), 1, f);
    put(f, q.V); put(f, q.F); put(f, q.par); put(f, q.parw);
    // the face lists as they are (their order steers some walks; a fresh build could order them differently)
    std::vector<int> cnt, ids;
    cnt.reserve(q.vf.size());
    for (const auto& l : q.vf) { cnt.push_back(int(l.size())); ids.insert(ids.end(), l.begin(), l.end()); }
    put(f, cnt); put(f, ids);
    put(f, region); put(f, pre); put(f, sculpted);
    const bool ok = std::ferror(f) == 0;
    std::fclose(f);
    return ok;
}

bool load_pen_up(const char* path, Mesh& q, std::vector<int>& region, std::vector<float>& pre,
                 std::vector<float>& sculpted, Params& p) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    uint32_t head[3] = {};
    // fields are only ever added at the end: an older dump's Params is a prefix, the rest keeps this build's defaults
    p = Params();
    bool ok = std::fread(head, 4, 3, f) == 3 && head[0] == 0x44544451u && head[1] == 1u && head[2] >= 64 && head[2] <= sizeof(Params)
           && std::fread(&p, head[2], 1, f) == 1;
    std::vector<int> cnt, ids;
    ok = ok && get(f, q.V) && get(f, q.F) && get(f, q.par) && get(f, q.parw) && get(f, cnt) && get(f, ids)
            && get(f, region) && get(f, pre) && get(f, sculpted);
    std::fclose(f);
    if (!ok) return false;
    q.vf.assign(cnt.size(), {});
    size_t at = 0;
    for (size_t v = 0; v < cnt.size(); ++v) {
        if (at + size_t(cnt[v]) > ids.size()) return false;
        q.vf[v].assign(ids.begin() + long(at), ids.begin() + long(at + size_t(cnt[v])));
        at += size_t(cnt[v]);
    }
    return true;
}

}  // namespace quad_dyntopo

#ifndef QDT_STANDALONE
namespace quad_dyntopo {

namespace {
}  // namespace

// The cache's own fingerprint of the mesh it was made from (topo_version moves on every adjacency rebuild).
// Writes are in place now, so a triangle list rearranged behind the cache's back would be written over wrongly:
// fingerprint all of it (about a millisecond at 550k tris), not just its ends.
static uint64_t index_hash(const ::Mesh& m) {
    uint64_t h0 = 1469598103934665603ull, h1 = 0x9E3779B97F4A7C15ull;
    const size_t n = m.indices.size();
    size_t i = 0;
    for (; i + 1 < n; i += 2) { h0 = (h0 ^ m.indices[i]) * 1099511628211ull; h1 = (h1 ^ m.indices[i + 1]) * 0x100000001B3ull; }
    if (i < n) h0 = (h0 ^ m.indices[i]) * 1099511628211ull;
    return h0 ^ (h1 * 31);
}

void cache_stamp(Cache& c, const ::Mesh& m, uint32_t entity) {
    c.ihash = index_hash(m);
    c.entity = entity; c.topo = m.topo_version; c.vc = m.vertex_count(); c.tc = m.tri_count();
    c.first = m.indices.empty() ? 0 : m.indices.front();
    c.last  = m.indices.empty() ? 0 : m.indices.back();
}

namespace {
bool matches(const Cache& c, const ::Mesh& m, uint32_t entity) {
    return c.valid && c.entity == entity && c.topo == m.topo_version && c.vc == m.vertex_count()
        && c.tc == m.tri_count() && !m.indices.empty() && c.first == m.indices.front() && c.last == m.indices.back()
        && c.ihash == index_hash(m);
}
int count_poles(const Mesh& q) {
    int n = 0;
    for (const auto& l : q.vf) n += l.size() != 4 && !l.empty();   // empty = left over by a regrid, no faces
    return n;
}
}  // namespace

void cache_sync_positions(Cache& c, const ::Mesh& m, uint32_t entity) {
    if (!matches(c, m, entity)) return;
    const uint32_t n = std::min<uint32_t>(m.vertex_count(), uint32_t(c.q.nv()));
    for (uint32_t v = 0; v < n; ++v) { c.q.V[3 * v] = m.pos_x[v]; c.q.V[3 * v + 1] = m.pos_y[v]; c.q.V[3 * v + 2] = m.pos_z[v]; }
}

bool cache_ensure(Cache& c, const ::Mesh& m, uint32_t entity, const char*& why) {
    why = nullptr;
    if (matches(c, m, entity)) return true;
    c.valid = false;
    if (!m.paint_layers.empty()) { why = "Quad dyntopo: not on a mesh with paint layers yet"; return false; }
    const uint32_t tc = m.tri_count();
    std::vector<int32_t> mate;
    std::vector<uint8_t> kd;   // per tri: which edge is the hidden diagonal
    if (!m.quad_mates(mate)) { why = "Quad dyntopo needs a quad mesh: run Quad Patch Layout first"; return false; }
    kd = m.quad_diag;
    // Lone triangles: a fan an earlier stroke left where a cut end found no partner. Each connected group of them is
    // one 5- to 8-sided face; its straightest corners are the cut midpoints. Anything else is a real triangle mesh.
    std::vector<Face> waiting;
    std::vector<std::vector<uint32_t>> waiting_tris;
    {
        std::unordered_map<uint64_t, uint32_t> edge;   // directed edge of a lone tri -> tri
        std::vector<uint32_t> lone;
        for (uint32_t t = 0; t < tc; ++t) if (mate[t] < 0) {
            lone.push_back(t);
            const uint32_t* i = &m.indices[size_t(t) * 3];
            for (int e = 0; e < 3; ++e) edge[(uint64_t(i[e]) << 32) | i[(e + 1) % 3]] = t;
        }
        std::unordered_map<uint32_t, uint32_t> parent;
        std::function<uint32_t(uint32_t)> find = [&](uint32_t x) { while (parent[x] != x) x = parent[x] = parent[parent[x]]; return x; };
        for (uint32_t t : lone) parent[t] = t;
        for (uint32_t t : lone) {
            const uint32_t* i = &m.indices[size_t(t) * 3];
            for (int e = 0; e < 3; ++e) {
                auto it = edge.find((uint64_t(i[(e + 1) % 3]) << 32) | i[e]);
                if (it != edge.end()) parent[find(t)] = find(it->second);
            }
        }
        std::unordered_map<uint32_t, std::vector<uint32_t>> groups;
        for (uint32_t t : lone) groups[find(t)].push_back(t);
        for (auto& [root, tris] : groups) {
            // the group's outline: edges whose reverse isn't in the group, chained
            std::unordered_map<uint32_t, uint32_t> next;
            bool ok = true;
            std::unordered_set<uint32_t> in(tris.begin(), tris.end());
            for (uint32_t t : tris) {
                const uint32_t* i = &m.indices[size_t(t) * 3];
                for (int e = 0; e < 3; ++e) {
                    const uint32_t a = i[e], b = i[(e + 1) % 3];
                    auto it = edge.find((uint64_t(b) << 32) | a);
                    if (it != edge.end() && in.count(it->second)) continue;
                    if (next.count(a)) ok = false;
                    next[a] = b;
                }
            }
            std::vector<int> cyc;
            if (ok && !next.empty()) {
                uint32_t start = next.begin()->first, v = start;
                do { cyc.push_back(int(v)); auto it = next.find(v); if (it == next.end()) { ok = false; break; } v = it->second; }
                while (v != start && cyc.size() <= 8);
                if (v != start || cyc.size() != next.size()) ok = false;
            }
            const int n = int(cyc.size());
            if (!ok || n < 4 || n > 8) {
                std::printf("[quad-dyntopo] a group of %zu lone triangle(s) isn't a face (outline %d, %s)\n",
                            tris.size(), n, ok ? "closed" : "not one loop");
                why = "Quad dyntopo: this mesh has triangles too, it needs all quads";
                return false;
            }
            // midpoints: the n-4 straightest corners, never two side by side
            std::vector<std::pair<float, int>> straight;
            for (int k = 0; k < n; ++k) {
                const int a = cyc[(k + n - 1) % n], b = cyc[k], cc = cyc[(k + 1) % n];
                float ux = m.pos_x[a] - m.pos_x[b], uy = m.pos_y[a] - m.pos_y[b], uz = m.pos_z[a] - m.pos_z[b];
                float wx = m.pos_x[cc] - m.pos_x[b], wy = m.pos_y[cc] - m.pos_y[b], wz = m.pos_z[cc] - m.pos_z[b];
                float cs = (ux * wx + uy * wy + uz * wz) / (std::sqrt((ux * ux + uy * uy + uz * uz) * (wx * wx + wy * wy + wz * wz)) + 1e-30f);
                straight.push_back({ cs, k });   // -1 = a straight line through b
            }
            // every way to pick n-4 corners with no two side by side (n <= 8: at most 70), the straightest wins
            std::vector<float> cs_at(n);
            for (auto [cs, k] : straight) cs_at[k] = cs;
            std::vector<char> mid(n, 0);
            int need = n - 4, best_mask = -1;
            float best_sum = 1e30f;
            for (int mask = 0; mask < (1 << n); ++mask) {
                if (int(std::bitset<32>(unsigned(mask)).count()) != need) continue;  // not __builtin_popcount: MSVC lacks it
                bool adj = false;
                for (int k = 0; k < n; ++k) if ((mask >> k & 1) && (mask >> ((k + 1) % n) & 1)) adj = true;
                if (adj) continue;
                float sum = 0;
                for (int k = 0; k < n; ++k) if (mask >> k & 1) sum += cs_at[k];
                if (sum < best_sum) { best_sum = sum; best_mask = mask; }
            }
            if (best_mask >= 0) { for (int k = 0; k < n; ++k) mid[k] = char(best_mask >> k & 1); need = 0; }
            if (need) { why = "Quad dyntopo: this mesh has triangles too, it needs all quads"; return false; }
            Face f;
            f.n = uint8_t(n); f.cm = 0;
            for (int k = 0; k < n; ++k) { f.v[k] = cyc[k]; if (!mid[k]) f.cm |= uint8_t(1u << k); }
            if (tris.size() != size_t(n - 2)) {   // a vertex inside the group: not a fan of one face
                why = "Quad dyntopo: this mesh has triangles too, it needs all quads";
                return false;
            }
            waiting.push_back(f);
            waiting_tris.push_back(tris);
        }
    }
    std::vector<int> quads;
    quads.reserve(size_t(tc) * 2);
    c.ftri.clear(); c.fnt.clear();
    c.towner.assign(tc, -1);
    for (uint32_t t = 0; t < tc; ++t) {
        const int u = mate[t];
        if (u < 0 || uint32_t(u) < t) continue;
        {
            const int fi = int(c.ftri.size());
            c.ftri.push_back({ int(t), u, -1, -1, -1, -1 }); c.fnt.push_back(2);
            c.towner[t] = fi; c.towner[u] = fi;
        }
        const uint32_t* i = &m.indices[size_t(t) * 3];
        const int k = kd[t];
        const uint32_t a = i[k], b = i[(k + 1) % 3], cc = i[(k + 2) % 3];
        const uint32_t* j = &m.indices[size_t(u) * 3];
        uint32_t w = j[0];
        for (int r = 0; r < 3; ++r) if (j[r] != a && j[r] != b) w = j[r];
        // tri (a, b, c) with the hidden diagonal a-b, its mate (b, a, w): the quad runs b, c, a, w
        quads.insert(quads.end(), { int(b), int(cc), int(a), int(w) });
    }
    const uint32_t vc = m.vertex_count();
    c.q.V.resize(size_t(vc) * 3);
    for (uint32_t v = 0; v < vc; ++v) { c.q.V[3 * v] = m.pos_x[v]; c.q.V[3 * v + 1] = m.pos_y[v]; c.q.V[3 * v + 2] = m.pos_z[v]; }
    for (const auto& tris : waiting_tris) {
        const int fi = int(c.ftri.size());
        std::array<int, 6> sl{ -1, -1, -1, -1, -1, -1 };
        for (size_t k = 0; k < tris.size(); ++k) { sl[k] = int(tris[k]); c.towner[tris[k]] = fi; }
        c.ftri.push_back(sl); c.fnt.push_back(uint8_t(tris.size()));
    }
    c.q.build(quads, waiting);
    c.Fw = c.q.F;
    c.valid = true;
    cache_stamp(c, m, entity);
    std::printf("[quad-dyntopo] quad view: %d quads, %d verts, %d poles, %zu waiting face(s) from earlier strokes (sizes as of now)\n",
                c.q.nf(), c.q.nv(), count_poles(c.q), waiting.size());
    return true;
}

static bool same_face(const Face& a, const Face& b) {
    if (a.n != b.n) return false;
    for (int i = 0; i < a.n; ++i) if (a.v[i] != b.v[i]) return false;
    return true;
}

// Rewrite only the faces that differ from what was last written: their old triangle slots are freed, their new
// triangles take free slots first, then go on the end; leftover holes are filled from the end. Records every slot
// that changed (or went away) in the patch, with its content before and after. Returns the faces it wrote.
static std::vector<int> write_changed(::Mesh& m, Cache& c, TopoPatch& patch) {
    const Mesh& q = c.q;
    const uint32_t tc0 = m.tri_count();
    std::vector<int> dirty;
    for (int fi = 0; fi < q.nf(); ++fi)
        if (fi >= int(c.Fw.size()) || !same_face(q.F[fi], c.Fw[fi])) dirty.push_back(fi);
    // faces past the end are gone (a regrid laid fewer than it took): their triangles are freed below
    std::vector<int> gone_slots;
    for (int fi = q.nf(); fi < int(c.ftri.size()); ++fi)
        for (int k = 0; k < c.fnt[fi]; ++k) gone_slots.push_back(c.ftri[fi][k]);
    c.ftri.resize(q.nf(), { -1, -1, -1, -1, -1, -1 });
    c.fnt.resize(q.nf(), 0);
    // first touch of a slot keeps what was there (if it existed)
    std::unordered_map<uint32_t, uint32_t> seen;   // slot -> row in the patch
    auto touch = [&](uint32_t sl) {
        if (seen.count(sl)) return;
        seen[sl] = uint32_t(patch.slots.size());
        patch.slots.push_back(sl);
        if (sl < tc0) {
            patch.idx0.insert(patch.idx0.end(), { m.indices[3 * size_t(sl)], m.indices[3 * size_t(sl) + 1], m.indices[3 * size_t(sl) + 2] });
            patch.qd0.push_back(m.quad_diag[sl]);
        } else {
            patch.idx0.insert(patch.idx0.end(), { 0u, 0u, 0u });
            patch.qd0.push_back(0xFF);
        }
    };
    std::vector<int> freed;
    for (int sl : gone_slots) { freed.push_back(sl); c.towner[sl] = -1; }
    for (int fi : dirty)
        for (int k = 0; k < c.fnt[fi]; ++k) { freed.push_back(c.ftri[fi][k]); c.towner[c.ftri[fi][k]] = -1; }
    std::sort(freed.begin(), freed.end(), std::greater<int>());   // pop the lowest first
    uint32_t tc = tc0;
    auto put = [&](uint32_t sl, uint32_t a, uint32_t b, uint32_t cc, uint8_t qd) {
        touch(sl);
        if (sl >= m.tri_count()) { m.indices.resize(3 * size_t(sl + 1)); m.quad_diag.resize(sl + 1); }
        m.indices[3 * size_t(sl)] = a; m.indices[3 * size_t(sl) + 1] = b; m.indices[3 * size_t(sl) + 2] = cc;
        m.quad_diag[sl] = qd;
    };
    for (int fi : dirty) {
        const Face& f = q.F[fi];
        uint32_t tri[6][3]; uint8_t qd[6]; int nt = 0;
        if (f.n == 4) {
            tri[0][0] = f.v[0]; tri[0][1] = f.v[1]; tri[0][2] = f.v[2]; qd[0] = 2;
            tri[1][0] = f.v[0]; tri[1][1] = f.v[2]; tri[1][2] = f.v[3]; qd[1] = 0;
            nt = 2;
        } else {   // an end nothing could pair: a fan of lone triangles
            for (int i = 1; i + 1 < f.n; ++i) { tri[nt][0] = f.v[0]; tri[nt][1] = f.v[i]; tri[nt][2] = f.v[i + 1]; qd[nt] = 0xFF; ++nt; }
        }
        for (int k = 0; k < nt; ++k) {
            uint32_t sl;
            if (!freed.empty()) { sl = uint32_t(freed.back()); freed.pop_back(); }
            else sl = tc++;
            put(sl, tri[k][0], tri[k][1], tri[k][2], qd[k]);
            c.ftri[fi][k] = int(sl);
            if (sl >= c.towner.size()) c.towner.resize(sl + 1, -1);
            c.towner[sl] = fi;
        }
        for (int k = nt; k < 6; ++k) c.ftri[fi][k] = -1;
        c.fnt[fi] = uint8_t(nt);
    }
    // holes left over: move the last triangle into the lowest hole until none are left below the end
    std::sort(freed.begin(), freed.end());
    std::unordered_set<int> hole(freed.begin(), freed.end());
    size_t lo = 0;
    while (!hole.empty()) {
        const uint32_t last = tc - 1;
        if (hole.count(int(last))) { touch(last); hole.erase(int(last)); --tc; continue; }
        while (!hole.count(freed[lo])) ++lo;
        const uint32_t sl = uint32_t(freed[lo]);
        hole.erase(int(sl));
        touch(last);
        put(sl, m.indices[3 * size_t(last)], m.indices[3 * size_t(last) + 1], m.indices[3 * size_t(last) + 2], m.quad_diag[last]);
        const int fo = c.towner[last];
        for (int k = 0; k < c.fnt[fo]; ++k) if (c.ftri[fo][k] == int(last)) c.ftri[fo][k] = int(sl);
        c.towner[sl] = fo; c.towner[last] = -1;
        --tc;
    }
    m.indices.resize(3 * size_t(tc)); m.quad_diag.resize(tc);
    c.towner.resize(tc);
    // what each touched slot holds now
    patch.tc0 = tc0; patch.tc1 = tc;
    patch.idx1.resize(patch.idx0.size()); patch.qd1.resize(patch.qd0.size());
    for (size_t r = 0; r < patch.slots.size(); ++r) {
        const uint32_t sl = patch.slots[r];
        if (sl < tc) {
            for (int k = 0; k < 3; ++k) patch.idx1[3 * r + k] = m.indices[3 * size_t(sl) + k];
            patch.qd1[r] = m.quad_diag[sl];
        } else {
            for (int k = 0; k < 3; ++k) patch.idx1[3 * r + k] = 0;
            patch.qd1[r] = 0xFF;
        }
    }
    c.Fw.resize(q.nf());
    for (int fi : dirty) c.Fw[fi] = q.F[fi];
    return dirty;
}

static void finish_topology(::Mesh& m) {
    const uint32_t vc = m.vertex_count();
    m.norm_x.resize(vc); m.norm_y.resize(vc); m.norm_z.resize(vc);
    m.mirror_x_map.clear();
    m.build_adjacency();
    m.recompute_normals();
    m.invalidate_mirror_symmetry();
}

bool after_stroke_begin(Cache& c, const ::Mesh& m, uint32_t entity, const std::vector<uint32_t>& touched,
                        StrokeLay& L, AppStats& st) {
    L = StrokeLay{};
    if (!matches(c, m, entity)) return false;
    auto t0 = std::chrono::steady_clock::now();
    Mesh& q = c.q;
    const uint32_t vc0 = L.vc0 = m.vertex_count();
    L.pre.assign(q.V.begin(), q.V.begin() + size_t(vc0) * 3);   // the cache still holds the last pen-up
    for (uint32_t v = 0; v < vc0; ++v) { q.V[3 * v] = m.pos_x[v]; q.V[3 * v + 1] = m.pos_y[v]; q.V[3 * v + 2] = m.pos_z[v]; }
    L.region.reserve(touched.size());
    for (uint32_t v : touched) if (v < vc0) L.region.push_back(int(v));
    st.ms_sync = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (L.region.empty()) return false;
    st.poles0 = count_poles(q);
    L.before.assign(q.V.begin(), q.V.begin() + size_t(vc0) * 3);
    L.go = true;
    return true;
}

void after_stroke_lay(Cache& c, const Params& p, StrokeLay& L, AppStats& st) {
    if (!L.go) return;
    Mesh& q = c.q;
    const uint32_t vc0 = L.vc0;
    // dev: CHISEL_QDT_DUMP=prefix saves this pen-up's input as prefix-NN.bin (the last 16 strokes, numbered from
    // launch), for quad-dyntopo-harness/qdt_draw --replay.
    // CHISEL_QDT_DUMP_BAD=1: every stroke numbered (no wrap), kept only when its re-lay was refused as bad (a
    // whole recorded session replayed leaves just the ones to look at).
    const bool dump_bad = std::getenv("CHISEL_QDT_DUMP_BAD") && std::getenv("CHISEL_QDT_DUMP_BAD")[0] == '1';
    char dump_path[1024] = "";
    if (const char* dp = std::getenv("CHISEL_QDT_DUMP")) {
        static int n = 0;
        if (dump_bad) std::snprintf(dump_path, sizeof dump_path, "%s-%04d.bin", dp, n);
        else std::snprintf(dump_path, sizeof dump_path, "%s-%02d.bin", dp, n % 16);
        const bool saved = dump_pen_up(dump_path, q, L.region, L.pre, L.before, p);
        if (!dump_bad) std::printf("[quad-dyntopo] stroke %d: input %s %s\n", n, saved ? "saved to" : "NOT saved to", dump_path);
        ++n;
    }
    L.pu = pen_up(q, L.region, L.pre, L.before, p);
    const PenUp& pu = L.pu;
    if (dump_bad && dump_path[0]) {
        // CHISEL_QDT_DUMP_RANGE=A-B: strokes A..B kept as well, refused or not
        static int dn = -1; ++dn;
        int ra = -1, rb = -1;
        if (const char* rg = std::getenv("CHISEL_QDT_DUMP_RANGE")) std::sscanf(rg, "%d-%d", &ra, &rb);
        const bool in_range = dn >= ra && dn <= rb;
        if (in_range) std::printf("[quad-dyntopo] stroke kept (in range): %s\n", dump_path);
        else if (pu.regrid.note.find("quads bad") == std::string::npos) std::remove(dump_path);
        else std::printf("[quad-dyntopo] refused stroke kept: %s\n", dump_path);
    }
    st.refine = pu.refine; st.close = pu.close; st.squared = pu.squared; st.nv_refined = pu.nv_refined;
    st.ms_square = pu.ms_square;
    st.regrid = pu.regrid;
    if (q.nv() == int(vc0) && st.squared == 0 && pu.regrid.made.empty()) return;   // nothing cut, squared or laid
    st.poles1 = count_poles(q);
    L.laid = true;
}

bool after_stroke(Cache& c, ::Mesh& m, uint32_t entity, const std::vector<uint32_t>& touched, const Params& p,
                  TopoPatch& patch, AppStats& st) {
    StrokeLay L;
    if (!after_stroke_begin(c, m, entity, touched, L, st)) return false;
    after_stroke_lay(c, p, L, st);
    return after_stroke_write(c, m, entity, touched, L, patch, st);
}

bool after_stroke_write(Cache& c, ::Mesh& m, uint32_t entity, const std::vector<uint32_t>& touched, StrokeLay& L,
                        TopoPatch& patch, AppStats& st) {
    if (!L.laid) return false;
    // Run off the main thread, the lay was made from the mesh as begin read it: anything that changed the mesh
    // since (it shouldn't: strokes, undo, levels and remeshes wait) makes it stale, and the cache with it.
    if (!matches(c, m, entity) || m.vertex_count() != L.vc0) {
        c.valid = false;
        std::printf("[quad-dyntopo]   the mesh changed while the lay ran: nothing kept\n");
        return false;
    }
    auto ms = [](std::chrono::steady_clock::time_point t) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    };
    Mesh& q = c.q;
    const uint32_t vc0 = L.vc0;
    const std::vector<float>& before = L.before;
    const PenUp& pu = L.pu;
    auto t1 = std::chrono::steady_clock::now();

    patch = TopoPatch{};
    patch.vc0 = vc0;
    patch.vc1 = uint32_t(q.nv());
    for (uint32_t v = 0; v < vc0; ++v) {
        const float* a = &before[3 * v];
        const float* b = &q.V[3 * v];
        if (a[0] != b[0] || a[1] != b[1] || a[2] != b[2]) {
            patch.moved.push_back(v);
            patch.moved0.insert(patch.moved0.end(), { a[0], a[1], a[2] });
            patch.moved1.insert(patch.moved1.end(), { b[0], b[1], b[2] });
        }
    }
    patch.add_pos.assign(q.V.begin() + size_t(vc0) * 3, q.V.end());
    // new vertices take colour / mask / density from what they were made between (parents always older), with
    // the weights a regrid gave them (none = equal shares)
    const uint32_t vc1 = patch.vc1;
    const bool has_color = m.color.size() == vc0, has_mask = m.mask.size() == vc0, has_den = m.density.size() == vc0;
    struct Attr { uint32_t color = 0; float mask = 0, den = 0; };
    auto blend = [&](uint32_t v) {
        const int* pp = &q.par[4 * size_t(v)];
        const float* pw = &q.parw[4 * size_t(v)];
        float w[4] = { 0, 0, 0, 0 }, ws = 0;
        int n = 0;
        for (int k = 0; k < 4; ++k) if (pp[k] >= 0) { ++n; ws += pw[k]; }
        for (int k = 0; k < 4; ++k) if (pp[k] >= 0) w[k] = ws > 0 ? pw[k] / ws : 1.0f / n;
        Attr a;
        float ch[4] = { 0, 0, 0, 0 };
        for (int k = 0; k < 4; ++k) {
            if (pp[k] < 0) continue;
            if (has_color) for (int s = 0; s < 4; ++s) ch[s] += w[k] * float((m.color[pp[k]] >> (8 * s)) & 255);
            if (has_mask) a.mask += w[k] * m.mask[pp[k]];
            if (has_den) a.den += w[k] * m.density[pp[k]];
        }
        if (has_color) for (int s = 0; s < 4; ++s) a.color |= (uint32_t(std::min(255.0f, ch[s] + 0.5f)) & 255) << (8 * s);
        return a;
    };
    // A regrid's vertices blend the patch as it was, so all of theirs are worked out before any is written (some
    // take the ids of vertices that are parents of others).
    const RegridStats& rg = pu.regrid;
    std::vector<char> by_regrid(vc1, 0);
    std::vector<Attr> rga(rg.made.size());
    for (size_t k = 0; k < rg.made.size(); ++k) { by_regrid[rg.made[k]] = 1; rga[k] = blend(uint32_t(rg.made[k])); }
    if (has_color) m.color.resize(vc1);
    if (has_mask) m.mask.resize(vc1);
    if (has_den) m.density.resize(vc1);
    for (size_t k = 0; k < rg.made.size(); ++k) {
        const uint32_t v = uint32_t(rg.made[k]);
        if (v < vc0) {   // an old id used again: undo needs what it held
            patch.reused.push_back(v);
            if (has_color) { patch.recolor0.push_back(m.color[v]); patch.recolor1.push_back(rga[k].color); }
            if (has_mask) { patch.remask0.push_back(m.mask[v]); patch.remask1.push_back(rga[k].mask); }
            if (has_den) { patch.reden0.push_back(m.density[v]); patch.reden1.push_back(rga[k].den); }
        }
        if (has_color) m.color[v] = rga[k].color;
        if (has_mask) m.mask[v] = rga[k].mask;
        if (has_den) m.density[v] = rga[k].den;
    }
    for (uint32_t v = vc0; v < vc1; ++v) {
        if (by_regrid[v]) continue;
        const Attr a = blend(v);
        if (has_color) m.color[v] = a.color;
        if (has_mask) m.mask[v] = a.mask;
        if (has_den) m.density[v] = a.den;
    }
    if (has_color) patch.add_color.assign(m.color.begin() + vc0, m.color.end());
    if (has_mask) patch.add_mask.assign(m.mask.begin() + vc0, m.mask.end());
    if (has_den) patch.add_density.assign(m.density.begin() + vc0, m.density.end());

    m.pos_x.resize(vc1); m.pos_y.resize(vc1); m.pos_z.resize(vc1);
    for (uint32_t v = 0; v < vc1; ++v) { m.pos_x[v] = q.V[3 * v]; m.pos_y[v] = q.V[3 * v + 1]; m.pos_z[v] = q.V[3 * v + 2]; }
    st.ms_patch = ms(t1);
    auto tw = std::chrono::steady_clock::now();
    const std::vector<int> wrote = write_changed(m, c, patch);
    st.ms_wmesh = ms(tw);
    {
        const uint32_t vc = m.vertex_count();
        m.norm_x.resize(vc); m.norm_y.resize(vc); m.norm_z.resize(vc);
        m.mirror_x_map.clear();
        tw = std::chrono::steady_clock::now();
        m.build_adjacency();
        st.ms_adj = ms(tw);
        tw = std::chrono::steady_clock::now();
        // Normals only where something changed: the stroke's vertices, the slid ones, the new ones, the corners of
        // every face rewritten (the rest of the mesh kept its shape and its normals).
        std::vector<uint32_t> dn;
        dn.reserve(touched.size() + patch.moved.size() + (vc1 - vc0) + wrote.size() * 4);
        for (uint32_t v : touched) if (v < vc) dn.push_back(v);
        for (uint32_t v : patch.moved) dn.push_back(v);
        for (uint32_t v = vc0; v < vc1; ++v) dn.push_back(v);
        for (int fi : wrote) for (int i = 0; i < q.F[fi].n; ++i) dn.push_back(uint32_t(q.F[fi].v[i]));
        std::sort(dn.begin(), dn.end()); dn.erase(std::unique(dn.begin(), dn.end()), dn.end());
        m.recompute_normals_partial(dn);
        m.invalidate_mirror_symmetry();
        st.ms_norm = ms(tw);
    }
    cache_stamp(c, m, entity);
    st.ms_write = ms(t1);
    return true;
}

// The patch's vertices in every paint layer, the active one (Mesh::color) included. Before anything else in the
// mesh changes: a new vertex mixes what its sources hold now, and some land on ids that are sources of others.
static void layers_apply(::Mesh& m, const TopoPatch& p, bool forward) {
    PaintLayerStack& s = m.paint_layers;
    const uint32_t vc = forward ? p.vc1 : p.vc0;
    std::vector<uint32_t> ids, px;
    std::vector<std::pair<uint32_t, uint32_t>> rows;
    for (int i = 0; i < int(s.layers.size()); ++i) {
        PaintLayer& L = s.layers[i];
        const bool act = i == s.active, own = L.id == p.color_id;
        rows.clear();
        if (forward && !p.made.empty()) {
            for (size_t k = 0; k < p.made.size(); ++k) {
                uint32_t c[3];
                for (int j = 0; j < 3; ++j) c[j] = paint_layers_value(s, m.color, i, p.made_src[3 * k + j]);
                rows.push_back({ p.made[k], paint_mix3(c, &p.made_w[3 * k]) });
            }
        } else {
            const std::vector<uint32_t>* re = own ? (forward ? &p.recolor1 : &p.recolor0) : nullptr;
            if (!own && !forward) for (const TopoPatch::LayerPx& u : p.under) if (u.id == L.id) re = &u.px0;
            if (re) for (size_t k = 0; k < p.reused.size() && k < re->size(); ++k) rows.push_back({ p.reused[k], (*re)[k] });
            if (forward) for (uint32_t v = p.vc0; v < p.vc1; ++v) {
                const size_t k = v - p.vc0;
                rows.push_back({ v, own && k < p.add_color.size() ? p.add_color[k] : L.id == 0 ? 0xFFFFFFFFu : 0u });
            }
        }
        if (act) {
            if (m.color.empty()) continue;      // unpainted Base stays that way
            m.color.resize(vc, L.id == 0 ? 0xFFFFFFFFu : 0u);
            for (const auto& r : rows) if (r.first < vc) m.color[r.first] = r.second;
            continue;
        }
        std::sort(rows.begin(), rows.end());
        ids.clear(); px.clear();
        for (const auto& r : rows) { ids.push_back(r.first); px.push_back(r.second); }
        paint_layer_write(L, vc, ids, px);
    }
}

void topo_patch_apply(::Mesh& m, const TopoPatch& p, bool forward, ::TopoEdit* edit) {
    const uint32_t vc = forward ? p.vc1 : p.vc0;
    const uint32_t tc = forward ? p.tc1 : p.tc0;
    ::TopoEdit local_edit;
    ::TopoEdit& ed = edit ? *edit : local_edit;
    ed = ::TopoEdit{};
    ed.vc0 = m.vertex_count(); ed.tc0 = m.tri_count(); ed.topo0 = m.topo_version;
    const bool layered = !m.paint_layers.empty();
    if (layered) layers_apply(m, p, forward);
    // Normals as they are now must be the whole mesh's; an imported normal map's own are put back by the full pass only.
    const bool local = m.norm_x.size() == ed.vc0 && m.map_pos.empty();
    const auto& idx = forward ? p.idx1 : p.idx0;
    const auto& qd = forward ? p.qd1 : p.qd0;
    m.indices.resize(3 * size_t(std::max(p.tc0, p.tc1)));
    m.quad_diag.resize(std::max(p.tc0, p.tc1));
    for (size_t r = 0; r < p.slots.size(); ++r) {
        const uint32_t sl = p.slots[r];
        if (sl >= tc) continue;
        for (int k = 0; k < 3; ++k) m.indices[3 * size_t(sl) + k] = idx[3 * r + k];
        m.quad_diag[sl] = qd[r];
    }
    m.indices.resize(3 * size_t(tc)); m.quad_diag.resize(tc);
    m.pos_x.resize(vc); m.pos_y.resize(vc); m.pos_z.resize(vc);
    const auto& mp = forward ? p.moved1 : p.moved0;
    for (size_t k = 0; k < p.moved.size(); ++k) {
        const uint32_t v = p.moved[k];
        m.pos_x[v] = mp[3 * k]; m.pos_y[v] = mp[3 * k + 1]; m.pos_z[v] = mp[3 * k + 2];
    }
    // With what an unpainted vertex has: the patch notes no colour when it was made before
    // the first paint stroke, and a redo can bring it onto a mesh that has the array now.
    if (!m.color.empty()) m.color.resize(vc, 0xFFFFFFFFu);
    if (!m.mask.empty()) m.mask.resize(vc, 0.0f);
    if (!m.density.empty()) m.density.resize(vc, 0.5f);
    if (forward) {
        for (uint32_t v = p.vc0; v < p.vc1; ++v) {
            const size_t k = v - p.vc0;
            m.pos_x[v] = p.add_pos[3 * k]; m.pos_y[v] = p.add_pos[3 * k + 1]; m.pos_z[v] = p.add_pos[3 * k + 2];
            if (!layered && !p.add_color.empty() && m.color.size() == vc) m.color[v] = p.add_color[k];
            if (!p.add_mask.empty() && m.mask.size() == vc) m.mask[v] = p.add_mask[k];
            if (!p.add_density.empty() && m.density.size() == vc) m.density[v] = p.add_density[k];
        }
    }
    {   // old ids a regrid laid new vertices on
        const auto& rc = forward ? p.recolor1 : p.recolor0;
        const auto& rm = forward ? p.remask1 : p.remask0;
        const auto& rd = forward ? p.reden1 : p.reden0;
        for (size_t k = 0; k < p.reused.size(); ++k) {
            const uint32_t v = p.reused[k];
            if (!layered && k < rc.size() && v < m.color.size()) m.color[v] = rc[k];
            if (k < rm.size() && v < m.mask.size()) m.mask[v] = rm[k];
            if (k < rd.size() && v < m.density.size()) m.density[v] = rd[k];
        }
    }
    if (!local || !m.splice_adjacency(p.slots, forward ? p.idx0 : p.idx1, ed.vc0, ed.tc0, ed.adj)) {
        finish_topology(m);
        return;
    }
    m.norm_x.resize(vc); m.norm_y.resize(vc); m.norm_z.resize(vc);
    m.mirror_x_map.clear();
    std::vector<uint32_t> dn;
    dn.reserve(ed.adj.changed + p.moved.size());
    for (uint32_t i = 0; i < ed.adj.changed; ++i) dn.push_back(ed.adj.edit[5 * size_t(i)]);
    for (uint32_t v : p.moved) if (v < vc) dn.push_back(v);   // twice in it does no harm
    m.recompute_normals_partial(dn, &ed.verts);
    m.invalidate_mirror_symmetry();
    for (uint32_t sl : p.slots) if (sl < tc) ed.slots.push_back(sl);
    for (uint32_t v : p.reused) if (v < std::min(vc, ed.vc0)) ed.attrs.push_back(v);
    for (uint32_t v = ed.vc0; v < vc; ++v) ed.attrs.push_back(v);
    std::sort(ed.attrs.begin(), ed.attrs.end()); ed.attrs.erase(std::unique(ed.attrs.begin(), ed.attrs.end()), ed.attrs.end());
    ed.topo1 = m.topo_version;
    ed.ok = true;
}

}  // namespace quad_dyntopo
#endif
