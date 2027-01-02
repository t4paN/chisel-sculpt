#pragma once
#include <cstdint>
#include <vector>
#include <memory>
#include <functional>
#include "mesh.h"
#include "mesh_entity.h"
#include "entity_record.h"

struct Renderer;
struct PartSource;
struct ComputeState;
struct Camera;

// Scene owns a collection of independent MeshEntity objects. Each entity has
// its own Mesh and MultiresStack — no shared flat buffer, no cross-entity
// normal or adjacency contamination.
//
// Per-entity GPU spine: there is no concatenated render_ buffer. The ACTIVE
// entity lives in the renderer's working buffers (vao/vbo_*/ebo + screen FBO
// mesh) at offset 0; every other alive entity owns a lightweight static display
// VAO (EntityGpu) for the viewport draw and the entity-id pick pass. Selection
// swaps the working set via bind_active_ (user-paced, once per select).
class Scene {
public:
    // Takes ownership of the initial mesh; creates the first MeshEntity.
    // multires_stack_init_from_lock is called internally.
    Scene(Mesh initial, Renderer& renderer, ComputeState& compute,
          uint32_t initial_subdiv_level);

    // ---- Active entity accessors (stable refs via unique_ptr) ----
    Mesh&          active_mesh();
    MultiresStack& active_multires();
    MeshEntity&    active_entity();     // the whole active entity (asserts one exists)
    UndoStack&     active_undo();       // active entity's per-model undo history

    // ---- Unsaved work ----
    // A clock that moves on every change to a mesh. "Anything to save?" is then one
    // comparison against the value at the last save or load (main.cpp). Undo pushes
    // and object-transform commits already tick UndoStack's scene-wide clock, so it
    // is folded in; mark_edited() covers what that clock misses: undo/redo, mesh
    // add/delete/merge, remesh, level delete. Over-counting only costs a needless
    // "save?" prompt; under-counting closes without one, so mark when in doubt.
    void     mark_edited() { ++edits_; }
    uint64_t edit_mark() const { return edits_ + UndoStack::global_pushes; }
    // The same for retopo, which keeps its own history per mesh: the sum of every mesh's
    // RetopoState::rev. Each only grows, and a delete also marks an edit, so any change
    // moves the sum.
    uint64_t retopo_rev() const;

    // A mesh layer's name as shown: its own, else "Mesh <id>" written into buf.
    static const char* display_name(const MeshEntity& e, char* buf, size_t n);

    // ---- Mirror map ----
    void set_mirror_topology(bool use_topology) { mirror_use_topology_ = use_topology; }
    bool mirror_topology() const { return mirror_use_topology_; }
    void refresh_mirror_map(int icosphere_level = -1);
    void sync_mirror_map();

    // ---- GPU-resident undo: deferred CPU writeback (blood-moon 3b-iv part 2b) ----
    // Pull the active entity's GPU-resident truth back into its CPU arrays before a
    // CPU consumer reads them. The single choke point for every disp/base/pos reader
    // (save, projection/cascade, remesh, voxel-merge, mirror rebuild). Currently
    // syncs the multires *storage* (disp/base) via MultiresGPU::materialize_cpu();
    // both that and the eventual working-VBO→mesh.pos readback (part 2c, via
    // renderer_) are no-ops until 2c starts marking the CPU copy dirty — so this is
    // behavior-neutral groundwork: the call sites are placed now, the pos body lands
    // with 2c without touching any consumer again.
    void materialize_active_cpu(std::vector<uint32_t>* pulled = nullptr);

    // ---- GPU sync ----
    // Bind the active entity into the working set (bind_active_) and refresh any
    // dirty inactive entity's display VAO. Called only at user-paced boundaries
    // (init, select, insert-commit, delete, remesh, load, undo cascade) where the
    // CPU meshes are authoritative — never mid-stroke.
    void sync();

    // The same after a local topology edit (dyntopo, a masked Remesh, their undo), for the
    // price of the edit: uses up the active entity's topo_edit and sends what it names into
    // buffers with room to spare. False = nothing sent, the edit was no use here (or there
    // was none): sync() and re-mirror the level, as after any topology change.
    bool sync_topology();

    // Partial: caller wrote into entity->mesh local indices. Active entity →
    // patch the working buffer (offset 0). Inactive entity (object-move) →
    // re-upload its display VAO.
    void sync_partial_entity(uint32_t entity_id,
                             const std::vector<uint32_t>& local_dirty);

    // Partial mask sync: active → patch working mask buffer; inactive → display.
    void sync_density_partial_entity(uint32_t entity_id,
                                     const std::vector<uint32_t>& local_dirty);
    void sync_mask_partial_entity(uint32_t entity_id,
                                  const std::vector<uint32_t>& local_dirty);

