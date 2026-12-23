#pragma once
#include "mesh.h"
#include "multires_stack.h"
#include "multires_gpu.h"
#include "undo.h"
#include "entity_gpu.h"
#include "pose.h"
#include "retopo.h"
#include <string>

// Tri dyntopo: each vertex's edge length before any stroke, what a stroke's refining is judged against. Kept with
// the mesh, so sculpting another one and coming back doesn't lose it: measured again off a refined mesh, every spot
// would refine again on the next stroke. Good only for the exact triangles it was stamped on.
struct DyntopoRef {
    std::vector<float> ref;   // one per vertex; empty = never measured
    uint32_t tc = 0, topo = 0;
    bool fits(const Mesh& m) const {
        return !ref.empty() && ref.size() == m.vertex_count() && tc == m.tri_count() && topo == m.topo_version;
    }
    void stamp(const Mesh& m) { tc = m.tri_count(); topo = m.topo_version; }
    void clear() { ref.clear(); tc = topo = 0; }
};

// A self-contained mesh entity: owns its Mesh data and MultiresStack
// independently of every other entity in the scene.
//
// Scene keeps a vector<unique_ptr<MeshEntity>>. Pointers are stable (no
// moves after construction), so callers may hold Mesh& / MultiresStack&
// references across frames as long as the entity stays alive.
struct MeshEntity {
    uint32_t id             = 0;
    uint32_t subdiv_level   = 4;
    bool     preview        = false;
    bool     alive          = true;
    // Mesh layers (the Sculpt / Select dock): its name, empty = "Mesh <id>", and its eye.
    // Hidden = not drawn and not pickable; the active one is always shown.
    std::string name;
    bool     visible        = true;

    Mesh          mesh;
    MultiresStack multires;

    DyntopoRef    dyn_ref;
    // A local topology edit already made to `mesh` and `multires`, not yet to the GPU's
    // copy. Scene::sync_topology uses it up.
    TopoEdit      topo_edit;

    // GPU residency mirror of the active editing level (Phase 1 of GPU-resident
    // undo). CPU `multires` stays authoritative; this is a read-side SSBO copy
    // kept in sync at each CPU mutation. Inert unless compute is supported.
    MultiresGPU   multires_gpu;

    // Per-model undo/redo history. Rides with the entity: set aside when the
    // entity stops being active, resumed when it is reselected. Undo always
    // targets the active entity, so no cross-entity routing is needed.
    UndoStack     undo;

    // The pose brush's hinge on this mesh (pose.h). Shown and used only while this is
    // the active entity and the pose brush is in hand.
    PoseHinge     pose;

    // Its retopo (mode 0 / UV 9): the strokes, the low-poly Build made on THIS sculpt,
    // its UVs and its bake. Owned here so the hi/lo pair can't come apart: switching the
    // active mesh switches the retopo with it, and Build, snap and bake rays only ever
    // see the sculpt the low was made on.
    RetopoState   retopo;

    // Static display GL buffers, used when this entity is NOT the active one.
    // The active entity is drawn from the renderer's working buffers instead.
    EntityGpu     gpu;
};
