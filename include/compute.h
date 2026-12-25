#pragma once
#include <glad/glad.h>
#include "gpu/gpu.h"      // the GPU seam (RHI); backend chosen at build time
#include <cstdint>
#include <vector>

struct AdjacencySplice; // splice_adjacency makes the CPU table's edit to the GPU's
struct Mesh;            // gpu_cascade_replay fills pos/norm SOA arrays
struct MultiresStack;   // gpu_cascade_replay reads topo_cache/disp/frames
struct PaintLayerStack; // upload_paint_layers builds the composite's layer table from it

// SSBO binding points (shared between C++ and GLSL)
enum ComputeBinding : GLuint {
    BIND_POSITIONS   = 0,
    BIND_NORMALS     = 1,
    BIND_INDICES     = 2,
    BIND_ACCUM       = 3,
    BIND_ADJACENCY_OFFSET = 4,
    BIND_ADJACENCY_LIST   = 5,
    BIND_DIRTY_VERTS = 6,
    BIND_MIRROR_MAP  = 7,
    BIND_MOVE_AFFECTED   = 8,
    BIND_MOVE_WEIGHTS    = 9,
    BIND_MOVE_WEIGHTS_PONG = 10,
    BIND_MOVE_INIT       = 11,
    BIND_MASK            = 12,
    BIND_REMESH_IN_POS   = 13,   // remesh smooth: ping positions (input)
    BIND_REMESH_WEIGHTS  = 14,   // remesh smooth: per-vertex weights
    BIND_REMESH_PINNED   = 15,   // remesh smooth: per-vertex pinned flags
    BIND_REMESH_TRISEL   = 16,   // remesh smooth: per-tri selection flags (full/grown)
    BIND_REMESH_CORE_SEL = 17,   // remesh smooth_weights: per-tri core selection
    BIND_REMESH_TRISEL_PONG = 18,// remesh grow/mirror selection: per-tri input snapshot
    BIND_SEAM_WELD_MAP      = 19,// seam weld: per-vertex merge target
    BIND_ACCUM_SYM          = 20,// draw symmetrize: output (apply reads as accum when bound at BIND_ACCUM)
    // Voxel-merge (SDF) bindings — see sdf.h / sdf-remesh-spec.md.
    BIND_SDF_SOUP_POS = 21,  // float3 soup vertex positions (world)
    BIND_SDF_SOUP_IDX = 22,  // uint   soup triangle indices (3 per tri)
    BIND_SDF_DIST     = 23,  // uint   band distance grid (float bits, atomicMin)
    BIND_SDF_FIELD    = 24,  // float  signed field grid  (MC input)
    BIND_SDF_MC_OUT   = 25,  // float  MC output soup (pos+normal interleaved)
    BIND_SDF_MC_COUNT = 26,  // uint   MC output triangle counter (atomic)
    BIND_SDF_TRITABLE = 27,  // int    MC 256x16 triangle table
    BIND_COLOR        = 28,  // uint   per-vertex packed RGBA8 albedo (paint)
    BIND_LIMB_POS_SRC = 29,  // float3 read-side position snapshot for limb relax ping-pong
    // GPU-resident undo: pen-up multires diff (see multires_gpu.h, Phase 2b).
    BIND_MULTIRES_DISP     = 30, // float3 disp layer of the active level (in: snap, out: new)
    BIND_MULTIRES_FRAMES   = 31, // float9 tangent frame (t,b,n) per vert of the active level
    BIND_MULTIRES_SNAP_POS = 32, // float3 pen-down world position snapshot
    BIND_MULTIRES_BASE     = 33, // float3 base positions (out, base-level strokes)
    BIND_MULTIRES_STAGE    = 34, // float6 per touched vert: target(3) + source(3) disp (undo apply ring)
    BIND_UNDO_RING         = 35, // float6 per touched vert: old(3) + new(3) — persistent undo history (3b-iii)
    BIND_SDF_SPLAT_BOX     = 36, // uint6 per-tri voxel box: g0.xyz + span.xyz (SDF splat Pass A→C)
    BIND_SDF_SPLAT_OFFSET  = 37, // uint exclusive scan of footprint (SDF splat Pass C: owner search)
    BIND_SDF_FWN_NODES     = 38, // FwnNode[] BVH+dipole tree for the fast winding-number sign pass
    BIND_SDF_FWN_TRIORDER  = 39, // uint   leaf-contiguous triangle order (sign pass exact-leaf fetch)
    BIND_ALPHA_TEX         = 40, // float  brush-alpha bitmap (w*h, row-major, 0..1) — shared dab stamp
    BIND_DENSITY           = 41, // float  per-vertex remesh-density field (0=coarse .. 1=dense, 0.5 neutral)
    // GPU level-switch cascade replay (see compute_cascade.cpp / subdiv-switch-perf-spec.md #4).
    BIND_CASCADE_SRC       = 42, // float3 coarse positions (replay pass input / final pos for normals)
    BIND_CASCADE_DST       = 43, // float3 fine positions (replay pass output, disp applied in place)
    BIND_CASCADE_MID       = 44, // uint4 per midpoint: v0,v1,opp0,opp1 (cached SubdivStencil mid table)
    BIND_BLOCK_LIST        = 45, // uint   [count, b0, b1, ...] active blocks for dispatch culling
    BIND_DISPATCH_ARGS     = 46, // uint3  workgroup counts for dispatch_indirect
    BIND_BLOCK_BOXES       = 47, // float6 per-block world AABB (dispatch culling)
    BIND_BLOCK_STICKY      = 48, // uint   per-block "already listed this frame" flag
    BIND_NORM_MARK         = 49, // uint   per-vertex frame stamp (normals_expand dedupe)
    BIND_NORM_LIST         = 50, // uint   [count, v0, v1, ...] verts whose normals need recomputing
    BIND_COLOR_DISPLAY     = 51, // uint   composited RGBA8 the renderer shows (paint layers; BIND_COLOR = active layer)
    BIND_PAINT_LAYER_POOL  = 52, // uint   inactive visible layers: packed ids+values / dense values, offsets in the table
    BIND_SMOOTH_OWNED      = 53, // uint2  per-vertex {bits(owned surface), dab tag}: smooth_owned -> smooth_apply
    BIND_FOLD_COUNT        = 54, // uint   fold guard: folded verts met, one counter per pass (atomic)
    BIND_DECAL_TEX         = 55, // uint   decal colours, premultiplied RGBA8, alpha_tex's size (paint only)
    // Listed elements to and from the CPU, and the local adjacency edit (compute_lists.cpp).
    BIND_LIST_IDS             = 56, // uint   which elements
    BIND_LIST_PACKED          = 57, // uint   their values packed in list order (the splice: its edit words)
    BIND_LIST_FULL            = 58, // uint   the per-vertex / per-triangle buffer they live in
    BIND_ADJACENCY_OUT_OFFSET = 59, // uint   adjacency splice: new offsets
    BIND_ADJACENCY_OUT_LIST   = 60, // uint   adjacency splice: new list
    // Per-dab dirty-list region (base word + id capacity) for the arena below. Shared
    // by every kernel that appends to the dirty list, so their own Params blocks stay
    // untouched. Written once per dab by set_dirty_region().
    BIND_DIRTY_REGION      = 61,
    BIND_ALPHA_PARAMS      = 62, // 48-byte AlphaParams UBO (per-dab stamp frame) — shared dab stamp
    // Reserved high slot for the per-dispatch std140 Params UBO that replaces loose
    // GL uniforms on the gpu:: seam (see webgpu-port-plan.md / CONVENTIONS.md). Every
    // ported kernel binds its *ParamsGPU block here.
    BIND_PARAMS            = 63,
};

// std140 payload for BIND_DIRTY_REGION — 16 bytes, shared by every dirty-writing
// kernel. `cap` is how many ids the region can hold; a kernel MUST bounds-check its
// atomic index against it, and the counter deliberately keeps counting past it so the
// CPU can detect the overflow (see take_count_list_read's out_total).
struct DirtyRegionGPU {
    uint32_t base;        // word offset of the region's counter inside the arena
    uint32_t cap;         // ids the region can hold (excludes the counter word)
    uint32_t block_mode;  // 1 = kernels index vertices through the active-block list
    uint32_t max_groups;  // device workgroups-per-dimension limit: dirty_args folds past it
};

// Vertices bucket into fixed runs for dispatch culling. This length MUST equal the
// workgroup size of every kernel that dispatches one workgroup per block, because the
// lane index IS the offset inside the block — change one and you must change both.
//
// Measured on this machine (Arc B570) at 2.6M verts: 64-vertex blocks put a dab in
// 4.4% of the mesh at 45% lane occupancy, against 8.7% at 23% for 256-vertex blocks.
// Fewer threads dispatched AND better filled, so 64 wins outright; the earlier
// preference for 256 came from an RX 560, which schedules differently.
static constexpr uint32_t kVertexBlock = 64u;

struct DrawAccumParams {
    float anchor_a_x, anchor_a_y, anchor_a_z;
    float anchor_b_x, anchor_b_y, anchor_b_z;  // ignored when use_b == 0
    int   use_b;                               // 0 or 1
    float world_radius;
    float disp_amount;
    float hardness;
    float view_a_x, view_a_y, view_a_z;
    float view_b_x, view_b_y, view_b_z;
    // Anchor surface normal at the cursor pixel. Each dab blends the vert's
    // frozen normal toward this so crossing ridges don't fold geometry along
    // the flank normals.
    float anchor_normal_a_x, anchor_normal_a_y, anchor_normal_a_z;
    float anchor_normal_b_x, anchor_normal_b_y, anchor_normal_b_z;
    uint32_t vertex_count;
    int inflate;  // 0 = draw (push along cursor normal), 1 = inflate (per-vertex normal)
    // Inflate's form: centre of the sphere fitted under the dab (lobe b mirrors it in x)
    // and its sign (+1 convex, -1 concave, 0 = no fit: push along each vert's normal).
    float form_center_x = 0.0f, form_center_y = 0.0f, form_center_z = 0.0f;
    float form_sign = 0.0f;
    // Clay: displace TO the plane sitting disp_amount above the anchor, rather than
    // BY disp_amount. Clamped to one direction so it fills hollows and levels up to
    // the plane without carving away detail that already sits proud of it.
    int clay;
    // Clamp direction for that one-way fill: +1 building, -1 carving. Carried
    // separately from disp_amount's sign because the area-plane bias can push
    // target_h past zero (anchor on a ridge, averaged plane below it) — the sign of
    // target_h no longer tells the kernel which way the stroke is going.
    int clay_sign;
    // Phase-2 melt: 0 preserves proud detail (freeze); >0 eases verts past the plane
    // partway back to it, evening crossings instead of stacking them. See draw_accum.
    float clay_melt;
};

