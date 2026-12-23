#include "remesh.h"
#include "compute.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <functional>
#include <limits>
#include <vector>

// ---------------------------------------------------------------------------
// Edge table — temporary structure for local remeshing operations
// ---------------------------------------------------------------------------

static constexpr uint32_t INVALID = UINT32_MAX;

struct EdgeEntry {
    uint32_t v0, v1;
    uint32_t tri_a, tri_b;  // tri_b = INVALID if boundary
    bool dead;
};

// Open-addressed uint64 -> uint32 map, linear probing, power-of-two capacity.
//
// std::unordered_map allocates a node per insert. The edge table gets rebuilt
// at the top of every collapse sub-pass (up to 20 per outer iteration, up to
// 10 outer iterations) and does ~1.5 inserts per triangle, so those node
// allocations were the bulk of remesh's CPU time. Buffers here are reused
// across rebuilds — `reset` only reallocates when the mesh outgrows them.
//
// Erase leaves a tombstone and insert never claims one: every caller verifies
// absence first (a probe that walks to EMPTY), so refusing to reuse tombstones
// costs a little probing and removes any chance of a duplicate key.
struct EdgeMap {
    static constexpr uint64_t EMPTY = ~0ull;
    static constexpr uint64_t TOMB  = ~0ull - 1;

    std::vector<uint64_t> keys;
    std::vector<uint32_t> vals;
    uint32_t cap_mask = 0;
    uint32_t occupied = 0;   // live + tombstoned slots

    static uint64_t mix(uint64_t k) {
        k ^= k >> 33; k *= 0xff51afd7ed558ccdULL;
        k ^= k >> 33; k *= 0xc4ceb9fe1a85ec53ULL;
        k ^= k >> 33;
        return k;
    }

    void reset(size_t expected) {
        size_t want = 64;
        while (want < expected * 2) want <<= 1;
        if (keys.size() != want) { keys.resize(want); vals.resize(want); }
        std::fill(keys.begin(), keys.end(), EMPTY);
        cap_mask = (uint32_t)(want - 1);
        occupied = 0;
    }

    void grow() {
        std::vector<uint64_t> old_keys = keys;
        std::vector<uint32_t> old_vals = vals;
        size_t want = keys.size() * 2;
        keys.assign(want, EMPTY);
        vals.resize(want);
        cap_mask = (uint32_t)(want - 1);
        occupied = 0;
        for (size_t i = 0; i < old_keys.size(); i++)
            if (old_keys[i] != EMPTY && old_keys[i] != TOMB)
                insert(old_keys[i], old_vals[i]);
    }

    void insert(uint64_t k, uint32_t v) {
        // Keep load under 0.7 so probe chains stay short.
        if ((uint64_t)(occupied + 1) * 10 > (uint64_t)keys.size() * 7) grow();
        uint32_t i = (uint32_t)mix(k) & cap_mask;
        while (true) {
            uint64_t cur = keys[i];
            if (cur == k) { vals[i] = v; return; }
            if (cur == EMPTY) { keys[i] = k; vals[i] = v; occupied++; return; }
            i = (i + 1) & cap_mask;
        }
    }

    uint32_t find(uint64_t k) const {
        uint32_t i = (uint32_t)mix(k) & cap_mask;
        while (true) {
            uint64_t cur = keys[i];
            if (cur == k) return vals[i];
            if (cur == EMPTY) return INVALID;
            i = (i + 1) & cap_mask;
        }
    }

    void erase(uint64_t k) {
        uint32_t i = (uint32_t)mix(k) & cap_mask;
        while (true) {
            uint64_t cur = keys[i];
            if (cur == k) { keys[i] = TOMB; return; }
            if (cur == EMPTY) return;
            i = (i + 1) & cap_mask;
        }
    }
};

struct EdgeTable {
    std::vector<EdgeEntry> edges;
    EdgeMap lookup; // (v0,v1) -> edge index

    // CSR vert→edge_id: built by `build()`, immutable until the next build.
    // vert_edge_offset has size vc+1; vert_edge_list has size sum(valence).
    std::vector<uint32_t> vert_edge_offset;
    std::vector<uint32_t> vert_edge_list;
    // Edges appended via `add_edge()` after build (only flip_edges does this).
    // `for_edges_at()` walks the CSR then this side-buffer, so callers see
    // the full set without us shifting CSR slots. Cleared on each build().
    std::vector<std::vector<uint32_t>> vert_edge_extra;

    uint64_t key(uint32_t a, uint32_t b) const {
        if (a > b) { uint32_t t = a; a = b; b = t; }
        return ((uint64_t)a << 32) | (uint64_t)b;
    }

    void build(const Mesh& m) {
        edges.clear();
        vert_edge_extra.clear();
        uint32_t vc = m.vertex_count();
        uint32_t tc = m.tri_count();
        // A closed manifold has ~1.5 edges per triangle; 2x that is ample and
        // keeps the map from growing mid-build.
        lookup.reset((size_t)tc * 2);
        edges.reserve(tc * 3 / 2);

        for (uint32_t t = 0; t < tc; t++) {
            uint32_t idx[3] = { m.indices[t*3+0], m.indices[t*3+1], m.indices[t*3+2] };
            for (int e = 0; e < 3; e++) {
                uint32_t a = idx[e], b = idx[(e+1)%3];
                uint64_t k = key(a, b);
                uint32_t found = lookup.find(k);
                if (found == INVALID) {
                    uint32_t ei = (uint32_t)edges.size();
                    uint32_t lo = std::min(a, b), hi = std::max(a, b);
                    edges.push_back({lo, hi, t, INVALID, false});
                    lookup.insert(k, ei);
                } else {
                    edges[found].tri_b = t;
                }
            }
        }

        // Build CSR vert→edge_id from the edges array. Two-pass: count, then place.
        vert_edge_offset.assign(vc + 1, 0);
        for (const auto& e : edges) {
            vert_edge_offset[e.v0 + 1]++;
            vert_edge_offset[e.v1 + 1]++;
        }
        for (uint32_t v = 1; v <= vc; v++) vert_edge_offset[v] += vert_edge_offset[v-1];
        vert_edge_list.resize(vert_edge_offset[vc]);
        std::vector<uint32_t> cursor(vc, 0);
        for (uint32_t ei = 0; ei < (uint32_t)edges.size(); ei++) {
            const auto& e = edges[ei];
            vert_edge_list[vert_edge_offset[e.v0] + cursor[e.v0]++] = ei;
            vert_edge_list[vert_edge_offset[e.v1] + cursor[e.v1]++] = ei;
        }
    }

    // Iterate edge IDs incident on vert v. `f(ei) -> bool`: return false to stop early.
    // Walks the static CSR first, then any edges added since build via vert_edge_extra.
    template <typename F>
    void for_edges_at(uint32_t v, F&& f) const {
        if (v + 1 < vert_edge_offset.size()) {
            uint32_t s = vert_edge_offset[v], e = vert_edge_offset[v+1];
            for (uint32_t i = s; i < e; i++)
                if (!f(vert_edge_list[i])) return;
        }
        if (v < vert_edge_extra.size()) {
            for (uint32_t ei : vert_edge_extra[v])
                if (!f(ei)) return;
        }
    }

    uint32_t find_edge(uint32_t a, uint32_t b) const {
        return lookup.find(key(a, b));
    }

    void add_edge(uint32_t v0_, uint32_t v1_, uint32_t ta, uint32_t tb) {
        uint32_t lo = std::min(v0_, v1_), hi = std::max(v0_, v1_);
        uint32_t ei = (uint32_t)edges.size();
        edges.push_back({lo, hi, ta, tb, false});
        lookup.insert(key(lo, hi), ei);
        // Append to the per-vert extras (CSR is fixed once built).
        if (lo >= vert_edge_extra.size()) vert_edge_extra.resize(lo + 1);
        vert_edge_extra[lo].push_back(ei);
        if (hi >= vert_edge_extra.size()) vert_edge_extra.resize(hi + 1);
        vert_edge_extra[hi].push_back(ei);
    }

    void remove_edge(uint32_t ei) {
        edges[ei].dead = true;
        lookup.erase(key(edges[ei].v0, edges[ei].v1));
    }
};

// ---------------------------------------------------------------------------
// Topology defect tracer (CHISEL_DEBUG_REMESH)
// ---------------------------------------------------------------------------
//
// The audit at the end of perform_remesh reports that the output carries a
// handful of non-manifold and flipped-winding edges, but not WHERE they were
// born. This walks the same directed-use rule after every sub-pass and prints
// only when a count moves, so a defect gets pinned to one pass of one
// iteration. Two hypotheses it exists to separate:
//
//   1. Batched collapse. consumed[] marks only the two endpoints of a
//      collapsed edge, so two vertex-disjoint ops can still share a
//      neighbouring triangle or a link-condition neighbour — an earlier op in
//      the batch can invalidate a later one's link_condition, and nothing
//      re-validates after apply. The `ring` figure below counts, per sub-pass,
//      how many accepted ops had a 1-ring vertex already consumed by an
//      earlier op. Defects correlating with a nonzero `ring` confirms this.
//
//   2. flip_edges' edge-table fixup. After a flip it repairs only the (va,vd)
//      and (vb,vc) entries and assumes (va,vc)/(vb,vd) stay put. Its own
//      MAX_PASSES loop then reads that patched table. Defects appearing in
//      flip pass >= 1 rather than pass 0 confirms this.
//
// O(E) per checkpoint with a hash insert per directed edge — roughly a
// collapse sub-pass's worth of work each time, hence the compile gate.
#ifdef CHISEL_DEBUG_REMESH

static float edge_length(const Mesh& m, uint32_t a, uint32_t b);  // defined below

struct TopoCount { uint32_t nonmanifold = 0, bad_winding = 0, open_edges = 0; };

static TopoCount topo_defects(const Mesh& m, std::vector<uint64_t>* offenders = nullptr) {
    EdgeMap seen;
    const uint32_t tc = m.tri_count();
    const uint32_t vc = m.vertex_count();
    seen.reset((size_t)tc * 2);
    std::vector<uint32_t> fwd, bwd;
    std::vector<uint64_t> keys;
    fwd.reserve((size_t)tc * 2); bwd.reserve((size_t)tc * 2);
    keys.reserve((size_t)tc * 2);

    for (uint32_t t = 0; t < tc; t++) {
        for (int e = 0; e < 3; e++) {
            uint32_t a = m.indices[t*3+e], b = m.indices[t*3+(e+1)%3];
            if (a >= vc || b >= vc || a == b) continue;
            uint32_t lo = std::min(a, b), hi = std::max(a, b);
            uint64_t k = ((uint64_t)lo << 32) | (uint64_t)hi;
            uint32_t idx = seen.find(k);
            if (idx == INVALID) {
                idx = (uint32_t)fwd.size();
                fwd.push_back(0); bwd.push_back(0); keys.push_back(k);
                seen.insert(k, idx);
            }
            if (a == lo) fwd[idx]++; else bwd[idx]++;
        }
    }

    TopoCount c;
    for (size_t i = 0; i < fwd.size(); i++) {
        uint32_t uses = fwd[i] + bwd[i];
        bool bad = false;
        if (uses > 2)       { c.nonmanifold++; bad = true; }
        else if (uses == 2) { if (fwd[i] != 1) { c.bad_winding++; bad = true; } }
        else                  c.open_edges++;
        if (bad && offenders) offenders->push_back(keys[i]);
    }
    return c;
}

// Print the triangles sharing each offending edge. Two identical index triples
// means the defect is a DUPLICATE TRIANGLE (both traverse every shared edge the
// same way); three distinct triples on one edge is a genuine non-manifold fin.
// Only runs on a rise, so the O(F) scan per offender is paid rarely.
static void topo_dump_offenders(const Mesh& m, const std::vector<uint64_t>& offenders) {
    static constexpr int MAX_DUMP = 3;
    const uint32_t tc = m.tri_count();
    int shown = 0;
    for (uint64_t k : offenders) {
        if (shown >= MAX_DUMP) break;
        uint32_t v0 = (uint32_t)(k >> 32), v1 = (uint32_t)(k & 0xFFFFFFFFu);
        std::printf("[topo-trace]   edge (%u,%u) len=%.6f at (%.4f,%.4f,%.4f)\n",
                    v0, v1, edge_length(m, v0, v1),
                    m.pos_x[v0], m.pos_y[v0], m.pos_z[v0]);
        for (uint32_t t = 0; t < tc; t++) {
            uint32_t i0 = m.indices[t*3+0];
            uint32_t i1 = m.indices[t*3+1];
            uint32_t i2 = m.indices[t*3+2];
            bool h0 = (i0 == v0 || i1 == v0 || i2 == v0);
            bool h1 = (i0 == v1 || i1 == v1 || i2 == v1);
            if (!h0 || !h1) continue;
            std::printf("[topo-trace]     tri %u = (%u, %u, %u)%s\n", t, i0, i1, i2,
                        (i0 == i1 || i1 == i2 || i0 == i2) ? "  DEGENERATE" : "");
        }
        shown++;
    }
}

static TopoCount g_topo_prev;
static bool      g_topo_armed = false;

static void topo_trace_reset(const Mesh& m) {
    g_topo_prev  = topo_defects(m);
    g_topo_armed = true;
    std::printf("[topo-trace] baseline: nonmanifold=%u winding=%u open=%u\n",
                g_topo_prev.nonmanifold, g_topo_prev.bad_winding,
                g_topo_prev.open_edges);
}

// `a` / `b` are stage-specific counters (sub-pass index, ops applied, ...);
// `extra` is the collapse ring-overlap count, -1 where it doesn't apply.
static void topo_trace(const Mesh& m, const char* stage, int a, int b, int extra) {
    if (!g_topo_armed) return;
    std::vector<uint64_t> offenders;
    TopoCount c = topo_defects(m, &offenders);
    const bool rose = (c.nonmanifold > g_topo_prev.nonmanifold ||
                       c.bad_winding > g_topo_prev.bad_winding);
    if (c.nonmanifold != g_topo_prev.nonmanifold ||
        c.bad_winding != g_topo_prev.bad_winding ||
        c.open_edges  != g_topo_prev.open_edges) {
        std::printf("[topo-trace] %s %d (n=%d", stage, a, b);
        if (extra >= 0) std::printf(", ring=%d", extra);
        std::printf("): nonmanifold %u->%u (%+d), winding %u->%u (%+d), "
                    "open %u->%u (%+d)\n",
                    g_topo_prev.nonmanifold, c.nonmanifold,
                    (int)c.nonmanifold - (int)g_topo_prev.nonmanifold,
                    g_topo_prev.bad_winding, c.bad_winding,
                    (int)c.bad_winding - (int)g_topo_prev.bad_winding,
                    g_topo_prev.open_edges, c.open_edges,
                    (int)c.open_edges - (int)g_topo_prev.open_edges);
        if (rose) topo_dump_offenders(m, offenders);
    }
    g_topo_prev = c;
}

#define REMESH_TOPO_RESET(m)                topo_trace_reset(m)
#define REMESH_TOPO_TRACE(m, s, a, b, x)    topo_trace((m), (s), (a), (b), (x))
#else
#define REMESH_TOPO_RESET(m)                ((void)0)
#define REMESH_TOPO_TRACE(m, s, a, b, x)    ((void)0)
#endif

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static float edge_length(const Mesh& m, uint32_t a, uint32_t b) {
    float dx = m.pos_x[a] - m.pos_x[b];
    float dy = m.pos_y[a] - m.pos_y[b];
    float dz = m.pos_z[a] - m.pos_z[b];
    return std::sqrt(dx*dx + dy*dy + dz*dz);
}

static float compute_mean_edge_length(const Mesh& m) {
    double sum = 0.0;
    uint32_t tc = m.tri_count();
    uint32_t count = 0;
    for (uint32_t t = 0; t < tc; t++) {
        uint32_t i0 = m.indices[t*3+0];
        uint32_t i1 = m.indices[t*3+1];
        uint32_t i2 = m.indices[t*3+2];
        sum += edge_length(m, i0, i1);
        sum += edge_length(m, i1, i2);
        sum += edge_length(m, i2, i0);
        count += 3;
    }
    return (count > 0) ? (float)(sum / count) : 1.0f;
}

static uint32_t tri_other_vert(const Mesh& m, uint32_t tri, uint32_t va, uint32_t vb) {
    uint32_t i0 = m.indices[tri*3+0];
    uint32_t i1 = m.indices[tri*3+1];
    uint32_t i2 = m.indices[tri*3+2];
    if (i0 != va && i0 != vb) return i0;
    if (i1 != va && i1 != vb) return i1;
    return i2;
}

static bool tri_contains_vert(const Mesh& m, uint32_t tri, uint32_t v) {
    return m.indices[tri*3+0] == v || m.indices[tri*3+1] == v || m.indices[tri*3+2] == v;
}

static void tri_replace_vert(Mesh& m, uint32_t tri, uint32_t old_v, uint32_t new_v) {
    for (int k = 0; k < 3; k++) {
        if (m.indices[tri*3+k] == old_v) {
            m.indices[tri*3+k] = new_v;
            return;
        }
    }
}

static bool tri_is_degenerate(const Mesh& m, uint32_t tri) {
    uint32_t i0 = m.indices[tri*3+0];
    uint32_t i1 = m.indices[tri*3+1];
    uint32_t i2 = m.indices[tri*3+2];
    return i0 == i1 || i1 == i2 || i0 == i2;
}

static Vec3 tri_normal(const Mesh& m, uint32_t tri) {
    Vec3 v0 = m.get_pos(m.indices[tri*3+0]);
    Vec3 v1 = m.get_pos(m.indices[tri*3+1]);
    Vec3 v2 = m.get_pos(m.indices[tri*3+2]);
    return (v1 - v0).cross(v2 - v0);
}



// ---------------------------------------------------------------------------
// Doubled-triangle removal
// ---------------------------------------------------------------------------
//
// The topology tracer showed every persistent non-manifold site in the output
// is the same structure: two triangles over the SAME three vertices wound in
// opposite directions — a zero-volume two-sided fin. Its three edges each carry
// two extra uses, which reads as non-manifold on the edge the fin shares with
// the real surface and as inconsistent winding elsewhere. Deleting both halves
// drops those edges back to exactly two triangles, consistently wound, and
// removes nothing a viewer could see: the pair encloses no volume.
//
// A same-winding duplicate is the degenerate cousin (two identical triangles);
// there only one copy goes.
//
// Nothing else in the pipeline can see these — they are geometrically
// coincident, so the angle, area and normal-inversion gates all pass them.
static bool tri_same_winding(uint32_t a0, uint32_t a1, uint32_t a2,
                             uint32_t b0, uint32_t b1, uint32_t b2) {
    return (a0 == b0 && a1 == b1 && a2 == b2) ||
           (a0 == b1 && a1 == b2 && a2 == b0) ||
           (a0 == b2 && a1 == b0 && a2 == b1);
}

#ifdef CHISEL_DEBUG_REMESH
// Fin catcher (CHISEL_FIN_DUMP=<dir>). remove_doubled_tris deletes fins the
// moment they appear, so nothing downstream ever shows one. This writes each
// caught pair to <dir>/fins.csv and its neighbourhood (every tri with a corner
// within g_fin_radius of the fin) to <dir>/fin-NNN.obj, fin tris in group
// "fin", so they can be rendered and looked at before they are swept.
static const char* g_fin_stage  = "?";
static int         g_fin_iter   = -1;
static float       g_fin_radius = 0.0f;
static int         g_fin_count  = 0;

static void fin_dump(const Mesh& m, uint32_t ta, uint32_t tb, bool opposing) {
    const char* dir = std::getenv("CHISEL_FIN_DUMP");
    if (!dir) return;
    const int id = g_fin_count++;
    const uint32_t* a = &m.indices[ta*3];
    const uint32_t* b = &m.indices[tb*3];
    Vec3 p0 = m.get_pos(a[0]), p1 = m.get_pos(a[1]), p2 = m.get_pos(a[2]);
    Vec3 c = (p0 + p1 + p2) * (1.0f / 3.0f);
    float area = 0.5f * (p1 - p0).cross(p2 - p0).length();
    float emax = std::max(edge_length(m, a[0], a[1]),
                 std::max(edge_length(m, a[1], a[2]), edge_length(m, a[2], a[0])));
    char path[1024];
    std::snprintf(path, sizeof(path), "%s/fins.csv", dir);
    if (FILE* f = std::fopen(path, "a")) {
        std::fprintf(f, "%d,%s,%d,%s,%.6f,%.6f,%.6f,%u,%u,%u,%u,%u,%u,%.8f,%.6f\n",
                     id, g_fin_stage, g_fin_iter, opposing ? "opposing" : "duplicate",
                     c.x, c.y, c.z, a[0], a[1], a[2], b[0], b[1], b[2], area, emax);
        std::fclose(f);
    }
    if (id >= 60) return;   // CSV keeps counting; patches stop
    const float r2 = g_fin_radius * g_fin_radius;
    std::vector<uint32_t> remap(m.vertex_count(), INVALID);
    std::vector<uint32_t> verts, surf, fin;
    const uint32_t tc = m.tri_count();
    for (uint32_t t = 0; t < tc; t++) {
        bool near = false;
        for (int k = 0; k < 3 && !near; k++) {
            Vec3 d = m.get_pos(m.indices[t*3+k]) - c;
            near = d.dot(d) <= r2;
        }
        if (!near) continue;
        for (int k = 0; k < 3; k++) {
            uint32_t v = m.indices[t*3+k];
            if (remap[v] == INVALID) { remap[v] = (uint32_t)verts.size(); verts.push_back(v); }
        }
        (t == ta || t == tb ? fin : surf).push_back(t);
    }
    std::snprintf(path, sizeof(path), "%s/fin-%03d.obj", dir, id);
    FILE* f = std::fopen(path, "w");
    if (!f) return;
    std::fprintf(f, "# fin %d stage=%s iter=%d %s centre %.6f %.6f %.6f\n",
                 id, g_fin_stage, g_fin_iter, opposing ? "opposing" : "duplicate", c.x, c.y, c.z);
    for (uint32_t v : verts)
        std::fprintf(f, "v %.7f %.7f %.7f\n", m.pos_x[v], m.pos_y[v], m.pos_z[v]);
    auto faces = [&](const char* g, const std::vector<uint32_t>& ts) {
        std::fprintf(f, "g %s\n", g);
        for (uint32_t t : ts)
            std::fprintf(f, "f %u %u %u\n", remap[m.indices[t*3]] + 1,
                         remap[m.indices[t*3+1]] + 1, remap[m.indices[t*3+2]] + 1);
    };
    faces("surface", surf);
    faces("fin", fin);
    std::fclose(f);
}
#define FIN_STAGE(s, i) (g_fin_stage = (s), g_fin_iter = (i))
// Stage dump (CHISEL_STAGE_DUMP=<dir>): the whole mesh as <dir>/NN-<name>.obj at
// each mirror sub-step, so a seam defect can be pinned to the step that made it.
static int g_stage_n = 0;
static void stage_dump(const Mesh& m, const char* name) {
    const char* dir = std::getenv("CHISEL_STAGE_DUMP");
    if (!dir) return;
    char path[1024];
    std::snprintf(path, sizeof(path), "%s/%02d-%s.obj", dir, g_stage_n++, name);
    FILE* f = std::fopen(path, "w");
    if (!f) return;
    const uint32_t vc = m.vertex_count(), tc = m.tri_count();
    for (uint32_t v = 0; v < vc; v++)
        std::fprintf(f, "v %.7f %.7f %.7f\n", m.pos_x[v], m.pos_y[v], m.pos_z[v]);
    for (uint32_t t = 0; t < tc; t++)
        std::fprintf(f, "f %u %u %u\n", m.indices[t*3]+1, m.indices[t*3+1]+1, m.indices[t*3+2]+1);
    std::fclose(f);
}
#define STAGE_DUMP(m, n) stage_dump((m), (n))
#else
#define FIN_STAGE(s, i) ((void)0)
#define STAGE_DUMP(m, n) ((void)0)
#endif

static uint32_t remove_doubled_tris(Mesh& m) {
    const uint32_t tc = m.tri_count();
    if (tc == 0) return 0;

    EdgeMap seen;
    seen.reset((size_t)tc * 2);
    std::vector<uint8_t> drop(tc, 0);
    uint32_t removed = 0;

    for (uint32_t t = 0; t < tc; t++) {
        uint32_t i0 = m.indices[t*3+0], i1 = m.indices[t*3+1], i2 = m.indices[t*3+2];
        if (i0 == i1 || i1 == i2 || i0 == i2) continue;   // compact_mesh's job

        uint32_t s0 = i0, s1 = i1, s2 = i2;
        if (s0 > s1) std::swap(s0, s1);
        if (s1 > s2) std::swap(s1, s2);
        if (s0 > s1) std::swap(s0, s1);
        uint64_t k = ((uint64_t)s0 * 0x9E3779B97F4A7C15ull) ^
                     ((uint64_t)s1 * 0xC2B2AE3D27D4EB4Full) ^
                     ((uint64_t)s2 * 0x165667B19E3779F9ull);
        if (k == EdgeMap::EMPTY || k == EdgeMap::TOMB) k ^= 1ull;

        uint32_t prev = seen.find(k);
        if (prev == INVALID) { seen.insert(k, t); continue; }
        if (drop[prev]) continue;

        // Verify the actual vertex sets — the key above is a hash, so a
        // collision must not be allowed to delete unrelated geometry.
        uint32_t p0 = m.indices[prev*3+0];
        uint32_t p1 = m.indices[prev*3+1];
        uint32_t p2 = m.indices[prev*3+2];
        uint32_t q0 = p0, q1 = p1, q2 = p2;
        if (q0 > q1) std::swap(q0, q1);
        if (q1 > q2) std::swap(q1, q2);
        if (q0 > q1) std::swap(q0, q1);
        if (q0 != s0 || q1 != s1 || q2 != s2) continue;

#ifdef CHISEL_DEBUG_REMESH
        fin_dump(m, prev, t, !tri_same_winding(i0, i1, i2, p0, p1, p2));
#endif
        if (tri_same_winding(i0, i1, i2, p0, p1, p2)) {
            drop[t] = 1;                    // exact duplicate — keep one
            removed += 1;
        } else {
            drop[t] = 1; drop[prev] = 1;    // opposing fin — both go
            removed += 2;
        }
    }

    if (removed == 0) return 0;

    std::vector<uint32_t> kept;
    kept.reserve(m.indices.size());
    for (uint32_t t = 0; t < tc; t++) {
        if (drop[t]) continue;
        kept.push_back(m.indices[t*3+0]);
        kept.push_back(m.indices[t*3+1]);
        kept.push_back(m.indices[t*3+2]);
    }
    m.indices = std::move(kept);
    return removed;
}

