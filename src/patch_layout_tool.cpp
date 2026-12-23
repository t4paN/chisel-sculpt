// chisel-layout: runs the Quad flow patch layout headless on a sculpt + exported layout
// graph and writes the quad mesh. Dev tool for the M3 port: its "[stage]" lines are the
// ones flowshading/m3-highs/stages.py prints for the Python prototype.
//   chisel-layout MESH.obj GRAPH.txt|auto [--quads N] [--corner-quads N] [--pair-price P]
//                 [--relax N] [--fit-sizes N] [--out OUT.obj]
//                 [--landmarks LINES.txt] [--graph-out G.txt] [--graph-only 1] [--dump PREFIX]
// GRAPH "auto" builds the layout graph in C++ (its "[gstage]" lines match
// flowshading/m3-highs/graph_ref.py) instead of reading one exported from Python. A graph lays out
// only with its corners given (--quad-corners 1 / --corners FILE): its own corner pick went with HiGHS.
// GRAPH "trace" traces it from a cross field (trace_layout; flowshading/qw_layout.py) and takes its
// corners as given: [--lam L] [--seeds N] [--b2b N] [--max-area A] [--min-cells C] [--iso I]
// [--trace-dump PREFIX] (PREFIX-graph.txt / -corners.txt / -labels.txt / -sing.txt).
// --preset quick: the traced layout's best settings so far in one word (anywhere on the line; flags
// given with it still win): curvature pull 0.5, 2 fills, one quad per mesh vertex, squared row
// lengths, pole pairs off, relax moving borders too. Orc / male head ~5-15 s.
#include "patch_layout.h"

#ifdef CHISEL_LAYOUT_GPU
// --gpu-counts 1: row counts from the GPU swarm (layout_gpu.cpp) in a hidden GL window; the only count solver, so
//   on by default (--gpu-counts 0 refuses)
// --gpu-field 1: the cross field's linear solve on the GPU (same window), the CPU as fallback
// --gpu-paths 1: the loops round's searches on the GPU; --gpu-relax 1: the fills' relax rounds on the GPU
#ifdef CHISEL_BACKEND_WEBGPU
#include <webgpu/webgpu.h>
#include <webgpu/wgpu.h>
#else
#include <glad/glad.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#endif
#include "layout_gpu.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

