#pragma once
#include "mesh.h"
#include "renderer.h"
#include "camera.h"
#include "input.h"
#include "undo.h"
#include "multires_stack.h"
#include "compute.h"
#include "pose.h"
#include "clip.h"
#include <vector>
#include <cmath>
#include <algorithm>

struct MeshEntity;
class Scene;
struct MultiresGPU;

enum class StrokePhase { NONE, BEGIN, ACTIVE, END };

struct BrushRegion {
    int x, y, w, h;
    bool valid() const { return w > 0 && h > 0; }
};

struct DabContext {
    Renderer&         renderer;
    const Camera&     cam;
    ComputeState&     compute;
    Mesh&             mesh;
    MultiresStack&    multires;
    const InputState& input;
    int               win_w, win_h;
    uint32_t          vertex_count;  // active entity vertex count (working buffer at offset 0)
    float             eff_brush_size; // input.brush_size * pen-pressure size multiplier (px)
    // GEOMETRIC mirror for this dab: apply the dab a second time at the anchor
    // reflected in world x=0. Every brush kernel carries that second lobe already
    // (anchor_b / view_b / anchor_normal_b, gated by use_b; move and limb do it with
    // a two-component weight instead). It reads no topology at all, so it needs no
    // guard and no pair map — a reflected point is a reflected point on any mesh.
    // This is just input.mirror_x.
    bool              mirror_x;

    // TOPOLOGICAL mirror for this dab: the pair-map passes that force the two sides
    // to stay byte-identical on top of the geometric dab — draw_accum_symmetrize,
    // mirror_project, smooth_mirror_apply, and the undo-snap twin push. True only in
    // topological mode AND when Mesh::mirror_world_symmetric() still holds, because
    // two of those passes write absolute positions derived from the world plane and
    // would TEAR a mesh whose tessellation is not actually symmetric.
    //
    // mirror_pairs implies mirror_x; never the reverse.
    bool              mirror_pairs;
};

BrushRegion compute_brush_region(float dab_x, float dab_y,
                                  float brush_size, float screen_slack,
                                  int win_w, int win_h);

int populate_disp_from_readback(const float* readback_buf,
                                 uint32_t vertex_count,
                                 std::vector<float>& disp_x,
                                 std::vector<float>& disp_y,
                                 std::vector<float>& disp_z,
                                 std::vector<float>& disp_weight);

struct MoveState {
    std::vector<uint32_t> affected_list;
    std::vector<float>    weights;
    std::vector<bool>     affected_flag;
    std::vector<float>    init_x, init_y, init_z;
    float total_dx, total_dy, total_dz;
    Vec3  limb_dir;       // limb: the pull's direction, smoothed over a little travel
    Vec3  limb_facing;    // limb: which way the tip faces; starts as the surface normal
    float limb_path;      // limb: how far the hand has pulled so far, in brush radii
    bool  captured;

    // In-flight async readback of the GPU capture's affected list. The apply
    // dispatches don't need the CPU list (weights live GPU-side), so dabs keep
    // landing while this is pending; the snap/normals bookkeeping starts once it
    // lands (a frame or two).
    gpu::ReadTicket capture_tk;
    uint32_t        capture_words;
    bool            capture_booked;   // first landed-dab bookkeeping done

    MoveState();
    void reset(uint32_t vert_count);
    void clear();
};

struct MaskState {
    std::vector<float>    delta;
    std::vector<float>    snap;
    std::vector<bool>     snap_flag;
    std::vector<uint32_t> snap_list;

    void reset();
    void clear();
};

// Paint snapshot: packed RGBA8 pre-stroke color per first-touched vertex, so the
// pen-up readback knows which verts to pull and undo can diff old vs new.
struct ColorState {
    std::vector<uint32_t> snap;        // pre-stroke packed color, indexed by vert
    std::vector<bool>     snap_flag;
    std::vector<uint32_t> snap_list;   // first-touch order

    void reset();
    void clear();
};

struct BrushStroke {
    // Screen-space brush region (bounding box around brush circle)
    int region_x, region_y, region_w, region_h;