// Valence-3 verts: one vert inside a tri, wired to its three corners — the
// "tri within a tri" that reads as a flattened pyramid. No other pass can
// remove one: every flip of a spoke would recreate an existing rim edge, the
// smooth parks the vert at the tri's centroid, and collapse refuses any edge
// with a valence-3 end. So delete it here: the three fan tris become the
// outer tri (the rim edges already exist, so no new edge is made). Leaves the
// dead tris degenerate-marked for rebuild_all's compaction. Needs current CPU
// adjacency.
static uint32_t remove_valence3(Mesh& m, const std::vector<uint32_t>& tri_selected,
                                const std::vector<uint32_t>& pinned, float seam_tol) {
    const uint32_t vc = m.vertex_count();
    if (m.vert_tri_offset.size() != (size_t)vc + 1) return 0;
    auto nfan = [&](uint32_t v) { return m.vert_tri_offset[v+1] - m.vert_tri_offset[v]; };
    auto masked = [&](uint32_t v) { return v < (uint32_t)m.mask.size() && m.mask[v] >= 1.0f; };
    std::vector<uint8_t> claimed(vc, 0);
    uint32_t removed = 0;

    for (uint32_t v = 0; v < vc; v++) {
        if (nfan(v) != 3 || claimed[v]) continue;
        if (v < (uint32_t)pinned.size() && pinned[v]) continue;
        if (std::fabs(m.pos_x[v]) < seam_tol) continue;   // the seam passes own those
        const uint32_t* fan = &m.vert_tri_list[m.vert_tri_offset[v]];
        bool sel = true;
        for (int k = 0; k < 3; k++)
            if (fan[k] >= (uint32_t)tri_selected.size() || !tri_selected[fan[k]]) sel = false;
        if (!sel) continue;

        // Rotate the first fan tri to (v, p, q); the third corner r is the one
        // vert of the other two tris that isn't v, p or q. (p, q, r) then keeps
        // the fan's winding: rim edge p->q runs the same way it did in (v, p, q).
        uint32_t t0 = fan[0];
        uint32_t i0 = m.indices[t0*3], i1 = m.indices[t0*3+1], i2 = m.indices[t0*3+2];
        uint32_t p, q;
        if      (i0 == v) { p = i1; q = i2; }
        else if (i1 == v) { p = i2; q = i0; }
        else              { p = i0; q = i1; }
        uint32_t r = INVALID;
        for (int k = 1; k < 3 && r == INVALID; k++)
            for (int j = 0; j < 3; j++) {
                uint32_t u = m.indices[fan[k]*3+j];
                if (u != v && u != p && u != q) { r = u; break; }
            }
        if (r == INVALID) continue;
        // Closed fan only: on an open border three tris can fan over 4 corners.
        bool closed = true;
        for (int k = 1; k < 3; k++)
            for (int j = 0; j < 3; j++) {
                uint32_t u = m.indices[fan[k]*3+j];
                if (u != v && u != p && u != q && u != r) closed = false;
            }
        if (!closed) continue;

        // A corner at valence 3 would drop to 2 (a tetrahedron's tip).
        if (claimed[p] || claimed[q] || claimed[r]) continue;
        if (nfan(p) <= 3 || nfan(q) <= 3 || nfan(r) <= 3) continue;
        // Masked: never mint or rewrite a protected tri.
        if (masked(v) || masked(p) || masked(q) || masked(r)) continue;
        // (p, q, r) already in the mesh = a closed tetrahedron or a fin in waiting.
        bool exists = false;
        for (uint32_t j = m.vert_tri_offset[p]; j < m.vert_tri_offset[p+1] && !exists; j++) {
            uint32_t t = m.vert_tri_list[j];
            if (tri_contains_vert(m, t, q) && tri_contains_vert(m, t, r) && !tri_contains_vert(m, t, v))
                exists = true;
        }
        if (exists) continue;

        // A real spike stays: only verts that sit near the outer tri's plane
        // (the flattened pyramid) go. Height over the plane vs the rim size.
        Vec3 P = m.get_pos(p), Q = m.get_pos(q), R = m.get_pos(r), X = m.get_pos(v);
        Vec3 n = (Q - P).cross(R - P);
        float nl = n.length();
        if (nl < 1e-20f) continue;
        float rim = ((Q - P).length() + (R - Q).length() + (P - R).length()) * (1.0f / 3.0f);
        if (std::fabs((X - P).dot(n)) / nl > 0.25f * rim) continue;
        // The outer tri must face the way the fan did.
        Vec3 fan_n = tri_normal(m, fan[0]) + tri_normal(m, fan[1]) + tri_normal(m, fan[2]);
        if (fan_n.dot(n) <= 0.0f) continue;
        // ...and must not be a sliver itself: three corners nearly in line
        // (a vert squeezed onto a seam or a crease) trade a pyramid for a
        // needle, which is worse. Smallest angle of the outer tri vs 15°.
        {
            Vec3 e0 = Q - P, e1 = R - Q, e2 = P - R;
            float l0 = e0.length(), l1 = e1.length(), l2 = e2.length();
            if (l0 < 1e-12f || l1 < 1e-12f || l2 < 1e-12f) continue;
            float c0 = -(e2.dot(e0)) / (l2 * l0);   // angle at P
            float c1 = -(e0.dot(e1)) / (l0 * l1);   // angle at Q
            float c2 = -(e1.dot(e2)) / (l1 * l2);   // angle at R
            if (std::max({c0, c1, c2}) > 0.966f) continue;   // cos 15°
        }

        m.indices[t0*3+0] = p; m.indices[t0*3+1] = q; m.indices[t0*3+2] = r;
        for (int k = 1; k < 3; k++)
            m.indices[fan[k]*3+0] = m.indices[fan[k]*3+1] = m.indices[fan[k]*3+2] = 0;
        claimed[v] = claimed[p] = claimed[q] = claimed[r] = 1;
        removed++;
    }
    return removed;
}

// ---------------------------------------------------------------------------
// Pass 1: Split long edges
// ---------------------------------------------------------------------------

static uint32_t split_long_edges(Mesh& m, EdgeTable& et,
                                 std::vector<uint32_t>& tri_selected,
                                 std::vector<uint32_t>& pinned,
                                 float high, float seam_tol,
                                 std::vector<float>* sel_mask,
                                 std::vector<float>* tlen) {
    uint32_t total_split = 0;
    // Sub-pass cap. Each sub-pass rebuilds adjacency at the top, so this directly
    // bounds wall-time. The touched_tris guard defers edges that share a tri with
    // an already-split edge in the same sub-pass; in practice these get caught in
    // 2-3 follow-up sub-passes, so 8 leaves comfortable headroom over the typical
    // ~3-4 sub-passes a stretched region needs. Raise if quality regresses on
    // dense long-edge clusters.
    static constexpr int MAX_ITERS = 8;
    // Minimum angle for triangles created by split. ~15°.
    // Compared against cosine (monotone-decreasing on [-1,1]): smallest angle ↔ largest cosine.
    static constexpr float MIN_TRI_ANGLE = 0.262f;     // rad — kept for clarity
    static const float    MAX_TRI_COS   = std::cos(MIN_TRI_ANGLE);

    auto edge_key = [](uint32_t a, uint32_t b) -> uint64_t {
        if (a > b) { uint32_t t = a; a = b; b = t; }
        return ((uint64_t)a << 32) | (uint64_t)b;
    };

    // Returns the LARGEST cosine of the tri's three angles (= smallest angle).
    // For comparison: angle < threshold  iff  cos > cos(threshold).
    auto max_tri_cos = [](Vec3 p0, Vec3 p1, Vec3 p2) -> float {
        float l01 = (p1-p0).length(), l12 = (p2-p1).length(), l02 = (p2-p0).length();
        if (l01 < 1e-10f || l12 < 1e-10f || l02 < 1e-10f) return 1.0f; // degenerate → "0° angle"
        float c0 = std::max(-1.0f, std::min(1.0f, (p1-p0).dot(p2-p0) / (l01*l02)));
        float c1 = std::max(-1.0f, std::min(1.0f, (p0-p1).dot(p2-p1) / (l01*l12)));
        float c2 = std::max(-1.0f, std::min(1.0f, (p0-p2).dot(p1-p2) / (l02*l12)));
        return std::max({c0, c1, c2});
    };

    struct SplitEdge { uint32_t va, vb, tri_a, tri_b; };

    // Candidate buffers, reused across sub-passes so nothing reallocates per
    // pass. `cands` also replaces the old unordered_map's iteration order with
    // discovery order (ascending triangle index) — which edge wins the
    // touched_tris race changes, but the deferred ones are picked up by the
    // next sub-pass exactly as before, and this order is both deterministic
    // and cache-friendly.
    EdgeMap edge_seen;
    std::vector<SplitEdge> cands;
    std::vector<uint8_t> touched;

    for (int iter = 0; iter < MAX_ITERS; iter++) {
        // Rebuild adjacency so vert_tri_offset/vert_tri_list are current.
        m.build_adjacency();

        // Scan all selected tris for long edges.  Use adjacency (not the
        // edge table) to find both tris sharing each edge so the lookup is
        // never stale.
        uint32_t tc = m.tri_count();
        edge_seen.reset((size_t)tc * 2);
        cands.clear();

        for (uint32_t t = 0; t < tc; t++) {
            if (t >= (uint32_t)tri_selected.size() || !tri_selected[t]) continue;

            uint32_t idx[3] = { m.indices[t*3+0], m.indices[t*3+1], m.indices[t*3+2] };
            for (int e = 0; e < 3; e++) {
                uint32_t va = idx[e], vb = idx[(e+1)%3];

                uint64_t k = edge_key(va, vb);
                if (edge_seen.find(k) != INVALID) continue;
                // Adaptive: per-edge threshold from the graded target-length
                // field (mean of endpoint targets, spec §4.1). Uniform otherwise.
                float hi_local = high;
                if (tlen && va < (uint32_t)tlen->size() && vb < (uint32_t)tlen->size())
                    hi_local = 1.4f * 0.5f * ((*tlen)[va] + (*tlen)[vb]);
                if (edge_length(m, va, vb) <= hi_local) continue;  // was high*1.1 (1.54t) — left tris large

                // Find the (up to two) triangles sharing this edge.
                uint32_t tri_a = INVALID, tri_b = INVALID;
                uint32_t vstart = m.vert_tri_offset[va];
                uint32_t vend   = m.vert_tri_offset[va + 1];
                for (uint32_t j = vstart; j < vend; j++) {
                    uint32_t cand = m.vert_tri_list[j];
                    if (tri_contains_vert(m, cand, vb)) {
                        if (tri_a == INVALID) tri_a = cand;
                        else { tri_b = cand; break; }
                    }
                }

                bool sel_a = (tri_a != INVALID && tri_a < (uint32_t)tri_selected.size() && tri_selected[tri_a]);
                bool sel_b = (tri_b != INVALID && tri_b < (uint32_t)tri_selected.size() && tri_selected[tri_b]);
                if (!sel_a && !sel_b) continue;

                uint32_t lo = std::min(va, vb), hi_v = std::max(va, vb);
                edge_seen.insert(k, (uint32_t)cands.size());
                cands.push_back({lo, hi_v, tri_a, tri_b});
            }
        }

        if (cands.empty()) break;

        uint32_t num_split = 0;
        // Stamp array instead of a set. Splits append triangles, so it grows
        // on demand past the pre-split triangle count.
        touched.assign(tc, 0);
        auto mark_touched = [&](uint32_t t) {
            if (t >= touched.size()) touched.resize(t + 1, 0);
            touched[t] = 1;
        };
        auto is_touched = [&](uint32_t t) {
            return t < touched.size() && touched[t] != 0;
        };

        // Batch-split all found edges.  Two long edges that share a triangle
        // cannot both be split in the same sub-pass — the first split rewrites
        // the shared triangle in-place, making its index list inconsistent for
        // the second split and producing a one-sided split (boundary edge/hole).
        // Guard: skip any edge whose adjacent triangles were already touched by
        // an earlier split in this batch; the outer loop's next sub-pass will
        // catch the deferred edges with fresh adjacency.
        for (const SplitEdge& se : cands) {
            if (se.tri_a != INVALID && is_touched(se.tri_a)) continue;
            if (se.tri_b != INVALID && is_touched(se.tri_b)) continue;

            uint32_t va = se.va, vb = se.vb;

            float mx = (m.pos_x[va] + m.pos_x[vb]) * 0.5f;
            float my = (m.pos_y[va] + m.pos_y[vb]) * 0.5f;
            float mz = (m.pos_z[va] + m.pos_z[vb]) * 0.5f;
            float nx = (m.norm_x[va] + m.norm_x[vb]) * 0.5f;
            float ny = (m.norm_y[va] + m.norm_y[vb]) * 0.5f;
            float nz = (m.norm_z[va] + m.norm_z[vb]) * 0.5f;
            float nl = std::sqrt(nx*nx + ny*ny + nz*nz);
            if (nl > 1e-8f) { nx /= nl; ny /= nl; nz /= nl; }

            Vec3 vm_p = {mx, my, mz};

            // Pre-check: would the split create thin triangles? Skip if so —
            // but judged against the tri being split, not an absolute 15°.
            // A midpoint split keeps the angles at the edge's two ends, so a
            // tri that is already a needle (a stretched band: 5:1 is ~11°)
            // could never pass an absolute test, and the band stayed coarse
            // forever. Splitting is how a needle gets fixed; only refuse a
            // split that makes things worse than they already are.
            // Not near pins or the seam, though: there the split keeps the
            // needle and leaves it to the next collapse, which is fenced off
            // around pins — a razor crest on the seam bred 100+ needles and
            // non-manifold mirror edges. Those keep the absolute 15°.
            auto fenced = [&](uint32_t v) {
                return (v < (uint32_t)pinned.size() && pinned[v]) ||
                       std::fabs(m.pos_x[v]) < 2.0f * seam_tol;
            };
            bool angle_ok = true;
            uint32_t check_tris[2] = { se.tri_a, se.tri_b };
            for (uint32_t tri : check_tris) {
                if (tri == INVALID) continue;
                int va_pos = -1, vb_pos = -1;
                for (int kk = 0; kk < 3; kk++) {
                    if (m.indices[tri*3+kk] == va) va_pos = kk;
                    if (m.indices[tri*3+kk] == vb) vb_pos = kk;
                }
                if (va_pos < 0 || vb_pos < 0) continue;
                Vec3 pa = m.get_pos(va);
                Vec3 pb = m.get_pos(vb);
                uint32_t vc_ = m.indices[tri*3 + (3 - va_pos - vb_pos)];
                Vec3 pc = m.get_pos(vc_);
                // Check modified triangle (va, vm, vc) and new triangle (vm, vb, vc).
                // cos > MAX_TRI_COS ⇔ angle < MIN_TRI_ANGLE.
                float cos_mod = max_tri_cos(pa, vm_p, pc);
                float cos_new = max_tri_cos(vm_p, pb, pc);
                float cos_lim = MAX_TRI_COS;
                if (!fenced(va) && !fenced(vb) && !fenced(vc_))
                    cos_lim = std::max(MAX_TRI_COS, max_tri_cos(pa, pb, pc) + 1e-4f);
                if (cos_mod > cos_lim || cos_new > cos_lim) {
                    angle_ok = false;
                    break;
                }
            }
            if (!angle_ok) continue;

            bool new_pinned = pinned[va] && pinned[vb];
            bool seam_edge  = std::fabs(m.pos_x[va]) < seam_tol &&
                              std::fabs(m.pos_x[vb]) < seam_tol;
            // Never subdivide a fully-masked edge — even on the seam. Protected
            // tris must stay byte-identical on both sides; a one-sided split
            // makes a T-junction against the preserved -x twin.
            if (!m.mask.empty() &&
                va < (uint32_t)m.mask.size() && m.mask[va] >= 1.0f &&
                vb < (uint32_t)m.mask.size() && m.mask[vb] >= 1.0f) continue;
            // Off-seam pins are mask pins: refining fully-protected geometry is
            // pointless, and snapping their midpoint to x=0 would teleport it.
            if (new_pinned && !seam_edge) continue;
            float new_x = new_pinned ? 0.0f : mx;  // snap midpoint of two seam verts

            uint32_t vm = m.vertex_count();
            m.pos_x.push_back(new_x); m.pos_y.push_back(my); m.pos_z.push_back(mz);
            m.norm_x.push_back(nx); m.norm_y.push_back(ny); m.norm_z.push_back(nz);
            pinned.push_back(new_pinned ? 1u : 0u);
            ++num_split;

            if (!m.mirror_x_map.empty())
                m.mirror_x_map.push_back(vm);
            if (!m.mask.empty()) {
                float ma = (va < (uint32_t)m.mask.size()) ? m.mask[va] : 0.0f;
                float mb = (vb < (uint32_t)m.mask.size()) ? m.mask[vb] : 0.0f;
                m.mask.push_back((ma + mb) * 0.5f);
            }
            if (sel_mask && !sel_mask->empty()) {
                // AND rule: a midpoint counts as masked-for-selection only when
                // both parents do, so the frozen selection border never creeps
                // into the falloff as interpolated mask values drift toward 0.5.
                float sa = (va < (uint32_t)sel_mask->size()) ? (*sel_mask)[va] : 0.0f;
                float sb = (vb < (uint32_t)sel_mask->size()) ? (*sel_mask)[vb] : 0.0f;
                sel_mask->push_back((sa >= 0.5f && sb >= 0.5f) ? 1.0f : 0.0f);
            }
            if (!m.color.empty()) {
                uint32_t ca = (va < (uint32_t)m.color.size()) ? m.color[va] : 0xFFFFFFFFu;
                uint32_t cb = (vb < (uint32_t)m.color.size()) ? m.color[vb] : 0xFFFFFFFFu;
                m.color.push_back(color_avg(ca, cb));
            }
            paint_layers_each_stored(m.paint_layers, [&](std::vector<uint32_t>& L) {
                L.push_back(color_avg(L[va], L[vb]));
            });
            if (!m.density.empty()) {
                float da = (va < (uint32_t)m.density.size()) ? m.density[va] : 0.5f;
                float db = (vb < (uint32_t)m.density.size()) ? m.density[vb] : 0.5f;
                m.density.push_back((da + db) * 0.5f);
            }
            if (tlen && !tlen->empty()) {
                float ta = (va < (uint32_t)tlen->size()) ? (*tlen)[va] : high / 1.4f;
                float tb = (vb < (uint32_t)tlen->size()) ? (*tlen)[vb] : high / 1.4f;
                tlen->push_back((ta + tb) * 0.5f);
            }

            uint32_t tris_to_split[2] = { se.tri_a, se.tri_b };
            for (uint32_t tri : tris_to_split) {
                if (tri == INVALID) continue;

                int va_pos = -1, vb_pos = -1;
                for (int kk = 0; kk < 3; kk++) {
                    if (m.indices[tri*3+kk] == va) va_pos = kk;
                    if (m.indices[tri*3+kk] == vb) vb_pos = kk;
                }
                if (va_pos < 0 || vb_pos < 0) continue;

                int vc_pos = 3 - va_pos - vb_pos;
                uint32_t vc_ = m.indices[tri*3+vc_pos];

                m.indices[tri*3+vb_pos] = vm;
                mark_touched(tri);

                uint32_t new_tri = m.tri_count();
                if ((va_pos + 1) % 3 == vb_pos) {
                    // va->vb in CCW order
                    m.indices.push_back(vm);
                    m.indices.push_back(vb);
                    m.indices.push_back(vc_);
                } else {
                    // vb->va in CCW order
                    m.indices.push_back(vb);
                    m.indices.push_back(vm);
                    m.indices.push_back(vc_);
                }
                tri_selected.push_back(1u);
                mark_touched(new_tri);
            }
        }

        // No adjacency rebuild here: the next sub-pass's first statement
        // is m.build_adjacency() (line ~185), and after the loop exits the
        // caller's rebuild_all() rebuilds it before anything reads it.
        total_split += num_split;
        std::printf("[split] sub-pass %d: split %u edges, mesh now %u verts %u tris\n",
                    iter, num_split, m.vertex_count(), m.tri_count());
        REMESH_TOPO_TRACE(m, "split sub-pass", iter, (int)num_split, -1);
    }

    // Rebuild edge table once now that topology is final.
    et.build(m);

    uint32_t boundary_count = 0;
    for (const auto& e : et.edges)
        if (!e.dead && e.tri_b == INVALID) ++boundary_count;
    std::printf("[split] boundary edges after split: %u\n", boundary_count);
    return total_split;
}

// ---------------------------------------------------------------------------
// Pass 2: Collapse short edges
// ---------------------------------------------------------------------------

static void compact_mesh(Mesh& m, std::vector<float>* aux = nullptr,
                         std::vector<float>* aux2 = nullptr); // forward declaration — defined after flip/smooth

static bool collapse_would_invert(const Mesh& m, const EdgeTable& et,
                                  uint32_t v_keep, uint32_t v_remove, Vec3 new_pos) {
    bool inverts = false;
    et.for_edges_at(v_remove, [&](uint32_t ei) {
        const auto& e = et.edges[ei];
        if (e.dead) return true;
        uint32_t tris[2] = { e.tri_a, e.tri_b };
        for (uint32_t tri : tris) {
            if (tri == INVALID) continue;
            // Skip tris that will become degenerate (contain both v_keep and v_remove)
            if (tri_contains_vert(m, tri, v_keep)) continue;

            Vec3 n_before = tri_normal(m, tri);

            // Simulate: replace v_remove with v_keep at new_pos
            uint32_t i0 = m.indices[tri*3+0];
            uint32_t i1 = m.indices[tri*3+1];
            uint32_t i2 = m.indices[tri*3+2];
            Vec3 p0 = (i0 == v_remove) ? new_pos : m.get_pos(i0);
            Vec3 p1 = (i1 == v_remove) ? new_pos : m.get_pos(i1);
            Vec3 p2 = (i2 == v_remove) ? new_pos : m.get_pos(i2);
            Vec3 n_after = (p1 - p0).cross(p2 - p0);

            if (n_before.dot(n_after) < 0.0f) { inverts = true; return false; }
        }
        return true;
    });
    if (inverts) return true;

    // Skip the v_keep loop entirely when v_keep doesn't move (pinned collapse,
    // or seam-snap that's already at x=0). With new_pos == get_pos(v_keep),
    // every simulated normal equals its original — no flip is possible.
    Vec3 keep_pos = m.get_pos(v_keep);
    Vec3 delta = new_pos - keep_pos;
    if (delta.dot(delta) > 0.0f) {
        et.for_edges_at(v_keep, [&](uint32_t ei) {
            const auto& e = et.edges[ei];
            if (e.dead) return true;
            uint32_t tris[2] = { e.tri_a, e.tri_b };
            for (uint32_t tri : tris) {
                if (tri == INVALID) continue;
                // Tris that also contain v_remove disappear in the collapse.
                if (tri_contains_vert(m, tri, v_remove)) continue;

                Vec3 n_before = tri_normal(m, tri);
                uint32_t i0 = m.indices[tri*3+0];
                uint32_t i1 = m.indices[tri*3+1];
                uint32_t i2 = m.indices[tri*3+2];
                Vec3 p0 = (i0 == v_keep) ? new_pos : m.get_pos(i0);
                Vec3 p1 = (i1 == v_keep) ? new_pos : m.get_pos(i1);
                Vec3 p2 = (i2 == v_keep) ? new_pos : m.get_pos(i2);
                Vec3 n_after = (p1 - p0).cross(p2 - p0);

                if (n_before.dot(n_after) < 0.0f) { inverts = true; return false; }
            }
            return true;
        });
    }
    return inverts;
}

// Link condition: v0 and v1 must share exactly 2 neighbor vertices (the diamond tips).
// If they share more, collapse creates non-manifold topology.
// Neighbours are gathered into a fixed stack array rather than an
// unordered_set: this runs for every short edge that clears the earlier gates,
// and a heap allocation per candidate was pure overhead. The caller already
// rejected val_a + val_b - 4 > 12, so a 1-ring can't reach MAX_LINK_NBRS here;
// overflowing it anyway means the mesh is degenerate, and refusing the collapse
// is the conservative answer.
static bool link_condition(const EdgeTable& et, uint32_t v0, uint32_t v1) {
    static constexpr int MAX_LINK_NBRS = 32;
    uint32_t nbrs0[MAX_LINK_NBRS];
    int n0 = 0;
    bool overflow = false;
    et.for_edges_at(v0, [&](uint32_t ei) {
        const auto& e = et.edges[ei];
        if (!e.dead) {
            uint32_t other = (e.v0 == v0) ? e.v1 : e.v0;
            if (other != v1) {
                if (n0 >= MAX_LINK_NBRS) { overflow = true; return false; }
                nbrs0[n0++] = other;
            }
        }
        return true;
    });
    if (overflow) return false;

    int shared = 0;
    et.for_edges_at(v1, [&](uint32_t ei) {
        const auto& e = et.edges[ei];
        if (!e.dead) {
            uint32_t other = (e.v0 == v1) ? e.v1 : e.v0;
            if (other != v0) {
                for (int i = 0; i < n0; i++)
                    if (nbrs0[i] == other) { shared++; break; }
            }
        }
        return true;
    });
    return shared == 2;
}

