#include "scene.h"
#include "part_source.h"
#include "object_xform.h"
#include "scene_snapshot.h"
#include <chrono>
#include <cstring>
#include <cmath>
#include <string>
#include "renderer.h"
#include "compute.h"
#include "camera.h"
#include "multires_stack.h"
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cassert>

// ---- Construction ----

Scene::Scene(Mesh initial, Renderer& renderer, ComputeState& compute,
             uint32_t initial_subdiv_level)
    : renderer_(renderer), compute_(compute), icosphere_mirror_cache_(8)
{
    initial.recompute_normals();
    initial.build_adjacency();
    MeshEntity* e = new_entity_(std::move(initial), initial_subdiv_level);
    multires_stack_init_from_lock(e->multires, e->mesh, (int)initial_subdiv_level);
    active_id_ = e->id;
    selected_ids_.push_back(e->id);
}

// ---- Private helpers ----

MeshEntity* Scene::new_entity_(Mesh m, uint32_t subdiv_level) {
    auto up = std::make_unique<MeshEntity>();
    up->id           = next_id_++;
    up->subdiv_level = subdiv_level;
    up->mesh         = std::move(m);
    up->alive        = true;
    MeshEntity* ptr  = up.get();
    entities_.push_back(std::move(up));
    return ptr;
}

void Scene::remove_entity_(uint32_t id) {
    for (auto& up : entities_) {
        if (up && up->id == id) {
            up->alive = false;
            renderer_.free_display(up->gpu);  // release its display VAO/VBOs
            if (bound_active_id_ == id) bound_active_id_ = 0;
            // Compact: remove dead entries
            entities_.erase(
                std::remove_if(entities_.begin(), entities_.end(),
                    [](const std::unique_ptr<MeshEntity>& p){ return p && !p->alive; }),
                entities_.end());
            return;
        }
    }
}

MeshEntity* Scene::active_entity_() {
    for (auto& up : entities_)
        if (up && up->id == active_id_ && up->alive) return up.get();
    return nullptr;
}

const MeshEntity* Scene::active_entity_() const {
    for (auto& up : entities_)
        if (up && up->id == active_id_ && up->alive) return up.get();
    return nullptr;
}

MeshEntity* Scene::find_entity(uint32_t id) {
    for (auto& up : entities_)
        if (up && up->id == id && up->alive) return up.get();
    return nullptr;
}

const MeshEntity* Scene::find_entity(uint32_t id) const {
    for (auto& up : entities_)
        if (up && up->id == id && up->alive) return up.get();
    return nullptr;
}

// ---- Active entity accessors ----

Mesh& Scene::active_mesh() {
    MeshEntity* e = active_entity_();
    assert(e && "no active entity");
    return e->mesh;
}

MultiresStack& Scene::active_multires() {
    MeshEntity* e = active_entity_();
    assert(e && "no active entity");
    return e->multires;
}

MeshEntity& Scene::active_entity() {
    MeshEntity* e = active_entity_();
    assert(e && "no active entity");
    assert(!e->is_copy() && "a copy can't be the active entity");
    return *e;
}

UndoStack& Scene::active_undo() {
    MeshEntity* e = active_entity_();
    assert(e && "no active entity");
    return e->undo;
}

// ---- Mirror map ----

void Scene::materialize_active_cpu(std::vector<uint32_t>* pulled) {
    // blood-moon 3b-iv part 2b: choke point ahead of every CPU read of the active
    // entity's disp/base/pos. No-op until 2c marks the CPU copy dirty (the pen-up
    // readback still keeps it fresh today), so behavior-neutral. 2c extends this to
    // also pull renderer_.vbo_pos back into mesh.pos for the surface readers.
    MeshEntity* e = active_entity_();
    if (!e) return;
    // Active entity is the working set (offset 0), so its surface lives in the
    // renderer's working position VBO. 2c-i syncs both storage (disp/base) and
    // surface (mesh.pos) from the GPU.
    e->multires_gpu.materialize_cpu(e->multires, e->mesh, renderer_.vbo_pos, pulled);
}

void Scene::refresh_mirror_map(int icosphere_level) {
    MeshEntity* e = active_entity_();
    if (!e) return;
    materialize_active_cpu();  // 2b: build_mirror_x_map reads mesh.pos
    Mesh& m = e->mesh;

    if (mirror_use_topology_) {
        if (!e->multires.locked) {
            if (icosphere_level >= 0 && icosphere_level < (int)icosphere_mirror_cache_.size()) {
                auto& cached = icosphere_mirror_cache_[icosphere_level];
                if (!cached.empty() && cached.size() == m.vertex_count()) {
                    m.mirror_x_map = cached;
                    m.mirror_topo_version = m.topo_version;
                    return;
                }
                m.build_mirror_x_map();
                if (m.mirror_x_map.size() == m.vertex_count())
                    cached = m.mirror_x_map;
                return;
            }
        } else if (m.mirror_x_map.size() == m.vertex_count()) {
            return;
        }
    }
    // Persistent map: rebuild only when topology actually changed. Rebuilding
    // from sculpted positions reclassifies drifted verts (paired → unpaired),
    // which bakes seam asymmetry in permanently — never do it for
    // position-only edits.
    if (m.mirror_x_map.size() == m.vertex_count()
        && m.mirror_topo_version == m.topo_version)
        return;
    m.build_mirror_x_map();
    sync_mirror_map();
}

void Scene::sync_mirror_map() {
    // The working buffer holds only the active entity; upload its mirror map at
    // offset 0 (no +base_v). The brush symmetrize gate compares
    // mirror_map_vertex_count against the active vertex count.
    MeshEntity* e = active_entity_();
    if (!e || !compute_.supported) return;
    const std::vector<uint32_t>& m = e->mesh.mirror_x_map;
    if (!m.empty()) compute_.upload_mirror_map(m);
}

// ---- bind-on-select: swap the working set to a given entity ----

// Stored paint layers must match the entity's current topology before anything reads
// them. A multires entity fits them to its finest level (a level may have been added
// or dropped since); a plain mesh can only clear a layer that no longer matches.
static void fit_paint_layers(MeshEntity& e) {
    if (e.mesh.paint_layers.empty()) return;
    if (e.multires.locked) multires_fit_paint_layers(e.multires, e.mesh.paint_layers);
    else                   paint_layers_drop_stale(e.mesh.paint_layers, e.mesh.vertex_count());
}

void Scene::alias_working_buffers_(const Mesh& mesh) {
    // Refresh the mask/color aliases: upload_mesh may have released+recreated
    // vbo_mask/vbo_color (new handle on a vertex-count change — the WebGPU-correct
    // path has no in-place resize), so the compute alias must be re-pointed here
    // rather than cached once at startup (Step 3a).
    compute_.mask_ssbo    = renderer_.vbo_mask;
    if (compute_.has_color_composite() && compute_.has_dirty_args()) {
        compute_.color_ssbo         = renderer_.ssbo_paint_layer;   // the brush paints the active layer
        compute_.color_display_ssbo = renderer_.vbo_color;          // the composite is what's drawn
    } else {
        // No GPU composite: paint straight into the display buffer, as before layers.
        // Exact while the stack is a single layer; with more, strokes show unblended
        // until the next full refresh.
        compute_.color_ssbo         = renderer_.vbo_color;
        compute_.color_display_ssbo = gpu::Buffer();
        if (mesh.paint_layers.layers.size() > 1)
            std::printf("[paint-layers] no GPU composite: strokes on layered paint won't blend live\n");
    }
    compute_.density_ssbo = renderer_.vbo_density;
}

void Scene::bind_active_(uint32_t id) {
    // 1. Flush the outgoing active entity's working buffers into its own display
    //    VAO so its viewport/pick copy stays current. Its CPU mesh is already
    //    authoritative (finalize reads back pos+normals at pen-up).
    if (bound_active_id_ && bound_active_id_ != id) {
        MeshEntity* out = find_entity(bound_active_id_);
        if (out) {
            // 2c: the working VBO (which holds `out`'s surface) is about to be
            // overwritten by the incoming entity. Pull `out`'s GPU-resident edits
            // back to CPU first (no-op until 2c-iii flips), then park its undo ring
            // so the incoming entity captures from a fresh ring — the ring is a hot
            // cache for the active entity only.
            out->multires_gpu.materialize_cpu(out->multires, out->mesh, renderer_.vbo_pos);
            out->undo.ring_park_all(compute_);
            { fit_paint_layers(*out); renderer_.upload_display(out->gpu, out->mesh); }
        }
    }

    MeshEntity* in = find_entity(id);
    if (!in) return;

    // Same-id rebind (e.g. sync() right after add_preview, where the active entity
    // is unchanged): the working VBO already holds this entity's surface, and a
    // flipped GPU stroke may have left its edits resident on the GPU with mesh.pos
    // still stale (mark_cpu_dirty, brush.cpp). Pull them back to CPU *before*
    // upload_mesh re-reads the CPU mesh — otherwise the re-upload overwrites the
    // working buffer with pre-stroke geometry and the strokes vanish until undo.
    // No-op when the CPU copy is already authoritative (materialize_cpu self-guards
    // on cpu_dirty), so the splice/cascade paths that legitimately push CPU→GPU are
    // untouched.
    if (id == bound_active_id_)
        in->multires_gpu.materialize_cpu(in->multires, in->mesh, renderer_.vbo_pos);

    // Working VBOs hold the incoming entity at offset 0.
    fit_paint_layers(*in);
    renderer_.upload_mesh(in->mesh);
    alias_working_buffers_(in->mesh);
    if (compute_.supported)
        compute_.upload_paint_layers(in->mesh.paint_layers, in->mesh.vertex_count());
    // Brush/pick FBO mesh.
    renderer_.upload_screen_mesh(in->mesh);

    // Per-entity compute SSBOs for the active entity (offset 0). Adjacency and
    // mirror map live on the entity's own mesh; re-uploaded on every bind so a
    // re-selection (or post-cascade sync) reflects the entity's current topology.
    if (compute_.supported) {
        if (compute_.has_normals() && !in->mesh.vert_tri_offset.empty()) {
            // Residency dedupe: right after a GPU cascade replay the level's CSR
            // is already VRAM-resident in the cascade tables — copy device-local
            // instead of re-sending ~T*15B. Falls back on any size mismatch.
            if (!compute_.cascade_adjacency_copy((uint32_t)in->mesh.vert_tri_offset.size(),
                                                 (uint32_t)in->mesh.vert_tri_list.size()))
                compute_.upload_adjacency(in->mesh.vert_tri_offset.data(),
                                          (uint32_t)in->mesh.vert_tri_offset.size(),
                                          in->mesh.vert_tri_list.data(),
                                          (uint32_t)in->mesh.vert_tri_list.size());
        }
        if (!in->mesh.mirror_x_map.empty())
            compute_.upload_mirror_map(in->mesh.mirror_x_map);
        compute_.ensure_accum_buffer(in->mesh.vertex_count());
    }

    bound_active_id_ = id;
    bound_topo_ = in->mesh.topo_version;
    bound_vc_   = in->mesh.vertex_count();
    bound_tc_   = in->mesh.tri_count();
    in->topo_edit = TopoEdit{};   // it is in there now
}

