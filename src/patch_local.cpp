// Local Patch Layout: re-lay a region of a mesh with the patch layout engine and stitch it into the untouched rest.
// Spec + chunk plan: local-patch-layout-spec.md (CHISEL root). This file so far (C0): the mesh in and out, the
// border between the region and the rest, the fixes that make the region layable, and the audit that guards the
// rule everything else leans on: the kept part never changes.
#include "patch_layout.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unordered_map>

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
            else if (C.genus > 0) std::snprintf(w, sizeof w, "piece %d has %d handle(s): not in v1", c, C.genus);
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

}  // namespace patch_layout