static uint32_t collapse_short_edges(Mesh& m, EdgeTable& et,
                                     std::vector<uint32_t>& tri_selected,
                                     std::vector<uint32_t>& pinned,
                                     float low, float seam_tol,
                                     std::vector<float>* sel_mask,
                                     std::vector<float>* tlen) {
    uint32_t total_collapse = 0;
    static constexpr int MAX_ITERS = 20;
    // Minimum angle for triangles after collapse. ~15°.
    static constexpr float MIN_TRI_ANGLE = 0.262f;
    static const float    MAX_TRI_COS   = std::cos(MIN_TRI_ANGLE);

    // Returns the LARGEST cosine of the tri's three angles (= smallest angle).
    auto max_tri_cos = [](Vec3 p0, Vec3 p1, Vec3 p2) -> float {
        float l01 = (p1-p0).length(), l12 = (p2-p1).length(), l02 = (p2-p0).length();
        if (l01 < 1e-10f || l12 < 1e-10f || l02 < 1e-10f) return 1.0f;
        float c0 = std::max(-1.0f, std::min(1.0f, (p1-p0).dot(p2-p0) / (l01*l02)));
        float c1 = std::max(-1.0f, std::min(1.0f, (p0-p1).dot(p2-p1) / (l01*l12)));
        float c2 = std::max(-1.0f, std::min(1.0f, (p0-p2).dot(p1-p2) / (l02*l12)));
        return std::max({c0, c1, c2});
    };

    struct CollapseOp { uint32_t v_keep, v_remove; Vec3 new_pos; };

    // Hoisted out of the sub-pass loop so the scratch buffers are allocated
    // once for the whole collapse, not once per sub-pass (up to 20 of them).
    std::vector<uint8_t> consumed;
    std::vector<int32_t> valence;
    std::vector<CollapseOp> ops;

    for (int iter = 0; iter < MAX_ITERS; iter++) {
        m.build_adjacency();
        et.build(m);

        uint32_t vc_now = m.vertex_count();
        consumed.assign(vc_now, 0);
        ops.clear();
        // Accepted ops whose 1-ring already held a vertex claimed by an earlier
        // op in this batch — precisely the case consumed[] does NOT guard.
        [[maybe_unused]] uint32_t ring_overlaps = 0;

        // Valence for every vertex in one O(E) sweep. vertex_valence() walks
        // the CSR per query and got called twice per candidate edge. Every
        // collapse decision in this sub-pass is made before any op is applied,
        // so a snapshot taken here returns exactly what those calls did.
        valence.assign(vc_now, 0);
        for (const auto& e : et.edges) {
            if (e.dead) continue;
            if (e.v0 < vc_now) valence[e.v0]++;
            if (e.v1 < vc_now) valence[e.v1]++;
        }

        uint32_t num_edges = (uint32_t)et.edges.size();
        for (uint32_t ei = 0; ei < num_edges; ei++) {
            const auto& e = et.edges[ei];
            if (e.dead) continue;

            bool sel_a = (e.tri_a != INVALID && e.tri_a < (uint32_t)tri_selected.size() && tri_selected[e.tri_a]);
            bool sel_b = (e.tri_b != INVALID && e.tri_b < (uint32_t)tri_selected.size() && tri_selected[e.tri_b]);
            if (!sel_a && !sel_b) continue;

            // Adaptive: per-edge threshold from the graded target-length field
            // (mean of endpoint targets, spec §4.1). Uniform otherwise.
            float lo_local = low;
            if (tlen && e.v0 < (uint32_t)tlen->size() && e.v1 < (uint32_t)tlen->size())
                lo_local = 0.8f * 0.5f * ((*tlen)[e.v0] + (*tlen)[e.v1]);
            float len = edge_length(m, e.v0, e.v1);
            if (len >= lo_local) continue;

            uint32_t va = e.v0, vb = e.v1;

            if (va >= vc_now || vb >= vc_now) continue;
            if (consumed[va] || consumed[vb]) continue;

            // Pinned-pinned edges may only collapse when BOTH pins sit on the
            // mirror seam (that decimates the seam line to target spacing and
            // snaps to x=0 below). Any off-seam pin in the pair is a mask /
            // border pin: merging two of those would move protected geometry.
            //
            // A single off-seam pin with a free endpoint is ALLOWED: the free
            // vert collapses INTO the pin (v_keep = pin, new_pos = pin's exact
            // position below), which removes crunched border tris without the
            // protected region moving. Free-free edges on border-stitching tris
            // are also allowed — the collapse apply rewrites every adjacent tri
            // through full CSR adjacency, and the angle gate covers survivors,
            // so the stitch stays intact.
            {
                bool seam_a = std::fabs(m.pos_x[va]) < seam_tol;
                bool seam_b = std::fabs(m.pos_x[vb]) < seam_tol;
                if (pinned[va] && pinned[vb] && !(seam_a && seam_b)) continue;
                // Seam verts inside a masked patch are still protected: a
                // seam-decimation collapse there would rewrite original
                // protected tris on one side only.
                if (pinned[va] && pinned[vb] && !m.mask.empty() &&
                    ((va < (uint32_t)m.mask.size() && m.mask[va] >= 1.0f) ||
                     (vb < (uint32_t)m.mask.size() && m.mask[vb] >= 1.0f))) continue;
            }

            // Pinned-vs-near-seam-free leaves an orphaned mirror partner on the
            // far side; block. Pinned-vs-pinned is allowed below and snaps to x=0.
            if (pinned[va] && !pinned[vb] && std::fabs(m.pos_x[vb]) < seam_tol) continue;
            if (pinned[vb] && !pinned[va] && std::fabs(m.pos_x[va]) < seam_tol) continue;
            if (e.tri_a == INVALID || e.tri_b == INVALID) continue;

            int val_a = valence[va];
            int val_b = valence[vb];
            if (val_a + val_b - 4 > 12) continue;
            if (val_a <= 3 || val_b <= 3) continue;

            if (!link_condition(et, va, vb)) continue;

            uint32_t v_keep, v_remove;
            if (pinned[va]) { v_keep = va; v_remove = vb; }
            else if (pinned[vb]) { v_keep = vb; v_remove = va; }
            else { v_keep = va; v_remove = vb; }

            Vec3 new_pos;
            if (pinned[v_keep]) {
                new_pos = m.get_pos(v_keep);
                // Snap exact only for seam pins; mask pins keep their position.
                if (std::fabs(new_pos.x) < seam_tol) new_pos.x = 0.0f;
            } else {
                new_pos = (m.get_pos(va) + m.get_pos(vb)) * 0.5f;
            }

            // A non-pinned vert must never drift into the seam band — that
            // creates an unpaired near-seam vert that mirror_positive_half
            // would later cut into a duplicate seam tooth.
            if (!pinned[v_keep] && std::fabs(new_pos.x) < seam_tol) continue;

            // A midpoint on a thin film's rim sits inward of the rim, so the rim
            // retreats half an edge per collapse and tiny tunnels open into big
            // holes, all still closed surface (AI GLBs, film under half an edge
            // thick; measured on rubble: this pass alone lost the film). So the new
            // point may leave the plane of any face around the edge by only 10% of
            // the target edge. If the midpoint can't, an end of the edge can stay
            // put, as a rim vert would; if neither can, the edge stays.
            if (!pinned[v_keep]) {
                const float max_off_plane = 0.1f * lo_local / 0.8f;
                auto off_plane = [&](const Vec3& q) {
                    float worst = 0.0f;
                    const uint32_t ends[2] = { va, vb };
                    for (uint32_t u : ends)
                        for (uint32_t j = m.vert_tri_offset[u]; j < m.vert_tri_offset[u+1]; j++) {
                            const uint32_t t = m.vert_tri_list[j];
                            const Vec3 a = m.get_pos(m.indices[t*3]);
                            const Vec3 fn = (m.get_pos(m.indices[t*3+1]) - a)
                                                .cross(m.get_pos(m.indices[t*3+2]) - a);
                            const float l = fn.length();
                            if (l > 1e-20f) worst = std::max(worst, std::fabs(fn.dot(q - a)) / l);
                        }
                    return worst;
                };
                if (off_plane(new_pos) > max_off_plane) {
                    const Vec3 pa = m.get_pos(va), pb = m.get_pos(vb);
                    const float ea = off_plane(pa), eb = off_plane(pb);
                    if (std::min(ea, eb) > max_off_plane) continue;
                    new_pos = ea <= eb ? pa : pb;
                }
            }

            if (collapse_would_invert(m, et, v_keep, v_remove, new_pos)) continue;

            // Block collapse that would create seam-straddling triangles: if
            // new_pos is on one side of x=0 and any neighbor of v_remove (that
            // isn't v_keep or being deleted) is on the other side, the surviving
            // triangle would cross the mirror plane.
            {
                bool straddle = false;
                float nx_sign = (new_pos.x > 0.0f) ? 1.0f : (new_pos.x < 0.0f ? -1.0f : 0.0f);
                if (seam_tol > 0.0f && nx_sign != 0.0f && m.vert_tri_offset.size() > v_remove + 1) {
                    uint32_t vs = m.vert_tri_offset[v_remove];
                    uint32_t ve = m.vert_tri_offset[v_remove + 1];
                    for (uint32_t j = vs; j < ve && !straddle; j++) {
                        uint32_t tri = m.vert_tri_list[j];
                        if (tri_contains_vert(m, tri, v_keep) &&
                            tri_contains_vert(m, tri, v_remove)) continue;
                        for (int k = 0; k < 3; k++) {
                            uint32_t nv = m.indices[tri*3+k];
                            if (nv == v_remove || nv == v_keep) continue;
                            float nvx = m.pos_x[nv];
                            if ((nx_sign > 0.0f && nvx < -seam_tol) ||
                                (nx_sign < 0.0f && nvx > seam_tol)) {
                                straddle = true;
                                break;
                            }
                        }
                    }
                }
                if (straddle) continue;
            }

            // Never mint a NEW fully-masked tri. The mirror step carries
            // fully-masked tris as "already present on both sides" — true only
            // for ORIGINAL protected tris (symmetric by construction), not for
            // tris a collapse rewires into [masked,masked,masked] on one side.
            // Those get skipped from reflection with no -x twin to stand in,
            // leaving open-edge cracks along the preserved patch border.
            if (!m.mask.empty() && v_keep < (uint32_t)m.mask.size() &&
                m.mask[v_keep] >= 1.0f) {
                bool mints_protected = false;
                uint32_t rs = m.vert_tri_offset[v_remove];
                uint32_t re = m.vert_tri_offset[v_remove + 1];
                for (uint32_t j = rs; j < re && !mints_protected; j++) {
                    uint32_t tri = m.vert_tri_list[j];
                    if (tri_contains_vert(m, tri, v_keep)) continue; // dies with the collapse
                    bool all_masked = true;
                    for (int k = 0; k < 3; k++) {
                        uint32_t tv = m.indices[tri*3+k];
                        if (tv == v_remove) continue; // rewired to v_keep (masked)
                        if (tv >= (uint32_t)m.mask.size() || m.mask[tv] < 1.0f) {
                            all_masked = false;
                            break;
                        }
                    }
                    if (all_masked) mints_protected = true;
                }
                if (mints_protected) continue;
            }

            // Check angle quality: all triangles around v_remove should not become too thin
            bool angle_ok = true;
            if (m.vert_tri_offset.size() > v_remove + 1) {
                uint32_t vstart = m.vert_tri_offset[v_remove];
                uint32_t vend   = m.vert_tri_offset[v_remove + 1];
                for (uint32_t j = vstart; j < vend; j++) {
                    uint32_t tri = m.vert_tri_list[j];
                    // Skip triangles that will be deleted
                    if (tri_contains_vert(m, tri, v_keep) && tri_contains_vert(m, tri, v_remove))
                        continue;
                    // Check remaining triangles after v_remove is replaced with v_keep
                    if (tri_contains_vert(m, tri, v_remove)) {
                        uint32_t i0 = m.indices[tri*3+0];
                        uint32_t i1 = m.indices[tri*3+1];
                        uint32_t i2 = m.indices[tri*3+2];
                        // Replace v_remove with v_keep in the angle check
                        i0 = (i0 == v_remove) ? v_keep : i0;
                        i1 = (i1 == v_remove) ? v_keep : i1;
                        i2 = (i2 == v_remove) ? v_keep : i2;
                        // Skip if would become degenerate
                        if (i0 == i1 || i1 == i2 || i0 == i2) continue;
                        Vec3 p0 = (i0 == v_keep) ? new_pos : m.get_pos(i0);
                        Vec3 p1 = (i1 == v_keep) ? new_pos : m.get_pos(i1);
                        Vec3 p2 = (i2 == v_keep) ? new_pos : m.get_pos(i2);
                        // cos > MAX_TRI_COS ⇔ angle < MIN_TRI_ANGLE.
                        if (max_tri_cos(p0, p1, p2) > MAX_TRI_COS) {
                            angle_ok = false;
                            break;
                        }
                    }
                }
            }
            if (!angle_ok) continue;

#ifdef CHISEL_DEBUG_REMESH
            {
                bool overlap = false;
                uint32_t ends[2] = { v_keep, v_remove };
                for (int q = 0; q < 2 && !overlap; q++) {
                    uint32_t rs = m.vert_tri_offset[ends[q]];
                    uint32_t re = m.vert_tri_offset[ends[q] + 1];
                    for (uint32_t j = rs; j < re && !overlap; j++) {
                        uint32_t tri = m.vert_tri_list[j];
                        for (int k = 0; k < 3; k++) {
                            uint32_t nv = m.indices[tri*3+k];
                            if (nv == va || nv == vb) continue;
                            if (nv < vc_now && consumed[nv]) { overlap = true; break; }
                        }
                    }
                }
                if (overlap) ring_overlaps++;
            }
#endif
            consumed[va] = 1;
            consumed[vb] = 1;
            ops.push_back({v_keep, v_remove, new_pos});
        }

        if (ops.empty()) break;
        total_collapse += (uint32_t)ops.size();

        // Apply all collected collapses.  Use vert_tri_offset/vert_tri_list
        // (built fresh at the top of this sub-pass) rather than the edge
        // table — consumed[] guarantees no two ops share a vertex, so
        // the pre-collapse adjacency for each v_remove is still valid when
        // we reach it here.
        for (const auto& op : ops) {
            m.set_pos(op.v_keep, op.new_pos);

            uint32_t vstart = m.vert_tri_offset[op.v_remove];
            uint32_t vend   = m.vert_tri_offset[op.v_remove + 1];
            for (uint32_t j = vstart; j < vend; j++) {
                uint32_t tri = m.vert_tri_list[j];
                if (tri_contains_vert(m, tri, op.v_keep) && tri_contains_vert(m, tri, op.v_remove)) {
                    m.indices[tri*3+0] = 0; m.indices[tri*3+1] = 0; m.indices[tri*3+2] = 0;
                } else if (tri_contains_vert(m, tri, op.v_remove)) {
                    tri_replace_vert(m, tri, op.v_remove, op.v_keep);
                }
            }
        }

        // Remap tri_selected and pinned through the same logic compact_mesh
        // uses, so the next sub-pass's index-based lookups stay correct.
        {
            uint32_t tc_old = m.tri_count();
            uint32_t vc_old = m.vertex_count();

            std::vector<bool> vert_used(vc_old, false);
            std::vector<uint32_t> new_ts;
            new_ts.reserve(tc_old);
            for (uint32_t t = 0; t < tc_old; t++) {
                if (tri_is_degenerate(m, t)) continue;
                new_ts.push_back(t < (uint32_t)tri_selected.size() ? tri_selected[t] : 0u);
                for (int k = 0; k < 3; k++) {
                    uint32_t v = m.indices[t*3+k];
                    if (v < vc_old) vert_used[v] = true;
                }
            }
            std::vector<uint32_t> new_pinned;
            new_pinned.reserve(vc_old);
            for (uint32_t v = 0; v < vc_old; v++) {
                if (!vert_used[v]) continue;
                new_pinned.push_back(v < (uint32_t)pinned.size() ? pinned[v] : 0u);
            }

            compact_mesh(m, sel_mask, tlen);
            tri_selected = std::move(new_ts);
            pinned       = std::move(new_pinned);
        }

        REMESH_TOPO_TRACE(m, "collapse sub-pass", iter, (int)ops.size(),
                          (int)ring_overlaps);
    }
    return total_collapse;
}

// ---------------------------------------------------------------------------
// Pass 3: Flip edges to equalize valence
// ---------------------------------------------------------------------------

static uint32_t flip_edges(Mesh& m, EdgeTable& et,
                           const std::vector<uint32_t>& tri_selected,
                           const std::vector<uint32_t>& pinned,
                           float seam_tol,
                           float min_normal_cos = -2.0f) {
    // Botsch-Kobbelt: loop until valence stops improving. Single-pass unordered
    // iteration leaves wins on the table — an edge that becomes flippable only
    // after its neighbor flips never gets caught in the same sweep.
    static constexpr int MAX_PASSES = 5;
    uint32_t vcount = m.vertex_count();
    std::vector<uint8_t> touched_tris(m.tri_count(), 0);

    // Valence snapshot, maintained incrementally. A flip drops edge (va,vb)
    // and adds (vc,vd), so it is exactly -1/-1/+1/+1 on those four verts —
    // the same deltas dev_after already models. Beats calling vertex_valence()
    // four times per candidate edge, each of which walks the CSR.
    std::vector<int32_t> valence(vcount, 0);
    for (const auto& e : et.edges) {
        if (e.dead) continue;
        if (e.v0 < vcount) valence[e.v0]++;
        if (e.v1 < vcount) valence[e.v1]++;
    }

    uint32_t total_flip = 0;
    int pass = 0;
    bool changed = true;
    while (changed && pass < MAX_PASSES) {
        changed = false;
        std::fill(touched_tris.begin(), touched_tris.end(), 0);
        uint32_t num_edges = (uint32_t)et.edges.size();
        for (uint32_t ei = 0; ei < num_edges; ei++) {
            const auto& e = et.edges[ei];
            if (e.dead) continue;
            if (e.tri_a == INVALID || e.tri_b == INVALID) continue;

            // Skip if either tri was already rewritten by an earlier flip this pass.
            if (e.tri_a >= touched_tris.size() || e.tri_b >= touched_tris.size()) continue;
            if (touched_tris[e.tri_a] || touched_tris[e.tri_b]) continue;

            bool sel_a = (e.tri_a < (uint32_t)tri_selected.size() && tri_selected[e.tri_a]);
            bool sel_b = (e.tri_b < (uint32_t)tri_selected.size() && tri_selected[e.tri_b]);
            if (!sel_a || !sel_b) continue;

            uint32_t va = e.v0, vb = e.v1;
            if (va >= (uint32_t)pinned.size() || vb >= (uint32_t)pinned.size()) continue;
            if (pinned[va] || pinned[vb]) continue;

            uint32_t vc = tri_other_vert(m, e.tri_a, va, vb);
            uint32_t vd = tri_other_vert(m, e.tri_b, va, vb);
            if (vc == INVALID || vd == INVALID) continue;
            if (vc == vd) continue; // would create degenerate

            // Block flips touching pinned opposite verts — rewiring connectivity
            // around a boundary vert can break the stitch to the protected region.
            if ((vc < (uint32_t)pinned.size() && pinned[vc]) ||
                (vd < (uint32_t)pinned.size() && pinned[vd])) continue;

            // Block flips that would create a seam-straddling edge: if vc and vd
            // sit on opposite sides of x=0, the new edge crosses the mirror plane.
            float xc = m.pos_x[vc], xd = m.pos_x[vd];
            if (seam_tol > 0.0f && ((xc > 0.0f && xd < 0.0f) || (xc < 0.0f && xd > 0.0f))) continue;

            // Check: would the flipped edge already exist?
            if (et.find_edge(vc, vd) != INVALID) continue;

            // Valence improvement check
            if (vc >= vcount || vd >= vcount || va >= vcount || vb >= vcount) continue;
            int val_a = valence[va];
            int val_b = valence[vb];
            int val_c = valence[vc];
            int val_d = valence[vd];
            // Never leave an end at valence 3: that is a vert inside a tri,
            // which no later flip can undo (see remove_valence3).
            if (val_a <= 4 || val_b <= 4) continue;

            int dev_before = std::abs(val_a - 6) + std::abs(val_b - 6) +
                             std::abs(val_c - 6) + std::abs(val_d - 6);
            int dev_after  = std::abs(val_a - 1 - 6) + std::abs(val_b - 1 - 6) +
                             std::abs(val_c + 1 - 6) + std::abs(val_d + 1 - 6);

            if (dev_after >= dev_before) continue;

            // Check that flip doesn't invert normals
            Vec3 na_before = tri_normal(m, e.tri_a);
            Vec3 nb_before = tri_normal(m, e.tri_b);

            // After flip: tri_a = (vc, vd, va), tri_b = (vd, vc, vb)
            Vec3 pa = m.get_pos(va), pb = m.get_pos(vb);
            Vec3 pc = m.get_pos(vc), pd = m.get_pos(vd);
            Vec3 na_after = (pd - pc).cross(pa - pc);
            Vec3 nb_after = (pc - pd).cross(pb - pd);

            if (na_before.dot(na_after) <= 0.0f) continue;
            if (nb_before.dot(nb_after) <= 0.0f) continue;

            // Shape guard (keep-detail mode). A flip moves no vertex but it does
            // move the SURFACE: on a ridge or a carved line running along the
            // edge, the new diagonal cuts straight across the feature and planes
            // it off — and no vertex projection can undo that, the verts are all
            // still on the original surface. Refuse any flip that turns a face
            // normal further than the threshold; on a smooth patch the two
            // layouts are near-coplanar and valence flips go through as before.
            if (min_normal_cos > -1.5f) {
                Vec3 u[2] = { na_before.normalized(), nb_before.normalized() };
                Vec3 w[2] = { na_after.normalized(),  nb_after.normalized()  };
                bool turns = false;
                for (int i = 0; i < 2 && !turns; i++)
                    for (int k = 0; k < 2; k++)
                        if (u[i].dot(w[k]) < min_normal_cos) { turns = true; break; }
                if (turns) continue;
            }

            // Perform flip
            m.indices[e.tri_a*3+0] = vc;
            m.indices[e.tri_a*3+1] = vd;
            m.indices[e.tri_a*3+2] = va;

            m.indices[e.tri_b*3+0] = vd;
            m.indices[e.tri_b*3+1] = vc;
            m.indices[e.tri_b*3+2] = vb;

            // Update edge table: remove old, add new
            uint32_t ta = e.tri_a, tb = e.tri_b;
            et.remove_edge(ei);
            et.add_edge(vc, vd, ta, tb);

            // Fix adjacency of surrounding edges
            // Edge (va, vc) was in tri_a, still in tri_a — ok
            // Edge (vb, vc) was in tri_b... now in tri_b — ok wait, let's think:
            // Before: tri_a = (va, vb, vc), tri_b = (va, vb, vd) or similar
            // Actually the vertex arrangement depends on original winding.
            // The edges (va, vd) and (vb, vc) need their tri references updated.
            uint32_t e_va_vd = et.find_edge(va, vd);
            if (e_va_vd != INVALID) {
                auto& ee = et.edges[e_va_vd];
                // This edge was in tri_b, now should be in tri_a
                if (ee.tri_a == tb) ee.tri_a = ta;
                else if (ee.tri_b == tb) ee.tri_b = ta;
            }
            uint32_t e_vb_vc = et.find_edge(vb, vc);
            if (e_vb_vc != INVALID) {
                auto& ee = et.edges[e_vb_vc];
                // This edge was in tri_a, now should be in tri_b
                if (ee.tri_a == ta) ee.tri_a = tb;
                else if (ee.tri_b == ta) ee.tri_b = tb;
            }

            valence[va]--; valence[vb]--; valence[vc]++; valence[vd]++;

            touched_tris[ta] = 1;
            touched_tris[tb] = 1;
            changed = true;
            ++total_flip;
        }
        REMESH_TOPO_TRACE(m, "flip pass", pass, (int)total_flip, -1);
        pass++;
    }
    return total_flip;
}


// ---------------------------------------------------------------------------
// Compaction: remove degenerate tris and orphaned verts
// ---------------------------------------------------------------------------

static void compact_mesh(Mesh& m, std::vector<float>* aux, std::vector<float>* aux2) {
    uint32_t tc = m.tri_count();

    // Remove degenerate triangles
    std::vector<uint32_t> new_indices;
    new_indices.reserve(m.indices.size());
    for (uint32_t t = 0; t < tc; t++) {
        uint32_t i0 = m.indices[t*3+0];
        uint32_t i1 = m.indices[t*3+1];
        uint32_t i2 = m.indices[t*3+2];
        if (i0 == i1 || i1 == i2 || i0 == i2) continue;
        new_indices.push_back(i0);
        new_indices.push_back(i1);
        new_indices.push_back(i2);
    }
    m.indices = new_indices;

    // Find referenced vertices
    uint32_t vc = m.vertex_count();
    std::vector<bool> used(vc, false);
    for (uint32_t idx : m.indices) {
        if (idx < vc) used[idx] = true;
    }

    // Build remap
    std::vector<uint32_t> remap(vc, INVALID);
    uint32_t new_count = 0;
    for (uint32_t i = 0; i < vc; i++) {
        if (used[i]) remap[i] = new_count++;
    }

    if (new_count == vc) return; // nothing to compact

    // Compact position/normal arrays
    std::vector<float> npx(new_count), npy(new_count), npz(new_count);
    std::vector<float> nnx(new_count), nny(new_count), nnz(new_count);
    for (uint32_t i = 0; i < vc; i++) {
        if (remap[i] == INVALID) continue;
        uint32_t ni = remap[i];
        npx[ni] = m.pos_x[i]; npy[ni] = m.pos_y[i]; npz[ni] = m.pos_z[i];
        nnx[ni] = m.norm_x[i]; nny[ni] = m.norm_y[i]; nnz[ni] = m.norm_z[i];
    }
    m.pos_x = std::move(npx); m.pos_y = std::move(npy); m.pos_z = std::move(npz);
    m.norm_x = std::move(nnx); m.norm_y = std::move(nny); m.norm_z = std::move(nnz);

    // Remap indices
    for (uint32_t& idx : m.indices)
        idx = remap[idx];

    // Remap mirror_x_map through compaction. A vert whose partner was culled
    // falls back to SELF, not INVALID: consumers index this map raw, so a
    // UINT32_MAX left sitting in it is an out-of-bounds read later. Self is
    // also what the unpaired convention already means everywhere else.
    if (!m.mirror_x_map.empty()) {
        std::vector<uint32_t> new_mirror(new_count);
        for (uint32_t i = 0; i < new_count; i++) new_mirror[i] = i;
        uint32_t mm = (uint32_t)m.mirror_x_map.size();
        for (uint32_t i = 0; i < vc && i < mm; i++) {
            if (remap[i] == INVALID) continue;
            uint32_t mi = m.mirror_x_map[i];
            if (mi < vc && remap[mi] != INVALID) {
                new_mirror[remap[i]] = remap[mi];
            }
        }
        m.mirror_x_map = std::move(new_mirror);
    }

    if (!m.mask.empty()) {
        std::vector<float> new_mask(new_count, 0.0f);
        for (uint32_t i = 0; i < vc && i < (uint32_t)m.mask.size(); i++) {
            if (remap[i] == INVALID) continue;
            new_mask[remap[i]] = m.mask[i];
        }
        m.mask = std::move(new_mask);
    }

    if (!m.color.empty()) {
        std::vector<uint32_t> new_color(new_count, 0xFFFFFFFFu);
        for (uint32_t i = 0; i < vc && i < (uint32_t)m.color.size(); i++) {
            if (remap[i] == INVALID) continue;
            new_color[remap[i]] = m.color[i];
        }
        m.color = std::move(new_color);
    }
    paint_layers_each_stored(m.paint_layers, [&](std::vector<uint32_t>& L) {
        std::vector<uint32_t> nl(new_count, 0u);
        for (uint32_t i = 0; i < vc && i < (uint32_t)L.size(); i++)
            if (remap[i] != INVALID) nl[remap[i]] = L[i];
        L = std::move(nl);
    });

    if (!m.density.empty()) {
        std::vector<float> new_density(new_count, 0.5f);
        for (uint32_t i = 0; i < vc && i < (uint32_t)m.density.size(); i++) {
            if (remap[i] == INVALID) continue;
            new_density[remap[i]] = m.density[i];
        }
        m.density = std::move(new_density);
    }

    if (aux && !aux->empty()) {
        std::vector<float> new_aux(new_count, 0.0f);
        for (uint32_t i = 0; i < vc && i < (uint32_t)aux->size(); i++) {
            if (remap[i] == INVALID) continue;
            new_aux[remap[i]] = (*aux)[i];
        }
        *aux = std::move(new_aux);
    }

    if (aux2 && !aux2->empty()) {
        std::vector<float> new_aux(new_count, 0.0f);
        for (uint32_t i = 0; i < vc && i < (uint32_t)aux2->size(); i++) {
            if (remap[i] == INVALID) continue;
            new_aux[remap[i]] = (*aux2)[i];
        }
        *aux2 = std::move(new_aux);
    }
}

// ---------------------------------------------------------------------------
// Pre-mirror: consolidate the seam on the +x-only half
// ---------------------------------------------------------------------------
//
// Plane-clipping an arbitrary triangulation against x=0 mints sliver triangles
// wherever a pre-existing vertex sits just off the plane: the cut point on its
// neighbor edge lands almost on top of it, leaving a near-zero seam edge. Those
// are the "tiny triangles" hugging the mirror plane.
//
// Fix: after the clip drops the -x half (so the seam is exactly the boundary
// edges with both ends at x=0), snap any +x vertex that *hugs* the seam onto the
// plane, then weld coincident seam verts. Gated by both a band (|x| < snap_band)
// AND a short seam-incident edge (< max_edge) so a distant vert that merely
// touches one seam vert isn't flattened. Running on the +x half *before*
// reflection makes the seam a clean single edge-loop, so the mirror is symmetric
// by construction — no twin-chasing through mirror_x_map.
// Vertex identity that survives everything this pass does to a vertex: snap
// only zeroes x, weld/decimate keep the survivor where it was, and compaction
// renumbers. (y, z) bits are the one handle all three leave alone.
static uint64_t seam_key(const Mesh& m, uint32_t v) {
    uint32_t y, z;
    std::memcpy(&y, &m.pos_y[v], 4);
    std::memcpy(&z, &m.pos_z[v], 4);
    return ((uint64_t)y << 32) | z;
}