struct SmoothAccumParams {
    float anchor_x, anchor_y, anchor_z;
    float world_radius;
    float hardness;
    int region_x, region_y, region_w, region_h;
    int screen_h;
    uint32_t tri_count;
    uint32_t vertex_count;
    float strength;
    int iterations;
    // Geometric mirror: smooth a second lobe at the reflected anchor. Independent
    // of any pairing — the far side is smoothed because it is under the reflected
    // brush, not because a twin was found for it.
    float anchor_b_x, anchor_b_y, anchor_b_z;
    int   use_b;
    // Topological mirror: clip the gate to the anchor's own side of x=0 and let
    // smooth_mirror_apply reflect the result onto the twins after every iteration.
    // Requires a genuinely symmetric tessellation; see DabContext::mirror_pairs.
    bool  mirror_pairs;
};

struct CreaseAccumParams {
    float anchor_a_x, anchor_a_y, anchor_a_z;
    float anchor_b_x, anchor_b_y, anchor_b_z;
    int   use_b;
    float world_radius;
    float disp_amount;
    float pinch_amount;
    float hardness;
    float view_a_x, view_a_y, view_a_z;
    float view_b_x, view_b_y, view_b_z;
    float anchor_normal_a_x, anchor_normal_a_y, anchor_normal_a_z;
    float anchor_normal_b_x, anchor_normal_b_y, anchor_normal_b_z;
    float stroke_dir_x, stroke_dir_y, stroke_dir_z;  // zero length = no axis yet
    float roundness;   // Dot: 0 = a groove along the stroke, 1 = a round pit per dab
    uint32_t vertex_count;
};

struct PinchAccumParams {
    float anchor_a_x, anchor_a_y, anchor_a_z;
    float anchor_b_x, anchor_b_y, anchor_b_z;
    int   use_b;
    float world_radius;
    float pinch_amount;
    float hardness;
    float view_a_x, view_a_y, view_a_z;
    float view_b_x, view_b_y, view_b_z;
    float anchor_normal_a_x, anchor_normal_a_y, anchor_normal_a_z;
    float anchor_normal_b_x, anchor_normal_b_y, anchor_normal_b_z;
    uint32_t vertex_count;
};

struct MaskPaintParams {
    float anchor_a_x, anchor_a_y, anchor_a_z;
    float anchor_b_x, anchor_b_y, anchor_b_z;
    int   use_b;
    float world_radius;
    float hardness;
    float paint_strength;
    uint32_t vertex_count;
};

struct ColorPaintParams {
    float anchor_a_x, anchor_a_y, anchor_a_z;
    float anchor_b_x, anchor_b_y, anchor_b_z;
    int   use_b;
    float world_radius;
    float hardness;
    float paint_strength;       // lerp factor toward paint_color (0..1, * falloff)
    float paint_r, paint_g, paint_b;  // brush albedo, linear [0,1]
    float paint_a = 1.0f;             // target coverage: 1 = paint, 0 = erase to transparent
    bool  decal = false;              // stamp the uploaded decal's colours (paint only)
    uint32_t vertex_count;
    // Colour smooth only: Blend's stroke direction (world, unit) and how strictly the
    // pass follows it. flow_amt 0 = the plain smooth.
    float flow_x = 0.0f, flow_y = 0.0f, flow_z = 0.0f, flow_amt = 0.0f;
};

struct MoveCaptureParams {
    float anchor_x, anchor_y, anchor_z;
    float world_radius;
    float hardness;
    bool mirror_x;
    uint32_t vertex_count;
};

struct MoveApplyParams {
    float total_dx, total_dy, total_dz;
    bool mirror_x;
    uint32_t vertex_count;  // for safety bounds (unused inside shader, kept for symmetry)
};

// Limb (snakehook) brush. Reuses the move capture (BIND_MOVE_WEIGHTS / affected /
// mask). drag is INCREMENTAL (pos += this-dab delta * w) rather than move's
// absolute init+total, so the per-dab tangential relax persists and accumulates.
struct LimbDragParams {
    float dx, dy, dz;       // this dab's world-space drag increment
    float radius;           // world brush radius
    float tip[3];           // where the grabbed point is before this dab
    float turn[3];          // the tip's turn this dab: axis * sin(angle)
    float turn_cos;
    bool mirror_x;
    uint32_t vertex_count;
};

// Pose brush: one MOVING bone of the grab, byte-identical to pose_apply.{comp,wgsl}'s
// Bone (5 vec4s). Rotation and stretch rewritten each dab (brush.cpp apply_pose_gpu).
struct PoseBoneGPU {
    float f[4];    // fixed end xyz
    float r0[4];   // rotation column 0, w = length at pen-down
    float r1[4];   // rotation column 1, w = stretch
    float r2[4];   // rotation column 2
    float u[4];    // unit axis fixed -> moving, at pen-down
};
static_assert(sizeof(PoseBoneGPU) == 80, "pose Bone must be 5 vec4s");

// std140 Params block at binding 63. Four moving bones, one per lane of the
// per-vertex weight vec4 (the bones touching the grabbed sphere).
constexpr int kPoseGpuBones = 4;
struct PoseParamsGPU {
    uint32_t bone_count;
    uint32_t affected_count;
    uint32_t _pad0, _pad1;
    PoseBoneGPU bones[kPoseGpuBones];
};
static_assert(sizeof(PoseParamsGPU) == 16 + 4 * 80, "pose Params UBO must be 336 bytes");

struct ComputeState {
    bool supported;
    bool has_native_float_atomics;  // GL_NV_shader_atomic_float

    // GPU seam device handle. On the GL backend this is an empty handle (a current
    // GL context must already exist); on WebGPU it carries the device+queue. Kernels
    // ported onto gpu:: (Seam Step 2b, mask first) dispatch through this.
    gpu::Device gpu_dev;
    int max_workgroup_size;
    int max_workgroup_invocations;
    int max_ssbo_bindings;

    // Accumulation buffer: 4 uints per vertex (dx, dy, dz, weight as float-bits)
    gpu::Buffer accum_ssbo;
    uint32_t accum_vertex_count;

    // Brush alpha (stamp) — SHARED across every falloff-computing dab kernel. The
    // selected grayscale bitmap lives in alpha_tex_ssbo (row-major float 0..1); the
    // per-dab stamp frame (screen-aligned tangent/bitangent + enable + dims) rides
    // in the 48-byte alpha_params_ubo. A dab kernel samples it and multiplies its
    // computed falloff weight. Both buffers are ALWAYS allocated (a 1x1 dummy with
    // enabled=0 when no alpha is active) so bind groups stay complete. See BIND_ALPHA_*.
    gpu::Buffer alpha_tex_ssbo;        // float[w*h], 0..1, row-major
    gpu::Buffer alpha_params_ubo;      // 48-byte AlphaParams block (per-dab)
    uint32_t    alpha_tex_w = 0;
    uint32_t    alpha_tex_h = 0;
    bool        alpha_enabled = false; // mirror of the last-set frame's enable
    // Decal colours beside the alpha (which then holds the decal's shape): the paint
    // kernel's alone. A 1x1 dummy when none is up, so its bind group stays complete.
    gpu::Buffer decal_tex_ssbo;        // uint[w*h] premultiplied RGBA8, alpha_tex's size
    bool        decal_loaded = false;

    // Symmetrized accumulation buffer (same shape as accum_ssbo). Populated by
    // the draw symmetrize pass when mirror_x is on; each paired (v, mv) gets
    // out[v] = accum[v] + (-mx, my, mz, mw), so apply produces byte-for-byte
    // mirrored displacements regardless of tessellation drift between twins.
    gpu::Buffer accum_sym_ssbo;

    // Draw brush — ported onto the gpu:: seam (Seam Step 2b). draw_accum carries a
    // 112-byte std140 Params block; apply/symmetrize/mirror only need vertex_count,
    // so they share a 16-byte UBO. has_draw()/has_draw_symmetrize() report readiness.
    gpu::ComputePipeline draw_accum_pipeline;
    gpu::Buffer          draw_accum_ubo;       // 144-byte DrawAccumParams block
    gpu::Buffer          draw_vcount_ubo;      // 16-byte {vertex_count} — shared by apply/sym/mirror

    // Draw symmetrize-accum compute shader: folds mirror twin's accum into v's
    // own accum so paired displacements are strictly X-mirror symmetric.
    gpu::ComputePipeline draw_symmetrize_pipeline;

    // Stroke-begin snapshot of vertex normals. Draw_accum reads displacement
    // direction from this frozen buffer so each dab moves verts along the
    // surface normal as it was at pen-down, not the live (already-perturbed)
    // VBO normal. Without this, every dab biases toward the camera and long
    // strokes near silhouettes fold triangles.
    gpu::Buffer stroke_norm_ssbo;
    uint32_t stroke_norm_capacity;

    // Draw apply compute shader (normalizes accum → writes positions)
    gpu::ComputePipeline draw_apply_pipeline;

    // Draw mirror apply compute shader (writes negated-X displacements to mirror twins)
    gpu::ComputePipeline draw_mirror_apply_pipeline;

    // Smooth brush compute shaders — ported onto the gpu:: seam (Seam Step 2b).
    // Buffer-only (the triid/bary pick read is CPU-side back-projection in brush.cpp,
    // NOT a compute input), so it fits the existing seam with no texture-bind work.
    // accum carries a 32-byte Params block, apply a 16-byte one, mirror_apply a
    // 16-byte one. has_smooth() reports readiness.
    gpu::ComputePipeline smooth_accum_pipeline;
    gpu::ComputePipeline smooth_apply_pipeline;
    gpu::ComputePipeline smooth_mirror_apply_pipeline;
    gpu::Buffer          smooth_accum_ubo;        // 32-byte SmoothAccumParams block
    gpu::Buffer          smooth_apply_ubo;        // 16-byte {vcount, strength, mirror_x, seam_band}
    gpu::Buffer          smooth_mirror_ubo;       // 16-byte {vcount, anchor_x}
    // smooth_owned pre-pass: each touched vertex's owned surface, written once per
    // iteration so smooth_apply stops re-summing every neighbour's 1-ring.
    gpu::ComputePipeline smooth_owned_pipeline;
    gpu::Buffer          smooth_owned_ssbo;       // uint2 per vertex, zeroed at creation
    uint32_t             smooth_owned_capacity = 0;
    uint32_t             smooth_owned_tag = 0;    // per dab; 0 is never issued

    // Stroke autosmooth: one-pass Laplacian over a vert-ID list at fixed strength.
    // Runs at pen-up over snap_list verts on draw strokes when autosmooth is enabled.
    gpu::ComputePipeline stroke_smooth_apply_pipeline;
    gpu::Buffer          stroke_smooth_ubo;   // 16-byte {dirty_count, strength} block
    gpu::ComputePipeline fold_guard_pipeline;
    gpu::Buffer          fold_guard_ubo;      // 32-byte FoldGuardParamsGPU block
    gpu::Buffer          fold_list_ssbo;      // [ids listed, kFoldGuardPasses counters, ids...]
    gpu::Buffer          fold_mark_ssbo;      // per vertex: fold_stamp = in the stroke, + 1 = listed
    gpu::Buffer          fold_region_ubo;     // fold_list as dirty_args' source
    gpu::Buffer          fold_args_ssbo;      // the relax passes' workgroup counts
    uint32_t             fold_capacity = 0;
    uint32_t             fold_stamp = 0;      // even, + 2 per stroke; 0 = never

