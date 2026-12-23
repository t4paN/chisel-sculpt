#pragma once
// Quad flow patch layout (M3, port of the flowshading/layout.py + chords.py prototype).
//
// Input: a layout graph drawn on the sculpt — arcs = vertex paths that fence the surface
// into regions (islands, facing patches, landmark lines, cuts). Output: an all-quad mesh
// whose poles sit only where the layout put them: at region corners, in the middle of 3-
// and 5-sided regions, and as 3/5 pairs where a patch's facing sides differ.
//
// Pipeline (each stage mirrors a layout.py function of the same name):
//   refresh        regions, smoothed arc shapes, nodes, the sectors round each node
//   enough_nodes   every region gets at least four border nodes
//   corners        given: the traced layout's (or the quads' of a quad-mesh input)
//   quantize       whole cell counts per arc (Options::count_solver; 3/5 pole pairs allowed at a price)
//   fill           each patch as a grid / middle-pole n-gon / row pattern, Coons-mapped
//   relax          area-weighted smoothing on the sculpt, re-mirrored every round
//   size fit       rows re-counted per region until cell sizes even out; best round kept
//
// Row counts: Options::count_solver (layout_gpu.cpp, the GPU swarm), required. Until 2026-12-04 HiGHS (a MILP
// solver) backed it up and picked the graph layout's corners (merge_small, fast pick + repair); both went with it,
// so build() needs given corners. The graph itself (build_graph, Flow lines as borders) still builds.
#include <algorithm>
#include <array>
#include <complex>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <functional>
#include <vector>