static uint32_t consolidate_seam_pass(Mesh& m, float seam_tol, float target_edge,
                                      const std::unordered_set<uint64_t>& held,
                                      const std::unordered_set<uint64_t>& frozen) {
    float snap_band  = target_edge * 0.45f;   // how close to the plane counts as "should be on it"
    float max_edge   = target_edge * 0.6f;    // only snap across genuinely short seam edges (= `low`)
    float weld_tol   = target_edge * 0.0625f; // matches the GPU weld pass
    float weld_sq    = weld_tol * weld_tol;
    float short_seam = target_edge * 0.5f;    // seam edges under this get decimated (stage 3)
    bool has_mask = !m.mask.empty();
    auto is_masked = [&](uint32_t v) -> bool {
        return has_mask && v < (uint32_t)m.mask.size() && m.mask[v] >= 1.0f;
    };
    // A previous attempt folded the seam through these (consolidate_seam).
    // Held verts may not slide onto the plane but may still merge into a seam
    // neighbour; frozen ones may do neither. Neither weld nor decimate.
    auto in_set = [&](const std::unordered_set<uint64_t>& set, uint32_t v) {
        return !set.empty() && set.count(seam_key(m, v)) != 0;
    };
    auto masked = [&](uint32_t v) -> bool {
        return is_masked(v) || in_set(held, v) || in_set(frozen, v);
    };

    // Drop tris that went degenerate, or that collapsed flat onto the seam
    // (all three verts at x=0 — planar sails that survive as fins), then
    // renumber. Shared by the weld and decimate stages below.
    auto cull_and_compact = [&]() -> uint32_t {
        uint32_t tc = m.tri_count();
        std::vector<uint32_t> kept;
        kept.reserve(m.indices.size());
        uint32_t culled = 0;
        for (uint32_t t = 0; t < tc; t++) {
            uint32_t i0 = m.indices[t*3+0];
            uint32_t i1 = m.indices[t*3+1];
            uint32_t i2 = m.indices[t*3+2];
            if (i0 == i1 || i1 == i2 || i0 == i2) { culled++; continue; }
            bool all_seam = std::fabs(m.pos_x[i0]) < seam_tol &&
                            std::fabs(m.pos_x[i1]) < seam_tol &&
                            std::fabs(m.pos_x[i2]) < seam_tol;
            // Preserve fully-masked tris — they're carried across as-is.
            if (all_seam && !(is_masked(i0) && is_masked(i1) && is_masked(i2))) { culled++; continue; }
            kept.push_back(i0); kept.push_back(i1); kept.push_back(i2);
        }
        m.indices = std::move(kept);
        compact_mesh(m);
        return culled;
    };

    // Recompute the seam set against current vertex numbering.
    std::vector<uint8_t> at_seam;
    auto mark_seam = [&]() -> uint32_t {
        uint32_t n = m.vertex_count();
        at_seam.assign(n, 0);
        uint32_t count = 0;
        for (uint32_t v = 0; v < n; v++)
            if (std::fabs(m.pos_x[v]) < seam_tol) { at_seam[v] = 1; count++; }
        return count;
    };

    m.build_adjacency();
    uint32_t vc = m.vertex_count();

    // Seam verts = exactly on x=0 (cut verts + pinned seam, post-clip).
    if (mark_seam() == 0) {
        std::printf("[seam-consolidate] no seam verts\n");
        return 0;
    }

    // --- 1. Snap near-seam verts onto the plane ---
    uint32_t snapped = 0;
    std::vector<uint32_t> to_merge;
    for (uint32_t v = 0; v < vc; v++) {
        float ax = std::fabs(m.pos_x[v]);
        if (ax < seam_tol || ax > snap_band) continue;
        if (is_masked(v) || in_set(frozen, v)) continue;
        if (in_set(held, v)) { to_merge.push_back(v); continue; }

        bool snap = false;
        uint32_t s = m.vert_tri_offset[v];
        uint32_t e = m.vert_tri_offset[v + 1];
        for (uint32_t j = s; j < e && !snap; j++) {
            uint32_t tri = m.vert_tri_list[j];
            for (int k = 0; k < 3; k++) {
                uint32_t nv = m.indices[tri*3+k];
                if (nv == v || nv >= vc || !at_seam[nv]) continue;
                if (edge_length(m, v, nv) < max_edge) { snap = true; break; }
            }
        }
        if (!snap) continue;

        m.pos_x[v] = 0.0f;
        at_seam[v] = 1;
        snapped++;
    }

    // --- 1b. Merge held verts into their nearest seam neighbour ---
    // A held vert still leaves the sliver its snap was meant to kill; merging
    // it removes the sliver without sliding anything sideways. Link condition
    // (v and nv may share only the two verts opposite their edge, or the merge
    // glues the surface to itself) and a 60° fan guard. The ops share one
    // adjacency snapshot, so each claims its whole 1-ring: two merges sharing a
    // neighbour would each pass checks the other invalidates.
    uint32_t merged = 0;
    if (!to_merge.empty()) {
        std::vector<uint32_t> into(vc);
        for (uint32_t v = 0; v < vc; v++) into[v] = v;
        std::vector<uint8_t> claimed(vc, 0);
        std::vector<uint32_t> rv, rn;
        auto ring = [&](uint32_t v, std::vector<uint32_t>& out) {
            out.clear();
            for (uint32_t j = m.vert_tri_offset[v]; j < m.vert_tri_offset[v + 1]; j++)
                for (int k = 0; k < 3; k++) {
                    uint32_t u = m.indices[m.vert_tri_list[j]*3+k];
                    if (u != v && std::find(out.begin(), out.end(), u) == out.end()) out.push_back(u);
                }
        };
        for (uint32_t v : to_merge) {
            if (claimed[v]) continue;
            ring(v, rv);
            uint32_t best = INVALID;
            float best_len = max_edge;
            for (uint32_t u : rv) {
                if (!at_seam[u] || masked(u) || claimed[u]) continue;
                float l = edge_length(m, v, u);
                if (l < best_len) { best_len = l; best = u; }
            }
            if (best == INVALID) continue;
            bool busy = false;
            for (uint32_t u : rv) busy |= claimed[u] != 0;
            if (busy) continue;
            ring(best, rn);
            int common = 0;
            for (uint32_t u : rv)
                if (std::find(rn.begin(), rn.end(), u) != rn.end()) common++;
            if (common != 2) continue;
            Vec3 pb = m.get_pos(best);
            bool folds = false;
            for (uint32_t j = m.vert_tri_offset[v]; j < m.vert_tri_offset[v + 1] && !folds; j++) {
                uint32_t tri = m.vert_tri_list[j];
                if (tri_contains_vert(m, tri, best)) continue;   // dies with the merge
                Vec3 p[3];
                for (int k = 0; k < 3; k++) {
                    uint32_t u = m.indices[tri*3+k];
                    p[k] = (u == v) ? pb : m.get_pos(u);
                }
                Vec3 before = tri_normal(m, tri);
                Vec3 after  = (p[1] - p[0]).cross(p[2] - p[0]);
                float lb = before.length(), la = after.length();
                folds = la <= 1e-12f * (lb + 1e-30f) || before.dot(after) < 0.5f * lb * la;
            }
            if (folds) continue;
            into[v] = best;
            claimed[v] = claimed[best] = 1;
            for (uint32_t u : rv) claimed[u] = 1;
            merged++;
        }
        if (merged > 0) {
            for (uint32_t& idx : m.indices) idx = into[idx];
            cull_and_compact();
            m.build_adjacency();
            vc = m.vertex_count();
            mark_seam();
        }
    }

    // --- 2. Weld coincident seam verts in (y,z) within weld_tol ---
    // Brute-force over the seam set only — small relative to vc.
    //
    // This runs unconditionally. It used to be gated behind `snapped > 0`,
    // which skipped it in exactly the case that needs it most: the plane clip
    // on its own can drop two cut verts on the same spot with nothing to snap
    // (two straddling edges meeting x=0 at the same point), and those
    // coincident pairs are the seed of the needle tris hugging the seam.
    std::vector<uint32_t> seam_verts;
    for (uint32_t v = 0; v < vc; v++)
        if (at_seam[v]) seam_verts.push_back(v);

    // Sorted by y so the inner scan stops as soon as the y gap alone exceeds
    // weld_tol. The seam is a 1-D loop, so this turns the all-pairs sweep into
    // roughly linear work — it was the one quadratic left in the pipeline, and
    // a dense seam is exactly where it bit hardest. Which vertex of a
    // coincident pair survives changes (y order, not index order); they are
    // within weld_tol of each other, so nothing downstream can tell.
    std::sort(seam_verts.begin(), seam_verts.end(),
              [&](uint32_t a, uint32_t b) { return m.pos_y[a] < m.pos_y[b]; });

    std::vector<uint32_t> remap(vc);
    for (uint32_t v = 0; v < vc; v++) remap[v] = v;

    uint32_t welded = 0;
    for (size_t i = 0; i < seam_verts.size(); i++) {
        uint32_t a = seam_verts[i];
        if (remap[a] != a || masked(a)) continue;
        for (size_t j = i + 1; j < seam_verts.size(); j++) {
            uint32_t b = seam_verts[j];
            float dy = m.pos_y[b] - m.pos_y[a];   // >= 0, sorted
            if (dy > weld_tol) break;
            if (remap[b] != b || masked(b)) continue;
            float dz = m.pos_z[a] - m.pos_z[b];
            if (dy*dy + dz*dz < weld_sq) { remap[b] = a; welded++; }
        }
    }
    if (welded > 0)
        for (uint32_t& idx : m.indices) idx = remap[idx];
    uint32_t culled = cull_and_compact();

    // --- 3. Decimate over-short seam edges ---
    // The seam-crossing clip mints cut verts wherever an edge meets x=0, at
    // whatever spacing the old triangulation happened to have — and nothing
    // downstream thins them: collapse_short_edges ran back when those verts
    // did not exist yet, and it treats seam verts as pinned anyway. Left alone
    // they are the second source of needle triangles at the mirror plane, the
    // one welding can't reach (these pairs are apart by more than weld_tol,
    // just far less than the target edge length).
    //
    // Merge b into a with a held fixed, one merge per vertex, guarded on
    // normal inversion. Doing it here — on the +x half, before reflection —
    // keeps the result symmetric by construction.
    m.build_adjacency();
    mark_seam();
    uint32_t nvc = m.vertex_count();

    auto merge_inverts = [&](uint32_t a, uint32_t b) -> bool {
        Vec3 pa = m.get_pos(a);
        uint32_t s = m.vert_tri_offset[b], e = m.vert_tri_offset[b + 1];
        for (uint32_t j = s; j < e; j++) {
            uint32_t tri = m.vert_tri_list[j];
            if (tri_contains_vert(m, tri, a)) continue;  // dies with the merge
            uint32_t i0 = m.indices[tri*3+0];
            uint32_t i1 = m.indices[tri*3+1];
            uint32_t i2 = m.indices[tri*3+2];
            Vec3 p0 = (i0 == b) ? pa : m.get_pos(i0);
            Vec3 p1 = (i1 == b) ? pa : m.get_pos(i1);
            Vec3 p2 = (i2 == b) ? pa : m.get_pos(i2);
            if (tri_normal(m, tri).dot((p1 - p0).cross(p2 - p0)) <= 0.0f) return true;
        }
        return false;
    };

    std::vector<uint32_t> dec(nvc);
    for (uint32_t v = 0; v < nvc; v++) dec[v] = v;
    // A vert that is either end of an accepted merge is off-limits for the
    // rest of the pass, so the pre-merge adjacency stays valid for every op
    // (same rule as consumed[] in collapse_short_edges).
    std::vector<uint8_t> touched(nvc, 0);
    uint32_t decimated = 0;

    // Held verts (a previous attempt folded through one of these merges) get a
    // stricter merge rather than none: left alone, the short seam edge stays as
    // a pair of tiny tris. Strict = the link condition (the pair may share only
    // the verts opposite their edge) plus a 60° fan guard instead of a sign
    // test, tried b-into-a and then a-into-b.
    auto merge_folds = [&](uint32_t a, uint32_t b) -> bool {
        Vec3 pa = m.get_pos(a);
        for (uint32_t j = m.vert_tri_offset[b]; j < m.vert_tri_offset[b + 1]; j++) {
            uint32_t tri = m.vert_tri_list[j];
            if (tri_contains_vert(m, tri, a)) continue;
            Vec3 p[3];
            for (int k = 0; k < 3; k++) {
                uint32_t u = m.indices[tri*3+k];
                p[k] = (u == b) ? pa : m.get_pos(u);
            }
            Vec3 before = tri_normal(m, tri);
            Vec3 after  = (p[1] - p[0]).cross(p[2] - p[0]);
            float lb = before.length(), la = after.length();
            if (la <= 1e-12f * (lb + 1e-30f) || before.dot(after) < 0.5f * lb * la) return true;
        }
        return false;
    };
    auto link_ok = [&](uint32_t a, uint32_t b) -> bool {
        std::vector<uint32_t> na, nb;
        int shared_tris = 0;
        for (uint32_t j = m.vert_tri_offset[a]; j < m.vert_tri_offset[a + 1]; j++) {
            uint32_t tri = m.vert_tri_list[j];
            if (tri_contains_vert(m, tri, b)) shared_tris++;
            for (int k = 0; k < 3; k++) na.push_back(m.indices[tri*3+k]);
        }
        for (uint32_t j = m.vert_tri_offset[b]; j < m.vert_tri_offset[b + 1]; j++)
            for (int k = 0; k < 3; k++) nb.push_back(m.indices[m.vert_tri_list[j]*3+k]);
        std::sort(na.begin(), na.end()); na.erase(std::unique(na.begin(), na.end()), na.end());
        std::sort(nb.begin(), nb.end()); nb.erase(std::unique(nb.begin(), nb.end()), nb.end());
        int common = 0;
        for (uint32_t u : na)
            if (u != a && u != b && std::binary_search(nb.begin(), nb.end(), u)) common++;
        return common == shared_tris;
    };

    for (uint32_t a = 0; a < nvc; a++) {
        if (!at_seam[a] || touched[a] || is_masked(a) || in_set(frozen, a)) continue;
        uint32_t s = m.vert_tri_offset[a], e = m.vert_tri_offset[a + 1];
        bool merged = false;
        for (uint32_t j = s; j < e && !merged; j++) {
            uint32_t tri = m.vert_tri_list[j];
            for (int k = 0; k < 3; k++) {
                uint32_t b = m.indices[tri*3+k];
                if (b == a || b >= nvc) continue;
                if (!at_seam[b] || touched[b] || is_masked(b) || in_set(frozen, b)) continue;
                if (edge_length(m, a, b) >= short_seam) continue;
                uint32_t keep = a, gone = b;
                if (in_set(held, a) || in_set(held, b)) {
                    if (!link_ok(a, b)) continue;
                    if (merge_folds(a, b)) {
                        if (merge_folds(b, a)) continue;
                        keep = b; gone = a;
                    }
                } else if (merge_inverts(a, b)) {
                    continue;
                }
                dec[gone] = keep;
                touched[a] = touched[b] = 1;
                decimated++;
                merged = true;
                break;
            }
        }
    }

    uint32_t culled2 = 0;
    if (decimated > 0) {
        for (uint32_t& idx : m.indices) idx = dec[idx];
        culled2 = cull_and_compact();
    }

    std::printf("[seam-consolidate] snapped %u, merged %u, welded %u, decimated %u short "
                "seam edges, culled %u sliver tris (%zu held, %zu frozen)\n",
                snapped, merged, welded, decimated, culled + culled2, held.size(), frozen.size());
    return snapped + welded + decimated;
}


// Every op in the pass above is judged on the mesh as it stands, but they
// interact: a snap that folds a tri is often rescued by the weld that follows
// (it collapses the folded tri to nothing), and sometimes is not. Judging each
// snap alone refused harmless ones and left the clip slivers they exist to
// kill. So judge the RESULT instead: run the pass, look for tris near the seam
// that now face against the surface they came from, and if the pass made any,
// roll back and rerun with those verts held still. A tri folded over on the
// half mesh is the "triangles within triangles" once reflected — the mirror
// doubles it into an overlap with non-manifold edges on the seam.
//
// "The surface they came from" is the pre-pass vertex normal, looked up by
// seam_key. A dihedral test can't be used here: a knife crest sculpted along
// the seam has neighbours >120° apart and is not a fold, and treating it as
// one held back the very snaps that clean such crests up.
using SeamNormals = std::unordered_map<uint64_t, Vec3>;

static SeamNormals seam_ref_normals(const Mesh& m, float band) {
    SeamNormals ref;
    const uint32_t tc = m.tri_count();
    for (uint32_t t = 0; t < tc; t++) {
        const uint32_t* f = &m.indices[t*3];
        bool near = false;
        for (int k = 0; k < 3; k++) near |= std::fabs(m.pos_x[f[k]]) < 2.0f * band;
        if (!near) continue;
        Vec3 n = tri_normal(m, t);   // area-weighted
        for (int k = 0; k < 3; k++) ref[seam_key(m, f[k])] = ref[seam_key(m, f[k])] + n;
    }
    return ref;
}

// Keys of verts of tris (near the seam) that face against `ref`, plus both
// ends of any edge lying IN the plane with a tri on each side of it — the half
// surface touching x=0 away from its rim, which is what a blade thinner than
// the snap band becomes once its walls are pulled flat. The reflection gives
// that edge four tris: non-manifold. with_ring widens to the tris' 1-ring.
static uint32_t seam_band_flips(const Mesh& m, float band, float seam_tol, const SeamNormals& ref,
                                std::unordered_set<uint64_t>& out, bool with_ring = false) {
    const uint32_t tc = m.tri_count();
    std::unordered_set<uint32_t> bad;
    std::unordered_map<uint64_t, uint32_t> first;
    auto near = [&](uint32_t v) { return std::fabs(m.pos_x[v]) < band; };
    auto in_band = [&](uint32_t t) {
        const uint32_t* f = &m.indices[t*3];
        return near(f[0]) || near(f[1]) || near(f[2]);
    };
    uint32_t count = 0;
    for (uint32_t t = 0; t < tc; t++) {
        if (!in_band(t)) continue;
        const uint32_t* f = &m.indices[t*3];
        Vec3 r{0.0f, 0.0f, 0.0f};
        for (int k = 0; k < 3; k++) {
            auto it = ref.find(seam_key(m, f[k]));
            if (it != ref.end()) r = r + it->second;
        }
        if (tri_normal(m, t).dot(r) < 0.0f) {
            count++;
            for (int k = 0; k < 3; k++) bad.insert(f[k]);
        }
        for (int e = 0; e < 3; e++) {
            uint32_t a = f[e], b = f[(e+1)%3];
            if (std::fabs(m.pos_x[a]) >= seam_tol || std::fabs(m.pos_x[b]) >= seam_tol) continue;
            uint64_t k = ((uint64_t)std::min(a, b) << 32) | std::max(a, b);
            if (!first.emplace(k, t).second) { count++; bad.insert(a); bad.insert(b); }
        }
    }
    for (uint32_t v : bad) out.insert(seam_key(m, v));
    if (with_ring && !bad.empty())
        for (uint32_t t = 0; t < tc; t++) {
            if (!in_band(t)) continue;
            const uint32_t* f = &m.indices[t*3];
            if (bad.count(f[0]) || bad.count(f[1]) || bad.count(f[2]))
                for (int k = 0; k < 3; k++) out.insert(seam_key(m, f[k]));
        }
    return count;
}

// A blade thinner than the snap band (a mohawk, a crest sculpted with mirror
// on) loses its walls to the snap: both sides land on x=0, and the half mesh
// is left touching the plane along edges that still have a tri on each side.
// The reflection gives each such edge four tris — non-manifold, and seen as
// triangles stacked inside triangles. Lift the endpoints that are not on the
// seam rim a hair off the plane: the blade gets back a sliver of thickness,
// they get mirror twins of their own, and the edge stays two-sided. Rim verts
// stay put, or the seam would open.
static uint32_t lift_inplane_interior(Mesh& m, float seam_tol, float target_edge) {
    const uint32_t tc = m.tri_count();
    std::unordered_map<uint64_t, uint32_t> uses;
    uses.reserve((size_t)tc * 3);
    for (uint32_t t = 0; t < tc; t++)
        for (int e = 0; e < 3; e++) {
            uint32_t a = m.indices[t*3+e], b = m.indices[t*3+(e+1)%3];
            uses[((uint64_t)std::min(a, b) << 32) | std::max(a, b)]++;
        }
    std::vector<uint8_t> rim(m.vertex_count(), 0);
    for (const auto& [k, n] : uses)
        if (n == 1) rim[(uint32_t)(k >> 32)] = rim[(uint32_t)k] = 1;
    const bool has_mask = !m.mask.empty();
    const float lift = target_edge * 0.05f;   // clear of seam_tol (1% of an edge)
    uint32_t lifted = 0;
    for (const auto& [k, n] : uses) {
        if (n != 2) continue;
        uint32_t ends[2] = { (uint32_t)(k >> 32), (uint32_t)k };
        if (std::fabs(m.pos_x[ends[0]]) >= seam_tol || std::fabs(m.pos_x[ends[1]]) >= seam_tol)
            continue;
        for (uint32_t v : ends) {
            if (rim[v] || m.pos_x[v] >= seam_tol) continue;
            if (has_mask && v < (uint32_t)m.mask.size() && m.mask[v] >= 1.0f) continue;
            m.pos_x[v] = lift;
            lifted++;
        }
    }
    // An edge whose two ends are BOTH on the rim (the rim pinching against
    // itself) can't be fixed by moving either end. Split it instead, at a
    // midpoint lifted the same hair off the plane: its two tris become four,
    // none of them with an edge in the plane.
    std::vector<uint64_t> chords;
    for (const auto& [k, n] : uses) {
        if (n != 2) continue;
        uint32_t a = (uint32_t)(k >> 32), b = (uint32_t)k;
        if (std::fabs(m.pos_x[a]) < seam_tol && std::fabs(m.pos_x[b]) < seam_tol)
            chords.push_back(k);
    }
    uint32_t split = 0;
    for (uint64_t k : chords) {
        uint32_t a = (uint32_t)(k >> 32), b = (uint32_t)k;
        // A masked end may belong to a protected tri, and those never change.
        if (has_mask && ((a < m.mask.size() && m.mask[a] >= 1.0f) ||
                         (b < m.mask.size() && m.mask[b] >= 1.0f))) continue;
        uint32_t mid = (uint32_t)m.pos_x.size();
        m.pos_x.push_back(lift);
        m.pos_y.push_back(0.5f * (m.pos_y[a] + m.pos_y[b]));
        m.pos_z.push_back(0.5f * (m.pos_z[a] + m.pos_z[b]));
        Vec3 n = Vec3{m.norm_x[a] + m.norm_x[b], m.norm_y[a] + m.norm_y[b],
                      m.norm_z[a] + m.norm_z[b]};
        float nl = n.length();
        if (nl > 1e-8f) n = n * (1.0f / nl);
        m.norm_x.push_back(n.x); m.norm_y.push_back(n.y); m.norm_z.push_back(n.z);
        if (!m.mask.empty())
            m.mask.push_back(0.5f * ((a < m.mask.size() ? m.mask[a] : 0.0f) +
                                     (b < m.mask.size() ? m.mask[b] : 0.0f)));
        if (!m.color.empty())
            m.color.push_back(color_lerp(a < m.color.size() ? m.color[a] : 0xFFFFFFFFu,
                                         b < m.color.size() ? m.color[b] : 0xFFFFFFFFu, 0.5f));
        paint_layers_each_stored(m.paint_layers, [&](std::vector<uint32_t>& L) {
            L.push_back(color_lerp(L[a], L[b], 0.5f));
        });
        if (!m.density.empty())
            m.density.push_back(0.5f * ((a < m.density.size() ? m.density[a] : 0.5f) +
                                        (b < m.density.size() ? m.density[b] : 0.5f)));
        const uint32_t cur_tc = m.tri_count();
        for (uint32_t t = 0; t < cur_tc; t++) {
            for (int e = 0; e < 3; e++) {
                uint32_t p = m.indices[t*3+e], q = m.indices[t*3+(e+1)%3];
                if (!((p == a && q == b) || (p == b && q == a))) continue;
                uint32_t r = m.indices[t*3+(e+2)%3];
                m.indices[t*3+0] = p; m.indices[t*3+1] = mid; m.indices[t*3+2] = r;
                m.indices.push_back(mid); m.indices.push_back(q); m.indices.push_back(r);
                break;
            }
        }
        split++;
    }
    if (lifted + split > 0)
        std::printf("[seam-consolidate] lifted %u verts off the plane, split %u rim-to-rim "
                    "edges (blade thinner than the snap band)\n", lifted, split);
    return lifted + split;
}

static uint32_t consolidate_seam(Mesh& m, float seam_tol, float target_edge) {
    const float band = target_edge * 0.45f;   // = the pass's snap band
    const SeamNormals ref = seam_ref_normals(m, band);
    std::unordered_set<uint64_t> seen, held, frozen;
    // A tri that already faced the wrong way (the edge ops upstream can leave
    // one) is not the pass's doing; the count to beat is what came in.
    const uint32_t incoming = seam_band_flips(m, band, seam_tol, ref, seen);
    const Mesh input = m;
    for (int attempt = 0; attempt < 8; attempt++) {
        uint32_t ops = consolidate_seam_pass(m, seam_tol, target_edge, held, frozen);
        std::unordered_set<uint64_t> bad;
        uint32_t n_bad = seam_band_flips(m, band, seam_tol, ref, bad);
        if (n_bad <= incoming) return ops;
        // Escalate the offending verts: free -> held -> frozen. If they all
        // were frozen already (a neighbour's op folded them), freeze the 1-ring.
        size_t grew = 0;
        for (uint64_t k : bad)
            if (held.insert(k).second || frozen.insert(k).second) grew++;
        if (grew == 0) {
            std::unordered_set<uint64_t> ring;
            seam_band_flips(m, band, seam_tol, ref, ring, true);
            for (uint64_t k : ring)
                if (frozen.insert(k).second) grew++;
        }
        std::printf("[seam-consolidate] attempt %d left %u tris facing the wrong way "
                    "(came in with %u), holding %zu more verts\n", attempt, n_bad, incoming, grew);
        m = input;
        if (grew == 0) break;
    }
    // Nothing held still was enough: leave the seam as the clip made it. Its
    // slivers are thin but face the right way; a fold reflects into an overlap.
    std::printf("[seam-consolidate] gave up, seam left as clipped\n");
    return 0;
}

// ---------------------------------------------------------------------------
// Post-remesh: delete -x geometry, mirror +x to -x
// ---------------------------------------------------------------------------