    // RETAINED: Mask brush CPU cache (delete when Mask gets GPU shader)
    std::vector<uint32_t> cached_triid;  // screen_w * screen_h
    std::vector<float> cached_bary;      // screen_w * screen_h * 2
    int cached_w, cached_h;

    int screen_w, screen_h;  // screen dimensions, set at begin()

    // Per-frame anchor: 3D surface point at the cursor pixel, set at the start of each
    // apply_* call. Used by walk_brush_region to gate pixels by world-space proximity,
    // so the brush footprint is a surface patch near the cursor rather than a
    // screen-space wedge through the mesh (prevents ear-tip stroke hitting the skull).
    Vec3 anchor_pos;
    float anchor_world_radius;
    bool anchor_valid;
    // |view . surface normal| at the anchor. 1 = facing the viewer, 0 = edge-on.
    // Set by set_anchor; drives the sub-pixel depth guard, screen_slack, and how far
    // the push direction leans on the area normal instead of the point normal.
    float anchor_cos_tilt;

    // Previous dab's anchor, for the crease stroke axis. The crease pinch must pull
    // across the stroke, not toward the dab centre, or a stroke drags topology along
    // its own path. Invalid on the first dab of a stroke (no direction yet).
    Vec3 crease_prev_anchor;
    bool crease_prev_valid;
    // Smoothed crease squeeze axis. The raw difference of two consecutive anchors is
    // a poor direction estimate — successive dabs sit ~0.25 R apart, so a few percent
    // of R in anchor noise swings it by tens of degrees, and the kernel squeezes
    // ACROSS this axis, so a flailing axis is a wandering ridge. An EMA over the
    // stroke keeps the direction while dropping the per-dab noise.
    Vec3 crease_axis;
    bool crease_axis_valid;
    // How far the recent dabs agree with that axis, 0..1 (smoothed cos^2 between each
    // step and the axis). Scales the pinch pull: a scribble's turnarounds step sideways
    // to the axis, and pulling at full strength there yanked the same verts in a fresh
    // direction on every pass until they piled to one side and the normals broke.
    float crease_axis_conf;
    // The last few anchors with their distance along the stroke, for the axis chord
    // (see the crease dab). Fixed ring, no allocation in the stroke loop.
    static constexpr int kCreaseHist = 16;
    Vec3 crease_hist_p[kCreaseHist];
    float crease_hist_s[kCreaseHist];
    int crease_hist_n;      // filled entries, <= kCreaseHist
    int crease_hist_head;   // index of the newest
    float crease_path_s;    // stroke length so far, world units
    // Stamp rake: smoothed in-plane angle that turns the alpha stamp to follow the
    // stroke direction (Clay only for now). Travel between dab anchors, projected
    // into the stamp plane, gives a target angle; the current angle eases a quarter
    // of the way there per dab (shortest arc) so curves steer the square instead of
    // snapping it. Invalid until the first dab with real movement — the stamp sits
    // screen-upright, then snaps straight to the first direction. See set_alpha_dab.
    Vec3  stamp_prev_anchor;
    bool  stamp_prev_valid;
    float stamp_rake_angle;
    bool  stamp_rake_valid;
    // Extra in-plane spin for the next dab's stamp, radians (Stipple's random rotation).
    // The dab loop sets it before each Stipple dab and zeroes it after; every other
    // brush leaves it at 0, so set_alpha_dab adds nothing for them.
    float stamp_spin = 0.0f;
    // Stipple's jitter source (xorshift32). Reseeded every pen-down so two taps in the
    // same spot don't print the same pattern; never 0.
    uint32_t stipple_rng = 0x9E3779B9u;
    // Two colours: stamps alternate main / second off this counter, so a stroke splits
    // exactly 50-50 (the copies land at random spots, so it still reads as a mix).
    // Starts on a random side each pen-down.
    uint32_t stipple_stamp_n = 0;
    float stipple_rand();   // uniform [0, 1)
    float cyl_axis_x, cyl_axis_y, cyl_axis_z;
    // The real area normal: normals averaged over a disc around the cursor, not the
    // single texel under it. cyl_axis snaps to whichever facet the cursor pixel lands
    // on, which is what makes Clay fold a crease where two differently-directioned
    // strokes cross — the plane tilts to one of them instead of levelling across both.
    // Kept separate rather than replacing cyl_axis so Draw/Crease/Pinch and the alpha
    // stamp orientation stay exactly as tuned; only Clay reads it for now.
    float area_normal_x, area_normal_y, area_normal_z;
    // Disc-averaged surface point over the same area sample (pen-down plane cache,
    // so the current stroke's own deposit is invisible to it). Clay anchors its
    // deposition plane's HEIGHT here instead of the single texel under the cursor —
    // that texel jumps by a full layer when the cursor crosses an earlier stroke,
    // which is what stepped crossings instead of blending them. Valid only when
    // set_anchor ran with want_area_depth.
    Vec3 area_plane_point;
    bool area_plane_valid;
    // Inflate's form (set_anchor with want_form): centre of a sphere fitted to the
    // pen-down surface under the whole dab. form_sign +1 = convex (centre inside),
    // -1 = concave, 0 = no fit (inflate falls back to each vert's own normal). In between
    // = the sphere's share, less the more the form turns under the brush.
    Vec3  form_center;
    float form_sign = 0.0f;
    float screen_slack;  // screen bbox expansion for grazing angles (1.0 facing, up to 3.0 at silhouette)

