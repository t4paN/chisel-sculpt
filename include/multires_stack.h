#pragma once

#include <vector>
#include "mesh.h"

// Absolute level, counted from the icosahedron: the startup sphere is L4, so 9 stopped
// it at 5.2M tris while remeshed bases (L0) never met it. The real walls are the
// tri-count guards on a level-up (GPU limits, browser heap, the memory prompt).
constexpr int MULTIRES_MAX_LEVEL = 12;

struct ComputeState;   // optional GPU replay for cascade_to_level

// Per-vertex tangent frame derived from the subdivided-base surface (pre-displacement).
// Stored in local coordinates so that lower-level edits reorient upper-level detail.
struct Frame {
    Vec3 t;  // tangent
    Vec3 b;  // bitangent  (= n cross t)
    Vec3 n;  // normal
};

struct MultiresStack {
    // Base cage: icosphere at the level selected at lock time. Never modified after lock.
    Mesh base;

    // Subdivision level of `base` from a level-0 icosahedron.
    int base_level = 0;

    // Displacement layers above the base.
    // disp[k] holds per-vertex LOCAL-frame deltas for the mesh at (base_level + k + 1).
    std::vector<std::vector<Vec3>> disp;

    // Per-level tangent frame cache. frames[k] corresponds to disp[k].
    // frames[k][v] is the local frame at vertex v on the subdivided-base surface at
    // (base_level + k + 1), pre-displacement. Populated lazily by cascade_to_level.
    // frames[k] is empty when stale; cascade rebuilds on next visit.
    // Invariant: frames.size() == disp.size().
    std::vector<std::vector<Frame>> frames;

    // Topology-derived mirror maps. base_mirror[i] = mirror partner of vertex i in
    // stack.base (self-map on seam or fallback). mirror[k] is the partner map for
    // the mesh at absolute level (base_level + k + 1), parallel to disp[k]/frames[k].
    // Built once at lock and propagated through Loop subdivision in cascade_to_level.
    // Invalidated (cleared) by projection; rebuilt lazily on next cascade.
    std::vector<uint32_t> base_mirror;
    std::vector<std::vector<uint32_t>> mirror;

    // Finest-level paint planes. Canonical Loop numbering nests vertex ids
    // across levels (level-K verts are exactly [0, V_K) at every finer level),
    // so ONE array sized for L_max = base_level + disp.size() carries paint for
    // EVERY level: the working array at level K is the [0, V_K) prefix.
    // Empty = feature unused (no paint / no mask). Written by
    // multires_sync_paint (diff working prefix, re-interpolate descendants of
    // changed verts), read back by cascade_to_level. NOT touched by projection
    // snapshots — paint has its own undo category.
    std::vector<uint32_t> color;
    std::vector<float>    mask;
    std::vector<float>    density;   // remesh-density field; empty = unpainted (0.5 neutral)

    // Per-level topology cache: the parts of the subdivision chain that are a
    // pure function of base topology (positions never enter). topo_cache[k]
    // describes the mesh at absolute level (base_level + k + 1): its indices,
    // CSR adjacency, and the stencil that replays its positions from the level
    // below. Warmed by the first cascade through a level; valid for the whole
    // locked lifetime (base topology never changes after lock); cleared on
    // lock. Once warm, cascade_to_level skips loop_subdivide/build_adjacency.
    struct LevelTopo {
        std::vector<uint32_t> indices;
        std::vector<uint32_t> vt_offset, vt_list;   // CSR adjacency
        SubdivStencil stencil;                      // (level below) -> this level
        uint32_t vcount = 0;
        bool     ready  = false;
        // The live mesh holds this level's indices + CSR, so the cache doesn't keep a
        // second copy (~52 B/vert; 0.8 GB at 30.8M tris, which the 4 GB web heap can't
        // spare). ready stays false; the stencil and vcount are kept. Whoever rebuilds
        // that live mesh hands the arrays back first (multires_reclaim_live_topo) —
        // cascade_to_level does it for `out`. Missed, the entry is just cold: the next
        // cascade or warm_topo re-derives it, slower but correct.
        bool     on_live = false;
    };
    std::vector<LevelTopo> topo_cache;

    // Identity of the warmed topology chain, for the GPU cascade's VRAM table
    // cache (ComputeState::cascade_levels). 0 = unassigned; lazily given a
    // process-unique value on the first GPU replay, reset alongside topo_cache
    // at lock — so a stamp match guarantees the cached tables describe this
    // exact chain.
    uint64_t lock_stamp = 0;