// ---- GPU sync ----

// ---- Copies (part_source.h) ----

void Scene::show_source_(const std::shared_ptr<PartSource>& s) {
    if (std::find(sources_.begin(), sources_.end(), s) == sources_.end()) sources_.push_back(s);
    if (s->built) return;
    EntityRecord rec = s->rec;
    s->surf = std::move(build_entity_(rec, nullptr)->mesh);
    Mesh& m = s->surf;
    m.vert_tri_offset = {}; m.vert_tri_list = {}; m.mirror_x_map = {};   // make_real builds its own
    m.compute_bounding_sphere(s->centre, s->radius);
    s->lo = Vec3(1e30f, 1e30f, 1e30f); s->hi = Vec3(-1e30f, -1e30f, -1e30f);
    for (uint32_t v = 0, n = m.vertex_count(); v < n; v++) {
        const Vec3 p = m.get_pos(v);
        s->lo = {std::min(s->lo.x, p.x), std::min(s->lo.y, p.y), std::min(s->lo.z, p.z)};
        s->hi = {std::max(s->hi.x, p.x), std::max(s->hi.y, p.y), std::max(s->hi.z, p.z)};
    }
    if (s->unit <= 0.0f) {
        s->mid  = (s->lo + s->hi) * 0.5f;
        s->seat = Vec3(s->mid.x, s->lo.y, s->mid.z);
        s->unit = s->radius > 0.0f ? s->radius : 1.0f;
    }
    s->built = true;
}

// The reflection of a placement in x = 0.
static void reflect_x(const float m[12], float out[12]) {
    for (int k = 0; k < 4; k++) { out[k] = -m[k]; out[4 + k] = m[4 + k]; out[8 + k] = m[8 + k]; }
}

void Scene::place_copies_(bool for_pick) {
    for (size_t i = 0; i < sources_.size(); ) {
        PartSource& s = *sources_[i];
        static std::vector<CopyGpu> solid, ghost;
        solid.clear(); ghost.clear();
        bool used = false;
        for (auto& up : entities_) {
            if (!up || !up->alive || up->part != sources_[i]) continue;
            used = true;
            if (!up->visible) continue;
            CopyGpu c;
            std::memcpy(c.m, up->part_m, sizeof c.m);
            c.id = (float)up->id;
            const bool sel = std::find(selected_ids_.begin(), selected_ids_.end(), up->id) != selected_ids_.end();
            c.dim = (no_dim || sel ? 0.0f : 1.0f) + (up->cut ? 2.0f : 0.0f);
            (up->cut ? ghost : solid).push_back(c);
        }
        if (ghost_.part == sources_[i]) {
            used = true;
            CopyGpu c;
            c.dim = ghost_.look;
            std::memcpy(c.m, ghost_.m, sizeof c.m);
            if (!for_pick) for (int k = 0; k < (ghost_.pair ? 2 : 1); k++) {
                if (k) reflect_x(ghost_.m, c.m);
                (ghost_.look > 1.5f ? ghost : solid).push_back(c);
            }
        }
        if (!used) {
            // No copy left in the scene. An undo step, the clipboard or a kit may still hold the record; the
            // buffers and the surface come back from it.
            renderer_.free_part(s);
            s.surf = Mesh();
            s.built = false;
            sources_.erase(sources_.begin() + i);
            continue;
        }
        if (s.gpu.dirty || !s.gpu.vbo_pos.handle) renderer_.upload_display(s.gpu, s.surf);
        renderer_.upload_copies(s.solid, solid);
        renderer_.upload_copies(s.ghost, ghost);
        i++;
    }
}

void Scene::draw_copies(const Camera& cam, int w, int h, bool ghosts) {
    if (!ghosts) place_copies_(false);
    for (auto& s : sources_) renderer_.draw_copies(cam, *s, w, h, ghosts);
}

void Scene::show_ghost(const std::shared_ptr<PartSource>& s, const float m[12], bool cut, bool solid, bool pair) {
    ghost_.part = s;
    if (!s) return;
    show_source_(s);
    std::memcpy(ghost_.m, m, sizeof ghost_.m);
    ghost_.look = cut ? 2.0f : solid ? 0.0f : 4.0f;
    ghost_.pair = pair;
}

void Scene::set_cut(uint32_t id, bool cut) {
    MeshEntity* e = find_entity(id);
    if (!e || e->cut == cut) return;
    MeshOp op;
    op.seq = UndoStack::next_seq();
    op.id = id;
    op.was_cut = e->cut;
    e->cut = cut;
    mesh_ops_.push_back(std::move(op));
    mark_edited();
}

int Scene::swap_parts(const std::vector<uint32_t>& ids, const std::shared_ptr<PartSource>& s) {
    show_source_(s);
    int n = 0;
    uint64_t seq = 0;
    for (uint32_t id : ids) {
        MeshEntity* e = find_entity(id);
        if (!e || !e->is_copy() || e->part == s) continue;
        const PartSource& o = *e->part;
        const Vec3 from = e->cut ? o.mid : o.seat, to = e->cut ? s->mid : s->seat;
        MeshOp op;
        op.seq = seq ? seq : (seq = UndoStack::next_seq());
        op.id = id;
        op.was_part = e->part;
        std::memcpy(op.was_m, e->part_m, sizeof op.was_m);
        // The same spot, turn and overall size: only what stands there changes.
        const Vec3 at = copy_point(e->part_m, from);
        const float k = o.unit / s->unit;
        for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) e->part_m[r * 4 + c] *= k;
        e->part_m[3] = e->part_m[7] = e->part_m[11] = 0.0f;
        const Vec3 d = at - copy_point(e->part_m, to);
        e->part_m[3] = d.x; e->part_m[7] = d.y; e->part_m[11] = d.z;
        e->part = s;
        mesh_ops_.push_back(std::move(op));
        n++;
    }
    if (n) mark_edited();
    return n;
}

MeshEntity* Scene::twin_of(const MeshEntity& e) {
    if (!e.twin || !e.is_copy()) return nullptr;
    MeshEntity* t = find_entity(e.twin);
    if (!t || t->part != e.part || t->twin != e.id) return nullptr;
    float r[12], big = 0.0f, off = 0.0f;
    reflect_x(e.part_m, r);
    for (int k = 0; k < 12; k++) { big = std::max(big, std::fabs(r[k])); off = std::max(off, std::fabs(r[k] - t->part_m[k])); }
    return off <= 1e-4f * big ? t : nullptr;
}

std::shared_ptr<PartSource> Scene::source_of(uint32_t id) {
    MeshEntity* e = find_entity(id);
    if (!e) return nullptr;
    if (e->is_copy()) return e->part;
    if (e->mesh.texture || e->mesh.vertex_count() == 0) return nullptr;
    if (id == active_id_) materialize_active_cpu();
    multires_sync_paint(e->multires, e->mesh);
    // Asked twice with nothing changed in between: the same source, not a second one.
    if (std::shared_ptr<PartSource> was = e->last_part.lock())
        if (was->built && was->surf.pos_x == e->mesh.pos_x && was->surf.pos_y == e->mesh.pos_y && was->surf.pos_z == e->mesh.pos_z
            && was->surf.indices == e->mesh.indices && was->surf.color == e->mesh.color && was->surf.mask == e->mesh.mask
            && was->surf.density == e->mesh.density && was->rec.multires.disp.size() == e->multires.disp.size()
            && was->rec.multires.current_level == e->multires.current_level
            && was->rec.retopo.built == e->retopo.built && was->rec.retopo.strokes.size() == e->retopo.strokes.size()
            && e->mesh.paint_layers.empty())
            return was;
    auto s = std::make_shared<PartSource>();
    s->rec = entity_record_lean(*e);
    s->rec.id = 0;
    s->rec.visible = true;
    s->rec.bake.reset();
    char buf[24];
    s->rec.name = display_name(*e, buf, sizeof buf);
    e->last_part = s;
    return s;
}

uint32_t Scene::add_copy(const std::shared_ptr<PartSource>& s, const float m[12], const std::string& name, bool cut,
                         uint32_t host) {
    show_source_(s);
    MeshEntity* e = new_entity_(Mesh(), s->rec.subdiv_level);
    e->part = s;
    std::memcpy(e->part_m, m, sizeof e->part_m);
    e->name = name;
    e->cut  = cut;
    e->host = host;
    MeshOp op;
    op.seq   = UndoStack::next_seq();
    op.id    = e->id;
    op.added = true;
    mesh_ops_.push_back(std::move(op));
    selected_ids_ = { e->id };
    mark_edited();
    return e->id;
}