    // Partial color sync: active → patch working color buffer; inactive → display.
    void sync_color_partial_entity(uint32_t entity_id,
                                   const std::vector<uint32_t>& local_dirty);
    // The entity's paint layer stack changed (layer added/removed/moved, visibility,
    // opacity, mode, clip, active layer, merge): re-upload the active layer, the GPU
    // composite's layer table, and the composite itself. User-paced, never per dab.
    // pixels=false = only properties changed (visibility, opacity, mode, clip, order):
    // the active layer on the GPU is still right, so the composite re-runs on the GPU
    // and an opacity drag stays interactive on a big mesh.
    void paint_layers_changed(uint32_t entity_id, bool pixels = true);
    // Runs a paint-layer stack edit (add, remove, set active, merge...) on an entity and
    // refreshes it. `act` is the active layer's FULL-resolution pixels: Mesh::color on a
    // plain mesh, but the finest paint plane on a multires one, where Mesh::color is
    // only the current level's prefix. Inactive layers are kept at that full size too;
    // the nested vertex numbering makes them valid at every level as a prefix.
    void edit_paint_layers(uint32_t entity_id,
                           const std::function<void(PaintLayerStack& stack,
                                                    std::vector<uint32_t>& act,
                                                    uint32_t vcount)>& op);

    // ---- Selection / active ----
    void     set_active(uint32_t entity_id);
    uint32_t active_mesh_id()  const { return active_id_; }

    bool toggle_selected(uint32_t entity_id);
    // Collapse a multi-selection down to just the active entity (+ live preview),
    // without touching GPU buffers. Use after a destructive single-entity op
    // (remesh) so the stale selection set — and its deselected tint — clears.
    void collapse_selection_to_active();
    const std::vector<uint32_t>& selected_ids() const { return selected_ids_; }
    uint32_t next_id() const { return next_id_; }

    uint32_t preview_mesh_id() const { return preview_id_; }

    MeshEntity*       selected();
    const MeshEntity* selected() const;
    uint32_t          alive_count() const;

    bool select(uint32_t entity_id);
    // Make the mesh active but keep the selection (adding it if it was out): UV mode
    // picks an island on any mesh it shows without dropping the others from the view.
    bool focus(uint32_t entity_id);
    void refresh_for_edit_mode();

    // Entity-id pick pass: draw all alive entities (active working VAO + inactive
    // display VAOs) into the screen FBO, each writing its id. Read back with
    // renderer.read_id_region. Used by select and insert raycast.
    void render_pick(const Camera& cam, int w, int h);

    // Where `cam`, keeping its angle, sees every visible mesh whole: the middle of their
    // bounding box and the distance that fits it in the window. False with nothing to show.
    bool frame_all(const Camera& cam, float aspect, Vec3& center, float& distance);

    // ---- Group hop ----
    // The selection is the group: in Sculpt, Paint, Retopo and UV a press on another
    // selected mesh makes it the active one (in Sculpt and Paint the press stops there; in
    // Retopo and UV it goes on, on the new mesh). This answers
    // "which one?": the id of a selected, shown, non-active mesh that is the nearest thing
    // under the cursor, else 0. Runs a pick pass only when the cursor is inside another
    // member's screen circle; `picked` says it did (the pick overwrote the screen FBO,
    // so the caller marks the screen buffers dirty).
    uint32_t group_hop_target(const Camera& cam, float mx, float my, int w, int h, bool& picked);

    // ---- Project load (multimesh) ----
    // Replace the entire scene with the given saved entities. Tears down every
    // current entity (and its GPU display VAO), recreates each record with its
    // saved id/subdiv_level/mesh/multires, rebuilds adjacency + normals + mirror
    // map per entity (cascading any locked multires stack up to its
    // current_level, preserving the saved mask), and restores
    // active/selected/next-id bookkeeping. Per-entity undo histories start
    // empty. Selection is sanitized against the loaded ids. Records are moved
    // from. Does NOT call sync() — caller refreshes the active mirror map + syncs
    // after, exactly like reset_to_single_mesh.
    void load_entities(std::vector<EntityRecord>& records,
                       uint32_t active_id,
                       const std::vector<uint32_t>& selected,
                       uint32_t next_id);

    // Entities whose legacy (v<=3) multires stack could not be decoded on this
    // platform during the last load_entities — surfaces kept, stacks flattened.
    int load_flattened() const { return load_flattened_; }

    // ---- Reset ----
    // Replace scene with a single mesh (e.g. after remesh/load).
    // Does NOT call sync() — caller must do adjacency/mirror/sync after.
    uint32_t reset_to_single_mesh(uint32_t subdiv_level);