    // Accumulated displacement per vertex (sparse: only affected verts)
    std::vector<float> disp_x, disp_y, disp_z;
    std::vector<float> disp_weight;  // total weight accumulated per vertex

    // Persistent scratch buffers (avoid per-frame allocation)
    std::vector<uint32_t> dirty_verts;
    std::vector<uint32_t> gpu_dirty;

    // In-flight per-dab dirty-list readbacks. Each dab kicks one ticket right after
    // its dispatches; drain_dab_readbacks (from post_frame, and finalize before the
    // pen-up commit) consumes them in FIFO order a frame or two later and runs the
    // snap/normals bookkeeping that used to happen synchronously per dab. The CPU
    // mesh stays pen-down-stale for the whole stroke, so the delayed snapshot
    // captures the same pre-stroke values it always did.
    enum : uint8_t { DAB_GEO = 0, DAB_MASK = 1, DAB_COLOR = 2, DAB_DENSITY = 3 };
    struct PendingDab {
        gpu::ReadTicket tk = 0;
        uint32_t words = 0;
        float anchor_x = 0.0f;   // this dab's anchor (mirror-side snap filter)
        uint8_t kind = DAB_GEO;
        uint32_t cap = 0;        // ids its arena region can hold
        uint32_t footprint = 0;  // words it reserved (including any wrap padding)
        // The vertex count this dab was ISSUED against. A dirty list is a list of
        // indices, and indices only mean something relative to a numbering: an undo
        // across a level switch renumbers every vertex, so ids that land afterwards
        // describe a mesh that no longer exists. Applying them anyway puts arbitrary
        // vertices in arbitrary directions — the spikes of 2026-09-17. Stamped here
        // so drain can refuse them instead of trusting that it never happens.
        uint32_t vc = 0;
    };
    std::vector<PendingDab> pending_dabs;

    // --- per-dab dirty region (see the arena in ComputeState) ---------------
    // begin_dab() reserves one before the dab's kernels run; kick_dab_readback()
    // then reads back that region at its own size instead of the whole mesh's.
    uint32_t dab_base = 0, dab_cap = 0, dab_footprint = 0;
    bool     dab_region_valid = false;

    // Sliding window of landed dab counts; the next region is sized from the largest
    // of them. It survives across strokes because brush size rarely changes between
    // them, and recalibrating per stroke made every stroke pay full-size reads while
    // the window filled.
    static constexpr uint32_t kCountWindow = 32;
    static constexpr uint32_t kCapSlack    = 4;    // region = kCapSlack x recent max
    static constexpr uint32_t kDabsInFlight = 4;   // arena sized to hold at least this many
    uint32_t peak_in_flight = 0;       // deepest read queue seen; survives strokes
    uint32_t recent_counts[kCountWindow] = {};
    uint32_t recent_n = 0, recent_head = 0;
    uint32_t recent_vc = 0;              // window belongs to this topology only
    float    recent_radius = 0.0f;       // ...and to this world brush radius

