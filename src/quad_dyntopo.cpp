#include "quad_dyntopo.h"

#ifndef QDT_STANDALONE
#include "mesh.h"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <atomic>
#include <thread>
#include <functional>
#include <cmath>
#include <cstdio>
#include <queue>
#include <unordered_map>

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
        } else {
            if (x0 > bar && x0 > p.min_len) { todo.push_back({ fi, 0 }); todo.push_back({ fi, 2 }); }
            if (x1 > bar && x1 > p.min_len) { todo.push_back({ fi, 1 }); todo.push_back({ fi, 3 }); }
        }
    }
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

}  // namespace quad_dyntopo

#ifndef QDT_STANDALONE
namespace quad_dyntopo {

namespace {
uint32_t avg_rgba(uint32_t a, uint32_t b, uint32_t c, uint32_t d, int n) {
    uint32_t out = 0;
    for (int sh = 0; sh < 32; sh += 8) {
        uint32_t s = ((a >> sh) & 255) + ((b >> sh) & 255) + (n > 2 ? ((c >> sh) & 255) + ((d >> sh) & 255) : 0);
        out |= ((s + n / 2) / n & 255) << sh;
    }
    return out;
}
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
    for (const auto& l : q.vf) n += l.size() != 4;
    return n;
}
}  // namespace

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
                if (__builtin_popcount(unsigned(mask)) != need) continue;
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

bool after_stroke(Cache& c, ::Mesh& m, uint32_t entity, const std::vector<uint32_t>& touched, const Params& p,
                  TopoPatch& patch, AppStats& st) {
    if (!matches(c, m, entity)) return false;
    auto t0 = std::chrono::steady_clock::now();
    auto ms = [](std::chrono::steady_clock::time_point t) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    };
    Mesh& q = c.q;
    const uint32_t vc0 = m.vertex_count();
    const std::vector<float> pre(q.V.begin(), q.V.begin() + size_t(vc0) * 3);   // the cache still holds the last pen-up
    for (uint32_t v = 0; v < vc0; ++v) { q.V[3 * v] = m.pos_x[v]; q.V[3 * v + 1] = m.pos_y[v]; q.V[3 * v + 2] = m.pos_z[v]; }
    std::vector<int> region;
    region.reserve(touched.size());
    for (uint32_t v : touched) if (v < vc0) region.push_back(int(v));
    st.ms_sync = ms(t0);
    if (region.empty()) return false;
    st.poles0 = count_poles(q);
    const std::vector<float> before(q.V.begin(), q.V.begin() + size_t(vc0) * 3);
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
    // One pass cuts each quad once; a stroke that stretched it 3x needs more. Repeat on the touched area plus
    // what the last pass made, until nothing is left past the bar (a pen-up pass sees the whole stretch at once).
    for (int pass = 0; pass < 4; ++pass) {
        const int nv_before = q.nv();
        Stats r = refine(q, s, region, p);
        st.refine.splits += r.splits; st.refine.refused += r.refused; st.refine.ms += r.ms;
        st.refine.faces_added += r.faces_added; st.refine.verts_added += r.verts_added; st.refine.gated += r.gated;
        if (r.splits == 0) break;
        for (int v = nv_before; v < q.nv(); ++v) region.push_back(v);
    }
    st.nv_refined = q.nv();
    // faces an earlier stroke left waiting (odd, unpaired) near this one get another chance to pair
    for (int v : region) for (int f : q.vf[v]) if (q.F[f].n > 4) s.waiting.insert(f);
    st.close = close(q, s, p);
    if (p.square_rounds > 0) {
        ts = std::chrono::steady_clock::now();
        std::vector<int> sq2 = out_of_shape(q, region, p.square_aspect, p.square_lean, qsize, &pre);
        if (!sq2.empty()) square_up_settled(q, sq2, p.square_rounds, 0.002f * qsize);
        st.squared += int(sq2.size());
        st.ms_square += ms(ts);
    }
    if (q.nv() == int(vc0) && st.squared == 0) return false;   // nothing cut, nothing squared
    st.poles1 = count_poles(q);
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
    // new vertices take colour / mask / density from what they were made between (parents always older)
    const uint32_t vc1 = patch.vc1;
    const bool has_color = m.color.size() == vc0, has_mask = m.mask.size() == vc0, has_den = m.density.size() == vc0;
    if (has_color) m.color.resize(vc1);
    if (has_mask) m.mask.resize(vc1);
    if (has_den) m.density.resize(vc1);
    for (uint32_t v = vc0; v < vc1; ++v) {
        const int* pp = &q.par[4 * size_t(v)];
        const int n = pp[2] >= 0 ? 4 : 2;
        if (has_color) m.color[v] = avg_rgba(m.color[pp[0]], m.color[pp[1]], n > 2 ? m.color[pp[2]] : 0, n > 2 ? m.color[pp[3]] : 0, n);
        float sm = 0, sd = 0;
        for (int k = 0; k < n; ++k) { if (has_mask) sm += m.mask[pp[k]]; if (has_den) sd += m.density[pp[k]]; }
        if (has_mask) m.mask[v] = sm / n;
        if (has_den) m.density[v] = sd / n;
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

void topo_patch_apply(::Mesh& m, const TopoPatch& p, bool forward) {
    const uint32_t vc = forward ? p.vc1 : p.vc0;
    const uint32_t tc = forward ? p.tc1 : p.tc0;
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
    if (!m.color.empty()) m.color.resize(vc);
    if (!m.mask.empty()) m.mask.resize(vc);
    if (!m.density.empty()) m.density.resize(vc);
    if (forward) {
        for (uint32_t v = p.vc0; v < p.vc1; ++v) {
            const size_t k = v - p.vc0;
            m.pos_x[v] = p.add_pos[3 * k]; m.pos_y[v] = p.add_pos[3 * k + 1]; m.pos_z[v] = p.add_pos[3 * k + 2];
            if (!p.add_color.empty() && m.color.size() == vc) m.color[v] = p.add_color[k];
            if (!p.add_mask.empty() && m.mask.size() == vc) m.mask[v] = p.add_mask[k];
            if (!p.add_density.empty() && m.density.size() == vc) m.density[v] = p.add_density[k];
        }
    }
    finish_topology(m);
}

}  // namespace quad_dyntopo
#endif