    // Mirror constraint projection: after each geometry dab (and the pen-up
    // autosmooth) re-imposes exact X-mirror symmetry over the touched verts —
    // seam verts snap to x=0, pairs average with the reflected twin. One sink
    // instead of per-brush symmetry in every producer kernel.
    gpu::ComputePipeline mirror_project_pipeline;
    gpu::Buffer          mirror_project_ubo;  // 16-byte {vcount, list_mode, list_count}
    gpu::Buffer          mirror_list_region_ubo;   // DirtyRegionGPU for lists outside the dab arena

    // Crease + pinch brushes — ported onto the gpu:: seam (Seam Step 2b). Both are
    // accum-only kernels (deposit into the shared accum buffer); the apply side
    // reuses draw_apply / symmetrize / mirror_apply. Crease carries a 112-byte Params
    // block, pinch a 96-byte one.
    gpu::ComputePipeline crease_accum_pipeline;
    gpu::Buffer          crease_ubo;
    gpu::ComputePipeline pinch_accum_pipeline;
    gpu::Buffer          pinch_ubo;

    // Mask brush — ported onto the gpu:: seam (Seam Step 2b). Pipeline compiled from
    // the embedded mask_paint kernel; the std140 Params block (binding 63) replaces
    // the old loose uniforms and is uploaded per dab. has_mask() reports availability.
    // mask_smooth is the smooth gesture while the mask brush is active: blends mask
    // values toward the 1-ring neighbour average (never touches geometry), so mask
    // edits stay in their own undo category. has_mask_smooth() reports readiness.
    gpu::ComputePipeline mask_pipeline;
    gpu::ComputePipeline mask_smooth_pipeline;
    gpu::Buffer          mask_params_ubo;
    gpu::Buffer          mask_smooth_ubo;    // 48-byte block, same shape as mask_paint's

    // Density brush — the remesh-density field painted in Paint mode (density
    // target). Kernel pair cloned from the mask brush (same Params shape, buffer
    // swapped to BIND_DENSITY); density_colormap writes colormap(density) into the
    // display colour VBO for the field view. has_density_kernels() reports readiness.
    gpu::ComputePipeline density_pipeline;
    gpu::ComputePipeline density_smooth_pipeline;
    gpu::ComputePipeline density_colormap_pipeline;
    gpu::Buffer          density_params_ubo;
    gpu::Buffer          density_smooth_ubo;
    gpu::Buffer          density_colormap_ubo;   // 16-byte {vertex_count}

    // Paint brush — ported onto the gpu:: seam (Seam Step 2b). Buffer-only: writes the
    // colour VBO/SSBO directly (lerp-to-colour) and the paint-smooth blends each vertex
    // colour toward its 1-ring neighbour average. paint carries a 64-byte std140 Params
    // block, smooth a 48-byte one. has_color()/has_color_smooth() report readiness.
    gpu::ComputePipeline color_paint_pipeline;
    gpu::ComputePipeline color_smooth_pipeline;
    gpu::Buffer          color_paint_ubo;     // 64-byte ColorPaintParams block
    gpu::Buffer          color_smooth_ubo;    // 48-byte ColorSmoothParams block

    // Paint layers composite (shaders/*/color_composite.*): blends every visible layer
    // into the display buffer. The active layer is read from color_ssbo (what the brush
    // writes); the others come from paint_layer_pool_ssbo, rebuilt by
    // upload_paint_layers() whenever the stack changes (never per dab). The table is
    // kept CPU-side too so a per-dab dispatch only rewrites list_mode.
    gpu::ComputePipeline color_composite_pipeline;
    gpu::Buffer          color_composite_ubo;      // 336-byte ColorCompositeParams block
    gpu::Buffer          paint_layer_pool_ssbo;    // owned; grows, never shrinks
    std::vector<uint32_t> paint_layer_pool_cpu;    // staging, kept for its capacity
    uint32_t             paint_layer_table[4 + 16 + 64] = {};   // ColorCompositeParamsGPU image
    bool                 paint_layers_uploaded = false;
    uint32_t             paint_layers_vcount = 0;  // the table's dense offsets assume this mesh size

    // Move brush compute shaders — ported onto the gpu:: seam (Seam Step 2b).
    // Stateful: capture-once weights + per-dab apply. Capture carries a 32-byte
    // std140 Params block, apply a 16-byte one; weight_smooth takes no UBO (it is
    // sized to the affected set and gated on affected_count). The move buffers below
    // stay GL-owned (wrapped in views at dispatch). has_move() reports availability.
    gpu::ComputePipeline move_capture_pipeline;       // brute-force per-vertex world-distance gate: sets weight, init pos, appends affected
    gpu::ComputePipeline move_weight_smooth_pipeline; // ping-pong Laplacian over affected list
    gpu::ComputePipeline move_apply_pipeline;         // per-dab: pos = init + total*w.x + mirror_total*w.y (mirror summed in-place)
    gpu::Buffer          move_capture_ubo;            // 32-byte MoveCaptureParams block
    gpu::Buffer          move_apply_ubo;              // 16-byte {total} block

    // Move stroke buffers (allocated lazily, persist across strokes; resized as vertex_count grows)
    // Seam-owned gpu::Buffers (Step 2 cont): grow-only scratch; clears/copies/readback via .handle.
    gpu::Buffer move_affected_ssbo;       // [count, v0, v1, ...]
    gpu::Buffer move_weights_ssbo;        // vec2 per vertex: (primary, mirror) brush weights
    gpu::Buffer move_weights_pong_ssbo;   // vec2 per vertex (ping-pong scratch)
    gpu::Buffer move_init_ssbo;           // 3 floats per vertex (snapshotted at capture)
    uint32_t move_buffers_capacity;

    // Limb (snakehook) brush — ported onto the gpu:: seam (Seam Step 2b). Incremental
    // drag + tangential redistribution. Shares the move capture (weights/affected/init);
    // adds a relax pass. has_limb() reports readiness. The scratch SSBO stays GL-owned
    // (wrapped in a view at dispatch; the copy snapshot/copy-back stay raw GL).
    gpu::ComputePipeline limb_drag_pipeline;   // per-dab: pos += (delta*w.x + mirror_delta*w.y)*(1-mask)
    gpu::ComputePipeline limb_relax_pipeline;  // tangential (normal-stripped) Laplacian over the captured set
    gpu::Buffer          limb_drag_ubo;        // 48-byte {delta,radius,tip,turn} block
    gpu::Buffer          limb_relax_ubo;       // 16-byte {vertex_count,lambda,round_off} block
    gpu::Buffer limb_pos_scratch_ssbo;    // 3 floats per vertex: read-side snapshot for relax ping-pong (seam-owned, Step 2 cont)
    uint32_t limb_scratch_capacity;

    // Pose brush. The CPU binding (pose_bind) uploads into move_affected_ssbo (ids),
    // move_init_ssbo (positions, compact: 3 per affected, not per vertex) and
    // pose_weights_ssbo (2 vec4 per affected: rig, mirrored rig); apply swings them per dab.
    gpu::ComputePipeline pose_apply_pipeline;
    gpu::Buffer          pose_ubo;               // 336-byte PoseParamsGPU block
    gpu::Buffer          pose_weights_ssbo;      // grow-only
    uint32_t             pose_weights_capacity = 0;

    // Compute normals — ported onto the gpu:: seam (Seam Step 2b). Shared per-stroke
    // recompute: one thread per dirty vertex, area-weighted 1-ring face normals. The
    // dirty-vert id list (dirty_verts_ssbo) stays GL-owned (uploaded raw GL, shared
    // with stroke_smooth); the count rides in a 16-byte Params UBO. has_normals() reports
    // readiness.
    gpu::ComputePipeline compute_normals_pipeline;
    gpu::Buffer          compute_normals_ubo;   // 16-byte {dirty_count} block

    // GPU normals expansion — the one-ring expansion ahead of compute_normals, done
    // where the dirty list and the adjacency already live instead of round-tripping
    // through the CPU (see normals_expand.wgsl). Each geo dab expands its own arena
    // region into norm_list, deduped across the frame by a per-vertex stamp; post_frame
    // then runs compute_normals once over norm_list with an indirect dispatch. Off with
    // CHISEL_GPU_NORMALS=0, which falls back to the CPU expansion for an A/B.
    gpu::ComputePipeline normals_expand_pipeline;
    gpu::Buffer          normals_expand_ubo;     // 16-byte {stamp, vc, use_mirror, out_cap}
    gpu::Buffer          norm_src_region_ubo;    // {base, cap} of the list being expanded
    gpu::Buffer          norm_list_region_ubo;   // {0, cap} of norm_list, for dirty_args
    gpu::Buffer          norm_mark_ssbo;         // uint per vertex
    gpu::Buffer          norm_list_ssbo;         // {count, ids[]}
    gpu::Buffer          norm_args_ssbo;         // uint3, Storage | Indirect
    uint32_t             norm_capacity = 0;      // verts norm_mark/norm_list are sized for
    uint32_t             norm_stamp    = 1;      // never 0: a zeroed mark means "unclaimed"
    uint32_t             norm_expands  = 0;      // expansions queued since the last flush
    uint32_t             norm_vc       = 0;      // vertex count the queued ids belong to
    // Pinned normals list: a brush whose moving set is fixed for the stroke (Move) expands
    // it once and then HOLDS the list every frame, so flush_gpu_normals recomputes the
    // same ids without re-expanding. A flush with no hold since the previous one drops the
    // pin and resets the list as usual, so the pin can't outlive the stroke that set it.
    bool                 norm_pinned   = false;  // the list holds a kept set (norm_pin_key's)
    bool                 norm_pin_held = false;  // held since the last flush
    uint32_t             norm_pin_key  = 0;
    bool normals_list_pinned(uint32_t key) const { return norm_pinned && norm_pin_key == key; }
    void hold_normals_list(uint32_t key) { norm_pinned = true; norm_pin_held = true; norm_pin_key = key; }
    void reset_normals_list();   // drop whatever the list holds (a pinned set included)
    bool                 gpu_normals_on = false;