uint32_t Scene::add_copy_pair(const std::shared_ptr<PartSource>& s, const float m[12], const std::string& name, bool cut,
                              uint32_t host) {
    float r[12];
    reflect_x(m, r);
    const uint32_t a = add_copy(s, m, name, cut, host);
    const uint32_t b = add_copy(s, r, name + " twin", cut, host);
    mesh_ops_.back().seq = mesh_ops_[mesh_ops_.size() - 2].seq;   // one step back for both
    find_entity(a)->twin = b;
    find_entity(b)->twin = a;
    selected_ids_ = { a, b };
    return a;
}

// A pair of copies is two objects to move about, but one thing to sculpt: with Mirror on, both halves take every
// stroke. So it becomes what Insert's pair always was, one mesh in two lobes. Not for a part that brings levels,
// layers or a low of its own, whose halves would lose them: those become real one by one.
bool Scene::make_pair_real_(uint32_t id) {
    MeshEntity* e = find_entity(id);
    MeshEntity* t = e ? twin_of(*e) : nullptr;
    if (!t) return false;
    const EntityRecord& r = e->part->rec;
    if (!r.multires.disp.empty() || !e->part->surf.paint_layers.empty() || r.retopo.built || !r.retopo.strokes.empty()) return false;
    const uint32_t gone = t->id;
    if (e->name == t->name + " twin") e->name = t->name;
    if (copy_det(e->part_m) < 0.0f) std::memcpy(e->part_m, t->part_m, sizeof e->part_m);   // start from the plain half
    e = make_real(id);
    Mesh& m = e->mesh;
    const uint32_t vc = m.vertex_count();
    const size_t ic = m.indices.size();
    for (uint32_t v = 0; v < vc; v++) {
        m.pos_x.push_back(-m.pos_x[v]); m.pos_y.push_back(m.pos_y[v]); m.pos_z.push_back(m.pos_z[v]);
    }
    for (size_t k = 0; k < ic; k += 3)
        for (int c : {0, 2, 1}) m.indices.push_back(m.indices[k + c] + vc);
    auto twice = [&](auto& a) { if (a.size() == vc) { a.resize(2 * (size_t)vc); std::copy(a.begin(), a.begin() + vc, a.begin() + vc); } };
    twice(m.mask); twice(m.color); twice(m.density);
    m.quad_diag.clear();
    for (auto* n : {&m.norm_x, &m.norm_y, &m.norm_z}) n->assign(2 * (size_t)vc, 0.0f);
    const int level = e->multires.current_level;
    m.build_adjacency();
    m.recompute_normals();
    e->multires = MultiresStack{};
    multires_stack_init_from_lock(e->multires, m, level);
    m.invalidate_mirror_symmetry();
    m.build_mirror_x_map();
    e->gpu.dirty = true;
    e->twin = 0;
    remove_entity_(gone);
    selected_ids_.erase(std::remove(selected_ids_.begin(), selected_ids_.end(), gone), selected_ids_.end());
    std::printf("[copies] mesh %u and its mirror twin %u are one mesh now\n", id, gone);
    return true;
}

MeshEntity* Scene::make_real(uint32_t id) {
    for (auto& up : entities_) {
        if (!up || !up->alive || up->id != id) continue;
        if (!up->is_copy()) return up.get();
        float m[12];
        std::memcpy(m, up->part_m, sizeof m);
        EntityRecord rec = up->part->rec;
        rec.id = id;
        rec.name = up->name;
        rec.visible = up->visible;
        std::unique_ptr<MeshEntity> e = build_entity_(rec, nullptr);
        e->cut = up->cut; e->host = up->host;
        const float size = std::cbrt(std::fabs(copy_det(m)));
        auto run = [&](Mesh& k) { copy_bake(m, k); };
        if (copy_det(m) < 0.0f) {
            // Mirrored: every triangle turns over, and a level's vertex order comes from its triangles', so the levels
            // can't follow. The surface stays exact.
            run(e->mesh);
            e->mesh.build_adjacency();
            multires_stack_init_from_lock(e->multires, e->mesh, e->multires.current_level);
        } else {
            run(e->mesh);
            if (e->multires.locked) {
                run(e->multires.base);
                scale_detail_layers(e->multires.disp, size);
                for (auto& lvl : e->multires.frames) lvl.clear();   // directions on the base: the next cascade redoes them
            }
        }
        retopo_transform(e->retopo, run, size);
        e->mesh.invalidate_mirror_symmetry();
        e->mesh.recompute_normals();
        e->mesh.build_mirror_x_map();
        e->gpu.dirty = true;
        up = std::move(e);
        std::printf("[copies] mesh %u is its own mesh now (%u tris)\n", id, up->mesh.tri_count());
        return up.get();
    }
    return nullptr;
}

void Scene::leave_copies() {
    for (uint32_t id : selected_ids_)
        if (const MeshEntity* e = find_entity(id); e && !e->is_copy()) return;
    if (!selected_ids_.empty()) collapse_selection_to_active();
}

bool Scene::take_up_copies(bool with_lows) {
    uint32_t last = 0;
    bool any_real = false, made = false;
    for (uint32_t id : std::vector<uint32_t>(selected_ids_)) {
        const MeshEntity* e = find_entity(id);
        if (!e || e->preview) continue;
        if (!e->is_copy()) { any_real = true; continue; }
        if (with_lows && e->part->rec.retopo.built) { make_real(id); made = true; }
        last = id;
    }
    const bool take = last && !any_real;
    if (take) focus(last);
    if (take || made) refresh_stale_displays_();
    return take;
}

uint32_t Scene::first_real_() const {
    uint32_t any = 0;
    for (auto& up : entities_) {
        if (!up || !up->alive || up->preview) continue;
        if (!up->is_copy()) return up->id;
        if (!any) any = up->id;
    }
    return any;   // only copies left: set_active makes this one real
}

void Scene::sync() {
    // No concatenation, no GPU-normal readback: a stroke writes only the active
    // working VBO; inactive display VBOs are static until reselected/edited, so
    // there is nothing to protect. Bind the active entity into the working set,
    // then refresh any inactive entity whose display VAO is stale or unbuilt.
    bind_active_(active_id_);
    refresh_stale_displays_();
}

void Scene::refresh_stale_displays_() {
    for (auto& up : entities_) {
        if (!up || !up->alive || up->id == active_id_ || up->is_copy()) continue;
        if (up->gpu.dirty || !up->gpu.vbo_pos.handle)
            { fit_paint_layers(*up); renderer_.upload_display(up->gpu, up->mesh); }
    }
}

