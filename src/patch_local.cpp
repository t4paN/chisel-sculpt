// Local Patch Layout: re-lay a region of a mesh with the patch layout engine and stitch it into the untouched rest.
// Spec + chunk plan: local-patch-layout-spec.md (CHISEL root). This file so far (C0): the mesh in and out, the
// border between the region and the rest, the fixes that make the region layable, and the audit that guards the
// rule everything else leans on: the kept part never changes.
#include "patch_layout.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <optional>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace patch_layout {

namespace {

inline uint64_t ekey(int a, int b) { return (uint64_t(uint32_t(a)) << 32) | uint32_t(b); }

// Directed edge a->b -> the triangle slot 3t+k it comes from. A closed manifold mesh has each directed edge once.
struct HalfEdges {
    std::unordered_map<uint64_t, int> he;
    int dup = 0;
    void build(const std::vector<int32_t>& F) {
        he.clear(); dup = 0;
        he.reserve(F.size() * 2);
        for (int s = 0; s < int(F.size()); ++s) {
            const int t = s / 3, k = s % 3;
            const int a = F[s], b = F[3 * t + (k + 1) % 3];
            if (!he.emplace(ekey(a, b), s).second) ++dup;
        }
    }
    int find(int a, int b) const { auto it = he.find(ekey(a, b)); return it == he.end() ? -1 : it->second; }
};

double dist(const std::vector<double>& V, int a, int b) {
    const double x = V[3 * a] - V[3 * b], y = V[3 * a + 1] - V[3 * b + 1], z = V[3 * a + 2] - V[3 * b + 2];
    return std::sqrt(x * x + y * y + z * z);
}

// A triangle as an order-free key: rotated so its smallest vertex leads (winding kept), plus its quad diagonal as
// the two vertices it joins (0 = lone), mixed into 64 bits. K's faces before must all turn up again after.
uint64_t mix(uint64_t h) {
    h ^= h >> 33; h *= 0xff51afd7ed558ccdull; h ^= h >> 33; h *= 0xc4ceb9fe1a85ec53ull; h ^= h >> 33;
    return h;
}
uint64_t tri_key(const LocalMesh& m, int t) {
    const int32_t* f = &m.F[3 * t];
    int r = 0;
    if (f[1] < f[r]) r = 1;
    if (f[2] < f[r]) r = 2;
    uint64_t h = mix(uint64_t(uint32_t(f[r])) + 0x9e3779b97f4a7c15ull);
    h = mix(h ^ uint32_t(f[(r + 1) % 3]));
    h = mix(h ^ uint32_t(f[(r + 2) % 3]));
    const uint8_t d = t < int(m.quad_diag.size()) ? m.quad_diag[t] : 0xFF;
    if (d < 3) {
        int a = f[d], b = f[(d + 1) % 3];
        if (a > b) std::swap(a, b);
        h = mix(h ^ (ekey(a, b) + 1));
    }
    return h;
}

}  // namespace

bool load_obj_local(const std::string& path, LocalMesh& m, std::vector<int>& face_tri, std::string& err) {
    std::ifstream f(path);
    if (!f) { err = "can't open " + path; return false; }
    m = LocalMesh();
    face_tri.assign(1, 0);
    std::string line;
    std::vector<int> ids;
    while (std::getline(f, line)) {
        if (line.size() > 2 && line[0] == 'v' && line[1] == ' ') {
            std::istringstream s(line.substr(2)); double x = 0, y = 0, z = 0; s >> x >> y >> z;
            m.V.push_back(x); m.V.push_back(y); m.V.push_back(z);
        } else if (line.size() > 2 && line[0] == 'f' && line[1] == ' ') {
            std::istringstream s(line.substr(2)); std::string t;
            ids.clear();
            while (s >> t) ids.push_back(std::atoi(t.c_str()) - 1);
            if (ids.size() == 4) {   // (a b c) + (a c d): the diagonal is edge 2 (c -> a) of one, edge 0 (a -> c) of the other
                m.F.insert(m.F.end(), { ids[0], ids[1], ids[2], ids[0], ids[2], ids[3] });
                m.quad_diag.push_back(2); m.quad_diag.push_back(0);
            } else {
                for (size_t k = 1; k + 1 < ids.size(); ++k) {
                    m.F.insert(m.F.end(), { ids[0], ids[k], ids[k + 1] });
                    m.quad_diag.push_back(0xFF);
                }
            }
            face_tri.push_back(int(m.F.size() / 3));
        }
    }
    const int nv = int(m.V.size() / 3);
    for (int32_t v : m.F) if (v < 0 || v >= nv) { err = path + ": face index out of range"; return false; }
    return true;
}

void local_mates(const LocalMesh& m, std::vector<int>& mate) {
    const int nt = int(m.F.size() / 3);
    mate.assign(nt, -1);
    HalfEdges H; H.build(m.F);
    for (int t = 0; t < nt; ++t) {
        const uint8_t d = m.quad_diag[t];
        if (d > 2) continue;
        const int s = H.find(m.F[3 * t + (d + 1) % 3], m.F[3 * t + d]);
        if (s < 0) continue;
        const int u = s / 3;
        if (m.quad_diag[u] == s % 3) mate[t] = u;
    }
}