    // GPU touched list — the stroke's deduped touched-vertex set, built on the GPU
    // from each geo dab's arena region (touched_fold.wgsl) instead of reading every
    // region back. Layout [overflow flag, count, ids...]: a {count, ids[]} list at
    // base 1. Pen-up reads only the two header words; the ids go straight into the
    // undo ring. Off with CHISEL_GPU_TOUCHED=0, which keeps the per-dab reads.
    gpu::ComputePipeline touched_fold_pipeline;
    gpu::Buffer          touched_fold_ubo;       // 16-byte {stamp, vc, use_mirror, _}
    gpu::Buffer          touched_region_ubo;     // {base, cap} of the source list
    gpu::Buffer          touched_args_ssbo;      // uint3, Storage | Indirect
    gpu::Buffer          touched_mark_ssbo;      // uint per vertex (stroke stamp)
    gpu::Buffer          touched_list_ssbo;      // [flag, count, ids...]
    uint32_t             touched_capacity = 0;   // verts the stroke list is sized for
    uint32_t             touched_stamp    = 1;   // never 0: a zeroed mark means "unclaimed"
    uint32_t             touched_vc       = 0;   // vertex count of the current stroke list
    bool                 gpu_touched_on   = false;

    // GPU-resident undo (Phase 2b): pen-up multires diff — ported onto the gpu::
    // seam (Seam Step 2b). Reprojects the world-space stroke delta (live VBO -
    // pen-down snapshot) into the active level's tangent frames and accumulates
    // onto the resident disp layer — the GPU twin of the CPU readback loop in
    // brush.cpp finalize(). Base-level strokes write the live position straight
    // into the base buffer; optionally captures (old,new) into the undo ring.
    // has_multires_diff() reports readiness.
    gpu::ComputePipeline multires_diff_pipeline;
    gpu::Buffer          multires_diff_ubo;   // 16-byte {count,writes_to_base,ring_base,ring_on} block

    // GPU-resident undo (Phase 2c): undo/redo apply — on the gpu:: seam. Scatters a
    // per-vert (target,source) disp pair from the stage buffer (or the undo ring in
    // ring mode) into the resident disp layer and reprojects the (target - source)
    // delta through the tangent frames into the working VBO — the GPU twin of the
    // CPU revert loop in undo.cpp apply() (same-level STROKE). Base-level strokes
    // write the absolute target straight into the base buffer and the VBO. Caller
    // follows with compute_normals. has_multires_apply() reports readiness.
    gpu::ComputePipeline multires_apply_pipeline;
    gpu::Buffer          multires_apply_ubo;  // 32-byte {count,targets_base,ring_mode,ring_base,forward} block
    gpu::Buffer multires_stage_ssbo;     // float6 * V scratch (target+source), grow-only — seam-owned (Step 3b)
    uint32_t multires_stage_capacity;
    // Tiny dummy storage buffer bound into idle read_write slots (disp/base) of the
    // diff/apply bind groups. WebGPU forbids binding the writable pos VBO as a filler
    // (writable+read alias in one compute pass → dropped submit); this distinct buffer
    // is never read/written by the shader for the idle mode, so a small size is fine.
    gpu::Buffer multires_filler_ssbo;

    // GPU level-switch cascade (subdiv-switch-perf #4): replay the warmed topology
    // cache on the GPU — relocate + midpoint + disp-apply per pass, normals at the
    // top, one readback of the final level. Per-level static tables (indices, CSR,
    // stencil mid) live in VRAM keyed by the stack's lock_stamp (valid for the whole
    // locked lifetime, evicted on stamp change — relock, entity switch, load).
    // disp/frames/base upload fresh each replay: CPU stays the storage authority,
    // so projection/undo/load need no GPU-side invalidation hooks. has_cascade()
    // reports readiness. All in compute_cascade.cpp.
    gpu::ComputePipeline cascade_relocate_pipeline;
    gpu::ComputePipeline cascade_midpoint_pipeline;
    gpu::ComputePipeline cascade_disp_pipeline;
    gpu::ComputePipeline cascade_normals_pipeline;
    gpu::ComputePipeline cascade_frames_pipeline;   // stale-frames rebuild (sculpt below)
    gpu::Buffer cascade_relocate_ubo;   // 16-byte {vcount}
    gpu::Buffer cascade_midpoint_ubo;   // 16-byte {edge_count, vcoarse}
    gpu::Buffer cascade_disp_ubo;       // 16-byte {vcount}
    gpu::Buffer cascade_normals_ubo;    // 16-byte {vcount}
    gpu::Buffer cascade_frames_ubo;     // 16-byte {vcount}
    struct CascadeLevelGPU {
        gpu::Buffer indices;            // uint3 per tri
        gpu::Buffer adj_offset;         // CSR offsets (V+1)
        gpu::Buffer adj_list;           // CSR tri list
        gpu::Buffer mid;                // uint4 per midpoint ((level below) -> this); empty for [0]
        uint32_t vcount = 0;
    };
    uint64_t cascade_stamp = 0;                    // lock_stamp the tables belong to
    std::vector<CascadeLevelGPU> cascade_levels;   // [0] = base, [k+1] = topo_cache[k]
    gpu::Buffer cascade_pos_a, cascade_pos_b;      // interleaved float3 ping-pong (V_top)
    gpu::Buffer cascade_norm_ssbo;                 // interleaved float3 result normals
    uint32_t    cascade_pos_capacity = 0;          // verts the ping-pong/normals hold
    gpu::Buffer cascade_disp_ssbo;                 // per-pass layer upload scratch (float3 * V)
    gpu::Buffer cascade_frames_ssbo;               // per-pass layer upload scratch (float9 * V)
    uint32_t    cascade_layer_capacity = 0;
    std::vector<float> cascade_stage;              // interleave/deinterleave CPU staging

    // Post-replay VRAM handoff (residency dedupe): after a successful
    // gpu_cascade_replay the target level's surface (cascade_out_pos, interleaved
    // float3), normals (cascade_norm_ssbo), disp/frames layer scratch, and the
    // level tables all still hold exactly the data the switch is about to
    // re-upload from CPU — consumers copy GPU→GPU instead. Valid only between the
    // replay and the residency refresh that ends the same switch; the refresh
    // consumes it (main.cpp clears the flag), and any CPU-path cascade clears it
    // too, so a stale scratch can never be copied into a later rebind.
    bool         cascade_out_valid  = false;
    int          cascade_out_passes = 0;        // pass count == target - base_level
    uint32_t     cascade_out_vcount = 0;        // V_top the scratch holds
    gpu::Buffer* cascade_out_pos    = nullptr;  // final ping-pong side (a or b)

    // GPU-resident undo ring (blood-moon 3b-ii). PERSISTENT history of per-vert
    // (old,new) STROKE deltas — float6 per recorded vert — so pen-up can capture
    // undo data on the GPU without a CPU readback. Bump-allocated, grow-only
    // (copy-preserving resize) up to undo_ring_cap_bytes (set from
    // UndoStack::max_bytes / --toaster). Wrap + FIFO eviction land in 3b-iv when a
    // consumer exists to validate against; 3b-ii is append/read/reset + selftest,
    // no stroke-path consumer. Distinct from multires_stage_ssbo (transient scratch).
    gpu::Buffer undo_ring_ssbo;  // persistent float6-per-vert history buffer — seam-owned (Step 3b)
    size_t undo_ring_cap_bytes;  // hard ceiling (from UndoStack::max_bytes)
    size_t undo_ring_bytes;      // currently allocated buffer size
    size_t undo_ring_head;       // next free byte offset (bump allocator)

    // Adjacency CSR SSBOs (uploaded once at mesh init) — seam-owned gpu::Buffers (Step 2 cont)
    gpu::Buffer adjacency_offset_ssbo;
    gpu::Buffer adjacency_list_ssbo;
    uint32_t adjacency_vertex_count;

    // Mirror map SSBO (uploaded once at mesh init, maps vertex -> twin vertex)
    gpu::Buffer mirror_map_ssbo;
    uint32_t mirror_map_vertex_count;

    // Mask SSBO: alias (non-owning copy) of renderer.vbo_mask, so the apply shaders
    // can scale per-vertex displacement by (1 - mask[v]). The CPU mask brush keeps
    // mesh.mask authoritative and uploads via vbo_mask, so this GPU view stays in sync.
    // Refreshed by Scene::bind_active_ after every upload_mesh — a WebGPU grow makes a
    // new handle, so the old set-once alias is no longer valid (Step 3a). NOT owned
    // here (renderer owns it); never released through ComputeState.
    gpu::Buffer mask_ssbo;

    // Color SSBO: alias (non-owning copy) of renderer.vbo_color so the paint shader
    // writes packed RGBA8 directly into the display VBO. Same refresh contract as
    // mask_ssbo; not owned here.
    gpu::Buffer color_ssbo;

    // Display colour SSBO: alias (non-owning) of renderer.vbo_color once paint layers
    // are wired. Until then it stays empty and color_ssbo is still the display VBO —
    // the composite refuses to run while the two are the same buffer.
    gpu::Buffer color_display_ssbo;

    // Density SSBO: alias (non-owning copy) of renderer.vbo_density. Same refresh
    // contract as mask_ssbo; not owned here.
    gpu::Buffer density_ssbo;

    // Dirty vertex list SSBO (uploaded per dispatch, used by compute_normals) — seam-owned (Step 2 cont)
    gpu::Buffer dirty_verts_ssbo;
    uint32_t dirty_verts_capacity;

    // Per-dab dirty-list ARENA. Was one [count, v0, v1, ...] buffer sized to
    // vertex_count and rewritten from index 0 by every dab, which forced each dab's
    // readback to be sized to the WHOLE capacity rather than to what the dab actually
    // touched — ~10 MB per dab at 5M tris, and since dab rate rises with cursor speed
    // the waste scaled with stroke speed.
    //
    // Now a ring arena: each dab gets its own region [base, base + 1 + cap), so its
    // ids survive until its read lands and the read is sized to `cap`. Word 0 of a
    // region is its atomic counter; ids follow. Regions retire FIFO as reads land.
    //
    // `cap` is a PERFORMANCE knob, not a safety one. Undersizing it is detected (the
    // counter deliberately runs past cap) and recovered from (the stroke snapshots
    // every vertex), so being wrong costs time and never loses a vertex.
    // One-thread kernel that turns a dab's GPU-side dirty count into an indirect
    // dispatch triple, so list-consuming kernels stop dispatching over the whole mesh.
    // The count only exists on the GPU during a stroke — reading it back to size a
    // dispatch would reintroduce exactly the stall the arena removed.
    gpu::ComputePipeline dirty_args_pipeline;
    gpu::Buffer          dispatch_args_ssbo;   // uint3, Storage | Indirect