bool Scene::sync_topology() {
    MeshEntity* e = active_entity_();
    if (!e) return false;
    TopoEdit ed = std::move(e->topo_edit);
    e->topo_edit = TopoEdit{};
    Mesh& m = e->mesh;
    MultiresGPU& mg = e->multires_gpu;
    const uint32_t vc = m.vertex_count(), tc = m.tri_count();
    // Only onto the very mesh the edit was made from, whole on the GPU and on the CPU, with
    // nothing on it that a triangle edit doesn't carry.
    if (!ed.ok || ed.topo1 != m.topo_version || bound_active_id_ != active_id_ || bound_topo_ != ed.topo0 || bound_vc_ != ed.vc0
        || bound_tc_ != ed.tc0 || !compute_.has_lists() || !compute_.has_normals()
        || mg.cpu_dirty || !mg.supported || mg.level != e->multires.base_level || !e->multires.disp.empty()
        || mg.base_capacity < ed.vc0 || m.has_uv() || m.texture || m.normal_map)
        return false;
    // Stored paint layers came through the edit (topo_patch_apply); one that didn't needs the full path's fitting.
    for (int i = 0; i < (int)m.paint_layers.layers.size(); i++)
        if (i != m.paint_layers.active && m.paint_layers.layers[i].vcount != vc) return false;
    const auto t0 = std::chrono::steady_clock::now();

    // Room first. Growing makes new buffers with the old contents, so the aliases move.
    if (renderer_.grow_working(vc, tc, ed.vc0, ed.tc0)) alias_working_buffers_(m);
    mg.grow_base(vc, ed.vc0);

    static std::vector<uint32_t> words;
    auto put = [&](uint32_t i, float f) { std::memcpy(&words[i], &f, sizeof f); };
    const uint32_t nv = (uint32_t)ed.verts.size();
    words.resize((size_t)nv * 3);
    compute_.scatter_begin(ed.verts.data(), nv);
    for (uint32_t i = 0; i < nv; i++) {
        const uint32_t v = ed.verts[i];
        put(i*3, m.pos_x[v]); put(i*3+1, m.pos_y[v]); put(i*3+2, m.pos_z[v]);
    }
    compute_.scatter_write(renderer_.vbo_pos, 3, words.data());
    compute_.scatter_write(mg.base_ssbo, 3, nullptr);      // no levels: the base is the surface
    for (uint32_t i = 0; i < nv; i++) {
        const uint32_t v = ed.verts[i];
        put(i*3, m.norm_x[v]); put(i*3+1, m.norm_y[v]); put(i*3+2, m.norm_z[v]);
    }
    compute_.scatter_write(renderer_.vbo_norm, 3, words.data());

    const uint32_t na = (uint32_t)ed.attrs.size();
    if (na) {
        words.resize(na);
        compute_.scatter_begin(ed.attrs.data(), na);
        for (uint32_t i = 0; i < na; i++) put(i, ed.attrs[i] < m.mask.size() ? m.mask[ed.attrs[i]] : 0.0f);
        compute_.scatter_write(renderer_.vbo_mask, 1, words.data());
        for (uint32_t i = 0; i < na; i++) put(i, ed.attrs[i] < m.density.size() ? m.density[ed.attrs[i]] : 0.5f);
        compute_.scatter_write(renderer_.vbo_density, 1, words.data());
        // The active layer is Mesh::color; what shows is the whole stack.
        for (uint32_t i = 0; i < na; i++) words[i] = ed.attrs[i] < m.color.size() ? m.color[ed.attrs[i]] : 0xFFFFFFFFu;
        compute_.scatter_write(renderer_.ssbo_paint_layer, 1, words.data());
        for (uint32_t i = 0; i < na; i++) words[i] = paint_composite_vertex(m.paint_layers, m.color, ed.attrs[i]);
        compute_.scatter_write(renderer_.vbo_color, 1, words.data());
        renderer_.color_writes++;
    }

    const uint32_t nt = (uint32_t)ed.slots.size();
    words.resize((size_t)nt * 3);
    for (uint32_t i = 0; i < nt; i++)
        for (uint32_t k = 0; k < 3; k++) words[i*3+k] = m.indices[(size_t)ed.slots[i]*3+k];
    compute_.scatter_begin(ed.slots.data(), nt);
    compute_.scatter_write(renderer_.ebo, 3, words.data());

    if (!compute_.splice_adjacency(ed.adj))
        compute_.upload_adjacency(m.vert_tri_offset.data(), (uint32_t)m.vert_tri_offset.size(),
                                  m.vert_tri_list.data(), (uint32_t)m.vert_tri_list.size());

    // What bind_active_ does besides: the layer table's vertex count, the wireframe, the
    // pick pass's count, the accumulation buffer.
    compute_.upload_paint_layers(m.paint_layers, vc);
    renderer_.invalidate_debug_mesh();
    renderer_.upload_screen_mesh(m);
    compute_.ensure_accum_buffer(vc);
    bound_topo_ = m.topo_version; bound_vc_ = vc; bound_tc_ = tc;
    refresh_stale_displays_();
    std::printf("[topo-sync] sent %u verts, %u attributes, %u tris, %u lists (%.0f KB) in %.1f ms\n",
                nv, na, nt, ed.adj.changed,
                (nv * 28.0 + na * 20.0 + nt * 16.0 + ed.adj.edit.size() * 4.0) / 1024.0,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
#ifndef __EMSCRIPTEN__
    static const bool check = std::getenv("CHISEL_TOPO_CHECK") != nullptr;
    if (check) check_gpu_copy_();
#endif
    return true;
}

// CHISEL_TOPO_CHECK=1 (native, blocking): read every buffer a local edit touched back whole
// and hold it against what a full upload of the CPU mesh would have put there, and the CPU
// side against a rebuild. Bits must match, normals only to float noise: the vertices no edit
// reached keep the ones the brush kernels computed.
void Scene::check_gpu_copy_() {
    MeshEntity* e = active_entity_();
    if (!e) return;
    Mesh& m = e->mesh;
    const uint32_t vc = m.vertex_count(), tc = m.tri_count();
    std::vector<uint32_t> got;
    std::string bad;
    auto differ = [&](const char* name, const gpu::Buffer& b, size_t words, auto want) {
        got.assign(words, 0);
        if (b.size < words * 4) { bad += std::string(" ") + name + "(too small)"; return; }
        gpu::read_buffer(compute_.gpu_dev, b, 0, words * 4, got.data());
        size_t n = 0, first = 0;
        for (size_t i = 0; i < words; i++) if (got[i] != want(i)) { if (!n) first = i; n++; }
        if (n) bad += std::string(" ") + name + "(" + std::to_string(n) + " words, first " + std::to_string(first) + ")";
    };
    auto bits = [](float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; };
    auto pos = [&](size_t i) { const size_t v = i / 3; return bits(i % 3 == 0 ? m.pos_x[v] : i % 3 == 1 ? m.pos_y[v] : m.pos_z[v]); };
    differ("positions", renderer_.vbo_pos, (size_t)vc * 3, pos);
    differ("base", e->multires_gpu.base_ssbo, (size_t)vc * 3, pos);
    differ("triangles", renderer_.ebo, (size_t)tc * 3, [&](size_t i) { return m.indices[i]; });
    differ("mask", renderer_.vbo_mask, vc, [&](size_t i) { return bits(i < m.mask.size() ? m.mask[i] : 0.0f); });
    differ("density", renderer_.vbo_density, vc, [&](size_t i) { return bits(i < m.density.size() ? m.density[i] : 0.5f); });
    differ("colour", renderer_.ssbo_paint_layer, vc, [&](size_t i) { return i < m.color.size() ? m.color[i] : 0xFFFFFFFFu; });
    differ("shown colour", renderer_.vbo_color, vc, [&](size_t i) { return paint_composite_vertex(m.paint_layers, m.color, (uint32_t)i); });
    differ("adjacency offsets", compute_.adjacency_offset_ssbo, (size_t)vc + 1, [&](size_t i) { return m.vert_tri_offset[i]; });
    differ("adjacency list", compute_.adjacency_list_ssbo, (size_t)tc * 3, [&](size_t i) { return m.vert_tri_list[i]; });
    Mesh full = m;
    full.build_adjacency();
    full.recompute_normals();
    if (full.vert_tri_offset != m.vert_tri_offset || full.vert_tri_list != m.vert_tri_list) bad += " CPU-adjacency";
    double worst_cpu = 0.0, worst_gpu = 0.0;
    std::vector<float> gn((size_t)vc * 3);
    gpu::read_buffer(compute_.gpu_dev, renderer_.vbo_norm, 0, gn.size() * 4, gn.data());
    for (uint32_t v = 0; v < vc; v++) {
        const float f[3] = { full.norm_x[v], full.norm_y[v], full.norm_z[v] };
        const float c[3] = { m.norm_x[v], m.norm_y[v], m.norm_z[v] };
        for (int k = 0; k < 3; k++) {
            worst_cpu = std::max(worst_cpu, (double)std::fabs(f[k] - c[k]));
            worst_gpu = std::max(worst_gpu, (double)std::fabs(f[k] - gn[(size_t)v * 3 + k]));
        }
    }
    MultiresStack fresh;
    multires_stack_init_from_lock(fresh, m, e->multires.base_level, false);
    const Mesh &b = e->multires.base, &w = fresh.base;
    const bool no_pairs = w.quad_diag.empty()
        && std::all_of(b.quad_diag.begin(), b.quad_diag.end(), [](uint8_t q) { return q == 0xFF; });
    if (b.pos_x != w.pos_x || b.pos_y != w.pos_y || b.pos_z != w.pos_z) bad += " CPU-base-positions";
    if (b.indices != w.indices) bad += " CPU-base-triangles";
    if (b.quad_diag != w.quad_diag && !no_pairs) bad += " CPU-base-quads";
    // The base's normals aren't checked: a pen-up refreshes only the mesh's, and whoever
    // builds a level from the base computes them again first (a loaded file's are zero).
    if (e->multires.color != fresh.color) bad += " CPU-base-colour";
    if (e->multires.mask != fresh.mask) bad += " CPU-base-mask";
    if (e->multires.density != fresh.density) bad += " CPU-base-density";
    std::printf("[topo-check] %u v %u t: %s%s | normals off by at most %.2g (CPU), %.2g (GPU)\n", vc, tc,
                bad.empty() ? "all buffers match a full upload" : "MISMATCH:", bad.c_str(), worst_cpu, worst_gpu);
}

void Scene::sync_partial_entity(uint32_t eid,
                                const std::vector<uint32_t>& local_dirty) {
    MeshEntity* e = find_entity(eid);
    if (!e || e->is_copy() || local_dirty.empty()) return;

    if (eid == active_id_) {
        // Active entity lives in the working buffer at offset 0 — patch it
        // directly; the screen pass reads the working VBO as it is.
        renderer_.update_mesh_verts(e->mesh, local_dirty);
    } else {
        // Inactive entity (object-move drag): re-upload its static display VAO.
        { fit_paint_layers(*e); renderer_.upload_display(e->gpu, e->mesh); }
    }
}

void Scene::sync_mask_partial_entity(uint32_t eid,
                                     const std::vector<uint32_t>& local_dirty) {
    MeshEntity* e = find_entity(eid);
    if (!e || e->is_copy() || local_dirty.empty()) return;

    if (eid == active_id_)
        renderer_.update_mask_verts(e->mesh, local_dirty);
    else
        { fit_paint_layers(*e); renderer_.upload_display(e->gpu, e->mesh); }
}

void Scene::sync_density_partial_entity(uint32_t eid,
                                        const std::vector<uint32_t>& local_dirty) {
    MeshEntity* e = find_entity(eid);
    if (!e || e->is_copy() || local_dirty.empty()) return;

    // Density is never displayed on inactive entities (the field view colormaps
    // the ACTIVE entity's colour VBO), so only the active working buffer syncs;
    // an inactive entity's mesh.density re-uploads whole at its next bind.
    if (eid == active_id_)
        renderer_.update_density_verts(e->mesh, local_dirty);
}

void Scene::paint_layers_changed(uint32_t eid, bool pixels) {
    MeshEntity* e = find_entity(eid);
    if (!e || e->is_copy()) return;
    if (eid == active_id_) {
        const uint32_t vc = e->mesh.vertex_count();
        const bool table = compute_.supported
                        && compute_.upload_paint_layers(e->mesh.paint_layers, vc);
        if (!pixels && table && compute_.color_display_ssbo.handle) {
            compute_.dispatch_color_composite_all(vc);
            renderer_.color_writes++;
        }
        else
            renderer_.update_color(e->mesh);
#ifndef __EMSCRIPTEN__
        // CHISEL_PAINT_PARITY=1: re-blend on the GPU and diff it against the CPU
        // composite. The two are written to agree to the bit (both round per layer);
        // this is the proof. Blocking readback, so native-only and opt-in — a layer
        // edit is user-paced, never inside a stroke.
        static const bool parity = std::getenv("CHISEL_PAINT_PARITY") != nullptr;
        if (parity && table && compute_.color_display_ssbo.handle) {
            compute_.dispatch_color_composite_all(vc);
            std::vector<uint32_t> gpu_px(vc), cpu_px(vc);
            gpu::read_buffer(compute_.gpu_dev, renderer_.vbo_color, 0,
                             (uint64_t)vc * sizeof(uint32_t), gpu_px.data());
            paint_composite(e->mesh.paint_layers, e->mesh.color, vc, cpu_px.data());
            uint32_t diff = 0, worst = 0;
            for (uint32_t v = 0; v < vc; v++) {
                if (gpu_px[v] == cpu_px[v]) continue;
                if (diff < 4) {
                    std::printf("[paint-parity]   v%u gpu %08x cpu %08x  layers:", v, gpu_px[v], cpu_px[v]);
                    for (int i = 0; i < (int)e->mesh.paint_layers.layers.size(); i++)
                        std::printf(" %08x", paint_layers_value(e->mesh.paint_layers, e->mesh.color, i, v));
                    std::printf("\n");
                }
                diff++;
                for (int ch = 0; ch < 3; ch++) {
                    const int a = (gpu_px[v] >> (8 * ch)) & 0xFF, b = (cpu_px[v] >> (8 * ch)) & 0xFF;
                    worst = std::max<uint32_t>(worst, (uint32_t)std::abs(a - b));
                }
            }
            std::printf("[paint-parity] %zu layers, %u verts: %u differ (worst %u/255)\n",
                        e->mesh.paint_layers.layers.size(), vc, diff, worst);
        }
#endif
    } else {
        { fit_paint_layers(*e); renderer_.upload_display(e->gpu, e->mesh); }
    }
}

void Scene::edit_paint_layers(uint32_t eid,
                              const std::function<void(PaintLayerStack&, std::vector<uint32_t>&,
                                                       uint32_t)>& op) {
    MeshEntity* e = find_entity(eid);
    if (!e || e->is_copy()) return;
    fit_paint_layers(*e);
    if (e->multires.locked) {
        multires_sync_paint(e->multires, e->mesh);   // fold the working level's edits in first
        std::vector<uint32_t>& plane = e->multires.color;
        op(e->mesh.paint_layers, plane, multires_paint_vcount(e->multires));
        const size_t vw = std::min<size_t>(e->mesh.vertex_count(), plane.size());
        e->mesh.color.assign(plane.begin(), plane.begin() + vw);
    } else {
        op(e->mesh.paint_layers, e->mesh.color, e->mesh.vertex_count());
    }
    paint_layers_changed(eid);
}

void Scene::sync_color_partial_entity(uint32_t eid,
                                      const std::vector<uint32_t>& local_dirty) {
    MeshEntity* e = find_entity(eid);
    if (!e || e->is_copy() || local_dirty.empty()) return;

    if (eid == active_id_)
        renderer_.update_color_verts(e->mesh, local_dirty);
    else
        { fit_paint_layers(*e); renderer_.upload_display(e->gpu, e->mesh); }
}

// ---- Selection ----

void Scene::set_active(uint32_t entity_id) {
    if (entity_id != 0 && !(mirror_pairs && make_pair_real_(entity_id))) make_real(entity_id);   // no-op unless it's a copy
    // Each mesh has its own retopo, but the copy / paste clipboard is the user's, not
    // the mesh's: a piece copied on one sculpt pastes onto the next one picked.
    if (entity_id != 0 && entity_id != active_id_) {
        MeshEntity* from = find_entity(active_id_);
        MeshEntity* to   = find_entity(entity_id);
        if (from && to && from->retopo.has_clip()) to->retopo.clip = from->retopo.clip;
    }
    active_id_ = entity_id;
    selected_ids_.clear();
    if (entity_id != 0) selected_ids_.push_back(entity_id);
    if (preview_id_ != 0) selected_ids_.push_back(preview_id_);
    // Swap the working set to the new active entity. id 0 (single-mesh
    // refresh_for_edit_mode) is a no-op: the working buffer keeps its content.
    // So is the entity already bound: its working set is current (edits to it go
    // through sync() / the partial syncs, which still rebind). Re-binding it re-sent
    // the whole mesh, adjacency and mirror map on every return to Edit mode, and
    // twice per insert (Windows 2026-11-12: a 655k-vert sculpt, uploads doubled).
    if (entity_id != 0 && entity_id != bound_active_id_) bind_active_(entity_id);
}

void Scene::collapse_selection_to_active() {
    selected_ids_.clear();
    if (active_id_  != 0) selected_ids_.push_back(active_id_);
    if (preview_id_ != 0) selected_ids_.push_back(preview_id_);
}

bool Scene::toggle_selected(uint32_t entity_id) {
    if (entity_id == 0) return false;
    // The active entity may be toggled out too: this only removes it from the
    // *visible* selection set (the highlight/group), not from active_id_ — the
    // working buffers stay bound so the always-a-valid-active invariant holds.
    // Peeling out the last member yields a legitimately empty selection (a
    // fully-deselected scene); a plain click re-selects via select().

    for (auto it = selected_ids_.begin(); it != selected_ids_.end(); ++it) {
        if (*it == entity_id) {
            selected_ids_.erase(it);
            return true;
        }
    }

    selected_ids_.push_back(entity_id);
    return true;
}

MeshEntity* Scene::selected() {
    return find_entity(active_id_);
}

const MeshEntity* Scene::selected() const {
    return find_entity(active_id_);
}

uint64_t Scene::retopo_rev() const {
    uint64_t r = 0;
    for (auto& up : entities_) if (up && up->alive) r += up->retopo.rev;
    return r;
}

const char* Scene::display_name(const MeshEntity& e, char* buf, size_t n) {
    if (!e.name.empty()) return e.name.c_str();
    std::snprintf(buf, n, "Mesh %u", e.id);
    return buf;
}

std::string Scene::copy_name(const std::string& name) const {
    std::string base = name.substr(0, 50);
    size_t k = base.size();
    while (k > 0 && std::isdigit((unsigned char)base[k - 1])) k--;
    std::string cut = base;
    if (k < base.size() && k > 0 && base[k - 1] == ' ') cut.resize(k - 1);
    if (cut.size() > 5 && cut.compare(cut.size() - 5, 5, " copy") == 0) base = cut.substr(0, cut.size() - 5);
    auto taken = [&](const std::string& want) {
        char b[24];
        for (auto& up : entities_)
            if (up && up->alive && !up->preview && want == display_name(*up, b, sizeof b)) return true;
        return false;
    };
    std::string want = base + " copy";
    for (int i = 1; taken(want) && i < 1000; i++) {
        char suf[16];
        std::snprintf(suf, sizeof suf, " copy %02d", i);
        want = base + suf;
    }
    return want;
}

uint32_t Scene::alive_count() const {
    uint32_t n = 0;
    for (auto& up : entities_) if (up && up->alive && !up->preview) n++;
    return n;
}

bool Scene::select(uint32_t entity_id) {
    if (entity_id == 0) return false;
    MeshEntity* e = find_entity(entity_id);
    if (!e) return false;
    // Note: no early-out when entity_id == active_id_. After a full deselect the
    // active entity stays bound but drops out of the visible selection; a plain
    // click on it must re-highlight it. set_active rebuilds selected_ids_ to just
    // this entity, and bind_active_ already no-ops when it's already bound (so no
    // working-buffer churn on the common re-click-the-active case).
    // A copy is selected without becoming active: the mesh being worked on stays bound.
    if (e->is_copy()) { selected_ids_ = { entity_id }; return true; }
    set_active(entity_id);
    return true;
}

bool Scene::focus(uint32_t entity_id) {
    if (!find_entity(entity_id)) return false;
    std::vector<uint32_t> keep = selected_ids_;
    set_active(entity_id);
    // A copy's twin may have joined it just now.
    keep.erase(std::remove_if(keep.begin(), keep.end(), [&](uint32_t id) { return !find_entity(id); }), keep.end());
    if (std::find(keep.begin(), keep.end(), entity_id) == keep.end()) keep.push_back(entity_id);
    selected_ids_ = std::move(keep);
    return true;
}

void Scene::refresh_for_edit_mode() {
    // Make the active entity authoritative for editing. The old code did
    // set_active(0) for the single-mesh case, but entity ids start at 1 — id 0
    // means "no active entity", so that stranded active_id_ and the next
    // active_mesh() aborted. It only stayed latent because a lone *original*
    // mesh is rarely re-entered via SELECT; a merge (which collapses to one
    // entity with a nonzero id) then remesh, then EDIT, hit it every time.
    // Resolve to a live entity: the current active if it survived, else the
    // first alive entity (e.g. the lone survivor of a merge).
    MeshEntity* e = active_entity_();
    if (!e) {
        for (auto& up : entities_)
            if (up && up->alive) { e = up.get(); break; }
    }
    if (!e) return;
    // The selection survives the switch: it is the group the hop moves between
    // (group_hop_target). It used to collapse to the active mesh here, which is why a
    // multi-selection never reached Sculpt or Paint. The active one always belongs to it.
    std::vector<uint32_t> keep;
    for (uint32_t id : selected_ids_) {
        const MeshEntity* s = find_entity(id);
        if (s && s->alive && std::find(keep.begin(), keep.end(), id) == keep.end()) keep.push_back(id);
    }
    set_active(e->id);
    if (std::find(keep.begin(), keep.end(), e->id) == keep.end()) keep.push_back(e->id);
    if (preview_id_ != 0 && std::find(keep.begin(), keep.end(), preview_id_) == keep.end())
        keep.push_back(preview_id_);
    selected_ids_ = std::move(keep);
}

void Scene::render_pick(const Camera& cam, int w, int h) {
    // Draw every alive entity into the pick FBO writing its id: the active entity
    // from the working VAO (its indices start at 0), inactive ones from their
    // display VAOs. Caller reads back with renderer.read_id_region.
    place_copies_(true);
    renderer_.pick_begin(cam, w, h);
    for (auto& up : entities_) {
        if (!up || !up->alive || up->is_copy()) continue;
        if (!up->visible && up->id != active_id_) continue;   // hidden: out of reach too
        if (up->id == active_id_)
            renderer_.pick_draw(up->id, renderer_.vbo_pos, renderer_.ebo,
                                (uint32_t)up->mesh.indices.size());
        else
            renderer_.pick_draw(up->id, up->gpu.vbo_pos, up->gpu.ebo, up->gpu.index_count);
    }
    for (auto& s : sources_) renderer_.pick_copies(*s);
    renderer_.pick_end();
}

bool Scene::frame_all(const Camera& cam, float aspect, Vec3& center, float& distance) {
    Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
    auto grow = [](Vec3& l, Vec3& h, const Vec3& a, const Vec3& b) {
        l = {std::min(l.x, a.x), std::min(l.y, a.y), std::min(l.z, a.z)};
        h = {std::max(h.x, b.x), std::max(h.y, b.y), std::max(h.z, b.z)};
    };
    for (auto& up : entities_) {
        if (!up || !up->alive || up->preview) continue;
        const bool active = up->id == active_id_;
        if (!up->visible && !active) continue;
        EntityGpu& g = up->gpu;
        if (up->is_copy()) entity_box(*up, g.box_lo, g.box_hi);
        else if (active || !g.box_ok) {   // the active one changes with every stroke: never cached
            Vec3 l(1e30f, 1e30f, 1e30f), h(-1e30f, -1e30f, -1e30f);
            const Mesh& m = up->mesh;
            for (uint32_t i = 0, vc = m.vertex_count(); i < vc; i++) {
                const Vec3 p = m.get_pos(i);
                if (std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z)) grow(l, h, p, p);
            }
            g.box_lo = l; g.box_hi = h;
            g.box_ok = !active;
        }
        if (g.box_lo.x <= g.box_hi.x) grow(lo, hi, g.box_lo, g.box_hi);
    }
    if (lo.x > hi.x) return false;
    center = (lo + hi) * 0.5f;

    // Each corner of the box, seen along the camera's axes, asks for its own distance.
    const Vec3 fwd = cam.get_view_direction();
    const Vec3 right = fwd.cross(Vec3(0, 1, 0)).normalized();
    const Vec3 upv = right.cross(fwd).normalized();
    const float slope = cam.half_height() / cam.distance * 0.944f;   // a little air round it
    distance = 0.05f;
    for (int i = 0; i < 8; i++) {
        const Vec3 c = Vec3(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z) - center;
        const float half = std::max(std::fabs(c.dot(upv)), std::fabs(c.dot(right)) / std::max(aspect, 0.01f));
        // Under perspective a nearer corner looks bigger; ortho has no such thing.
        distance = std::max(distance, half / slope - (cam.perspective ? c.dot(fwd) : 0.0f));
    }
    distance = std::min(distance, 200.0f);   // Camera::zoom's limit
    return true;
}