// Local Patch Layout C5: the region grown to a rectangle of the quad grid (patch_layout.h). Each quad gets a
// grid cell by walking the quads out from the region's deepest one, edge by edge (a quad's edge k points in
// direction base + k); a pole breaks the walk's agreement, so the box must hold none.
namespace {
struct QuadView {
    const LocalMesh& m;
    std::vector<int> mate;
    HalfEdges H;
    std::vector<std::array<int, 4>> qc;   // corners in order round the face
    std::vector<std::array<int, 2>> qt;   // its two triangles
    std::vector<int> qof;                 // triangle -> quad, -1 = lone
    std::vector<int> vq, vl;              // per vertex: quads round it, lone triangles round it
    explicit QuadView(const LocalMesh& mm) : m(mm) {
        const int nt = int(m.F.size() / 3), nv = int(m.V.size() / 3);
        local_mates(m, mate);
        H.build(m.F);
        qof.assign(size_t(nt), -1);
        for (int t = 0; t < nt; ++t) {   // the triangle's corners, diagonal taken out, the mate's far corner put in
            if (mate[t] < t) continue;
            const int d = m.quad_diag[t], u = mate[t];
            const int32_t* a = &m.F[3 * t];
            int x = -1;
            for (int k = 0; k < 3; ++k) { const int w = m.F[3 * u + k]; if (w != a[d] && w != a[(d + 1) % 3]) x = w; }
            qof[t] = qof[u] = int(qc.size());
            qc.push_back({a[(d + 1) % 3], a[(d + 2) % 3], a[d], x}); qt.push_back({t, u});
        }
        vq.assign(size_t(nv), 0); vl.assign(size_t(nv), 0);
        for (const auto& c : qc) for (int v : c) vq[size_t(v)]++;
        for (int t = 0; t < nt; ++t) if (mate[t] < 0) for (int k = 0; k < 3; ++k) vl[size_t(m.F[3 * t + k])]++;
    }
    int nq() const { return int(qc.size()); }
    bool regular(int v) const { return vq[size_t(v)] == 4 && !vl[size_t(v)]; }
    // the quad over edge e of q, and that edge's index there
    bool across(int q, int e, int& q2, int& e2) const {
        const int A = qc[size_t(q)][size_t(e)], B = qc[size_t(q)][size_t((e + 1) % 4)];
        const int h = H.find(B, A);
        if (h < 0 || qof[size_t(h / 3)] < 0) return false;
        q2 = qof[size_t(h / 3)];
        for (int k = 0; k < 4; ++k) if (qc[size_t(q2)][size_t(k)] == B && qc[size_t(q2)][size_t((k + 1) % 4)] == A) { e2 = k; return true; }
        return false;
    }
};
inline uint64_t ukey(int a, int b) { return a < b ? ekey(a, b) : ekey(b, a); }

// Grid cells (i, j) for the quads round rq, walking out from rq's deepest quad. fence (optional): edges the walk
// never crosses (grid lines out of poles: the chop's block walls).
struct GridWalk {
    std::unordered_map<int64_t, int> cell;   // (i, j) -> quad; -2 = two quads claim it (a pole between)
    std::vector<int> qi, qj;
    int clash = 0, nr = 0;
    static int64_t ck(int i, int j) { return (int64_t(i) << 32) ^ int64_t(uint32_t(j)); }
};
bool grid_walk(const QuadView& G, const std::vector<char>& rq, int margin, const std::unordered_set<uint64_t>* fence,
               GridWalk& W, std::string& note) {
    const int nq = G.nq();
    W.nr = 0;
    for (int q = 0; q < nq; ++q) W.nr += rq[size_t(q)] != 0;
    if (!W.nr) { note = "no whole quads in the region"; return false; }
    auto step = [&](int q, int e, int& q2, int& e2) {
        if (!G.across(q, e, q2, e2)) return false;
        return !fence || !fence->count(ukey(G.qc[size_t(q)][size_t(e)], G.qc[size_t(q)][size_t((e + 1) % 4)]));
    };
    // the region's deepest quad: the last reached walking in from its edge
    std::vector<int> depth(size_t(nq), -1), fr;
    for (int q = 0; q < nq; ++q) {
        if (!rq[size_t(q)]) continue;
        bool edge = false;
        for (int e = 0; e < 4 && !edge; ++e) { int q2, e2; edge = !step(q, e, q2, e2) || !rq[size_t(q2)]; }
        if (edge) { depth[size_t(q)] = 0; fr.push_back(q); }
    }
    int seed = fr.empty() ? -1 : fr[0];
    for (size_t i = 0; i < fr.size(); ++i) {
        const int q = fr[i]; seed = q;
        for (int e = 0; e < 4; ++e) {
            int q2, e2;
            if (step(q, e, q2, e2) && rq[size_t(q2)] && depth[size_t(q2)] < 0) { depth[size_t(q2)] = depth[size_t(q)] + 1; fr.push_back(q2); }
        }
    }
    if (seed < 0) { note = "the region has no inside"; return false; }
    // grid cells, walking out from the seed as far as the region's reach plus the margin and a little more
    int reach = 0;
    W.qi.assign(size_t(nq), INT32_MIN); W.qj.assign(size_t(nq), 0);
    std::vector<int> qb(size_t(nq), 0), dist(size_t(nq), -1);
    std::vector<int> bfs{seed}; W.qi[size_t(seed)] = 0; W.qj[size_t(seed)] = 0; dist[size_t(seed)] = 0;
    const int di[4] = {1, 0, -1, 0}, dj[4] = {0, 1, 0, -1};
    W.cell.clear(); W.cell[GridWalk::ck(0, 0)] = seed;
    W.clash = 0;
    int found = 0;   // region quads reached: the walk goes on past its reach until it has them all (a block's
                     // share can be two bits joined only the long way round)
    for (size_t i = 0; i < bfs.size(); ++i) {
        const int q = bfs[i];
        if (rq[size_t(q)]) { reach = std::max(reach, dist[size_t(q)]); ++found; }
        if (found == W.nr && dist[size_t(q)] > 2 * reach + margin + 4 && !rq[size_t(q)]) continue;
        if (dist[size_t(q)] > 4000) break;
        for (int e = 0; e < 4; ++e) {
            int q2, e2;
            if (!step(q, e, q2, e2)) continue;
            const int D = (qb[size_t(q)] + e) & 3;
            const int i2 = W.qi[size_t(q)] + di[D], j2 = W.qj[size_t(q)] + dj[D], b2 = (D + 2 - e2) & 3;
            if (W.qi[size_t(q2)] != INT32_MIN) {
                if (W.qi[size_t(q2)] != i2 || W.qj[size_t(q2)] != j2 || qb[size_t(q2)] != b2) ++W.clash;
                continue;
            }
            W.qi[size_t(q2)] = i2; W.qj[size_t(q2)] = j2; qb[size_t(q2)] = b2; dist[size_t(q2)] = dist[size_t(q)] + 1;
            auto it = W.cell.find(GridWalk::ck(i2, j2));
            if (it == W.cell.end()) W.cell[GridWalk::ck(i2, j2)] = q2; else it->second = -2;
            bfs.push_back(q2);
        }
    }
    for (int q = 0; q < nq; ++q) if (rq[size_t(q)] && W.qi[size_t(q)] == INT32_MIN) { note = "a region quad the walk didn't reach"; return false; }
    return true;
}

// The box of the cells' extent plus the margin, a side pulled in where it would take a pole (or a clash, or a gap,
// or a cell past lim: i0 i1 j0 j1, inclusive) in. ok_pole (optional, per vertex): an irregular vertex that may sit on
// the box (a block's corner pole). True: box = the quads.
bool grid_box(const QuadView& G, const GridWalk& W, const std::vector<std::array<int, 2>>& cells, const int lim[4], int margin,
              const std::vector<char>* ok_pole, std::vector<int>& box, std::string& note) {
    int i0 = INT32_MAX, i1 = INT32_MIN, j0 = INT32_MAX, j1 = INT32_MIN;
    for (const auto& c : cells) { i0 = std::min(i0, c[0]); i1 = std::max(i1, c[0]); j0 = std::min(j0, c[1]); j1 = std::max(j1, c[1]); }
    int m4[4] = {margin, margin, margin, margin};   // -i, +i, -j, +j
    auto bad_cell = [&](int i, int j, int& why) {
        if (i < lim[0] || i > lim[1] || j < lim[2] || j > lim[3]) { why = 3; return true; }
        auto it = W.cell.find(GridWalk::ck(i, j));
        if (it == W.cell.end()) { why = 0; return true; }
        if (it->second < 0) { why = 1; return true; }
        for (int v : G.qc[size_t(it->second)])
            if (!G.regular(v) && !(ok_pole && (*ok_pole)[size_t(v)])) { why = 2; return true; }
        return false;
    };
    for (int round = 0; round < 4 * (margin + 1) + 1; ++round) {
        const int a0 = i0 - m4[0], a1 = i1 + m4[1], b0 = j0 - m4[2], b1 = j1 + m4[3];
        int bi = 0, bj = 0, why = -1;
        for (int i = a0; i <= a1 && why < 0; ++i) for (int j = b0; j <= b1; ++j) if (bad_cell(i, j, why)) { bi = i; bj = j; break; }
        if (why < 0) {
            box.clear();
            for (int i = a0; i <= a1; ++i) for (int j = b0; j <= b1; ++j) box.push_back(W.cell.at(GridWalk::ck(i, j)));
            char buf[200];
            std::snprintf(buf, sizeof buf, "%d x %d quads (region %zu quads, margins %d %d %d %d%s)", a1 - a0 + 1, b1 - b0 + 1, cells.size(),
                          m4[0], m4[1], m4[2], m4[3], W.clash ? ", poles beyond it" : "");
            note = buf;
            return true;
        }
        // pull in the side the bad cell is nearest, if it is in the margin
        int side = -1, best = INT32_MAX;
        const int d4[4] = {bi - a0, a1 - bi, bj - b0, b1 - bj};
        for (int k = 0; k < 4; ++k) if (d4[k] < m4[k] && d4[k] < best) { best = d4[k]; side = k; }
        if (side < 0) {
            if (std::getenv("CHISEL_CHOP_DEBUG"))
                std::printf("[chop-debug] bad cell (%d %d) why %d in box i %d..%d j %d..%d (cells i %d..%d j %d..%d), clash %d, %zu cells walked\n",
                            bi, bj, why, a0, a1, b0, b1, i0, i1, j0, j1, W.clash, W.cell.size());
            const char* w = why == 0 ? "a pole (the grid has a gap there)" : why == 1 ? "a pole (the grid walk disagrees there)"
                          : why == 2 ? "a pole" : "a cut";
            note = std::string("the region's own box holds ") + w; return false;
        }
        m4[side] -= best + 1;   // the side moves in just past the bad cell (best < the margin, so it stays >= 0)
    }
    note = "no box found"; return false;
}

// A block's share of the piece as rectangles: one box if it fits and the share fills it well enough, else cut along
// the grid line that leaves the least box area on the two sides, each side boxed (and cut) the same way, never past
// the cut (lim). A Draw stroke over a cube corner leaves the third face an L-shaped strip down two of its sides:
// one box would re-lay the whole corner of that face (or run off the cut-out); two strips is what it is.
bool grid_split(const QuadView& G, const GridWalk& W, const std::vector<std::array<int, 2>>& cells, const int lim[4], int margin,
                const std::vector<char>* ok_pole, int depth, std::vector<std::vector<int>>& boxes, std::string& note) {
    std::vector<int> box;
    const bool ok = grid_box(G, W, cells, lim, margin, ok_pole, box, note);
    auto area = [](const std::vector<std::array<int, 2>>& cs, int ax, int lo, int hi) {   // bbox area of cs with cs[ax] in [lo, hi]
        int a0 = INT32_MAX, a1 = INT32_MIN, b0 = INT32_MAX, b1 = INT32_MIN; long n = 0;
        for (const auto& c : cs) {
            if (c[size_t(ax)] < lo || c[size_t(ax)] > hi) continue;
            a0 = std::min(a0, c[0]); a1 = std::max(a1, c[0]); b0 = std::min(b0, c[1]); b1 = std::max(b1, c[1]); ++n;
        }
        return n ? long(a1 - a0 + 1) * long(b1 - b0 + 1) : 0L;
    };
    const long whole = area(cells, 0, INT32_MIN, INT32_MAX);
    const double fill = double(cells.size()) / double(std::max(1L, whole));
    if (std::getenv("CHISEL_CHOP_DEBUG"))
        std::printf("[chop-debug] %*sdepth %d: %zu cells, box %ld, fill %.2f, %s\n", 2 * depth, "", depth, cells.size(), whole, fill, ok ? note.c_str() : ("NO: " + note).c_str());
    if (ok && (fill >= 0.4 || depth >= 4)) { boxes.push_back(box); return true; }
    if (depth >= 4) return false;
    int bax = -1, bk = 0; long bc = whole;
    for (int ax = 0; ax < 2; ++ax) {
        int lo = INT32_MAX, hi = INT32_MIN;
        for (const auto& c : cells) { lo = std::min(lo, c[size_t(ax)]); hi = std::max(hi, c[size_t(ax)]); }
        for (int k = lo; k < hi; ++k) {
            const long a = area(cells, ax, INT32_MIN, k), b = area(cells, ax, k + 1, INT32_MAX);
            if (a && b && a + b < bc) { bc = a + b; bax = ax; bk = k; }
        }
    }
    if (bax >= 0 && double(bc) < 0.8 * double(whole)) {
        std::vector<std::array<int, 2>> A, B;
        for (const auto& c : cells) (c[size_t(bax)] <= bk ? A : B).push_back(c);
        int la[4] = {lim[0], lim[1], lim[2], lim[3]}, lb[4] = {lim[0], lim[1], lim[2], lim[3]};
        la[2 * bax + 1] = std::min(la[2 * bax + 1], bk); lb[2 * bax] = std::max(lb[2 * bax], bk + 1);
        std::vector<std::vector<int>> sub;
        std::string na, nb;
        if (grid_split(G, W, A, la, margin, ok_pole, depth + 1, sub, na) && grid_split(G, W, B, lb, margin, ok_pole, depth + 1, sub, nb)) {
            boxes.insert(boxes.end(), sub.begin(), sub.end());
            note = na + " | " + nb;
            return true;
        }
    }
    if (ok) { boxes.push_back(box); return true; }
    return false;
}
}  // namespace

