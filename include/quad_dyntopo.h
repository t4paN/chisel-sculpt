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
#include <string>
#include <unordered_set>
#include <vector>

#include "patch_layout.h"   // the trace solvers (Params::trace_*)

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
    std::vector<float>            parw; // 4 per vertex: their weights (all 0 = equal shares)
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
    float chord_lo     = 0.75f;  // Stretch: cut whole rows of quads; a row's cut runs on while it is over this x the bar (0 = quad by quad)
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
    // Tube regrid: a pull that grew a tube (a horn) gets its quads replaced by rings and columns instead of cuts.
    bool  regrid        = false;   // off by default: the plain cuts come out more even (see the cap and ring density)
    float regrid_growth = 1.5f;   // quads whose area grew past this make the tube (and the sheared ring round its foot)
    float regrid_length = 1.3f;   // ...and it is a tube if its far end is this many opening radii away (a flat wing pulled sideways is ~1: rings crumple on it)
    // Coarsen (Smooth strokes): a strip of quads that went narrower than this x its size before any stroke, all of
    // it inside the stroke, is taken out (its two sides merge). 0 = off. Strips our cuts add close on themselves
    // round the stroke, so this is their way back out; Crease / Pinch bunch quads on purpose and leave it off.
    float coarsen       = 0.0f;
    bool  coarsen_corners = false;   // also merge single quads shrunk both ways corner to corner (adds poles)
    // Local Patch Layout (local-patch-layout-spec.md C5): the quads a stroke stretched past regrid_growth (area), each
    // piece grown to a rectangle of the grid (local_margin quads round it, short of poles), laid again as one patch
    // with rows along any horn and a flat end on its tip. Runs instead of the tube regrid; the cuts and square-up
    // then leave what it laid alone. The app's build only (it needs patch_layout).
    bool  local_lay     = true;
    int   local_margin  = 2;
    bool  local_mirror  = false;   // mirrored stroke: twin pieces laid once, the better copied across x = 0
    // A piece no one rectangle fits (a pole in its box: a long Draw stroke across one) is chopped along grid lines out
    // of the poles into blocks, each laid as its own rectangle; off = such a piece is left to the cuts.
    bool  local_chop    = true;
    // The row cuts (refine + close: cut a stretched quad's rows across the stretch, a 3/5 pole pair where a cut
    // ends). PARKED 2026-12-07: the re-lay does better, and a piece it can't lay is left stretched rather than
    // cut. The code stays for a revival; CHISEL_QDT_CUTS=1 runs it again (after the re-lay, as before).
    bool  cuts          = false;
    // Laid quads' size vs the quads round them (2026-12-07: a bit coarser, cheaper and easier to shape). Only what a
    // pull grew is filled at this size: a lay never takes quads out of the rectangle it re-lays.
    float local_size    = 1.2f;
    // Horn tips (the lay's flat end + pull into the point) only for a stroke that pulled something OUT: its furthest
    // move at least this x the radius of the stretched area (as a disc, before the stroke). Draw ridges measured 0.6-1.1,
    // pulls 1.19-3.6 (shallow bumps up to horns); a ridge across earlier ridges otherwise finds a "tip" on the dome where they cross and drags
    // the quads into it (2026-12-07).
    float local_tip_pull = 1.15f;
    // A quad also counts as stretched when it went this many times more elongated (its long side pair vs its short
    // one) and ended past 1.8:1, its area grown or not. 0 = area only.
    float local_elong   = 1.8f;
    // Or grown too big outright, however little this stroke added: area past this x the lay's target (the median
    // quad round the stroke x local_size^2), or past local_abs + 0.7 to 1 elongated. Clay builds a wall a little per stroke,
    // so no single stroke stretches it past regrid_growth while the wall's quads end up 3x tall. Only a quad this
    // stroke grew by 10%: one an earlier lay left coarse beside finer ones isn't stretched. 0 = off.
    float local_abs     = 1.5f;
    // Squeezed too (the inside of a Crease curve goes to slivers, 2026-12-14): a quad this stroke shrank below
    // 1/local_squeeze of its area, ending under half the median quad round the stroke, joins the re-lay, which lays
    // it back at the size round it: fewer, bigger quads. Also one under a quarter of that median that this stroke
    // shrank by 10% (squeezed a little per stroke, as Clay builds a wall). 0 = off. Dev: CHISEL_QDT_SQUEEZE=x.
    float local_squeeze = 2.25f;
    // A lay (or one chop wave) with more than this share of its quads bad (past 2:1 or leaning past 35 degrees), 8 or
    // more, is thrown away and the stroke left as it is: a swirled block folds under itself where the raw stroke was
    // fine. 0 = keep whatever comes out. OFF since 2026-12-09: forced lays beat the stroke as left on every dump
    // (fewer past-2:1 quads, less lean) and the user's forced session laid creases cleanly (CHISEL_QDT_BAD=0.2 brings it back).
    float local_bad     = 0.0f;
    // ...unless it beats what the stroke left: its bad share at most this x the share of the stroke's own quads there.
    // Round a pulled neck the kept quads are 2:1 already, the lay's rim rows can't do better than them, and the quads
    // it replaced were nearly all past 2:1 (2026-12-08: 23% bad laid where the stroke left 94%). 0 = judge on local_bad
    // alone. OFF: what it lets through has squarer quads but swirls against the kept grid or laddered a thin strip,
    // where the stroke had left an even 2:1 grid (CHISEL_QDT_BETTER=0.6 tries it).
    float local_better  = 0.0f;
    // With the re-lay on and no lay kept (refused, or nothing stretched that far), square-up is skipped too: the
    // stroke stays as sculpted. Squaring alone slid the stretched quads about and read as "it only smoothed"
    // (user, 2026-12-08). true = square up anyway (the old way; CHISEL_QDT_SQUARE_UNLAID=1).
    bool  square_unlaid = false;
    // Skip the lay outright when the stroke left more than this share of the quads to re-lay bad: the lay's rim
    // inherits them. 2026-12-09, 85 dumps + the suite: kept lays went up to 32% (a deep ridge), 30-39% is a coin toss,
    // nothing past 39% was ever kept (26 strokes), and a big Move pull spent up to 0.7 s laying 8k quads only to
    // throw them away. 0 = always try (CHISEL_QDT_SKIP_BAD). OFF since 2026-12-09 with local_bad: once every lay is
    // kept, nothing is thrown away (CHISEL_QDT_SKIP_BAD=0.4 brings it back).
    float local_skip_bad = 0.0f;
    // Band lay (experiment 2026-12-09, the smile crease): instead of growing the stretched quads to a rectangle of the
    // grid, cut a band along the line the stroke moved most (its spine, from the displacement) and lay that as one
    // patch, so the rows bend with the crease. Off by default; CHISEL_QDT_BAND=1, harness QDT_BAND=1.
    bool  local_band    = false;
    // Trace lay (v0.5.0 test, dyntopo-v050-sketch.md): each stretched piece is laid as it is, any shape, by the
    // traced Patch Layout (the remesher; masked remesh's engine) instead of grown to a rectangle of the grid and
    // filled as one patch. No rectangle, no chop, no refusal for a pole in the way: the trace places its own poles.
    // Needs the GPU solvers below (the app's native GL build hands them over); without them, or where the trace
    // fails on a piece, that piece falls back to one patch. Dev: CHISEL_QDT_TRACE=0|1.
    bool  local_trace   = false;
    // Rounds of relax on what a trace laid (each: halfway to the middle of the quads round it, then back onto the
    // stroke's surface; border points held). Untangles the leaning / folded quads where small patches meet, which a
    // Smooth stroke straightened by hand. 0 = off. Dev: CHISEL_QDT_TRACE_RELAX=N.
    int   local_trace_relax = 10;
    int   local_trace_max = 2500;  // regions with more quads than this to re-lay skip the trace (one patch, fast)
    int   local_relax_rings = 3;   // the pen-up relax reaches this many rings of kept points past the border, fading
    bool  local_guide = true;   // the traced lay follows the stretched quads' directions (LocalOptions::guide_old)
    patch_layout::CountSolver trace_counts = nullptr;
    patch_layout::FieldSolver trace_field  = nullptr;
    patch_layout::LoopSolver  trace_loops  = nullptr;
    patch_layout::RelaxSolver trace_relax  = nullptr;
    // Pen-up time limit for the re-lay, retries included: past it no more pieces are sized up and no further
    // chop wave starts (one whose last wave says it would end past it neither), and the stroke is left as it is.
    // A lay is all or nothing, so stopping early throws the work away rather than leaving half a lay. 2026-12-10:
    // a stroke on a 1.7k-pole model froze 1.5 s for a lay worse than what it replaced; kept lays took up to 0.22 s.
    // 0 = no limit (CHISEL_QDT_BUDGET=ms).
    float local_budget_ms = 300.f;
    float local_band_w  = 2.0f;   // the band's half-width past the crease's own walls, in quads
    int   local_relax_more = 40000;   // the traced lay's GPU relax goes on until settled (LocalOptions::relax_more)
    bool  local_unfold  = true;   // folds the relax leaves are ironed out before a piece is given up (unfold_spots)
    float local_shape   = 2.0f;   // ...and is given up if the stroke's surface is further than this from the lay, in quads
    float local_crumple = 0.03f;  // ...or if the lay folded at more edges than this per quad before the ironing
    float local_beats   = 0.8f;   // ...or if its bad quads cover more than this x the share the stroke's covered
    // local_trace_max where the GPU does every stage of the trace: 7-10k quads take a few seconds in the background
    // there, and one patch stretched over a pull that size folds or comes out several times too dense.
    int   local_trace_max_gpu = 12000;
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