uint32_t Scene::group_hop_target(const Camera& cam, float mx, float my, int w, int h, bool& picked) {
    picked = false;
    int cx = (int)mx, cy = (int)my;
    if (cx < 0 || cx >= w || cy < 0 || cy >= h) return 0;
    // Cheap first: a pick pass draws the WHOLE scene (a 62.9M-tri scene is ~650 ms on the
    // B570), so it only runs when the cursor is inside some other member's screen circle.
    // The usual press, on the active mesh with the rest of the group elsewhere, costs a
    // few sphere tests and nothing on the GPU.
    bool maybe = false;
    for (uint32_t id : selected_ids_) {
        MeshEntity* e = find_entity(id);
        if (!e || !e->alive || e->preview || !e->visible || id == active_id_) continue;
        EntityGpu& g = e->gpu;
        if (!g.bound_ok || e->is_copy()) {
            Vec3 c; float r;
            entity_bounds(*e, c, r);
            g.bound_c[0] = c.x; g.bound_c[1] = c.y; g.bound_c[2] = c.z;
            g.bound_r = r;
            g.bound_ok = true;
        }
        const Vec3 c{g.bound_c[0], g.bound_c[1], g.bound_c[2]};
        const float d = cam.view_depth(c);
        if (cam.perspective && d <= g.bound_r) { maybe = true; break; }   // camera inside or past it
        float sx, sy;
        if (!cam.world_to_screen(c, w, h, sx, sy)) { maybe = true; break; }
        // World radius to pixels at the centre's depth, padded: under perspective a
        // sphere's outline is a little wider than that, and a miss here is a missed hop.
        const float rpx = g.bound_r / cam.half_height_at(d) * (0.5f * (float)h) * 1.25f + 8.0f;
        const float ddx = mx - sx, ddy = my - sy;
        if (ddx * ddx + ddy * ddy <= rpx * rpx) { maybe = true; break; }
    }
    if (!maybe) return 0;

    // The same pick Object mode clicks with: every visible mesh writes its id, so a mesh
    // outside the group in front of a member blocks it, as it should.
    render_pick(cam, w, h);
    picked = true;
    constexpr int R = 3, D = R * 2 + 1;
    const int rx = std::max(cx - R, 0), ry = std::max(cy - R, 0);
    const int rw = std::min(D, w - rx), rh = std::min(D, h - ry);
    uint32_t buf[D * D];
    renderer_.read_id_region(rx, ry, rw, rh, buf);
    uint32_t hit = 0;
    int best = INT32_MAX;
    for (int py = 0; py < rh; py++)
        for (int px = 0; px < rw; px++) {
            const uint32_t id = buf[py * rw + px];
            const int ddx = rx + px - cx, ddy = ry + py - cy, d2 = ddx * ddx + ddy * ddy;
            if (id != 0 && d2 < best) { best = d2; hit = id; }
        }
    if (hit == 0 || hit == active_id_) return 0;
    if (std::find(selected_ids_.begin(), selected_ids_.end(), hit) == selected_ids_.end()) return 0;
    return hit;
}