    // ---- brush dispatch culling ----
    // Vertices bucket into runs of kVertexBlock (one workgroup's worth) with a world
    // AABB each. A dab selects the blocks its spheres reach and the brush kernels
    // dispatch one workgroup per selected block instead of one per block of the whole
    // mesh.
    //
    // Boxes are rebuilt on the GPU once per FRAME, never on the CPU: the CPU's copy of
    // positions is pen-down-stale by design, and a box built from stale positions is
    // too SMALL — the one error that silently drops vertices out of a dab.
    //
    // Selection is sticky for a FRAME, not a stroke. Within a frame the only vertices
    // that have moved are ones an earlier dab displaced, whose blocks are already
    // listed, so the union stays both correct and tight. Letting it persist for a whole
    // stroke is what made an earlier attempt's culling decay toward the whole mesh.
    gpu::ComputePipeline block_boxes_pipeline;
    gpu::ComputePipeline block_select_pipeline;
    gpu::ComputePipeline block_args_pipeline;
    gpu::ComputePipeline accum_clear_blocks_pipeline;
    gpu::Buffer block_boxes_ssbo;    // 6 floats per block
    gpu::Buffer block_list_ssbo;     // [count, b0, b1, ...]
    gpu::Buffer block_sticky_ssbo;   // 1 uint per block
    gpu::Buffer block_args_ssbo;     // uint3, Storage | Indirect
    gpu::Buffer block_ubo;           // BlockSelectParamsGPU / BlockBoxParamsGPU
    uint32_t block_count = 0;        // blocks covering the current vertex count
    uint32_t block_capacity = 0;     // blocks the buffers are sized for
    bool     block_cull_on = false;  // CHISEL_BLOCK_CULL=0 disables; on by default
    uint32_t dirty_block_mode = 0;   // mirrored into DirtyRegionGPU::block_mode
    uint32_t dirty_region_base = 0;  // last set_dirty_region, so set_block_mode can
    uint32_t dirty_region_cap = 0;   // rewrite the UBO without losing base/cap
    // Block mode is per-DAB state, and dispatching a kernel over a selection that
    // belongs to a different dab sculpts the wrong vertices silently. Both bugs this
    // work shipped before were invariants that were argued instead of checked, so
    // this one is checked: set_dirty_region bumps the serial once per dab, a
    // selection stamps the serial it was made for, and a block dispatch refuses to
    // run unless the two match.
    uint32_t dab_serial = 0;
    uint32_t block_sel_serial = ~0u;
    // Boxes describe a specific vertex numbering at a specific moment. A subdiv switch
    // renames every vertex and an undo moves them, so a selection made against boxes
    // that predate either is wrong — and a *stale* box is too small, which drops
    // vertices out of a dab silently. Reallocation is worse still: fresh buffers hold
    // garbage, and a garbage list count dispatches over garbage block indices, which
    // writes to arbitrary vertices. So freshness is recorded and checked, never assumed.
    uint32_t blocks_built_vc = 0;    // vertex count the current boxes were built for
    bool     blocks_fresh = false;   // boxes built this frame and buffers initialised

    gpu::Buffer dirty_region_ubo;    // DirtyRegionGPU at BIND_DIRTY_REGION
    gpu::Buffer smooth_dirty_ssbo;   // the arena
    uint32_t smooth_dirty_capacity;  // max ids one region could ever need (= vertex_count)
    uint32_t dirty_arena_words;      // total words in the arena
    uint32_t dirty_arena_head;       // bump cursor (next free word)
    uint32_t dirty_arena_tail;       // oldest live region's first word
    uint32_t dirty_arena_live;       // words currently reserved by in-flight dabs

    // Remesh GPU passes — ported onto the gpu:: seam (Seam Step 2b). One-shot /
    // user-paced ops (not strokes), so CPU readback is allowed. The remesh-specific
    // SSBOs below stay GL-owned (wrapped in views at dispatch; uploads/copies/readback
    // stay raw GL). Each kernel's loose uniforms → a std140 Params UBO at binding 63.
    // has_remesh_smooth() reports the smooth kernel's availability (gates the CPU path).
    gpu::ComputePipeline remesh_select_stretched_pipeline;
    gpu::ComputePipeline remesh_select_unmasked_pipeline;
    gpu::ComputePipeline remesh_grow_selection_pipeline;
    gpu::ComputePipeline remesh_mirror_selection_pipeline;
    gpu::ComputePipeline remesh_find_pinned_pipeline;
    gpu::ComputePipeline remesh_smooth_weights_pipeline;
    gpu::ComputePipeline remesh_seam_snap_pipeline;
    gpu::ComputePipeline remesh_seam_weld_pipeline;
    gpu::ComputePipeline remesh_smooth_pipeline;
    gpu::Buffer remesh_select_stretched_ubo;   // 16-byte {target_len, tri_count}
    gpu::Buffer remesh_select_unmasked_ubo;    // 16-byte {tri_count, mask_size}
    gpu::Buffer remesh_grow_selection_ubo;     // 16-byte {tri_count}
    gpu::Buffer remesh_mirror_selection_ubo;   // 16-byte {tri_count, vertex_count}
    gpu::Buffer remesh_find_pinned_ubo;        // 16-byte {vertex_count, seam_tol}
    gpu::Buffer remesh_smooth_weights_ubo;     // 16-byte {vertex_count, support_rings}
    gpu::Buffer remesh_seam_snap_ubo;          // 16-byte {vertex_count, mask_size, seam_tol, snap_tol}
    gpu::Buffer remesh_seam_weld_ubo;          // 16-byte {vertex_count, mask_size, weld_tol}
    gpu::Buffer remesh_smooth_ubo;             // 16-byte {lambda, seam_tol, vertex_count}

    gpu::Buffer remesh_core_sel_ssbo;    // uint[T] — core (pre-grow) tri selection
    gpu::Buffer remesh_trisel_pong_ssbo; // uint[T] — input snapshot for grow/mirror
    gpu::Buffer seam_weld_map_ssbo;      // uint[V] — merge target per vert (v or lower match)

    // Remesh seam-owned scratch SSBOs (uploads/copies/readback stay raw GL via .handle):
    gpu::Buffer remesh_ping_ssbo;       // float[V*3] SOA — positions input
    gpu::Buffer remesh_pong_ssbo;       // float[V*3] SOA — positions output
    gpu::Buffer remesh_norm_ssbo;       // float[V*3] SOA — normals
    gpu::Buffer remesh_weights_ssbo;    // float[V]   — smooth weights (1.0 if non-mask)
    gpu::Buffer remesh_pinned_ssbo;     // uint[V]    — 0/1 pinned flags
    gpu::Buffer remesh_trisel_ssbo;     // uint[T]    — 0/1 tri selected flags
    gpu::Buffer remesh_indices_ssbo;    // uint[T*3]  — triangle indices snapshot
    // remesh_smooth is the one kernel that needs all of adjacency + its own scratch
    // at once (9 storage buffers — one over the 8/stage web baseline). This is a
    // CSR-concatenated copy of adjacency_offset_ssbo+adjacency_list_ssbo (offsets
    // first, list appended at element vertex_count+1) rebuilt each dispatch, so the
    // two shared adjacency buffers collapse into a single binding just for that
    // kernel — see dispatch_remesh_smooth.
    gpu::Buffer remesh_adj_csr_ssbo;
    uint32_t remesh_vert_capacity;
    uint32_t remesh_tri_capacity;

    // Readback scratch buffer (persistent to avoid per-dab allocation)
    std::vector<float> readback_buf;

    ComputeState();

    // Probe GL extensions after GLAD loads. Returns true if compute is usable.
    bool init();

    // Brush alpha (stamp) plumbing — see the alpha_* members above.
    // init_alpha: allocate the always-bound 1x1 dummy SSBO + the per-dab params UBO.
    bool init_alpha();
    // upload_alpha: replace the bitmap. w==0 || h==0 || data==nullptr => alpha off
    // (reverts to a 1x1 dummy; set_alpha_frame will still report enabled=false).
    void upload_alpha(const float* data, uint32_t w, uint32_t h);
    // upload_decal: the decal's colours, the same w*h as the alpha just uploaded.
    // nullptr => none (decal_loaded false; the paint brush uses its own colour).
    void upload_decal(const uint32_t* rgba, uint32_t w, uint32_t h);
    // set_alpha_frame: write the per-dab stamp frame UBO. `enabled` gates sampling in
    // the kernel (round brush when false). tangent/bitangent span the stamp plane;
    // inv_diameter maps a vertex's plane offset to [0,1] uv (0.5 / world_radius).
    void set_alpha_frame(const float tangent[3], const float bitangent[3],
                         float inv_diameter, bool enabled);
    bool has_alpha() const { return alpha_tex_ssbo.handle && alpha_params_ubo.handle; }

    // Compile a compute shader source into a linked program. Returns 0 on failure.
    GLuint compile_program(const char* src) const;

    // Allocate/resize the accumulation buffer for the given vertex count.
    void ensure_accum_buffer(uint32_t vertex_count);
    // Free the per-vertex stroke and cascade scratch that is more than twice what
    // `vertex_count` (the largest mesh in the scene, at its current level) needs. They
    // only ever grow, so after a trip up to a big level they stayed that size, and the
    // second trip up ran out of graphics memory. Each is recreated at its next use.
    void trim_scratch(uint32_t vertex_count);
    // Drop the GPU cascade's per-level tables and scratch (about 2 GB after a fast
    // rebuild of L7). Called when a switch is too big for the GPU rebuild, so the CPU
    // replay of that level isn't sharing the card with tables nobody will use.
    void release_cascade_buffers();

    // Clear the accumulation buffer to zero. Call before each dab.
    void clear_accum_buffer();

    // Compile the draw-brush accumulation compute shader. Called once at init.
    bool init_draw_accum();

    // Compile the draw-brush apply compute shader. Called once at init.
    bool init_draw_apply();

    // Compile the draw-brush mirror apply compute shader. Called once at init.
    bool init_draw_mirror_apply();

    // Snapshot the current per-vertex normals from norm_vbo into stroke_norm_ssbo.
    // Call once at the start of a draw/crease/pinch stroke. The working buffer holds
    // only the active entity at offset 0, so this copies [0, vertex_count) straight
    // across. dispatch_draw_accum reads normals[v*3].
    void snapshot_stroke_normals(const gpu::Buffer& norm_vbo, uint32_t vertex_count);

    // Dispatch the draw accumulate shader once over all vertices.
    // Reads positions from pos_vbo and normals from stroke_norm_ssbo (must be
    // populated by snapshot_stroke_normals before calling). Caller must clear
    // accum buffer beforehand. Issues memory barrier.
    void dispatch_draw_accum(const DrawAccumParams& params, const gpu::Buffer& pos_vbo);

    // Read back accum buffer into readback_buf (sized vertex_count * 4).
    void readback_accum(uint32_t vertex_count);

    // Upload finalized displacement data (after target-height + Laplacian) to accum SSBO.
    // Packs disp_x/y/z/weight into the 4-uint-per-vertex layout expected by the apply shader.
    void upload_accum(const float* disp_x, const float* disp_y, const float* disp_z,
                      const float* disp_weight, uint32_t vertex_count);

    // Dispatch the apply shader: normalizes accum (xyz/w) and adds to position SSBO.
    // pos_vbo is bound as SSBO at BIND_POSITIONS. If accum_override != 0, that
    // buffer is used as the accum source instead of accum_ssbo (used by the draw
    // brush to read from accum_sym_ssbo after symmetrize).
    void dispatch_draw_apply(const gpu::Buffer& pos_vbo, uint32_t vertex_count,
                              const gpu::Buffer& accum_override = {});