    // A dab overflowed its region: the surplus ids were never written, so they cannot
    // be recovered and this stroke must snapshot every vertex to keep undo exact.
    // Slow, loud, and should be rare — see drain_dab_readbacks.
    bool dirty_overflowed = false;
    bool blocks_need_rebuild = true;   // rebuild block AABBs on this frame's first dab
    bool snapped_whole_mesh = false;   // the fallback above already ran this stroke

    // GPU touched list (CHISEL_GPU_TOUCHED, decided at pen-down): geometry dabs fold
    // their region into ComputeState's stroke list instead of reading it back, so no
    // geometry id crosses to the CPU during the stroke or at pen-up. snap_list and
    // the per-vertex snap arrays stay EMPTY on this path; pen-up reads only the list's
    // two header words. Mask/colour/density dabs keep the per-dab reads.
    bool gpu_touched  = false;   // this stroke uses the GPU list
    bool touched_any  = false;   // at least one geometry region was folded
    bool touched_lost = false;   // a geometry dab got no region: its ids are unknown

    void begin_dab(DabContext& ctx, uint8_t kind = DAB_GEO);
    void kick_dab_readback(DabContext& ctx, uint8_t kind);
    void composite_after_color_dab(DabContext& ctx, uint32_t vc);
    void drain_dab_readbacks(DabContext& ctx);
    bool dab_readbacks_pending() const { return !pending_dabs.empty() || move.capture_tk != 0; }


    // Last successfully anchored brush position — persists across strokes for F-focus
    Vec3 last_stroke_pos;
    bool last_stroke_valid;

    // Dab spacing: only apply when cursor has moved far enough since last dab
    float last_dab_x, last_dab_y;

    // Pointer-path walk (main.cpp dab loop): where this frame's path starts — the
    // previous frame's last position — and the arc length travelled since the last dab.
    float walk_x = 0.0f, walk_y = 0.0f, walk_carry = 0.0f;

    // Move and Mask sub-structs
    MoveState move;
    MaskState mask;
    ColorState color;
    MaskState density;   // density-field stroke state — same scalar shape as mask

    // Pose brush: the lever at pen-down (each dab swings it from there), the binding
    // pose_bind made and the params (each dab only rewrites the four lanes' rotation).
    // Everything is filled at pen-down, so no dab allocates.
    struct PoseGrab {
        bool on = false;                    // a swing is running (set by its first dab)
        Vec3 start;                         // the lever at pen-down
        PoseBinding bind;
        PoseParamsGPU params = {};
    } pose;

    // RETAINED: Adjacency flood for Move capture + Mask (delete when both get GPU shaders)

    // Undo snapshot: records each vertex's pre-stroke position on its first touch
    std::vector<bool> snap_flag;
    std::vector<uint32_t> snap_list;
    std::vector<float> snap_x, snap_y, snap_z;

    // Stroke-level metadata: captured at begin(), fixed for the entire stroke
    int  stroke_level;
    int  stroke_disp_index;     // -1 if writing to base, else level - base_level - 1
    bool stroke_writes_to_base;
    int  stroke_sign;           // +1 or -1: locked from first displacement, prevents sign flips at silhouette edges
    size_t stroke_ring_base = SIZE_MAX;  // float offset of this stroke's undo-ring span (3b-iv); SIZE_MAX if not captured

    // Compute shader state (nullptr = CPU-only fallback)
    ComputeState* compute;

    // Set true when GPU normals path was used (CPU mesh.norm deferred to pen-up)
    bool gpu_normals_deferred;

    // Set true when GPU smooth wrote positions to VBO but mesh.pos_* / multires.base
    // / cpu_pos have NOT been synced yet.  Readback deferred to finalize (pen-up).
    bool gpu_positions_deferred;

    // Set true when GPU mask shader wrote to vbo_mask directly. mesh.mask is stale
    // until finalize reads back the changed values for undo commit.
    bool gpu_mask_deferred;

