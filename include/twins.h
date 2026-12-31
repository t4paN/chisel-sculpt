#pragma once
#include "entity_record.h"
#include <cstdint>
#include <vector>

// Twins: one mesh made of two separate halves, a left and a right (arms, eyes, horns), nothing
// joining them across the middle. Retopo's Symmetrize can copy one of them over whole, sculpt and
// all, so a pair that has drifted off the middle or apart from each other is a pair again.

struct TwinSides {
    std::vector<int8_t> side;   // per vertex of the mesh it was asked about: +1 or -1
    // The plane halfway between the two, x. Zero when they're no longer alike (one was moved or
    // resized alone): then there's no telling which drifted, and the kept one stays where it is.
    float middle = 0.0f;
    float reach[2] = {0.0f, 0.0f};   // how near the plane at `middle` each comes: [0] the left, [1] the right
};
// Is m such a pair? Pieces are told apart by their triangles, so its adjacency isn't needed.
bool twin_sides(const Mesh& m, TwinSides& out);

// The record (entity_record_lean's) with one half kept (keep > 0: +X), slid so the pair's middle
// lands on x = 0, and the other replaced by its reflection: every subdivision level, colour, paint
// layers, mask, density, UVs and quads. `t` was worked out on the working mesh, whose first vertices
// are the base's. False = its arrays don't fit each other, nothing changed.
bool twins_from_side(EntityRecord& rec, const TwinSides& t, int keep);

// A sculpt put aside by a step of retopo history (RetopoSnapshot::sculpt): the twins as they were.
struct SculptHold {
    EntityRecord rec;
    uint32_t topo = 0;   // Mesh::topo_version of the sculpt that took its place
};
