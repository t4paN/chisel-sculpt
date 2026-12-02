// chisel-layout: runs the Quad flow patch layout headless on a sculpt + exported layout
// graph and writes the quad mesh. Dev tool for the M3 port: its "[stage]" lines are the
// ones flowshading/m3-highs/stages.py prints for the Python prototype.
//   chisel-layout MESH.obj GRAPH.txt|auto [--quads N] [--corner-quads N] [--pair-price P]
//                 [--min-region C] [--relax N] [--fit-sizes N] [--out OUT.obj]
//                 [--landmarks LINES.txt] [--graph-out G.txt] [--graph-only 1] [--dump PREFIX]
// GRAPH "auto" builds the layout graph in C++ (its "[gstage]" lines match
// flowshading/m3-highs/graph_ref.py) instead of reading one exported from Python.
// GRAPH "trace" traces it from a cross field (trace_layout; flowshading/qw_layout.py) and takes its
// corners as given: [--lam L] [--seeds N] [--b2b N] [--max-area A] [--min-cells C] [--iso I]
// [--trace-dump PREFIX] (PREFIX-graph.txt / -corners.txt / -labels.txt / -sing.txt).
// --preset quick: the traced layout's best settings so far in one word (anywhere on the line; flags
// given with it still win): curvature pull 0.5, 2 fills, one quad per mesh vertex, squared row
// lengths, pole pairs off, relax moving borders too, counts solved to within 2%. Orc / male head ~5-15 s.
#include "patch_layout.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s MESH.obj GRAPH.txt [--quads N] [--corner-quads N] [--pair-price P]"
                             " [--min-region C] [--relax N] [--fit-sizes N] [--out OUT.obj]"
                             " [--landmarks F] [--patches P.txt] [--graph-out G.txt] [--graph-only 1] [--dump PREFIX]  (GRAPH = auto: build it)\n"
                             "       %s MESH.obj trace --preset quick [--out OUT.obj]\n", argv[0], argv[0]);
        return 2;
    }
    patch_layout::Options o;
    std::string out = "layout-out.obj", landmarks, graph_out;
    bool graph_only = false;
    std::string patches;   // --patches FILE: each quad's patch (region) id, one per line, OBJ face order
    patch_layout::GraphOptions go;
    patch_layout::TraceOptions to;
    bool quick = false, quads_set = false, corner_set = false;
    for (int i = 3; i + 1 < argc; i += 2) {
        if (std::strcmp(argv[i], "--preset")) continue;
        if (std::strcmp(argv[i + 1], "quick")) { std::fprintf(stderr, "unknown preset %s (known: quick)\n", argv[i + 1]); return 2; }
        quick = true;
        to.aniso_ref = 0.5; o.fit_sizes = 1; o.mis_w = 20; o.pair_price = 0; o.len_mode = 2; o.relax_all = true; o.relax = 300;
        o.mip_gap = 0.02;   // row counts within 2% of the best: same layouts, ~4x faster than 0.01% (goggs R180 61 s -> 13 s)
        o.start_relay = false;  // fractional-spokes start: goggs R180 10.7 -> 4.1 s, but over 17 models 382 s on vs 295 off (meathead
                                // 64 vs 20 s); worst cases matter more (2026-12-02)
    }
    for (int i = 3; i + 1 < argc; i += 2) {
        const char* k = argv[i]; const char* v = argv[i + 1];
        if (!std::strcmp(k, "--preset")) continue;
        else if (!std::strcmp(k, "--quads")) { o.quads = std::atoi(v); quads_set = true; }
        else if (!std::strcmp(k, "--corner-quads")) { o.corner_quads = std::atoi(v); corner_set = true; }
        else if (!std::strcmp(k, "--pair-price")) o.pair_price = std::atof(v);
        else if (!std::strcmp(k, "--min-region")) o.min_region = std::atof(v);
        else if (!std::strcmp(k, "--relax")) o.relax = std::atoi(v);
        else if (!std::strcmp(k, "--fit-sizes")) o.fit_sizes = std::atoi(v);
        else if (!std::strcmp(k, "--quad-corners")) o.quad_corners = std::atoi(v) != 0;
        else if (!std::strcmp(k, "--corners")) o.corners_file = v;
        else if (!std::strcmp(k, "--mis-w")) o.mis_w = std::atof(v);
        else if (!std::strcmp(k, "--len")) o.len_mode = std::atoi(v);
        else if (!std::strcmp(k, "--mip-gap")) o.mip_gap = std::atof(v);
        else if (!std::strcmp(k, "--fit-time")) o.fit_time = std::atof(v);
        else if (!std::strcmp(k, "--start-relay")) o.start_relay = std::atoi(v) != 0;
        else if (!std::strcmp(k, "--relax-all")) o.relax_all = std::atoi(v) != 0;
        else if (!std::strcmp(k, "--out")) out = v;
        else if (!std::strcmp(k, "--landmarks")) landmarks = v;
        else if (!std::strcmp(k, "--graph-out")) graph_out = v;
        else if (!std::strcmp(k, "--graph-only")) graph_only = std::atoi(v) != 0;
        else if (!std::strcmp(k, "--dump")) go.dump_prefix = v;
        else if (!std::strcmp(k, "--patches")) patches = v;
        else if (!std::strcmp(k, "--max-region")) go.max_region = std::atof(v);
        else if (!std::strcmp(k, "--max-shape")) go.max_shape = std::atof(v);
        else if (!std::strcmp(k, "--lam")) to.lam = std::atof(v);
        else if (!std::strcmp(k, "--field-shift")) to.field_shift = std::atof(v);
        else if (!std::strcmp(k, "--aniso-ref")) to.aniso_ref = std::atof(v);
        else if (!std::strcmp(k, "--seeds")) to.seeds = std::atoi(v);
        else if (!std::strcmp(k, "--b2b")) to.b2b = std::atoi(v);
        else if (!std::strcmp(k, "--max-area")) to.max_area = std::atof(v);
        else if (!std::strcmp(k, "--min-cells")) to.min_cells = std::atof(v);
        else if (!std::strcmp(k, "--iso")) to.iso = std::atof(v);
        else if (!std::strcmp(k, "--trace-dump")) to.dump_prefix = v;
        else { std::fprintf(stderr, "unknown option %s\n", k); return 2; }
    }
    patch_layout::Graph g; std::string err;
    if (!patch_layout::load_obj_tris(argv[1], g.V, g.F, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    if (quick) {   // one quad per vertex of the merge surface, as the app's merge does
        const int nv = int(g.V.size() / 3);
        if (!quads_set) o.quads = nv;
        if (!corner_set) o.corner_quads = quads_set ? o.quads : nv;
        std::printf("preset quick: aniso-ref %.2f, %d fills, %d quads\n", to.aniso_ref, o.fit_sizes + 1, o.quads);
    }
    if (!std::strcmp(argv[2], "auto")) {
        std::vector<std::vector<double>> lines;
        if (!landmarks.empty() && !patch_layout::load_landmark_lines(landmarks, lines, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
        patch_layout::Graph built;
        if (!patch_layout::build_graph(g.V, g.F, lines, go, built)) { std::fprintf(stderr, "graph build failed\n"); return 1; }
        g = std::move(built);
    } else if (!std::strcmp(argv[2], "trace")) {
        patch_layout::Graph built;
        if (!patch_layout::trace_layout(g.V, g.F, to, built, o.corners)) { std::fprintf(stderr, "trace failed\n"); return 1; }
        g = std::move(built);
    } else if (!patch_layout::load_graph_text(argv[2], g, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    if (!graph_out.empty() && !patch_layout::save_graph_text(graph_out, g)) { std::fprintf(stderr, "can't write %s\n", graph_out.c_str()); return 1; }
    if (graph_only) return 0;
    patch_layout::Result r;
    if (!patch_layout::build(g, o, r)) return 1;
    if (!patch_layout::save_obj_quads(out, r)) { std::fprintf(stderr, "can't write %s\n", out.c_str()); return 1; }
    std::printf("wrote %s\n", out.c_str());
    if (!patches.empty()) {
        if (FILE* f = std::fopen(patches.c_str(), "w")) { for (int q : r.qpatch) std::fprintf(f, "%d\n", q); std::fclose(f); }
    }
    return 0;
}