    // Compile the draw-brush symmetrize-accum compute shader. Called once at init.
    bool init_draw_accum_symmetrize();

    // Dispatch symmetrize: reads accum_ssbo + mirror_map_ssbo, writes
    // accum_sym_ssbo. Caller must have populated accum via dispatch_draw_accum
    // and issued a SHADER_STORAGE_BARRIER first.
    void dispatch_draw_accum_symmetrize(uint32_t vertex_count);

    // Upload mirror map to GPU. Call at mesh init and after remesh.
    void upload_mirror_map(const std::vector<uint32_t>& map);

    // Dispatch mirror apply shader: writes negated-X displacements to mirror twin vertices.
    // Only called when mirror_x is active and mirror_map is uploaded.
    void dispatch_draw_mirror_apply(const gpu::Buffer& pos_vbo, uint32_t vertex_count);

    // Compile and dispatch the smooth brush compute shaders.
    bool init_smooth();
    void dispatch_smooth(const SmoothAccumParams& params,
                         const gpu::Buffer& pos_vbo, const gpu::Buffer& index_ebo);

    // Ensure the smooth compact dirty list SSBO is large enough for max_verts IDs.
    // ring_words_hint asks for a bigger arena (brush.cpp sizes it from measured dab
    // demand); it is honoured only while no region is live, and capped by the device.
    void ensure_smooth_dirty_buffer(uint32_t max_verts, uint64_t ring_words_hint = 0);

    // Async twins of the count+list readbacks (dirty list / move-affected list):
    // kick right after the dab's dispatches, take on a later frame once the ticket
    // is ready — no in-frame GPU sync. One ticket copies the count word plus the
    // ids; take() trims to the count. `words` echoes the copied u32 count (capacity
    // can change between kick and take across topology edits).
    gpu::ReadTicket kick_count_list_read(const gpu::Buffer& buf, uint32_t capacity,
                                         uint32_t& words, uint32_t word_offset = 0);
    // out_total, when given, receives the region's counter — how many ids the dab
    // TRIED to append. total > out.size() means the region overflowed and the surplus
    // ids were never written anywhere, so the caller must fall back to a whole-mesh
    // snapshot for that stroke rather than silently continue.
    bool take_count_list_read(gpu::ReadTicket t, uint32_t words,
                              std::vector<uint32_t>& out, uint32_t* out_total = nullptr);
    gpu::ReadTicket kick_dirty_read(uint32_t base, uint32_t cap, uint32_t& words);

    bool init_dirty_args();
    bool has_dirty_args() const { return dirty_args_pipeline.handle != 0
                                      && dispatch_args_ssbo.handle != 0; }
    bool init_block_cull();
    bool has_block_cull() const { return block_cull_on && block_boxes_pipeline.handle != 0
                                      && block_select_pipeline.handle != 0
                                      && block_args_pipeline.handle != 0; }
    void ensure_block_buffers(uint32_t vertex_count);
    // Rebuild every block's AABB from GPU positions. Once per frame, before its dabs.
    void dispatch_block_boxes(const gpu::Buffer& pos_vbo, uint32_t vertex_count);
    // Drop the frame's selection (sticky flags + list count).
    void begin_block_frame();
    // Add the blocks these spheres reach. radius_b <= 0 disables the second lobe.
    void dispatch_block_select(float ax, float ay, float az, float ra,
                               float bx, float by, float bz, float rb);
    // Turn block indexing on/off for the kernels that read BIND_BLOCK_LIST. ONLY a
    // path that has actually run a selection for THIS dab may turn it on — draw_apply
    // is shared with crease and pinch, and dispatching them over someone else's list
    // silently sculpts the wrong vertices.
    void set_block_mode(bool on);
    // Select this dab's blocks from a two-lobe brush footprint and switch the dab into
    // block mode. Every culled brush entry point calls this before its own kernels;
    // it is a no-op when culling is off, so callers need no branch.
    void select_dab_blocks(const float anchor_a[3], const float anchor_b[3],
                           float radius, bool use_b, uint32_t vertex_count);
    // Dispatch over the culled block list when THIS dab has a selection, else over the
    // whole mesh. The serial check inside is what stops a kernel running on a
    // selection that belongs to some other dab.
    void dispatch_blocks_or_full(gpu::ComputeBatch& b, gpu::ComputePipeline& pipe,
                                 gpu::BindGroup& grp, uint32_t vertex_count);
    // Zero accum for the active blocks only. Valid because apply reads back exactly
    // the blocks accum wrote, so stale accum elsewhere is never observed.
    void clear_accum_blocks(uint32_t vertex_count);

    // Upload the region the next dab's kernels must append into, and zero its counter.
    // Call once per dab BEFORE its dispatches; every dirty-writing kernel reads it at
    // BIND_DIRTY_REGION.
    void set_dirty_region(uint32_t base, uint32_t cap);

    // ---- dirty arena ----
    // Reserve a region for one dab. False = no room right now; the caller must drain
    // an in-flight read and retry rather than proceed without a region.
    bool dirty_arena_alloc(uint32_t cap, uint32_t& base_out, uint32_t& footprint_out);
    // Retire the oldest live region. FIFO only — the drain loop lands dabs in order.
    void dirty_arena_retire(uint32_t footprint);
    // Give back the region just allocated, for a dab that bailed before kicking a read.
    // Rolls the bump cursor back; must NOT go through retire(), which frees the far end.
    void dirty_arena_unalloc(uint32_t footprint);
    // Drop every reservation (stroke begin/end, topology change).
    void dirty_arena_reset();
    // Usable ring size. Word 0 of the arena is a permanent bit bucket (see
    // ensure_smooth_dirty_buffer), so the ring is one word shorter than the buffer.
    uint32_t dirty_arena_ring_words() const;
    // Largest cap a single region can hold given the arena size.
    uint32_t dirty_arena_max_cap() const;
    // Largest cap dirty_arena_alloc would grant RIGHT NOW, given what is live.
    uint32_t dirty_arena_max_free_cap() const;
    gpu::ReadTicket kick_move_affected_read(uint32_t& words);  // move_affected_ssbo
    std::vector<uint32_t> count_list_scratch;                  // take() staging (persistent)

    // Scan accum buffer for vertices where w > 0 (touched by the brush).
    // Returns the count; fills out with vertex IDs (not positions).
    uint32_t readback_accum_dirty(uint32_t vertex_count, std::vector<uint32_t>& out);

    // Mirror smoothed primary-side positions onto twins (reflect x).
    // Gated on accum weight > 0 AND vert sharing anchor's x sign, so straddle
    // triangles near the seam don't overwrite anchor-side twins from the
    // opposite side.
    void dispatch_smooth_mirror_apply(const gpu::Buffer& pos_vbo, uint32_t vertex_count, float anchor_x);

    // Compile the stroke autosmooth shader. Called once at init.
    bool init_stroke_smooth();

    // Dispatch a single Laplacian smoothing pass over the given vertex IDs.
    // Reads positions in-place from pos_vbo; mask gates per-vertex.
    void dispatch_stroke_smooth_apply(const uint32_t* vert_ids, uint32_t count,
                                      float strength,
                                      const gpu::Buffer& pos_vbo, const gpu::Buffer& index_ebo);

    // Pen-up fold guard (fold_guard.wgsl): over the stroke's touched verts, unfold the
    // fans that folded over themselves before the diff stores them in the levels.
    // init once; begin marks the stroke's verts (ids already in dirty_verts_ssbo); pass 0
    // lists the folded ones and their rings, each later pass relaxes that list and counts
    // what was still folded into its slot (fold_list_ssbo, from word 1).
    static constexpr int kFoldGuardPasses = 1 + 16;   // per pen-up: the look, then the relax passes; one counter each
    bool init_fold_guard();
    bool has_fold_guard() const { return fold_guard_pipeline.handle != 0; }
    bool begin_fold_guard(uint32_t count, uint32_t vertex_count,
                          const gpu::Buffer& pos_vbo, const gpu::Buffer& index_ebo);
    void dispatch_fold_guard(uint32_t count, uint32_t vertex_count, int pass, float strength,
                             const gpu::Buffer& pos_vbo, const gpu::Buffer& index_ebo);

    // Compile the mirror constraint-projection shader. Called once at init.
    bool init_mirror_project();
    bool has_mirror_project() const { return mirror_project_pipeline.handle != 0; }

    // Project X-mirror symmetry over a touched-vertex list. Header variant reads
    // a {count, ids[]} buffer (per-dab smooth_dirty_ssbo / move_affected_ssbo);
    // the ids variant reads `id_count` plain ids already resident in
    // dirty_verts_ssbo (pen-up stroke_smooth path).
    void dispatch_mirror_project_header(const gpu::Buffer& pos_vbo, uint32_t vertex_count,
                                        const gpu::Buffer& list_buf);
    void dispatch_mirror_project_ids(const gpu::Buffer& pos_vbo, uint32_t vertex_count,
                                     uint32_t id_count);

    // Compile the crease brush accumulate compute shader. Called once at init.
    bool init_crease();

    // Dispatch the crease accumulate shader over all vertices.
    // Reads frozen normals from stroke_norm_ssbo (must be populated by snapshot_stroke_normals).
    void dispatch_crease_accum(const CreaseAccumParams& params, const gpu::Buffer& pos_vbo);

    // Compile the pinch brush accumulate compute shader. Called once at init.
    bool init_pinch();

    // Dispatch the pinch accumulate shader over all vertices.
    // Reads frozen normals from stroke_norm_ssbo (must be populated by snapshot_stroke_normals).
    void dispatch_pinch_accum(const PinchAccumParams& params, const gpu::Buffer& pos_vbo);

    // Compile the mask brush compute shader. Called once at init.
    bool init_mask();
    bool init_density();
    bool init_color();

    // Is the mask kernel compiled and ready? (replaces the old `mask_paint_program`
    // truthiness check now that the program lives behind the gpu:: seam.)
    bool has_mask() const { return mask_pipeline.handle != 0; }
    bool has_mask_smooth() const { return mask_smooth_pipeline.handle != 0; }
    bool has_density_kernels() const { return density_pipeline.handle != 0; }
    bool has_density_smooth() const { return density_smooth_pipeline.handle != 0; }

    // Draw-brush readiness (replaces draw_*_program truthiness checks). has_draw()
    // gates the whole draw path; has_draw_symmetrize() gates the mirror-symmetry pass.
    bool has_draw() const { return draw_accum_pipeline.handle != 0; }
    bool has_draw_symmetrize() const { return draw_symmetrize_pipeline.handle != 0; }

    // Crease / pinch readiness (replaces crease_accum_program / pinch_accum_program checks).
    bool has_crease() const { return crease_accum_pipeline.handle != 0; }
    bool has_pinch() const { return pinch_accum_pipeline.handle != 0; }

    // Move/grab readiness (replaces move_*_program truthiness checks). Gates the
    // whole grab path; limb reuses the capture/weight-smooth pieces.
    bool has_move() const { return move_capture_pipeline.handle != 0; }