static void mirror_positive_half(Mesh& m, float seam_tol, float target_edge, ComputeState* cs) {
    uint32_t vc = m.vertex_count();
    uint32_t tc = m.tri_count();
    if (vc == 0 || tc == 0) return;

    bool has_mask = !m.mask.empty();
    auto is_protected = [&](uint32_t v) -> bool {
        return has_mask && v < (uint32_t)m.mask.size() && m.mask[v] >= 1.0f;
    };
    auto tri_protected = [&](uint32_t t) -> bool {
        return has_mask &&
               is_protected(m.indices[t*3+0]) &&
               is_protected(m.indices[t*3+1]) &&
               is_protected(m.indices[t*3+2]);
    };

    // --- GPU seam snap + weld ---
    // Snap: verts near x=0 with tri-neighbors on both sides get pulled to x=0.
    // Weld: spatially-close verts at x=0 get merged (indices remapped).
    float snap_tol = seam_tol * 50.0f;
    float weld_tol = seam_tol * 6.25f;

    m.build_adjacency();
    cs->upload_adjacency(m.vert_tri_offset.data(),
                         (uint32_t)m.vert_tri_offset.size(),
                         m.vert_tri_list.data(),
                         (uint32_t)m.vert_tri_list.size());

    // Upload indices for the snap shader's neighbor lookups
    cs->ensure_remesh_smooth_buffers(vc, tc);
    gpu::write_buffer(cs->gpu_dev, cs->remesh_indices_ssbo, 0,
                      m.indices.data(), tc * 3 * sizeof(uint32_t));

    std::vector<uint32_t> merge_map;
    cs->dispatch_seam_snap_weld(
        vc, m.pos_x.data(), m.pos_y.data(), m.pos_z.data(),
        has_mask ? m.mask.data() : nullptr,
        has_mask ? (uint32_t)m.mask.size() : 0,
        seam_tol, snap_tol, weld_tol, merge_map);

    // Apply merge map to indices
    bool any_weld = false;
    for (uint32_t i = 0; i < (uint32_t)m.indices.size(); i++) {
        uint32_t v = m.indices[i];
        if (v < vc && merge_map[v] != v) {
            m.indices[i] = merge_map[v];
            any_weld = true;
        }
    }
    if (any_weld) compact_mesh(m);
    STAGE_DUMP(m, "gpu-snapweld");

    // Re-snapshot after potential compaction
    vc = m.vertex_count();
    tc = m.tri_count();

    // --- Split edges that cross x=0 so every triangle is cleanly on one side ---
    // Skip fully-masked tris: their geometry is preserved as-is.
    {
        auto side_of = [&](uint32_t v) -> int {
            if (std::fabs(m.pos_x[v]) < seam_tol) return 0;
            return (m.pos_x[v] > 0.0f) ? 1 : -1;
        };

        auto edge_key = [](uint32_t a, uint32_t b) -> uint64_t {
            if (a > b) { uint32_t t = a; a = b; b = t; }
            return ((uint64_t)a << 32) | (uint64_t)b;
        };

        std::unordered_map<uint64_t, uint32_t> split_cache;

        auto get_or_create_split = [&](uint32_t a, uint32_t b) -> uint32_t {
            uint64_t k = edge_key(a, b);
            auto it = split_cache.find(k);
            if (it != split_cache.end()) return it->second;

            float xa = m.pos_x[a], xb = m.pos_x[b];
            float t = xa / (xa - xb);

            uint32_t nv = (uint32_t)m.pos_x.size();
            m.pos_x.push_back(0.0f);
            m.pos_y.push_back(m.pos_y[a] + t * (m.pos_y[b] - m.pos_y[a]));
            m.pos_z.push_back(m.pos_z[a] + t * (m.pos_z[b] - m.pos_z[a]));

            float nx = m.norm_x[a] + t * (m.norm_x[b] - m.norm_x[a]);
            float ny = m.norm_y[a] + t * (m.norm_y[b] - m.norm_y[a]);
            float nz = m.norm_z[a] + t * (m.norm_z[b] - m.norm_z[a]);
            float nl = std::sqrt(nx*nx + ny*ny + nz*nz);
            if (nl > 1e-8f) { nx /= nl; ny /= nl; nz /= nl; }
            m.norm_x.push_back(nx);
            m.norm_y.push_back(ny);
            m.norm_z.push_back(nz);

            if (!m.mask.empty()) {
                float ma = (a < (uint32_t)m.mask.size()) ? m.mask[a] : 0.0f;
                float mb = (b < (uint32_t)m.mask.size()) ? m.mask[b] : 0.0f;
                m.mask.push_back(ma + t * (mb - ma));
            }
            if (!m.color.empty()) {
                uint32_t ca = (a < (uint32_t)m.color.size()) ? m.color[a] : 0xFFFFFFFFu;
                uint32_t cb = (b < (uint32_t)m.color.size()) ? m.color[b] : 0xFFFFFFFFu;
                m.color.push_back(color_lerp(ca, cb, t));
            }
            paint_layers_each_stored(m.paint_layers, [&](std::vector<uint32_t>& L) {
                L.push_back(color_lerp(L[a], L[b], t));
            });
            if (!m.density.empty()) {
                float da = (a < (uint32_t)m.density.size()) ? m.density[a] : 0.5f;
                float db = (b < (uint32_t)m.density.size()) ? m.density[b] : 0.5f;
                m.density.push_back(da + t * (db - da));
            }

            split_cache[k] = nv;
            return nv;
        };

        tc = m.tri_count();
        uint32_t num_split = 0;
        for (uint32_t t = 0; t < tc; t++) {
            if (tri_protected(t)) continue;

            uint32_t i0 = m.indices[t*3+0];
            uint32_t i1 = m.indices[t*3+1];
            uint32_t i2 = m.indices[t*3+2];

            int s0 = side_of(i0), s1 = side_of(i1), s2 = side_of(i2);
            bool has_pos = (s0 > 0 || s1 > 0 || s2 > 0);
            bool has_neg = (s0 < 0 || s1 < 0 || s2 < 0);
            if (!has_pos || !has_neg) continue;

            bool cross_01 = (s0 > 0 && s1 < 0) || (s0 < 0 && s1 > 0);
            bool cross_12 = (s1 > 0 && s2 < 0) || (s1 < 0 && s2 > 0);
            bool cross_20 = (s2 > 0 && s0 < 0) || (s2 < 0 && s0 > 0);
            int num_cross = (int)cross_01 + (int)cross_12 + (int)cross_20;

            if (num_cross == 2) {
                uint32_t vi, va, vb;
                if (cross_01 && cross_20)      { vi = i0; va = i1; vb = i2; }
                else if (cross_01 && cross_12) { vi = i1; va = i2; vb = i0; }
                else                           { vi = i2; va = i0; vb = i1; }

                uint32_t m1 = get_or_create_split(vi, va);
                uint32_t m2 = get_or_create_split(vi, vb);

                m.indices[t*3+0] = vi;
                m.indices[t*3+1] = m1;
                m.indices[t*3+2] = m2;

                m.indices.push_back(m1); m.indices.push_back(va); m.indices.push_back(vb);
                m.indices.push_back(m1); m.indices.push_back(vb); m.indices.push_back(m2);
                num_split++;
            } else if (num_cross == 1) {
                uint32_t ea, eb, ec;
                if (cross_01)      { ea = i0; eb = i1; ec = i2; }
                else if (cross_12) { ea = i1; eb = i2; ec = i0; }
                else               { ea = i2; eb = i0; ec = i1; }

                uint32_t mv = get_or_create_split(ea, eb);

                m.indices[t*3+0] = ea;
                m.indices[t*3+1] = mv;
                m.indices[t*3+2] = ec;

                m.indices.push_back(mv); m.indices.push_back(eb); m.indices.push_back(ec);
                num_split++;
            }
        }
        std::printf("[mirror] split %u seam-crossing triangles (%zu new seam verts)\n",
                    num_split, split_cache.size());

        // Stitch pass: protected tris are exempt from the clip above, but a
        // clipped NEIGHBOR may have minted a cut vert on a shared straddling
        // edge — a T-junction (zero-width slit along that edge). Subdivide the
        // protected tri at the same cached cut vert. On a masked-masked edge
        // the cut vert inherits mask 1.0, so the pieces stay protected; and a
        // straddling patch is its own mirror image, so symmetry is preserved.
        uint32_t stitched = 0;
        bool stitch_changed = true;
        while (stitch_changed) {
            stitch_changed = false;
            uint32_t cur_tc = m.tri_count();
            for (uint32_t t = 0; t < cur_tc; t++) {
                if (!tri_protected(t)) continue;
                for (int e = 0; e < 3; e++) {
                    uint32_t a = m.indices[t*3+e];
                    uint32_t b = m.indices[t*3+(e+1)%3];
                    auto it = split_cache.find(edge_key(a, b));
                    if (it == split_cache.end()) continue;
                    uint32_t mv = it->second;
                    uint32_t c = m.indices[t*3+(e+2)%3];
                    m.indices[t*3+0] = a;
                    m.indices[t*3+1] = mv;
                    m.indices[t*3+2] = c;
                    m.indices.push_back(mv);
                    m.indices.push_back(b);
                    m.indices.push_back(c);
                    stitched++;
                    stitch_changed = true;
                    break;
                }
            }
        }
        if (stitched > 0)
            std::printf("[mirror] stitched %u protected T-junction edges\n", stitched);
    }

    // Filter triangles that became degenerate during seam-split.
    {
        std::vector<uint32_t> filtered;
        filtered.reserve(m.indices.size());
        uint32_t dropped = 0;
        uint32_t cur_tc = m.tri_count();
        for (uint32_t t = 0; t < cur_tc; t++) {
            uint32_t i0 = m.indices[t*3+0];
            uint32_t i1 = m.indices[t*3+1];
            uint32_t i2 = m.indices[t*3+2];
            if (i0 == i1 || i1 == i2 || i0 == i2) { dropped++; continue; }
            // Zero-AREA drops only where the seam split could have made them: a
            // tri with a vertex on the plane. Anywhere else a flat tri is still
            // load-bearing — its edges are shared with live neighbours, and
            // dropping it punched a hole (8 open edges off-seam at x=±0.58,
            // measured, on the old and new remesh paths alike).
            const bool on_seam = std::fabs(m.pos_x[i0]) < seam_tol ||
                                 std::fabs(m.pos_x[i1]) < seam_tol ||
                                 std::fabs(m.pos_x[i2]) < seam_tol;
            Vec3 e1 = m.get_pos(i1) - m.get_pos(i0);
            Vec3 e2 = m.get_pos(i2) - m.get_pos(i0);
            Vec3 cr = e1.cross(e2);
            float area2 = cr.dot(cr);
            if (on_seam && area2 < 1e-20f) { dropped++; continue; }
            filtered.push_back(i0);
            filtered.push_back(i1);
            filtered.push_back(i2);
        }
        if (dropped > 0)
            std::printf("[mirror] dropped %u degenerate post-split tris\n", dropped);
        m.indices = std::move(filtered);
    }
    REMESH_TOPO_TRACE(m, "mirror seam-split", 0, 0, -1);
    STAGE_DUMP(m, "split");

    // Re-snapshot counts after splitting
    vc = m.vertex_count();
    tc = m.tri_count();

    // Classify vertices: 0=seam, 1=+x, 2=-x
    std::vector<uint8_t> side(vc);
    int side_counts[3] = {0, 0, 0};
    for (uint32_t v = 0; v < vc; v++) {
        if (std::fabs(m.pos_x[v]) < seam_tol) {
            side[v] = 0;
            if (!is_protected(v)) m.pos_x[v] = 0.0f;
        } else if (m.pos_x[v] > 0.0f) side[v] = 1;
        else side[v] = 2;
        side_counts[side[v]]++;
    }
    std::printf("[mirror-debug] vertex distribution: seam=%d, +x=%d, -x=%d\n",
                side_counts[0], side_counts[1], side_counts[2]);

    // Keep +x and seam-only triangles; also keep fully-masked tris on -x.
    // Cull all-seam tris (all 3 verts at x=0) — these are degenerate planar
    // sails lying in the mirror plane, created when snap pulls straddle-verts
    // to x=0. They'd survive as fins/mohawks on the seam.
    std::vector<uint32_t> kept_indices;
    kept_indices.reserve(m.indices.size() / 2 + 100);
    uint32_t tri_dropped_before = 0, seam_culled = 0;
    for (uint32_t t = 0; t < tc; t++) {
        uint32_t i0 = m.indices[t*3+0];
        uint32_t i1 = m.indices[t*3+1];
        uint32_t i2 = m.indices[t*3+2];
        bool all_seam = (side[i0]==0 && side[i1]==0 && side[i2]==0);
        if (all_seam && !tri_protected(t)) { seam_culled++; continue; }
        bool has_neg = (side[i0]==2 || side[i1]==2 || side[i2]==2);
        if (!has_neg || tri_protected(t)) {
            kept_indices.push_back(i0);
            kept_indices.push_back(i1);
            kept_indices.push_back(i2);
        } else {
            tri_dropped_before++;
        }
    }
    if (seam_culled > 0)
        std::printf("[mirror] culled %u all-seam sail tris\n", seam_culled);
    std::printf("[mirror-debug] kept %u tris, dropped %u tris with -x verts\n",
                (uint32_t)kept_indices.size() / 3, tri_dropped_before);
    m.indices = kept_indices;

    // Compact to remove orphaned vertices before mirroring
    compact_mesh(m);
    STAGE_DUMP(m, "clip");

    // Snap near-seam +x verts onto x=0 and weld, so the seam is a clean single
    // edge-loop before we reflect. Kills the clip slivers (see consolidate_seam).
    consolidate_seam(m, seam_tol, target_edge);
    // Its welds can fold a seam tri back onto a neighbour with the same three
    // verts (a fin), which the reflection would turn into a non-manifold edge.
    if (uint32_t n = remove_doubled_tris(m))
        std::printf("[seam-consolidate] removed %u doubled tris\n", n);
    lift_inplane_interior(m, seam_tol, target_edge);
    REMESH_TOPO_TRACE(m, "mirror consolidate-seam", 0, 0, -1);
    STAGE_DUMP(m, "consolidate");

    // Re-snapshot after compaction
    vc = m.vertex_count();
    tc = m.tri_count();

    // Rebuild side classification on compacted vertices
    side.resize(vc);
    for (uint32_t v = 0; v < vc; v++) {
        if (std::fabs(m.pos_x[v]) < seam_tol) {
            side[v] = 0;
            if (!is_protected(v)) m.pos_x[v] = 0.0f;
        } else if (m.pos_x[v] > 0.0f) side[v] = 1;
        else side[v] = 2;
    }

    // Pair protected +x verts with their preserved -x counterparts.
    // Both are at original (pre-remesh) positions, so spatial match is tight.
    std::vector<uint32_t> masked_pair(vc, INVALID);
    if (has_mask) {
        std::vector<uint32_t> neg_protected;
        for (uint32_t v = 0; v < vc; v++)
            if (is_protected(v) && side[v] == 2) neg_protected.push_back(v);

        if (!neg_protected.empty()) {
            float mtol = seam_tol * 50.0f;
            float mtol_sq = mtol * mtol;
            // Closest-first, one-to-one. A border +x vert whose -x twin was
            // dropped (no fully-protected tri left to keep it alive) must NOT
            // grab a neighboring patch vert as partner — that folds reflected
            // border tris onto the wrong vert and leaves the preserved patch
            // edge uncovered (open-edge cracks). Sorting by distance lets true
            // twins (d ~ 0) claim each other first; anything left over falls
            // through to the mint-a-mirror-vert path, which is always safe.
            struct PairCand { float d2; uint32_t pos_v, neg_v; };
            std::vector<PairCand> cands;
            for (uint32_t v = 0; v < vc; v++) {
                if (side[v] != 1 || !is_protected(v)) continue;
                float best_d2 = mtol_sq;
                uint32_t best = INVALID;
                for (uint32_t nv : neg_protected) {
                    float dx = m.pos_x[v] + m.pos_x[nv];
                    float dy = m.pos_y[v] - m.pos_y[nv];
                    float dz = m.pos_z[v] - m.pos_z[nv];
                    float d2 = dx*dx + dy*dy + dz*dz;
                    if (d2 < best_d2) { best_d2 = d2; best = nv; }
                }
                if (best != INVALID) cands.push_back({best_d2, v, best});
            }
            std::sort(cands.begin(), cands.end(),
                      [](const PairCand& a, const PairCand& b) { return a.d2 < b.d2; });
            uint32_t n_paired = 0, n_rejected = 0;
            for (const auto& c : cands) {
                if (masked_pair[c.pos_v] != INVALID ||
                    masked_pair[c.neg_v] != INVALID) { n_rejected++; continue; }
                masked_pair[c.pos_v] = c.neg_v;
                masked_pair[c.neg_v] = c.pos_v;
                n_paired++;
            }
            std::printf("[mirror] masked spatial pairs: %u (%u double-claims rejected)\n",
                        n_paired, n_rejected);
        }
    }

    // Create mirror vertex for each +x vertex.
    // Protected +x verts map to their preserved -x counterparts instead.
    std::vector<uint32_t> vert_mirror(vc, INVALID);
    for (uint32_t v = 0; v < vc; v++) {
        if (side[v] == 0) {
            vert_mirror[v] = v;
        } else if (side[v] == 1) {
            if (masked_pair[v] != INVALID) {
                vert_mirror[v] = masked_pair[v];
            } else {
                uint32_t mv = (uint32_t)m.pos_x.size();
                m.pos_x.push_back(-m.pos_x[v]);
                m.pos_y.push_back(m.pos_y[v]);
                m.pos_z.push_back(m.pos_z[v]);
                m.norm_x.push_back(-m.norm_x[v]);
                m.norm_y.push_back(m.norm_y[v]);
                m.norm_z.push_back(m.norm_z[v]);
                vert_mirror[v] = mv;
            }
        } else if (side[v] == 2 && masked_pair[v] != INVALID) {
            vert_mirror[v] = masked_pair[v];
        }
    }

    // Mirror mask values for newly created mirror verts only
    if (!m.mask.empty()) {
        m.mask.resize(m.vertex_count(), 0.0f);
        for (uint32_t v = 0; v < vc; v++) {
            if (side[v] == 1 && vert_mirror[v] != INVALID &&
                vert_mirror[v] >= vc && v < (uint32_t)m.mask.size())
                m.mask[vert_mirror[v]] = m.mask[v];
        }
    }

    // Mirror vertex paint onto the newly created mirror verts (white fill).
    if (!m.color.empty()) {
        m.color.resize(m.vertex_count(), 0xFFFFFFFFu);
        for (uint32_t v = 0; v < vc; v++) {
            if (side[v] == 1 && vert_mirror[v] != INVALID &&
                vert_mirror[v] >= vc && v < (uint32_t)m.color.size())
                m.color[vert_mirror[v]] = m.color[v];
        }
    }
    paint_layers_each_stored(m.paint_layers, [&](std::vector<uint32_t>& L) {
        L.resize(m.vertex_count(), 0u);
        for (uint32_t v = 0; v < vc; v++)
            if (side[v] == 1 && vert_mirror[v] != INVALID && vert_mirror[v] >= vc)
                L[vert_mirror[v]] = L[v];
    });

    // Mirror the density field onto the newly created mirror verts (neutral
    // fill). Without this the -x half resets to 0.5 on every remesh.
    if (!m.density.empty()) {
        m.density.resize(m.vertex_count(), 0.5f);
        for (uint32_t v = 0; v < vc; v++) {
            if (side[v] == 1 && vert_mirror[v] != INVALID &&
                vert_mirror[v] >= vc && v < (uint32_t)m.density.size())
                m.density[vert_mirror[v]] = m.density[v];
        }
    }

    // Create mirrored triangles with flipped winding.
    // Skip fully-masked tris — they're already present on both sides.
    tc = m.tri_count();
    for (uint32_t t = 0; t < tc; t++) {
        if (tri_protected(t)) continue;

        uint32_t i0 = m.indices[t*3+0];
        uint32_t i1 = m.indices[t*3+1];
        uint32_t i2 = m.indices[t*3+2];

        if (side[i0]==0 && side[i1]==0 && side[i2]==0) continue;

        uint32_t mi0 = vert_mirror[i0];
        uint32_t mi1 = vert_mirror[i1];
        uint32_t mi2 = vert_mirror[i2];
        if (mi0 == INVALID || mi1 == INVALID || mi2 == INVALID) continue;
        // Two source verts mapping to one target would make a degenerate
        // reflected tri (and an open edge next to it) — never emit those.
        if (mi0 == mi1 || mi1 == mi2 || mi0 == mi2) continue;

        m.indices.push_back(mi0);
        m.indices.push_back(mi2);
        m.indices.push_back(mi1);
    }

    // Build mirror_x_map from duplication table + masked spatial pairs
    uint32_t total_vc = m.vertex_count();
    m.mirror_x_map.resize(total_vc);
    for (uint32_t v = 0; v < total_vc; v++)
        m.mirror_x_map[v] = v;
    for (uint32_t v = 0; v < vc; v++) {
        if (side[v] == 1 && vert_mirror[v] != INVALID) {
            m.mirror_x_map[v] = vert_mirror[v];
            m.mirror_x_map[vert_mirror[v]] = v;
        }
    }

    uint32_t paired = 0, seam = 0, unpaired = 0;
    uint32_t final_vc = m.vertex_count();
    for (uint32_t i = 0; i < final_vc; i++) {
        if (i < (uint32_t)m.mirror_x_map.size() && m.mirror_x_map[i] != i)
            paired++;
        else if (m.pos_x[i] == 0.0f)
            seam++;
        else
            unpaired++;
    }
    std::printf("[mirror] geometry mirror: %u paired, %u seam, %u unpaired, "
                "%u verts %u tris\n",
                paired, seam, unpaired, m.vertex_count(), m.tri_count());
    REMESH_TOPO_TRACE(m, "mirror reflect", 0, 0, -1);
    STAGE_DUMP(m, "reflect");

    // --- Connected-component cleanup ---
    // Union-find over triangle connectivity. Discard all components except the
    // largest — catches disconnected sail fragments and other orphan geometry.
    // TODO(sdf): reuse this keep-largest-component pass for voxel-merge cleanup (spec chunk 4).
    {
        uint32_t fvc = m.vertex_count();
        uint32_t ftc = m.tri_count();
        std::vector<uint32_t> parent(fvc);
        for (uint32_t i = 0; i < fvc; i++) parent[i] = i;

        std::function<uint32_t(uint32_t)> find = [&](uint32_t x) -> uint32_t {
            while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; }
            return x;
        };
        auto unite = [&](uint32_t a, uint32_t b) {
            a = find(a); b = find(b);
            if (a != b) parent[a] = b;
        };

        for (uint32_t t = 0; t < ftc; t++) {
            uint32_t i0 = m.indices[t*3+0];
            uint32_t i1 = m.indices[t*3+1];
            uint32_t i2 = m.indices[t*3+2];
            unite(i0, i1);
            unite(i1, i2);
        }

        // Find largest component
        std::unordered_map<uint32_t, uint32_t> comp_size;
        for (uint32_t t = 0; t < ftc; t++) {
            uint32_t root = find(m.indices[t*3]);
            comp_size[root]++;
        }
        uint32_t best_root = 0, best_count = 0;
        for (auto& [root, cnt] : comp_size) {
            if (cnt > best_count) { best_count = cnt; best_root = root; }
        }

        if (comp_size.size() > 1) {
            std::vector<uint32_t> clean_indices;
            clean_indices.reserve(m.indices.size());
            uint32_t removed = 0;
            for (uint32_t t = 0; t < ftc; t++) {
                if (find(m.indices[t*3]) == best_root) {
                    clean_indices.push_back(m.indices[t*3+0]);
                    clean_indices.push_back(m.indices[t*3+1]);
                    clean_indices.push_back(m.indices[t*3+2]);
                } else {
                    removed++;
                }
            }
            m.indices = clean_indices;
            compact_mesh(m);
            std::printf("[mirror] component cleanup: removed %u tris from %u orphan components\n",
                        removed, (uint32_t)comp_size.size() - 1);
        }
    }
}

// ---------------------------------------------------------------------------
// Pre-pass: relax flipped triangles
// ---------------------------------------------------------------------------
//
// Detector: a tri whose face normal points opposite the average of its three
// vertex normals is inverted relative to its 1-ring. Vertex normals are
// area-weighted averages of incident face normals, so a single bad tri among
// good neighbors flips this dot product negative. A genuine surface fold
// (where the whole region agrees) does not trigger.
//
// Repair: move each "bad" vert (member of any flipped tri) toward its
// 1-ring vertex centroid by alpha. Seam verts (|x| < seam_tol) stay on x=0.
// Masked verts (mask >= 1.0) never move. Iterate; the outer boundary of a
// flipped patch converges first, then propagates inward.
static uint32_t repair_flipped_tris(Mesh& m, float seam_tol,
                                    int max_iters = 5, float alpha = 0.5f) {
    bool has_mask = !m.mask.empty();
    uint32_t total_relaxed = 0;
    uint32_t prev_flipped = UINT32_MAX;

    m.build_adjacency();

    for (int iter = 0; iter < max_iters; iter++) {
        m.recompute_normals();

        uint32_t tc = m.tri_count();
        uint32_t vc = m.vertex_count();

        std::vector<uint8_t> bad_vert(vc, 0);
        uint32_t flipped_count = 0;

        for (uint32_t t = 0; t < tc; t++) {
            uint32_t i0 = m.indices[t*3+0];
            uint32_t i1 = m.indices[t*3+1];
            uint32_t i2 = m.indices[t*3+2];
            Vec3 tn = tri_normal(m, t);
            Vec3 vn = m.get_normal(i0) + m.get_normal(i1) + m.get_normal(i2);
            if (tn.dot(vn) < 0.0f) {
                bad_vert[i0] = bad_vert[i1] = bad_vert[i2] = 1;
                flipped_count++;
            }
        }

        if (flipped_count == 0) {
            if (iter == 0) std::printf("[repair] no flipped tris\n");
            break;
        }
        // Relaxation only fixes tris that are geometrically tangled. A count
        // that stops falling means what's left is TOPOLOGICAL — an edge with
        // three triangles on it, or two that disagree on winding — and no
        // amount of centroid-averaging will touch it. Keep iterating and we
        // just drag verts around for nothing.
        if (flipped_count >= prev_flipped) {
            std::printf("[repair] stalled at %u flipped tris after %d iters - "
                        "topological, not geometric (see the remesh-audit "
                        "non-manifold / flipped-winding counts)\n",
                        flipped_count, iter);
            break;
        }
        prev_flipped = flipped_count;

        std::vector<Vec3> new_pos(vc);
        // Which verts the gather loop actually produced a position for. The
        // apply loop used to re-test bad_vert+mask, which is a WEAKER predicate
        // than the gather loop's (that one also bails on n == 0) — so a vert
        // with no 1-ring got written back a default-constructed Vec3, i.e.
        // teleported to the origin. Track it explicitly instead.
        std::vector<uint8_t> relaxed(vc, 0);
        uint32_t n_moved = 0;
        for (uint32_t v = 0; v < vc; v++) {
            if (!bad_vert[v]) continue;
            if (has_mask && v < (uint32_t)m.mask.size() && m.mask[v] >= 1.0f) continue;

            Vec3 sum(0,0,0);
            int n = 0;
            uint32_t s = m.vert_tri_offset[v];
            uint32_t e = m.vert_tri_offset[v+1];
            for (uint32_t j = s; j < e; j++) {
                uint32_t tri = m.vert_tri_list[j];
                for (int k = 0; k < 3; k++) {
                    uint32_t nv = m.indices[tri*3+k];
                    if (nv != v) { sum += m.get_pos(nv); n++; }
                }
            }
            if (n == 0) continue;
            Vec3 cur = m.get_pos(v);
            Vec3 centroid = sum * (1.0f / (float)n);
            Vec3 moved = cur + (centroid - cur) * alpha;
            // Seam-respecting: a vert sitting on x=0 must stay there.
            if (std::fabs(cur.x) < seam_tol) moved.x = 0.0f;
            new_pos[v] = moved;
            relaxed[v] = 1;
            n_moved++;
        }

        for (uint32_t v = 0; v < vc; v++)
            if (relaxed[v]) m.set_pos(v, new_pos[v]);
        total_relaxed += n_moved;
        std::printf("[repair] iter %d: %u flipped tris, relaxed %u verts\n",
                    iter, flipped_count, n_moved);
    }

    if (total_relaxed > 0) m.recompute_normals();
    return total_relaxed;
}

// ---------------------------------------------------------------------------
// Watertightness audit (diagnostic)
// ---------------------------------------------------------------------------
// A closed, consistently-wound mesh uses every edge exactly twice, once in each
// direction. Each way that can fail is a defect we can name:
//   1 use          -> crack (open edge)
//   >2 uses        -> non-manifold fin
//   2 the same way -> flipped winding; shading inverts across that edge
// The old version built an EdgeTable, which stores only tri_a/tri_b and
// silently overwrites tri_b on a third triangle — so non-manifold edges read
// back as watertight, and winding was never checked at all. Count directed
// uses directly instead. Open edges are still classified by mask value + seam
// proximity to localize the culprit. Also reports needle triangles, which is
// the seam-sliver symptom stated as a number.
static void audit_open_edges(const Mesh& m, float seam_tol, const char* stage,
                             float target_edge) {
    struct EdgeUse { uint32_t v0, v1; uint16_t fwd, bwd; };
    std::unordered_map<uint64_t, EdgeUse> use;
    uint32_t tc = m.tri_count();
    uint32_t vc = m.vertex_count();
    use.reserve(tc * 3);
    for (uint32_t t = 0; t < tc; t++) {
        for (int e = 0; e < 3; e++) {
            uint32_t a = m.indices[t*3+e], b = m.indices[t*3+(e+1)%3];
            if (a >= vc || b >= vc || a == b) continue;
            uint32_t lo = std::min(a, b), hi = std::max(a, b);
            uint64_t k = ((uint64_t)lo << 32) | (uint64_t)hi;
            auto& u = use.try_emplace(k, EdgeUse{lo, hi, 0, 0}).first->second;
            if (a == lo) u.fwd++; else u.bwd++;
        }
    }

    uint32_t open_total = 0, open_seam = 0;
    uint32_t open_masked = 0, open_falloff = 0, open_unmasked = 0;
    uint32_t nonmanifold = 0, bad_winding = 0;
    uint32_t n_sample = 0;
    static constexpr uint32_t MAX_SAMPLES = 6;
    struct { float x, y, z, m0, m1; } samples[MAX_SAMPLES];
    // Where the fins are, not just how many: a count can't tell a fin inherited
    // from the source apart from one this pass made (2026-11-20, rebuild fins).
    struct Where { float x, y, z; uint32_t n; };
    Where nm_at[MAX_SAMPLES], fw_at[MAX_SAMPLES], nd_at[MAX_SAMPLES];
    uint32_t n_nm = 0, n_fw = 0, n_nd = 0;
    auto mid = [&](uint32_t a, uint32_t b, uint32_t n) {
        return Where{ (m.pos_x[a] + m.pos_x[b]) * 0.5f, (m.pos_y[a] + m.pos_y[b]) * 0.5f,
                      (m.pos_z[a] + m.pos_z[b]) * 0.5f, n };
    };

    for (const auto& [k, e] : use) {
        uint32_t uses = (uint32_t)e.fwd + (uint32_t)e.bwd;
        if (uses > 2) {
            if (n_nm < MAX_SAMPLES) nm_at[n_nm++] = mid(e.v0, e.v1, uses);
            nonmanifold++;
            continue;
        }
        if (uses == 2) {
            if (e.fwd != 1) {                // both tris traverse it the same way
                if (n_fw < MAX_SAMPLES) fw_at[n_fw++] = mid(e.v0, e.v1, uses);
                bad_winding++;
            }
            continue;
        }
        open_total++;
        bool seam_edge = std::fabs(m.pos_x[e.v0]) < seam_tol &&
                         std::fabs(m.pos_x[e.v1]) < seam_tol;
        if (seam_edge) { open_seam++; continue; }
        float m0 = (e.v0 < (uint32_t)m.mask.size()) ? m.mask[e.v0] : 0.0f;
        float m1 = (e.v1 < (uint32_t)m.mask.size()) ? m.mask[e.v1] : 0.0f;
        float mmax = std::max(m0, m1);
        if (mmax >= 1.0f)      open_masked++;
        else if (mmax > 0.0f)  open_falloff++;
        else                   open_unmasked++;
        if (n_sample < MAX_SAMPLES) {
            samples[n_sample] = {
                (m.pos_x[e.v0] + m.pos_x[e.v1]) * 0.5f,
                (m.pos_y[e.v0] + m.pos_y[e.v1]) * 0.5f,
                (m.pos_z[e.v0] + m.pos_z[e.v1]) * 0.5f,
                m0, m1 };
            n_sample++;
        }
    }

    // Needle triangles: shortest edge far under target. Split out by seam
    // proximity — a seam-heavy count is the mirror-clip sliver signature,
    // a spread-out count means the edge ops themselves are leaving junk.
    uint32_t needles = 0, needles_seam = 0;
    if (target_edge > 0.0f) {
        const float needle_len = target_edge * 0.15f;
        for (uint32_t t = 0; t < tc; t++) {
            uint32_t i0 = m.indices[t*3+0];
            uint32_t i1 = m.indices[t*3+1];
            uint32_t i2 = m.indices[t*3+2];
            if (i0 >= vc || i1 >= vc || i2 >= vc) continue;
            float shortest = std::min({ edge_length(m, i0, i1),
                                        edge_length(m, i1, i2),
                                        edge_length(m, i2, i0) });
            if (shortest >= needle_len) continue;
            if (n_nd < MAX_SAMPLES)
                nd_at[n_nd++] = { (m.pos_x[i0] + m.pos_x[i1] + m.pos_x[i2]) / 3.0f,
                                  (m.pos_y[i0] + m.pos_y[i1] + m.pos_y[i2]) / 3.0f,
                                  (m.pos_z[i0] + m.pos_z[i1] + m.pos_z[i2]) / 3.0f, t };
            needles++;
            if (std::fabs(m.pos_x[i0]) < seam_tol ||
                std::fabs(m.pos_x[i1]) < seam_tol ||
                std::fabs(m.pos_x[i2]) < seam_tol) needles_seam++;
        }
    }

    if (open_total == 0 && nonmanifold == 0 && bad_winding == 0 && needles == 0) {
        std::printf("[remesh-audit] %s: watertight, manifold, consistent winding\n", stage);
        return;
    }
    if (open_total > 0)
        std::printf("[remesh-audit] %s: %u OPEN EDGES (on-seam=%u, masked=%u, "
                    "falloff=%u, unmasked=%u)\n",
                    stage, open_total, open_seam, open_masked, open_falloff,
                    open_unmasked);
    if (nonmanifold > 0)
        std::printf("[remesh-audit] %s: %u NON-MANIFOLD edges (>2 tris)\n",
                    stage, nonmanifold);
    if (bad_winding > 0)
        std::printf("[remesh-audit] %s: %u FLIPPED-WINDING edges (normals invert "
                    "across these)\n", stage, bad_winding);
    if (needles > 0)
        std::printf("[remesh-audit] %s: %u needle tris (%u touching the seam)\n",
                    stage, needles, needles_seam);
    for (uint32_t i = 0; i < n_sample; i++)
        std::printf("[remesh-audit]   open edge at (%.4f, %.4f, %.4f) "
                    "mask=(%.3f, %.3f)\n",
                    samples[i].x, samples[i].y, samples[i].z,
                    samples[i].m0, samples[i].m1);
    for (uint32_t i = 0; i < n_nm; i++)
        std::printf("[remesh-audit]   non-manifold edge at (%.4f, %.4f, %.4f) in %u tris\n",
                    nm_at[i].x, nm_at[i].y, nm_at[i].z, nm_at[i].n);
    for (uint32_t i = 0; i < n_fw; i++)
        std::printf("[remesh-audit]   flipped-winding edge at (%.4f, %.4f, %.4f)\n",
                    fw_at[i].x, fw_at[i].y, fw_at[i].z);
    for (uint32_t i = 0; i < n_nd; i++)
        std::printf("[remesh-audit]   needle tri %u at (%.4f, %.4f, %.4f)\n",
                    nd_at[i].n, nd_at[i].x, nd_at[i].y, nd_at[i].z);
}