// Replace a tube a pull grew (a horn: quads stretched past regrid_growth, one opening, long for its width) by a clean
// grid: rings at even distance from the opening, one column per opening vertex, ring spacing = ring width (square
// quads), a rectangular cap at the tip. The new vertices are sampled on the surface as it is now (their parents and
// weights say from which old triangle). The new vertices take the old inner vertices' ids first (`reused`), the rest
// are appended; inner vertices left over (rare: the grid is denser than the stretched patch) keep their id with no
// faces (`orphans`). `region` loses the orphans and gains every vertex laid (`made`).
struct RegridStats {
    const char*      why = nullptr;   // why it didn't (nullptr = it did)
    int              rings = 0, columns = 0, cap_a = 0, cap_b = 0, faces_removed = 0, faces_added = 0;
    int              reductions = 0, tip_columns = 0;   // bands that dropped columns; columns left at the cap
    int              tubes = 0;                          // pen_up runs it until it declines (mirror pulls two)
    float            length = 0, opening_radius = 0;
    double           ms = 0;
    std::vector<int> orphans, reused, made;
    std::string      note;            // local lay: what it did or why not, one line
    int              pieces = 0;      // local lay: pieces laid
    bool             band = false;    // local lay: laid (or tried) as a band along the stroke (Params::local_band)
    int              mirror_points = 0, mirror_twinned = 0;   // local lay with mirror: points to lay, those with a twin
};
// `laid` (one flag per vertex, may be shorter than the mesh): vertices an earlier regrid laid, left alone.
RegridStats regrid_tube(Mesh& m, std::vector<int>& region, const std::vector<float>& pre, const Params& p,
                        const std::vector<char>* laid = nullptr);