// ---- Project load (multimesh) ----

void Scene::load_entities(std::vector<EntityRecord>& records,
                          uint32_t active_id,
                          const std::vector<uint32_t>& selected,
                          uint32_t next_id) {
    // In-session rebuilds keep a surviving entity's live retopo (its history too).
    // Not when the rebuild brings back an entity that's gone (reverting an SDF merge):
    // the survivor's live retopo absorbed the gone ones' (retopo_absorb), which come
    // back with their own copies, so everyone takes the copy.
    bool revives = false;
    for (const EntityRecord& rec : records)
        revives = revives || (rec.keep_live_retopo && !find_entity(rec.id));
    std::vector<std::pair<uint32_t, RetopoState>> live;
    for (auto& up : entities_) {
        if (revives) break;
        if (!up || !up->alive) continue;
        for (const EntityRecord& rec : records)
            if (rec.keep_live_retopo && rec.id == up->id) {
                live.emplace_back(up->id, std::move(up->retopo));
                break;
            }
    }
    // Held deletes and renames point at the outgoing scene (and its ids may be reused).
    mesh_ops_.clear();
    // Tear down the current scene, releasing each entity's display VAO.
    for (auto& up : entities_)
        if (up) renderer_.free_display(up->gpu);
    entities_.clear();
    bound_active_id_ = 0;
    preview_id_      = 0;
    ghost_           = Ghost();
    load_flattened_  = 0;

    for (EntityRecord& rec : records) {
        if (rec.part) {
            auto up = std::make_unique<MeshEntity>();
            up->id = rec.id;
            up->subdiv_level = rec.part->rec.subdiv_level;
            up->name = std::move(rec.name);
            up->visible = rec.visible;
            up->part = std::move(rec.part);
            up->cut = rec.cut; up->host = rec.host; up->twin = rec.twin;
            std::memcpy(up->part_m, rec.part_m, sizeof up->part_m);
            show_source_(up->part);
            entities_.push_back(std::move(up));
            continue;
        }
        auto kept = std::find_if(live.begin(), live.end(),
                                 [&](const std::pair<uint32_t, RetopoState>& l) { return l.first == rec.id; });
        entities_.push_back(build_entity_(rec, kept != live.end() ? &kept->second : nullptr));
    }

    // Restore bookkeeping, then sanitize selection against what actually loaded.
    auto exists = [&](uint32_t id) {
        for (auto& up : entities_) if (up && up->id == id) return true;
        return false;
    };

    active_id_ = active_id;
    if (!exists(active_id_) && !entities_.empty())
        active_id_ = entities_.front()->id;

    if (MeshEntity* a = find_entity(active_id_); a && a->is_copy()) { active_id_ = first_real_(); make_real(active_id_); }

    selected_ids_.clear();
    for (uint32_t id : selected)
        if (exists(id)) selected_ids_.push_back(id);
    if (selected_ids_.empty() && active_id_ != 0)
        selected_ids_.push_back(active_id_);

    // Never hand back a next_id that could collide with a loaded entity.
    next_id_ = next_id;
    for (auto& up : entities_)
        if (up && up->id >= next_id_) next_id_ = up->id + 1;
    // caller must sync()
}