// ---------------------------------------------------------------------------
// Reference surface: the sculpt as it was before the remesh touched it
// ---------------------------------------------------------------------------
//
// Split midpoints sit on the chord between two surface points, collapse
// midpoints likewise, and the tangential smooth steps along a tangent plane
// that is itself measured on the already-drifted mesh. Every one of those
// lands slightly INSIDE a convex form — by ~L²/8R, which is nothing on a
// broad curve and most of the feature on a carved crease or a small bump —
// and ten iterations compound it. Botsch-Kobbelt close that loop by projecting
// every moved vertex back onto the ORIGINAL surface; this is that step.
//
// Only the tris the remesh can reach are copied (the selection plus a margin),
// which keeps the copy small on the usual stretched-patch remesh — this runs in
// a 32-bit WASM heap. Lookups go through a flat hashed grid (cell = one target
// edge, 3×3×3 neighbourhood), so a vertex that has drifted by less than one
// cell always finds its original surface.
struct RefSurface {
    // Tris are read through P/I: either owned copies (remesh — the mesh it
    // snapshots is about to be rewritten) or borrowed arrays (the SDF merge's
    // source soup, which can be millions of tris in a 32-bit WASM heap and
    // outlives the lookup anyway). Normals are derived on demand for the same
    // reason: 12 bytes a tri is real money at that size.
    std::vector<float>    own_p;      // owned copies, 9 floats per tri (unshared)
    std::vector<uint32_t> own_i;
    const float*    P = nullptr;      // flat xyz per vertex
    const uint32_t* I = nullptr;      // 3 per tri
    uint32_t        nt = 0;
    std::vector<uint32_t> bucket_off; // CSR over hashed cells
    std::vector<uint32_t> bucket_tri;
    float    cell = 0.0f, inv_cell = 0.0f;
    uint32_t mask = 0;                // bucket count - 1 (power of two)

    bool empty() const { return nt == 0; }
    Vec3 v(uint32_t t, int k) const {
        const float* q = P + (size_t)I[t*3+k] * 3;
        return Vec3(q[0], q[1], q[2]);
    }
    // Unit normal, or zero for a zero-area tri (fails every facing test).
    Vec3 nrm(uint32_t t) const {
        Vec3 a = v(t,0);
        Vec3 nn = (v(t,1) - a).cross(v(t,2) - a);
        float l = nn.length();
        return l > 1e-20f ? nn * (1.0f / l) : Vec3(0, 0, 0);
    }

    static uint32_t hash(int x, int y, int z) {
        return (uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u;
    }
    int ci(float v) const { return (int)std::floor(v * inv_cell); }

    void build(const Mesh& m, const std::vector<uint8_t>& keep, float cell_size) {
        const uint32_t tc = m.tri_count();
        for (uint32_t t = 0; t < tc; t++) {
            if (!keep[t]) continue;
            Vec3 a = m.get_pos(m.indices[t*3+0]);
            Vec3 b = m.get_pos(m.indices[t*3+1]);
            Vec3 c = m.get_pos(m.indices[t*3+2]);
            if ((b - a).cross(c - a).length() < 1e-20f) continue;  // no plane to project onto
            for (Vec3 x : {a, b, c}) {
                own_i.push_back((uint32_t)(own_p.size() / 3));
                own_p.push_back(x.x); own_p.push_back(x.y); own_p.push_back(x.z);
            }
        }
        P = own_p.data(); I = own_i.data(); nt = (uint32_t)(own_i.size() / 3);
        index_buckets(cell_size);
    }

    void build_borrowed(const float* pos, const uint32_t* idx, uint32_t tri_count, float cell_size) {
        P = pos; I = idx; nt = tri_count;
        index_buckets(cell_size);
    }

    void index_buckets(float cell_size) {
        cell = cell_size; inv_cell = 1.0f / cell_size;
        if (nt == 0) return;
        // Count cell touches first so the bucket table is sized once.
        auto for_cells = [&](uint32_t t, auto&& fn) {
            Vec3 a = v(t,0), b = v(t,1), c = v(t,2);
            int x0 = ci(std::min({a.x,b.x,c.x})), x1 = ci(std::max({a.x,b.x,c.x}));
            int y0 = ci(std::min({a.y,b.y,c.y})), y1 = ci(std::max({a.y,b.y,c.y}));
            int z0 = ci(std::min({a.z,b.z,c.z})), z1 = ci(std::max({a.z,b.z,c.z}));
            for (int z = z0; z <= z1; z++)
                for (int y = y0; y <= y1; y++)
                    for (int x = x0; x <= x1; x++) fn(hash(x, y, z));
        };
        uint64_t touches = 0;
        for (uint32_t t = 0; t < nt; t++) for_cells(t, [&](uint32_t) { touches++; });
        uint32_t buckets = 1;
        while (buckets < touches && buckets < (1u << 24)) buckets <<= 1;
        mask = buckets - 1;
        bucket_off.assign(buckets + 1, 0);
        for (uint32_t t = 0; t < nt; t++) for_cells(t, [&](uint32_t h) { bucket_off[(h & mask) + 1]++; });
        for (uint32_t i = 0; i < buckets; i++) bucket_off[i+1] += bucket_off[i];
        bucket_tri.resize(bucket_off[buckets]);
        std::vector<uint32_t> fill(bucket_off.begin(), bucket_off.end() - 1);
        for (uint32_t t = 0; t < nt; t++) for_cells(t, [&](uint32_t h) { bucket_tri[fill[h & mask]++] = t; });
    }

    // Ericson, Real-Time Collision Detection 5.1.5.
    static Vec3 closest_on_tri(Vec3 q, Vec3 a, Vec3 b, Vec3 c) {
        Vec3 ab = b - a, ac = c - a, ap = q - a;
        float d1 = ab.dot(ap), d2 = ac.dot(ap);
        if (d1 <= 0.0f && d2 <= 0.0f) return a;
        Vec3 bp = q - b;
        float d3 = ab.dot(bp), d4 = ac.dot(bp);
        if (d3 >= 0.0f && d4 <= d3) return b;
        float vc = d1*d4 - d3*d2;
        if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) return a + ab * (d1 / (d1 - d3));
        Vec3 cp = q - c;
        float d5 = ab.dot(cp), d6 = ac.dot(cp);
        if (d6 >= 0.0f && d5 <= d6) return c;
        float vb = d5*d2 - d1*d6;
        if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) return a + ac * (d2 / (d2 - d6));
        float va = d3*d6 - d5*d4;
        if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
            return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
        float denom = 1.0f / (va + vb + vc);
        return a + ab * (vb * denom) + ac * (vc * denom);
    }

    // Nearest point on a reference tri FACING the same way as `nrm` (unit, or
    // zero to skip the test). The facing test is what keeps a vertex on one side
    // of a thin part — an ear, a fin, a lip — from snapping onto the other side,
    // which is closer than its own surface there. Returns false if nothing
    // qualifying lies within one cell.
    // skip (optional): tris flagged non-zero are invisible to the search.
    // tri_out (optional): which tri the closest point lies on.
    bool closest(Vec3 q, Vec3 nrm, Vec3& out, float& dist,
                 const std::vector<uint8_t>* skip = nullptr, uint32_t* tri_out = nullptr) const {
        if (empty()) return false;
        const bool check_facing = nrm.dot(nrm) > 0.25f;
        int cx = ci(q.x), cy = ci(q.y), cz = ci(q.z);
        float best = cell * cell;
        bool found = false;
        // Home cell first, then a neighbour only if its box lies closer than the
        // best hit so far: a tri nearer than `best` has its nearest point inside
        // a cell it was registered in, and that cell is that near too. Exact, and
        // most queries sit right on the surface, so the 26 neighbours mostly drop.
        // (Distances to the cell box per axis: 0 inside, else the gap.)
        const float fx = q.x * inv_cell - (float)cx, fy = q.y * inv_cell - (float)cy,
                    fz = q.z * inv_cell - (float)cz;   // 0..1 within the home cell
        auto gap = [&](int d, float f) { return d < 0 ? f * cell : d > 0 ? (1.0f - f) * cell : 0.0f; };
        for (int n = 0; n < 27; n++) {
            const int dx = n % 3 == 0 ? 0 : (n % 3 == 1 ? -1 : 1);
            const int dy = (n / 3) % 3 == 0 ? 0 : ((n / 3) % 3 == 1 ? -1 : 1);
            const int dz = n / 9 == 0 ? 0 : (n / 9 == 1 ? -1 : 1);
            const float gx = gap(dx, fx), gy = gap(dy, fy), gz = gap(dz, fz);
            if (gx*gx + gy*gy + gz*gz >= best) continue;
            const uint32_t h = hash(cx + dx, cy + dy, cz + dz) & mask;
            for (uint32_t j = bucket_off[h]; j < bucket_off[h+1]; j++) {
                uint32_t t = bucket_tri[j];
                if (skip && (*skip)[t]) continue;
                if (check_facing && this->nrm(t).dot(nrm) < 0.3f) continue;
                Vec3 c = closest_on_tri(q, v(t,0), v(t,1), v(t,2));
                Vec3 d = c - q;
                float d2 = d.dot(d);
                if (d2 < best) {
                    best = d2; out = c; found = true;
                    if (tri_out) *tri_out = t;
                }
            }
        }
        dist = std::sqrt(best);
        return found;
    }
};

// Signed distance along `dir` (unit) from q to the nearest reference tri that
// crosses the segment q ± dir·reach and faces the same way. A tri that the
// segment crosses was registered in every cell its AABB touches — including the
// one that holds the crossing point, which lies on the segment — so walking the
// segment's cells at half-cell steps sees every candidate: 2-4 cells instead of
// the 27 a closest-point search needs.
static bool raycast_ref(const RefSurface& ref, Vec3 q, Vec3 dir, float reach, float& t_out) {
    if (ref.empty()) return false;
    uint32_t seen[16]; int n_seen = 0;
    float best = reach;
    bool found = false;
    const int steps = (int)std::ceil(2.0f * reach * ref.inv_cell * 2.0f);
    for (int i = 0; i <= steps; i++) {
        Vec3 s = q + dir * (-reach + 2.0f * reach * (float)i / (float)std::max(1, steps));
        uint32_t h = RefSurface::hash(ref.ci(s.x), ref.ci(s.y), ref.ci(s.z)) & ref.mask;
        bool dup = false;
        for (int k = 0; k < n_seen; k++) if (seen[k] == h) { dup = true; break; }
        if (dup) continue;
        if (n_seen < 16) seen[n_seen++] = h;
        for (uint32_t j = ref.bucket_off[h]; j < ref.bucket_off[h+1]; j++) {
            uint32_t t = ref.bucket_tri[j];
            if (ref.nrm(t).dot(dir) < 0.3f) continue;     // wrong side of a thin part
            // Möller-Trumbore, two-sided in t.
            const Vec3 a = ref.v(t,0);
            Vec3 e1 = ref.v(t,1) - a, e2 = ref.v(t,2) - a;
            Vec3 pv = dir.cross(e2);
            float det = e1.dot(pv);
            if (std::fabs(det) < 1e-20f) continue;
            float inv = 1.0f / det;
            Vec3 tv = q - a;
            float u = tv.dot(pv) * inv;
            if (u < 0.0f || u > 1.0f) continue;
            Vec3 qv = tv.cross(e1);
            float w = dir.dot(qv) * inv;
            if (w < 0.0f || u + w > 1.0f) continue;
            float t_hit = e2.dot(qv) * inv;
            if (std::fabs(t_hit) < std::fabs(best)) { best = t_hit; found = true; }
        }
    }
    t_out = best;
    return found;
}

// Snap vertices [v_begin, v_end) that are free to move back onto the reference.
// Same eligibility as the smooth kernel (unpinned, touching the selection), and
// the same seam clamp, so a projected vert can't land in or across the seam band.
static uint32_t project_to_ref(Mesh& m, const RefSurface& ref,
                               const std::vector<uint32_t>& tri_selected,
                               const std::vector<uint32_t>& pinned,
                               float seam_tol, float max_step,
                               uint32_t v_begin, uint32_t v_end) {
    if (ref.empty()) return 0;
    uint32_t moved = 0;
    // Adjacency must be current: the fan check below is what stops a snap from
    // folding a neighbour flat, and a flat tri is later dropped by the mirror
    // step's degenerate filter — leaving a hole (measured: 8 open edges).
    if (m.vert_tri_offset.size() != (size_t)m.vertex_count() + 1) return 0;
    v_end = std::min(v_end, m.vertex_count());
    for (uint32_t v = v_begin; v < v_end; v++) {
        if (v < (uint32_t)pinned.size() && pinned[v]) continue;
        const uint32_t ts = m.vert_tri_offset[v], te = m.vert_tri_offset[v+1];
        bool any_sel = false;
        for (uint32_t j = ts; j < te; j++) {
            uint32_t t = m.vert_tri_list[j];
            if (t < (uint32_t)tri_selected.size() && tri_selected[t]) { any_sel = true; break; }
        }
        if (!any_sel) continue;
        Vec3 q = m.get_pos(v);
        Vec3 nrm(m.norm_x[v], m.norm_y[v], m.norm_z[v]);
        float nl = nrm.length();
        nrm = (nl > 1e-12f) ? nrm * (1.0f / nl) : Vec3(0, 0, 0);
        if (nl <= 1e-12f) continue;
        // Move along the normal only. A closest-point snap slides verts sideways
        // too: near a crease every vert on both walls finds the crease line as
        // its nearest point, and they pile up into needles and folds (measured:
        // 50x the needles, 700 open edges). Along the normal is the part that is
        // actually "sag"; the sideways part is spacing, which is the smooth's
        // job. No hit within max_step = implausible, leave the vert be.
        float h;
        if (!raycast_ref(ref, q, nrm, max_step, h)) continue;
        Vec3 c = q + nrm * h;
        if (seam_tol > 0.0f && std::fabs(q.x) >= seam_tol)   // keep non-seam verts out of the seam band
            c.x = (q.x < 0.0f ? -1.0f : 1.0f) * std::max(seam_tol, std::fabs(c.x));
        // Fan check: every incident tri must keep its facing and at least a
        // quarter of its projected area — rejects flips and near-flat slivers.
        bool fan_ok = true;
        for (uint32_t j = ts; j < te && fan_ok; j++) {
            uint32_t t = m.vert_tri_list[j];
            Vec3 p3[3], r3[3];
            for (int k = 0; k < 3; k++) {
                uint32_t u = m.indices[t*3+k];
                p3[k] = m.get_pos(u);
                r3[k] = (u == v) ? c : p3[k];
            }
            Vec3 nb = (p3[1] - p3[0]).cross(p3[2] - p3[0]);
            Vec3 na = (r3[1] - r3[0]).cross(r3[2] - r3[0]);
            if (na.dot(nb) < 0.25f * nb.dot(nb)) fan_ok = false;
        }
        if (!fan_ok) continue;
        m.pos_x[v] = c.x; m.pos_y[v] = c.y; m.pos_z[v] = c.z;
        moved++;
    }
    return moved;
}

// SDF merge counterpart of project_to_ref. The merge rebuilds the surface from
// a voxel grid, so anything finer than about a voxel is gone by construction,
// and the relax then reprojects onto that grid surface. Here the extracted
// surface is pulled back onto the source meshes it was voxelised from, along
// the normal only (same reasons as project_to_ref). The soup is borrowed, not
// copied. `accept` is the caller's say on whether a hit lies on the part of
// the soup that is actually the result's surface: at a join, each input's
// buried half is still in the soup, a voxel or less under the skin.
uint32_t snap_mesh_to_soup(Mesh& m, const std::vector<float>& pos,
                           const std::vector<uint32_t>& idx,
                           float cell, float max_step, bool snap,
                           const std::vector<uint8_t>* pinned, float seam_tol,
                           const std::function<bool(Vec3, Vec3)>& accept, float offset) {
    auto t0 = std::chrono::steady_clock::now();
    RefSurface ref;
    ref.build_borrowed(pos.data(), idx.data(), (uint32_t)(idx.size() / 3), cell);
    uint32_t moved = 0, refused = 0, borrowed = 0;
    // done: the vert snapped, or already sat on the source (a zero move is an answer too)
    std::vector<uint8_t> done(snap ? m.vertex_count() : 0, 0);
    const std::vector<float> px0 = snap ? m.pos_x : std::vector<float>(),
                             py0 = snap ? m.pos_y : std::vector<float>(),
                             pz0 = snap ? m.pos_z : std::vector<float>();
    // the fan check: every incident tri keeps its facing and a quarter of its area with v at c
    auto fan_ok = [&](uint32_t v, Vec3 c) {
        for (uint32_t j = m.vert_tri_offset[v]; j < m.vert_tri_offset[v+1]; j++) {
            uint32_t t = m.vert_tri_list[j];
            Vec3 p3[3], r3[3];
            for (int k = 0; k < 3; k++) {
                uint32_t u = m.indices[t*3+k];
                p3[k] = m.get_pos(u);
                r3[k] = (u == v) ? c : p3[k];
            }
            Vec3 nb = (p3[1] - p3[0]).cross(p3[2] - p3[0]);
            Vec3 na = (r3[1] - r3[0]).cross(r3[2] - r3[0]);
            if (na.dot(nb) < 0.25f * nb.dot(nb)) return false;
        }
        return true;
    };

    for (int pass = 0; snap && pass < 2; pass++) {
        // Fresh normals each pass: the second pass picks up verts whose fan
        // check failed the first time because a neighbour hadn't moved yet.
        m.build_adjacency();
        m.recompute_normals();
        const uint32_t vc = m.vertex_count();
        for (uint32_t v = 0; v < vc; v++) {
            if (done[v]) continue;
            if (pinned && v < (uint32_t)pinned->size() && (*pinned)[v]) continue;
            Vec3 q = m.get_pos(v);
            if (seam_tol > 0.0f && q.x < seam_tol) continue;   // mirror half: leave the seam column alone
            Vec3 nrm(m.norm_x[v], m.norm_y[v], m.norm_z[v]);
            float nl = nrm.length();
            if (nl <= 1e-12f) continue;
            nrm = nrm * (1.0f / nl);
            float h;
            if (!raycast_ref(ref, q, nrm, max_step, h)) continue;
            h += offset;                                   // aim for source + offset, not the source
            if (std::fabs(h) > max_step - offset) continue;
            if (std::fabs(h) < 1e-7f) { done[v] = 1; continue; }
            Vec3 c = q + nrm * h;
            if (!accept(c, nrm)) { refused++; continue; }
            if (seam_tol > 0.0f) c.x = std::max(seam_tol, c.x);
            if (!fan_ok(v, c)) continue;
            m.pos_x[v] = c.x; m.pos_y[v] = c.y; m.pos_z[v] = c.z;
            done[v] = 1;
            moved++;
        }
    }

    // A vert the snap left alone (ray missed, hit refused, fan check failed) stays on the
    // voxel surface while its neighbours jump to the source: where the merge sat most of a
    // voxel off (a nose tip, an eyelid), that's a step of up to a voxel between them, which
    // reads as blocks and then as streaks once Patch Layout lays quads over it (goggs nose,
    // 2026-12-04). It borrows its snapped neighbours' mean move instead, a ring a sweep, as
    // rebuild_wrap_level does; a borrowed move that would fold a tri is left out.
    if (snap) {
        const uint32_t vc = m.vertex_count();
        std::vector<uint32_t> todo;
        for (uint32_t v = 0; v < vc; v++) {
            if (done[v]) continue;
            if (pinned && v < (uint32_t)pinned->size() && (*pinned)[v]) continue;
            if (seam_tol > 0.0f && m.pos_x[v] < seam_tol) continue;
            todo.push_back(v);
        }
        std::vector<std::pair<uint32_t, Vec3>> got;
        for (int sweep = 0; sweep < 8 && !todo.empty(); sweep++) {
            got.clear();
            for (uint32_t v : todo) {
                Vec3 sum(0, 0, 0); int n = 0;
                for (uint32_t j = m.vert_tri_offset[v]; j < m.vert_tri_offset[v+1]; j++) {
                    const uint32_t t = m.vert_tri_list[j];
                    for (int k = 0; k < 3; k++) {
                        const uint32_t u = m.indices[t*3+k];
                        if (u == v || !done[u]) continue;
                        sum = sum + Vec3(m.pos_x[u] - px0[u], m.pos_y[u] - py0[u], m.pos_z[u] - pz0[u]);
                        n++;
                    }
                }
                if (n) got.push_back({v, sum * (1.0f / (float)n)});
            }
            if (got.empty()) break;
            std::vector<uint32_t> left;
            size_t gi = 0;
            for (uint32_t v : todo) {
                if (gi < got.size() && got[gi].first == v) {
                    Vec3 c = m.get_pos(v) + got[gi].second;
                    gi++;
                    if (seam_tol > 0.0f) c.x = std::max(seam_tol, c.x);
                    if (fan_ok(v, c)) {
                        m.pos_x[v] = c.x; m.pos_y[v] = c.y; m.pos_z[v] = c.z;
                        done[v] = 1; borrowed++;
                        continue;
                    }
                }
                left.push_back(v);
            }
            todo.swap(left);
        }
    }

    // DRIFT: tri centre to nearest same-facing source surface, % of a voxel.
    // Sampled (≤ 60k tris) — a 27-cell closest-point search over a dense
    // source is the expensive query, and the mean/p95 settle long before that.
    {
        m.build_adjacency();
        m.recompute_normals();
        std::vector<float> dists;
        const uint32_t tc = m.tri_count();
        const uint32_t stride = std::max(1u, tc / 60000u);
        dists.reserve(tc / stride + 1);
        for (uint32_t t = 0; t < tc; t += stride) {
            Vec3 a = m.get_pos(m.indices[t*3]), b = m.get_pos(m.indices[t*3+1]),
                 c = m.get_pos(m.indices[t*3+2]);
            Vec3 n = (b - a).cross(c - a);
            float nl = n.length();
            if (nl < 1e-20f) continue;
            Vec3 cp; float d;
            n = n * (1.0f / nl);
            if (ref.closest((a + b + c) * (1.0f / 3.0f) - n * offset, n, cp, d)) dists.push_back(d);
        }
        if (!dists.empty()) {
            std::sort(dists.begin(), dists.end());
            double sum = 0.0;
            for (float d : dists) sum += d;
            const float pct = 100.0f / cell;
            std::printf("[sdf] DRIFT from source (keep-detail %s): mean %.1f%%  p95 %.1f%%  "
                        "max %.0f%% of voxel  over %zu sampled faces\n",
                        snap ? "ON" : "OFF",
                        (float)(sum / dists.size()) * pct,
                        dists[dists.size() * 95 / 100] * pct,
                        dists.back() * pct, dists.size());
        }
    }
    std::printf("[sdf] snap to source: %u tris indexed, %u moves, %u refused at joins, %u borrowed from neighbours (%.0f ms)%s\n",
                ref.nt, moved, refused, borrowed,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(),
                snap ? "" : " - keep-detail OFF, measuring only");
    return moved;
}

float thin_skin_share(const std::vector<float>& pos, const std::vector<uint32_t>& idx,
                      float reach, float& open_ratio) {
    open_ratio = 0.0f;
    const uint32_t nt = (uint32_t)(idx.size() / 3);
    if (nt == 0 || !(reach > 0.0f)) return 0.0f;
    RefSurface ref;
    ref.build_borrowed(pos.data(), idx.data(), nt, reach);

    // Area-weighted over a sample of faces: the share settles long before 20k rays.
    // The ray filter wants faces looking the same way as the ray, so casting along
    // -n ignores the face itself and finds the layer that backs it. h <= 0 is a
    // wall across open air, which isn't thinness.
    const uint32_t stride = std::max(1u, nt / 20000u);
    double area = 0.0, sampled = 0.0, thin = 0.0;
    for (uint32_t t = 0; t < nt; t++) {
        const Vec3 a = ref.v(t,0), b = ref.v(t,1), c = ref.v(t,2);
        const Vec3 n = (b - a).cross(c - a);
        const float l = n.length();
        area += 0.5 * l;
        if (t % stride != 0 || !(l > 1e-20f)) continue;
        sampled += 0.5 * l;
        float h;
        if (raycast_ref(ref, (a + b + c) * (1.0f / 3.0f), n * (-1.0f / l), reach, h) && h > 0.0f)
            thin += 0.5 * l;
    }

    // Open edges: used by one tri only. Sorted keys, not hashed (32-bit WASM heap).
    std::vector<uint64_t> edges;
    edges.reserve((size_t)nt * 3);
    for (uint32_t t = 0; t < nt; t++)
        for (uint32_t k = 0; k < 3; k++) {
            const uint64_t a = idx[t*3 + k], b = idx[t*3 + (k+1)%3];
            edges.push_back(a < b ? (a << 32 | b) : (b << 32 | a));
        }
    std::sort(edges.begin(), edges.end());
    double open_len = 0.0;
    for (size_t i = 0; i < edges.size(); ) {
        size_t j = i + 1;
        while (j < edges.size() && edges[j] == edges[i]) j++;
        if (j - i == 1) {
            const float* a = &pos[3 * (size_t)(edges[i] >> 32)];
            const float* b = &pos[3 * (size_t)(uint32_t)edges[i]];
            open_len += (Vec3(a[0], a[1], a[2]) - Vec3(b[0], b[1], b[2])).length();
        }
        i = j;
    }
    if (area > 0.0) open_ratio = (float)(open_len / std::sqrt(area));
    return sampled > 0.0 ? (float)(thin / sampled) : 0.0f;
}

bool mirror_shape_matches(const Mesh& m, float& worst) {
    worst = 0.0f;
    const uint32_t vc = m.vertex_count(), tc = m.tri_count();
    if (vc == 0 || tc == 0) return false;
    const float edge = compute_mean_edge_length(m);
    if (!(edge > 0.0f)) return false;
    RefSurface ref;
    ref.build(m, std::vector<uint8_t>(tc, 1), edge);
    // Two sides sculpted alike but triangulated apart sit a fraction of an edge from each other, a little more over
    // creases. So: nothing a whole edge off, and next to nothing half an edge off.
    const uint32_t stride = std::max(1u, vc / 400000u);
    uint32_t n = 0, half_off = 0;
    for (uint32_t v = 0; v < vc; v += stride) {
        if (m.vert_tri_offset.size() > v + 1 && m.vert_tri_offset[v] == m.vert_tri_offset[v + 1]) continue;   // no triangle uses it
        const Vec3 p = m.get_pos(v);
        Vec3 q; float d = 0.0f;
        n++;
        if (!ref.closest(Vec3(-p.x, p.y, p.z), Vec3(0, 0, 0), q, d)) { worst = 1.0f; return false; }
        worst = std::max(worst, d / edge);
        if (d > 0.5f * edge) half_off++;
    }
    return (double)half_off <= 0.001 * n;
}