    // Limb (snakehook) readiness (replaces limb_*_program truthiness checks). Needs
    // both its own kernels plus the move capture pieces it rides on (has_move()).
    bool has_limb() const { return limb_drag_pipeline.handle != 0 && limb_relax_pipeline.handle != 0; }
    bool has_pose() const { return pose_apply_pipeline.handle != 0; }

    // Smooth readiness (replaces smooth_accum_program truthiness checks).
    bool has_smooth() const { return smooth_accum_pipeline.handle != 0; }

    // Paint readiness (replaces color_paint_program / color_smooth_program checks).
    bool has_color() const { return color_paint_pipeline.handle != 0; }
    bool has_color_smooth() const { return color_smooth_pipeline.handle != 0; }
    bool has_color_composite() const { return color_composite_pipeline.handle != 0; }

    // Compute-normals readiness (replaces compute_normals_program truthiness checks).
    bool has_normals() const { return compute_normals_pipeline.handle != 0; }
    bool has_gpu_normals() const { return gpu_normals_on && has_normals() && has_dirty_args()
                                          && normals_expand_pipeline.handle != 0; }

    // Remesh tangential-smooth readiness (replaces remesh_smooth_program checks).
    bool has_remesh_smooth() const { return remesh_smooth_pipeline.handle != 0; }

    // Stroke-autosmooth readiness (replaces stroke_smooth_apply_program checks).
    bool has_stroke_smooth() const { return stroke_smooth_apply_pipeline.handle != 0; }

    // Dispatch the mask paint shader: per-vertex distance check, writes mask VBO
    // directly. Uses smooth_dirty_ssbo for the compact dirty list. Caller reads
    // back dirty list via the per-dab arena region (kick_dirty_read).
    void dispatch_mask_paint(const MaskPaintParams& params, const gpu::Buffer& pos_vbo);
    // Mask-smooth: reuses MaskPaintParams (paint_strength = blend amount). Averages
    // neighbour mask values via CSR adjacency; geometry untouched.
    void dispatch_mask_smooth(const MaskPaintParams& params, const gpu::Buffer& pos_vbo, const gpu::Buffer& index_ebo);
    // Density brush: same Params shape as the mask pair (paint_strength sign = raise
    // vs lower). dispatch_density_colormap paints colormap(density) into the display
    // colour VBO (full pass — the density-view refresh, run per dab and on entry).
    void dispatch_density_paint(const MaskPaintParams& params, const gpu::Buffer& pos_vbo);
    void dispatch_density_smooth(const MaskPaintParams& params, const gpu::Buffer& pos_vbo, const gpu::Buffer& index_ebo);
    void dispatch_density_colormap(uint32_t vertex_count);
    void dispatch_color_paint(const ColorPaintParams& params, const gpu::Buffer& pos_vbo);
    // Paint-smooth: reuses ColorPaintParams (paint_strength = blend amount,
    // paint_r/g/b ignored). Averages neighbour colours via CSR adjacency.
    void dispatch_color_smooth(const ColorPaintParams& params, const gpu::Buffer& pos_vbo, const gpu::Buffer& index_ebo);

    // Paint layers. upload_paint_layers() packs every visible non-active layer into the
    // pool and builds the layer table; call it when the stack changes (layer added,
    // removed, reordered, hidden, opacity/mode edited, active switched), not per dab.
    // Returns false if the pool would exceed the device's storage-binding limit.
    // composite_all re-blends every vertex; composite_dirty re-blends only the current
    // dab's dirty list (indirect, sized on the GPU — no readback).
    bool upload_paint_layers(const PaintLayerStack& stack, uint32_t vertex_count);
    void dispatch_color_composite_all(uint32_t vertex_count);
    void dispatch_color_composite_dirty(uint32_t vertex_count);

    // Compile the three move-brush compute pipelines (capture / weight-smooth /
    // apply) + their Params UBOs, through the gpu:: seam. Called once at init.
    bool init_move();

    // Allocate/resize move stroke buffers (weights, init pos, affected list).
    void ensure_move_buffers(uint32_t vertex_count);

    // Capture pass: brute-force over vertex_count threads. Gates by world-distance
    // to anchor (and mirror x-sign if mirror_x). Writes weight, init position,
    // appends to affected list. Clears affected count + weights up front.
    void dispatch_move_capture(const MoveCaptureParams& params, const gpu::Buffer& pos_vbo);

    // Smooth weights: ping-pong Laplacian iterations over the affected set.
    void dispatch_move_weight_smooth(uint32_t vertex_count, int iterations, const gpu::Buffer& index_ebo);

    // Apply pass: dispatched over affected list. positions[v] = init[v] + total*w.
    // Sums primary + mirrored brush contributions per vertex (mirror handled in-shader).
    void dispatch_move_apply(const MoveApplyParams& params, const gpu::Buffer& pos_vbo);

    // Readback affected list. Returns count; fills out[].
    uint32_t readback_move_affected(std::vector<uint32_t>& out);

    // Pose brush (compute_pose.cpp). upload_pose_binding writes the pen-down binding
    // (needs ensure_move_buffers first); apply writes positions from it per dab.
    bool init_pose();
    void upload_pose_binding(const uint32_t* ids, const float* init, const float* w, uint32_t n);
    void dispatch_pose_apply(const PoseParamsGPU& params, const gpu::Buffer& pos_vbo,
                             uint32_t vertex_count);

    // Limb (snakehook) brush. Reuses the move capture/weights/affected/mask.
    bool init_limb();
    void ensure_limb_buffers(uint32_t vertex_count);
    // Incremental drag: positions[v] += this-dab world delta * w (mirror summed).
    void dispatch_limb_drag(const LimbDragParams& params, const gpu::Buffer& pos_vbo);
    // Tangential redistribution: N Laplacian iterations over the captured set,
    // normal component stripped so it evens spacing without deflating the form.
    void dispatch_limb_relax(uint32_t vertex_count, int iterations, float lambda,
                             float round_off,
                             const gpu::Buffer& pos_vbo, const gpu::Buffer& norm_vbo, const gpu::Buffer& index_ebo);

    // ---- Listed elements only (compute_lists.cpp) ----------------------------------
    // What a stroke or a local topology edit touched, moved without the rest of the
    // mesh. One upload or one read per call, however scattered the ids are.
    gpu::ComputePipeline list_gather_pipeline, list_scatter_pipeline, adjacency_splice_pipeline;
    gpu::Buffer          list_ubo;               // 16-byte Params, all three kernels
    gpu::Buffer          list_ids_ssbo;          // uint per listed element
    gpu::Buffer          list_packed_ssbo;       // their values in list order / the splice's edit words
    gpu::Buffer          adjacency_spare_offset; // the splice writes here, then swaps with the live pair
    gpu::Buffer          adjacency_spare_list;
    uint32_t             list_scatter_n = 0;
    bool init_lists();
    void release_lists();
    bool has_lists() const { return adjacency_splice_pipeline.handle != 0; }
    void list_upload_ids(const uint32_t* ids, uint32_t n);
    void list_dispatch(gpu::ComputePipeline& pipe, const gpu::Buffer& full, uint32_t stride, uint32_t n,
                       uint32_t base);
    // Worth packing? Past a third of the buffer the ids cost as much as they save.
    static bool list_is_sparse(uint64_t n, uint64_t vertex_count) { return n * 3 <= vertex_count; }
    // Kick a read of src[id] (`stride` 32-bit words each) for n ids; the ticket lands
    // n * stride words in list order. 0 = couldn't, read the buffer whole.
    gpu::ReadTicket gather_async(const gpu::Buffer& src, uint32_t stride, const uint32_t* ids, uint32_t n);
    // The blocking form, several buffers in one round trip: `out` gets all n elements of
    // the first source, then of the second... False = nothing read.
    struct GatherSource { const gpu::Buffer* buf; uint32_t stride; };
    bool gather_read(const GatherSource* srcs, uint32_t src_count, const uint32_t* ids, uint32_t n,
                     uint32_t* out);
    // Write n listed elements: scatter_begin sets the ids (distinct), then one
    // scatter_write per buffer. packed = nullptr sends the last values to another buffer.
    void scatter_begin(const uint32_t* ids, uint32_t n);
    void scatter_write(const gpu::Buffer& dst, uint32_t stride, const void* packed);
    // Mesh::splice_adjacency's edit, made to the GPU's copy. False = not the table the
    // edit was made from (or no kernel): upload the whole one.
    bool splice_adjacency(const AdjacencySplice& s);

    // Compile the compute normals shader. Called once at init.
    bool init_compute_normals();
    bool init_normals_expand();
    // Queue the one-ring of every id in a {count, ids[]} list (header at word `base`,
    // `cap` ids) for this frame's normals. Pair-map twins are expanded too when
    // use_mirror is set and the uploaded map matches vertex_count.
    void expand_normals_from(const gpu::Buffer& list, uint32_t base, uint32_t cap,
                             uint32_t vertex_count, bool use_mirror,
                             const gpu::Buffer& index_ebo);
    // Recompute normals over everything queued since the last flush, then start a new
    // frame. Returns false when nothing was queued.
    bool flush_gpu_normals(uint32_t vertex_count, const gpu::Buffer& pos_vbo,
                           const gpu::Buffer& norm_vbo, const gpu::Buffer& index_ebo);

    // GPU touched list (touched_fold.wgsl). init after init_dirty_args.
    bool init_touched_fold();
    bool has_gpu_touched() const { return gpu_touched_on && has_dirty_args()
                                          && touched_fold_pipeline.handle != 0; }
    // Fold the {count, ids[]} list at word `base` of `src` (cap ids) into the list
    // `dst` = [flag, count, ids...] deduped by `mark`/`stamp`. Pair-map twins are
    // claimed too when use_mirror is set and the uploaded map matches vertex_count.
    void dispatch_touched_fold(const gpu::Buffer& src, uint32_t base, uint32_t cap,
                               const gpu::Buffer& mark, const gpu::Buffer& dst,
                               uint32_t stamp, uint32_t vertex_count, bool use_mirror);
    // Start a new stroke list: size it for vertex_count, zero its header, advance the
    // stamp (clearing the marks only when it wraps).
    void begin_touched_stroke(uint32_t vertex_count);
    // Copy `count` ids of the stroke list into `dst` at byte offset dst_off.
    void copy_touched_ids(const gpu::Buffer& dst, uint64_t dst_off, uint32_t count);
    // The reverse: make the stroke list hold `count` plain ids copied from `src` at
    // byte offset src_off (an undo entry's ids in the ring), as a {count, ids[]} list
    // at base 1. Only between strokes — it overwrites the stroke list.
    void load_touched_ids(const gpu::Buffer& src, uint64_t src_off, uint32_t count,
                          uint32_t vertex_count);
    // Make dirty_verts_ssbo hold at least `count` ids (the pen-up kernels read their
    // list from there; a null `verts` in the dispatches below means "already there").
    void ensure_dirty_verts(uint32_t count);

