#pragma once
#include <cstdint>
#include <vector>
#include "mesh.h"

class Scene;
struct MultiresStack;

// One-off repair of a saved model's folds: vertex fans folded over themselves (the
// [frames] CHECK test, coherence < 0.5). Folded verts relax toward their one-ring, their
// ring follows at half strength (the pen-up fold guard's rule, run on the CPU over the
// whole surface), 16 Jacobi passes; nothing else moves. Offline only: driven by the
// CHISEL_AUTO_UNFOLD dev hook, never from a stroke, so it is free to scan and allocate.
class FoldRepair {
public:
    // Repairs every alive mesh in the scene, level by level from its base up, and
    // leaves each live mesh at its working level. Returns false if a level's moves
    // could not be written back (the caller must not save then).
    static bool repair_scene(Scene& scene);

private:
    // How well the faces round `v` agree: 1 = flat fan, < 0.5 = folded.
    static float coherence(const Mesh& m, uint32_t v);
    // Relaxes `m` in place. `moved` / `from` = the verts that moved and where they started.
    static void unfold(Mesh& m, std::vector<uint32_t>& moved, std::vector<Vec3>& from,
                       uint32_t& folded_before, uint32_t& folded_after);
    // Walks a multires stack's levels; writes each level's moves where that level keeps
    // its shape (base positions, or the detail layer as tangent-frame offsets).
    static bool repair_stack(MultiresStack& st, uint32_t id);
};