// a headless device for the layout's GPU stages (layout_gpu.cpp): 0 = up, 2 = none
static int gpu_up(std::string& name) {
    {
#if defined(CHISEL_LAYOUT_GPU) && defined(CHISEL_BACKEND_WEBGPU)
        // headless wgpu-native device, limits asked the app's way (wgpu_surface.cpp): baseline + the two buffer sizes
        WGPUInstance inst = wgpuCreateInstance(nullptr);
        struct R { WGPUAdapter a = nullptr; WGPUDevice d = nullptr; } r;
        WGPURequestAdapterCallbackInfo acb = {};
        acb.mode = WGPUCallbackMode_AllowProcessEvents;
        acb.callback = [](WGPURequestAdapterStatus st, WGPUAdapter a, WGPUStringView, void* u, void*) {
            if (st == WGPURequestAdapterStatus_Success) ((R*)u)->a = a; };
        acb.userdata1 = &r;
        WGPURequestAdapterOptions aopt = {};
        aopt.powerPreference = WGPUPowerPreference_HighPerformance;
        wgpuInstanceRequestAdapter(inst, &aopt, acb);
        for (int i = 0; i < 200 && !r.a; ++i) wgpuInstanceProcessEvents(inst);
        if (!r.a) { std::fprintf(stderr, "no WebGPU adapter\n"); return 2; }
        WGPULimits sup = WGPU_LIMITS_INIT, lim = WGPU_LIMITS_INIT;
        wgpuAdapterGetLimits(r.a, &sup);
        lim.maxBufferSize = sup.maxBufferSize;
        lim.maxStorageBufferBindingSize = sup.maxStorageBufferBindingSize;
        WGPUDeviceDescriptor dd = WGPU_DEVICE_DESCRIPTOR_INIT;
        dd.requiredLimits = &lim;
        dd.uncapturedErrorCallbackInfo.callback = [](WGPUDevice const*, WGPUErrorType t, WGPUStringView m, void*, void*) {
            std::printf("[wgpu] uncaptured error (type %d): %.*s\n", (int)t, (int)m.length, m.data ? m.data : ""); std::fflush(stdout); };
        WGPURequestDeviceCallbackInfo dcb = {};
        dcb.mode = WGPUCallbackMode_AllowProcessEvents;
        dcb.callback = [](WGPURequestDeviceStatus st, WGPUDevice d, WGPUStringView, void* u, void*) {
            if (st == WGPURequestDeviceStatus_Success) ((R*)u)->d = d; };
        dcb.userdata1 = &r;
        wgpuAdapterRequestDevice(r.a, &dd, dcb);
        for (int i = 0; i < 200 && !r.d; ++i) wgpuInstanceProcessEvents(inst);
        if (!r.d) { std::fprintf(stderr, "no WebGPU device\n"); return 2; }
        gpu::webgpu_set_instance(inst);
        gpu::Device dev = gpu::device_from_webgpu(r.d, wgpuDeviceGetQueue(r.d));
        gpu::set_app_device(dev);
        {
            WGPULimits g = WGPU_LIMITS_INIT;
            wgpuDeviceGetLimits(r.d, &g);
            gpu::DeviceLimits dl;
            dl.max_buffer_size = g.maxBufferSize; dl.max_storage_binding_size = g.maxStorageBufferBindingSize;
            if (g.maxComputeWorkgroupsPerDimension > 0) dl.max_workgroups_per_dim = g.maxComputeWorkgroupsPerDimension;
            gpu::set_device_limits(dl);
        }
        std::string gpu_name = "wgpu";
        {
            WGPUAdapterInfo info = {};
            if (wgpuAdapterGetInfo(r.a, &info) == WGPUStatus_Success) {
                gpu_name = "wgpu: " + std::string(info.device.data ? info.device.data : "", info.device.length);
                wgpuAdapterInfoFreeMembers(info);
            }
        }
        layout_gpu::attach(dev);
        name = gpu_name;
#elif defined(CHISEL_LAYOUT_GPU)
        if (!glfwInit()) { std::fprintf(stderr, "glfwInit failed\n"); return 2; }
        glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        GLFWwindow* win = glfwCreateWindow(64, 64, "chisel-layout", nullptr, nullptr);
        if (!win) { std::fprintf(stderr, "no GL 4.3 window\n"); return 2; }
        glfwMakeContextCurrent(win);
        if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) { std::fprintf(stderr, "glad failed\n"); return 2; }
        {   // the app's limits query (main.cpp): the loop searches size their batches by them
            GLint64 ssbo_max = GLint64(128ll << 20);
            glGetInteger64v(GL_MAX_SHADER_STORAGE_BLOCK_SIZE, &ssbo_max);
            gpu::DeviceLimits dl;
            dl.max_buffer_size = uint64_t(ssbo_max); dl.max_storage_binding_size = uint64_t(ssbo_max);
            GLint gx = 65535, gy = 65535;
            glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 0, &gx);
            glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 1, &gy);
            dl.max_workgroups_per_dim = uint32_t(std::min(gx, gy));
            gpu::set_device_limits(dl);
        }
        layout_gpu::attach(gpu::gl_device());
        name = (const char*)glGetString(GL_RENDERER);
#else
        (void)name; std::fprintf(stderr, "--gpu-counts / --gpu-field: this build has no GPU (configure with -DCHISEL_GPU_BACKEND=gl)\n"); return 2;
#endif
    }
    return 0;
}

