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
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s MESH.obj GRAPH.txt [--quads N] [--corner-quads N] [--pair-price P]"
                             " [--relax N] [--fit-sizes N] [--out OUT.obj]"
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
        if (gpu_counts) o.count_solver = layout_gpu::solve_counts;
        if (gpu_field) to.field_solver = layout_gpu::solve_field;
        if (gpu_paths) to.loop_solver = layout_gpu::trace_loops;
        if (gpu_relax) o.relax_solver = layout_gpu::relax;
        std::printf("GPU (%s, %llu MB a buffer):%s%s%s%s\n", gpu_name.c_str(), (unsigned long long)(gpu::device_limits().max_storage_binding_size >> 20),
                    gpu_field ? " field" : "", gpu_paths ? " loop searches" : "", gpu_counts ? " row counts" : "", gpu_relax ? " relax" : "");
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
        if (gpu_counts) o.count_solver = layout_gpu::solve_counts;
        if (gpu_field) to.field_solver = layout_gpu::solve_field;
        if (gpu_paths) to.loop_solver = layout_gpu::trace_loops;
        if (gpu_relax) o.relax_solver = layout_gpu::relax;
        std::printf("GPU (%s, %llu MB a buffer):%s%s%s%s\n", (const char*)glGetString(GL_RENDERER), (unsigned long long)(gpu::device_limits().max_storage_binding_size >> 20),
                    gpu_field ? " field" : "", gpu_paths ? " loop searches" : "", gpu_counts ? " row counts" : "", gpu_relax ? " relax" : "");
#else
        std::fprintf(stderr, "--gpu-counts / --gpu-field: this build has no GPU (configure with -DCHISEL_GPU_BACKEND=gl)\n"); return 2;
#endif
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