struct LocalQuadIndex {
    QuadView G;
    std::vector<std::vector<int>> vqs;   // per vertex: its quads (the chop's)
    explicit LocalQuadIndex(const LocalMesh& m) : G(m), vqs(m.V.size() / 3) {
        for (int q = 0; q < G.nq(); ++q) for (int v : G.qc[size_t(q)]) vqs[size_t(v)].push_back(q);
    }
};
std::shared_ptr<const LocalQuadIndex> local_quad_index(const LocalMesh& m) { return std::make_shared<const LocalQuadIndex>(m); }

bool local_rect_region(const LocalMesh& m, std::vector<char>& in_r, int margin, std::string& note, const LocalQuadIndex* idx) {
    std::optional<QuadView> own;
    const QuadView& G = idx && &idx->G.m == &m ? idx->G : own.emplace(m);
    std::vector<char> rq(size_t(G.nq()), 0);
    for (int q = 0; q < G.nq(); ++q) rq[size_t(q)] = in_r[size_t(G.qt[size_t(q)][0])] && in_r[size_t(G.qt[size_t(q)][1])];
    GridWalk W;
    if (!grid_walk(G, rq, margin, nullptr, W, note)) return false;
    std::vector<std::array<int, 2>> cells;
    for (int q = 0; q < G.nq(); ++q) if (rq[size_t(q)]) cells.push_back({W.qi[size_t(q)], W.qj[size_t(q)]});
    const int nolim[4] = {INT32_MIN, INT32_MAX, INT32_MIN, INT32_MAX};
    std::vector<int> box;
    if (!grid_box(G, W, cells, nolim, margin, nullptr, box, note)) return false;
    std::vector<char> out(in_r.size(), 0);
    for (int q : box) out[size_t(G.qt[size_t(q)][0])] = out[size_t(G.qt[size_t(q)][1])] = 1;
    in_r.swap(out);
    return true;
}

