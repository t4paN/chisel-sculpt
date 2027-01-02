#pragma once
#include <cstdint>
#include "mesh.h"
#include "multires_stack.h"
#include "retopo.h"
#include <memory>
#include <string>

// Plain, GPU-free description of one scene entity for serialization and scene
// reconstruction. Mirrors the *persistent* fields of MeshEntity (id,
// subdiv_level, mesh, multires) without the UndoStack or GL resources, so it
// can be shared by the project-file layer and the Scene rebuild path without
// either pulling in OpenGL.
struct PartSource;

struct EntityRecord {
    uint32_t      id           = 0;
    uint32_t      subdiv_level = 4;
    Mesh          mesh;
    MultiresStack multires;
    std::string   name;            // mesh layer name (MLYR chunk), empty = unnamed
    bool          visible = true;
    RetopoSnapshot retopo;         // its retopo as saved (RTOW + RTPO/RTSM/RTUV), empty = none
    // The bake it's in (BAKE chunk), shared by every mesh of an atlas. Null = none, or out of date.
    std::shared_ptr<const BakeResult> bake;
    // Set by the project loader for v<=3 files: multires disp layers are indexed
    // under the saving platform's legacy (hash-order) midpoint numbering and must
    // be migrated to canonical numbering before the stack is usable. Transient —
    // never persisted.
    bool          legacy_numbering = false;
    // Vertex count the file recorded for the working mesh. v7 omits the surface
    // of a locked entity and regenerates it from the stack, so this is the only
    // cross-check that the regeneration matched what was saved. Transient.
    uint32_t      stored_vertex_count = 0;
    // Set by in-session rebuilds (the rescue snapshot): if the entity is still in the
    // scene, its live retopo (history, tools and all) carries over and `retopo` is only
    // the fallback for one that has gone (an SDF merge being reverted). Transient.
    bool          keep_live_retopo = false;
    // Set = a copy (part_source.h): only id, name, visible and these two mean anything.
    std::shared_ptr<PartSource> part;
    float         part_m[12] = {1,0,0,0, 0,1,0,0, 0,0,1,0};
    bool          cut  = false;     // see MeshEntity
    uint32_t      host = 0;
    uint32_t      twin = 0;
};