    // Set true when GPU paint shader wrote to vbo_color directly. mesh.color is
    // stale until finalize reads back the changed values (display VAO + undo).
    bool gpu_color_deferred;

    // Set true when the GPU density brush wrote to vbo_density directly. mesh.density
    // is stale until finalize reads back the changed values for undo commit.
    bool gpu_density_deferred;

    StrokePhase phase = StrokePhase::NONE;
    bool needs_mesh_update = false;
    uint32_t vertex_count;
    uint32_t stroke_entity_id = 0;       // entity active at pen-down; stamped onto undo entries

    bool is_active() const { return phase == StrokePhase::BEGIN || phase == StrokePhase::ACTIVE; }

    BrushStroke();

    // Begin a new stroke: capture screen buffers and stroke-level metadata.
    // The active entity lives in the renderer's working buffers at offset 0, so
    // the brush dispatches over [0, vert_count). entity_id is the active entity
    // at pen-down; stamped onto undo entries. screen_buffers_fresh = the idle path
    // already rendered the screen buffers for this camera/mesh (the usual case) —
    // begin() then reuses them and the renderer's landed plane cache instead of
    // re-rendering, which would re-kick the async plane reads and cost the first
    // dab(s) on webgpu.
    void begin(Renderer& renderer, const Camera& cam,
               float screen_x, float screen_y, float brush_radius,
               int screen_w, int screen_h, uint32_t vert_count,
               const MultiresStack& multires, BrushType brush_type,
               uint32_t entity_id, MultiresGPU& mgpu,
               bool screen_buffers_fresh);

    // GPU dispatch methods (absorb code from main.cpp)
    void apply_smooth(DabContext& ctx, float dab_x, float dab_y,
                      float strength, float hardness);

    void apply_crease(DabContext& ctx, float dab_x, float dab_y,
                      float strength, float hardness, bool subtract);

    void apply_pinch(DabContext& ctx, float dab_x, float dab_y,
                     float strength, float hardness, bool subtract = false);

    // inflate=false: push the dab along the cursor's surface normal (Draw).
    // inflate=true:  push each vert along its own normal (Inflate) — reuses the
    // entire draw accum/symmetrize/apply/mirror/mask/undo pipeline.
    // clay=true:     displace to a plane offset above the anchor rather than by a
    // fixed amount, so material builds in layers instead of amplifying what's there.
    void apply_draw(DabContext& ctx, float dab_x, float dab_y,
                    float strength, float hardness, bool subtract,
                    bool inflate = false, bool clay = false);

    // Stipple: one dab of the stroke, laid as Draw stamps with the alpha allowed. Each
    // stamp gets its own random spin, size and depth (StippleSettings' jitters); with
    // scatter on the dab becomes `copies` smaller stamps dart-thrown over the brush
    // disc instead of one at the cursor. Every stamp is a full apply_draw dab, so the
    // mirror lobe, masking, undo and the dirty-list path are Draw's, unchanged. Runs
    // post_dab per stamp itself — the caller must not post_dab it again.
    // `ink` picks what each stamp lays: Draw (sculpt), or paint mode's colour or
    // density kernel. The paint inks write their own VBO and get no post_dab, like Paint.
    enum class StippleInk { Sculpt, Colour, Density };
    void apply_stipple(DabContext& ctx, float dab_x, float dab_y,
                       float strength, float hardness, bool subtract,
                       const StippleSettings& st, StippleInk ink = StippleInk::Sculpt);

    void apply_move_gpu(DabContext& ctx, float cursor_dx, float cursor_dy,
                        float strength, float hardness);

    // Limb (snakehook): sticky-capture grab (move) + incremental drag + per-dab
    // tangential redistribution. hardness controls capture falloff; strength
    // scales the drag (and the relax amount rides along).
    void apply_limb_gpu(DabContext& ctx, float cursor_dx, float cursor_dy,
                        float strength, float hardness);