// The chop (patch_layout.h). Grid lines are traced straight out of every pole near the piece, all at once one
// step a round (a line stops at a pole, at the cut-out's rim, or where another line already passed: lines that
// meet in the same round all stop, so a mirrored mesh chops mirrored). The lines cut the grid into blocks with
// no pole inside, each pole at blocks' corners; each block's share of the piece is grown to its own rectangle,
// with the lines as walls it can't cross.
bool local_chop_region(const LocalMesh& m, const std::vector<char>& in_r, int margin,
                       std::vector<std::vector<char>>& rects, std::string& note, const LocalQuadIndex* idx) {
    std::optional<QuadView> own;
    const QuadView& G = idx && &idx->G.m == &m ? idx->G : own.emplace(m);
    const int nq = G.nq(), nv = int(m.V.size() / 3);
    std::vector<char> rq(size_t(nq), 0);
    int nr = 0;
    for (int q = 0; q < nq; ++q) { rq[size_t(q)] = in_r[size_t(G.qt[size_t(q)][0])] && in_r[size_t(G.qt[size_t(q)][1])]; nr += rq[size_t(q)]; }
    if (!nr) { note = "no whole quads in the region"; return false; }
    // per vertex: its quads, and its neighbours along quad edges
    std::vector<std::vector<int>> own_vqs;
    if (own) {   // no index handed in: build them here
        own_vqs.resize(size_t(nv));
        for (int q = 0; q < nq; ++q) for (int v : G.qc[size_t(q)]) own_vqs[size_t(v)].push_back(q);
    }
    const std::vector<std::vector<int>>& vqs = own ? own_vqs : idx->vqs;
    // the poles that count: on the piece or within margin + 1 rings of it
    std::vector<char> near(size_t(nq), 0), src(size_t(nv), 0);
    {
        std::vector<int> fr, d(size_t(nq), -1);
        for (int q = 0; q < nq; ++q) if (rq[size_t(q)]) { d[size_t(q)] = 0; fr.push_back(q); }
        for (size_t i = 0; i < fr.size(); ++i) {
            const int q = fr[i]; near[size_t(q)] = 1;
            if (d[size_t(q)] > margin) continue;
            for (int v : G.qc[size_t(q)]) for (int q2 : vqs[size_t(v)]) if (d[size_t(q2)] < 0) { d[size_t(q2)] = d[size_t(q)] + 1; fr.push_back(q2); }
        }
    }
    int nsrc = 0;
    for (int q = 0; q < nq; ++q) if (near[size_t(q)]) for (int v : G.qc[size_t(q)]) if (!G.regular(v) && !src[size_t(v)]) { src[size_t(v)] = 1; ++nsrc; }
    // no pole near: no lines, the piece only cut into strips (a diagonal or curved stroke's box is mostly untouched
    // quads, or runs off the cut-out)
    // the lines
    std::unordered_set<uint64_t> fence;
    std::vector<char> online(src);
    struct Line { int prev, at; bool live; };
    std::vector<Line> lines;
    for (int v = 0; v < nv; ++v) {
        if (!src[size_t(v)]) continue;
        std::vector<int> nb;
        for (int q : vqs[size_t(v)]) {
            const auto& c = G.qc[size_t(q)];
            for (int k = 0; k < 4; ++k) if (c[size_t(k)] == v) { nb.push_back(c[size_t((k + 1) % 4)]); nb.push_back(c[size_t((k + 3) % 4)]); }
        }
        std::sort(nb.begin(), nb.end()); nb.erase(std::unique(nb.begin(), nb.end()), nb.end());
        for (int w : nb) lines.push_back({v, w, true});
    }
    // next vertex straight on from (u -> w) at a regular w: the one of its 4 neighbours that shares no quad with u
    auto straight = [&](int u, int w) {
        std::vector<int> side{u};
        for (int q : vqs[size_t(w)]) {
            const auto& c = G.qc[size_t(q)];
            for (int k = 0; k < 4; ++k) if (c[size_t(k)] == w) {
                const int a = c[size_t((k + 1) % 4)], b = c[size_t((k + 3) % 4)];
                if (a == u) side.push_back(b);
                if (b == u) side.push_back(a);
            }
        }
        for (int q : vqs[size_t(w)]) {
            const auto& c = G.qc[size_t(q)];
            for (int k = 0; k < 4; ++k) if (c[size_t(k)] == w)
                for (int x : {c[size_t((k + 1) % 4)], c[size_t((k + 3) % 4)]})
                    if (std::find(side.begin(), side.end(), x) == side.end()) return x;
        }
        return -1;
    };
    for (int round = 0; round < 4 * nv; ++round) {
        // every live line steps onto its `at` vertex this round: mark its edge, then decide who goes on
        std::unordered_map<int, int> arrivals;
        int live = 0;
        for (auto& L : lines) if (L.live) { fence.insert(ukey(L.prev, L.at)); arrivals[L.at]++; ++live; }
        if (!live) break;
        for (auto& L : lines) {
            if (!L.live) continue;
            if (online[size_t(L.at)] || arrivals[L.at] > 1 || !G.regular(L.at)) { L.live = false; continue; }
        }
        for (auto& L : lines) if (L.live) online[size_t(L.at)] = 1;
        for (auto& L : lines) {
            if (!L.live) continue;
            const int nx = straight(L.prev, L.at);
            if (nx < 0) { L.live = false; continue; }
            L.prev = L.at; L.at = nx;
        }
    }
    // blocks: quads joined across edges that aren't lines; one rectangle per block holding piece quads
    std::vector<int> blk(size_t(nq), -1);
    int nblk = 0;
    for (int s = 0; s < nq; ++s) {
        if (!rq[size_t(s)] || blk[size_t(s)] >= 0) continue;
        std::vector<int> fr{s}; blk[size_t(s)] = nblk;
        for (size_t i = 0; i < fr.size(); ++i) for (int e = 0; e < 4; ++e) {
            int q2, e2;
            const int q = fr[i];
            if (!G.across(q, e, q2, e2) || blk[size_t(q2)] >= 0) continue;
            if (fence.count(ukey(G.qc[size_t(q)][size_t(e)], G.qc[size_t(q)][size_t((e + 1) % 4)]))) continue;
            blk[size_t(q2)] = nblk; fr.push_back(q2);
        }
        ++nblk;
    }
    rects.clear();
    std::string notes;
    for (int b = 0; b < nblk; ++b) {
        std::vector<char> rb(size_t(nq), 0);
        for (int q = 0; q < nq; ++q) rb[size_t(q)] = rq[size_t(q)] && blk[size_t(q)] == b;
        GridWalk W; std::string nb;
        std::vector<std::vector<int>> boxes;
        std::vector<std::array<int, 2>> cells;
        const int nolim[4] = {INT32_MIN, INT32_MAX, INT32_MIN, INT32_MAX};
        bool ok = grid_walk(G, rb, margin, &fence, W, nb);
        if (ok) {
            for (int q = 0; q < nq; ++q) if (rb[size_t(q)]) cells.push_back({W.qi[size_t(q)], W.qj[size_t(q)]});
            ok = grid_split(G, W, cells, nolim, margin, &src, 0, boxes, nb);
        }
        if (!ok) {
            note = "block " + std::to_string(b) + " of " + std::to_string(nblk) + ": " + nb;
            rects.clear(); return false;
        }
        for (const auto& box : boxes) {
            std::vector<char> r(in_r.size(), 0);
            for (int q : box) r[size_t(G.qt[size_t(q)][0])] = r[size_t(G.qt[size_t(q)][1])] = 1;
            rects.push_back(std::move(r));
        }
        notes += (notes.empty() ? "" : ", ") + std::to_string(boxes.size()) + " rect(s) [" + nb + "]";
    }
    note = std::to_string(nsrc) + " pole(s), " + std::to_string(nblk) + " blocks, " + std::to_string(rects.size()) + " rects: " + notes;
    return true;
}

bool save_obj_local(const std::string& path, const LocalMesh& m) {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    for (size_t i = 0; i + 2 < m.V.size(); i += 3) std::fprintf(f, "v %.9g %.9g %.9g\n", m.V[i], m.V[i + 1], m.V[i + 2]);
    std::vector<int> mate;
    local_mates(m, mate);
    for (int t = 0; t < int(mate.size()); ++t) {
        const int32_t* a = &m.F[3 * t];
        if (mate[t] < 0) { std::fprintf(f, "f %d %d %d\n", a[0] + 1, a[1] + 1, a[2] + 1); continue; }
        if (mate[t] < t) continue;
        // the quad: t's three corners, the mate's corner off the diagonal slotted in after the diagonal's start
        const int d = m.quad_diag[t], u = mate[t];
        int far = -1;
        for (int k = 0; k < 3; ++k) {
            const int w = m.F[3 * u + k];
            if (w != a[d] && w != a[(d + 1) % 3]) far = w;
        }
        // t's corners from the diagonal's end round to its start (end, the corner off it, start), then the mate's
        // far corner closes the loop: (a b c) with diagonal c -> a writes the OBJ quad (a b c d) it was loaded from
        std::fprintf(f, "f %d %d %d %d\n", a[(d + 1) % 3] + 1, a[(d + 2) % 3] + 1, a[d] + 1, far + 1);
    }
    std::fclose(f);
    return true;
}