    // midpoint_parents[k]: for each midpoint vertex of the mesh at level
    // (base_level + k + 1), its two parent vertex ids at level (base_level + k)
    // — 2 ids per midpoint, midpoints indexed from V_k. Topology-only, built
    // lazily (captured during cascade, or replayed on demand); cleared on lock.
    std::vector<std::vector<uint32_t>> midpoint_parents;

    // Absolute subdivision level the user is currently editing at.
    int current_level = 0;

    // True once lock has happened and the stack is populated.
    bool locked = false;
};

// with_mirror = false leaves base_mirror empty, the state a remesh or a loaded file
// is in: levels then get their pairs by position when one is next asked for.
void multires_stack_init_from_lock(MultiresStack& stack,
                                   const Mesh& locked_mesh,
                                   int icosphere_level,
                                   bool with_mirror = true);

// After a local topology edit of a mesh with no levels (its base IS the mesh): the base
// follows the edit instead of being copied again. Anything else gets a fresh lock at
// `level`, as before, and edit.ok goes false so the GPU's copy is made again too.
void multires_stack_follow_edit(MultiresStack& stack, const Mesh& mesh, int level, TopoEdit& edit);

void multires_stack_debug_print(const MultiresStack& stack);

// Compute per-vertex local frames from the mesh surface.
// Mesh must have adjacency (vert_tri_offset/list) and normals already computed.
// Tangent = direction to lowest-indexed neighbor, projected onto tangent plane.
void compute_frames(const Mesh& m, std::vector<Frame>& out);

// Fold the working mesh's paint (colour + mask) into the stack's finest-level
// planes. Call BEFORE any cascade that rebuilds the working surface. Diffs the
// working prefix against the stored plane and re-interpolates only the
// descendants of changed verts up to L_max — untouched fine detail survives
// exactly; repainted regions cover smoothly. The working level is derived from
// working.vertex_count() (robust when current_level was already moved). An
// empty working mask clears the mask plane (a cleared mask must not
// resurrect); an empty working colour leaves the colour plane alone.
void multires_sync_paint(MultiresStack& stack, const Mesh& working);
// Vertex count of the finest-level paint planes (what MultiresStack::color is sized to).
uint32_t multires_paint_vcount(const MultiresStack& stack);
// Bring every stored paint layer to the finest level's size, the way the colour plane
// itself is kept there: a layer from a coarser level gets the new verts by midpoint
// interpolation (a subdivide-up happened since), a layer from a finer level keeps its
// prefix (a level was dropped). A size that matches no level is stale and is cleared.
// Cheap when every layer already fits; call it before anything reads the layers.
void multires_fit_paint_layers(MultiresStack& stack, PaintLayerStack& layers);

// Rebuild `out` to the stack's surface at absolute level K.
// Preconditions: stack.locked == true, base_level <= K <= MULTIRES_MAX_LEVEL.
// Runs (K - base_level) Loop passes from stack.base, lazily zero-fills disp[k] and
// frames[k], computes frames on the pre-displacement surface, then applies disp[k]
// in local-frame coordinates. out.color/out.mask are filled from the stack's
// finest-level paint planes ([0, V_K) prefix; extended first if disp grew) —
// cleared when the corresponding plane is empty.
// Rebuilds CSR adjacency on `out`. Mirror map NOT rebuilt — caller must do that.
// `compute` (optional): when the topology cache is warm and the GPU cascade is
// available/eligible, the position replay runs as compute kernels with one
// readback (see compute_cascade.cpp); any ineligibility falls back to the CPU
// fast/slow replay silently. Pass nullptr to force the CPU path (load paths).
// `out_becomes_live`: `out` will be the entity's working mesh, so the top level's
// cached topology is handed to it by move and left on_live (see LevelTopo) instead of
// copied. Pass it only when `out` really becomes the live mesh.
void cascade_to_level(MultiresStack& stack, Mesh& out, int K,
                      ComputeState* compute = nullptr, bool out_becomes_live = false);

// Quad pairing (Mesh::quad_diag) through the levels: base.quad_diag is the source, every
// cascade derives the level's pairing from it (each quad -> exactly 4 quads). `live` is the
// working mesh at stack.current_level: if it carries a pairing the base lacks (paired after
// the lock, or a project file, which saves only the working level's), the base's is derived
// back down from it. True = the base has a pairing now.
bool multires_adopt_quads(MultiresStack& stack, const Mesh& live);

