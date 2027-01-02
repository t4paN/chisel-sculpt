#pragma once
#include "entity_record.h"
#include "entity_gpu.h"
#include "mesh.h"
#include "retopo.h"
#include <string>
#include <vector>

// Copies (instances). A PartSource is one mesh that any number of scene entities show; each of those, a COPY, is a
// MeshEntity whose `part` points here and whose own `mesh` is empty, plus a matrix from part space to the world.
// A hundred bolts hold one bolt's memory, and moving one changes twelve numbers.
//
// A copy can be selected, moved, merged, exported and saved, but it is never the ACTIVE entity: brushes, levels,
// retopo and undo all work on a mesh that is really there. Scene::make_real turns a copy into one, in place and under
// the same id, and the app calls it before anything works on a copy.
//
// Whoever reads an entity's surface asks sculpt_of() (scene.h), never `mesh` directly: a copy's own is empty, and an
// empty mesh is skipped without a word in a lot of places.
struct CopyGpu {          // one copy as the instanced draws read it (per-instance vertex buffer)
    float m[12];          // part space -> world, 3 rows of 4
    float id = 0.0f;      // the entity's id, exact in a float up to 2^24
    float dim = 0.0f;     // 1 = not selected: drawn with the unselected tint. +2 = Cut: red and see-through. +4 = a ghost: see-through
    float pad[2] = {0, 0};
};
static_assert(sizeof(CopyGpu) == 64, "CopyGpu is the instance stride");

struct PartSource {
    // What it is, in part space, lean as entity_record_lean leaves it (levels, paint, its low). Never changes once
    // shared, so the autosave thread may read it. Its name is the family's.
    EntityRecord rec;

    // How it stands on a surface (kit_library.h), in part space: the point that touches, its middle, and the radius
    // round the middle that holds it all. unit 0 = not measured; the scene does it when it first shows it.
    Vec3 seat = {0, 0, 0}, mid = {0, 0, 0};
    float unit = 0.0f;

    // Made from rec when the scene first shows it (Scene::ensure_source_); main thread only.
    bool built = false;
    Mesh surf;                       // the surface at rec's level
    EntityGpu gpu;
    Vec3 centre, lo, hi;             // of surf: its box, and the box's middle
    float radius = 0.0f;             // the farthest vertex from centre
    struct Batch { gpu::Buffer buf; std::vector<CopyGpu> now; };   // its copies this frame, and what's in the buffer
    Batch solid, ghost;              // ghost = Cut ones and Insert's preview, blended over everything else
};

struct MeshEntity;
struct PoseStep;

Vec3 copy_point(const float m[12], const Vec3& p);           // part space -> world
float copy_det(const float m[12]);                           // volume factor; negative = mirrored
// One object-mode step (object_xform.h) onto a matrix. Copies move whole: the step's mirror and half rules don't apply.
void copy_step(float m[12], const PoseStep& s);
// A mesh in part space taken to the world: positions, normals, and the winding when mirrored.
void copy_bake(const float m[12], Mesh& mesh);

// ---- One way to read any entity, real or copy ----
// The surface in world space. A real mesh is returned as it is; a copy is written into `scratch`, which must outlive
// the use. Costs a pass over the vertices, so not for every frame: bounds and counts below are free.
const Mesh& sculpt_of(const MeshEntity& e, Mesh& scratch);
// Its retopo in world space: a real mesh's own, a copy's built into `scratch`.
const RetopoState& retopo_of(const MeshEntity& e, RetopoState& scratch);
uint32_t entity_verts(const MeshEntity& e);
uint32_t entity_tris(const MeshEntity& e);
// Mesh::compute_bounding_sphere for any entity. A copy's is its source's, carried over: exact unless it was scaled
// unevenly, then a little large.
void entity_bounds(const MeshEntity& e, Vec3& c, float& r);
void entity_box(const MeshEntity& e, Vec3& lo, Vec3& hi);     // a turned copy's is a little large
