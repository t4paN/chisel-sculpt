#include "fold_repair.h"
#include "scene.h"
#include "mesh_entity.h"
#include "multires_stack.h"
#include <algorithm>
#include <cstdio>

float FoldRepair::coherence(const Mesh& m, uint32_t v) {
    Vec3 sum{0, 0, 0};
    uint32_t faces = 0;
    for (uint32_t j = m.vert_tri_offset[v]; j < m.vert_tri_offset[v + 1]; j++) {
        const uint32_t t = m.vert_tri_list[j];
        const Vec3 p0 = m.get_pos(m.indices[t * 3]);
        const Vec3 fn = (m.get_pos(m.indices[t * 3 + 1]) - p0).cross(m.get_pos(m.indices[t * 3 + 2]) - p0);
        const float L = fn.length();
        if (L < 1e-20f) continue;
        sum = sum + fn * (1.0f / L);
        faces++;
    }
    return faces ? sum.length() / (float)faces : 2.0f;
}

void FoldRepair::unfold(Mesh& m, std::vector<uint32_t>& moved, std::vector<Vec3>& from,
                        uint32_t& folded0, uint32_t& folded_end) {
    const uint32_t vc = m.vertex_count();
    std::vector<float> w(vc, 0.0f);
    std::vector<Vec3> orig;          // allocated on the first fold only
    std::vector<uint32_t> cand;
    std::vector<Vec3> next;
    folded0 = folded_end = 0;
    for (int pass = 0; pass <= 16; pass++) {
        uint32_t folded = 0;
        cand.clear();
        for (uint32_t v = 0; v < vc; v++) {
            if (coherence(m, v) >= 0.5f) continue;
            folded++;
            if (w[v] < 1.0f) { if (w[v] == 0.0f) cand.push_back(v); w[v] = 1.0f; }
            for (uint32_t j = m.vert_tri_offset[v]; j < m.vert_tri_offset[v + 1]; j++) {
                const uint32_t t = m.vert_tri_list[j];
                for (int c = 0; c < 3; c++) {
                    const uint32_t u = m.indices[t * 3 + c];
                    if (u != v && w[u] == 0.0f) { w[u] = 0.5f; cand.push_back(u); }
                }
            }
        }
        if (pass == 0) folded0 = folded;
        folded_end = folded;
        if (!folded || pass == 16) break;   // the 17th scan only measures
        if (orig.empty()) {
            orig.resize(vc);
            for (uint32_t v = 0; v < vc; v++) orig[v] = m.get_pos(v);
        }
        next.resize(cand.size());
        for (size_t i = 0; i < cand.size(); i++) {   // Jacobi: read old, write after
            const uint32_t v = cand[i];
            Vec3 ring{0, 0, 0};
            float rc = 0;
            for (uint32_t j = m.vert_tri_offset[v]; j < m.vert_tri_offset[v + 1]; j++) {
                const uint32_t t = m.vert_tri_list[j];
                for (int c = 0; c < 3; c++) {
                    const uint32_t u = m.indices[t * 3 + c];
                    if (u != v) { ring = ring + m.get_pos(u); rc += 1.0f; }
                }
            }
            const Vec3 p = m.get_pos(v);
            next[i] = rc > 0 ? p + (ring * (1.0f / rc) - p) * w[v] : p;
        }
        for (size_t i = 0; i < cand.size(); i++) { m.set_pos(cand[i], next[i]); w[cand[i]] = 0.0f; }
    }
    moved.clear(); from.clear();
    if (orig.empty()) return;
    for (uint32_t v = 0; v < vc; v++) {
        const Vec3 p = m.get_pos(v);
        if (p.x != orig[v].x || p.y != orig[v].y || p.z != orig[v].z) {
            moved.push_back(v); from.push_back(orig[v]);
        }
    }
}

// Each level is repaired on its own rebuilt surface, base first, so the level above
// rebuilds from an already repaired one and only fixes what is still folded there.
bool FoldRepair::repair_stack(MultiresStack& st, uint32_t id) {
    std::vector<uint32_t> moved;
    std::vector<Vec3> from;
    uint32_t f0 = 0, f1 = 0;
    const int top = st.base_level + (int)st.disp.size();
    for (int K = st.base_level; K <= top; K++) {
        Mesh surf;
        cascade_to_level(st, surf, K);
        unfold(surf, moved, from, f0, f1);
        double maxd = 0;
        for (size_t i = 0; i < moved.size(); i++)
            maxd = std::max(maxd, (double)(surf.get_pos(moved[i]) - from[i]).length());
        std::printf("[unfold] mesh %u L%d: %u folded -> %u, %zu vert(s) moved (largest move %.5f)\n",
                    id, K, f0, f1, moved.size(), maxd);
        if (moved.empty()) continue;
        if (K == st.base_level) {
            if (st.base.vertex_count() != surf.vertex_count()) return false;
            for (uint32_t v : moved) st.base.set_pos(v, surf.get_pos(v));
        } else {
            const int k = K - st.base_level - 1;
            if ((int)st.frames.size() <= k || st.frames[k].size() != surf.vertex_count()
                || st.disp[k].size() != surf.vertex_count()) {
                std::printf("[unfold] mesh %u L%d: no frames for this level, not written\n", id, K);
                return false;
            }
            for (size_t i = 0; i < moved.size(); i++) {
                const Frame& f = st.frames[k][moved[i]];
                const Vec3 d = surf.get_pos(moved[i]) - from[i];
                Vec3& dv = st.disp[k][moved[i]];
                dv = dv + Vec3(d.dot(f.t), d.dot(f.b), d.dot(f.n));
            }
        }
    }
    return true;
}

bool FoldRepair::repair_scene(Scene& scene) {
    scene.materialize_active_cpu();   // GPU-resident sculpt -> CPU arrays
    bool all_ok = true;
    for (const auto& ep : scene.entities()) {
        MeshEntity& e = *ep;
        if (!e.alive || e.is_copy()) continue;   // a copy's mesh is shared and never changes
        MultiresStack& st = e.multires;
        if (!st.locked) {
            std::vector<uint32_t> moved;
            std::vector<Vec3> from;
            uint32_t f0 = 0, f1 = 0;
            unfold(e.mesh, moved, from, f0, f1);
            std::printf("[unfold] mesh %u (no levels): %u folded -> %u, %zu vert(s) moved\n",
                        e.id, f0, f1, moved.size());
            if (!moved.empty()) e.mesh.recompute_normals();
            continue;
        }
        if (!repair_stack(st, e.id)) { all_ok = false; break; }
        // The live mesh is the working level of the repaired stack.
        cascade_to_level(st, e.mesh, st.current_level, nullptr, true);
    }
    return all_ok;
}
