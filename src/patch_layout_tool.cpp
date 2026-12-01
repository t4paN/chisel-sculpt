// chisel-layout: runs the Quad flow patch layout headless on a sculpt + exported layout
// graph and writes the quad mesh. Dev tool for the M3 port: its "[stage]" lines are the
// ones flowshading/m3-highs/stages.py prints for the Python prototype.
//   chisel-layout MESH.obj GRAPH.txt [--quads N] [--corner-quads N] [--pair-price P]
//                 [--min-region C] [--relax N] [--fit-sizes N] [--out OUT.obj]
#include "patch_layout.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s MESH.obj GRAPH.txt [--quads N] [--corner-quads N] [--pair-price P]"
                             " [--min-region C] [--relax N] [--fit-sizes N] [--out OUT.obj]\n", argv[0]);
        return 2;
    }
    patch_layout::Options o;
    std::string out = "layout-out.obj";
    for (int i = 3; i + 1 < argc; i += 2) {
        const char* k = argv[i]; const char* v = argv[i + 1];
        if (!std::strcmp(k, "--quads")) o.quads = std::atoi(v);
        else if (!std::strcmp(k, "--corner-quads")) o.corner_quads = std::atoi(v);
        else if (!std::strcmp(k, "--pair-price")) o.pair_price = std::atof(v);
        else if (!std::strcmp(k, "--min-region")) o.min_region = std::atof(v);
        else if (!std::strcmp(k, "--relax")) o.relax = std::atoi(v);
        else if (!std::strcmp(k, "--fit-sizes")) o.fit_sizes = std::atoi(v);
        else if (!std::strcmp(k, "--out")) out = v;
        else { std::fprintf(stderr, "unknown option %s\n", k); return 2; }
    }
    patch_layout::Graph g; std::string err;
    if (!patch_layout::load_obj_tris(argv[1], g.V, g.F, err) || !patch_layout::load_graph_text(argv[2], g, err)) {
        std::fprintf(stderr, "%s\n", err.c_str()); return 1;
    }
    patch_layout::Result r;
    if (!patch_layout::build(g, o, r)) return 1;
    if (!patch_layout::save_obj_quads(out, r)) { std::fprintf(stderr, "can't write %s\n", out.c_str()); return 1; }
    std::printf("wrote %s\n", out.c_str());
    return 0;
}
