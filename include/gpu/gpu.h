// include/gpu/gpu.h
// The Chisel GPU seam (RHI). A thin backend-agnostic layer sized to *exactly* what
// Chisel does — not a general abstraction (see webgpu-port-plan.md §"The seam").
// The backend is chosen at BUILD time (CMake CHISEL_GPU_BACKEND → one of the
// CHISEL_BACKEND_* macros), so there is no runtime polymorphism: each gpu:: type
// holds raw backend handles as members (guarded by the backend macro) and its
// methods are compiled from the matching src/gpu/<backend>_backend.cpp.
//
// Seam Step 1 covers the COMPUTE path only (buffers, compute pipelines, bind
// groups, a compute batch, readback) — enough to route the probe's mask + draw
// brushes through the seam. Render-side primitives land with Stage 3's render port.
#pragma once
#include <cstdint>
#include <cstddef>

#if defined(CHISEL_BACKEND_WEBGPU)
#include <webgpu/webgpu.h>
#endif
// GL backend stores handles as plain unsigned int (== GLuint) so this header does
// not need to pull in glad — only src/gpu/gl_backend.cpp includes the GL loader.

namespace gpu {

// Buffer usage bit-flags, mapped to the backend's native flags by create_buffer.
// CopyDst is always added by the backend (every buffer can be written), matching
// the probe's makeBuf convention.
// (no "None" member — X11's glfw3native.h #defines None, which would clobber the token)
enum class Usage : uint32_t {
    Vertex  = 1u << 0,
    Index   = 1u << 1,
    Storage = 1u << 2,
    Uniform = 1u << 3,
    CopySrc = 1u << 4,
    MapRead = 1u << 5,
    Indirect = 1u << 6,   // may be the source of a dispatch_indirect args triple
};
inline Usage  operator|(Usage a, Usage b) { return (Usage)((uint32_t)a | (uint32_t)b); }
inline bool   has(Usage set, Usage bit)   { return ((uint32_t)set & (uint32_t)bit) != 0; }

// How a buffer is seen by a compute bind-group slot. Mirrors the std430 access in
// the WGSL: readonly storage, read_write storage, or a uniform block.
enum class Bind : uint32_t { StorageRead, StorageReadWrite, Uniform };

// ---- Device: wraps an already-created backend device + queue. Surface/adapter/
// device creation stays in the windowing code (Stage 2); the seam owns resources.
// (GL has no device object — gl_device() returns an empty handle; a current GL
// context must already exist.) ----
struct Device {
#if defined(CHISEL_BACKEND_WEBGPU)
    WGPUDevice device = nullptr;
    WGPUQueue  queue  = nullptr;
#endif
};
#if defined(CHISEL_BACKEND_WEBGPU)
Device device_from_webgpu(WGPUDevice, WGPUQueue);
// The WGPUInstance, set once at startup. On the web build the async map-read
// readbacks drive their AllowProcessEvents callbacks via wgpuInstanceProcessEvents
// (with an ASYNCIFY yield); native readbacks use wgpuDevicePoll and ignore this.
void webgpu_set_instance(WGPUInstance);
// Readback wait hook (web). A readback waits for its map callback in a loop; with no hook
// each turn sleeps through ASYNCIFY back to the browser. A job running on its own fiber
// (Patch layout) sets in_job (true while the job's fiber is the one running) and yield
// (swap back to the frame). Mixing a fiber swap with an ASYNCIFY sleep on the same stack
// is the combination to avoid. The job's read_buffer also gets its own staging buffer:
// the frame's readbacks run while the job sits parked mid-wait on its map.
// Native ignores all of it (wgpuDevicePoll blocks).
void webgpu_set_map_wait_hook(bool (*in_job)(), void (*yield)());
// Windowing code calls these once the surface is configured (and again on resize):
// the swapchain colour format — swapchain render pipelines bake it as their colour
// target, and the default render pass clears/loads it — and the default depth view
// the default render pass attaches (every pass carries depth; see RenderPipelineDesc).
void webgpu_set_surface_format(WGPUTextureFormat);
void webgpu_set_default_depth(WGPUTextureView);
// The current frame's swapchain colour view. The windowing code acquires it each
// frame; default-screen passes (RenderTarget.color == null) render into it.
void webgpu_set_default_color(WGPUTextureView);
WGPUTextureFormat webgpu_depth_format();   // the single depth format all passes use
#elif defined(CHISEL_BACKEND_GL)
Device gl_device();
#endif

// The app's process-wide device, set once by the windowing code at startup before
// any seam resource is created, then read by renderer/compute init. (GL: an empty
// handle — a current GL context is the real "device". WebGPU: the
// device_from_webgpu result.) Backend-agnostic so init code needn't #ifdef.
void set_app_device(const Device&);
Device app_device();

// Limits actually granted to the created device, captured once at startup by the
// windowing code (WebGPU: wgpuDeviceGetLimits on the created device; GL: GL 4.3
// glGetInteger64v queries, left at defaults when compute is unavailable). Sizing
// guards — e.g. the subdivision guard — check predicted buffer sizes against
// these instead of guessing VRAM, which keeps them correct on both discrete
// cards and UMA iGPUs. Defaults are the WebGPU baseline (conservative if unset).
struct DeviceLimits {
    uint64_t max_buffer_size          = 256ull << 20;
    uint64_t max_storage_binding_size = 128ull << 20;
    // Workgroups per dispatch dimension, the smaller of x and y. WebGPU's baseline and
    // GL's guaranteed minimum are both 65535, and that is what the browser and Intel's
    // GL driver give. A 256-wide kernel in one row stops at 16.7M items.
    // CHISEL_MAX_GROUPS clamps it (dev hook): a small number pushes small meshes onto
    // the 2D path of dispatch_1d, so it can be tested without a 17M-tri model.
    uint32_t max_workgroups_per_dim   = 65535;
};
void set_device_limits(const DeviceLimits&);
DeviceLimits device_limits();

// How much memory the graphics card has. No API says: WebGPU hides it on purpose and
// GL has only per-vendor extensions, so this is what the user picked in Settings
// (InputState::gpu_memory_gb, copied here every frame), 4 GB until they do.
// The rows are what fits in 80% of that, from two measured points on a 10 GB card
// (2026-11-11, native WebGPU, plain sphere; the 10 GB row matches what was seen):
//   holding a level:          0.71 GiB + 0.156 GiB per million verts
//   the GPU cascade's switch: 0.71 GiB + 0.39  GiB per million verts (old level,
//                             the cascade's own tables and scratch, new level)
// fast_mtris = biggest level the GPU cascade may rebuild (past it, the CPU replay;
// an allocation that fails on WebGPU aborts the app). max_mtris = biggest level
// that fits at all (past it, a level-up asks first).
struct MemoryRow { int gb; uint32_t fast_mtris; uint32_t max_mtris; };
constexpr MemoryRow kMemoryRows[] = {
    { 2, 4, 11 }, { 4, 12, 32 }, { 6, 21, 52 }, { 8, 29, 73 },
    { 10, 37, 93 }, { 12, 46, 114 }, { 16, 62, 155 },
};
constexpr int kMemoryRowCount = (int)(sizeof(kMemoryRows) / sizeof(kMemoryRows[0]));
inline int user_memory_gb = 4;
inline const MemoryRow& memory_row() {
    for (const MemoryRow& r : kMemoryRows) if (r.gb == user_memory_gb) return r;
    return kMemoryRows[1];
}
inline uint64_t fast_rebuild_max_tris() { return (uint64_t)memory_row().fast_mtris * 1000000ull; }
inline uint64_t fits_max_tris()         { return (uint64_t)memory_row().max_mtris  * 1000000ull; }

struct Buffer {
    uint64_t size = 0;
#if defined(CHISEL_BACKEND_WEBGPU)
    WGPUBuffer handle = nullptr;   // exposed so the still-raw render path can bind it
#elif defined(CHISEL_BACKEND_GL)
    unsigned int handle = 0;       // GLuint
#endif
};

// Create a buffer of `size` bytes with `usage` (+ CopyDst). If `data` is non-null it
// is uploaded immediately. release_buffer frees the backend handle.
// (file/line are filled in by the compiler at the call site, for the CHISEL_GPU_MEM
// ledger; never pass them.)
Buffer create_buffer(Device&, const void* data, uint64_t size, Usage usage,
                     const char* file = __builtin_FILE(), int line = __builtin_LINE());
// CHISEL_GPU_MEM=1: print the live buffers, summed per creating line. No-op otherwise.
void   dump_live_buffers(const char* tag, uint64_t min_bytes = 32ull << 20);
void   write_buffer(Device&, Buffer&, uint64_t offset, const void* data, uint64_t size);
void   release_buffer(Buffer&);

// One compute bind-group slot's declaration (layout) — binding number mirrors the
// ComputeBinding enum; min_size guards the bound range.
struct BindEntry { uint32_t binding; Bind type; uint64_t min_size; };

// Per-backend shader sources for one kernel. The WebGPU backend compiles `wgsl`,
// the GL backend compiles `glsl` (#version 430 compute). A dual-backend kernel
// supplies both; each backend ignores the other. (The two must agree on the same
// ComputeBinding bindings + the std140 Params UBO at binding 63.)
struct ShaderSources {
    const char* wgsl = nullptr;
    const char* glsl = nullptr;
};

static const uint32_t kMaxBindings = 16;

struct ComputePipeline {
#if defined(CHISEL_BACKEND_WEBGPU)
    WGPUComputePipeline handle = nullptr;
    WGPUBindGroupLayout  bgl    = nullptr;
    WGPUPipelineLayout   pl     = nullptr;
    WGPUShaderModule     module = nullptr;
#elif defined(CHISEL_BACKEND_GL)
    unsigned int handle = 0;                 // GL program (0 = failed)
    uint32_t  binding_count = 0;             // bind-layout cache (GL has no BGL object):
    uint32_t  binding_id[kMaxBindings] = {}; //   binding number ...
    Bind      binding_type[kMaxBindings] = {};//   ... and its access type
    uint32_t  ssbo_count = 0;                // SSBO bindings packed into slots 0..n-1:
    uint32_t  ssbo_logical[kMaxBindings] = {};//  slot k holds this ComputeBinding id
#endif
};
// Compile a compute pipeline from the backend's shader source + its bind-group
// layout. Returns a pipeline with handle==null/0 on failure (caller checks).
ComputePipeline create_compute_pipeline(Device&, const ShaderSources&,
                                        const BindEntry* entries, uint32_t entry_count,
                                        const char* entry_point = "main");
void release_compute_pipeline(ComputePipeline&);

// One filled bind-group slot: the buffer bound at `binding` for `size` bytes.
struct BindBufferEntry { uint32_t binding; const Buffer* buffer; uint64_t size; };

struct BindGroup {
#if defined(CHISEL_BACKEND_WEBGPU)
    WGPUBindGroup handle = nullptr;
#elif defined(CHISEL_BACKEND_GL)
    // GL has no bind-group object: remember each binding's GL target + buffer and
    // re-bind at dispatch. Targets resolved from the pipeline layout at create time.
    uint32_t     count = 0;
    unsigned int target[kMaxBindings] = {};  // GL_SHADER_STORAGE_BUFFER / GL_UNIFORM_BUFFER
    uint32_t     binding[kMaxBindings] = {};
    unsigned int buffer[kMaxBindings]  = {};
    unsigned int tex_handle = 0;             // sampled texture bound at unit 0 (0 = none)
    unsigned int tex2_handle = 0;            // second one, at unit kTexture2Binding
#endif
};
BindGroup create_bind_group(Device&, ComputePipeline&,
                            const BindBufferEntry* entries, uint32_t entry_count);
void release_bind_group(BindGroup&);

// ---- Compute batch: record dispatches into one compute pass, optionally end the
// pass and append buffer copies, then submit. Maps 1:1 to a WebGPU encoder; a GL
// backend implements begin/end-pass as no-ops and dispatch/copy immediately. ----
struct ComputeBatch {
    Device* dev = nullptr;
#if defined(CHISEL_BACKEND_WEBGPU)
    WGPUCommandEncoder     enc  = nullptr;
    WGPUComputePassEncoder pass = nullptr;
    bool batched = false;   // recording into the frame batch (see batch_begin)
#endif
    // GL needs no encoder — dispatch/copy execute immediately (with glMemoryBarrier
    // between dependent steps); begin/end-pass/submit are barrier bookkeeping.
};
ComputeBatch begin_compute(Device&);
// groups_y defaults to 1 (the common 1D case). A 2D group grid is only needed when a
// 1D count would exceed the backend's 65535 per-dimension limit (the SDF passes at
// R>=128); the kernel recovers the linear index from num_workgroups.x itself.
// A count over the device limit is REFUSED: the dispatch is skipped, logged once per
// pipeline label, and counted in dispatch_refusals(). Sent anyway, WebGPU kills the
// app at submit and GL drops it with GL_INVALID_VALUE, which reads as a silent no-op.
void dispatch(ComputeBatch&, ComputePipeline&, BindGroup&, uint32_t groups_x, uint32_t groups_y = 1);
// One-dimensional dispatch of `groups` workgroups that may exceed the per-dimension
// limit: past it the count folds into rows of max_workgroups_per_dim, and the last
// row overshoots. Only for kernels that rebuild the linear id as
//   gid.x + gid.y * num_workgroups.x * WG_SIZE   (WGSL)
//   gl_GlobalInvocationID.x + gl_GlobalInvocationID.y * gl_NumWorkGroups.x * gl_WorkGroupSize.x
// and bounds-check it against their own count. A kernel that reads only gid.x would
// run row 0 over and over instead, so plain dispatch() stays the default.
void dispatch_1d(ComputeBatch&, ComputePipeline&, BindGroup&, uint32_t groups);
// The grid dispatch_1d would send, for guards that want to refuse before work starts.
// False when even the 2D grid would not fit (over ~4.3e9 groups).
bool grid_1d(uint32_t groups, uint32_t& gx, uint32_t& gy);
// Dispatches refused since startup. Callers compare before/after a job to tell
// "the GPU found nothing" from "the GPU was never asked".
uint32_t dispatch_refusals();
// Dispatch with the workgroup counts read from GPU memory: `args` holds three u32
// (x, y, z) at `offset`. Lets a dispatch be sized by a count the GPU just produced,
// without a readback to tell the CPU how big it is — the whole reason the per-dab
// kernels run over the full mesh today. The args buffer must carry Usage::Indirect.
void dispatch_indirect(ComputeBatch&, ComputePipeline&, BindGroup&,
                       const Buffer& args, uint64_t offset = 0);
void end_compute_pass(ComputeBatch&);                       // call before copy_buffer
void copy_buffer(ComputeBatch&, const Buffer& src, uint64_t src_off,
                 const Buffer& dst, uint64_t dst_off, uint64_t size);
void submit(ComputeBatch&);                                  // finish + submit + release

// ---- Dab batch: one encoder, one submit per dab ---------------------------------
// A dab is several begin_compute/submit pairs (block select, block args, accum
// clear, the brush kernel, apply, mirror, normals, touched fold) plus a uniform
// write each. Every submit has a fixed CPU cost the GPU work never hides. Measured
// 2026-11-28 on wgpu-native/D3D12 (Intel Arc B570), crease at L8: ~11 submits and
// ~21 writes per dab, encoder.finish 24 us + queue.submit 41 us each, about 1 ms of
// CPU per dab, and up to 64 dabs a frame (~20 fps, mesh size irrelevant). Browsers
// pay more per call, since every call crosses into the GPU process.
//
// Between batch_begin and batch_end the WebGPU backend records all of it into ONE
// command encoder and submits once:
//   - begin_compute/submit open and close compute passes on the shared encoder;
//   - one-shot copy_buffer and clear_buffer(…, 0) are encoded in place;
//   - small aligned write_buffer calls go through an upload ring and are copied in
//     place, so a uniform rewritten between steps still reaches each step's
//     dispatch in order (a plain queue write would land before the whole batch);
//   - read_buffer_async / read_target_region_async encode their copy in place and
//     issue mapAsync after the submit;
//   - anything that needs the GPU's results now (blocking reads, render passes,
//     big uploads) submits what is recorded first, so ordering never changes.
// The scope is one dab, NOT one frame: an encoder holding a whole frame's dabs
// (~64 passes) cost ~50 ms in encoder.finish (up to 650 ms), far worse than the
// submits it saved. One dab (~7 passes) finishes cheaply.
// GL backend: no-ops. Not nestable. CHISEL_DAB_BATCH=0 disables it natively.
void batch_begin(Device&);
void batch_end(Device&);

// CHISEL_GPU_OPSTATS=1 (WebGPU): CPU time spent inside each seam call (write_buffer,
// create_bind_group, begin_compute, dispatch, submit, ...), printed at exit. Finds
// which API call a per-dab cost lives in. GL backend: no-op.
void op_stats_print();

// Synchronous read of a MapRead staging buffer that has already been populated
// (e.g. via copy_buffer in a submitted batch). Busy-waits the backend until the map
// resolves, copies `size` bytes into `out`. Legal only at the discrete readback
// points (pen-down/up/one-shot) the architecture restricts us to — never mid-stroke.
void map_read(Device&, const Buffer& staging, uint64_t size, void* out);

// ---- One-shot buffer ops (outside a ComputeBatch) ----------------------------
// These cover the raw-GL buffer operations the app does between batches (clears,
// copies, resizes, readbacks, explicit barriers). On GL each is an immediate call;
// on WebGPU each builds+submits its own one-off encoder (or, for read_buffer, a
// copy-to-staging + map). Legal at the discrete points the architecture allows
// (one-shot/user-paced ops, pen-down/up) — never mid-stroke for the readbacks.

// Read `size` bytes from `src` at byte `offset` into `out`. The seam-managed
// equivalent of glGetBufferSubData: on WebGPU it copies the range into a growable
// backend staging buffer and maps it (so `src` need not carry MapRead). Synchronous.
void read_buffer(Device&, const Buffer& src, uint64_t offset, uint64_t size, void* out);

// Fill the whole buffer with the 32-bit pattern `fill_word` (size must be a multiple
// of 4). The common case fill_word==0 is a plain clear; a non-zero word writes the
// repeated pattern (e.g. the SDF band sentinel). Replaces glClearBufferData.
void clear_buffer(Device&, Buffer&, uint32_t fill_word);

// One-shot buffer->buffer copy (the ComputeBatch-free form of copy_buffer). Replaces
// a standalone glCopyBufferSubData.
void copy_buffer(Device&, const Buffer& src, uint64_t src_off,
                 const Buffer& dst, uint64_t dst_off, uint64_t size);

// Reallocate `b` to `new_size` bytes (contents undefined afterwards), keeping its
// usage role. Replaces a reallocating glBufferData. NOTE: on WebGPU the backend
// handle CHANGES (a new buffer is created), so any bind group referencing the old
// handle must be rebuilt by the caller; on GL the handle is preserved.
void resize_buffer(Device&, Buffer& b, uint64_t new_size, Usage usage);

// Rows to allocate for a grow-only buffer that has room for `have` and must hold `need`.
// A first size, or a jump, is taken as asked; a small step up is a mesh being refined
// stroke by stroke (dyntopo), so it gets an eighth more and the next strokes find room.
inline uint32_t grown_rows(uint32_t need, uint32_t have, uint64_t bytes_per_row) {
    if (have == 0 || need <= have || need - have > have / 4) return need;
    const uint64_t most = device_limits().max_storage_binding_size / bytes_per_row - 16;   // 16: a list's header words
    const uint64_t roomy = (uint64_t)need + need / 8 + 1024;
    return (uint32_t)(roomy < most ? roomy : (need < most ? most : need));
}

// Grow `b` to `new_size` bytes, keeping its first `keep` bytes. The handle changes on both
// backends: re-point whatever cached it.
void grow_buffer(Device&, Buffer& b, uint64_t new_size, uint64_t keep, Usage usage);

// Explicit memory barrier between two separately-submitted compute steps (the raw
// glMemoryBarrier sites that sit outside a single begin_compute batch). On GL it
// issues the storage+buffer-update barrier; on WebGPU it is a no-op (submit ordering
// already serialises dependent work).
void barrier(Device&);

// ========================== Render-side seam ==============================
// Added for the render-path port (renderer.cpp off raw GL). GL backend lands
// first; the WebGPU render backend lands with the Emscripten web target (the
// app isn't compiled under CHISEL_BACKEND_WEBGPU yet, so only the GL side is
// implemented this stage — nothing references these under webgpu).
//
// KEY SIMPLIFIER: almost no Chisel render shader SAMPLES a texture — matcap, the
// background gradient and the cursor are procedural; the picking MRT textures are
// written then read back to CPU, never sampled. So those render bind groups stay
// UBO-only and reuse the compute BindGroup / create_bind_group verbatim. Loose GL
// uniforms become a std140 UBO (the same move the compute kernels made), so both
// backends share one upload struct.
//
// THE ONE EXCEPTION: TextOverlay's bitmap-font HUD samples a single R8 font atlas.
// That is the whole reason for the small sampled-texture extension below (gpu::Texture
// + RenderPipelineDesc::sampled_texture + the optional texture arg on the render
// create_bind_group). It is deliberately sized to exactly that one case.

static const uint32_t kMaxVertexAttrs = 8;

// How a vertex attribute's bytes are interpreted. Maps to a GL type+size+normalize
// triple and to a WGPUVertexFormat.
enum class VertexFormat : uint32_t {
    F32, F32x2, F32x3, F32x4, // float[1..4]
    U8x4_norm,                // RGBA8 -> [0,1] (packed vertex colour)
};
enum class Topology : uint32_t { Triangles, TriangleStrip, Lines, Points };

// One vertex attribute: shader input `location`, read from vertex-buffer `slot`
// at byte `offset`, decoded as `format`. The per-vertex stride lives on the slot.
struct VertexAttr { uint32_t location; VertexFormat format; uint32_t slot; uint32_t offset; };
struct VertexSlot { uint32_t stride; bool per_instance = false; };  // bytes between consecutive vertices (or instances)

// Shader sources for a raster pipeline. GL compiles vert+frag GLSL; WebGPU one
// WGSL module (entry points vs_main/fs_main). Mirrors ShaderSources for compute.
struct RenderShaderSources {
    const char* wgsl      = nullptr;  // WebGPU: one module (vs_main/fs_main)
    const char* vert_glsl = nullptr;  // GL: #version 330 vertex stage
    const char* frag_glsl = nullptr;  // GL: #version 330 fragment stage
};

enum class TexFormat : uint32_t;  // defined with the offscreen-target section below

// ---- Sampled texture (a fragment-shader input) -------------------------------
// The ONLY texture Chisel samples is the bitmap-font atlas (a single-channel R8
// image, nearest-filtered). Created + uploaded once. A render pipeline that
// samples it sets RenderPipelineDesc::sampled_texture; the texture binds at
// kTextureBinding and its sampler at kSamplerBinding in the pipeline's bind group,
// while the Params UBO keeps its usual binding (63). WGSL declares them at
// @group(0) @binding(kTextureBinding/kSamplerBinding); GLSL uses a matching
// `layout(binding=kTextureBinding) uniform sampler2D` (its own binding namespace).
static const uint32_t kTextureBinding = 0;
static const uint32_t kSamplerBinding = 1;
// A second texture (RenderPipelineDesc::sampled_texture2: the baked preview's normal
// map beside its colour map) binds here; GLSL samples it from unit kTexture2Binding.
static const uint32_t kTexture2Binding = 2;
static const uint32_t kSampler2Binding = 3;

struct Texture {
    int width = 0, height = 0;
#if defined(CHISEL_BACKEND_WEBGPU)
    WGPUTexture     handle  = nullptr;
    WGPUTextureView view    = nullptr;
    WGPUSampler     sampler = nullptr;
#elif defined(CHISEL_BACKEND_GL)
    unsigned int handle = 0;   // GL texture id
#endif
};
// Create an R8 sampled texture of w×h and upload `data` (w*h bytes, one per texel),
// nearest min/mag filtering. rgba: RGBA8 instead (w*h*4 bytes) and linear filtering, for
// images seen at any size (baked maps). Row 0 of `data` is texture coordinate 0 on both
// backends. release_texture frees the backend objects.
Texture create_sampled_texture(Device&, int w, int h, const void* data, bool rgba = false);
void    release_texture(Texture&);

struct RenderPipelineDesc {
    RenderShaderSources shaders;
    const VertexAttr* attrs = nullptr; uint32_t attr_count = 0;
    const VertexSlot* slots = nullptr; uint32_t slot_count = 0;
    const BindEntry*  binds = nullptr; uint32_t bind_count = 0; // UBO layout (e.g. binding 63)
    Topology topology    = Topology::Triangles;
    bool     depth_test  = false;
    bool     depth_write = false;
    bool     blend       = false;  // straight alpha: src_alpha / one_minus_src_alpha
    bool     sampled_texture = false; // fragment samples one R8 texture (the font atlas)
    bool     sampled_texture2 = false; // ...and a second one (needs sampled_texture too)
    // Colour-target format signature. WebGPU bakes the colour-attachment count +
    // formats (and the depth format) into the pipeline, so a render pipeline is tied
    // to the render-pass layout it draws into; GL ignores this (FBO compatibility is
    // loose). Leave `color_targets` null for a SWAPCHAIN pipeline — the WebGPU backend
    // then uses a single colour target = the surface format. An OFFSCREEN pipeline
    // lists its target's formats here (must match the OffscreenTarget it draws into,
    // in attachment order). The depth format is implicit (every pass carries depth).
    // (Deferred from the render-seam port: "fold into RenderPipelineDesc at the web
    // stage" — see webgpu-port-plan.md.)
    const TexFormat* color_targets = nullptr; uint32_t color_target_count = 0;
};

struct RenderPipeline {
#if defined(CHISEL_BACKEND_WEBGPU)
    WGPURenderPipeline  handle = nullptr;
    WGPUBindGroupLayout bgl    = nullptr;
    WGPUPipelineLayout  pl     = nullptr;
    WGPUShaderModule    module = nullptr;
#elif defined(CHISEL_BACKEND_GL)
    unsigned int handle = 0;                 // GL program (0 = failed)
    unsigned int vao    = 0;                 // GL needs a VAO to draw; the pipeline owns one
    // vertex layout cache (replayed onto `vao` at draw time from the bound buffers)
    uint32_t   attr_count = 0;
    VertexAttr attrs[kMaxVertexAttrs] = {};
    uint32_t   slot_stride[kMaxVertexAttrs] = {};
    bool       slot_instanced[kMaxVertexAttrs] = {};
    // UBO bind layout (GL has no BGL object — resolve target at bind, like compute)
    uint32_t binding_count = 0;
    uint32_t binding_id[kMaxBindings]   = {};
    Bind     binding_type[kMaxBindings] = {};
    // pipeline render state, applied at set_pipeline
    uint8_t topology = 0, depth_test = 0, depth_write = 0, blend = 0;
#endif
};
RenderPipeline create_render_pipeline(Device&, const RenderPipelineDesc&);
void release_render_pipeline(RenderPipeline&);

// Bind group for a render pipeline (same BindGroup type as compute; resolves each
// slot's GL target from the render pipeline's layout). `tex` is the sampled texture
// for a sampled_texture pipeline (the font atlas) — null for the UBO-only pipelines.
BindGroup create_bind_group(Device&, RenderPipeline&, const BindBufferEntry* entries,
                            uint32_t entry_count, const Texture* tex = nullptr,
                            const Texture* tex2 = nullptr);

// A render target: the default framebuffer (swapchain) for now; offscreen MRT
// (the picking FBO) grows this struct in the picking slice. `clear` clears colour
// to `clear_color` at begin; otherwise the existing contents load.
struct RenderTarget {
    int   width = 0, height = 0;
    bool  clear = false;
    float clear_color[4] = {0, 0, 0, 1};
#if defined(CHISEL_BACKEND_GL)
    unsigned int fbo = 0;                 // 0 = default framebuffer
#elif defined(CHISEL_BACKEND_WEBGPU)
    WGPUTextureView color = nullptr;      // surface view, acquired per frame
#endif
};

// One render pass = bind target + viewport, record draws, end. Maps 1:1 to a
// WebGPU render pass encoder; the GL backend binds the FBO/viewport at begin and
// the vertex/index buffers are recorded for replay at draw.
struct RenderPass {
    Device* dev = nullptr;
#if defined(CHISEL_BACKEND_WEBGPU)
    WGPUCommandEncoder      enc  = nullptr;
    WGPURenderPassEncoder   pass = nullptr;
#elif defined(CHISEL_BACKEND_GL)
    unsigned int vbuf[kMaxVertexAttrs] = {}; // vertex buffer per slot (set_vertex_buffer)
    unsigned int ibuf = 0;                   // index buffer (set_index_buffer)
    RenderPipeline* pipe = nullptr;          // current pipeline (set_pipeline)
    bool offscreen = false;                  // begin_offscreen_pass → rebind fbo 0 at end
#endif
};
RenderPass begin_render_pass(Device&, const RenderTarget&);
void set_pipeline(RenderPass&, RenderPipeline&);
void set_bind_group(RenderPass&, RenderPipeline&, BindGroup&);          // UBO group
void set_vertex_buffer(RenderPass&, uint32_t slot, const Buffer&);
void set_index_buffer(RenderPass&, const Buffer&);                       // 32-bit indices
void draw(RenderPass&, uint32_t vertex_count, uint32_t first_vertex = 0);
void draw_indexed(RenderPass&, uint32_t index_count);
// The same draws for whole meshes, which can be tens of millions of triangles. GL cuts
// them into runs of kDrawSliceVerts and flushes between runs, so each run is its own
// job for the driver: a driver gives one GPU job a fixed time (640 ms on Intel xe)
// and resets the engine past it, and one 62.9M-tri draw sat on that line (2026-11-11).
// Triangle lists only. WebGPU draws in one go: a render pass is one submission however
// it is cut, and its buffer limit refuses meshes that size first.
// CHISEL_DRAW_SLICE_MTRIS=<n> overrides the run length (0 = never cut), for measuring.
constexpr uint32_t kDrawSliceVerts = 4u * 1000u * 1000u * 3u;   // 4M triangles
void draw_sliced(RenderPass&, uint32_t vertex_count);
void draw_indexed_sliced(RenderPass&, uint32_t index_count);
// The same indexed mesh once per element of the per_instance slots. GL cuts it into jobs as above, between copies
// where it can and inside one when a single copy is past the run length.
void draw_indexed_instanced(RenderPass&, uint32_t index_count, uint32_t instance_count);
void end_render_pass(RenderPass&);

// ---- Offscreen MRT render target + readback ----------------------------------
// The brush screen-buffer pass and the entity-id pick pass render into an offscreen
// multi-target FBO (linear depth / world normal / triangle-id / barycentrics) and
// then read regions back to CPU at discrete points (pen-down, pick click). This is
// the renderer's only readback path; the architecture forbids it mid-stroke.

// Colour-attachment texel formats used by those targets.
enum class TexFormat : uint32_t { R32F, RGB16F, RG16F, R32UI };

static const uint32_t kMaxColorAttachments = 4;

// A persistent offscreen target: up to kMaxColorAttachments colour textures (each
// its own TexFormat) + a depth/stencil buffer for z-test. Created once, resized
// with the window. (GL: an FBO + colour textures + a depth RBO. WebGPU: textures +
// views, built at the web stage.)
struct OffscreenTarget {
    int width = 0, height = 0;
    uint32_t color_count = 0;
    TexFormat color_fmt[kMaxColorAttachments] = {};
#if defined(CHISEL_BACKEND_GL)
    unsigned int fbo = 0;
    unsigned int color_tex[kMaxColorAttachments] = {};
    unsigned int depth_rbo = 0;
#elif defined(CHISEL_BACKEND_WEBGPU)
    WGPUTexture     color_tex[kMaxColorAttachments]  = {};
    WGPUTextureView color_view[kMaxColorAttachments] = {};
    WGPUTexture     depth_tex  = nullptr;            // RenderAttachment depth for z-test
    WGPUTextureView depth_view = nullptr;
    WGPUBuffer      readback   = nullptr;            // lazily grown staging for read_target_region
    uint64_t        readback_size = 0;
#endif
};
OffscreenTarget create_offscreen_target(Device&, int w, int h,
                                        const TexFormat* fmts, uint32_t color_count);
void resize_offscreen_target(Device&, OffscreenTarget&, int w, int h);
void release_offscreen_target(OffscreenTarget&);

// Per-attachment op at offscreen-pass begin. `enabled` = the attachment is written
// this pass (the pick pass writes only depth+id; GL maps the rest to GL_NONE).
// `clear` = clear it first; `is_uint` selects u[] (R32UI id buffers) over f[].
struct ColorOp {
    bool enabled = true;
    bool clear   = false;
    bool is_uint = false;
    float    f[4] = {0, 0, 0, 0};
    uint32_t u[4] = {0, 0, 0, 0};
};
struct OffscreenPassDesc {
    ColorOp color[kMaxColorAttachments];
    bool clear_depth = false;
};
// Begin a render pass into an offscreen target (binds the FBO, sets the draw-buffer
// mask, applies the per-attachment clears + the viewport). Draw with the same
// set_pipeline/set_vertex_buffer/draw ops; end_render_pass rebinds the default FBO.
RenderPass begin_offscreen_pass(Device&, OffscreenTarget&, const OffscreenPassDesc&);

// Read a w×h region of colour `attachment` back to `out` (pixel layout implied by
// that attachment's TexFormat). `y` is top-left origin (flipped to GL internally),
// and rows land top-down on BOTH backends: out row 0 = the requested `y`.
// Synchronous — legal only at the discrete readback points, never mid-stroke.
// (GL: glReadBuffer+glReadPixels. WebGPU: copyTextureToBuffer + map, like map_read.)
void read_target_region(Device&, OffscreenTarget&, uint32_t attachment,
                        int x, int y, int w, int h, void* out);

// ---- Async readback tickets ---------------------------------------------------
// Non-blocking GPU→CPU reads for anything that runs inside the frame loop: kick a
// copy now, poll ticket_ready on later frames, ticket_take the bytes when they land.
// The frame callback must never block or suspend on a readback (the web build dies
// on it under JSPI), so per-dab / per-frame readers go through tickets; the blocking
// read_buffer / read_target_region stay legal only at one-shot user-paced points.
//   GL:          buffer reads: copy to staging + fence, polled; texture reads are
//                still synchronous at kick (once per stroke, not per dab).
//   wgpu-native: copy + mapAsync; process_events polls the device (non-blocking).
//   web:         copy + mapAsync; process_events pumps the instance — no suspend.
using ReadTicket = uint32_t;                        // 0 = invalid / none
ReadTicket read_buffer_async(Device&, const Buffer& src, uint64_t offset, uint64_t size);
// Result layout matches read_target_region's contract for the attachment's format
// (tight rows, 16F expanded to float): bytes = texformat_out_bpp(fmt) * w * h.
ReadTicket read_target_region_async(Device&, OffscreenTarget&, uint32_t attachment,
                                    int x, int y, int w, int h);
constexpr uint32_t texformat_out_bpp(TexFormat f) {
    return f == TexFormat::RGB16F ? 12u : f == TexFormat::RG16F ? 8u : 4u;
}
void process_events(Device&);                        // pump map callbacks (once per frame)
// Hand everything recorded so far to the GPU as its own job. GL batches a whole frame
// into one submission otherwise, and the kernel's per-job watchdog (2 s on recent
// amdgpu) then has to fit all of the frame's work. WebGPU submits are already separate
// jobs, so it is a no-op there.
void flush(Device&);
bool ticket_ready(Device&, ReadTicket);              // data landed (or failed)?
// A replay (recorder.h) turns this on: ticket_ready then waits for the data. Its frames outrun the GPU, and strokes
// ended dozens of frames late, under later input. Never on while someone sculpts. GL only; WebGPU keeps polling.
void set_tickets_wait(bool wait);
// Copy the result into out (out_size must equal the request size) and release the
// ticket. Returns false if the read failed (out is zero-filled). Consumes the ticket.
bool ticket_take(Device&, ReadTicket, void* out, uint64_t out_size);
void ticket_drop(Device&, ReadTicket);               // release without reading

} // namespace gpu
