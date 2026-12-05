#pragma once
// Quad dyntopo: add quads (only quads) where a stroke stretched them.
//
// A quad can't be split on its own the way a triangle can: halve one and the cut runs on into its neighbour, and
// on round the model. So a split here is a SIDE split: a midpoint goes on one side of a quad, which is also a side
// of its neighbour. Each quad ends up with 0, 2 or 4 split sides, then:
//   2 opposite  -> 2 quads (a cut passes straight through: no pole)
//   2 adjacent  -> 3 quads round a new centre (the cut turns: a valence-3 centre, a valence-5 far corner; the 3/5
//                  pole pair every quad-only local refinement has to leave somewhere)
//   4           -> 4 quads
// An odd count has no all-quad fill. DURING a stroke such a face just waits as a 5-gon (drawn as triangles), so a
// cut can carry on next frame when the brush stretches its neighbour too. At pen-up (close) the waiting ends are
// paired by the cheapest path of extra side splits (a T-join over the quad graph): straight through a quad costs
// 1, a turn (a pole pair) costs more, so two cut ends facing each other join straight and leave no pole at all.
//
// What gets split: a quad whose extent grew past `grow` x its size before any stroke (`ref`, inherited by the
// pieces). So it refines the stretched flanks of a stroke, not the crown, and never below the mesh's own density.
//   Both    - any direction past the bar: split 1 -> 4.
//   Stretch - only the direction that grew: 1 -> 2, the cut running across the stretch.
#include <array>
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace quad_dyntopo {

struct Face {
    int     v[8];      // boundary, counter-clockwise: 4 corners plus at most one midpoint per side
    uint8_t n = 4;     // boundary length (4 = a plain quad)
    uint8_t cm = 0xF;  // which boundary slots are corners
    float   ref = 0;   // size before any stroke (sqrt of the area), inherited by the pieces
    float   a0 = 0;    // area before any stroke, shared out among the pieces (so a patch's sum stays its old area)
};

struct Mesh {
    std::vector<float>            V;    // xyz per vertex
    std::vector<Face>             F;
    std::vector<std::vector<int>> vf;   // per vertex: the faces it is on
    std::vector<int>              par;  // 4 per vertex: the vertices it was made between (-1 = none, an original)
    // 4 corners per quad, plus any faces already waiting (a 5- to 8-gon with its corners marked)
    void build(const std::vector<int>& quads, const std::vector<Face>& extra = {});
    int nv() const { return int(V.size() / 3); }
    int nf() const { return int(F.size()); }
};

enum class Split { Both, Stretch };

struct Params {
    float grow         = 1.5f;   // split a quad side pair once it is this many times its ref
    float min_len      = 0.0f;   // never split below this extent
    Split mode         = Split::Stretch;
    float turn_cost    = 4.0f;   // close: a turn (a pole pair) costs this many straight quads
    int   pair_reach   = 4000;   // close: search states before an end gives up
    int   relax_rounds = 2;      // per pass, on the new quads
    int   close_relax  = 6;      // at pen-up, on everything the stroke made
    int   square_rounds = 70;    // app pen-up: square-up rounds at step 1.0 (= 150 at 0.5) (before and after the cuts), 0 = off
    float square_aspect = 1.4f;  // ...on quads stretched past this (sides or diagonals)
    float square_lean   = 20.0f; // ...or leaning past this many degrees
    bool  relax_ring   = true;
    int   rotate_rounds = 3;     // at pen-up: rounds of (edge turns toward valence 4, relax), 0 = relax only   // ...and on the ring of old quads around it
    // A cut also needs its patch (the quad and the quads around it) to have grown in AREA by this much. Smoothing
    // slides vertices: single quads swell past `grow` while their neighbours shrink, and the shape hasn't changed.
    float area_gate = 1.5f;
};

// What a stroke has refined so far: the faces it made, and the ones still waiting on an odd side count.
struct Session {
    std::unordered_set<int> made, waiting;
    // When set: positions (3 floats each) the cut decisions read for the vertices it covers, instead of the live
    // ones. after_stroke points it at the mesh as sculpted, before square-up slid anything: square-up evens the
    // flanks' stretch out over the crown, and judged on its result the crown got cut (user, 2026-12-05).
    const std::vector<float>* judge = nullptr;
};

struct Stats {
    int rotations = 0, splits = 0, refused = 0, waiting = 0, paths = 0, path_len = 0, turns = 0, stuck = 0;
    int faces_added = 0, verts_added = 0;
    double ms = 0;
    int gated = 0;    // cuts skipped: the quad grew, its patch did not (area only moved)
};

// One pass, during a stroke, over the faces with a corner in `region`.
Stats refine(Mesh& m, Session& s, const std::vector<int>& region, const Params& p);
// Pen-up: pair the waiting ends, fill every face, relax what the stroke made. Session is emptied.
Stats close(Mesh& m, Session& s, const Params& p);

void vertex_normal(const Mesh& m, int v, float n[3]);

// Pull the quads round `verts` toward squares of their own size (tangential; only `verts` move).
void square_up(Mesh& m, const std::vector<int>& verts, int rounds, float step = 0.5f);
// ...stopping once no vertex moves more than `settle` in a round.
void square_up_settled(Mesh& m, const std::vector<int>& verts, int rounds, float settle);
// The vertices of `region` (not its rim) on or within two rings of quads stretched past max_aspect or leaning past
// max_lean_deg; also the mean quad size there.
// `before` = every vertex's position before the stroke (3 floats each): when given, a quad counts only if the stroke
// made it worse; vertices past its end are new, and their quads always count.
std::vector<int> out_of_shape(const Mesh& m, const std::vector<int>& region, float max_aspect, float max_lean_deg, float& mean_size,
                              const std::vector<float>* before = nullptr);

}  // namespace quad_dyntopo