// chisel-layout MESH.obj local --region R.txt | --mask M.txt [--out OUT.obj] [--region-out R2.txt]
// Local Patch Layout (local-patch-layout-spec.md). R.txt: OBJ face ids (0-based), one per line, = the region to
// re-lay. M.txt: one mask value per vertex; a face whose corners are all under 0.5 is in the region (masked = kept).
// Finds the border, makes the region layable (split quads, pinches, odd borders), lays each disc piece as one patch
// with a support loop (C1), prints the border, the layout and the audit. OUT = the result, R2 = its laid faces.
// [--trace 0|1 (C2, default 1; needs the GPU build)] [--support 0|1] [--relax N] [--sharp DEG] [--detail X (C3 size; 0 = border counts only)] [--mirror 1] [--rect N (C5: grow to a grid rectangle, N quads margin)] [--lay 0] (border + audit only)
static int run_local(int argc, char** argv) {
    std::string region, mask, out = "layout-out.obj", region_out;
    bool audit_test = false;   // --audit-test 1: break the mesh three ways and show the audit catches each
    bool lay = true;           // --lay 0: border + audit only (C0)
    bool mirror = false;       // --mirror 1: twin pieces laid once and copied across x = 0 (local_lay_mirrored)
    int rect = -1;             // --rect N: the region grown to a rectangle of the quad grid, N quads of margin (C5)
    patch_layout::LocalOptions lo;
    for (int i = 3; i + 1 < argc; i += 2) {
        const char* k = argv[i]; const char* v = argv[i + 1];
        if (!std::strcmp(k, "--region")) region = v;
        else if (!std::strcmp(k, "--mask")) mask = v;
        else if (!std::strcmp(k, "--out")) out = v;
        else if (!std::strcmp(k, "--region-out")) region_out = v;
        else if (!std::strcmp(k, "--audit-test")) audit_test = std::atoi(v) != 0;
        else if (!std::strcmp(k, "--lay")) lay = std::atoi(v) != 0;
        else if (!std::strcmp(k, "--support")) lo.support = std::atoi(v) != 0;
        else if (!std::strcmp(k, "--relax")) lo.relax = std::atoi(v);
        else if (!std::strcmp(k, "--sharp")) lo.sharp = std::atof(v);
        else if (!std::strcmp(k, "--detail")) lo.detail = std::atof(v);
        else if (!std::strcmp(k, "--more")) lo.relax_more = std::atoi(v);
        else if (!std::strcmp(k, "--own")) lo.own_density = std::atoi(v) != 0;   // as the masked remesh sizes its quads
        else if (!std::strcmp(k, "--trace")) lo.trace = std::atoi(v) != 0;
        else if (!std::strcmp(k, "--mirror")) mirror = std::atoi(v) != 0;
        else if (!std::strcmp(k, "--rect")) rect = std::atoi(v);
        else { std::fprintf(stderr, "local: unknown option %s\n", k); return 2; }
    }
#ifdef CHISEL_LAYOUT_GPU
    if (lay && lo.trace) {    // C2 traces each piece: row counts on the GPU, as the app has them
        std::string gname;
        if (gpu_up(gname) == 0) {
            lo.count_solver = layout_gpu::solve_counts; lo.field_solver = layout_gpu::solve_field;
            lo.loop_solver = layout_gpu::trace_loops; lo.relax_solver = layout_gpu::relax;
            std::printf("GPU (%s): field, loop searches, row counts, relax\n", gname.c_str());
        } else std::printf("no GPU: one patch per piece (C1)\n");
    }
#endif
    if (region.empty() == mask.empty()) { std::fprintf(stderr, "local: give --region R.txt or --mask M.txt\n"); return 2; }
    patch_layout::LocalMesh m; std::vector<int> face_tri; std::string err;
    if (!patch_layout::load_obj_local(argv[1], m, face_tri, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    const int nfaces = int(face_tri.size()) - 1, nt = int(m.F.size() / 3), nv = int(m.V.size() / 3);
    std::vector<char> in_r(nt, 0);
    int nr = 0;
    if (!region.empty()) {
        FILE* f = std::fopen(region.c_str(), "r");
        if (!f) { std::fprintf(stderr, "can't open %s\n", region.c_str()); return 1; }
        int id, bad = 0;
        while (std::fscanf(f, "%d", &id) == 1) {
            if (id < 0 || id >= nfaces) { ++bad; continue; }
            for (int t = face_tri[id]; t < face_tri[id + 1]; ++t) in_r[t] = 1;
            ++nr;
        }
        std::fclose(f);
        if (bad) std::printf("[local] %d face ids out of range, skipped\n", bad);
    } else {
        std::vector<float> mv;
        FILE* f = std::fopen(mask.c_str(), "r");
        if (!f) { std::fprintf(stderr, "can't open %s\n", mask.c_str()); return 1; }
        float x;
        while (std::fscanf(f, "%f", &x) == 1) mv.push_back(x);
        std::fclose(f);
        if (int(mv.size()) != nv) { std::fprintf(stderr, "%s: %zu values for %d vertices\n", mask.c_str(), mv.size(), nv); return 1; }
        for (int fc = 0; fc < nfaces; ++fc) {
            bool r = true;
            for (int t = face_tri[fc]; t < face_tri[fc + 1] && r; ++t)
                for (int k = 0; k < 3; ++k) r &= mv[m.F[3 * t + k]] < 0.5f;
            if (!r) continue;
            for (int t = face_tri[fc]; t < face_tri[fc + 1]; ++t) in_r[t] = 1;
            ++nr;
        }
        std::vector<int32_t> mate(nt, -1);
        for (int fc = 0; fc < nfaces; ++fc)
            if (face_tri[fc + 1] - face_tri[fc] == 2) { mate[face_tri[fc]] = face_tri[fc] + 1; mate[face_tri[fc] + 1] = face_tri[fc]; }
        int bt = 0;
        const int bits = std::getenv("CHISEL_LOCAL_KEEP_BITS") ? 0 : patch_layout::absorb_mask_bits(m.V, m.F, mate, in_r, bt);
        if (bits) std::printf("[local] %d small bit(s) of mask pulled in (%d triangles)\n", bits, bt);
        nr = 0;
        for (int fc = 0; fc < nfaces; ++fc) nr += in_r[face_tri[fc]];
        if (const char* d = std::getenv("CHISEL_AREA_OUT")) if (FILE* g = std::fopen(d, "wb")) { std::fwrite(in_r.data(), 1, in_r.size(), g); std::fclose(g); }
    }
    if (rect >= 0) {
        std::string note;
        const bool ok = patch_layout::local_rect_region(m, in_r, rect, note);
        int nr2 = 0; for (int t = 0; t < nt; ++t) nr2 += in_r[t];
        std::printf("[local-rect] %s: %s%s\n", ok ? "OK" : "kept as given", note.c_str(), ok ? "" : "");
        if (ok) nr = nr2 / 2;
    }
    int quads = 0;
    for (int t = 0; t < nt; ++t) quads += m.quad_diag[t] != 0xFF;
    std::printf("[local] %s: %d verts, %d faces (%d quads, %d lone tris) | region %d faces\n", argv[1], nv, nfaces, quads / 2,
                nt - quads, nr);
    patch_layout::LocalBorder b;
    patch_layout::local_border(m, in_r, b);
    std::printf("[local-border] %s%s%s | fixes: %d split quads given back, %d pinches given back, %d parity moves | %zu loop(s), %zu piece(s)\n",
                b.ok ? "OK" : "NOT LAYABLE", b.ok ? "" : ": ", b.why.c_str(), b.pulled_halves, b.pinch_fixes, b.parity_moves,
                b.loops.size(), b.comps.size());
    for (size_t c = 0; c < b.comps.size(); ++c) {
        const auto& C = b.comps[c];
        std::printf("[local-border]   piece %zu: %d tris (%d quads), %d verts | %d loop(s), %d border edges (%s) | euler %d, %s\n", c,
                    C.tris, C.quads, C.verts, C.loops, C.border_edges, C.border_edges & 1 ? "ODD" : "even", C.euler,
                    C.genus > 0 ? "HANDLES" : C.loops == 1 ? "disc" : C.loops == 2 ? "annulus" : C.loops == 0 ? "closed" : "disc with holes");
    }
    for (size_t i = 0; i < b.loops.size(); ++i) {
        const auto& L = b.loops[i];
        std::printf("[local-border]   loop %zu (piece %d): %zu edges, length %.4f, edges %.4f..%.4f (mean %.4f)\n", i, L.comp,
                    L.v.size(), L.length, L.min_edge, L.max_edge, L.v.empty() ? 0.0 : L.length / L.v.size());
    }
    if (const char* e = std::getenv("CHISEL_EASE")) {   // dev: rounds,rings
        int rounds = 10, rings = 3; std::sscanf(e, "%d,%d", &rounds, &rings);
        std::vector<uint32_t> mv; std::vector<double> to;
        const int n = patch_layout::local_ease_edge(m.V.size() / 3, [&](size_t v, double* p) { for (int k = 0; k < 3; ++k) p[k] = m.V[3 * v + size_t(k)]; },
                                                    m.F.data(), m.F.size() / 3, m.quad_diag.data(), in_r.data(), rounds, rings, mirror != 0, mv, to);
        for (size_t i = 0; i < mv.size(); ++i) for (int k = 0; k < 3; ++k) m.V[3 * size_t(mv[i]) + size_t(k)] = to[3 * i + size_t(k)];
        std::printf("[ease] %d points moved\n", n);
        if (const char* d = std::getenv("CHISEL_EASE_OUT")) patch_layout::save_obj_local(d, m);
    }
    // C1: each disc piece laid as one patch with a support loop (--lay 0: the mesh goes out as it came)
    patch_layout::LocalMesh res = m;
    patch_layout::LocalStats ls;
    if (lay && b.ok) {
        patch_layout::MirrorStats ms;
        if (mirror) patch_layout::local_lay_mirrored(m, in_r, b, lo, res, ls, ms);
        else patch_layout::local_lay(m, in_r, b, lo, res, ls);
        std::printf("[local-lay] %d piece(s) laid, %d skipped%s%s | %d quads, %d new points (%d on old ids, %d spare ids) | "
                    "poles inside %d, on B %d | stretch median %.2f p90 %.2f, lean median %.0f p90 %.0f deg | "
                    "size vs B p10 %.2f median %.2f p90 %.2f (wanted %d quads, %d rings + %d racetracks) | %.0f ms\n",
                    ls.pieces, ls.skipped, ls.why.empty() ? "" : ": ", ls.why.c_str(), ls.quads, ls.new_verts, ls.reused_ids,
                    ls.spare_ids, ls.poles_in, ls.poles_b, ls.stretch_med, ls.stretch_p90, ls.lean_med, ls.lean_p90,
                    ls.size_p10, ls.size_med, ls.size_p90, ls.target_quads, ls.rings, ls.tracks, ls.ms);
    }
    std::string line;
    const bool clean = patch_layout::local_audit(m, in_r, res, line);
    std::printf("%s\n", line.c_str());
    if (const char* e = std::getenv("CHISEL_MASKED_BLEND_RINGS"); e && clean) {   // the masked remesh's seam blend
        const int n = patch_layout::local_seam_relax(m, in_r, res, 10, std::atoi(e), !std::getenv("CHISEL_BLEND_FOLDS"));
        std::printf("[seam-blend] %d points relaxed, %s kept rings\n", n, e);
    }
    if (audit_test && b.ok && !b.loops.empty()) {
        int kt = -1;   // a K quad half
        for (int t = 0; t < nt && kt < 0; ++t) if (!in_r[t] && m.quad_diag[t] != 0xFF) kt = t;
        for (int test = 0; test < 3; ++test) {
            patch_layout::LocalMesh x = m;
            const char* what = "";
            if (test == 0) { x.V[3 * b.loops[0].v[0]] += 1e-9; what = "B vertex nudged 1e-9"; }
            else if (test == 1 && kt >= 0) { x.quad_diag[kt] = uint8_t((x.quad_diag[kt] + 1) % 3); what = "K quad's diagonal moved"; }
            else if (test == 2) {
                int t = 0; while (in_r[t]) ++t;
                x.F.erase(x.F.begin() + 3 * t, x.F.begin() + 3 * t + 3); x.quad_diag.erase(x.quad_diag.begin() + t);
                what = "K triangle dropped";
            }
            patch_layout::local_audit(m, in_r, x, line);
            std::printf("[audit-test] %s -> %s\n", what, line.c_str());
        }
    }
    if (!patch_layout::save_obj_local(out, res)) { std::fprintf(stderr, "can't write %s\n", out.c_str()); return 1; }
    std::printf("wrote %s\n", out.c_str());
    if (!region_out.empty()) {   // the region in the written mesh: the laid quads, or (nothing laid) the region after the fixes
        if (FILE* f = std::fopen(region_out.c_str(), "w")) {
            if (ls.pieces) for (int fc : ls.new_faces) std::fprintf(f, "%d\n", fc);
            else for (int fc = 0; fc < nfaces; ++fc) if (in_r[face_tri[fc]]) std::fprintf(f, "%d\n", fc);
            std::fclose(f);
        }
    }
    return !b.ok ? 3 : !clean ? 4 : 0;
}

int main(int argc, char** argv) {
    if (argc >= 3 && !std::strcmp(argv[2], "local")) return run_local(argc, argv);
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s MESH.obj GRAPH.txt [--quads N] [--corner-quads N] [--pair-price P]"
                             " [--relax N] [--fit-sizes N] [--out OUT.obj]"
                             " [--landmarks F] [--patches P.txt] [--graph-out G.txt] [--graph-only 1] [--dump PREFIX]  (GRAPH = auto: build it)\n"
                             "       %s MESH.obj trace --preset quick [--out OUT.obj]\n"
                             "       %s MESH.obj local --region R.txt|--mask M.txt [--out OUT.obj] [--region-out R2.txt]\n", argv[0], argv[0], argv[0]);
        return 2;
    }
    patch_layout::Options o;
    std::string out = "layout-out.obj", landmarks, graph_out;
    bool graph_only = false;
    std::string patches;   // --patches FILE: each quad's patch (region) id, one per line, OBJ face order
    patch_layout::GraphOptions go;
    patch_layout::TraceOptions to;
    bool quick = false, quads_set = false, corner_set = false, gpu_counts = false, gpu_field = false, gpu_paths = false, gpu_relax = false;
#ifdef CHISEL_LAYOUT_GPU
    gpu_counts = true;
#endif
    bool relax_set = false;
    for (int i = 3; i + 1 < argc; i += 2) {
        if (std::strcmp(argv[i], "--preset")) continue;
        if (std::strcmp(argv[i + 1], "quick")) { std::fprintf(stderr, "unknown preset %s (known: quick)\n", argv[i + 1]); return 2; }
        quick = true;
        to.aniso_ref = 0.5; o.fit_sizes = 1; o.mis_w = 20; o.pair_price = 0; o.len_mode = 2; o.relax_all = true; o.relax = 300;
    }
    for (int i = 3; i + 1 < argc; i += 2) {
        const char* k = argv[i]; const char* v = argv[i + 1];
        if (!std::strcmp(k, "--preset")) continue;
        else if (!std::strcmp(k, "--quads")) { o.quads = std::atoi(v); quads_set = true; }
        else if (!std::strcmp(k, "--corner-quads")) { o.corner_quads = std::atoi(v); corner_set = true; }
        else if (!std::strcmp(k, "--pair-price")) o.pair_price = std::atof(v);
        else if (!std::strcmp(k, "--midline-span")) o.midline_span = std::atof(v);
        else if (!std::strcmp(k, "--relax")) { o.relax = std::atoi(v); relax_set = true; }
        else if (!std::strcmp(k, "--more")) o.relax_more = std::atoi(v);
        else if (!std::strcmp(k, "--fit-sizes")) o.fit_sizes = std::atoi(v);
        else if (!std::strcmp(k, "--quad-corners")) o.quad_corners = std::atoi(v) != 0;
        else if (!std::strcmp(k, "--corners")) o.corners_file = v;
        else if (!std::strcmp(k, "--mis-w")) o.mis_w = std::atof(v);
        else if (!std::strcmp(k, "--len")) o.len_mode = std::atoi(v);
        else if (!std::strcmp(k, "--gpu-counts")) gpu_counts = std::atoi(v) != 0;
        else if (!std::strcmp(k, "--gpu-field")) gpu_field = std::atoi(v) != 0;
        else if (!std::strcmp(k, "--gpu-paths")) gpu_paths = std::atoi(v) != 0;
        else if (!std::strcmp(k, "--gpu-relax")) gpu_relax = std::atoi(v) != 0;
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
        else if (!std::strcmp(k, "--keep-tunnels")) to.keep_tunnels = std::atoi(v) != 0;
        else { std::fprintf(stderr, "unknown option %s\n", k); return 2; }
    }
    patch_layout::Graph g; std::string err;
    if (!patch_layout::load_obj_tris(argv[1], g.V, g.F, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    if (quick) {   // one quad per vertex of the merge surface, as the app's merge does
        const int nv = int(g.V.size() / 3);
        if (!quads_set) o.quads = nv;
        if (!corner_set) o.corner_quads = quads_set ? o.quads : nv;
        if (!relax_set) o.relax = patch_layout::relax_rounds(o.quads);
        std::printf("preset quick: aniso-ref %.2f, %d fills, %d quads, relax %d\n", to.aniso_ref, o.fit_sizes + 1, o.quads, o.relax);
    }
    if (gpu_counts || gpu_field || gpu_paths || gpu_relax) {
        std::string gpu_name;
        if (const int e = gpu_up(gpu_name)) return e;
        if (gpu_counts) o.count_solver = layout_gpu::solve_counts;
        if (gpu_field) to.field_solver = layout_gpu::solve_field;
        if (gpu_paths) to.loop_solver = layout_gpu::trace_loops;
        if (gpu_relax) o.relax_solver = layout_gpu::relax;
        std::printf("GPU (%s, %llu MB a buffer):%s%s%s%s\n", gpu_name.c_str(), (unsigned long long)(gpu::device_limits().max_storage_binding_size >> 20),
                    gpu_field ? " field" : "", gpu_paths ? " loop searches" : "", gpu_counts ? " row counts" : "", gpu_relax ? " relax" : "");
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