namespace patch_layout {

// Web: the layout runs on an emscripten fiber, a slice per frame (sdf.cpp). yield_point() sits in its long loops;
// the hook swaps back to the frame once the slice is spent. Null (native, the CLI) = one pointer test.
extern void (*yield_hook)();
inline void yield_point() { if (yield_hook) yield_hook(); }

struct Graph {
    std::vector<double>  V;        // xyz per sculpt vertex
    std::vector<int32_t> F;        // 3 vertex ids per triangle
    struct Arc {
        std::vector<int32_t> path; // sculpt vertex ids, node to node (closed loop: first == last)
        bool landmark = false;     // a landmark line: never merged away, shaped by lm_pts
    };
    std::vector<Arc>    arcs;
    std::vector<double> lm_pts;    // xyz samples along the landmark lines (both halves)
};

// The row-count problem handed to another solver (layout_gpu.cpp: a swarm on the GPU). Each 4-sided patch:
// facing sides equal; each 3-/5-sided one: border even, spokes >= 1 and within spoke_ratio; every arc >= 1;
// mirrored arcs equal. Cost per arc: w * (chords of d^2 through 0 1 2 3 5 8 13 20) with d = |n - t| (lin: w * d),
// (the cost the HiGHS solve used, before 2026-12-04). An answer is checked again on return.
struct CountProblem {
    int na = 0;
    std::vector<double> t, w;                          // per arc: target cells, cost weight
    bool lin = false;
    std::vector<std::array<int, 2>> regs;              // per arc: its two patches
    std::vector<std::vector<std::vector<int>>> sides;  // per patch: its sides, each a list of arcs (empty = none)
    std::vector<int> atw, rt;                          // mirror twins of arcs / patches; empty = not mirrored
    double spoke_ratio = 10.0;
    std::vector<int> start;                            // a valid answer to start from (the round before), or empty
    // 3/5 pairs (the last-resort round, when facing sides can't all match): a 4-sided patch with pair_ok may have
    // unequal facing sides, priced pair_price + pair_w x (|d1| + |d2|), its border even and every side over
    // |d1| + |d2|. pair_price < 0: none.
    double pair_price = -1.0, pair_w = 0.0;
    std::vector<char> pair_ok;                         // per patch
};
using CountSolver = bool (*)(const CountProblem&, std::vector<int>& cnt);
// The fill's relax rounds handed to another solver (layout_gpu.cpp: the same rounds on the GPU, in floats).
// The sculpt, flat: corners (xyz), triangles, unit face normals, the face across the edge opposite each corner
// (-1: open), mirror twins per corner / per face (empty: no exact mirror). The points: quads (4 each), each
// point's quad neighbours and quads (CSR), free = it moves, twin = its exact mirror twin or -1 (empty: no twin
// pass). Each round, as fill() in patch_layout.cpp: every free point goes step of the way to its neighbours'
// mean (area_w of it toward its quads' area-weighted centres), flat to its face and walked along the sculpt;
// then twins meet halfway. Every point must already have a spot on the sculpt (face >= 0).
struct RelaxProblem {
    std::vector<float> V, fn;
    std::vector<int> F, fadj, tw, ftw;
    std::vector<int> quads, nb_off, nb, vq_off, vq, twin;
    std::vector<unsigned char> free_;
    int rounds = 0;
    int more = 0;            // up to this many rounds past `rounds`, until the points settle
    double area_w = 0, step = 0.6;
};
// X (3 a point), pf / pb (each point's face, its 3 weights): the start in, the relaxed points out; false = no
// answer (the CPU relaxes)
using RelaxSolver = bool (*)(const RelaxProblem&, std::vector<double>& X, std::vector<int>& pf, std::vector<double>& pb);

struct Options {
    CountSolver count_solver = nullptr;   // the row counts (required)
    RelaxSolver relax_solver = nullptr;   // set: the fills' relax rounds there first (the CPU when it gives up)
    int    quads        = 4300;    // target quad count
    int    corner_quads = 68700;   // density the arc targets print at (corners are given now)
    double spoke_ratio  = 10.0;
    double mis_w        = 0.3;     // price per cell a pair's facing sides differ (the paper: ~100x the length term)
    bool   relax_all    = false;   // relax moves border points + corners too (no landmark lines to keep)
    int    len_mode     = 0;       // row counts vs target: 0 = |n - t|, 1 = (n - t)^2, 2 = (n - t)^2 / t
    double pair_price   = 2.0;     // facing sides may differ (one 3/5 pair); <= 0 = never
    bool   self_sym_pairs = true;  // regions crossing the mirror line may take pairs
    int    fit_sizes    = 4;       // size-fit rounds after the first fill
    int    relax        = 300;
    int    relax_more   = 0;       // GPU relax only: up to this many rounds past `relax`, until the points settle
    double area_w       = 1.0;     // 0 = plain smoothing, 1 = pull towards bigger neighbour cells
    bool   sym          = true;    // keep the layout mirrored when the sculpt is
    double midline_span = 4.0;     // a wire of mirror-line patches whose rungs want counts this far apart gets poles on the line; 0 = off
    // Traced layouts (flowshading/trace_layout.py): the surface is a quad mesh as tris, faces
    // 2k and 2k+1 = quad k, and a patch's corners are where it owns just one quad. Corners are
    // taken as given (no corner pick, no repair, no sliver merge).
    bool   quad_corners = false;
    // Traced layouts from a field (flowshading/qw_layout.py): "vert face" per line = a patch corner
    // at that vert, on the patch holding that face. Taken as given, like quad_corners.
    std::string corners_file;
    std::vector<std::pair<int, int>> corners;   // the same, in memory (trace_layout's output)
    // Local Patch Layout (C2): the open surface's border loops (graph vertex ids, in order), pinned: each of their
    // edges is one cell, their vertices are the result's points as they are (never relaxed), and every node on
    // them is a corner or not by its angle (90 degrees a quad). The result may end there (one quad an edge), its
    // winding is left as the fill made it. Empty = a closed surface, as ever.
    std::vector<std::vector<int>> pin_loops;
    // Tips the relax must not drain (graph vertex ids: a pulled horn's end). The relax slides points over the surface
    // toward their neighbours, and on a cone that is down, off the tip; free points within 8 h of one are also pulled
    // toward the middle of the sculpt nearest them, so they climb back into it. Such a fill relaxes on the CPU.
    std::vector<int> hold_verts;
};

struct Result {
    std::vector<double>  X;        // xyz per quad-mesh vertex
    std::vector<int32_t> Q;        // 4 vertex ids per quad
    std::vector<int32_t> qpatch;   // region per quad
    int    poles  = 0;
    double spread = 0.0;           // std / mean of quad areas
    std::vector<int> pt_vert;      // per point: the pinned graph vertex it is (Options::pin_loops), -1 = new
};

// Graph building (layout.py build_graph): islands by curvature + facing, their borders as
// arcs, then sharp bends, landmark lines, ring cuts and cuts across narrow necks.
struct GraphOptions {
    double close     = 0.12;   // borders shorter than this between a ring's two ends close (share of radius)
    double min_width = 0.05;   // feature islands thinner than this dissolve
    double collar    = 0.06;   // ring put back round a mostly wrapped island
    double width     = 0.3;    // regions narrower than this get cut across
    double max_region = 0.04;  // patches over this share of the surface split into round pieces; 0 = off
    double max_shape  = 2.3;   // ...if also out of round: (longest walk across)^2 / area over this (disc ~1.3)
    std::string dump_prefix;   // dev: per-stage label maps as PREFIX-L-<stage>.txt
};
// lines: xyz polylines (landmark creases); each becomes a border of the layout.
bool build_graph(const std::vector<double>& V, const std::vector<int32_t>& F,
                 const std::vector<std::vector<double>>& lines, const GraphOptions& o, Graph& out);
// layout.py --landmarks format: "x y z" per line, a blank or comment line ends a polyline.
bool load_landmark_lines(const std::string& path, std::vector<std::vector<double>>& lines, std::string& err);
bool save_graph_text(const std::string& path, const Graph& g);

// Text format written by flowshading/m3-highs/export_graph.py; V/F come from the OBJ.
bool load_graph_text(const std::string& path, Graph& g, std::string& err);
bool load_obj_tris(const std::string& path, std::vector<double>& V, std::vector<int32_t>& F,
                   std::string& err);
bool save_obj_quads(const std::string& path, const Result& r);

// Traced layout (port of flowshading/qw_layout.py; from the paper "Reliable Feature-Line Driven
// Quad-Remeshing", Pietroni et al. 2021): a smooth cross field with few singularities, then
// field-aligned paths traced in rounds and cleaned up until every patch is a disc with 3..max_sides
// sides, no inward turn, even facing sides and its singularity in the middle. Fills out.arcs (V/F =
// the input) and lists each patch's corners as (vert, face) pairs for Options::corners.
// The cross field's linear system (patch_trace.cpp), for a solver elsewhere (layout_gpu.cpp): row f reads
// diag[f] x_f - sum_k coef[3f+k] x[nbr[3f+k]] = b_f, k over the face's 3 neighbours. Hermitian positive definite.
struct FieldSystem {
    int nf = 0;
    std::vector<int> nbr;
    std::vector<std::complex<double>> coef;
    std::vector<double> diag;
};
// x from scratch to relative residual tol; its = steps taken; false = no answer (the CPU solves it)
using FieldSolver = bool (*)(const FieldSystem&, const std::vector<std::complex<double>>& b,
                             std::vector<std::complex<double>>& x, double tol, int& its);
// The trace's field graph as it stands for the loops round (CSR: links start[n] .. start[n + 1] leave node n),
// for a solver that finds each start's shortest closed loop elsewhere (the GPU, layout_gpu.cpp)
struct LoopGraph {
    int nn = 0, nl = 0;
    const int* start = nullptr; const int* src = nullptr; const int* dst = nullptr; const int* mid = nullptr;
    const double* w = nullptr; const uint8_t* blocked = nullptr;
};
// loops[i]: start i's loop as links, the closing one last (empty: none); false = no answer (the CPU searches)
using LoopSolver = bool (*)(const LoopGraph&, const std::vector<int>& starts, std::vector<std::vector<int>>& loops);

struct TraceOptions {
    double lam       = 0.01;   // curvature pull vs smoothness
    double field_shift = 0.0;  // 0..<1: towards the smoothest field where nothing pulls (spreads singularities)
    double aniso_ref = 0.0;    // > 0: curvature pull weight = (|k1-k2| / whole bend / aniso_ref)^2; 0 = vs the median face
    int    ksmooth   = 10;     // curvature tensor smoothing passes
    double wcap      = 4.0;    // anisotropy weight cap (x median)
    int    seeds     = 30;     // loop seeds (on the +x half when mirrored)
    int    b2b       = 40;     // border-to-border starts per round
    double eps       = 0.1;    // length share in the path cost (the rest: drift across the field)
    int    max_sides = 5;      // the fill takes 3..5
    int    recur     = 6;      // rounds over patches that still break a rule
    int    quads     = 0;      // target quad count for the size rules (0 = one per mesh vert)
    double max_area  = 0.03;   // patches over this share of the surface split
    double min_cells = 9;      // ...patches under this many cells merge away in the clean-up
    double iso       = 1.7;    // 4 sides: real area vs side lengths' product outside [1/iso, iso] splits
    std::string dump_prefix;   // dev: PREFIX-graph.txt / -corners.txt / -labels.txt / -sing.txt
    // paths laid before any is traced and never dropped: closed vertex loops (the local layout's mask edge, the seam
    // of its doubled region), so every patch ends at them
    std::vector<std::vector<int>> fixed_loops;
    bool   keep_tunnels = false;   // trace the surface as given: no tiny-tunnel closing (the local layout's doubled
                                   // region is a torus when the region is a ring, and its vertex ids must stay put)
    FieldSolver field_solver = nullptr;   // set: the field's linear solve there first (the CPU when it gives up)
    LoopSolver loop_solver = nullptr;     // set: the loops round's searches there first (likewise)
    // Old flow (the local layout's LocalOptions::guide_old): xyz per face of the input, a direction the field
    // wants there in place of the curvature's (0 0 0 = none, the curvature as usual), pulled with weight guide_w.
    std::vector<double> guide;
    double guide_w = 4.0;
    int    retries = 5;   // traces again with other seeds while patches break a rule (up to 5); 0 = keep the first
};
bool trace_layout(const std::vector<double>& V, const std::vector<int32_t>& F, const TraceOptions& o,
                  Graph& out, std::vector<std::pair<int, int>>& corners);

// The app's relax rounds for a layout of `quads` quads. 300 was tuned on ~75k-quad merges; relax evens the grid
// out over a fixed number of quads per round, so a denser merge needs proportionally more to reach as far on
// the surface. With 300 at 600k the stretch and shear stayed as swirls across the skull; 2400 cleared them
// (goggins at R512, 2026-12-05). Capped at that 2400: past it the rounds cost minutes (untested beyond).
inline int relax_rounds(int quads) {
    const double k = double(quads) / 75000.0;
    return int(300 * std::min(std::max(k, 1.0), 8.0));
}
// Runs the whole pipeline; progress goes to stdout as "[stage] ..." lines.
bool build(const Graph& g, const Options& o, Result& out);

// ---- Local Patch Layout (patch_local.cpp; spec: local-patch-layout-spec.md in the CHISEL root) ----
// Re-lay a region R of a mesh and stitch it into the rest, K, which never changes: no K vertex moves, no K face is
// rewritten or re-paired, no K id changes. B = the border between them, loops of edges with R on one side and K
// on the other.
//
// The mesh as the app holds it: triangles, paired into quads by quad_diag (Mesh::quad_diag).
struct LocalMesh {
    std::vector<double>  V;          // xyz per vertex
    std::vector<int32_t> F;          // 3 per triangle
    std::vector<uint8_t> quad_diag;  // per triangle: its edge k (F[3t+k] -> F[3t+(k+1)%3]) shared with its quad mate, 0xFF = lone
};
// OBJ polygons in order: a quad (a b c d) -> (a b c) + (a c d) as the app splits it, a triangle as is, bigger
// polygons fanned into lone triangles. face_tri[f] .. face_tri[f + 1] = OBJ face f's triangles.
bool load_obj_local(const std::string& path, LocalMesh& m, std::vector<int>& face_tri, std::string& err);
// Quads where both halves flag the same edge, lone triangles as they are, in triangle order.
bool save_obj_local(const std::string& path, const LocalMesh& m);
// mate[t] = the triangle sharing t's diagonal, or -1 (quad_diag that the mate doesn't flag back reads as lone)
void local_mates(const LocalMesh& m, std::vector<int>& mate);

struct LocalBorder {
    struct Loop {
        std::vector<int32_t> v;      // closed, R on the left: v[i] -> v[(i + 1) % n], one entry per edge
        int    comp = -1;            // the R component it bounds
        double length = 0, min_edge = 0, max_edge = 0;
    };
    struct Comp {                    // one connected piece of R
        int tris = 0, quads = 0, verts = 0, edges = 0;
        int loops = 0, border_edges = 0;
        int euler = 0, genus = 0;    // V - E + F of the piece; genus = (2 - loops - euler) / 2
    };
    std::vector<Loop> loops;
    std::vector<Comp> comps;
    std::vector<int>  comp;          // per triangle: its R component, -1 = K
    int open_edges = 0, bad_edges = 0;   // input: edges with one face; edges with 3+ faces or both faces one way
    int pulled_halves = 0;           // quads R split in two: the R half given back to K
    int pinch_fixes = 0;             // vertices where B touched itself: the R faces round them given back to K
    int parity_moves = 0;            // lone triangles moved across B to make a piece's border even
    int pinches = 0;                 // left after fixing
    bool        ok = false;          // every piece a disc or an annulus (or more loops) with no handle, B even
    std::string why;                 // when not ok
};
// Small leftovers of mask pulled into R (the one place where masked faces are re-laid): specks, slivers and spikes
// thinner than 4 quads, 40 triangles at most and 2% of the masked ones, with more than half their outline on R. A gap
// left between brush dabs, not something masked on purpose; the message counts them. mate: a triangle's other quad
// half, -1 = none. Returns how many, their triangles in tris.
int absorb_mask_bits(const std::vector<double>& V, const std::vector<int32_t>& F, const std::vector<int32_t>& mate,
                     std::vector<char>& in_r, int& tris);
// in_r: per triangle, 1 = R. Gives split quads and the faces at pinches back to K (R only shrinks there: what was
// masked stays kept) and fixes odd borders by moving one lone triangle across (all of it changes in_r: that is the
// selection, before anything is laid), then finds the loops and pieces.
bool local_border(const LocalMesh& m, std::vector<char>& in_r, LocalBorder& b);
// C5: in_r (whole quads of it; per triangle, 1 = R) grown to a rectangle of the quad grid: the box of its cells plus
// margin quads each way, a side kept shorter where it would take a pole in. A rectangle's border has four corners,
// which the one-patch fill wants. False (in_r untouched, note says why) when the region's own box holds a pole or
// the grid can't be walked; true with a note of the box's size.
// The quad grid of m (quads, their corners, who's across each edge), built once and handed to the calls below on
// the same m: each call built its own, ~100 ms on a stroke's cut-out however small the piece (2026-12-10: 7 pieces
// = 0.7 s at pen-up). Optional: null = build it here.
struct LocalQuadIndex;
std::shared_ptr<const LocalQuadIndex> local_quad_index(const LocalMesh& m);
bool local_rect_region(const LocalMesh& m, std::vector<char>& in_r, int margin, std::string& note,
                       const LocalQuadIndex* idx = nullptr);
// C5 chop: a piece no one rectangle fits (a pole in its box: a long Draw stroke across a pole) cut along grid lines
// traced out of the poles near it into pole-free blocks, each block's share grown to its own rectangle (walls: the
// lines; margin as above; a pole may sit on a rectangle's corner). rects: per block, a triangle mask (1 = R). False
// (note says why) when a block's share isn't a rectangle of its block.
bool local_chop_region(const LocalMesh& m, const std::vector<char>& in_r, int margin,
                       std::vector<std::vector<char>>& rects, std::string& note, const LocalQuadIndex* idx = nullptr);
// One "[local-layout-audit]" line: K's faces (vertex triples + quad pairing) all still there, K's and B's vertices
// at their exact positions, the result closed and manifold (every edge two faces, opposite ways), no vertex unused,
// no new vertex at the origin or not finite. True = clean.
bool local_audit(const LocalMesh& before, const std::vector<char>& in_r, const LocalMesh& after, std::string& line);
// After a lay: the laid points, B's and `rings` rings of kept points past B relaxed `rounds` times, each kept ring
// moving less, every round back onto before's surface. Topology untouched; kept points DO move (call it after
// local_audit). Returns how many points it moved.
// no_folds: when it leaves quads folded onto each other, also tried with every such move taken back; the fewer folds win.
int local_seam_relax(const LocalMesh& before, const std::vector<char>& in_r, LocalMesh& after, int rounds, int rings, bool no_folds = false);
// Before a masked remesh: the mask edge follows whole faces, so where strokes stretched them it is a row of long steps.
// The edge and `rings` rings either side slide along the surface, less with each ring, `rounds` times. Topology
// untouched; kept points DO move. in_r: per triangle, 1 = to be remeshed. hold_x0: points on the mirror plane stay on it.
// Returns how many points move: `moved` and where to, xyz each, in `pos`.
int local_ease_edge(size_t nv, const std::function<void(size_t, double*)>& at, const int32_t* F, size_t nt, const uint8_t* quad_diag,
                    const char* in_r, int rounds, int rings, bool hold_x0, std::vector<uint32_t>& moved, std::vector<double>& pos);
// Irons the spots where two neighbouring faces lie folded back on each other: the points within a few rings of the
// fold are smoothed off the surface, less the further out, over wider spots until none are left. Everything else
// stays. faces: 3 or 4 corners (the 4th -1 = a triangle); may: 1 = the point can move. onto(x, y): y = the closest
// point to x on the surface the faces stand for; the smoothed points walk back to it as far as nothing folds again.
// Returns the folds left; moved = the points it moved, far = the furthest any ended up from where it was.
int unfold_spots(std::vector<double>& V, const std::vector<std::array<int, 4>>& faces, const std::vector<char>& may,
                 const std::function<bool(const double*, double*)>& onto, std::vector<int>& moved, double& far);
// One flag per point (3 doubles each): 1 = no triangle of `m` with use[t] lies within `reach` of it.
std::vector<char> points_off(const std::vector<double>& pts, const LocalMesh& m, const std::vector<char>& use, double reach);

// C1 (patch_layout.cpp): each piece of R that is a disc laid as ONE patch: a support loop (a ring of quads along
// B, one per B edge; a corner quad where B turns sharply out, an extra one where it turns sharply in), then one
// grid inside it, corners picked so facing sides match and cells come out square. Placed through the region's
// own surface flattened onto a rectangle (Chart), relaxed on the old surface with B pinned. B keeps its ids; new
// vertices take R's old inside ids first, then append (any left over stay unused: the audit allows exactly
// those). Triangle slots stay put where they can (the app's undo records only changed slots): new triangles fill
// R's old slots first, then append; when there are fewer, the last triangles move into the gaps.
struct LocalOptions {
    bool   support = true;     // the support loop; false = the grid meets B directly (corners on B)
    int    relax   = -1;       // relax rounds; < 0 = relax_rounds(quads)
    // The traced lay's GPU relax: up to this many rounds past those, until the points settle. A round evens the grid
    // out over one quad, so what's enough depends on how far the patches reach: a wide flat back needed 15x
    // relax_rounds, and stopped there its rows stood as swirls round the poles (2026-12-23).
    int    relax_more = 0;
    double area_w  = 1.0;      // as Options::area_w
    double sharp   = 45.0;     // B turning this many degrees or more (either way) at a vertex = a corner for the loop
    // C3 size: the region gets about (its area / B's mean edge squared) x detail quads; when its border alone gives
    // fewer, rings and racetracks (closed rows, 3/5 pole pairs where they turn) add the rest inside. 0 = off.
    double detail  = 1.0;
    // The masked remesh: detail counts from the region's own density, not B's edge (a coarse body laid at the size of the
    // dense neck it's masked at came out 10x too fine and crumpled). Off = quad dyntopo, whose regions are fresh pulls.
    bool   own_density = false;
    // Sized relax: a lay coarser than B (detail < 1) meets B at B's spacing, and the relax's area pull evens every
    // quad to one size, so the change squeezed into the rows by B (0.75 x 1 cells there, 2026-12-08). With
    // sized > 0 each quad's pull is weighed against a target area: B's cell at B, the lay's cell `sized` rings in,
    // a straight ramp between. Topology unchanged. 0 = off; CHISEL_LOCAL_SIZED=N overrides.
    int    sized   = 0;
    // Corner turns (parked 2026-12-08, off): where the region wants fewer quads than B's spacing gives, K rows at each of the
    // patch's corners turn from one side out of the next, so the core is (a - 2K) x (b - 2K) and fans out from B;
    // the 3/5 pole pairs stack along the diagonals instead of along the rim. CHISEL_LOCAL_TURNS=0|1 overrides,
    // CHISEL_LOCAL_TURN_OFFS=N forces how far in from the corner they turn.
    bool   turns   = false;
    // C2: each piece traced (the whole-mesh Patch Layout on the region inside the support loop) and filled with the
    // loop's inner edge pinned; a piece where that fails falls back to C1's one patch (discs only). Needs the GPU
    // row counts (count_solver); the others are optional, as for build() / trace_layout().
    bool        trace = true;
    // Iron: before laying, the unmasked part's own points are smoothed this many rounds (Taubin, so it doesn't
    // shrink), B held still: a pull that stretched too few polygons leaves a jagged, unevenly spaced surface, and
    // laying onto it copies the breakage. Only when over 5% of R's inside edges are creased past 25 degrees; 0 = never.
    // Dev: CHISEL_LOCAL_IRON=N forces N rounds (0 = off).
    int         iron = 60;
    // Tips: where the surface closes round a point (a pulled horn's end), the relax slides the laid points down off
    // it and the shape comes out blunt and short. A point whose angle deficit, summed over a disc of 2 border edges,
    // is at least tip_deficit radians (a cone sharper than ~57 degrees half-angle at 1) and the most in 4 border
    // edges round it is a tip: the laid points within 8 border edges of it are pulled toward the middle of the old
    // surface nearest them (Options::hold_verts in a traced fill). 0 = off. Dev: CHISEL_LOCAL_TIP=X overrides (0 = off).
    double      tip_deficit = 1.0;
    // Size-fit rounds of a traced piece (Options::fit_sizes): each is a whole count solve + fill, ~0.2 s. Masked
    // remesh keeps 3; a dyntopo pen-up takes the first fill (0). Dev: CHISEL_LOCAL_FIT=N.
    int         fit_sizes = 3;
    // C2: the field follows the old quads' own directions inside each piece (where they are still fair quads:
    // corners within ~30 degrees of square, sides within 3x), so a re-lay carries the flow that was there
    // (rings round a socket stay rings). Where there are no fair quads, the curvature as before.
    bool        guide_old = false;
    // Re-traces of a piece whose patches still break a rule (TraceOptions::retries). Quad dyntopo's pen-up: 0 (each
    // is a whole trace, ~1 s on a big grab, and they rarely came out clean).
    int         trace_retries = 5;
    double      guide_w   = 4.0;
    // Corners wanted (4 x xyz, in order round the region; empty = pick them by shape): the plain grid whose corners
    // sit nearest these. A band laid along a curved stroke (quad dyntopo's band lay) knows where its ends are; the
    // shape score alone picks a square-ish split of a long staircase border and runs the grid diagonally across it.
    std::vector<double> corners;
    CountSolver count_solver = nullptr;
    RelaxSolver relax_solver = nullptr;
    FieldSolver field_solver = nullptr;
    LoopSolver  loop_solver  = nullptr;
};
struct LocalStats {
    int pieces = 0, skipped = 0;               // laid; not discs (C2)
    int quads = 0, new_verts = 0, reused_ids = 0, spare_ids = 0;
    int poles_in = 0, poles_b = 0;             // valence != 4 inside the new quads; on B (quad meshes only)
    int corners_out = 0, corners_in = 0;       // support-loop corner quads (B turning out / in)
    double size_p10 = 0, size_med = 0, size_p90 = 0;   // new quads' mean edge / B's mean edge (1 = matches)
    int target_quads = 0, rings = 0, tracks = 0;   // C3: quads aimed at; closed rows added (rings both ways, racetracks one way)
    int traced = 0, patches = 0;               // C2: pieces laid by the trace; their patches
    int tips = 0;                              // tips found and pulled into (LocalOptions::tip_deficit)
    int bad = 0;                               // laid quads stretched past 2:1 or leaning past 35 degrees
    double stretch_med = 0, stretch_p90 = 0, lean_med = 0, lean_p90 = 0;
    std::vector<int> new_faces;                // output face ids (OBJ order of save_obj_local) of the laid quads
    // each laid vertex (output id) and its spot on the old surface (an input triangle, -1 = none; 3 weights), so
    // the app can carry colour / mask / density over
    std::vector<int> new_ids, src_tri;
    std::vector<float> src_bary;
    std::string why;                           // skipped pieces, or why nothing was laid
    double ms = 0;
};
bool local_lay(const LocalMesh& m, const std::vector<char>& in_r, const LocalBorder& b, const LocalOptions& o,
               LocalMesh& out, LocalStats& st);

// Mirror (local-patch-layout-spec.md, decision 4). A piece of R whose twin across x = 0 is also in R (every one of
// its triangles' mirror images is a triangle of the twin piece) is laid once and copied mirrored onto the twin, so
// the two sides match vertex for vertex. A piece crossing x = 0 is laid as it is (the trace keeps it mirrored where
// it can); one whose twin is kept (masked) is laid alone. Both sides are laid and the better copied (the trace can
// fail on one twin and not on its mirror image). A piece whose twin is kept (masked) is laid alone: a kept face is never touched to make anything symmetric.
// Twins are found by position (mutual nearest, within a quarter of R's mean edge: mirrored sculpts drift), then
// whole faces must line up. Without twin pieces this is local_lay.
// How bad a lay came out (lower = better): bad quads %, poles per sqrt(quads), distance from the wanted count.
double local_score(const LocalStats& s);
struct MirrorStats { int pairs = 0, self = 0, alone = 0, side = 0;     // side: 0 = the lower twins laid, 1 = the higher
                     int points = 0, twinned = 0; };                    // R's points, and those with a mirror twin
bool local_lay_mirrored(const LocalMesh& m, const std::vector<char>& in_r, const LocalBorder& b, const LocalOptions& o,
                        LocalMesh& out, LocalStats& st, MirrorStats& ms);

} // namespace patch_layout