    // ---- Voxel merge (SDF) ----
    // Consume the current selection: replace it with one welded watertight mesh.
    // Keeps the active entity (if selected, else the first selected) as the
    // carrier, drops every OTHER selected entity, and preserves all unselected
    // entities. Rebuilds adjacency/normals and reinits a fresh multires lock;
    // the inputs' multires stacks are dropped (topology changed entirely).
    // Returns the merged entity id, or 0 if there is nothing to merge.
    // Does NOT call sync() — caller does mirror refresh + sync after.
    // The other selected meshes' retopos join the carrier's (retopo_absorb);
    // merge_uv_dropped() says a UV layout had to go.
    uint32_t merge_selected_into(const Mesh& welded, uint32_t subdiv_level);
    bool merge_uv_dropped() const { return merge_uv_dropped_; }

    // ---- Deletion ----
    struct DeleteResult {
        bool     deleted            = false;
        bool     blocked_only_mesh  = false;
        uint32_t deleted_id         = 0;
        uint32_t count              = 0;     // more than 1 = that many copies, deleted together
        uint32_t new_selected_id    = 0;
    };
    DeleteResult delete_selected();

    // ---- Undo for the Meshes dock: delete and rename ----
    // Both stamp UndoStack's scene-wide clock, so Ctrl+Z takes one when it's newer than
    // the active mesh's sculpt history and the object transforms. A deleted mesh is
    // kept whole (sculpt, retopo, its own history) for DELETE_GRACE edits, then freed:
    // a high-res mesh is too big to keep around in a 32-bit browser heap.
    static constexpr int DELETE_GRACE = 3;
    void     rename_entity(uint32_t id, const std::string& name);
    uint64_t mesh_op_seq() const;            // newest undoable op's stamp, 0 = none
    // Undo the newest op; `what` says what came back. 0 = nothing to undo, else the
    // mesh it touched (a restored mesh comes back active).
    uint32_t undo_mesh_op(std::string& what);
    // Deleted meshes past their grace are freed (`freed` says one just was). The newest
    // still held: its name and edits left (0 = none held), for the countdown toast.
    int      age_deleted(std::string& name, bool& freed);
    void     clear_mesh_ops() { mesh_ops_.clear(); }
    // Paste from the Meshes dock: `rec` (an entity_record_lean copy) becomes a new mesh
    // with a fresh id, active and selected; Ctrl+Z takes it out again. Syncs. Returns its id.
    uint32_t add_entity(EntityRecord&& rec);
    // Give the active mesh this record's sculpt (consumes it): surface, levels and paint. Its id,
    // name and retopo stay, its stroke history goes. Caller refreshes the mirror map and syncs.
    void replace_active_sculpt(EntityRecord& rec);

    // "<family> copy", then "<family> copy 01", 02...: the first no mesh has. The family is `name` without such a
    // tail, so a copy's copy is "Head copy 02", not "Head copy copy".
    std::string copy_name(const std::string& name) const;

    // ---- Copies (part_source.h) ----
    // A mesh as something copies can share: a snapshot of a real mesh (the same one again while that hasn't changed),
    // or what a copy already shows. Null for a textured or empty mesh.
    std::shared_ptr<PartSource> source_of(uint32_t id);
    // One more copy of it, selected alone; the active mesh stays. Ctrl+Z takes it out. Returns its id.
    uint32_t add_copy(const std::shared_ptr<PartSource>& s, const float m[12], const std::string& name,
                      bool cut = false, uint32_t host = 0);
    // The same with its reflection in x = 0, as one undo step. Both end up selected.
    uint32_t add_copy_pair(const std::shared_ptr<PartSource>& s, const float m[12], const std::string& name,
                           bool cut, uint32_t host);
    // Copies among `ids` show this instead, in the same seat, turn and size. One undo step. Returns how many changed.
    int swap_parts(const std::vector<uint32_t>& ids, const std::shared_ptr<PartSource>& s);
    // A copy's mirror twin, while it still is one: both there, same source, one the exact reflection of the other.
    MeshEntity* twin_of(const MeshEntity& e);
    // Insert's part in hand: a ghost that isn't in the dock, the pick, undo or the file. Null source = put it away.
    void show_ghost(const std::shared_ptr<PartSource>& s, const float m[12], bool cut, bool solid, bool pair);
    bool mirror_pairs = true;  // Mirror is on: a copy taken up for work brings its twin, as one mesh in two halves
    bool no_dim = false;      // draw everything in its own colour, selected or not (while Insert is in hand)
    // Joins the selection or carves (MeshEntity::cut). Undoable from the dock, as a rename is.
    void set_cut(uint32_t id, bool cut);
    // Turns a copy into a mesh of its own, same id, place and look; a real mesh is left alone. The entity object is
    // replaced: use the returned pointer. set_active, focus and refresh_for_edit_mode call it for whatever gets worked on.
    MeshEntity* make_real(uint32_t id);
    // Sculpt, Paint, Retopo and UV work on real meshes: with nothing but copies selected, the last of them is made real
    // and active (true: the caller's mesh pointers are old). `with_lows` also makes real every selected copy that
    // brings a low-poly, so UV mode can lay them all out.
    bool take_up_copies(bool with_lows);
    // A selection of nothing but copies goes back to the active mesh. For when one came about by itself outside Object
    // mode (a file opened, an undo): nobody asked to work on them.
    void leave_copies();
    void draw_copies(const Camera& cam, int w, int h, bool ghosts);   // one draw per source; ghosts after everything solid