    // Compile the pen-up multires diff shader. Called once at init.
    bool init_multires_diff();
    bool has_multires_diff() const { return multires_diff_pipeline.handle != 0; }

    // Dispatch the multires diff over the stroke's touched verts (`verts`/`count`).
    // disp/frames/snap_pos/base are the MultiresGPU SSBOs for the active level;
    // pos_vbo is the live working VBO at pen-up. When writes_to_base, the live
    // position is written to base_ssbo; otherwise the world delta is reprojected
    // into the frames and accumulated onto disp_ssbo (which holds the pen-down
    // disp). Issues a buffer-update barrier so a debug readback sees the result.
    // `ring_ssbo`/`ring_base_floats`: when ring_ssbo != 0, the shader also writes
    // (old,new) deltas for each touched vert into the undo ring at ring_base_floats
    // + di*6 (3b-iii capture). Pass ring_ssbo=0 to skip (compute/ring unavailable).
    void dispatch_multires_diff(const gpu::Buffer& pos_vbo, const gpu::Buffer& disp_ssbo,
                                const gpu::Buffer& frames_ssbo, const gpu::Buffer& snap_pos_ssbo,
                                const gpu::Buffer& base_ssbo,
                                const uint32_t* verts, uint32_t count,
                                bool writes_to_base,
                                bool ring_ssbo, uint32_t ring_base_floats,
                                const gpu::Buffer* ring_override = nullptr);

    // Compile the undo/redo multires apply shader. Called once at init.
    bool init_multires_apply();
    bool has_multires_apply() const { return multires_apply_pipeline.handle != 0; }

    // Dispatch the multires apply over `verts`/`count`. `stage` is count*6 floats
    // (target xyz, source xyz per vert). For a disp-level revert it scatters target
    // into disp_ssbo and adds frame*(target-source) to pos_vbo; for a base revert
    // it writes the absolute target into base_ssbo and pos_vbo. Caller must run
    // compute_normals afterward. Issues a buffer-update barrier for a debug readback.
    // `ring_ssbo`/`ring_base_floats`/`forward` (3b-iv): when ring_ssbo != 0 the (old,
    // new) pair is read from the persistent undo ring at ring_base_floats + di*6
    // instead of from `stage` (which may be null), with target=new on redo (forward),
    // target=old on undo. Pass ring_ssbo=0 to use the CPU stage.
    void dispatch_multires_apply(const gpu::Buffer& pos_vbo, const gpu::Buffer& disp_ssbo,
                                 const gpu::Buffer& frames_ssbo, const gpu::Buffer& base_ssbo,
                                 const uint32_t* verts,
                                 const float* stage, uint32_t count, bool targets_base,
                                 bool ring_ssbo = false, uint32_t ring_base_floats = 0,
                                 bool forward = false);

    // ---- GPU level-switch cascade (compute_cascade.cpp) -----------------------
    // Compile the four cascade replay pipelines. Called once at init.
    bool init_cascade();
    bool has_cascade() const { return cascade_relocate_pipeline.handle != 0; }
    // Replay `passes` warmed subdivision passes of `stack` on the GPU and fill
    // out.pos_* / out.norm_* (SOA, resized here) with the final level's surface.
    // Preconditions (caller checks): topo_cache[0..passes-1].ready, closed mesh
    // (no boundary stencil tables), disp[i]/frames[i] present and sized for every
    // pass. Uploads static per-level tables on first use per lock_stamp; assigns
    // stack.lock_stamp if unset. Returns false with `out` untouched when
    // unsupported or over device buffer limits — caller falls back to the CPU
    // replay. Blocking readback at the end (legal: level switch is a one-shot).
    bool gpu_cascade_replay(MultiresStack& stack, Mesh& out, int passes);
    void cleanup_cascade();   // release cascade pipelines/tables (called by cleanup())
    // Residency dedupe: refill adjacency_offset/list_ssbo by GPU→GPU copy from the
    // VRAM-cached level tables of the just-replayed level, instead of a CPU
    // upload_adjacency. Only fires when cascade_out_valid and the byte sizes match
    // the caller's CSR exactly; returns false otherwise (caller falls back).
    bool cascade_adjacency_copy(uint32_t offset_count, uint32_t list_count);

    // ---- GPU-resident undo ring (blood-moon 3b-ii) ----------------------------
    // Set the ring's hard ceiling. Call once at startup from UndoStack::ring_max_bytes.
    void undo_ring_set_budget(size_t cap_bytes);
    // Drop all history (keep the buffer). Call on project load / undo clear.
    void undo_ring_reset();
    // Append float_count floats to the ring (reserve + upload). Returns the BYTE
    // offset of the appended span, or SIZE_MAX if the span is larger than the whole
    // ring. Wraps circularly at the cap (3b-iv part 2).
    size_t undo_ring_append(const float* data, size_t float_count);
    // Reserve float_count floats WITHOUT uploading (a compute shader fills them).
    // Grows copy-preserving toward the cap, then wraps circularly. Returns the
    // FLOAT offset of the reserved span, or SIZE_MAX if it can't fit even an empty
    // ring. Used by the pen-up diff shader (3b-iii) to write (old,new) deltas; the
    // consumer must invalidate overlapped entries (UndoStack::ring_evict_overlap).
    size_t undo_ring_reserve(size_t float_count);
    // Read float_count floats back from byte_offset into out (spill / validation).
    void undo_ring_read(size_t byte_offset, size_t float_count, float* out);
    // CHISEL_DEBUG_MULTIRES round-trip self-test (append → read → compare). No-op
    // in release. Prints [undo-ring][debug].
    void undo_ring_selftest();

    // Upload adjacency CSR to GPU. Call at mesh init and after remesh.
    void upload_adjacency(const uint32_t* offsets, uint32_t offset_count,
                          const uint32_t* list, uint32_t list_count);

    // Dispatch compute normals for a set of affected vertices.
    // Reads positions from pos_vbo, writes normals to norm_vbo.
    void dispatch_compute_normals(const uint32_t* dirty_verts, uint32_t dirty_count,
                                  const gpu::Buffer& pos_vbo, const gpu::Buffer& norm_vbo, const gpu::Buffer& index_ebo);

    // Compile remesh GPU shaders. Called once at init.
    bool init_remesh_select();
    bool init_remesh_grow_selection();
    bool init_remesh_mirror_selection();
    bool init_remesh_find_pinned();
    bool init_remesh_smooth_weights();
    bool init_remesh_smooth();
    bool init_remesh_seam_snap_weld();

    // Grow remesh SSBOs to fit the given mesh dimensions if needed.
    void ensure_remesh_smooth_buffers(uint32_t vertex_count, uint32_t tri_count);

    // GPU per-tri stretched-triangle classification.
    // Uploads positions + indices and writes remesh_trisel_ssbo on GPU.
    // No readback — caller pulls the result via readback_trisel after the full
    // select → grow → mirror chain so tri_sel stays GPU-resident.
    void dispatch_select_stretched(
        uint32_t vertex_count,
        uint32_t tri_count,
        const uint32_t* mesh_indices,
        const float* pos_x, const float* pos_y, const float* pos_z,
        float target_len);

    // GPU per-tri unmasked-triangle classification.
    // mask may be null (empty mesh.mask → all unmasked). Writes remesh_trisel_ssbo;
    // no readback (see dispatch_select_stretched).
    void dispatch_select_unmasked(
        uint32_t vertex_count,
        uint32_t tri_count,
        const uint32_t* mesh_indices,
        const float* mask,
        uint32_t mask_size);

    // GPU per-tri ring-grow on remesh_trisel_ssbo (in place). N rings of
    // BFS-by-shared-vertex via the already-uploaded adjacency SSBOs.
    void dispatch_grow_selection(uint32_t vertex_count,
                                 uint32_t tri_count,
                                 int rings);

    // GPU per-tri mirror-spread on remesh_trisel_ssbo (in place). For each
    // selected tri, ORs its 1 into every tri adjacent to the mirror of any of
    // its vertices. Uses the already-uploaded mirror_map_ssbo.
    void dispatch_mirror_selection(uint32_t vertex_count, uint32_t tri_count);

    // Snapshot remesh_trisel_ssbo into remesh_core_sel_ssbo (GPU-side copy).
    // Mask path uses this to preserve the pre-grow selection for smooth_weights.
    void snapshot_core_sel(uint32_t tri_count);

    // Readback remesh_trisel_ssbo into a CPU vector (resized to tri_count).
    void readback_trisel(uint32_t tri_count, std::vector<uint32_t>& out);

    // GPU per-vertex smooth weight computation.
    // Reads pinned + full_sel + core_sel from already-uploaded remesh SSBOs.
    // Writes weights to remesh_weights_ssbo — no CPU readback; smooth reads it directly.
    void dispatch_compute_smooth_weights(
        uint32_t vertex_count,
        uint32_t tri_count,
        int support_rings);

    // GPU boundary-vertex detection for remesh.
    // Uploads positions; tri_sel is assumed already in remesh_trisel_ssbo.
    // Seam snap (pos_x = 0) must be applied CPU-side after readback using the returned pinned flags.
    void dispatch_find_pinned(
        uint32_t vertex_count,
        uint32_t tri_count,
        const float* pos_x, const float* pos_y, const float* pos_z,
        float seam_tol,
        std::vector<uint32_t>& out_pinned);

    // GPU tangential smooth for remesh. Reads pos/norm from CPU arrays, dispatches,
    // readbacks into out_pos_x/y/z. Caller must upload_adjacency first; tri_sel is
    // assumed already in remesh_trisel_ssbo (set by prior select/grow/mirror).
    // weights may be empty (non-mask path) — shader uses 1.0 for all verts in that case.
    void dispatch_remesh_smooth(
        uint32_t vertex_count,
        uint32_t tri_count,
        const uint32_t* mesh_indices,
        const float* pos_x, const float* pos_y, const float* pos_z,
        const float* norm_x, const float* norm_y, const float* norm_z,
        const std::vector<float>& weights,
        const std::vector<uint32_t>& pinned,
        float lambda,
        float seam_tol,
        float* out_pos_x, float* out_pos_y, float* out_pos_z,
        bool weights_on_gpu = false);  // skip weights upload when GPU already computed them

    // GPU seam snap + weld for post-remesh mirror. Snaps verts near x=0 (within
    // snap_tol) using topological detection (neighbors on both sides), then welds
    // spatially-close verts at x=0 within weld_tol. Writes snapped positions back
    // to pos_x and fills out_merge_map (same-index = no merge, lower index = merge target).
    // Requires adjacency already uploaded.
    void dispatch_seam_snap_weld(
        uint32_t vertex_count,
        float* pos_x, const float* pos_y, const float* pos_z,
        const float* mask, uint32_t mask_size,
        float seam_tol, float snap_tol, float weld_tol,
        std::vector<uint32_t>& out_merge_map);

    void cleanup();
};