#ifndef QDT_STANDALONE
// ---- The app side: the sculpt mesh is triangles, paired into quads by quad_diag ----
struct Mesh;
namespace quad_dyntopo {

// One refine for undo: the topology before and after, the old vertices relax slid, and the new vertices.
// Vertex ids below vc0 never change, so the stroke entry under this one still applies once this is undone.
struct TopoPatch {
    uint32_t vc0 = 0, vc1 = 0;
    // Only the triangle slots that changed: tc0/tc1 = triangle counts before/after; for each slot in `slots`, its 3
    // indices + quad_diag before (if slot < tc0) and after (if slot < tc1). Slots past the shorter count are all in it.
    uint32_t tc0 = 0, tc1 = 0;
    std::vector<uint32_t> slots;
    std::vector<uint32_t> idx0, idx1;          // 3 per slot (unused rows zero)
    std::vector<uint8_t>  qd0, qd1;            // 1 per slot
    std::vector<uint32_t> moved;               // old vertices relax slid
    std::vector<float>    moved0, moved1;      // xyz before / after
    std::vector<float>    add_pos;             // xyz of vertices vc0..vc1
    std::vector<uint32_t> add_color;           // empty if the mesh has no colour
    std::vector<float>    add_mask, add_density;
    size_t bytes() const {
        return (slots.size() + idx0.size() + idx1.size() + moved.size() + add_color.size()) * 4 + qd0.size() + qd1.size()
             + (moved0.size() + moved1.size() + add_pos.size() + add_mask.size() + add_density.size()) * 4;
    }
};
void topo_patch_apply(::Mesh& m, const TopoPatch& p, bool forward);

// The quad view of the sculpt mesh, kept between strokes: each quad's ref (its size before any stroke) only
// means something if it survives the strokes that stretch it. Rebuilt (refs = the shape now) whenever the mesh
// it was made from is gone: another entity, an undo across a refine, a remesh.
struct Cache {
    Mesh     q;
    // Where each face lives in the sculpt mesh's triangle list, so a stroke rewrites only the faces it changed:
    // its triangle slots (a quad 2, a waiting n-gon n-2), each slot's face, and the faces as last written.
    std::vector<std::array<int, 6>> ftri;
    std::vector<uint8_t>            fnt;
    std::vector<int>                towner;
    std::vector<Face>               Fw;
    bool     valid = false;
    uint32_t entity = 0, topo = 0, vc = 0, tc = 0, first = 0, last = 0;
    uint64_t ihash = 0;   // of the whole triangle list: the slot map is only good for exactly that list
};
// Pen-down. False (and why) if the mesh can't be used: lone triangles, paint layers.
bool cache_ensure(Cache& c, const ::Mesh& m, uint32_t entity, const char*& why);
// The mesh's topology was rebuilt without changing (an upload that redid adjacency): keep the cache.
void cache_stamp(Cache& c, const ::Mesh& m, uint32_t entity);

struct AppStats {
    Stats  refine, close;
    int    poles0 = 0, poles1 = 0;
    double ms_sync = 0, ms_write = 0, ms_square = 0;
    int    squared = 0;          // vertices square-up moved (both rounds)
    double ms_patch = 0, ms_wmesh = 0, ms_adj = 0, ms_norm = 0;   // ms_write, broken down
    int    nv_refined = 0;       // vertex count after the cut passes: past it, close() made them
};
// Pen-up: refine what the stroke touched and write it into m (indices, quad_diag, new vertices with colour /
// mask / density from their parents, normals, adjacency). Fills `patch`. False = nothing changed.
bool after_stroke(Cache& c, ::Mesh& m, uint32_t entity, const std::vector<uint32_t>& touched, const Params& p,
                  TopoPatch& patch, AppStats& st);

}  // namespace quad_dyntopo
#endif
