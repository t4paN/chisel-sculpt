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
#include <string>
#include <utility>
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
};

struct Result {
    std::vector<double>  X;        // xyz per quad-mesh vertex
    std::vector<int32_t> Q;        // 4 vertex ids per quad
    std::vector<int32_t> qpatch;   // region per quad
    int    poles  = 0;
    double spread = 0.0;           // std / mean of quad areas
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
    FieldSolver field_solver = nullptr;   // set: the field's linear solve there first (the CPU when it gives up)
    LoopSolver loop_solver = nullptr;     // set: the loops round's searches there first (likewise)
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

} // namespace patch_layout