bool local_border(const LocalMesh& m, std::vector<char>& in_r, LocalBorder& b) {
    b = LocalBorder();
    const int nt = int(m.F.size() / 3), nv = int(m.V.size() / 3);
    if (int(in_r.size()) != nt) { b.why = "region size doesn't match the triangle count"; return false; }
    HalfEdges H; H.build(m.F);
    b.bad_edges = H.dup;
    // twin slot of each triangle edge (-1: open)
    std::vector<int> twin(3 * nt, -1);
    for (int s = 0; s < 3 * nt; ++s) {
        const int t = s / 3, k = s % 3;
        twin[s] = H.find(m.F[3 * t + (k + 1) % 3], m.F[s]);
        if (twin[s] < 0) ++b.open_edges;
    }
    if (b.open_edges || b.bad_edges) {
        char w[160]; std::snprintf(w, sizeof w, "the mesh isn't closed and manifold (%d open edges, %d doubled)", b.open_edges, b.bad_edges);
        b.why = w; return false;
    }
    std::vector<int> mate; local_mates(m, mate);

    // 1. a quad R cuts in two: its R half goes back to K (the border runs along quad edges, never a diagonal).
    //    R only ever shrinks in these fixes: what was kept (masked) stays kept.
    for (int t = 0; t < nt; ++t)
        if (in_r[t] && mate[t] >= 0 && !in_r[mate[t]]) { in_r[t] = 0; ++b.pulled_halves; }

    // outgoing border half-edges per vertex: slot s of an R triangle whose twin is in K
    std::vector<int> nout(nv);
    auto count_out = [&]() {
        std::fill(nout.begin(), nout.end(), 0);
        for (int s = 0; s < 3 * nt; ++s) if (in_r[s / 3] && !in_r[twin[s] / 3]) ++nout[m.F[s]];
    };
    // triangles round each vertex (for the pinch fix)
    std::vector<int> vt_off(nv + 1, 0), vt(3 * nt);
    for (int32_t v : m.F) ++vt_off[v + 1];
    for (int v = 0; v < nv; ++v) vt_off[v + 1] += vt_off[v];
    { std::vector<int> fill(vt_off.begin(), vt_off.end() - 1);
      for (int s = 0; s < 3 * nt; ++s) vt[fill[m.F[s]]++] = s / 3; }

    // 2. pinches: B passes a vertex twice (R touches itself corner to corner, or K does). The R faces round it go
    //    back to K, quads whole; rounds until none is left, as one fix can make the next.
    for (int round = 0; round < 64; ++round) {
        count_out();
        int fixed = 0;
        for (int v = 0; v < nv; ++v) {
            if (nout[v] < 2) continue;
            for (int i = vt_off[v]; i < vt_off[v + 1]; ++i) {
                const int t = vt[i];
                if (!in_r[t]) continue;
                in_r[t] = 0;
                if (mate[t] >= 0) in_r[mate[t]] = 0;
            }
            ++fixed;
        }
        b.pinch_fixes += fixed;
        if (!fixed) break;
    }

    // 3. pieces of R (joined across edges inside R), and parity: each piece's border edge count must be even
    //    (every quad brings 4 edge-ends, every inside edge takes 2). Odd only when the piece holds an odd number of
    //    lone triangles; one moved across B evens it: an R one out (K keeps its old face, unchanged), else a K one in.
    auto label = [&]() {
        b.comp.assign(nt, -1);
        int nc = 0;
        std::vector<int> st;
        for (int t0 = 0; t0 < nt; ++t0) {
            if (!in_r[t0] || b.comp[t0] >= 0) continue;
            b.comp[t0] = nc; st.assign(1, t0);
            while (!st.empty()) {
                const int t = st.back(); st.pop_back();
                for (int k = 0; k < 3; ++k) {
                    const int u = twin[3 * t + k] / 3;
                    if (in_r[u] && b.comp[u] < 0) { b.comp[u] = nc; st.push_back(u); }
                }
            }
            ++nc;
        }
        return nc;
    };
    std::vector<char> onb(nv);
    for (int round = 0; round < 64; ++round) {
        const int nc = label();
        std::vector<int> be(nc, 0);
        std::fill(onb.begin(), onb.end(), 0);
        for (int s = 0; s < 3 * nt; ++s)
            if (in_r[s / 3] && !in_r[twin[s] / 3]) { ++be[b.comp[s / 3]]; onb[m.F[s]] = 1; }
        int odd = -1;
        for (int c = 0; c < nc && odd < 0; ++c) if (be[c] & 1) odd = c;
        if (odd < 0) break;
        // candidates: a lone triangle with exactly one edge on this piece's B, its third corner off B (moving it
        // can't pinch); the one whose B edge is longest
        int best = -1; double bl = -1;
        for (int s = 0; s < 3 * nt; ++s) {
            const int t = s / 3, u = twin[s] / 3;
            if (!(in_r[t] && !in_r[u] && b.comp[t] == odd)) continue;
            for (int side = 0; side < 2; ++side) {   // 0: the R triangle t, 1: the K triangle u
                const int c = side ? u : t;
                if (mate[c] >= 0) continue;
                int nb = 0, opp = -1;
                for (int k = 0; k < 3; ++k) nb += bool(in_r[c]) != bool(in_r[twin[3 * c + k] / 3]);
                if (nb != 1) continue;
                // the corner not on the B edge
                const int a = m.F[s], bb = m.F[3 * t + (s % 3 + 1) % 3];
                for (int k = 0; k < 3; ++k) { const int w = m.F[3 * c + k]; if (w != a && w != bb) opp = w; }
                if (onb[opp]) continue;
                const double l = dist(m.V, a, bb) + (side ? 0.0 : 1e-12);   // R's own triangle first on a tie
                if (l > bl) { bl = l; best = c; }
            }
        }
        if (best < 0) {
            char w[200]; std::snprintf(w, sizeof w, "piece %d has an odd border (%d edges) and no lone triangle on it to move", odd, be[odd]);
            b.why = w;
            break;
        }
        in_r[best] = !in_r[best];
        ++b.parity_moves;
    }

    // 4. loops: chain R's border half-edges, R on the left. At a leftover pinch take the first one out (and say so).
    const int nc = label();
    count_out();
    for (int v = 0; v < nv; ++v) if (nout[v] > 1) ++b.pinches;
    std::unordered_map<int, std::vector<int>> out_of;   // vertex -> border slots leaving it
    for (int s = 0; s < 3 * nt; ++s) if (in_r[s / 3] && !in_r[twin[s] / 3]) out_of[m.F[s]].push_back(s);
    std::vector<char> used(3 * nt, 0);
    for (int s0 = 0; s0 < 3 * nt; ++s0) {
        if (!(in_r[s0 / 3] && !in_r[twin[s0] / 3]) || used[s0]) continue;
        LocalBorder::Loop L; L.comp = b.comp[s0 / 3];
        L.min_edge = 1e300;
        int s = s0;
        while (s >= 0 && !used[s]) {
            used[s] = 1;
            const int a = m.F[s], e = m.F[3 * (s / 3) + (s % 3 + 1) % 3];
            L.v.push_back(a);
            const double l = dist(m.V, a, e);
            L.length += l; L.min_edge = std::min(L.min_edge, l); L.max_edge = std::max(L.max_edge, l);
            int nx = -1;
            auto it = out_of.find(e);
            if (it != out_of.end()) for (int c : it->second) if (!used[c]) { nx = c; break; }
            s = nx;
        }
        b.loops.push_back(std::move(L));
    }

    // 5. pieces: counts, Euler characteristic, genus
    b.comps.assign(nc, LocalBorder::Comp());
    {
        std::vector<int> vc(nv, -1);
        for (int t = 0; t < nt; ++t) {
            const int c = b.comp[t];
            if (c < 0) continue;
            LocalBorder::Comp& C = b.comps[c];
            ++C.tris;
            if (mate[t] > t) ++C.quads;
            for (int k = 0; k < 3; ++k) {
                const int v = m.F[3 * t + k];
                if (vc[v] != c) { vc[v] = c; ++C.verts; }   // a vertex shared by two pieces (a pinch) counts in each
                const int u = twin[3 * t + k] / 3;
                if (!in_r[u]) ++C.edges;                    // border edge: once
                else if (t < u) ++C.edges;                  // inside edge: once from the lower triangle
            }
        }
        for (const auto& L : b.loops) {
            ++b.comps[L.comp].loops;
            b.comps[L.comp].border_edges += int(L.v.size());
        }
        for (auto& C : b.comps) {
            C.euler = C.verts - C.edges + C.tris;
            C.genus = (2 - C.loops - C.euler) / 2;
        }
    }
    if (b.why.empty()) {
        for (int c = 0; c < nc; ++c) {
            const auto& C = b.comps[c];
            char w[200] = "";
            if (C.border_edges & 1) std::snprintf(w, sizeof w, "piece %d: odd border (%d edges)", c, C.border_edges);
            else if (C.genus > 0) std::snprintf(w, sizeof w, "the unmasked area goes all the way round a hole or handle: mask across it first");
            else if (C.loops == 0) std::snprintf(w, sizeof w, "piece %d is the whole surface (no border)", c);
            if (w[0]) { b.why = w; break; }
        }
        if (b.why.empty() && b.pinches) { char w[120]; std::snprintf(w, sizeof w, "B still touches itself at %d vertices", b.pinches); b.why = w; }
        if (b.why.empty() && nc == 0) b.why = "the region is empty";
    }
    b.ok = b.why.empty();
    return b.ok;
}

