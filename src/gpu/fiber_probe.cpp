// W0 probe (dev only, web only, 2026-12-04): can a long CPU job run on an emscripten
// fiber, swapped in for a time slice each frame, and do GPU readbacks from inside it
// through the real gpu:: seam, while the frame keeps doing its own ASYNCIFY readbacks?
// That's how Patch layout would run in the browser without freezing the tab. Prints one
// "[fiber-probe] PASS ..." or "[fiber-probe] FAIL ..." line to the console.
#include "gpu/gpu.h"
#include <webgpu/webgpu.h>
#include <emscripten.h>
#include <emscripten/fiber.h>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <vector>
#include <functional>

static WGPUInstance g_inst = nullptr;
static gpu::Device g_dev;
static gpu::ComputePipeline g_pipe;

static const char* kWgsl = R"(
@group(0) @binding(0) var<storage, read_write> data: array<u32>;
@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) gid: vec3<u32>) {
    let i = gid.x;
    if (i < arrayLength(&data)) { data[i] = data[i] * 2u + 1u; }
}
)";

// ---- fiber plumbing ----
static emscripten_fiber_t g_main_fiber, g_job_fiber;
static bool   g_in_job = false, g_job_done = false;
static double g_slice_start = 0, g_slice_ms = 8.0;
static int    g_job_swaps = 0, g_wait_swaps = 0;
static int    g_fail = 0;

static void swap_to_main() {
    g_in_job = false;
    emscripten_fiber_swap(&g_job_fiber, &g_main_fiber);
    g_in_job = true;
    g_slice_start = emscripten_get_now();
}
// Called inside the job wherever it may pause; swaps out once the slice is spent.
static void yield_point() {
    if (emscripten_get_now() - g_slice_start >= g_slice_ms) { ++g_job_swaps; swap_to_main(); }
}
// Readback wait inside the job: always hand the turn back (the map lands next frame).
static bool job_running() { return g_in_job; }
static void wait_yield()  { ++g_wait_swaps; swap_to_main(); }

// Deep, stack-heavy recursion with indirect calls, like the layout's call chains.
static uint64_t deep(int depth, const std::function<uint64_t(int)>& f) {
    volatile uint32_t pad[256];
    for (int i = 0; i < 256; ++i) pad[i] = (uint32_t)(i * depth);
    uint64_t burn = 0;   // ~0.1 ms of work per level, so slices end deep in the recursion
    for (int k = 0; k < 40000; ++k) burn = burn * 6364136223846793005ull + (uint64_t)k + pad[k & 255];
    yield_point();
    uint64_t r = f(depth) + pad[depth & 255] + (burn & 1);
    return depth > 0 ? r + deep(depth - 1, f) : r;
}

#include <cmath>
#include <cstring>
__attribute__((noinline)) static long double ld_mul(long double a, long double b) { return a * b; }
#include <emscripten/stack.h>
static void fmt_test(const char* who) {
    alignas(16) volatile char probe_local[32];
    std::printf("[fiber-probe] stack %s: local %% 16 = %u, sp %% 16 = %u, base %% 16 = %u, end %% 16 = %u\n", who,
                (unsigned)((uintptr_t)probe_local % 16), (unsigned)(emscripten_stack_get_current() % 16),
                (unsigned)(emscripten_stack_get_base() % 16), (unsigned)(emscripten_stack_get_end() % 16));
    volatile double v = 0.036523;
    int e2; double fr = std::frexp((double)v, &e2);
    int e2l; long double frl = frexpl((long double)v, &e2l);
    long double m = ld_mul((long double)v, 1000000000.0L);
    std::printf("[fiber-probe] math %s: frexp %.17g e%d | frexpl %.17g e%d | ld*1e9 %.17g | int %u\n", who, fr, e2,
                (double)frl, e2l, (double)m, (unsigned)(uint32_t)m);
    char b[160];
    std::snprintf(b, sizeof b, "%.3f | %g | %.1e | %.2f | %f", 0.000123, 0.01, 4.0e-14, 0.72, 0.036523);
    std::printf("[fiber-probe] fmt %s: %s\n", who, b);
}
static void job(void*) {
    g_in_job = true;
    fmt_test("fiber");
    g_slice_start = emscripten_get_now();
    const int rounds = 40;
    for (int round = 0; round < rounds; ++round) {
        const uint32_t n = 1u << 20;   // 4 MB
        std::vector<uint32_t> in(n), out(n);
        for (uint32_t i = 0; i < n; ++i) { in[i] = i + round; if ((i & 0xffff) == 0) yield_point(); }
        gpu::Buffer b = gpu::create_buffer(g_dev, in.data(), n * 4ull,
                                           gpu::Usage::Storage | gpu::Usage::CopySrc);
        gpu::BindBufferEntry e{0, &b, n * 4ull};
        gpu::BindGroup bg = gpu::create_bind_group(g_dev, g_pipe, &e, 1);
        gpu::ComputeBatch cb = gpu::begin_compute(g_dev);
        gpu::dispatch(cb, g_pipe, bg, n / 64);
        gpu::submit(cb);
        gpu::read_buffer(g_dev, b, 0, n * 4ull, out.data());   // waits via the hook
        uint32_t bad = 0;
        for (uint32_t i = 0; i < n; ++i) if (out[i] != (i + round) * 2u + 1u) ++bad;
        if (bad) { std::printf("[fiber-probe] round %d: %u wrong words\n", round, bad); ++g_fail; }
        gpu::release_bind_group(bg);
        gpu::release_buffer(b);
        // CPU burn with deep stacks, spread over many slices.
        uint64_t acc = deep(400, [&](int d) { return (uint64_t)d * 2654435761u + round; });
        if (acc == 42) std::printf("unlikely\n");
    }
    g_in_job = false;
    g_job_done = true;
    emscripten_fiber_swap(&g_job_fiber, &g_main_fiber);   // never resumed
}