    // ---- INSERT preview lifecycle ----
    uint32_t add_preview(const Mesh& src, uint32_t subdiv_level);
    void     remove_preview(uint32_t entity_id);
    void     commit_preview(uint32_t entity_id);

    // ---- Entity access ----
    MeshEntity*       find_entity(uint32_t id);
    const MeshEntity* find_entity(uint32_t id) const;

    // Iterate all entities (alive and dead — caller checks ->alive). Used by the
    // viewport draw loop (N draws) and the pick pass.
    const std::vector<std::unique_ptr<MeshEntity>>& entities() const { return entities_; }

    // ---- Multires splice (active entity only) ----
    // Replace active_entity()->mesh with `replacement` (indices local/0-based),
    // rebuild adjacency/normals, and re-sync. Used by multires cascade and undo,
    // which always target the active entity.
    void splice_active(const Mesh& replacement);

    // Legacy alias — prefer find_entity().
    MeshEntity* find(uint32_t id) { return find_entity(id); }

    // GPU spine accessors. Scoped for the GPU-resident-undo path (undo.cpp), which
    // is already coupled to Scene's per-entity GPU sync: the active entity's
    // working buffers live in the renderer, and the multires apply shader runs on
    // ComputeState. Both are valid only for the active entity (working set offset 0).
    Renderer&     renderer() { return renderer_; }
    ComputeState& compute()  { return compute_; }

private:
    Renderer&     renderer_;
    ComputeState& compute_;

    std::vector<std::unique_ptr<MeshEntity>> entities_;
    uint32_t next_id_        = 1;
    uint32_t active_id_      = 0;
    uint32_t preview_id_     = 0;
    int      load_flattened_ = 0;
    uint64_t edits_          = 0;
    std::vector<uint32_t> selected_ids_;
    bool merge_uv_dropped_ = false;
    struct MeshOp {
        uint64_t seq = 0;
        uint32_t id  = 0;
        std::string old_name;                // rename: what it was called before
        std::unique_ptr<MeshEntity> gone;    // delete: the mesh itself
        bool added = false;                  // paste: undo removes mesh `id`
        std::shared_ptr<PartSource> was_part;   // swap: what it showed, and where
        float was_m[12];
        int  was_cut = -1;                   // role change: what it was
    };
    std::vector<MeshOp> mesh_ops_;           // oldest first

    bool mirror_use_topology_ = true;
    std::vector<std::vector<uint32_t>> icosphere_mirror_cache_;

    std::vector<std::shared_ptr<PartSource>> sources_;   // those with a copy in the scene
    void     show_source_(const std::shared_ptr<PartSource>& s);   // its surface built, and on the list
    void     place_copies_(bool for_pick);   // where every copy is, to the GPU; frees sources nothing shows
    struct Ghost { std::shared_ptr<PartSource> part; float m[12]; float look = 0.0f; bool pair = false; } ghost_;
    bool     make_pair_real_(uint32_t id);   // a copy and its twin as one mesh in two halves, under `id`
    uint32_t first_real_() const;

    MeshEntity*       active_entity_();
    const MeshEntity* active_entity_() const;
    MeshEntity*       new_entity_(Mesh m, uint32_t subdiv_level);
    std::unique_ptr<MeshEntity> build_entity_(EntityRecord& rec, RetopoState* live);
    void              remove_entity_(uint32_t id);

    // Swap the working set to entity `id`: flush the outgoing active entity to
    // its display VAO, then upload `id`'s mesh into the renderer working buffers
    // + screen mesh + compute SSBOs (adjacency/mirror/mesh-id) at offset 0.
    void              bind_active_(uint32_t id);
    void              alias_working_buffers_(const Mesh& mesh);   // compute's names for the working buffers
    void              refresh_stale_displays_();                 // inactive entities whose display copy is old
    void              check_gpu_copy_();                         // CHISEL_TOPO_CHECK=1
    uint32_t          bound_active_id_ = 0;  // entity currently in the working set
    // The mesh the working buffers hold, as sync_topology must find it to edit them.
    uint32_t          bound_topo_ = 0, bound_vc_ = 0, bound_tc_ = 0;
};