// One saved record made a live entity (consumes it): the stack cascaded back to its
// level, the quad pairing re-checked, normals, adjacency and mirror map rebuilt. Shared
// by a whole-scene load and a single paste. `live` = a retopo to keep instead of the
// record's (an in-session rebuild's survivor), else the record's is loaded.
std::unique_ptr<MeshEntity> Scene::build_entity_(EntityRecord& rec, RetopoState* live) {
    auto up = std::make_unique<MeshEntity>();
    up->id           = rec.id;
    up->subdiv_level = rec.subdiv_level;
    up->alive        = true;
    up->preview      = false;
    up->mesh         = std::move(rec.mesh);
    up->multires     = std::move(rec.multires);
    up->name         = std::move(rec.name);
    up->visible      = rec.visible;
    up->cut          = rec.cut;
    up->host         = rec.host;
    if (live) up->retopo = std::move(*live);
    else {
        retopo_load(up->retopo, std::move(rec.retopo));
        up->retopo.bake.result = rec.bake;   // fresh or not is bake_refresh's to say
        if (rec.bake) bake_settings_from(up->retopo.bake.settings, *rec.bake);
    }
    // The quad pairing (QUAD chunk) is for the working mesh's triangles: a locked stack rebuilds that mesh below,
    // so it steps aside and comes back if the triangles still line up.
    std::vector<uint8_t> saved_quads = std::move(up->mesh.quad_diag);
    up->mesh.quad_diag.clear();

    // A locked stack stores base + displacement layers; the on-disk mesh is
    // only the cached current-level surface. Regenerate it from the stack
    // (matching the legacy single-mesh load), preserving the saved mask.
    if (up->multires.locked) {
        auto saved_mask  = std::move(up->mesh.mask);
        auto saved_color = std::move(up->mesh.color);
        bool stack_ok = true;
        if (rec.legacy_numbering && !up->multires.disp.empty())
            stack_ok = migrate_legacy_numbering(up->multires, up->mesh);
        if (stack_ok) {
            cascade_to_level(up->multires, up->mesh, up->multires.current_level, nullptr, true);
        } else {
            // v<=3 file saved on a different platform: its disp layers can't
            // be decoded here, but the cached surface is ground truth. Keep
            // it and relock the stack flat at the current level — geometry
            // correct, lower levels lost. (Re-saving on the origin platform
            // migrates the file properly to v4.)
            std::printf("[load] entity %u: foreign legacy multires — "
                        "flattened at level %d\n",
                        up->id, up->multires.current_level);
            int lvl = up->multires.current_level;
            up->mesh.build_adjacency();
            multires_stack_init_from_lock(up->multires, up->mesh, lvl);
            load_flattened_++;
        }
        // v7 files omit the cached surface entirely, so the cascade above is
        // the only source of geometry — say so loudly if it disagrees with
        // what the file recorded. The regenerated mesh stays ground truth
        // (same as for older files); this is an alarm, not a failure.
        if (rec.stored_vertex_count &&
            rec.stored_vertex_count != up->mesh.vertex_count())
            std::printf("[load] entity %u: cascade produced %u verts, file "
                        "recorded %u\n",
                        up->id, up->mesh.vertex_count(), rec.stored_vertex_count);
        if (!saved_mask.empty() && saved_mask.size() == up->mesh.vertex_count())
            up->mesh.mask = std::move(saved_mask);
        if (!saved_color.empty() && saved_color.size() == up->mesh.vertex_count())
            up->mesh.color = std::move(saved_color);
        // Reconcile the finest-level paint planes with the cached surface:
        // for v5 files this is a no-op diff; for older files (no planes on
        // disk) it initialises them from the working mesh at current-level
        // fidelity — the same fallback pattern the v3->v4 migration uses.
        multires_sync_paint(up->multires, up->mesh);
    }
    if (!saved_quads.empty()) {
        if (saved_quads.size() == up->mesh.tri_count()) {
            up->mesh.quad_diag = std::move(saved_quads);
            // the file keeps only this level's pairing: the base's is derived back from it
            if (up->multires.locked) multires_adopt_quads(up->multires, up->mesh);
        } else std::printf("[load] entity %u: quad pairing is for %zu tris, the mesh has %u: loads as triangles\n",
                         up->id, saved_quads.size(), up->mesh.tri_count());
    }
    up->mesh.recompute_normals();
    up->mesh.build_adjacency();
    // Per-entity mirror map so any entity is ready to symmetrize when it
    // becomes active (bind_active_ re-uploads it). The active entity's map
    // is refreshed/cached again by the caller's refresh_mirror_map.
    up->mesh.build_mirror_x_map();
    return up;
}

// Paste: the record (a copy taken earlier) joins the scene as a new mesh under a fresh
// id, active and alone in the selection. One mesh op, so Ctrl+Z takes it back out.
void Scene::replace_active_sculpt(EntityRecord& rec) {
    MeshEntity* e = active_entity_();
    if (!e) return;
    std::unique_ptr<MeshEntity> up = build_entity_(rec, nullptr);
    const uint32_t topo = e->mesh.topo_version + 1;   // caches keyed on it must see a new mesh
    e->mesh = std::move(up->mesh);
    e->mesh.topo_version = e->mesh.mirror_topo_version = topo;
    e->mesh.invalidate_mirror_symmetry();
    e->multires = std::move(up->multires);
    e->multires_gpu.cleanup();
    e->topo_edit = TopoEdit{};
    e->undo.clear(&compute_);
    mark_edited();
}

uint32_t Scene::add_entity(EntityRecord&& rec) {
    rec.id = next_id_++;
    rec.keep_live_retopo = false;
    entities_.push_back(build_entity_(rec, nullptr));
    const uint32_t id = entities_.back()->id;
    MeshOp op;
    op.seq   = UndoStack::next_seq();
    op.id    = id;
    op.added = true;
    mesh_ops_.push_back(std::move(op));
    set_active(id);
    sync();
    mark_edited();
    return id;
}

// ---- Reset ----

uint32_t Scene::reset_to_single_mesh(uint32_t subdiv_level) {
    // Keep only the active entity, or if none, the first alive entity.
    // Caller has already set active_entity()->mesh to the desired state.
    MeshEntity* keep = active_entity_();
    if (!keep && !entities_.empty()) keep = entities_.front().get();
    mesh_ops_.clear();   // a new sculpt: nothing from the old scene comes back

    // Remove all others
    std::vector<uint32_t> to_remove;
    for (auto& up : entities_)
        if (up && up->alive && up.get() != keep)
            to_remove.push_back(up->id);
    for (uint32_t rid : to_remove) remove_entity_(rid);

    if (keep) {
        keep->subdiv_level = subdiv_level;
        keep->preview = false;
        active_id_ = keep->id;
        selected_ids_ = { keep->id };
        preview_id_ = 0;
        return keep->id;  // caller must sync()
    }
    return 0;
}

// ---- Voxel merge (SDF) ----

uint32_t Scene::merge_selected_into(const Mesh& welded, uint32_t subdiv_level) {
    // Cut parts carve; they aren't joined, so none of them carries the result or goes with it.
    selected_ids_.erase(std::remove_if(selected_ids_.begin(), selected_ids_.end(), [&](uint32_t id) {
        const MeshEntity* e = find_entity(id);
        return !e || e->cut;
    }), selected_ids_.end());
    if (selected_ids_.empty()) return 0;
    mark_edited();
    // A copy with a low or strokes of its own hands them over like any mesh; the rest are dropped as they are.
    for (uint32_t id : std::vector<uint32_t>(selected_ids_))
        if (const MeshEntity* e = find_entity(id))
            if (e->is_copy() && (e->part->rec.retopo.built || !e->part->rec.retopo.strokes.empty())) make_real(id);

    // Carrier = the active entity if it is part of the selection, else the
    // first selected entity. Its mesh becomes the welded result.
    uint32_t keep_id = 0;
    for (uint32_t id : selected_ids_)
        if (id == active_id_) { keep_id = id; break; }
    if (!keep_id) keep_id = selected_ids_.front();

    MeshEntity* keep = find_entity(keep_id);
    if (!keep) return 0;

    // Drop every OTHER selected entity (unselected entities are preserved), after
    // handing its retopo to the carrier: the welded sculpt sits where theirs did.
    std::vector<uint32_t> drop;
    for (uint32_t id : selected_ids_)
        if (id != keep_id) drop.push_back(id);
    merge_uv_dropped_ = false;
    for (uint32_t id : drop)
        if (MeshEntity* e = find_entity(id))
            merge_uv_dropped_ |= !retopo_absorb(keep->retopo, e->retopo);
    for (uint32_t id : drop) remove_entity_(id);
    // Parts that sat on a mesh that went in sit on the result.
    for (auto& up : entities_)
        if (up && up->host && std::find(drop.begin(), drop.end(), up->host) != drop.end()) up->host = keep->id;
    if (std::find(drop.begin(), drop.end(), keep->host) != drop.end() || keep->host == keep->id) keep->host = 0;

    // Replace the carrier's mesh; topology changed entirely → drop its multires
    // stack + mask + per-model undo and reinit a fresh level-0 lock.
    keep->part.reset();
    keep->mesh = welded;
    keep->mesh.mask.clear();
    keep->mesh.build_adjacency();
    keep->mesh.recompute_normals();
    keep->multires = MultiresStack{};
    multires_stack_init_from_lock(keep->multires, keep->mesh, (int)subdiv_level);
    keep->subdiv_level = subdiv_level;
    keep->preview      = false;
    keep->undo.clear(&compute_);  // keep becomes active; reset the ring for the fresh topology

    active_id_    = keep_id;
    selected_ids_ = { keep_id };
    preview_id_   = 0;
    return keep_id;   // caller does mirror refresh + sync()
}

// ---- Deletion ----

Scene::DeleteResult Scene::delete_selected() {
    DeleteResult r;
    // The active mesh; or, when only copies are selected, all of them in one step.
    std::vector<uint32_t> gone;
    bool only_copies = !selected_ids_.empty();
    for (uint32_t id : selected_ids_) {
        const MeshEntity* e = find_entity(id);
        if (!e || e->preview) continue;
        if (e->is_copy()) gone.push_back(id);
        else only_copies = false;
    }
    if (!only_copies || gone.empty()) {
        if (!selected()) return r;
        gone = { active_id_ };
    }
    mark_edited();

    if (alive_count() <= gone.size()) {
        r.blocked_only_mesh = true;
        return r;
    }

    const uint64_t seq = UndoStack::next_seq();
    for (uint32_t del_id : gone) {
        // Kept for undo, not destroyed. Its CPU copy must be the truth first: a GPU-resident
        // active mesh can be ahead of it.
        if (del_id == active_id_) materialize_active_cpu();
        for (auto it = entities_.begin(); it != entities_.end(); ++it) {
            if (!*it || (*it)->id != del_id) continue;
            renderer_.free_display((*it)->gpu);
            (*it)->alive = false;
            if (bound_active_id_ == del_id) bound_active_id_ = 0;
            MeshOp op;
            op.seq  = seq;
            op.id   = del_id;
            op.gone = std::move(*it);
            entities_.erase(it);
            mesh_ops_.push_back(std::move(op));
            break;
        }
        for (auto it = selected_ids_.begin(); it != selected_ids_.end(); )
            it = (*it == del_id) ? selected_ids_.erase(it) : it + 1;
    }

    // Back to the mesh being worked on; if that is what went, the first one left.
    const uint32_t new_sel = find_entity(active_id_) ? active_id_ : first_real_();
    if (new_sel != 0) set_active(new_sel);
    sync();

    r.deleted          = true;
    r.deleted_id       = gone.back();
    r.count            = (uint32_t)gone.size();
    r.new_selected_id  = new_sel;
    return r;
}