// ---- frame loop ----
static int    g_frames = 0, g_frame_reads = 0;
static double g_last = 0, g_max_gap = 0, g_t0 = 0;

static void frame() {
    double now = emscripten_get_now();
    if (g_frames > 0 && now - g_last > g_max_gap) g_max_gap = now - g_last;
    g_last = now;
    ++g_frames;

    if (!g_job_done) emscripten_fiber_swap(&g_main_fiber, &g_job_fiber);
    if (g_frames == 3 || g_frames == 60) fmt_test(g_frames == 3 ? "frame3" : "frame60");

    // The app does its own in-frame readbacks (ASYNCIFY sleep) while the job is parked.
    if (g_frames % 5 == 0) {
        uint32_t v[64], got[64];
        for (int i = 0; i < 64; ++i) v[i] = (uint32_t)(i * 7 + g_frames);
        gpu::Buffer b = gpu::create_buffer(g_dev, v, sizeof v, gpu::Usage::Storage | gpu::Usage::CopySrc);
        gpu::read_buffer(g_dev, b, 0, sizeof v, got);
        for (int i = 0; i < 64; ++i) if (got[i] != v[i]) { ++g_fail; break; }
        gpu::release_buffer(b);
        ++g_frame_reads;
    }

    if (g_job_done) {
        std::printf("[fiber-probe] %s wasm%d: %.0f ms, %d frames, longest frame gap %.1f ms, "
                    "%d slice swaps, %d readback-wait swaps, %d frame readbacks, %d failures\n",
                    g_fail ? "FAIL" : "PASS", (int)(sizeof(void*) * 8), now - g_t0, g_frames,
                    g_max_gap, g_job_swaps, g_wait_swaps, g_frame_reads, g_fail);
        emscripten_cancel_main_loop();
    }
}

struct Req { WGPUAdapter a = nullptr; WGPUDevice d = nullptr; bool done = false; };
static void on_adapter(WGPURequestAdapterStatus s, WGPUAdapter a, WGPUStringView, void* u, void*) {
    auto* r = (Req*)u; r->done = true; if (s == WGPURequestAdapterStatus_Success) r->a = a;
}
static void on_device(WGPURequestDeviceStatus s, WGPUDevice d, WGPUStringView, void* u, void*) {
    auto* r = (Req*)u; r->done = true; if (s == WGPURequestDeviceStatus_Success) r->d = d;
}

int main() {
    g_inst = wgpuCreateInstance(nullptr);
    Req r;
    WGPURequestAdapterCallbackInfo acb = {};
    acb.mode = WGPUCallbackMode_AllowProcessEvents; acb.callback = on_adapter; acb.userdata1 = &r;
    wgpuInstanceRequestAdapter(g_inst, nullptr, acb);
    while (!r.done) { wgpuInstanceProcessEvents(g_inst); emscripten_sleep(5); }
    if (!r.a) { std::printf("[fiber-probe] FAIL no adapter\n"); return 1; }
    r.done = false;
    WGPURequestDeviceCallbackInfo dcb = {};
    dcb.mode = WGPUCallbackMode_AllowProcessEvents; dcb.callback = on_device; dcb.userdata1 = &r;
    wgpuAdapterRequestDevice(r.a, nullptr, dcb);
    while (!r.done) { wgpuInstanceProcessEvents(g_inst); emscripten_sleep(5); }
    if (!r.d) { std::printf("[fiber-probe] FAIL no device\n"); return 1; }

    gpu::webgpu_set_instance(g_inst);
    g_dev = gpu::device_from_webgpu(r.d, wgpuDeviceGetQueue(r.d));
    gpu::set_app_device(g_dev);
    gpu::BindEntry be{0, gpu::Bind::StorageReadWrite, 4};
    gpu::ShaderSources src; src.wgsl = kWgsl;
    g_pipe = gpu::create_compute_pipeline(g_dev, src, &be, 1);
    if (!g_pipe.handle) { std::printf("[fiber-probe] FAIL pipeline\n"); return 1; }
    gpu::webgpu_set_map_wait_hook(job_running, wait_yield);

    // C stack for the job (the layout's call chains are deep) + ASYNCIFY save areas.
    const size_t c_stack = 4u << 20, as_stack = 1u << 20;
    emscripten_fiber_init(&g_job_fiber, job, nullptr, std::aligned_alloc(64, c_stack), c_stack,   // 16-aligned or locals break
                          std::malloc(as_stack), as_stack);
    emscripten_fiber_init_from_current_context(&g_main_fiber, std::malloc(as_stack), as_stack);
    fmt_test("main");
    emscripten_sleep(1);
    fmt_test("main-after-sleep");
    std::printf("[fiber-probe] start\n");
    g_t0 = emscripten_get_now();
    emscripten_set_main_loop(frame, 0, false);
    return 0;
}
