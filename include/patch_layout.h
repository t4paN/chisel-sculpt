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
//   merge_small    sliver regions join a neighbour
//   enough_nodes   every region gets at least four border nodes
//   corners        fast corner pick (small MILP) + local repair scored by real cell counts
//   quantize       whole cell counts per arc (MILP; 3/5 pole pairs allowed at a price)
//   fill           each patch as a grid / middle-pole n-gon / row pattern, Coons-mapped
//   relax          area-weighted smoothing on the sculpt, re-mirrored every round
//   size fit       rows re-counted per region until cell sizes even out; best round kept
//
// The solver is HiGHS (external/highs). Without it (CHISEL_HAS_HIGHS unset, the web
// default) build() reports failure and does nothing.
#include <cstdint>
#include <string>
#include <vector>

namespace patch_layout {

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

struct Options {
    int    quads        = 4300;    // target quad count
    int    corner_quads = 68700;   // density corners are picked at (same layout at every count)
    double pole_price   = 0.6;
    double mid_price    = 1.0;     // pole in the middle of a 3-/5-sided region
    double round_min    = 0.8;     // only regions this round may take a middle pole
    double round_max    = 1.25;
    double short_price  = 1.0;     // fast pick: a side shorter than two cells
    double len_w        = 0.15;    // repair: weight of cell-count misfit
    double spoke_ratio  = 10.0;
    double pair_price   = 2.0;     // facing sides may differ (one 3/5 pair); <= 0 = never
    double min_region   = 40.0;    // regions under this many cells (at corner_quads) merge; 0 = off
    bool   self_sym_pairs = true;  // regions crossing the mirror line may take pairs
    int    fit_sizes    = 4;       // size-fit rounds after the first fill
    int    relax        = 300;
    double area_w       = 1.0;     // 0 = plain smoothing, 1 = pull towards bigger neighbour cells
    int    max_eval     = 3000;    // repair: layouts scored at most
    bool   sym          = true;    // keep the layout mirrored when the sculpt is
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

// Runs the whole pipeline; progress goes to stdout as "[stage] ..." lines.
bool build(const Graph& g, const Options& o, Result& out);

} // namespace patch_layout
