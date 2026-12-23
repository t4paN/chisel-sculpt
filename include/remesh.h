#pragma once
#include <string>
#include <cstdint>
#include <functional>
#include <vector>
#include "mesh.h"
#include "multires_stack.h"

struct ComputeState;  // optional GPU acceleration

struct RemeshResult {
    bool success = false;
    std::string error;
    double elapsed_ms = 0.0;
    uint32_t old_verts = 0, old_tris = 0;
    uint32_t new_verts = 0, new_tris = 0;
    uint32_t selected_tris = 0;
};

// The remesh runs as a job across frames, one step per frame, on a private copy
// of `mesh`; the last step writes the result back into `mesh` and resets `stack`.
// Both must outlive the job. Tick once a frame until it returns true; `out` then
// holds the result. Destroying an unfinished job leaves `mesh` as it was.
struct RemeshJob;
RemeshJob* remesh_begin(Mesh& mesh, MultiresStack& stack,
                        float target_edge_length = 0.0f,
                        int iterations = 10,
                        ComputeState* cs = nullptr,
                        float density_coarse_mult = 2.0f,
                        float density_fine_mult = 0.5f,
                        bool keep_detail = true,   // snap to the original surface + guard flips
                        float detail = 1.0f,       // tri-count multiplier on the auto target
                        bool mirror = true);       // true: -x becomes a reflection of +x
                                                   // false: the whole surface, nothing deleted
bool  remesh_tick(RemeshJob& job, RemeshResult& out);
float remesh_progress(const RemeshJob& job);       // 0..1
void  remesh_destroy(RemeshJob* job);
// Rebuild levels: keep iterating past the planned count while over 1.2x this many tris.
void  remesh_set_target_tris(RemeshJob& job, uint32_t tris);

// Predicted post-remesh triangle count when a painted density field drives
// adaptive sizing (each tri refines toward its local target edge length).
// Used by the caller to refuse a remesh that would exceed GPU buffer limits,
// same as the subdivision guard. Ignores collapses (conservative).
uint64_t predict_adaptive_tris(const Mesh& mesh, float target_edge_length,
                               float coarse_mult, float fine_mult);

// SDF merge: pull an extracted surface back onto the flat source soup (xyz per
// vertex, 3 indices per tri) along each vertex normal, at most max_step. `accept`
// vetoes hits that aren't on the result's real skin (buried halves at a join).
// seam_tol > 0 = mirror +x half: verts under it are left alone, none move below
// it. snap=false only measures. Prints the [sdf] DRIFT line either way.
// offset > 0 = the surface is meant to sit that far OUTSIDE the source (a wrapped
// thin skin): verts land at source + offset, and max_step still counts the offset.
uint32_t snap_mesh_to_soup(Mesh& m, const std::vector<float>& pos,
                           const std::vector<uint32_t>& idx,
                           float cell, float max_step, bool snap,
                           const std::vector<uint8_t>* pinned, float seam_tol,
                           const std::function<bool(Vec3, Vec3)>& accept,
                           float offset = 0.0f);

// SDF merge: how much of a soup a voxel grid can't see the inside of. Returns the
// share of surface area (0..1) with another layer facing away from it no more than
// `reach` behind it: a closed film squeezed flat, thinner than any voxel.
// open_ratio = total length of open edges / sqrt(area): about 4 for a flat open
// sheet, under 1 for a solid with an open neck or a few holes.
float thin_skin_share(const std::vector<float>& pos, const std::vector<uint32_t>& idx,
                      float reach, float& open_ratio);

// Is the shape its own reflection in x = 0, however its triangles fall? Each side's points, reflected, must land on
// the surface; `worst` = the furthest one off, in edge lengths (1 = further than that). A remesh that copies +X over
// -X asks first: on a lopsided model that would throw a side away.
bool mirror_shape_matches(const Mesh& m, float& worst);

// Textured meshes: give dst (positions final) per-corner UVs from the nearest
// source surface (src_pos xyz per vertex, src_idx 3 per tri, src_uv 6 per tri).
// Each dst tri reads all three corners off ONE source UV island, so a tri that
// straddles a seam never smears across the atlas. `cell` = how far dst may sit
// from the source (one remesh edge). Replaces dst.uv; leaves dst.texture alone.
// skip (optional): source tris to avoid while anything else is in reach (the SDF
// merge's buried halves). tri_island (optional): per dst tri, the source island
// it read from, named by one of its tris (UINT32_MAX = none in reach).
// src_nrm + dst_nrm (optional, 3 per vertex): dst_nrm gets the source's smooth normal at
// each vertex's closest point, as a normal map needs on a surface it wasn't baked on. A
// vertex with none in reach, or on a source whose normals are zero, keeps its own.
// inset: look for the source this far in along dst's normal (a wrapped skin sits
// outside its source by a fixed amount, which would otherwise eat the whole reach).
// tri_filled: 1 for each tri with no source in reach (a closed hole), whose UV is only a
// copy from its rim.
void transfer_uv(Mesh& dst, const std::vector<float>& src_pos,
                 const std::vector<uint32_t>& src_idx,
                 const std::vector<float>& src_uv, float cell,
                 const std::vector<uint8_t>* skip = nullptr,
                 std::vector<uint32_t>* tri_island = nullptr,
                 const std::vector<float>* src_nrm = nullptr,
                 std::vector<float>* dst_nrm = nullptr,
                 float inset = 0.0f,
                 std::vector<uint8_t>* tri_filled = nullptr);

// SDF merge paint carry: for each vertex of m (normals current), the soup vertex
// to take paint from — nearest corner of the closest same-facing soup tri that
// `accept` puts on the skin. UINT32_MAX where none lies within `cell`.
void pick_soup_sources(const Mesh& m, const std::vector<float>& pos,
                       const std::vector<uint32_t>& idx, float cell,
                       const std::function<bool(Vec3, Vec3)>& accept,
                       std::vector<uint32_t>& pick, float inset = 0.0f);

// Rebuild levels: give a dense mesh a level stack it never had. The caller remeshes it
// down to a coarse base (the stack then holds just that base), keeps the dense original
// as a soup (xyz per vertex, 3 indices per tri), and calls rebuild_wrap_level once per
// level wanted: it subdivides the stack one level further and shrinkwraps the new level
// onto the soup along its normals, storing the move as that level's displacement.
// `reach` = how far a vertex may travel to find the original. Returns verts wrapped;
// verts whose ray missed take their neighbours' move instead (`filled`).
uint32_t rebuild_wrap_level(MultiresStack& stack, const std::vector<float>& pos,
                            const std::vector<uint32_t>& idx, float reach, float cell,
                            uint32_t& filled, bool linear = false);
// Last step: fit the lower levels to the top (the inverse subdivision a level-down runs,
// which pushes the base out until it subdivides back to the wrapped surface), then give
// the top level the original's colour (per soup vertex; empty = no paint to carry).
void rebuild_finish(MultiresStack& stack, const std::vector<float>& pos,
                    const std::vector<uint32_t>& idx, const std::vector<uint32_t>& color,
                    float cell, bool fit = true);