bool local_audit(const LocalMesh& before, const std::vector<char>& in_r, const LocalMesh& after, std::string& line) {
    const int nt0 = int(before.F.size() / 3), nv0 = int(before.V.size() / 3);
    const int nt1 = int(after.F.size() / 3), nv1 = int(after.V.size() / 3);
    // K's faces: every one must turn up in after, exactly (same corners, same winding, same quad diagonal)
    std::unordered_map<uint64_t, int> have;
    have.reserve(nt1 * 2);
    for (int t = 0; t < nt1; ++t) ++have[tri_key(after, t)];
    int k_faces = 0, k_missing = 0;
    std::vector<char> kv(nv0, 0);
    for (int t = 0; t < nt0; ++t) {
        if (in_r[t]) continue;
        ++k_faces;
        for (int k = 0; k < 3; ++k) kv[before.F[3 * t + k]] = 1;
        auto it = have.find(tri_key(before, t));
        if (it == have.end() || it->second == 0) ++k_missing;
        else --it->second;
    }
    // K's vertices (B's among them) at their exact positions
    int k_verts = 0, moved = 0, lost = 0;
    for (int v = 0; v < nv0; ++v) {
        if (!kv[v]) continue;
        ++k_verts;
        if (v >= nv1) { ++lost; continue; }
        if (std::memcmp(&before.V[3 * v], &after.V[3 * v], 3 * sizeof(double))) ++moved;
    }
    // closed + manifold: each directed edge once, its reverse once
    HalfEdges H; H.build(after.F);
    int open = 0;
    for (int s = 0; s < 3 * nt1; ++s) {
        const int t = s / 3, k = s % 3;
        if (H.find(after.F[3 * t + (k + 1) % 3], after.F[s]) < 0) ++open;
    }
    // unused vertices; new ones (not K's) at the origin or not finite
    std::vector<char> usedv(nv1, 0);
    int range = 0;
    for (int32_t v : after.F) { if (v < 0 || v >= nv1) ++range; else usedv[v] = 1; }
    // unused: only R's old inside ids may be (fewer points laid than were there); anything else is a leak
    int unused = 0, spare = 0, origin = 0, nonfinite = 0, new_verts = 0;
    for (int v = 0; v < nv1; ++v) {
        if (!usedv[v]) { if (v < nv0 && !kv[v]) ++spare; else ++unused; continue; }
        if (v < nv0 && kv[v]) continue;
        ++new_verts;
        const double* p = &after.V[3 * v];
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) ++nonfinite;
        else if (p[0] == 0 && p[1] == 0 && p[2] == 0) ++origin;
    }
    const bool clean = !k_missing && !moved && !lost && !open && !H.dup && !range && !unused && !origin && !nonfinite;
    char w[512];
    std::snprintf(w, sizeof w,
                  "[local-layout-audit] %s | K: %d tris, %d missing; %d verts, %d moved, %d gone | mesh: %d -> %d tris, %d -> %d verts "
                  "(%d laid, %d spare), %d open edges, %d doubled, %d bad ids, %d unused, %d at origin, %d not finite",
                  clean ? "CLEAN" : "BROKEN", k_faces, k_missing, k_verts, moved, lost, nt0, nt1, nv0, nv1, new_verts, spare, open, H.dup,
                  range, unused, origin, nonfinite);
    line = w;
    return clean;
}

