#pragma once
// Tri dyntopo: after a sculpt stroke, the triangles it stretched are remeshed in place with the tri remesher's
// rules (split long edges, collapse squeezed ones, flip toward valence 6, slide tangentially and snap back onto the
// sculpted surface), on a cut-out of just the stroke's triangles. The cut-out's rim is pinned, so it sews back
// edge for edge: no band, no stitch.
//
// What counts as long: each vertex keeps `ref`, the length of its edges before any stroke (new vertices take
// their parents'). An edge splits past split_hi x size x ref. So by default (size 1) only what the stroke
// stretched gets triangles, at the density the mesh already had there, and the crown of a stroke, which barely
// stretches, keeps its own. size < 1 asks for finer triangles than the mesh had (brushing adds detail, up to a
// point it reaches and stops at); size > 1 only refines what stretched well past that.
// An edge collapses only once it was squeezed: shorter than collapse_lo x its ref AND than 0.8 x the target. A
// stroke never coarsens what it didn't squeeze.
#include <atomic>
#include <cstdint>
#include <vector>

namespace tri_dyntopo {

struct Params {
    float size        = 1.0f;    // target edge length = size x ref
    float split_hi    = 1.33f;   // split edges longer than this x target
    float collapse_lo = 0.5f;    // collapse edges shorter than this x their ref (and than 0.8 x target)
    int   rounds      = 4;       // split / collapse / flip / relax rounds
    int   relax_iters = 2;       // tangential slides per round
    int   max_new     = 400000;  // never add more vertices than this in one go
    bool  project     = true;    // snap moved vertices back onto the sculpted surface (keeps detail)
    float collapse_cap = 0.55f;  // ...and never one longer than this x the target
    bool  even_all    = false;   // slide every vertex each round, not only those round a change (a whole area re-laid)
    const std::vector<uint8_t>* only = nullptr;   // per triangle of m: 0 = leave alone (null = all may go)
    // The cut-out is the +x half of a mirrored area: vertices on x = 0 slide and split along that line instead of
    // being pinned like the rest of the rim, so its reflection closes the area without a frozen seam.
    bool  half        = false;
    std::atomic<float>* progress = nullptr;       // 0..1, for a panel
};

struct Stats {
    int region_tris = 0, region_verts = 0, pinned = 0;
    int splits = 0, collapses = 0, flips = 0, refused_collapse = 0;
    int tris_out = 0, verts_added = 0, verts_gone = 0;
    double ms = 0, ms_cut = 0, ms_remesh = 0, ms_project = 0;
    bool capped = false;
};

constexpr float kFullMask = 0.99f;   // from here up a stroke can't move a vertex

// Read-only view of the whole mesh (the app's SOA arrays, or a harness's).
struct MeshView {
    const float* x = nullptr; const float* y = nullptr; const float* z = nullptr;
    uint32_t vc = 0;
    const uint32_t* idx = nullptr; uint32_t tc = 0;
    const uint32_t* vt_off = nullptr; const uint32_t* vt_list = nullptr;   // vertex -> triangles (CSR)
    // Optional, 0..1 per vertex. 0.5 and up is never moved or removed, and what is masked all through (kFullMask on
    // every corner) stays as it is. The row across the mask's edge is the stroke's to split: its free side moved and
    // its held side didn't, so all of a pull's stretch ends up in it.
    const float* mask = nullptr;
};

// What to write: triangle slots taken out and the triangles that replace them (global ids; ids from vc0 on are
// new vertices), the new vertices (position, and where they sit on the old surface: three old vertices and their
// weights, for colour / mask / density), old vertices that moved, and old vertices no triangle uses any more.
struct Result {
    std::vector<uint32_t> removed_slots;   // ascending
    std::vector<uint32_t> tris;            // 3 per new triangle
    std::vector<float>    add_pos;         // xyz per new vertex (ids vc0, vc0+1, ...)
    std::vector<uint32_t> add_src;         // 3 per new vertex: the old triangle's corners it landed on
    std::vector<float>    add_bary;        // 3 per new vertex: their weights
    std::vector<float>    add_ref;         // per new vertex: its ref
    std::vector<uint32_t> moved;           // old ids
    std::vector<float>    moved_pos;       // xyz each
    std::vector<uint32_t> gone;            // old ids with no triangle left
    std::vector<uint32_t> add_id;          // per new vertex: the id it takes (take_spare); empty = vc0, vc0+1, ...
};

// Put the new vertices on ids nothing uses: the ones this result empties first (they are right there), then `spare`
// (ids of m with no triangle), the rest on the end as before. Without it every collapse leaves a dead vertex in the mesh
// for good. `spare` comes back as what is still unused, this result's own included.
void take_spare(const MeshView& m, Result& r, std::vector<uint32_t>& spare);

// `ref`: per vertex of m (may be longer). `touched`: what the stroke moved. False = nothing to change.
bool remesh_region(const MeshView& m, const std::vector<float>& ref, const std::vector<uint32_t>& touched,
                   const Params& p, Result& out, Stats& st);

// A whole area remeshed evenly (the Remesh key on a masked triangle mesh): `area` marks its triangles, everything
// else stays as it is. Each connected piece keeps its own density, with stretched triangles counted by their width
// (no finer than the mesh round it unless it already was); one over twice as dense as the whole mesh typically is
// gets the typical size instead. `detail` multiplies the triangle count, and `size` (per vertex, may be empty) the
// edge length on top. mirror: an area that is its own reflection in x = 0, triangle for triangle, is remeshed on +x
// and copied across, so the two sides stay twins; any other area is remeshed as it stands and nothing is copied.
struct AreaStats { int pieces = 0; bool mirrored = false; float edge_min = 0, edge_max = 0, typical = 0; Stats st; };
bool remesh_area(const MeshView& m, const std::vector<uint8_t>& area, const std::vector<float>& size, float detail,
                 bool mirror, std::atomic<float>* progress, Result& out, AreaStats& as);

// Bubbles (untangle.cpp): where the skin the stroke touched passes through itself, the seam is followed to its end, the
// skin buried behind it is dropped, a loop turned inside out is turned back, and the edges are joined on the rim's own
// vertices (out.add_* stay empty).
// Separate parts of one mesh that overlap, and masked skin, are left alone. False = nothing to change.
struct TangleStats {
    int checked = 0, found = 0, pairs = 0;            // triangles looked at; crossing pairs among them, along whole seams
    int seams = 0, closed = 0, bubbles = 0, turned = 0;   // seams met, closed; pieces dropped, turned back
    int rims = 0, rim_max = 0, tris_gone = 0, tris_new = 0;
    const char* why = nullptr;                        // what kept a seam open
    double ms_find = 0, ms_fix = 0;
    bool trace = false;
};
bool untangle(const MeshView& m, const std::vector<uint32_t>& touched, Result& out, TangleStats& st);

// Mean length of each vertex's edges (0 for a vertex with none).
void measure_ref(const MeshView& m, std::vector<float>& ref);
// The same for one vertex (needs vt_off / vt_list).
float measure_ref_at(const MeshView& m, uint32_t v);

}  // namespace tri_dyntopo
