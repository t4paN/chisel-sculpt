#pragma once
#include "retopo.h"
#include <cstdint>
#include <vector>

// UV mode (key 9): the retopo result laid flat for texturing. The islands are exactly
// what the painted seams and the mesh's borders fence off; each is flattened by
// least-squares conformal maps, then packed into the unit square by shape (biggest
// first, quarter turns allowed, never a reflection). It runs on the low-poly retopo mesh only, never on
// the sculpt — a few thousand quads take a fraction of a second, a sculpt would take
// minutes. The layout it makes (UvLayout) is in retopo.h, beside the mesh it maps.

struct UvSettings {
    int   resolution = 1024;  // the texture it's packed for: padding is in its pixels
    int   padding    = 4;     // pixels between islands, so a baked texture doesn't bleed
    bool  pack       = true;  // false: uv_unwrap leaves the islands flat, in mesh units, for uv_pack
};

// A hash of rm's faces (corners and counts), to tell when a layout has gone stale.
uint64_t uv_topology_key(const RetopoMesh& rm);
// How much of the square the islands cover, 0..1 (UvLayout::used), for a layout
// changed by hand since its pack.
float uv_used(const RetopoMesh& rm, const UvLayout& L);
// A hash of the seams that are still edges: has the user painted since the unwrap?
uint64_t uv_seam_key(const RetopoMesh& rm);

// The mesh a layout covers: rm, with the inside of its mouth after its own faces if that's in the layout.
RetopoMesh uv_mesh(const RetopoMesh& rm, const UvLayout& L);
// Brings the mouth's island up to date with the mouth: the same place on the square, whatever loops,
// columns or drags did to its quads; gone when the inside is. `add`: put one in that isn't there yet
// (anywhere: pack after it). True = the layout changed.
bool uv_mouth_sync(const RetopoMesh& rm, UvLayout& L, bool add);
void uv_mouth_drop(UvLayout& L);
// Where the island is: u = m[0] x + m[1] y + m[2], v = m[3] x + m[4] y + m[5] for a point (x, y) of the
// sheet. False = there's none. And putting one there (a project file's).
bool uv_mouth_place(const UvLayout& L, float m[6]);
bool uv_mouth_put(const RetopoMesh& rm, UvLayout& L, const float m[6]);

// Unwrap rm into out, cut along the painted seams (rm.seams) and nowhere else. A piece
// that can't lie flat (closed, say) is still laid out, folded; out.needs_cut says which. Returns nullptr on success, else why not (out is left cleared).
// ms = how long it took.
const char* uv_unwrap(const RetopoMesh& rm, const UvSettings& s, UvLayout& out, double& ms);

// Several layouts packed into one square together (an atlas: one texture for every mesh
// in it), or one layout re-packed as it is. Each island keeps its shape and is scaled to
// its size on its mesh, so texel density matches across them all, times its mesh's UvSquare::density and
// never under its floor_px. An island with a clear straight side is turned level first: the unwrap leaves a
// square face standing on its corner, and the packer only tries quarter turns. Pinned islands (UvLayout::pins)
// stay exactly as they are, on any of the meshes, and the rest go round them. A mouth made since the
// unwrap gets its island here. Rewrites each layout's
// uv and used. nullptr on success, else why not (the layouts are left as they were).
struct UvPackPart { const RetopoMesh* rm; UvLayout* L; };
// Face f ear-clipped into triangles, as corner positions within the face (0..k-1),
// appended to out: concave n-gons (the eraser's merges) come out right where a fan folds.
void retopo_face_triangles(const RetopoMesh& rm, uint32_t f, std::vector<uint32_t>& out);
const char* uv_pack(const std::vector<UvPackPart>& parts, const UvSettings& s, double& ms);
// Do any two of these layouts cover the same spot? (Islands of one mesh over each other don't count.)
bool uv_overlap(const std::vector<UvPackPart>& parts);
// After an unwrap (into L, not packed yet): old's pinned islands that came out with the same faces and the
// same seams get their old UVs, name and pin back. `was` = the mesh old was made for: rm itself, or
// rm before its faces changed (faces are then matched by where their corners are). Returns how many pins were lost.
uint32_t uv_keep_pins(const RetopoMesh& was, const UvLayout& old, const RetopoMesh& rm, UvLayout& L);