bool local_lay_mirrored(const LocalMesh& m, const std::vector<char>& in_r, const LocalBorder& b, const LocalOptions& o,
                        LocalMesh& out, LocalStats& st, MirrorStats& ms) {
    ms = MirrorStats{};
    const int nv = int(m.V.size() / 3), nt = int(m.F.size() / 3), npc = int(b.comps.size());
    if (!b.ok || npc == 0) return local_lay(m, in_r, b, o, out, st);
    // R's mean edge: the grid cell, and (/50) how close a twin must sit
    double el = 0; int ne = 0;
    std::vector<char> rv(nv, 0);
    for (int t = 0; t < nt; ++t) {
        if (!in_r[t]) continue;
        for (int k = 0; k < 3; ++k) { el += dist(m.V, m.F[3 * t + k], m.F[3 * t + (k + 1) % 3]); ++ne; rv[m.F[3 * t + k]] = 1; }
    }
    if (!ne) return local_lay(m, in_r, b, o, out, st);
    const double h = el / ne, tol2 = (h / 4) * (h / 4);
    auto cell = [&](double x, double y, double z) {
        auto q = [&](double c) { return uint64_t(int64_t(std::floor(c / h)) + (1 << 20)) & 0x1FFFFF; };
        return (q(x) << 42) | (q(y) << 21) | q(z);
    };
    std::unordered_map<uint64_t, std::vector<int>> grid;
    for (int v = 0; v < nv; ++v) if (rv[v]) grid[cell(m.V[3 * v], m.V[3 * v + 1], m.V[3 * v + 2])].push_back(v);
    std::vector<int> tw(nv, -1);   // R's vertices: the vertex at the mirrored spot
    for (int v = 0; v < nv; ++v) {
        if (!rv[v]) continue;
        const double x = -m.V[3 * v], y = m.V[3 * v + 1], z = m.V[3 * v + 2];
        double best = tol2;
        for (int dx = -1; dx <= 1; ++dx) for (int dy = -1; dy <= 1; ++dy) for (int dz = -1; dz <= 1; ++dz) {
            auto it = grid.find(cell(x + dx * h, y + dy * h, z + dz * h));
            if (it == grid.end()) continue;
            for (int u : it->second) {
                const double ex = m.V[3 * u] - x, ey = m.V[3 * u + 1] - y, ez = m.V[3 * u + 2] - z;
                const double d2 = ex * ex + ey * ey + ez * ez;
                if (d2 <= best) { best = d2; tw[v] = u; }
            }
        }
    }
    // mutual only: a mirrored sculpt drifts (the user's legs: up to 6% of an edge apart), so the match is loose and
    // must agree both ways; the face check below then wants whole faces to line up
    for (int v = 0; v < nv; ++v) if (tw[v] >= 0 && tw[tw[v]] != v) tw[v] = -1;
    // R's faces (a quad = its two triangles, matched by its four corners: a mirrored quad may split along its
    // other diagonal): the face on the twin vertices. ftw[t] = that face's lower triangle.
    std::vector<int> mate; local_mates(m, mate);
    auto rep = [&](int t) { return mate[t] >= 0 ? std::min(t, mate[t]) : t; };
    auto fkey = [&](int* c, int n) {
        std::sort(c, c + n);
        uint64_t h = mix(uint64_t(n) + 0x9e3779b97f4a7c15ull);
        for (int i = 0; i < n; ++i) h = mix(h ^ uint32_t(c[i]));
        return h;
    };
    auto corners = [&](int t, int* c) {
        int n = 0;
        for (int k = 0; k < 3; ++k) c[n++] = m.F[3 * t + k];
        if (mate[t] >= 0)
            for (int k = 0; k < 3; ++k) { const int v = m.F[3 * mate[t] + k]; if (v != c[0] && v != c[1] && v != c[2]) c[n++] = v; }
        return n;
    };
    std::unordered_map<uint64_t, int> face_at;
    for (int t = 0; t < nt; ++t) {
        if (!in_r[t] || rep(t) != t) continue;
        int c[4]; const int n = corners(t, c);
        face_at[fkey(c, n)] = t;
    }
    std::vector<int> ftw(nt, -1);
    for (int t = 0; t < nt; ++t) {
        if (!in_r[t] || rep(t) != t) continue;
        int c[4]; const int n = corners(t, c);
        bool ok = true;
        for (int i = 0; i < n; ++i) { c[i] = tw[c[i]]; ok &= c[i] >= 0; }
        if (!ok) continue;
        auto it = face_at.find(fkey(c, n));
        if (it != face_at.end()) ftw[t] = it->second;
    }
    for (int t = 0; t < nt; ++t) if (in_r[t] && rep(t) != t) ftw[t] = ftw[rep(t)];
    std::vector<int> ttw(nt, -1);   // per triangle: its face's twin, both ways
    for (int t = 0; t < nt; ++t) {
        const int u = ftw[t];
        if (u >= 0 && ftw[u] == rep(t)) ttw[t] = u;
    }
    // a point on the old surface, mirrored: the closest spot on the twin face's triangles (weights per corner)
    auto twin_spot = [&](int t, const float* w, float* w2) {
        double q[3] = {0, 0, 0};
        for (int k = 0; k < 3; ++k) for (int j = 0; j < 3; ++j) q[j] += w[k] * m.V[3 * m.F[3 * t + k] + j];
        q[0] = -q[0];
        int best = -1; double bd = 1e300;
        const int u0 = ttw[t];
        for (int u : {u0, mate[u0]}) {
            if (u < 0) continue;
            const double* A = &m.V[3 * m.F[3 * u]]; const double* Bv = &m.V[3 * m.F[3 * u + 1]]; const double* C = &m.V[3 * m.F[3 * u + 2]];
            double e0[3], e1[3], d[3];
            for (int j = 0; j < 3; ++j) { e0[j] = Bv[j] - A[j]; e1[j] = C[j] - A[j]; d[j] = q[j] - A[j]; }
            const double d00 = e0[0]*e0[0]+e0[1]*e0[1]+e0[2]*e0[2], d01 = e0[0]*e1[0]+e0[1]*e1[1]+e0[2]*e1[2];
            const double d11 = e1[0]*e1[0]+e1[1]*e1[1]+e1[2]*e1[2];
            const double d20 = d[0]*e0[0]+d[1]*e0[1]+d[2]*e0[2], d21 = d[0]*e1[0]+d[1]*e1[1]+d[2]*e1[2];
            const double den = d00 * d11 - d01 * d01;
            if (!(std::fabs(den) > 0)) continue;
            double b1 = (d11 * d20 - d01 * d21) / den, b2 = (d00 * d21 - d01 * d20) / den, b0 = 1 - b1 - b2;
            b0 = std::max(0.0, b0); b1 = std::max(0.0, b1); b2 = std::max(0.0, b2);
            const double sum = b0 + b1 + b2;
            b0 /= sum; b1 /= sum; b2 /= sum;
            double e = 0;
            for (int j = 0; j < 3; ++j) { const double x = b0 * A[j] + b1 * Bv[j] + b2 * C[j] - q[j]; e += x * x; }
            if (e < bd) { bd = e; best = u; w2[0] = float(b0); w2[1] = float(b1); w2[2] = float(b2); }
        }
        return best;
    };
    // pieces: one twin piece for all of a piece's triangles, both ways
    std::vector<int> ptw(npc, -1);
    std::vector<char> bad(npc, 0);
    for (int t = 0; t < nt; ++t) {
        const int c = in_r[t] ? b.comp[t] : -1;
        if (c < 0 || bad[c]) continue;
        const int u = ttw[t];
        const int c2 = u < 0 ? -1 : b.comp[u];
        if (c2 < 0 || (ptw[c] >= 0 && ptw[c] != c2)) { bad[c] = 1; ptw[c] = -1; continue; }
        ptw[c] = c2;
    }
    for (int c = 0; c < npc; ++c) {
        if (bad[c] || ptw[c] < 0 || bad[ptw[c]] || ptw[ptw[c]] != c || b.comps[c].tris != b.comps[ptw[c]].tris) ptw[c] = -1;
        if (ptw[c] == c) ++ms.self;
        else if (ptw[c] < 0) ++ms.alone;
        else if (c < ptw[c]) ++ms.pairs;
    }
    {
        int rvn = 0, rvt = 0, rt = 0, rtt = 0;
        for (int v = 0; v < nv; ++v) if (rv[v]) { ++rvn; rvt += tw[v] >= 0; }
        ms.points = rvn; ms.twinned = rvt;
        for (int t = 0; t < nt; ++t) if (in_r[t]) { ++rt; rtt += ttw[t] >= 0; }
        std::printf("[local-mirror] twins: %d of %d points, %d of %d triangles | pieces: %d pair(s), %d crossing, %d alone\n",
                    rvt, rvn, rtt, rt, ms.pairs, ms.self, ms.alone);
    }
    if (!ms.pairs) return local_lay(m, in_r, b, o, out, st);
    auto lay_side = [&](int side, LocalMesh& out, LocalStats& st, int& copied) -> int {   // 1 laid, 0 failed, -1 no mirror copy
        // side 0: the lower twin of each pair laid, the higher one K for this run (side 1 the other way round)
        std::vector<char> in_r2 = in_r;
        for (int t = 0; t < nt; ++t) {
            if (!in_r[t]) continue;
            const int c = b.comp[t], c2 = ptw[c];
            if (c2 >= 0 && c2 != c && (side ? c2 > c : c2 < c)) in_r2[t] = 0;
        }
        const std::vector<char> in_r2_asked = in_r2;
        LocalBorder b2;
        local_border(m, in_r2, b2);
        if (!b2.ok || in_r2 != in_r2_asked) {   // can't happen for a layable R; if it does, lay unmirrored
            std::printf("[local-mirror] the half didn't stay as it was (%s)\n", b2.ok ? "fixes" : b2.why.c_str());
            return -1;
        }
        if (!local_lay(m, in_r2, b2, o, out, st)) return 0;
        // the laid faces: whatever in out isn't one of this run's kept faces
        std::unordered_map<uint64_t, std::vector<int>> kept;   // tri_key -> slots in out
        const int nt1 = int(out.F.size() / 3);
        for (int s = 0; s < nt1; ++s) kept[tri_key(out, s)].push_back(s);
        std::vector<char> laid(nt1, 1);
        std::vector<int> twin_slots;   // where the higher twins' old faces sit in out
        for (int t = 0; t < nt; ++t) {
            if (in_r2[t]) continue;
            auto it = kept.find(tri_key(m, t));
            if (it == kept.end() || it->second.empty()) continue;
            const int s = it->second.back(); it->second.pop_back();
            laid[s] = 0;
            if (in_r[t]) twin_slots.push_back(s);
        }
        // each laid face's piece: through the vertices it shares (B's and R's old ids say which piece)
        const int nv1 = int(out.V.size() / 3);
        std::vector<int> par(nv1);
        for (int v = 0; v < nv1; ++v) par[v] = v;
        auto find = [&](int x) { while (par[x] != x) { par[x] = par[par[x]]; x = par[x]; } return x; };
        for (int s = 0; s < nt1; ++s) {
            if (!laid[s]) continue;
            const int a = find(out.F[3 * s]);
            for (int k = 1; k < 3; ++k) { const int c = find(out.F[3 * s + k]); if (a != c) par[c] = a; }
        }
        std::vector<int> vpiece(nv, -1), rootp(nv1, -1);
        for (int t = 0; t < nt; ++t) if (in_r2[t]) for (int k = 0; k < 3; ++k) vpiece[m.F[3 * t + k]] = b.comp[t];
        for (int s = 0; s < nt1; ++s) {
            if (!laid[s]) continue;
            for (int k = 0; k < 3; ++k) { const int v = out.F[3 * s + k]; if (v < nv && vpiece[v] >= 0) rootp[find(v)] = vpiece[v]; }
        }
        // B: a vertex of R that a kept face uses too
        std::vector<char> onb(nv, 0), kv(nv, 0);
        for (int t = 0; t < nt; ++t) if (!in_r[t]) for (int k = 0; k < 3; ++k) kv[m.F[3 * t + k]] = 1;
        for (int v = 0; v < nv; ++v) onb[v] = rv[v] && kv[v];
        // where each laid vertex came from on the old surface (the app's colour / mask carry)
        std::unordered_map<int, int> src_of;
        for (size_t i = 0; i < st.new_ids.size(); ++i) src_of[st.new_ids[i]] = int(i);
        std::vector<int32_t> T(nv1, -1);   // laid vertex -> its mirror copy's id
        std::vector<char> taken(nv, 0);
        std::vector<int32_t> newF; std::vector<uint8_t> newD;
        int bad_b = 0; copied = 0;
        for (int s = 0; s < nt1; ++s) {
            if (!laid[s]) continue;
            const int r0 = find(out.F[3 * s]);
            const int p = rootp[r0];
            if (p < 0 || ptw[p] < 0 || ptw[p] == p) continue;   // not a pair's lower twin
            int32_t f2[3];
            for (int k = 0; k < 3; ++k) {
                const int v = out.F[3 * s + k];
                if (T[v] < 0) {
                    if (v < nv && onb[v]) {
                        T[v] = tw[v];
                        if (T[v] < 0 || !onb[T[v]]) { ++bad_b; T[v] = v; }
                    } else {
                        const int u = v < nv ? tw[v] : -1;
                        int id;
                        if (u >= 0 && !onb[u] && !taken[u] && vpiece[u] < 0) { id = u; taken[u] = 1; }   // the twin's own old inside id
                        else { id = int(out.V.size() / 3); out.V.resize(out.V.size() + 3); }
                        out.V[3 * id] = -out.V[3 * v]; out.V[3 * id + 1] = out.V[3 * v + 1]; out.V[3 * id + 2] = out.V[3 * v + 2];
                        T[v] = id;
                        // its spot on the old surface: the twin of its source's triangle, weights following the corners
                        auto it = src_of.find(v);
                        int t2 = -1; float w2[3] = {0, 0, 0};
                        if (it != src_of.end()) {
                            const int i = it->second, t = st.src_tri[i];
                            if (t >= 0 && ttw[t] >= 0) t2 = twin_spot(t, &st.src_bary[3 * i], w2);
                        }
                        st.new_ids.push_back(id); st.src_tri.push_back(t2);
                        st.src_bary.insert(st.src_bary.end(), {w2[0], w2[1], w2[2]});
                        ++st.new_verts;
                    }
                }
                f2[k] = T[v];
            }
            // mirrored: winding flips (a c b), so edge k becomes edge 2 - k
            newF.insert(newF.end(), {f2[0], f2[2], f2[1]});
            const uint8_t d = out.quad_diag[s];
            newD.push_back(d < 3 ? uint8_t(2 - d) : uint8_t(0xFF));
            if (d < 3) ++copied;
        }
        if (bad_b) {
            std::printf("[local-mirror] %d border points had no twin on the other side's border\n", bad_b);
            return -1;
        }
        // the copy takes the twins' old slots, extras go on the end, unused slots are filled from the end
        std::sort(twin_slots.begin(), twin_slots.end());
        const size_t nf = newD.size();
        for (size_t i = 0; i < nf; ++i) {
            if (i < twin_slots.size()) {
                const int s = twin_slots[i];
                for (int k = 0; k < 3; ++k) out.F[3 * s + k] = newF[3 * i + k];
                out.quad_diag[s] = newD[i];
            } else {
                out.F.insert(out.F.end(), {newF[3 * i], newF[3 * i + 1], newF[3 * i + 2]});
                out.quad_diag.push_back(newD[i]);
            }
        }
        if (nf < twin_slots.size()) {
            std::vector<char> gap(out.quad_diag.size(), 0);
            for (size_t i = nf; i < twin_slots.size(); ++i) gap[twin_slots[i]] = 1;
            int end = int(out.quad_diag.size());
            size_t gi = nf;   // twin_slots[gi..]: the gaps, smallest first
            for (;;) {
                while (end > 0 && gap[end - 1]) gap[--end] = 0;
                while (gi < twin_slots.size() && (twin_slots[gi] >= end || !gap[twin_slots[gi]])) ++gi;
                if (gi == twin_slots.size()) break;
                const int g = twin_slots[gi++], last = end - 1;
                for (int k = 0; k < 3; ++k) out.F[3 * g + k] = out.F[3 * last + k];
                out.quad_diag[g] = out.quad_diag[last];
                gap[g] = 0;
                --end;
            }
            out.F.resize(3 * size_t(end)); out.quad_diag.resize(end);
        }
        return 1;
    };
    LocalMesh out0, out1; LocalStats s0, s1; int cp0 = 0, cp1 = 0;
    std::printf("[local-mirror] side 1 of 2:\n");
    const int r0 = lay_side(0, out0, s0, cp0);
    std::printf("[local-mirror] side 2 of 2:\n");
    const int r1 = r0 < 0 ? -1 : lay_side(1, out1, s1, cp1);
    if (r0 < 0 || r1 < 0) {
        std::printf("[local-mirror] laid without the mirror copy\n");
        ms = MirrorStats{};
        st = LocalStats{};
        return local_lay(m, in_r, b, o, out, st);
    }
    if (!r0 && !r1) return false;
    const double c0 = r0 ? local_score(s0) : 1e300, c1 = r1 ? local_score(s1) : 1e300;
    ms.side = (r1 && (!r0 || s1.pieces > s0.pieces || (s1.pieces == s0.pieces && c1 < c0))) ? 1 : 0;
    std::printf("[local-mirror] side 1 score %.1f, side 2 score %.1f: side %d copied\n", r0 ? c0 : 0.0, r1 ? c1 : 0.0, ms.side + 1);
    int copied = ms.side ? cp1 : cp0;
    if (ms.side) { out = std::move(out1); st = std::move(s1); } else { out = std::move(out0); st = std::move(s0); }
    st.quads += copied / 2;
    st.pieces += ms.pairs;
    std::printf("[local-mirror] %d piece(s) laid once and copied to their twin (%d quads), %d crossing the middle, %d alone\n",
                ms.pairs, copied / 2, ms.self, ms.alone);
    return true;
}