// If `live` is the mesh an on_live cache entry belongs to (same vertex + triangle
// count), move its indices + CSR back into the cache and return true. `live` is left
// without topology: call only right before it is rebuilt.
bool multires_reclaim_live_topo(MultiresStack& stack, Mesh& live);

// Re-encode a v<=3 stack (legacy platform-specific midpoint numbering, see
// mesh.h) into canonical numbering, validating the legacy replay against the
// current-level surface cached in the project file. Returns false when the
// file was saved on a different platform and cannot be decoded here — caller
// keeps the cached surface and flattens the stack.
bool migrate_legacy_numbering(MultiresStack& stack, const Mesh& cached_surface);

// Snapshot of the subset of multires state affected by a projection, used to
// make a single atomic undo entry.
struct MultiresSnapshot {
    bool has_base = false;
    std::vector<float> base_px, base_py, base_pz;

    int disp_start = 0;                             // first absolute disp index covered
    std::vector<std::vector<Vec3>>  disp;
    std::vector<std::vector<Frame>> frames;

    size_t bytes() const;
    bool   empty() const { return !has_base && disp.empty(); }
};

struct ProjectionStats {
    int    target_level    = 0;
    int    L_max           = 0;
    double elapsed_ms      = 0.0;
    bool   did_anything    = false;
    // The projection's whole contract is that cascading back to L_max reproduces the
    // pre-projection surface exactly, and until 2026-09-22 nothing checked that in a
    // normal build. `checked` says whether the comparison actually ran; the error is
    // meaningless when it did not. Enable with CHISEL_PROJECT_CHECK=1 (or a
    // CHISEL_DEBUG_MULTIRES build, which also shrinks the undo ring).
    bool     checked       = false;
    double   max_reconstruction_error = 0.0;
    uint32_t worst_vertex  = 0;
};

// Snapshot the multires storage that project_down_to_level(target_level) would
// overwrite: base (iff target_level == base_level) and disp/frames in
// [k_start .. disp.size()-1] where k_start = max(0, target_level - base_level - 1).
void capture_projection_snapshot(const MultiresStack& stack,
                                 int target_level,
                                 MultiresSnapshot& out);

// Restore a previously captured snapshot back into stack. Caller must cascade
// afterwards to refresh `mesh`.
void restore_projection_snapshot(MultiresStack& stack,
                                 const MultiresSnapshot& snap);

// Discard the finest displacement layer, lowering L_max by one. Destructive: the
// detail that layer carried is gone. Callers should project_down_to_level(L_max-1)
// FIRST so the form bakes into the layer below and only the residual is lost.
// Truncates the paint planes to the new finest vertex count and resets lock_stamp,
// which makes the next GPU cascade evict its per-level VRAM tables (they still
// describe the removed level). Parallel arrays are resized rather than popped —
// frames/mirror/topo_cache grow lazily and can be SHORTER than disp, where a
// pop_back would silently delete the wrong level's entry.
// Returns false (no-op) when unlocked, when there is no layer above the base, or
// when current_level still sits on the layer being removed.
bool multires_drop_top_level(MultiresStack& stack);

// Inverse-Loop projection from L_max down onto target_level. Destructively
// rewrites stack.base (iff target == base_level) or disp[target - base - 1]
// (iff target > base_level), plus disp[...] and frames[...] above, such that
// a cascade to L_max reproduces the pre-projection L_max surface exactly.
// L_max is derived from stack.disp.size(): L_max = base_level + disp.size().
// No-op if target_level >= L_max.
ProjectionStats project_down_to_level(MultiresStack& stack, int target_level);

// Upper estimate, in bytes, of what project_down_to_level(target_level) plus its undo
// snapshot will newly allocate: the per-level positions it walks with, the snapshot,
// the temps, and anything it has to build from cold (topology cache, frames) that
// then stays. The web build checks it against the heap ceiling before descending, so
// a model too big for the browser is refused instead of aborting the page.
uint64_t projection_memory_estimate(const MultiresStack& stack, int target_level);
// Heap a level-up to target_level is expected to add at its peak (web refusal gate).
// Calibrated 2026-11-23; every [multires] level-up line logs estimate vs measured.
// CHISEL_MEMTRACE=1: print process memory (RSS / web heap) at each step of a level change.
void memtrace_level(const char* label);
uint64_t level_up_memory_estimate(const MultiresStack& stack, const Mesh& live, int target_level);