// The pen-up pass on the quad view, after the stroke's positions are in: square up what the stroke bent, cut
// passes, close the odd ends, square up again. `pre` = positions before the stroke, `sculpted` = after it (3 floats
// per vertex each); `region` = what the stroke touched, grown by what the cuts made.
struct PenUp {
    Stats  refine, close;
    int    squared = 0;
    int    nv_refined = 0;
    double ms_square = 0;
    RegridStats regrid;   // run first when Params::regrid is on
    int    chords = 0, chord_quads = 0, chords_refused = 0;   // coarsen: strips taken out, their quads, refused
    int    diag = 0;                                          // coarsen: single quads merged corner to corner
    double ms_coarsen = 0;
    std::vector<int> gone;   // vertices coarsen merged away (no faces left; they sit on the survivor)
};
PenUp pen_up(Mesh& q, std::vector<int>& region, const std::vector<float>& pre, const std::vector<float>& sculpted,
             const Params& p);

// A pen-up's whole input, to replay a real stroke offline (the app: CHISEL_QDT_DUMP=prefix keeps the last 16;
// quad-dyntopo-harness: qdt_draw --replay FILE OUT.obj). Binary, this build's Params layout.
bool dump_pen_up(const char* path, const Mesh& q, const std::vector<int>& region, const std::vector<float>& pre,
                 const std::vector<float>& sculpted, const Params& p);
bool load_pen_up(const char* path, Mesh& q, std::vector<int>& region, std::vector<float>& pre,
                 std::vector<float>& sculpted, Params& p);

}  // namespace quad_dyntopo