    // Pose: the lever follows the cursor 1:1 in the plane through it and everything
    // past the anchor swings with it (hinge.lever moves live, so it draws where the
    // hand is). Move's capture-once spine: the affected set is fixed at pen-down.
    // hardness = how soft the bend is across the anchor, strength = the falloff inside
    // the hinge's grip (pose_bind). ready = the weights on show
    // (main.cpp's preview), taken as they are; null binds here.
    void apply_pose_gpu(DabContext& ctx, float cursor_dx, float cursor_dy,
                        float hardness, float strength, PoseHinge& hinge,
                        const PoseBinding* ready);

    // Clip curve: the stroke's one and only dab. Works out on the CPU where every
    // vertex on the shaded side lands (clip_bind; main.cpp materialised mesh.pos for
    // it) and writes them through the pose kernel with no bones, which puts each one
    // straight at its uploaded position. Returns how many vertices moved.
    uint32_t apply_clip_gpu(DabContext& ctx, const ClipPath& path, bool flip);

    // Post-dispatch methods
    void post_dab(DabContext& ctx);
    void post_frame(DabContext& ctx);

    // Mask brush: paints/erases mask with accumulation blending
    void apply_mask(Renderer& renderer, const Camera& cam, const Mesh& mesh,
                    float screen_x, float screen_y,
                    float brush_radius, float strength, float hardness,
                    bool invert, bool mirror_x,
                    int screen_w, int screen_h);

    // GPU mask brush: compute shader writes directly to mask VBO.
    void apply_mask_gpu(DabContext& ctx, float dab_x, float dab_y,
                        float strength, float hardness, bool invert);

    // GPU mask-smooth: the smooth gesture (shift / double-shift) while the mask
    // brush is active — blends mask values toward their neighbour average
    // instead of smoothing geometry. Shares the mask undo-snap path.
    void apply_mask_smooth_gpu(DabContext& ctx, float dab_x, float dab_y,
                               float strength, float hardness);

    // GPU paint brush: compute shader lerps vertex albedo in the color VBO.
    // erase = paint toward white instead of the brush color.
    // `rgb` overrides the main paint colour for this dab (Stipple's Two colours).
    void apply_color_gpu(DabContext& ctx, float dab_x, float dab_y,
                         float strength, float hardness, bool erase,
                         const float* rgb = nullptr);

    // GPU paint-smooth: the smooth gesture (shift / double-shift) while a paint
    // brush is active — blends vertex colours toward their neighbour average
    // instead of smoothing geometry. Shares the paint undo-snap path.
    void apply_density_gpu(DabContext& ctx, float dab_x, float dab_y,
                           float strength, float hardness, bool invert);

    void apply_density_smooth_gpu(DabContext& ctx, float dab_x, float dab_y,
                                  float strength, float hardness);

    // Paint smooth: two neighbour-average passes per dab (one blended too little).
    // With a stroke direction (flow_sx/sy, screen px, non-zero) it is Blend instead:
    // three passes that take colour only from upstream neighbours, a directional blur.
    void apply_color_smooth_gpu(DabContext& ctx, float dab_x, float dab_y,
                                float strength, float hardness,
                                float flow_sx = 0.0f, float flow_sy = 0.0f);

    // Pen-up reconcile — tick once per frame from main once the stroke ends, until
    // it returns true (the commit completed this call; had_update = geometry was
    // modified). Stage 1 drains in-flight
    // dab readbacks, runs autosmooth + the GPU undo-ring diff, and kicks the pen-up
    // buffer reads; stage 2 lands them, syncs mesh/multires, and commits the undo
    // entry. Multi-frame only when async readbacks are in flight (webgpu); on GL it
    // completes on the first call, like the old synchronous finalize.
    bool finalize(DabContext& ctx, Mesh& mesh, UndoStack& stack,
                  MultiresStack& multires, MultiresGPU& mgpu, Renderer& renderer,
                  BrushType brush_type, bool autosmooth, bool& had_update);