// Which soup vertex each vertex of m should take its paint from. Nearest VERTEX
// alone gets joins wrong: a coarse input's vertices sit far apart, so a point on
// its surface near the crease is often closer to a dense neighbour's vertex across
// the crease — or to that neighbour's buried half underneath — and takes the wrong
// colour in a fringe several voxels wide. So: the closest same-facing soup TRI
// whose centre `accept` puts on the result's skin, then that tri's nearest corner
// (a single source keeps paint crisp and lets every paint layer carry by the same
// pick). UINT32_MAX = no skin tri within a voxel; the caller falls back.
void pick_soup_sources(const Mesh& m, const std::vector<float>& pos,
                       const std::vector<uint32_t>& idx, float cell,
                       const std::function<bool(Vec3, Vec3)>& accept,
                       std::vector<uint32_t>& pick, float inset) {
    auto t0 = std::chrono::steady_clock::now();
    const uint32_t vc = m.vertex_count();
    pick.assign(vc, UINT32_MAX);
    RefSurface ref;
    ref.build_borrowed(pos.data(), idx.data(), (uint32_t)(idx.size() / 3), cell);
    if (ref.empty() || m.norm_x.size() < vc) return;

    // Skin test once per tri, not per candidate: two field samples each.
    std::vector<uint8_t> buried(ref.nt, 0);
    uint32_t n_buried = 0;
    for (uint32_t t = 0; t < ref.nt; t++) {
        Vec3 n = ref.nrm(t);
        if (n.dot(n) < 0.25f) { buried[t] = 1; n_buried++; continue; }
        Vec3 c = (ref.v(t,0) + ref.v(t,1) + ref.v(t,2)) * (1.0f / 3.0f);
        if (!accept(c, n)) { buried[t] = 1; n_buried++; }
    }

    uint32_t hits = 0;
    for (uint32_t v = 0; v < vc; v++) {
        Vec3 q = m.get_pos(v);
        Vec3 nrm(m.norm_x[v], m.norm_y[v], m.norm_z[v]);
        float nl = nrm.length();
        if (nl <= 1e-12f) continue;
        Vec3 cp; float d; uint32_t t = UINT32_MAX;
        nrm = nrm * (1.0f / nl);
        if (!ref.closest(q - nrm * inset, nrm, cp, d, &buried, &t)) continue;
        uint32_t bestk = 0; float bd = std::numeric_limits<float>::max();
        for (int k = 0; k < 3; k++) {
            Vec3 e = ref.v(t,k) - cp;
            float d2 = e.dot(e);
            if (d2 < bd) { bd = d2; bestk = (uint32_t)k; }
        }
        pick[v] = idx[t*3 + bestk];
        hits++;
    }
    std::printf("[sdf] paint pick: %u/%u verts from skin tris (%u of %u soup tris buried), "
                "rest nearest-vertex (%.0f ms)\n",
                hits, vc, n_buried, ref.nt,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

// Barycentric weights of p (projected onto the tri's plane) in a,b,c. Unclamped:
// a point outside the tri gets negative weights, i.e. the tri's UV map extended.
static bool tri_bary(Vec3 p, Vec3 a, Vec3 b, Vec3 c, float w[3]) {
    Vec3 e0 = b - a, e1 = c - a, ep = p - a;
    float d00 = e0.dot(e0), d01 = e0.dot(e1), d11 = e1.dot(e1);
    float d20 = ep.dot(e0), d21 = ep.dot(e1);
    float den = d00 * d11 - d01 * d01;
    if (!(std::fabs(den) > 1e-30f)) return false;
    w[1] = (d11 * d20 - d01 * d21) / den;
    w[2] = (d00 * d21 - d01 * d20) / den;
    w[0] = 1.0f - w[1] - w[2];
    return true;
}

void transfer_uv(Mesh& dst, const std::vector<float>& src_pos,
                 const std::vector<uint32_t>& src_idx,
                 const std::vector<float>& src_uv, float cell,
                 const std::vector<uint8_t>* skip, std::vector<uint32_t>* tri_island,
                 const std::vector<float>* src_nrm, std::vector<float>* dst_nrm, float inset,
                 std::vector<uint8_t>* tri_filled) {
    auto t0 = std::chrono::steady_clock::now();
    const uint32_t snt = (uint32_t)(src_idx.size() / 3);
    const uint32_t tc = dst.tri_count(), vc = dst.vertex_count();
    dst.uv.assign((size_t)tc * 6, 0.0f);
    if (tri_island) tri_island->assign(tc, UINT32_MAX);
    if (tri_filled) tri_filled->assign(tc, 0);
    if (dst_nrm) {
        dst_nrm->resize((size_t)vc * 3);
        for (uint32_t v = 0; v < vc; v++) {
            (*dst_nrm)[3*v] = dst.norm_x[v]; (*dst_nrm)[3*v+1] = dst.norm_y[v]; (*dst_nrm)[3*v+2] = dst.norm_z[v];
        }
    }
    if (snt == 0 || src_uv.size() != (size_t)snt * 6 || tc == 0) return;

    // Source UV islands: two tris sharing an edge are one island when both
    // shared corners carry the same UV on each side (the source is welded, so a
    // UV seam is an edge whose corners disagree). Edges sorted by key, not hashed:
    // millions of tris, 32-bit WASM heap.
    std::vector<uint32_t> island(snt);
    {
        for (uint32_t t = 0; t < snt; t++) island[t] = t;
        auto root = [&](uint32_t x) { while (island[x] != x) x = island[x] = island[island[x]]; return x; };
        std::vector<std::pair<uint64_t, uint32_t>> edges;   // (edge key, tri*3 + k)
        edges.reserve((size_t)snt * 3);
        for (uint32_t t = 0; t < snt; t++)
            for (uint32_t k = 0; k < 3; k++) {
                uint64_t a = src_idx[t*3 + k], b = src_idx[t*3 + (k+1)%3];
                edges.push_back({ a < b ? (a << 32 | b) : (b << 32 | a), t*3 + k });
            }
        std::sort(edges.begin(), edges.end());
        auto corner_uv = [&](uint32_t t, uint32_t v, float& u, float& w) {
            for (int k = 0; k < 3; k++)
                if (src_idx[t*3 + k] == v) { u = src_uv[t*6 + 2*k]; w = src_uv[t*6 + 2*k + 1]; return; }
        };
        for (size_t i = 0; i + 1 < edges.size(); i++) {
            if (edges[i].first != edges[i+1].first) continue;
            uint32_t ta = edges[i].second / 3, tb = edges[i+1].second / 3;
            uint32_t va = (uint32_t)(edges[i].first >> 32), vb = (uint32_t)edges[i].first;
            float au, av, bu, bv, au2, av2, bu2, bv2;
            corner_uv(ta, va, au, av); corner_uv(tb, va, bu, bv);
            corner_uv(ta, vb, au2, av2); corner_uv(tb, vb, bu2, bv2);
            const float eps = 1e-6f;
            if (std::fabs(au - bu) < eps && std::fabs(av - bv) < eps &&
                std::fabs(au2 - bu2) < eps && std::fabs(av2 - bv2) < eps)
                island[root(ta)] = root(tb);
        }
        for (uint32_t t = 0; t < snt; t++) island[t] = root(t);
    }

    RefSurface ref;
    ref.build_borrowed(src_pos.data(), src_idx.data(), snt, cell);
    auto src_v = [&](uint32_t t, int k) { return ref.v(t, k); };
    auto map_uv = [&](uint32_t t, Vec3 p, float& u, float& v) {
        float w[3];
        if (!tri_bary(p, src_v(t,0), src_v(t,1), src_v(t,2), w)) { w[0] = 1.0f; w[1] = w[2] = 0.0f; }
        const float* s = &src_uv[(size_t)t * 6];
        u = w[0]*s[0] + w[1]*s[2] + w[2]*s[4];
        v = w[0]*s[1] + w[1]*s[3] + w[2]*s[5];
    };
    // Nearest same-facing source tri, then any-facing, else none; skipped tris
    // only when nothing else is in reach.
    auto nearest = [&](Vec3 q, Vec3 n, Vec3& cp) {
        float d; uint32_t t = UINT32_MAX;
        q = q - n * inset;
        if (ref.closest(q, n, cp, d, skip, &t) || ref.closest(q, Vec3(0, 0, 0), cp, d, skip, &t))
            return t;
        if (skip && !ref.closest(q, n, cp, d, nullptr, &t)) ref.closest(q, Vec3(0, 0, 0), cp, d, nullptr, &t);
        return t;
    };

    // One lookup per vertex (a vertex is shared by ~6 corners), its own UV off
    // the closest point — exact wherever the vertex sits on the source.
    std::vector<uint32_t> vtri(vc, UINT32_MAX);
    std::vector<float> vuv((size_t)vc * 2, 0.0f);
    for (uint32_t v = 0; v < vc; v++) {
        Vec3 n(0, 0, 0);
        if (v < dst.norm_x.size()) {
            n = Vec3(dst.norm_x[v], dst.norm_y[v], dst.norm_z[v]);
            float l = n.length();
            n = l > 1e-12f ? n * (1.0f / l) : Vec3(0, 0, 0);
        }
        Vec3 cp;
        uint32_t t = nearest(dst.get_pos(v), n, cp);
        if (t == UINT32_MAX) continue;
        vtri[v] = t;
        map_uv(t, cp, vuv[2*v], vuv[2*v + 1]);
        if (src_nrm && dst_nrm) {
            float w[3];
            if (!tri_bary(cp, src_v(t,0), src_v(t,1), src_v(t,2), w)) { w[0] = 1.0f; w[1] = w[2] = 0.0f; }
            Vec3 sn(0, 0, 0);
            for (int k = 0; k < 3; k++) {
                const float* c = &(*src_nrm)[3 * (size_t)src_idx[t*3 + k]];
                sn += Vec3(c[0], c[1], c[2]) * w[k];
            }
            const float sl = sn.length();
            if (sl > 1e-6f) {
                (*dst_nrm)[3*v] = sn.x / sl; (*dst_nrm)[3*v+1] = sn.y / sl; (*dst_nrm)[3*v+2] = sn.z / sl;
            }
        }
    }

    // Per tri: the island under its centre decides (a seam vertex's own lookup
    // picks either side at random, the centre doesn't). Corners whose lookup
    // landed on that island keep it; the rest read the centre tri at their nearest
    // point, so the whole tri stays on one island (a hairline at seams, never a smear).
    uint32_t misses = 0, extended = 0;
    std::vector<uint32_t> owner(tc, UINT32_MAX);   // source tri each dst tri read
    for (uint32_t t = 0; t < tc; t++) {
        uint32_t vi[3] = { dst.indices[t*3], dst.indices[t*3+1], dst.indices[t*3+2] };
        Vec3 p[3] = { dst.get_pos(vi[0]), dst.get_pos(vi[1]), dst.get_pos(vi[2]) };
        Vec3 n = (p[1] - p[0]).cross(p[2] - p[0]);
        float nl = n.length();
        n = nl > 1e-20f ? n * (1.0f / nl) : Vec3(0, 0, 0);
        Vec3 cp;
        uint32_t ct = nearest((p[0] + p[1] + p[2]) * (1.0f / 3.0f), n, cp);
        float* out = &dst.uv[(size_t)t * 6];
        owner[t] = ct;
        if (ct == UINT32_MAX) {
            misses++;
            if (tri_filled) (*tri_filled)[t] = 1;
            for (int k = 0; k < 3; k++) { out[2*k] = vuv[2*vi[k]]; out[2*k+1] = vuv[2*vi[k]+1]; }
            continue;
        }
        for (int k = 0; k < 3; k++) {
            uint32_t kt = vtri[vi[k]];
            if (kt != UINT32_MAX && island[kt] == island[ct]) {
                out[2*k] = vuv[2*vi[k]]; out[2*k+1] = vuv[2*vi[k]+1];
            } else {
                // Clamped to the tri it read: running its map on past its edges can land
                // in empty texture, which showed as black specks along seams.
                float w[3];
                if (!tri_bary(p[k], src_v(ct,0), src_v(ct,1), src_v(ct,2), w)) { w[0] = 1.0f; w[1] = w[2] = 0.0f; }
                float sum = 0.0f;
                for (int q = 0; q < 3; q++) { w[q] = std::max(0.0f, w[q]); sum += w[q]; }
                for (int q = 0; q < 3; q++) w[q] = sum > 0.0f ? w[q] / sum : 1.0f / 3.0f;
                const float* st = &src_uv[(size_t)ct * 6];
                out[2*k]   = w[0]*st[0] + w[1]*st[2] + w[2]*st[4];
                out[2*k+1] = w[0]*st[1] + w[1]*st[3] + w[2]*st[5];
                extended++;
            }
        }
    }
    // Tris with no source in reach (a hole the SDF merge closed): grow in from
    // the edge, a ring per pass, each taking its neighbour's UV at the vertex they
    // share, so a patch shows the colour around its rim rather than a stray texel.
    uint32_t filled = 0;
    if (misses > 0 && dst.vert_tri_offset.size() == (size_t)vc + 1) {
        std::vector<std::pair<uint32_t, uint32_t>> ring;   // (tri, neighbour it copies)
        std::vector<uint32_t> ring_v;                      // the vertex they share
        for (int pass = 0; pass < 256; pass++) {
            ring.clear(); ring_v.clear();
            for (uint32_t t = 0; t < tc; t++) {
                if (owner[t] != UINT32_MAX) continue;
                for (int k = 0; k < 3 && (ring.empty() || ring.back().first != t); k++) {
                    const uint32_t v = dst.indices[t*3 + k];
                    for (uint32_t j = dst.vert_tri_offset[v]; j < dst.vert_tri_offset[v+1]; j++) {
                        const uint32_t nb = dst.vert_tri_list[j];
                        if (owner[nb] == UINT32_MAX) continue;
                        ring.push_back({ t, nb }); ring_v.push_back(v);
                        break;
                    }
                }
            }
            if (ring.empty()) break;
            for (size_t i = 0; i < ring.size(); i++) {
                const uint32_t t = ring[i].first, nb = ring[i].second;
                int kn = 0;
                while (kn < 2 && dst.indices[nb*3 + kn] != ring_v[i]) kn++;
                for (int k = 0; k < 3; k++) {
                    dst.uv[(size_t)t*6 + 2*k]     = dst.uv[(size_t)nb*6 + 2*kn];
                    dst.uv[(size_t)t*6 + 2*k + 1] = dst.uv[(size_t)nb*6 + 2*kn + 1];
                }
                owner[t] = owner[nb];
            }
            filled += (uint32_t)ring.size();
        }
    }
    if (tri_island)
        for (uint32_t t = 0; t < tc; t++)
            (*tri_island)[t] = owner[t] == UINT32_MAX ? UINT32_MAX : island[owner[t]];
    std::printf("[uv] transfer: %u tris from %u source tris, %u corners extended across "
                "a seam, %u tris with no source in reach, %u of them filled from the rim (%.0f ms)\n",
                tc, snt, extended, misses, filled,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

// ---------------------------------------------------------------------------
// Top-level entry point
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// The remesh as a job that spans frames, one step per frame (setup, each outer
// iteration, drift, mirror), so the window keeps drawing and the progress bar
// moves. It works on a private copy of the mesh: between steps the app keeps
// rendering and reading the old one, and only the last step hands the result
// back. Members keep the names the single-function remesh gave its locals.
// ---------------------------------------------------------------------------
struct RemeshJob {
    static constexpr int SUPPORT_RINGS = 2;
    Mesh*          out_mesh;
    MultiresStack& stack;
    ComputeState*  cs;
    Mesh           mesh;              // the work copy
    float target_edge_length = 0.0f, detail = 1.0f;
    float density_coarse_mult = 2.0f, density_fine_mult = 0.5f;
    int   iterations = 10;
    // Rebuild levels: the base must land near this many tris, or the top level (base
    // x 4^levels) misses the original's count by the same factor. A big coarsening
    // collapses most of the mesh in the first pass, then only a few hundred verts a
    // pass, so while it is still over, the loop runs on past `iterations` (to 3x).
    uint32_t target_tris = 0;
    bool  keep_detail = true;
    bool  mirror = true;

    RemeshResult r;
    std::chrono::steady_clock::time_point t0;
    float high = 0.0f, low = 0.0f, seam_tol = 0.0f, select_target = 0.0f;
    bool  detail_offset = false, adaptive = false, using_mask = false;
    EdgeTable et;
    std::vector<float>  target_len;   // per-vert target edge; empty = uniform
    std::vector<float>* tlen = nullptr;
    std::vector<uint32_t> tri_selected, pinned;
    std::vector<float>    sel_mask, smooth_weights;
    uint32_t raw_selected = 0, total_selected = 0;
    uint32_t refusals_at_start = 0;   // gpu::dispatch_refusals() when setup began
    RefSurface ref;
    bool carrying = false;            // paint layers are in their dense carry form
    // Textured mesh: the surface as it came in, for transfer_uv at the end (the
    // edge ops don't carry per-corner UVs; a lookup after is simpler and exact).
    std::vector<float>    uv_src_pos, uv_src, uv_src_nrm;   // nrm: only with a normal map
    std::vector<uint32_t> uv_src_idx;
    void carry_uv();

    int stage = 0;                    // 0 setup, 1 iterating, 2 drift, 3 mirror, 4 done
    int iter = 0, iters_done = 0;
    double t_split = 0.0, t_collapse = 0.0, t_flip = 0.0, t_rebuild = 0.0, t_project = 0.0;

    RemeshJob(Mesh& m, MultiresStack& st, ComputeState* c)
        : out_mesh(&m), stack(st), cs(c), mesh(m) {}
    ~RemeshJob() {
        if (carrying) paint_layers_end_carry(mesh.paint_layers, mesh.vertex_count());
    }
    static std::chrono::steady_clock::time_point tick() { return std::chrono::steady_clock::now(); }
    static double since(std::chrono::steady_clock::time_point a) {
        return std::chrono::duration<double, std::milli>(
                   std::chrono::steady_clock::now() - a).count();
    }

    bool setup();          // false = finished already (error, or nothing to do)
    bool step();
    void finish_drift();
    void finish_mirror();
    void apply_mask_pins();
    void compute_weights_cpu();
    void rebuild_all();
    void rebuild_after_flip();
    void rebuild_after_smooth();
};

bool RemeshJob::setup() {
    r.old_verts = mesh.vertex_count();
    r.old_tris  = mesh.tri_count();

    // --- Entry validation ---
    // Every bail below leaves `mesh` untouched and reports through r.error,
    // which main.cpp already prints + toasts. Without these the first cs->
    // call was a null deref on a compute-less device (main.cpp passes nullptr
    // there), and r.error — the only thing the failure toast has to say —
    // was never written by anyone.
    if (cs == nullptr || !cs->supported) {
        r.error = "GPU compute unavailable - remesh needs a compute-capable device";
        std::printf("[remesh] abort: %s\n", r.error.c_str());
        return false;
    }
    if (r.old_verts == 0 || r.old_tris == 0) {
        r.error = "mesh is empty";
        std::printf("[remesh] abort: %s\n", r.error.c_str());
        return false;
    }
    if (mesh.indices.size() % 3 != 0) {
        r.error = "index buffer is not a whole number of triangles";
        std::printf("[remesh] abort: %s (%zu indices)\n",
                    r.error.c_str(), mesh.indices.size());
        return false;
    }
    {
        // One linear scan for out-of-range indices. Everything downstream
        // indexes pos_*/mask/pinned raw, so a single bad index is a silent
        // OOB read that only surfaces later as garbage geometry.
        uint32_t bad = INVALID;
        for (uint32_t idx : mesh.indices)
            if (idx >= r.old_verts) { bad = idx; break; }
        if (bad != INVALID) {
            r.error = "index buffer references out-of-range vertices";
            std::printf("[remesh] abort: %s (index %u >= %u verts)\n",
                        r.error.c_str(), bad, r.old_verts);
            return false;
        }
    }

    {
        // Every per-tri / per-vert kernel goes through gpu::dispatch_1d, which folds a
        // count past the per-dimension limit into rows, so this only trips on a mesh
        // past ~1e12 tris. It stays as the cheap guard in front of the flip repair
        // and the edge table; the refusal check after the select pass is the net.
        uint32_t gx = 0, gy = 0;
        const uint32_t most = std::max(r.old_tris, r.old_verts);
        if (!gpu::grid_1d((most + 255u) / 256u, gx, gy)) {
            r.error = "mesh too big for one GPU pass on this device";
            std::printf("[remesh] abort: %s (%u tris)\n", r.error.c_str(), r.old_tris);
            return false;
        }
    }
    refusals_at_start = gpu::dispatch_refusals();

    t0 = std::chrono::steady_clock::now();

    if (mesh.texture && mesh.has_uv()) {
        const uint32_t vc = mesh.vertex_count();
        uv_src_pos.resize((size_t)vc * 3);
        for (uint32_t v = 0; v < vc; v++) {
            Vec3 p = mesh.get_pos(v);
            uv_src_pos[3*v] = p.x; uv_src_pos[3*v+1] = p.y; uv_src_pos[3*v+2] = p.z;
        }
        uv_src_idx = mesh.indices;
        uv_src = mesh.uv;
        if (mesh.normal_map) mesh.map_normals_now(uv_src_nrm);
    }

    // Ensure adjacency is built
    if (mesh.vert_tri_offset.empty()) mesh.build_adjacency();

    // Compute target edge length from mean if auto. A target given outright (Rebuild
    // levels asks for a base several levels coarser) reworks the whole mesh, like the
    // detail offset below: the stretched-only test would otherwise select nothing.
    const bool explicit_target = target_edge_length > 0.0f;
    if (target_edge_length <= 0.0f)
        target_edge_length = compute_mean_edge_length(mesh);
    // Tri count goes as 1/edge², so a count multiplier is an edge divisor of √x.
    detail = std::min(4.0f, std::max(0.25f, detail));
    detail_offset = std::fabs(detail - 1.0f) > 0.01f;
    if (detail_offset) {
        // 0.87: aiming the 0.8-1.4 band at the input's mean edge settles ~15%
        // LONGER on average — measured 0.74x/0.76x the promised count at x0.5/x2
        // on a 328k-tri sculpt. √0.75 ≈ 0.87 makes the slider's number the count.
        target_edge_length *= 0.87f / std::sqrt(detail);
        std::printf("[remesh] detail x%.2f: target edge %.4f\n", detail, target_edge_length);
    }

    high = 1.4f * target_edge_length;
    low  = 0.8f * target_edge_length;   // canonical 4/3:4/5 band (was 0.6 — too wide, left fine tris)
    // No mirror = no seam: at 0 every "is this vert on the seam" test is false, and
    // the tests of which side of x=0 a vert is on check for 0 themselves.
    seam_tol = mirror ? std::max(1e-5f, target_edge_length * 0.01f) : 0.0f;

    // Repair brush-induced flipped tris before the edge ops can amplify them.
    repair_flipped_tris(mesh, seam_tol);

    // Build edge table
    et.build(mesh);

    // ---- Adaptive sizing (spec §4): painted density field → per-vertex
    // target edge length. The field maps log-space (edge lengths are
    // multiplicative): density 0 → L_base×coarse_mult, 1 → L_base×fine_mult,
    // 0.5 → exactly L_base when coarse×fine == 1. Empty field = uniform path,
    // byte-identical to before the feature existed.
    adaptive = !mesh.density.empty() &&
                          density_coarse_mult != density_fine_mult;
    if (adaptive) {
        const float lc = std::log(std::max(0.01f, density_coarse_mult));
        const float lf = std::log(std::max(0.01f, density_fine_mult));
        const uint32_t vc = mesh.vertex_count();
        target_len.resize(vc);
        for (uint32_t v = 0; v < vc; v++) {
            float d = (v < (uint32_t)mesh.density.size()) ? mesh.density[v] : 0.5f;
            d = std::min(1.0f, std::max(0.0f, d));
            target_len[v] = target_edge_length * std::exp(lc + d * (lf - lc));
        }
        // Gradient limiting (spec §4.2, required): a hard green→red boundary
        // is a 4× target jump on one edge — walls of degenerate transition
        // tris. Sweep the WORKING COPY (the paint itself is never mutated)
        // until no adjacent pair exceeds factor g; this manufactures the
        // yellow buffer bands automatically. Denser (shorter) side wins.
        static constexpr float GRADE_G = 1.3f;
        int sweeps = 0;
        for (; sweeps < 64; sweeps++) {
            bool changed = false;
            for (const auto& e : et.edges) {
                if (e.dead) continue;
                float& la = target_len[e.v0];
                float& lb = target_len[e.v1];
                if (la > GRADE_G * lb)      { la = GRADE_G * lb; changed = true; }
                else if (lb > GRADE_G * la) { lb = GRADE_G * la; changed = true; }
            }
            if (!changed) break;
        }
        std::printf("[remesh] adaptive: density field drives sizing "
                    "(coarse x%.2f, fine x%.2f), graded in %d sweeps\n",
                    density_coarse_mult, density_fine_mult, sweeps);
    }
    tlen = adaptive ? &target_len : nullptr;

    // With a painted field every tri is a sizing candidate (its local band
    // decides what happens) — the stretched-only heuristic would skip painted
    // regions whose edges look fine against the GLOBAL target. target 0 ⇒ the
    // select kernel flags everything.
    // An offset target is the same story: the stretched-only test flags edges
    // LONGER than the target, so a coarser target would select almost nothing
    // and a coarse remesh would do nothing at all. The whole mesh is in play.
    select_target = (adaptive || detail_offset || explicit_target) ? 0.0f : target_edge_length;

    // Decide selection strategy: mask-driven or auto-detect.
    // tri_selected mirrors remesh_trisel_ssbo on GPU; we only readback when CPU
    // consumers (split/collapse/flip, counts) need it.
    // A cleared mask keeps its (all-zero) array: that's no mask, or it would select the whole mesh.
    using_mask = std::any_of(mesh.mask.begin(), mesh.mask.end(), [](float x) { return x >= 0.5f; });

    // Selection mask, binarized once at entry and maintained across topology ops
    // (split appends with an AND rule, compact_mesh remaps). Selection is driven
    // by THIS instead of live mask values: split midpoints get averaged mask
    // values that drift across the 0.5 threshold, which made the core border —
    // and with it the pinned set — churn on every rebuild.
    if (using_mask) {
        sel_mask.resize(mesh.mask.size());
        for (size_t i = 0; i < mesh.mask.size(); i++)
            sel_mask[i] = (mesh.mask[i] >= 0.5f) ? 1.0f : 0.0f;
    }

    // GPU grow_selection / mirror_selection need adjacency on GPU; upload before select.
    cs->upload_adjacency(mesh.vert_tri_offset.data(),
                         (uint32_t)mesh.vert_tri_offset.size(),
                         mesh.vert_tri_list.data(),
                         (uint32_t)mesh.vert_tri_list.size());

    if (using_mask) {
        cs->dispatch_select_unmasked(mesh.vertex_count(), mesh.tri_count(),
            mesh.indices.data(),
            sel_mask.data(), (uint32_t)sel_mask.size());
        cs->dispatch_grow_selection(mesh.vertex_count(), mesh.tri_count(), SUPPORT_RINGS);
    } else {
        cs->dispatch_select_stretched(mesh.vertex_count(), mesh.tri_count(),
            mesh.indices.data(),
            mesh.pos_x.data(), mesh.pos_y.data(), mesh.pos_z.data(),
            select_target);
    }

    // For both paths, readback once so CPU can count + drive split/collapse/flip.
    cs->readback_trisel(mesh.tri_count(), tri_selected);

    // A refused dispatch leaves the selection buffer zero, which reads exactly like
    // "nothing is stretched". At 36.7M tris on Intel GL that reported "nothing to do"
    // after 15 s; say what happened instead.
    if (gpu::dispatch_refusals() != refusals_at_start) {
        r.error = "the GPU refused the selection pass (mesh too big for this device)";
        std::printf("[remesh] abort: %s\n", r.error.c_str());
        return false;
    }

    // Count before growing (non-mask path grows later)
    raw_selected = 0;
    for (uint32_t b : tri_selected) if (b) raw_selected++;

    if (raw_selected == 0) {
        auto t1 = std::chrono::steady_clock::now();
        r.elapsed_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        r.new_verts = mesh.vertex_count();
        r.new_tris  = mesh.tri_count();
        r.selected_tris = 0;
        r.success = true;
        std::printf("[remesh] no stretched triangles found, nothing to do (%.1f ms)\n",
                    r.elapsed_ms);
        return false;
    }

    // From here the mesh is rebuilt. Stored paint layers ride along dense, cut to this
    // level's verts (a prefix of the finer levels'), and every colour step below
    // repeats on them; they pack again for the new topology on the way out.
    paint_layers_begin_carry(mesh.paint_layers, mesh.vertex_count());
    carrying = true;   // ended by finish_mirror()

    // Non-mask path: grow for smooth transition (on GPU).
    if (!using_mask) {
        cs->dispatch_grow_selection(mesh.vertex_count(), mesh.tri_count(), 8);
    }

    // Mirror the selection for symmetry (skip if no mirror map).
    if (mirror && !mesh.mirror_x_map.empty())
        cs->dispatch_mirror_selection(mesh.vertex_count(), mesh.tri_count());

    // Final readback after grow + mirror — CPU now has the authoritative selection.
    cs->readback_trisel(mesh.tri_count(), tri_selected);

    total_selected = 0;
    for (uint32_t b : tri_selected) if (b) total_selected++;
    r.selected_tris = total_selected;

    // Reference copy of the surface the remesh may touch: the selection plus a
    // 4-ring margin (later reselections can reach a little past the first one).
    // Built in both modes — the drift readout at the end needs it either way.
    {
        auto tr = std::chrono::steady_clock::now();
        const uint32_t vc = mesh.vertex_count(), tc = mesh.tri_count();
        std::vector<uint8_t> keep(tc, 0), vmark(vc, 0);
        for (uint32_t t = 0; t < tc && t < (uint32_t)tri_selected.size(); t++)
            if (tri_selected[t]) keep[t] = 1;
        for (int ring = 0; ring < 4; ring++) {
            for (uint32_t t = 0; t < tc; t++)
                if (keep[t]) for (int k = 0; k < 3; k++) vmark[mesh.indices[t*3+k]] = 1;
            for (uint32_t v = 0; v < vc; v++)
                if (vmark[v])
                    for (uint32_t j = mesh.vert_tri_offset[v]; j < mesh.vert_tri_offset[v+1]; j++)
                        keep[mesh.vert_tri_list[j]] = 1;
        }
        // Cell = one target edge: the 3×3×3 search then reaches at least one edge
        // out, more than a projection ever moves (capped at half an edge), while
        // each query tests a few dozen tris rather than hundreds.
        ref.build(mesh, keep, target_edge_length);
        std::printf("[remesh] reference surface: %zu tris, %zu cell refs (%.0f ms)%s\n",
                    (size_t)ref.nt, ref.bucket_tri.size(),
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tr).count(),
                    keep_detail ? "" : " - keep-detail OFF, measuring only");
    }

    // Find pinned boundary vertices (includes mirror seam). tri_sel already on GPU.


    cs->dispatch_find_pinned(mesh.vertex_count(), mesh.tri_count(),
                             mesh.pos_x.data(), mesh.pos_y.data(), mesh.pos_z.data(),
                             seam_tol, pinned);
    {
        uint32_t vc = mesh.vertex_count();
        // split/collapse index pinned[] raw (unlike tri_selected, which they
        // bounds-check). Keep it at least vertex_count long so an under-filled
        // readback can't turn into an OOB read deep in the edge ops.
        if (pinned.size() < vc) pinned.resize(vc, 0u);
        for (uint32_t v = 0; v < vc; v++)
            if (pinned[v] && std::fabs(mesh.pos_x[v]) < seam_tol)
                mesh.pos_x[v] = 0.0f;
    }
    apply_mask_pins();

    compute_weights_cpu();

    std::printf("[remesh] %u raw selected, %u total (after grow+support), "
                "target_edge=%.4f, %d iters\n",
                raw_selected, total_selected, target_edge_length, iterations);

    // Remeshing iterations — rebuild topology where it changes.
    // Convergence break: once split+collapse+flip drops below max(8, 0.1% of tri count)
    // the next iter buys ~nothing topologically (Botsch-Kobbelt observation), so we
    // run a final smooth and bail. Floor of 8 prevents tiny meshes from doing all
    // 10 iters for 1-2 trivial ops.

    // Baseline BEFORE any edge op, so a defect present in the incoming mesh is
    // attributed to the input rather than to whichever pass runs first.
    REMESH_TOPO_RESET(mesh);
#ifdef CHISEL_DEBUG_REMESH
    g_fin_radius = 5.0f * target_edge_length;
#endif
    return true;
}

// Fully-masked verts are hard pins regardless of selection topology: the
// grown selection reaches SUPPORT_RINGS into masked territory, and without
// this the smooth pass and collapse midpoints could move protected geometry.
void RemeshJob::apply_mask_pins() {
    if (!using_mask) return;
    uint32_t n = std::min<uint32_t>(mesh.vertex_count(), (uint32_t)mesh.mask.size());
    n = std::min<uint32_t>(n, (uint32_t)pinned.size());
    for (uint32_t v = 0; v < n; v++)
        if (mesh.mask[v] >= 1.0f) pinned[v] = 1u;
}

// Per-vertex smoothing weights (mask path only): mask-proportional falloff,
// computed on CPU and uploaded by dispatch_remesh_smooth. weight = 1 - mask
// for any unpinned vert touching the selection — a continuous transition
// instead of the old 2-ring quantized ramp, which hit zero exactly where the
// border band needed relaxing most.
void RemeshJob::compute_weights_cpu() {
    if (!using_mask) return;
    uint32_t vc = mesh.vertex_count();
    smooth_weights.assign(vc, 0.0f);
    for (uint32_t v = 0; v < vc; v++) {
        if (v < (uint32_t)pinned.size() && pinned[v]) continue;
        uint32_t ts = mesh.vert_tri_offset[v];
        uint32_t te = mesh.vert_tri_offset[v + 1];
        bool any_sel = false;
        for (uint32_t j = ts; j < te; j++) {
            uint32_t t = mesh.vert_tri_list[j];
            if (t < (uint32_t)tri_selected.size() && tri_selected[t]) { any_sel = true; break; }
        }
        if (!any_sel) continue;
        float mv = (v < (uint32_t)mesh.mask.size()) ? mesh.mask[v] : 0.0f;
        smooth_weights[v] = std::max(0.0f, 1.0f - mv);
    }
}

// Helper: full rebuild of all transient state after topology changes
void RemeshJob::rebuild_all() {
    compact_mesh(mesh, &sel_mask, tlen);
    mesh.mirror_x_map.clear();
    mesh.build_adjacency();
    cs->upload_adjacency(mesh.vert_tri_offset.data(),
                         (uint32_t)mesh.vert_tri_offset.size(),
                         mesh.vert_tri_list.data(),
                         (uint32_t)mesh.vert_tri_list.size());
    mesh.recompute_normals();

    if (using_mask) {
        cs->dispatch_select_unmasked(mesh.vertex_count(), mesh.tri_count(),
            mesh.indices.data(),
            sel_mask.data(), (uint32_t)sel_mask.size());
        cs->dispatch_grow_selection(mesh.vertex_count(), mesh.tri_count(), SUPPORT_RINGS);
    } else {
        cs->dispatch_select_stretched(mesh.vertex_count(), mesh.tri_count(),
            mesh.indices.data(),
            mesh.pos_x.data(), mesh.pos_y.data(), mesh.pos_z.data(),
            select_target);
        cs->dispatch_grow_selection(mesh.vertex_count(), mesh.tri_count(), 8);
    }

    // mirror_x_map was just cleared, so mirror spread is naturally a no-op
    // until the final mirror_positive_half pass — no dispatch needed here.

    cs->readback_trisel(mesh.tri_count(), tri_selected);

    cs->dispatch_find_pinned(mesh.vertex_count(), mesh.tri_count(),
                             mesh.pos_x.data(), mesh.pos_y.data(), mesh.pos_z.data(),
                             seam_tol, pinned);
    uint32_t vc = mesh.vertex_count();
    if (pinned.size() < vc) pinned.resize(vc, 0u);
    for (uint32_t v = 0; v < vc; v++)
        if (pinned[v] && std::fabs(mesh.pos_x[v]) < seam_tol)
            mesh.pos_x[v] = 0.0f;
    apply_mask_pins();
    compute_weights_cpu();
}

// Flip changes indices but not vertex/tri count and not which verts belong
// to the selection (flip is gated on both adjacent tris being selected,
// and the four involved verts keep the same set of adjacent selected tris).
// So pinned, weights, selection, and mirror map are all
// invariant — just refresh CPU+GPU adjacency and recompute normals.
void RemeshJob::rebuild_after_flip() {
    mesh.build_adjacency();
    cs->upload_adjacency(mesh.vert_tri_offset.data(),
                         (uint32_t)mesh.vert_tri_offset.size(),
                         mesh.vert_tri_list.data(),
                         (uint32_t)mesh.vert_tri_list.size());
    mesh.recompute_normals();
}

// Smooth touches positions only — no topology change, pinned verts don't
// move (shader gates on pinned[v]), so adjacency/selection/pinned/weights
// are all still valid. Only normals need refreshing for the next iter's
// split-midpoint normal interpolation.
void RemeshJob::rebuild_after_smooth() {
    mesh.recompute_normals();
}

// One outer iteration (split, collapse, valence-3, flip, smooth, project).
// Returns true when the loop is done: converged or out of iterations.
bool RemeshJob::step() {
    auto ts = tick();
    uint32_t n_split = split_long_edges(mesh, et, tri_selected, pinned, high, seam_tol, &sel_mask, tlen);
    t_split += since(ts);

    // Skip the rebuild when a pass changed nothing. split_long_edges and
    // collapse_short_edges both rebuild adjacency and the edge table
    // internally, so with zero ops the topology, normals and GPU-side CSR
    // are already exactly what rebuild_all would reproduce. Every skipped
    // call saves two GPU readback stalls plus a full-mesh reselect — and
    // the late iterations, which is most of them, do little or nothing.
    if (n_split > 0) { ts = tick(); rebuild_all(); t_rebuild += since(ts); }

    ts = tick();
    uint32_t n_collapse = collapse_short_edges(mesh, et, tri_selected, pinned, low, seam_tol, &sel_mask, tlen);
    t_collapse += since(ts);

    // Collapse is what makes valence-3 verts now (each one drops the two
    // tips' valence; flips refuse to). Clearing them here shares the
    // rebuild below instead of paying for one of their own — that extra
    // reselect + readback cost up to 30% on small meshes. Collapse leaves
    // tri_selected/pinned aligned but not the CPU adjacency, hence the build.
    mesh.build_adjacency();
    uint32_t n_val3 = remove_valence3(mesh, tri_selected, pinned, seam_tol);

    // Sweep fins before they propagate: split refines them into more fins,
    // and every later pass is blind to them.
    FIN_STAGE("after-collapse", iter);
    uint32_t n_doubled = remove_doubled_tris(mesh);
    if (n_doubled > 0)
        std::printf("[remesh] iter %d: removed %u doubled tris\n", iter, n_doubled);
    REMESH_TOPO_TRACE(mesh, "dedup iter", iter, (int)n_doubled, -1);

    if (n_collapse > 0 || n_doubled > 0 || n_val3 > 0) {
        ts = tick();
        rebuild_all();
        // Rebuilt AFTER rebuild_all, not before: rebuild_all compacts, and
        // a compaction renumbers verts and tris out from under the edge
        // table that flip_edges is about to walk.
        et.build(mesh);
        t_rebuild += since(ts);
    }

    ts = tick();
    // cos 15°: a flip may turn a face by at most that much in keep-detail mode.
    uint32_t n_flip = flip_edges(mesh, et, tri_selected, pinned, seam_tol,
                                 keep_detail ? 0.966f : -2.0f);
    t_flip += since(ts);
    if (n_flip > 0) rebuild_after_flip();

    if (cs->has_remesh_smooth()) {
        cs->dispatch_remesh_smooth(
            mesh.vertex_count(), mesh.tri_count(),
            mesh.indices.data(),
            mesh.pos_x.data(), mesh.pos_y.data(), mesh.pos_z.data(),
            mesh.norm_x.data(), mesh.norm_y.data(), mesh.norm_z.data(),
            smooth_weights, pinned,
            0.8f, seam_tol,
            mesh.pos_x.data(), mesh.pos_y.data(), mesh.pos_z.data());
    }
    // Control point: smoothing moves positions only, so this must never
    // fire. If it does, the smooth kernel is corrupting indices.
    REMESH_TOPO_TRACE(mesh, "smooth iter", iter, 0, -1);

    // Collapse midpoints and the smooth's tangent-plane steps both leave
    // the surface; one sweep over the free verts brings all of them back.
    // Normals are a step stale here (pre-smooth), which only feeds the
    // facing test — a 0.3 cosine gate has plenty of slack for that.
    if (keep_detail) {
        ts = tick();
        project_to_ref(mesh, ref, tri_selected, pinned, seam_tol, 0.5f * target_edge_length,
                       0, mesh.vertex_count());
        t_project += since(ts);
    }

    uint32_t total_ops = n_split + n_collapse + n_flip + n_val3;
    uint32_t threshold = std::max<uint32_t>(8, mesh.tri_count() / 1000);
    iters_done = iter + 1;
    std::printf("[remesh] iter %d: %u split, %u collapse, %u flip, %u valence-3 (threshold=%u)\n",
                iter, n_split, n_collapse, n_flip, n_val3, threshold);
    const bool over_target = target_tris > 0 && (double)mesh.tri_count() > 1.2 * target_tris
                          && iter + 1 < 3 * iterations;
    if (total_ops < threshold && !over_target) {
        std::printf("[remesh] converged at iter %d (%u ops < %u threshold)\n",
                    iter, total_ops, threshold);
        return true;
    }
    if (over_target && iter + 1 >= iterations)
        std::printf("[remesh] iter %d: %u tris, still over the %u aimed at - running on\n",
                    iter, mesh.tri_count(), target_tris);
    const bool more = iter + 1 < iterations || over_target;
    if (more) rebuild_after_smooth();
    ++iter;
    return !more;
}

// Loop timings and the drift readout.
void RemeshJob::finish_drift() {
    std::printf("[remesh] outer loop: %d/%d iters (split %.0f ms, collapse %.0f ms, "
                "flip %.0f ms, rebuild %.0f ms, project %.0f ms)\n",
                iters_done, iterations, t_split, t_collapse, t_flip, t_rebuild, t_project);

    // Drift readout: how far the new surface sits from the sculpt it replaced,
    // sampled at every triangle CENTRE rather than at vertices — a vertex can be
    // exactly on the original while the face between it and its neighbours cuts
    // a corner (chord sag, or a flip across a ridge), and that is the loss you
    // see. Only tris inside the reference region count, so two runs on the same
    // file compare like for like. Units: % of the target edge length.
    {
        std::vector<float> dists;
        dists.reserve(mesh.tri_count() / 4);
        const uint32_t tc = mesh.tri_count();
        // The search only reaches one grid cell (= one target edge), so a face
        // with nothing in reach drops out and "max" can never pass 100%. Most
        // such faces just lie outside the reference region (the selection grows
        // past it as the remesh runs), so count only the telling case: original
        // surface IS within an edge, but none of it faces this face's way — a
        // fold, a flip, or a face that wandered to the far side of a thin part.
        uint32_t facing_away = 0;
        for (uint32_t t = 0; t < tc; t++) {
            if (tri_is_degenerate(mesh, t)) continue;
            Vec3 a = mesh.get_pos(mesh.indices[t*3]), b = mesh.get_pos(mesh.indices[t*3+1]),
                 c = mesh.get_pos(mesh.indices[t*3+2]);
            Vec3 cen = (a + b + c) * (1.0f / 3.0f);
            Vec3 cp; float d;
            if (ref.closest(cen, tri_normal(mesh, t).normalized(), cp, d)) dists.push_back(d);
            else if (ref.closest(cen, Vec3(0, 0, 0), cp, d)) facing_away++;
        }
        if (!dists.empty()) {
            std::sort(dists.begin(), dists.end());
            double sum = 0.0;
            for (float d : dists) sum += d;
            const float pct = 100.0f / target_edge_length;
            std::printf("[remesh] DRIFT from original (%s): mean %.2f%%  p95 %.2f%%  "
                        "max %.1f%% of edge (search limit 100%%)  over %zu faces, "
                        "%u facing away from the original\n",
                        keep_detail ? "keep-detail ON" : "keep-detail OFF",
                        (float)(sum / dists.size()) * pct,
                        dists[dists.size() * 95 / 100] * pct,
                        dists.back() * pct, dists.size(), facing_away);
        }
    }
}

// Fin sweep, mirror, final repair, fresh multires lock.
void RemeshJob::finish_mirror() {
    // Final sweep before the mirror — the reflection duplicates whatever it is
    // handed, so a fin that survives to here comes out as two fins.
    {
        FIN_STAGE("pre-mirror (after flip+smooth)", iters_done);
        uint32_t n_doubled = remove_doubled_tris(mesh);
        if (n_doubled > 0)
            std::printf("[remesh] pre-mirror: removed %u doubled tris\n", n_doubled);
    }

    // Final compaction and rebuild
    compact_mesh(mesh);

    if (mirror) {
        audit_open_edges(mesh, seam_tol, "pre-mirror", target_edge_length);
        STAGE_DUMP(mesh, "pre-mirror");

        mirror_positive_half(mesh, seam_tol, target_edge_length, cs);

        mesh.build_adjacency();
        mesh.recompute_normals();

        audit_open_edges(mesh, seam_tol, "post-mirror", target_edge_length);
    } else {
        // The pairs describe the old topology, and a run with no edge ops never
        // cleared them. The app builds fresh ones from the new positions.
        mesh.mirror_x_map.clear();
        mesh.build_adjacency();
        mesh.recompute_normals();

        audit_open_edges(mesh, seam_tol, "final", target_edge_length);
    }

    // The mirror step is the last thing that can leave inverted geometry: the
    // reflected half is emitted with reversed winding, and the component cull
    // can strip a tri that was propping up its neighbours. Everything before
    // here got a repair pass at entry; this one had none.
    repair_flipped_tris(mesh, seam_tol);
    STAGE_DUMP(mesh, "final");
    carry_uv();

    // Replace multires stack (fresh level-0 lock on the new topology). Paint
    // planes restart from the remeshed surface: colour survived the remesh
    // (edge ops interpolate it), the mask dies with the old topology
    // (main.cpp clears mesh.mask right after).
    stack.base          = mesh;
    stack.base.paint_layers = PaintLayerStack{};   // the entity's mesh owns them
    stack.base_level    = 0;
    stack.current_level = 0;
    stack.disp.clear();
    stack.frames.clear();
    stack.mirror.clear();
    stack.base_mirror.clear();
    stack.midpoint_parents.clear();
    // Remesh is a relock onto brand-new topology, so it owes everything
    // multires_stack_init_from_lock() clears. These two were being missed:
    // topo_cache still described the OLD subdivision chain (and is flagged
    // ready), so the next subdivide-up fed a stale tc.vcount into
    // build_parent_map as the fine-level count — underflowing V_fine -
    // V_coarse into a ~34 GB allocation. lock_stamp keys the GPU cascade's
    // VRAM tables to a chain identity, so a carried-over stamp would let the
    // GPU replay reuse tables built for the pre-remesh topology.
    stack.topo_cache.clear();
    stack.lock_stamp = 0;
    stack.color = mesh.color;
    if (!stack.color.empty()) stack.color.resize(mesh.vertex_count(), 0xFFFFFFFFu);
    stack.mask.clear();
    // Density survives like colour (edge ops interpolate it) — it exists to
    // steer exactly this kind of restructuring, so it must outlive it.
    stack.density = mesh.density;
    if (!stack.density.empty()) stack.density.resize(mesh.vertex_count(), 0.5f);
    stack.base.color.clear();
    stack.base.mask.clear();
    stack.base.density.clear();
    stack.locked = true;

    auto t1 = std::chrono::steady_clock::now();
    r.elapsed_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    r.new_verts = mesh.vertex_count();
    r.new_tris  = mesh.tri_count();
    r.success   = true;

    std::printf("[remesh] %u verts %u tris -> %u verts %u tris "
                "(%.1f ms, edge=%.4f, iters=%d)\n",
                r.old_verts, r.old_tris, r.new_verts, r.new_tris,
                r.elapsed_ms, target_edge_length, iterations);
    paint_layers_end_carry(mesh.paint_layers, mesh.vertex_count());
    carrying = false;
}

void RemeshJob::carry_uv() {
    if (uv_src_idx.empty()) return;
    std::vector<float> vn;
    const bool with_n = !uv_src_nrm.empty();
    transfer_uv(mesh, uv_src_pos, uv_src_idx, uv_src, target_edge_length, nullptr, nullptr,
                with_n ? &uv_src_nrm : nullptr, with_n ? &vn : nullptr);
    if (with_n) mesh.set_map_normals(std::move(vn));
    uv_src_pos = {}; uv_src = {}; uv_src_idx = {}; uv_src_nrm = {};
}

RemeshJob* remesh_begin(Mesh& mesh, MultiresStack& stack,
                        float target_edge_length, int iterations, ComputeState* cs,
                        float density_coarse_mult, float density_fine_mult,
                        bool keep_detail, float detail, bool mirror) {
    RemeshJob* j = new RemeshJob(mesh, stack, cs);
    j->mirror              = mirror;
    j->target_edge_length  = target_edge_length;
    j->iterations          = iterations;
    j->density_coarse_mult = density_coarse_mult;
    j->density_fine_mult   = density_fine_mult;
    j->keep_detail         = keep_detail;
    j->detail              = detail;
    return j;
}

bool remesh_tick(RemeshJob& j, RemeshResult& out) {
    switch (j.stage) {
    case 0:
        if (j.setup()) { j.stage = 1; return false; }
        // Finished early. "Nothing to do" has still repaired flipped tris on
        // the way in, so a success hands the copy back like a full run does.
        if (j.r.success) { j.carry_uv(); *j.out_mesh = std::move(j.mesh); }
        j.stage = 4;
        out = j.r;
        return true;
    case 1:
        if (j.step()) j.stage = 2;
        return false;
    case 2:
        j.finish_drift();
        j.stage = 3;
        return false;
    case 3:
        j.finish_mirror();
        *j.out_mesh = std::move(j.mesh);
        j.stage = 4;
        out = j.r;
        return true;
    default:
        out = j.r;
        return true;
    }
}

// Steps done over steps planned (setup, each iteration, drift, mirror). A loop
// that converges early jumps ahead.
float remesh_progress(const RemeshJob& j) {
    const float total = (float)(j.iterations + 3);
    float done;
    switch (j.stage) {
    case 0:  done = 0.0f; break;
    case 1:  done = 1.0f + (float)std::min(j.iter, j.iterations - 1); break;   // running on past the plan holds
    case 2:  done = 1.0f + (float)j.iterations; break;
    case 3:  done = 2.0f + (float)j.iterations; break;
    default: done = total; break;
    }
    return done / total;
}

void remesh_destroy(RemeshJob* j) { delete j; }
void remesh_set_target_tris(RemeshJob& j, uint32_t tris) { j.target_tris = tris; }

uint64_t predict_adaptive_tris(const Mesh& mesh, float target_edge_length,
                               float coarse_mult, float fine_mult) {
    if (target_edge_length <= 0.0f)
        target_edge_length = compute_mean_edge_length(mesh);
    const float lc = std::log(std::max(0.01f, coarse_mult));
    const float lf = std::log(std::max(0.01f, fine_mult));
    const uint32_t tc = mesh.tri_count();
    const uint32_t dc = (uint32_t)mesh.density.size();
    double pred = 0.0;
    for (uint32_t t = 0; t < tc; t++) {
        uint32_t i0 = mesh.indices[t*3+0];
        uint32_t i1 = mesh.indices[t*3+1];
        uint32_t i2 = mesh.indices[t*3+2];
        float le = (edge_length(mesh, i0, i1) +
                    edge_length(mesh, i1, i2) +
                    edge_length(mesh, i2, i0)) * (1.0f / 3.0f);
        float d0 = (i0 < dc) ? mesh.density[i0] : 0.5f;
        float d1 = (i1 < dc) ? mesh.density[i1] : 0.5f;
        float d2 = (i2 < dc) ? mesh.density[i2] : 0.5f;
        float d = std::min(1.0f, std::max(0.0f, (d0 + d1 + d2) * (1.0f / 3.0f)));
        float lt = target_edge_length * std::exp(lc + d * (lf - lc));
        float ratio = (lt > 1e-12f) ? le / lt : 1.0f;
        // A tri whose edges exceed its local target splits into ~ratio² pieces;
        // never credit collapses (conservative — this is a device-loss guard).
        pred += std::max(1.0f, ratio * ratio);
    }
    return (uint64_t)pred;
}

uint32_t rebuild_wrap_level(MultiresStack& stack, const std::vector<float>& pos,
                            const std::vector<uint32_t>& idx, float reach, float cell,
                            uint32_t& filled, bool linear) {
    filled = 0;
    const int K = stack.base_level + (int)stack.disp.size() + 1;
    if (K > MULTIRES_MAX_LEVEL) return 0;
    // One level past the top: the cascade zero-fills its displacement and builds its
    // frames on the plain subdivided surface, which is exactly the "before" we need.
    Mesh m;
    cascade_to_level(stack, m, K);
    const int k = K - stack.base_level - 1;
    const uint32_t vc = m.vertex_count();
    if (k >= (int)stack.disp.size() || k >= (int)stack.frames.size()
        || stack.frames[k].size() != vc) {
        std::printf("[rebuild] L%d: stack did not grow as expected\n", K);
        return 0;
    }
    const std::vector<float> px = m.pos_x, py = m.pos_y, pz = m.pos_z;
    uint32_t moved;
    if (linear) {
        // Linear: what Flow's own splits do. The level below is already on the
        // surface; its verts stay put, and each midpoint starts on the straight chord
        // between its parents and snaps from there. The smoothed surface pulls a base
        // laid down into a narrow crease out into a pinch whose normals face the other
        // wall, so wrapping from it crumpled every crease an adaptive base reached into
        // (orc, 2026-11-27). The move from the smoothed spot is the displacement, as
        // before; a midpoint whose ray misses stays on its chord.
        Mesh prev;
        cascade_to_level(stack, prev, K - 1);
        const uint32_t vp = prev.vertex_count();
        const uint32_t ft = (uint32_t)(prev.indices.size() / 3);
        if (vp > vc || m.indices.size() != (size_t)ft * 12) {
            std::printf("[rebuild] L%d: levels don't nest, linear wrap refused\n", K);
            return 0;
        }
        for (uint32_t v = 0; v < vp; v++) { m.pos_x[v] = prev.pos_x[v]; m.pos_y[v] = prev.pos_y[v]; m.pos_z[v] = prev.pos_z[v]; }
        for (uint32_t t = 0; t < ft; t++) {
            const uint32_t c3[3] = { prev.indices[t*3], prev.indices[t*3+1], prev.indices[t*3+2] };
            for (int e = 0; e < 3; e++) {
                const uint32_t mv = m.indices[t*12 + 1 + 3*e];    // midpoint of (c3[e], c3[e+1])
                const Vec3 a = prev.get_pos(c3[e]), b = prev.get_pos(c3[(e+1)%3]);
                const Vec3 q = (a + b) * 0.5f;
                m.pos_x[mv] = q.x; m.pos_y[mv] = q.y; m.pos_z[mv] = q.z;
            }
        }
        std::vector<uint8_t> pin(vc, 0);
        for (uint32_t v = 0; v < vp; v++) pin[v] = 1;
        moved = snap_mesh_to_soup(m, pos, idx, cell, reach, true, &pin, 0.0f,
                                  [](Vec3, Vec3) { return true; }) + vp;
    } else {
        moved = snap_mesh_to_soup(m, pos, idx, cell, reach, true, nullptr, 0.0f,
                                  [](Vec3, Vec3) { return true; });
    }

    // World-space move per vertex. A vertex the snap left alone (ray missed, or the
    // fan check refused it) would stay on the smooth surface as a dimple or a bump
    // among wrapped neighbours, so it borrows their mean move instead, a ring a sweep.
    std::vector<Vec3> d(vc);
    std::vector<uint8_t> have(vc);
    for (uint32_t v = 0; v < vc; v++) {
        d[v] = Vec3(m.pos_x[v] - px[v], m.pos_y[v] - py[v], m.pos_z[v] - pz[v]);
        have[v] = linear || d[v].dot(d[v]) > 0.0f;
    }
    std::vector<uint32_t> todo;
    for (uint32_t v = 0; v < vc; v++) if (!have[v]) todo.push_back(v);
    for (int sweep = 0; sweep < 8 && !todo.empty(); sweep++) {
        std::vector<std::pair<uint32_t, Vec3>> got;
        for (uint32_t v : todo) {
            Vec3 sum(0, 0, 0); int n = 0;
            for (uint32_t j = m.vert_tri_offset[v]; j < m.vert_tri_offset[v + 1]; j++) {
                const uint32_t t = m.vert_tri_list[j];
                for (int c = 0; c < 3; c++) {
                    const uint32_t u = m.indices[t*3 + c];
                    if (u != v && have[u]) { sum += d[u]; n++; }
                }
            }
            if (n) got.push_back({v, sum * (1.0f / (float)n)});
        }
        if (got.empty()) break;
        for (auto& g : got) { d[g.first] = g.second; have[g.first] = 1; filled++; }
        size_t w = 0;
        for (uint32_t v : todo) if (!have[v]) todo[w++] = v;
        todo.resize(w);
    }

    if (const char* ld = std::getenv("CHISEL_REBUILD_LEVELDUMP")) {   // dev: each wrapped level as OBJ
        Mesh o = m;
        for (uint32_t v = 0; v < vc; v++) { o.pos_x[v] = px[v] + d[v].x; o.pos_y[v] = py[v] + d[v].y; o.pos_z[v] = pz[v] + d[v].z; }
        const std::string fn = std::string(ld) + "-L" + std::to_string(K) + ".obj";
        o.export_obj(fn.c_str());
        Mesh sm = m;
        for (uint32_t v = 0; v < vc; v++) { sm.pos_x[v] = px[v]; sm.pos_y[v] = py[v]; sm.pos_z[v] = pz[v]; }
        const std::string fs = std::string(ld) + "-L" + std::to_string(K) + "-smooth.obj";
        sm.export_obj(fs.c_str());
    }
    const auto& fr = stack.frames[k];
    auto& disp = stack.disp[k];
    for (uint32_t v = 0; v < vc; v++)
        disp[v] = { d[v].dot(fr[v].t), d[v].dot(fr[v].b), d[v].dot(fr[v].n) };
    std::printf("[rebuild] L%d: %u verts, %u wrapped, %u filled from neighbours, %zu left smooth "
                "(reach %.4f%s)\n", K, vc, moved, filled, todo.size(), reach, linear ? ", linear" : "");
    return moved;
}

void rebuild_finish(MultiresStack& stack, const std::vector<float>& pos,
                    const std::vector<uint32_t>& idx, const std::vector<uint32_t>& color,
                    float cell, bool fit) {
    const int L = stack.base_level + (int)stack.disp.size();
    // fit = false: keep the base as laid (a Flow grid already sits on the surface;
    // fitting a coarse, even grid so the smoothed top replays exactly pushes its
    // tips out into spikes). Each level's wrap still lands the top on the surface.
    if (fit) {
        ProjectionStats ps = project_down_to_level(stack, stack.base_level);
        std::printf("[rebuild] fitted L%d..L%d to the top in %.0f ms", stack.base_level, L, ps.elapsed_ms);
        if (ps.checked) std::printf(", top rebuilt within %.3g", ps.max_reconstruction_error);
        std::printf("\n");
    } else {
        std::printf("[rebuild] base kept as laid (no fit)\n");
    }
    if (color.empty() || color.size() * 3 != pos.size()) return;

    // Paint: each top-level vertex takes the colour of the original under it. The
    // plane is sized for the finest level, and every coarser level reads its prefix.
    Mesh top;
    cascade_to_level(stack, top, L);
    top.recompute_normals();
    std::vector<uint32_t> pick;
    pick_soup_sources(top, pos, idx, cell, [](Vec3, Vec3) { return true; }, pick);
    const uint32_t vc = top.vertex_count();
    if (stack.color.size() != vc) stack.color.assign(vc, 0xFFFFFFFFu);
    for (uint32_t v = 0; v < vc; v++)
        if (pick[v] != UINT32_MAX) stack.color[v] = color[pick[v]];
}