// ---- Small leftovers of mask ---------------------------------------------------------------------------------
int absorb_mask_bits(const std::vector<double>& V, const std::vector<int32_t>& F, const std::vector<int32_t>& mate,
                     std::vector<char>& in_r, int& tris) {
    tris = 0;
    const int nt = int(F.size() / 3), nv = int(V.size() / 3);
    std::vector<char> touch(size_t(nv), 0);   // 1 = on R, 2 = on K
    int nk = 0;
    for (int t = 0; t < nt; ++t) {
        nk += !in_r[size_t(t)];
        for (int k = 0; k < 3; ++k) touch[size_t(F[size_t(3 * t + k)])] |= in_r[size_t(t)] ? 1 : 2;
    }
    if (!nk || nk == nt) return 0;
    std::vector<int> off(size_t(nv) + 1, 0), list(F.size());
    for (int32_t v : F) ++off[size_t(v) + 1];
    for (int v = 0; v < nv; ++v) off[size_t(v) + 1] += off[size_t(v)];
    {
        std::vector<int> at(off.begin(), off.end() - 1);
        for (size_t i = 0; i < F.size(); ++i) list[size_t(at[size_t(F[i])]++)] = int(i / 3);
    }
    // n rings of whole faces over the masked side from the points in seen (= 1)
    auto grow = [&](std::vector<char>& seen, std::vector<int> fr, int n) {
        for (int r = 0; r < n; ++r) {
            std::vector<int> nx;
            for (int v : fr)
                for (int i = off[size_t(v)]; i < off[size_t(v) + 1]; ++i) {
                    if (in_r[size_t(list[size_t(i)])]) continue;
                    for (int t : {list[size_t(i)], int(mate[size_t(list[size_t(i)])])}) {
                        if (t < 0) continue;
                        for (int k = 0; k < 3; ++k) {
                            const int u = F[size_t(3 * t + k)];
                            if (!seen[size_t(u)]) { seen[size_t(u)] = 1; nx.push_back(u); }
                        }
                    }
                }
            fr.swap(nx);
        }
    };
    // Two rings in from the mask edge, then three back out: what isn't reached again is too thin to have an inside.
    // One ring more out than in, or every step of a zigzag edge would count as thin.
    std::vector<char> rim(size_t(nv), 0), solid(size_t(nv), 0);
    std::vector<int> fr;
    for (int v = 0; v < nv; ++v) if (touch[size_t(v)] == 3) { rim[size_t(v)] = 1; fr.push_back(v); }
    grow(rim, fr, 1);
    fr.clear();
    for (int v = 0; v < nv; ++v) if ((touch[size_t(v)] & 2) && !rim[size_t(v)]) { solid[size_t(v)] = 1; fr.push_back(v); }
    grow(solid, fr, 3);
    auto reached = [&](int t) {
        for (int k = 0; k < 3; ++k) if (!solid[size_t(F[size_t(3 * t + k)])]) return false;
        return true;
    };
    std::vector<char> thin(size_t(nt), 0);
    for (int t = 0; t < nt; ++t)
        if (!in_r[size_t(t)]) thin[size_t(t)] = !(reached(t) && (mate[size_t(t)] < 0 || reached(mate[size_t(t)])));
    std::vector<int> pull;
    int bits = 0;
    for (int t0 = 0; t0 < nt; ++t0) {
        if (!thin[size_t(t0)]) continue;
        std::vector<int> bit{t0};
        thin[size_t(t0)] = 0;
        std::unordered_set<int> mine{t0};
        double on_r = 0, on_k = 0;
        for (size_t h = 0; h < bit.size(); ++h)
            for (int k = 0; k < 3; ++k) {
                const int a = F[size_t(3 * bit[h] + k)], b = F[size_t(3 * bit[h] + (k + 1) % 3)];
                int nb = -1;
                for (int i = off[size_t(a)]; i < off[size_t(a) + 1] && nb < 0; ++i) {
                    const int t = list[size_t(i)];
                    if (t != bit[h] && (F[size_t(3 * t)] == b || F[size_t(3 * t + 1)] == b || F[size_t(3 * t + 2)] == b)) nb = t;
                }
                if (nb < 0 || mine.count(nb)) continue;   // the mesh's own border is nobody's coast
                if (thin[size_t(nb)]) { thin[size_t(nb)] = 0; mine.insert(nb); bit.push_back(nb); continue; }
                double l2 = 0;
                for (int j = 0; j < 3; ++j) { const double d = V[size_t(3 * a + j)] - V[size_t(3 * b + j)]; l2 += d * d; }
                (in_r[size_t(nb)] ? on_r : on_k) += std::sqrt(l2);
            }
        if (bit.size() > 40 || double(bit.size()) > 0.02 * nk || on_r <= on_k) continue;
        pull.insert(pull.end(), bit.begin(), bit.end());
        ++bits;
    }
    for (int t : pull) in_r[size_t(t)] = 1;
    tris = int(pull.size());
    return bits;
}
}  // namespace patch_layout