    // Pen-up reconcile state (see finalize).
    enum class FinState : uint8_t { IDLE, DRAIN, COUNT, READS };
    FinState fin_state = FinState::IDLE;
    bool reconciling() const { return fin_state != FinState::IDLE; }
    bool fin_whole_mesh = false;   // the touched list was lost: this stroke's covers every vertex
    bool fin_ring_captured = false;
    BrushType fin_brush_type = BrushType::DRAW;   // captured at the first tick —
    bool      fin_autosmooth = false;             // input can change mid-reconcile
    gpu::ReadTicket fin_pos_tk = 0, fin_mask_tk = 0, fin_color_tk = 0, fin_norm_tk = 0,
                    fin_density_tk = 0,
                    fin_fold_tk = 0;      // fold guard's per-pass counters (ComputeState::fold_count_ssbo)
    // GPU touched list at pen-up: the header read (flag + count) and the count it gave.
    gpu::ReadTicket fin_touched_tk = 0;
    uint32_t        fin_touched_n = 0;
    // Set when the touched list could not go into the ring: the stroke's (id, old,
    // new) came down in chunks and commit_undo builds a CPU entry from these.
    bool                  fin_cpu_entry = false;
    std::vector<uint32_t> fin_cpu_ids;
    std::vector<float>    fin_cpu_pairs;   // 6 floats per id: old xyz, new xyz
    bool fin_mask_packed = false, fin_color_packed = false, fin_density_packed = false;  // ticket holds the snap list's values, not the buffer
    std::vector<float>    fin_pos_buf, fin_mask_buf, fin_norm_buf, fin_density_buf;  // persistent
    std::vector<uint32_t> fin_color_buf;
    std::vector<float>    fin_gpu_diff_chk;   // CHISEL_DEBUG_MULTIRES stage-1 snapshot

    // Clear stroke buffers (called by finalize)
    void end();

    // Commit this stroke's per-vertex deltas as an undo entry, then clear snapshots.
    // Call before end(). No-op if nothing was touched.
    void commit_undo(const Mesh& mesh, UndoStack& stack, const MultiresStack& multires);

    // Commit mask stroke as an undo entry. Call before end().
    void commit_mask_undo(const Mesh& mesh, UndoStack& stack);

    // Commit paint stroke as an undo entry. Call before end().
    void commit_color_undo(const Mesh& mesh, UndoStack& stack);
    void commit_density_undo(const Mesh& mesh, UndoStack& stack);

    // Apply accumulated mask changes to the mesh, return list of dirty vertices
    void apply_mask_changes(Mesh& mesh, std::vector<uint32_t>& dirty_verts_out);