// ---- Undo for delete / rename ----

void Scene::rename_entity(uint32_t id, const std::string& name) {
    MeshEntity* e = find_entity(id);
    if (!e || e->name == name) return;
    MeshOp op;
    op.seq = UndoStack::next_seq();
    op.id = id;
    op.old_name = e->name;
    e->name = name;
    mesh_ops_.push_back(std::move(op));
    // Renames are a few bytes each; only the count wants a cap.
    if (mesh_ops_.size() > 64) mesh_ops_.erase(mesh_ops_.begin());
    mark_edited();
}

uint64_t Scene::mesh_op_seq() const {
    return mesh_ops_.empty() ? 0 : mesh_ops_.back().seq;
}

uint32_t Scene::undo_mesh_op(std::string& what) {
    // A rename of a mesh merged away since has nothing left to rename: skip past it.
    while (!mesh_ops_.empty() && !mesh_ops_.back().gone && !find_entity(mesh_ops_.back().id))
        mesh_ops_.pop_back();
    if (mesh_ops_.empty()) return 0;
    MeshOp op = std::move(mesh_ops_.back());
    mesh_ops_.pop_back();
    mark_edited();
    char buf[24];
    if (op.was_part) {
        int n = 0;
        for (;;) {
            if (MeshEntity* e = find_entity(op.id); e && e->is_copy()) {   // real since: its sculpting stays
                show_source_(op.was_part);
                e->part = op.was_part;
                std::memcpy(e->part_m, op.was_m, sizeof e->part_m);
                n++;
            }
            if (mesh_ops_.empty() || !mesh_ops_.back().was_part || mesh_ops_.back().seq != op.seq) break;
            op = std::move(mesh_ops_.back());
            mesh_ops_.pop_back();
        }
        what = n == 1 ? std::string("Swapped back to ") + op.was_part->rec.name : "Swapped back " + std::to_string(n) + " parts";
        return active_id_;
    }
    if (op.was_cut >= 0) {
        MeshEntity* e = find_entity(op.id);
        e->cut = op.was_cut != 0;
        what = std::string(display_name(*e, buf, sizeof buf)) + (e->cut ? " cuts again" : " adds again");
        return active_id_;
    }
    if (op.added) {
        // A paste taken back. Never the last mesh (it could be, if its source was deleted
        // since): then there's nothing to step back to, and the op is just dropped.
        MeshEntity* e = find_entity(op.id);
        if (alive_count() <= 1) { what = "Nothing to undo"; return 0; }
        const bool pair = !mesh_ops_.empty() && mesh_ops_.back().added && mesh_ops_.back().seq == op.seq;
        if (pair && find_entity(mesh_ops_.back().id)) e = find_entity(mesh_ops_.back().id);   // named after its first half
        what = std::string(pair ? "Took back the pair " : e->is_copy() ? "Took back the copy " : "Took back the pasted ") + display_name(*e, buf, sizeof buf);
        selected_ids_.erase(std::remove(selected_ids_.begin(), selected_ids_.end(), op.id), selected_ids_.end());
        bool was_active = op.id == active_id_;
        remove_entity_(op.id);
        // A mirrored pair went in as one step.
        while (!mesh_ops_.empty() && mesh_ops_.back().added && mesh_ops_.back().seq == op.seq) {
            const uint32_t other = mesh_ops_.back().id;
            mesh_ops_.pop_back();
            selected_ids_.erase(std::remove(selected_ids_.begin(), selected_ids_.end(), other), selected_ids_.end());
            was_active |= other == active_id_;
            remove_entity_(other);
        }
        // A copy was never in the working buffers: nothing to send.
        if (was_active) { set_active(first_real_()); sync(); }
        else if (selected_ids_.empty()) set_active(active_id_);
        return active_id_;
    }
    if (op.gone) {
        op.gone->alive = true;
        op.gone->gpu.dirty = true;
        MeshEntity* e = op.gone.get();
        entities_.push_back(std::move(op.gone));
        what = std::string("Brought back ") + display_name(*e, buf, sizeof buf);
        if (e->is_copy()) {
            // Copies go together and come back together.
            selected_ids_.clear();
            for (;;) {
                show_source_(e->part);
                selected_ids_.push_back(e->id);
                if (mesh_ops_.empty() || mesh_ops_.back().seq != op.seq || !mesh_ops_.back().gone) break;
                mesh_ops_.back().gone->alive = true;
                e = mesh_ops_.back().gone.get();
                entities_.push_back(std::move(mesh_ops_.back().gone));
                mesh_ops_.pop_back();
            }
            if (selected_ids_.size() > 1) what = "Brought back " + std::to_string(selected_ids_.size()) + " copies";
            return active_id_;
        }
        set_active(e->id);
        sync();
        return e->id;
    }
    MeshEntity* e = find_entity(op.id);
    std::string was = display_name(*e, buf, sizeof buf);
    e->name = op.old_name;
    what = "Renamed " + was + " back to " + display_name(*e, buf, sizeof buf);
    return e->id;
}

int Scene::age_deleted(std::string& name, bool& freed) {
    int left = 0;
    freed = false;
    for (auto it = mesh_ops_.begin(); it != mesh_ops_.end(); ) {
        if (!it->gone) { ++it; continue; }
        const uint64_t spent = UndoStack::global_pushes - it->seq;
        if (spent >= (uint64_t)DELETE_GRACE) {
            std::printf("[mesh-undo] freed deleted mesh %u after %d edits\n", it->id, DELETE_GRACE);
            it = mesh_ops_.erase(it);   // the mesh goes with it
            freed = true;
            continue;
        }
        char buf[24];
        name = display_name(*it->gone, buf, sizeof buf);
        left = DELETE_GRACE - (int)spent;
        ++it;
    }
    return left;
}

// ---- INSERT preview lifecycle ----

uint32_t Scene::add_preview(const Mesh& src, uint32_t subdiv_level) {
    // New independent entity — NO appending into the active mesh's arrays.
    MeshEntity* e = new_entity_(src, subdiv_level);
    e->mesh.build_adjacency();
    e->preview = true;
    preview_id_ = e->id;
    selected_ids_.push_back(e->id);
    sync();
    return e->id;
}

void Scene::remove_preview(uint32_t entity_id) {
    if (preview_id_ == entity_id) preview_id_ = 0;
    for (auto it = selected_ids_.begin(); it != selected_ids_.end(); ++it) {
        if (*it == entity_id) { selected_ids_.erase(it); break; }
    }
    remove_entity_(entity_id);
    sync();
}

void Scene::commit_preview(uint32_t entity_id) {
    MeshEntity* e = find_entity(entity_id);
    if (!e) return;
    e->preview = false;
    if (preview_id_ == entity_id) preview_id_ = 0;
    mark_edited();
    // Make it the active entity
    set_active(entity_id);
    refresh_for_edit_mode();
}

// ---- Multires splice (active entity only) ----

void Scene::splice_active(const Mesh& replacement) {
    // Multires cascade and undo always target the ACTIVE entity (twins are gone),
    // so this replaces active_entity()->mesh in place and re-syncs — the
    // pre-multimesh single-mesh path pointed at the active entity. No offset
    // shift, no render_ patch.
    MeshEntity* e = active_entity_();
    if (!e) return;
    e->mesh.pos_x   = replacement.pos_x;
    e->mesh.pos_y   = replacement.pos_y;
    e->mesh.pos_z   = replacement.pos_z;
    e->mesh.norm_x  = replacement.norm_x;
    e->mesh.norm_y  = replacement.norm_y;
    e->mesh.norm_z  = replacement.norm_z;
    e->mesh.indices = replacement.indices;
    // Cascade output is authoritative for mask AND colour: it carries the
    // plane-derived (or caller-restored) arrays, and an empty one means "none".
    // Copying unconditionally also drops stale wrong-sized arrays after a
    // multi-entity level change (colour previously kept the old level's array).
    e->mesh.mask    = replacement.mask;
    e->mesh.color   = replacement.color;
    e->mesh.density = replacement.density;
    e->mesh.uv      = replacement.uv;
    e->mesh.texture = replacement.texture;
    e->mesh.normal_map = replacement.normal_map;
    e->mesh.map_pos = replacement.map_pos;
    e->mesh.map_norm = replacement.map_norm;
    // The cascade output already carries the level's CSR (copied from the topo
    // cache) and its normals (computed by the replay) — rebuilding both here was
    // a full O(V+T) CPU pass each, and recompute_normals threw the replay's
    // normals away. Reuse them when sized right; other callers still rebuild.
    const uint32_t vc = e->mesh.vertex_count();
    if (replacement.vert_tri_offset.size() == (size_t)vc + 1 &&
        replacement.vert_tri_list.size() == replacement.indices.size()) {
        e->mesh.vert_tri_offset = replacement.vert_tri_offset;
        e->mesh.vert_tri_list   = replacement.vert_tri_list;
    } else {
        e->mesh.build_adjacency();
    }
    if (replacement.norm_x.size() != (size_t)vc)
        e->mesh.recompute_normals();
    // The mirror map has to follow the topology too. An undo across a level change
    // kept the old level's map (4.5M entries at a 17.9M-vert L4, Windows 2026-11-11):
    // sync uploaded it at the wrong size, then refresh_mirror_map re-paired the
    // sculpted surface by position and lost 95% of the pairs. The cascade hands over
    // the level's topological map; take it, and never keep one sized for other verts.
    if (replacement.mirror_x_map.size() == (size_t)vc) {
        e->mesh.mirror_x_map = replacement.mirror_x_map;
        e->mesh.mirror_topo_version = e->mesh.topo_version;
    } else if (e->mesh.mirror_x_map.size() != (size_t)vc) {
        e->mesh.mirror_x_map.clear();
    }
    // sync() → bind_active_ re-uploads the working buffers + adjacency/mirror
    // SSBOs from the new topology, and refreshes inactive display VAOs.
    sync();
}