#ifndef QDT_STANDALONE
// ---- The app side: the sculpt mesh is triangles, paired into quads by quad_diag ----
struct Mesh;
struct TopoEdit;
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
    // old vertex ids new vertices were laid on (a tube regrid; tri dyntopo, on ids no triangle used): their colour /
    // mask / density before and after (positions are in moved). Each list is empty when the mesh has no such channel.
    std::vector<uint32_t> reused, recolor0, recolor1;
    std::vector<float>    remask0, remask1, reden0, reden1;
    // Paint layers. The colour lists above belong to the layer that was active then, `color_id` (PaintLayer::id, 0 =
    // Base, also without layers). Every other layer: a new vertex mixes its three source vertices again on each redo
    // (made / made_src / made_w; tri dyntopo only), so layers added or merged in between get theirs too, and `under`
    // is what the reused ids held, per layer, for undo.
    uint32_t color_id = 0;
    std::vector<uint32_t> made, made_src;      // the new vertices' ids; 3 sources each
    std::vector<float>    made_w;              // 3 weights each
    struct LayerPx { uint32_t id = 0; std::vector<uint32_t> px0; };   // px0: one per `reused`
    std::vector<LayerPx> under;
    // Tri dyntopo's edge lengths (MeshEntity::dyn_ref) across this patch, so undo and redo put them back instead of
    // measuring a refined mesh as if it were the original: those of vertices vc0..vc1, and old ids whose length changed
    // (an area the Remesh key laid afresh). has_ref false = not known, the next stroke measures.
    bool has_ref = false;
    std::vector<float>    add_ref;
    std::vector<uint32_t> ref_ids;
    std::vector<float>    ref0, ref1;
    size_t bytes() const {
        size_t lay = made.size() + made_src.size() + made_w.size();
        for (const LayerPx& l : under) lay += l.px0.size();
        return lay * 4 + (slots.size() + idx0.size() + idx1.size() + moved.size() + add_color.size()) * 4 + qd0.size() + qd1.size()
             + (moved0.size() + moved1.size() + add_pos.size() + add_mask.size() + add_density.size()) * 4
             + (reused.size() + recolor0.size() + recolor1.size() + remask0.size() + remask1.size() + reden0.size()
                + reden1.size()) * 4
             + (add_ref.size() + ref_ids.size() + ref0.size() + ref1.size()) * 4;
    }
};
// Adjacency and normals are redone where the patch reaches, or everywhere when it reaches most of the mesh. `edit`
// (optional) says which, for the copies of the mesh (edit->ok false = everywhere).
void topo_patch_apply(::Mesh& m, const TopoPatch& p, bool forward, ::TopoEdit* edit = nullptr);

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
// A stroke the pen-up skips (Smooth): the cache takes the mesh's positions as they are now, so the next stroke's
// "before" is this one's result, not the last pen-up's.
void cache_sync_positions(Cache& c, const ::Mesh& m, uint32_t entity);

struct AppStats {
    Stats  refine, close;
    int    poles0 = 0, poles1 = 0;
    double ms_sync = 0, ms_write = 0, ms_square = 0;
    int    squared = 0;          // vertices square-up moved (both rounds)
    double ms_patch = 0, ms_wmesh = 0, ms_adj = 0, ms_norm = 0;   // ms_write, broken down
    int    nv_refined = 0;       // vertex count after the cut passes: past it, close() made them
    RegridStats regrid;
};
// Pen-up: refine what the stroke touched and write it into m (indices, quad_diag, new vertices with colour /
// mask / density from their parents, normals, adjacency). Fills `patch`. False = nothing changed.
bool after_stroke(Cache& c, ::Mesh& m, uint32_t entity, const std::vector<uint32_t>& touched, const Params& p,
                  TopoPatch& patch, AppStats& st);

// after_stroke in three steps, so the slow middle one can run off the main thread (native: a traced lay can take
// seconds, and a window that stops answering for ~5 s gets greyed out by Windows). begin and write touch the
// mesh: main thread. lay touches only the cache (and the layout's GPU solvers it is handed): any thread, while
// nothing else uses the cache. write re-checks the mesh is still the one begin read; false = nothing changed.
struct StrokeLay {
    uint32_t vc0 = 0;
    std::vector<int> region;
    std::vector<float> pre, before;
    PenUp pu;
    bool go = false;        // begin found something to do
    bool laid = false;      // lay changed the cache's mesh: write has something to write
};
bool after_stroke_begin(Cache& c, const ::Mesh& m, uint32_t entity, const std::vector<uint32_t>& touched,
                        StrokeLay& L, AppStats& st);
void after_stroke_lay(Cache& c, const Params& p, StrokeLay& L, AppStats& st);
bool after_stroke_write(Cache& c, ::Mesh& m, uint32_t entity, const std::vector<uint32_t>& touched, StrokeLay& L,
                        TopoPatch& patch, AppStats& st);

}  // namespace quad_dyntopo
#endif