    // RETAINED: only used by apply_mask and apply_move capture pass.
    // TODO: GPU shaders for mask + move capture, then delete.
    // Shared brush region walker. Invokes callback(i0, i1, i2, bu, bv, bw,
    // dist, eff_radius, stride, pixel_idx) for each screen pixel inside the brush
    // that hits a valid triangle. When anchor_valid, dist and eff_radius are
    // world-space (surface footprint is round on the mesh). When anchor is
    // unavailable, falls back to screen-space dist/radius (cursor off-mesh).
    // Also updates region_x/y/w/h as a side effect.
    template<typename Fn>
    void walk_brush_region(const Mesh& mesh, float cx, float cy, float radius,
                           int screen_w, int screen_h, Fn&& callback) {
        float r_screen = anchor_valid ? radius * screen_slack : radius;
        int r = (int)std::ceil(r_screen);
        region_x = std::max(0, (int)cx - r);
        region_y = std::max(0, (int)cy - r);
        int x2 = std::min(screen_w, (int)cx + r + 1);
        int y2 = std::min(screen_h, (int)cy + r + 1);
        region_w = x2 - region_x;
        region_h = y2 - region_y;
        if (region_w <= 0 || region_h <= 0) return;

        int stride = (debug_stride_override >= 1) ? debug_stride_override : 1;

        uint32_t tc  = mesh.tri_count();

        for (int py = 0; py < region_h; py += stride) {
            int cached_row = region_y + py;   // read_*_region rows are top-down (gpu.h)
            for (int px = 0; px < region_w; px += stride) {
                int idx = cached_row * cached_w + (region_x + px);
                uint32_t tri_id = cached_triid[idx];
                // Active entity's tris start at 0 in the working buffer / pick FBO.
                if (tri_id == 0xFFFFFFFF || tri_id >= tc) continue;
                uint32_t local_tid = tri_id;

                float bu = std::max(0.0f, std::min(1.0f, cached_bary[idx*2+0]));
                float bv = std::max(0.0f, std::min(1.0f, cached_bary[idx*2+1]));
                float bw = std::max(0.0f, std::min(1.0f, 1.0f - bu - bv));

                uint32_t i0 = mesh.indices[local_tid*3+0];
                uint32_t i1 = mesh.indices[local_tid*3+1];
                uint32_t i2 = mesh.indices[local_tid*3+2];

                float wx = mesh.pos_x[i0]*bu + mesh.pos_x[i1]*bv + mesh.pos_x[i2]*bw;
                float wy = mesh.pos_y[i0]*bu + mesh.pos_y[i1]*bv + mesh.pos_y[i2]*bw;
                float wz = mesh.pos_z[i0]*bu + mesh.pos_z[i1]*bv + mesh.pos_z[i2]*bw;

                float world_dist;
                float effective_radius;

                if (anchor_valid) {
                    float dwx = wx - anchor_pos.x;
                    float dwy = wy - anchor_pos.y;
                    float dwz = wz - anchor_pos.z;
                    world_dist = std::sqrt(dwx*dwx + dwy*dwy + dwz*dwz);
                    if (world_dist >= anchor_world_radius) continue;
                    effective_radius = anchor_world_radius;
                } else {
                    float pxf = (float)(region_x + px);
                    float pyf = (float)(region_y + py);
                    float ddx = pxf - cx;
                    float ddy = pyf - cy;
                    float screen_dist = std::sqrt(ddx*ddx + ddy*ddy);
                    if (screen_dist >= radius) continue;
                    world_dist = screen_dist;
                    effective_radius = radius;
                }

                callback(i0, i1, i2, bu, bv, bw, world_dist, effective_radius, stride, idx);
            }
        }
    }

    // DEBUG: if >= 1, overrides adaptive stride selection in walk_brush_region.
    // Set to 0 to disable override and use adaptive logic. Cycled by F9.
    static int debug_stride_override;

    // DEBUG: if >= 0, apply_draw logs the normalized deposit for this vertex
    // after each accumulation pass. Set by F10 (picks vertex under cursor). -1 = disabled.
    static int debug_test_vertex;

    // want_area_depth additionally samples the disc-averaged surface point around
    // the cursor (area_plane_point / area_plane_valid) — Clay's deposition-plane
    // origin. Off by default: it costs an extra depth region read per dab on GL.
    void set_anchor(const Mesh& mesh, const Camera& cam,
                    float cursor_x, float cursor_y, float brush_radius,
                    int screen_h, Renderer& renderer, bool want_area_depth = false,
                    bool want_form = false);

    // Build this dab's brush-alpha stamp frame (screen-aligned tangent/bitangent in
    // the surface tangent plane) and push it to the compute state's shared alpha UBO.
    // A no-op-equivalent (enabled=false) is written when no alpha is selected or the
    // calling brush doesn't support alphas (`allow` = false; only draw/mask/paint do),
    // so the round brush is preserved. Call once per dab, after set_anchor().
    void set_alpha_dab(DabContext& ctx, bool allow, bool decal = false);

private:
    float falloff(float dist, float radius, float hardness) const;

    // Push direction for the displacement brushes, blended between the single-texel
    // point normal and the disc-averaged area normal by how much the surface is
    // turned away.
    //
    // Face-on, the point normal is the right answer and averaging only softens the
    // tip (the reason draw/crease were left on it when Clay got the area normal).
    // At a grazing angle it stops being: one texel spans a lot of surface, its normal
    // rattles between neighbouring dabs, and every brush here displaces ALONG this
    // vector — so the direction rattles with it and the stroke waves. The area normal
    // is stable there because it averages the same disc each time.
    //
    // Blend is 0 (pure point) at cos >= 0.70 and 1 (pure area) at cos <= 0.30, so
    // nothing about the face-on feel changes. Writes the normalized result to out[3].
    void blended_push_normal(float out[3]) const;

};
