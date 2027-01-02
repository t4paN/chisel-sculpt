#include "sdf.h"
#include "recorder.h"
#include "project_file.h"   // the session recorder keeps a merge's result as a one-mesh project
#include "scene.h"
#include "mesh_entity.h"
#include "part_source.h"
#include <map>
#include "compute.h"
#include "gpu_shaders_generated.h"   // gpu::embedded_shader("sdf_count" / ...)
#include "mc_tables.h"
#include "chisel_debug.h"
#include "remesh.h"          // snap_mesh_to_soup
#include "multires_stack.h"  // coarse splat soup: project_down_to_level, cascade_to_level
#include "input.h"           // kSpecialProjects (Flow / Quad flow shown or hidden)
#include "patch_layout.h"    // Patch layout pattern (special project)
#if defined(CHISEL_LAYOUT_GPU_APP) || defined(CHISEL_LAYOUT_GPU_WEB)
#include "layout_gpu.h"      // its GPU stages (native GL; the web on the app's device)
#endif
#ifdef CHISEL_LAYOUT_GPU_WEB
#include <emscripten.h>
#include <emscripten/fiber.h>
#endif
#include <glad/glad.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <chrono>
#include <array>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <functional>
#include <queue>
#include <algorithm>
#include <limits>
#include <cstdlib>
#include <memory>
#include <atomic>
#ifndef __EMSCRIPTEN__
#include <thread>
#endif

// ============================================================================
//  SDF voxel-merge — GPU-native pooled-soup + generalized winding number.
//
//  Three compute dispatches over flat SSBOs:
//    1. distance splat   (one thread per triangle → unsigned band distance)
//    2. winding sign     (one thread per corner → signed marching-cubes field)
//    3. marching cubes   (one thread per cell → triangle soup, atomic-appended)
//  The only CPU touch is a hash-weld on readback into an indexed Mesh, which is
//  unavoidable because the result must land as a Mesh for scene/undo/export.
//
//  Everything here is one-shot and user-paced (like perform_remesh): allocation
//  and a single readback are fine; the hot-path zero-alloc rules do not apply.
//  All GL resources are created at the top of voxel_merge_selected and freed at
//  the bottom — nothing persists in ComputeState.
// ============================================================================

namespace {

constexpr int   BAND_DILATE = 2;        // splat AABB dilation in cells (band thickness)
constexpr float BAND_FAR     = 1e18f;   // sentinel for off-band corners (atomicMin floor)
constexpr int   GRID_PAD     = 4;       // cells of empty margin so the surface never touches the wall

// ---- Soup gather ----------------------------------------------------------
// Concatenate world-space triangles into one soup. Entities are baked in world
// space (twins are real tris), so no transform.
//   - ADDITIVE part: the current selection, normal winding (unioned).
//   - CUTTER part (subtract only): every unselected (red) committed entity, with
//     each triangle wound backwards. The winding-sign pass sums signed solid
//     angles over the whole soup, so a flipped tri negates its contribution and
//     the cutter's interior reads as "outside" -> it carves the union (A − B)
//     instead of joining it. Distance (unsigned) is winding-agnostic, so the
//     cavity walls still get correct band distances and MC tessellates them.
//     See sdf_sign.wgsl. Cutters are NOT consumed by the merge — the splice only
//     replaces the selection.
// Additive verts are emitted first; `additive_floats` marks the end of the
// additive block in `pos` so the caller can bound the grid to the kept region
// (cutters poking outside it still sum into the winding correctly).
uint32_t gather_soup(const Scene& scene,
                     std::vector<float>&    pos,
                     std::vector<uint32_t>& idx,
                     std::vector<uint32_t>& vcol,  // per-source-vertex colour (white if unpainted)
                     bool&                  any_paint,
                     std::vector<float>&    vdens, // per-source-vertex remesh density (0.5 if unpainted)
                     bool&                  any_density,
                     bool                   subtract,
                     const std::vector<uint32_t>& cutters,   // voxel_merge_cutters
                     uint32_t&              n_additive,
                     uint32_t&              n_cutter,
                     size_t&                additive_floats,
                     std::vector<float>&    soup_uv,   // 6 per tri (zeros when untextured)
                     std::vector<uint32_t>& soup_tex,  // per tri: slot in texs, UINT32_MAX = none
                     std::vector<std::shared_ptr<const MeshTexture>>& texs,
                     std::vector<std::shared_ptr<const MeshTexture>>& ntexs,  // parallel: normal maps, or null
                     std::vector<float>&    soup_nrm)  // 3 per vertex; empty = no normal maps, zero = this one has none
{
    n_additive  = 0;
    n_cutter    = 0;
    any_paint   = false;
    any_density = false;

    auto add_entity = [&](const MeshEntity* e, bool cutter) -> bool {
        if (!e) return false;
        Mesh own;
        const Mesh& m = sculpt_of(*e, own);
        if (m.vertex_count() == 0 || m.indices.empty()) return false;

        // A layered entity contributes what it shows (its layers' composite): a merge of
        // several models flattens their layers into the result's one Base. A single
        // model's layers are carried separately (VoxelMergeJob::layers).
        const bool layered = !m.paint_layers.empty();
        const bool painted = !m.color.empty() || layered;
        if (painted) any_paint = true;
        const bool has_dens = !m.density.empty();
        if (has_dens) any_density = true;

        uint32_t base = (uint32_t)(pos.size() / 3);
        pos.reserve(pos.size() + m.vertex_count() * 3);
        vcol.reserve(vcol.size() + m.vertex_count());
        vdens.reserve(vdens.size() + m.vertex_count());
        for (uint32_t v = 0; v < m.vertex_count(); v++) {
            pos.push_back(m.pos_x[v]);
            pos.push_back(m.pos_y[v]);
            pos.push_back(m.pos_z[v]);
            vcol.push_back(layered ? paint_composite_vertex(m.paint_layers, m.color, v)
                         : (painted && v < m.color.size()) ? m.color[v] : 0xFFFFFFFFu);
            vdens.push_back((has_dens && v < m.density.size()) ? m.density[v] : 0.5f);
        }
        // Textures ride per tri. Cutters carve bare clay into the result, so their
        // textures (if any) stay behind.
        uint32_t slot = UINT32_MAX;
        if (!cutter && m.texture && m.has_uv()) {
            for (slot = 0; slot < texs.size(); slot++)
                if (texs[slot] == m.texture && ntexs[slot] == m.normal_map) break;
            if (slot == texs.size()) { texs.push_back(m.texture); ntexs.push_back(m.normal_map); }
            if (m.normal_map) {
                std::vector<float> own;
                m.map_normals_now(own);
                soup_nrm.resize((size_t)base * 3, 0.0f);
                soup_nrm.insert(soup_nrm.end(), own.begin(), own.end());
            }
        }
        soup_tex.insert(soup_tex.end(), m.tri_count(), slot);
        if (slot != UINT32_MAX) soup_uv.insert(soup_uv.end(), m.uv.begin(), m.uv.end());
        else                    soup_uv.resize(soup_uv.size() + (size_t)m.tri_count() * 6, 0.0f);
        idx.reserve(idx.size() + m.indices.size());
        if (cutter) {
            for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
                idx.push_back(base + m.indices[t + 0]);
                idx.push_back(base + m.indices[t + 2]);
                idx.push_back(base + m.indices[t + 1]);
            }
        } else {
            for (uint32_t i : m.indices) idx.push_back(base + i);
        }
        return true;
    };

    // Additive: the current selection.
    for (uint32_t id : scene.selected_ids())
        if (const MeshEntity* e = scene.find_entity(id); e && !e->cut && add_entity(e, /*cutter=*/false)) n_additive++;
    additive_floats = pos.size();

    // Cutters: the unselected meshes that reach the selection — subtract merge only.
    if (subtract)
        for (uint32_t id : cutters)
            if (add_entity(scene.find_entity(id), /*cutter=*/true)) n_cutter++;
    if (!soup_nrm.empty()) soup_nrm.resize(pos.size(), 0.0f);
    return n_additive + n_cutter;
}

// Coarse soup for the GPU passes (desktop). Every triangle pays for a (2*band+1)^3 box
// in the distance splat (19^3 at R=512), so a 62.9M-tri top level would be ~4e11
// voxel-touches; the grid can't hold anything finer than a voxel anyway. So the splat,
// the winding tree and the thin-skin test read each mesh at the highest level with at
// most ~4 R^2 tris (about one tri per surface voxel), with the top levels' form
// projected down into it (the same inverse Loop a level-down runs, on a copy of the
// stack, so the user's stack and its GPU mirror stay as they are). The snap and the
// paint transfer still read the full top level (VoxelMergeJob::pos/idx), which is
// where the detail finer than a voxel comes back from.
// Only for a mesh shown at its top level: below it, the merge reads what's on screen.
// Same entity order and cutter flip as gather_soup. Returns false when nothing was
// coarsened (the caller then uses the gathered soup for everything, as before).
#if !defined(__EMSCRIPTEN__)
static bool gather_coarse_soup(const Scene& scene, bool subtract,
                               const std::vector<uint32_t>& cutters, int R,
                               std::vector<float>& pos, std::vector<uint32_t>& idx,
                               size_t& additive_floats) {
    const uint64_t target = 4ull * (uint64_t)R * (uint64_t)R;
    bool any = false;
    std::map<const PartSource*, MultiresStack> stacks;      // a shared mesh's levels, filled in once
    std::map<const PartSource*, Mesh> views;                // and its coarse view, in part space
    auto add = [&](const MeshEntity* e, bool cutter) {
        if (!e) return;
        const Mesh& live = e->is_copy() ? e->part->surf : e->mesh;
        if (live.vertex_count() == 0 || live.indices.empty()) return;
        const Mesh* m = &live;
        Mesh view;
        const MultiresStack& st = e->is_copy() ? e->part->rec.multires : e->multires;
        const int L_max = st.base_level + (int)st.disp.size();
        if (st.locked && !st.disp.empty() && st.current_level == L_max &&
            (uint64_t)live.tri_count() > target) {
            int L = L_max;
            uint64_t t = live.tri_count();
            while (L > st.base_level && t > target) { L--; t /= 4; }
            const auto t0 = std::chrono::steady_clock::now();
            auto coarse = [&](Mesh& out) {
                MultiresStack copy = st;                 // projection rewrites disp/frames
                if (e->is_copy()) { Mesh full; cascade_to_level(copy, full, L_max); }   // a shared one is stored without frames
                project_down_to_level(copy, L);
                copy.current_level = L;
                cascade_to_level(copy, out, L);
            };
            if (e->is_copy()) {
                auto [it, fresh] = views.try_emplace(e->part.get());
                if (fresh) coarse(it->second);
                view = it->second;
            } else coarse(view);
            if (view.tri_count() > 0) {
                m = &view;
                any = true;
                std::printf("[sdf] coarse splat soup: entity %u L%d -> L%d, %.2fM -> %.2fM tris (%.0f ms)\n",
                            e->id, L_max, L, (double)live.tri_count() / 1e6,
                            (double)view.tri_count() / 1e6,
                            std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - t0).count());
            }
        }
        const uint32_t base = (uint32_t)(pos.size() / 3);
        for (uint32_t v = 0; v < m->vertex_count(); v++) {
            const Vec3 p = e->is_copy() ? copy_point(e->part_m, m->get_pos(v)) : m->get_pos(v);
            pos.push_back(p.x); pos.push_back(p.y); pos.push_back(p.z);
        }
        if (cutter) {
            for (size_t t = 0; t + 2 < m->indices.size(); t += 3) {
                idx.push_back(base + m->indices[t + 0]);
                idx.push_back(base + m->indices[t + 2]);
                idx.push_back(base + m->indices[t + 1]);
            }
        } else {
            for (uint32_t i : m->indices) idx.push_back(base + i);
        }
    };
    for (uint32_t id : scene.selected_ids())
        if (const MeshEntity* e = scene.find_entity(id); e && !e->cut) add(e, false);
    additive_floats = pos.size();
    if (subtract)
        for (uint32_t id : cutters) add(scene.find_entity(id), true);
    if (!any) { pos.clear(); idx.clear(); additive_floats = 0; }
    return any;
}
#endif

// ---- Fast Winding Number tree ---------------------------------------------
// The winding-sign pass used to be a brute O(band_corners * tris) solid-angle sum:
// every band corner looped over EVERY soup triangle. Replace the per-corner inner
// loop with a Barnes-Hut traversal (Barill et al. 2018, "Fast Winding Numbers for
// Soups and Clouds"): build a median-split BVH over the triangles once on the CPU,
// precompute each node's dipole (order-0) + order-1 aggregates, and per corner
// traverse — a node far from the query (|q-p| > beta*radius) contributes via its
// Taylor expansion; only near leaves are summed exactly. O(corners * log tris).
//
// Per node we store, about an area-weighted expansion point p:
//   g0 = Σ aₜnₜ                         (order-0 area-weighted normal sum)
//   T  = Σ aₜnₜ ⊗ (cₜ - p)              (order-1 tensor; cₜ = tri centroid)
// where aₜnₜ = ½(b-a)×(c-a) is already the area-weighted normal. The winding
// contribution of a far node at query q (d = p-q, r = |d|) is, before /4π:
//   w0 = d·g0 / r³
//   w1 = tr(T)/r³ - 3 (dᵀTd)/r⁵
// (the 0th/1st terms of expanding the Poisson-kernel gradient (x-q)/|x-q|³ about p).
// radius = max |vertex - p| over the subtree, the conservative acceptance bound.
constexpr int   FWN_LEAF = 8;       // tris per leaf below which we stop splitting
constexpr float FWN_BETA = 2.0f;    // far-field acceptance: |q-p| > BETA*radius ⇒ expand

// std430/host-mirrored node (96 bytes; vec4-aligned, no padding holes).
struct FwnNodeGPU {
    float px, py, pz, r;            // expansion point (xyz) + subtree radius (w)
    float g0x, g0y, g0z, _g;       // order-0: Σ area-weighted normals
    float t0x, t0y, t0z, _0;       // T row 0
    float t1x, t1y, t1z, _1;       // T row 1
    float t2x, t2y, t2z, _2;       // T row 2
    int32_t left, right, tri_start, tri_count;  // children (-1 if leaf) / leaf tri range
};
static_assert(sizeof(FwnNodeGPU) == 96, "FwnNode must match the std430 shader struct");

// Build the FWN tree over the soup. `order` is reordered in place into leaf-contiguous
// runs; `nodes` receives the flat tree (root at index 0). One-shot CPU work (allowed
// here — the zero-alloc / no-readback rules are stroke-only).
static void build_fwn_tree(const std::vector<float>& pos, const std::vector<uint32_t>& idx,
                           std::vector<FwnNodeGPU>& nodes, std::vector<uint32_t>& order)
{
    const uint32_t nt = (uint32_t)(idx.size() / 3);
    nodes.clear();
    order.resize(nt);
    if (nt == 0) return;

    // Per-tri centroid + area-weighted normal (an = ½(b-a)×(c-a); |an| = area).
    std::vector<Vec3> cen(nt), an(nt);
    for (uint32_t t = 0; t < nt; t++) {
        uint32_t i0 = idx[3*t], i1 = idx[3*t+1], i2 = idx[3*t+2];
        Vec3 a(pos[3*i0], pos[3*i0+1], pos[3*i0+2]);
        Vec3 b(pos[3*i1], pos[3*i1+1], pos[3*i1+2]);
        Vec3 c(pos[3*i2], pos[3*i2+1], pos[3*i2+2]);
        cen[t] = (a + b + c) * (1.0f/3.0f);
        an[t]  = (b - a).cross(c - a) * 0.5f;
        order[t] = t;
    }

    nodes.reserve(nt / FWN_LEAF * 2 + 8);

    // Recursive median split over order[start,end). Returns the new node's index.
    std::function<int32_t(uint32_t,uint32_t)> build = [&](uint32_t start, uint32_t end) -> int32_t {
        int32_t self = (int32_t)nodes.size();
        nodes.push_back({});                       // reserve slot (children fill it after recursion)

        // Aggregate dipole + order-1 + radius over this range.
        Vec3 g0(0,0,0), wcen(0,0,0);
        double area = 0.0;
        for (uint32_t s = start; s < end; s++) {
            uint32_t t = order[s];
            float at = an[t].length();
            g0   += an[t];
            wcen += cen[t] * at;
            area += at;
        }
        Vec3 p = (area > 0.0) ? wcen * (float)(1.0/area)
                              : [&]{ Vec3 m(0,0,0); for (uint32_t s=start;s<end;s++) m+=cen[order[s]];
                                     return m * (1.0f/(float)(end-start)); }();
        // T = Σ an ⊗ (cen - p); radius = max |vertex - p|.
        float t00=0,t01=0,t02=0, t10=0,t11=0,t12=0, t20=0,t21=0,t22=0;
        float r2 = 0.0f;
        for (uint32_t s = start; s < end; s++) {
            uint32_t t = order[s];
            Vec3 dlt = cen[t] - p, n = an[t];
            t00 += n.x*dlt.x; t01 += n.x*dlt.y; t02 += n.x*dlt.z;
            t10 += n.y*dlt.x; t11 += n.y*dlt.y; t12 += n.y*dlt.z;
            t20 += n.z*dlt.x; t21 += n.z*dlt.y; t22 += n.z*dlt.z;
            for (int k = 0; k < 3; k++) {
                Vec3 v(pos[3*idx[3*t+k]], pos[3*idx[3*t+k]+1], pos[3*idx[3*t+k]+2]);
                r2 = std::max(r2, (v - p).dot(v - p));
            }
        }

        FwnNodeGPU& nd = nodes[self];
        nd.px=p.x; nd.py=p.y; nd.pz=p.z; nd.r=std::sqrt(r2);
        nd.g0x=g0.x; nd.g0y=g0.y; nd.g0z=g0.z; nd._g=0;
        nd.t0x=t00; nd.t0y=t01; nd.t0z=t02; nd._0=0;
        nd.t1x=t10; nd.t1y=t11; nd.t1z=t12; nd._1=0;
        nd.t2x=t20; nd.t2y=t21; nd.t2z=t22; nd._2=0;

        uint32_t count = end - start;
        if (count <= (uint32_t)FWN_LEAF) {         // leaf
            nd.left = nd.right = -1;
            nd.tri_start = (int32_t)start; nd.tri_count = (int32_t)count;
            return self;
        }

        // Split on the longest centroid-extent axis at the median centroid.
        Vec3 clo = cen[order[start]], chi = clo;
        for (uint32_t s = start+1; s < end; s++) {
            Vec3 c = cen[order[s]];
            clo.x=std::min(clo.x,c.x); clo.y=std::min(clo.y,c.y); clo.z=std::min(clo.z,c.z);
            chi.x=std::max(chi.x,c.x); chi.y=std::max(chi.y,c.y); chi.z=std::max(chi.z,c.z);
        }
        Vec3 ext = chi - clo;
        int axis = (ext.x >= ext.y && ext.x >= ext.z) ? 0 : (ext.y >= ext.z ? 1 : 2);
        uint32_t mid = start + count/2;
        std::nth_element(order.begin()+start, order.begin()+mid, order.begin()+end,
            [&](uint32_t a, uint32_t b){ const Vec3& ca=cen[a]; const Vec3& cb=cen[b];
                return (axis==0?ca.x:axis==1?ca.y:ca.z) < (axis==0?cb.x:axis==1?cb.y:cb.z); });

        int32_t L = build(start, mid);
        int32_t Rr = build(mid, end);
        nodes[self].left = L; nodes[self].right = Rr;  // re-index: vector may have realloc'd
        nodes[self].tri_start = nodes[self].tri_count = 0;
        return self;
    };
    build(0, nt);
}

// ---- Shader sources -------------------------------------------------------
// The 5 SDF compute kernels now live as self-contained canonical shaders, embedded at
// build time: shaders/{glsl,wgsl}/sdf_{count,expand,sign,mc,nets}.* — referenced by
// gpu::embedded_shader("<stem>"). The shared GLSL snippets (pt_tri_dist / degenerate /
// band-AABB / linear_gid) that used to be string-concatenated here are inlined into
// each stem (the embedder does no include injection). Loose grid uniforms became an
// anonymous std140 Params UBO at binding 63 (one struct per kernel, below).

// ---- Soup order ---------------------------------------------------------------
// Sort the extracted triangles by their corner positions (18 floats per tri: pos +
// normal x 3; positions alone decide). One-shot, after readback: allowed to allocate.
void sort_soup(std::vector<float>& soup, uint32_t ntri) {
    std::vector<uint32_t> order(ntri);
    for (uint32_t t = 0; t < ntri; t++) order[t] = t;
    const float* f = soup.data();
    std::sort(order.begin(), order.end(), [f](uint32_t a, uint32_t b) {
        const float* pa = f + (size_t)a * 18;
        const float* pb = f + (size_t)b * 18;
        for (int c = 0; c < 3; c++)          // corner c: pos at 6c .. 6c+2
            for (int k = 0; k < 3; k++) {
                const float x = pa[c * 6 + k], y = pb[c * 6 + k];
                if (x != y) return x < y;
            }
        return a < b;                        // identical tris: keep a fixed order anyway
    });
    std::vector<float> out((size_t)ntri * 18);
    for (uint32_t t = 0; t < ntri; t++)
        std::memcpy(&out[(size_t)t * 18], f + (size_t)order[t] * 18, 18 * sizeof(float));
    soup.swap(out);
}

// ---- Hash-weld ------------------------------------------------------------
// Snap each soup vertex to a voxel*1e-3 lattice, dedup by quantized key →
// shared vertices ⇒ watertight indexed mesh. Single CPU touch, O(verts).
struct QKey {
    int64_t x, y, z;
    bool operator==(const QKey& o) const { return x==o.x && y==o.y && z==o.z; }
};
struct QKeyHash {
    size_t operator()(const QKey& k) const {
        // 64-bit splitmix-ish mix of the three lattice coords.
        uint64_t h = 1469598103934665603ull;
        auto mix = [&](int64_t v){ h ^= (uint64_t)v; h *= 1099511628211ull; };
        mix(k.x); mix(k.y); mix(k.z);
        return (size_t)h;
    }
};

void hash_weld(const std::vector<float>& soup,  // 18 floats per tri (pos+nrm x3)
               uint32_t out_tris, float snap, Mesh& out)
{
    out.pos_x.clear(); out.pos_y.clear(); out.pos_z.clear();
    out.norm_x.clear(); out.norm_y.clear(); out.norm_z.clear();
    out.indices.clear();
    out.mask.clear();
    out.indices.reserve(out_tris * 3);

    float inv = 1.0f / snap;
    std::unordered_map<QKey, uint32_t, QKeyHash> table;
    table.reserve(out_tris * 2);

    for (uint32_t t = 0; t < out_tris; t++) {
        for (int v = 0; v < 3; v++) {
            const float* p = &soup[(t * 3 + v) * 6];
            QKey key{ (int64_t)std::llround(p[0]*inv),
                      (int64_t)std::llround(p[1]*inv),
                      (int64_t)std::llround(p[2]*inv) };
            auto it = table.find(key);
            uint32_t vi;
            if (it == table.end()) {
                vi = (uint32_t)out.pos_x.size();
                table.emplace(key, vi);
                out.pos_x.push_back(p[0]);
                out.pos_y.push_back(p[1]);
                out.pos_z.push_back(p[2]);
                out.norm_x.push_back(p[3]);
                out.norm_y.push_back(p[4]);
                out.norm_z.push_back(p[5]);
            } else {
                vi = it->second;
            }
            out.indices.push_back(vi);
        }
    }
}

// ---- Manifold / watertight report ------------------------------------------
// Surfaced after merge so a bad result is visible before printing. A clean
// watertight result has 0 boundary edges, 0 non-manifold edges, 1 component, and no
// flipped edge (its two tris running the same way along it: they face apart).
void manifold_report(const Mesh& m, uint32_t& boundary,
                     uint32_t& nonmanifold, uint32_t& flipped, uint32_t& components)
{
    boundary = nonmanifold = flipped = components = 0;
    uint32_t nt = m.tri_count(), nv = m.vertex_count();
    if (nt == 0 || nv == 0) return;

    auto ekey = [](uint32_t a, uint32_t b) -> uint64_t {
        if (a > b) std::swap(a, b);
        return ((uint64_t)a << 32) | (uint64_t)b;
    };
    struct Uses { uint32_t n = 0; int32_t dir = 0; };   // dir: +1 per low->high run, -1 per high->low
    std::unordered_map<uint64_t, Uses> edge_count;
    edge_count.reserve(nt * 3);
    auto use = [&](uint32_t a, uint32_t b) { Uses& u = edge_count[ekey(a, b)]; u.n++; u.dir += a < b ? 1 : -1; };

    // Union-find over vertices (path-halving + union by size omitted for brevity).
    std::vector<uint32_t> parent(nv);
    for (uint32_t v = 0; v < nv; v++) parent[v] = v;
    std::function<uint32_t(uint32_t)> find = [&](uint32_t x) {
        while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; }
        return x;
    };
    auto unite = [&](uint32_t a, uint32_t b) { parent[find(a)] = find(b); };

    for (uint32_t t = 0; t < nt; t++) {
        uint32_t i0 = m.indices[t*3+0], i1 = m.indices[t*3+1], i2 = m.indices[t*3+2];
        use(i0, i1); use(i1, i2); use(i2, i0);
        unite(i0, i1); unite(i1, i2);
    }
    for (auto& kv : edge_count) {
        if (kv.second.n == 1)        boundary++;
        else if (kv.second.n > 2)    nonmanifold++;
        else if (kv.second.dir != 0) flipped++;
    }

    std::unordered_set<uint32_t> roots;
    std::vector<char> used(nv, 0);
    for (uint32_t i : m.indices) used[i] = 1;
    for (uint32_t v = 0; v < nv; v++) if (used[v]) roots.insert(find(v));
    components = (uint32_t)roots.size();
}

// ---- Dust -----------------------------------------------------------------
// A tip thinner than a voxel comes out of the grid as loose beads of a few tris, and the
// relax shrinks each to a point or a flat sliver, some past flat and inside out: nothing to
// see or sculpt, but the next tool finds a broken piece there. Drops every separate piece
// under a voxel across with no body left (a thousandth of a voxel's volume); a small bead
// that kept its shape stays. Returns how many. The whole mesh is never dropped.
uint32_t drop_dust(Mesh& m, float voxel)
{
    const uint32_t nv = m.vertex_count(), nt = m.tri_count();
    if (nv == 0 || nt == 0) return 0;
    std::vector<uint32_t> parent(nv);
    for (uint32_t v = 0; v < nv; v++) parent[v] = v;
    auto find = [&](uint32_t x) {
        while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; }
        return x;
    };
    for (uint32_t t = 0; t < nt; t++) {
        parent[find(m.indices[t*3])]   = find(m.indices[t*3+1]);
        parent[find(m.indices[t*3+1])] = find(m.indices[t*3+2]);
    }
    struct Box { Vec3 lo = Vec3(1e30f, 1e30f, 1e30f), hi = Vec3(-1e30f, -1e30f, -1e30f); double vol = 0.0; };
    std::unordered_map<uint32_t, Box> pieces;
    for (uint32_t v = 0; v < nv; v++) {
        Box& b = pieces[find(v)];
        b.lo = Vec3(std::min(b.lo.x, m.pos_x[v]), std::min(b.lo.y, m.pos_y[v]), std::min(b.lo.z, m.pos_z[v]));
        b.hi = Vec3(std::max(b.hi.x, m.pos_x[v]), std::max(b.hi.y, m.pos_y[v]), std::max(b.hi.z, m.pos_z[v]));
    }
    auto small = [&](const Box& b) { return (b.hi - b.lo).length() < voxel; };
    if (pieces.size() < 2) return 0;
    for (uint32_t t = 0; t < nt; t++) {
        Box& b = pieces[find(m.indices[t*3])];
        if (!small(b)) continue;
        const Vec3 p = m.get_pos(m.indices[t*3]) - b.lo;   // from its own corner: a float keeps the digits
        b.vol += (double)p.dot((m.get_pos(m.indices[t*3+1]) - b.lo).cross(m.get_pos(m.indices[t*3+2]) - b.lo)) / 6.0;
    }
    std::unordered_set<uint32_t> dust;
    for (const auto& kv : pieces)
        if (small(kv.second) && kv.second.vol < 0.001 * (double)voxel * voxel * voxel) dust.insert(kv.first);
    if (dust.empty() || dust.size() == pieces.size()) return 0;

    std::vector<uint32_t> to(nv, UINT32_MAX);
    uint32_t n = 0;
    for (uint32_t v = 0; v < nv; v++) {
        if (dust.count(find(v))) continue;
        to[v] = n;
        m.pos_x[n] = m.pos_x[v]; m.pos_y[n] = m.pos_y[v]; m.pos_z[n] = m.pos_z[v];
        m.norm_x[n] = m.norm_x[v]; m.norm_y[n] = m.norm_y[v]; m.norm_z[n] = m.norm_z[v];
        n++;
    }
    for (auto* a : { &m.pos_x, &m.pos_y, &m.pos_z, &m.norm_x, &m.norm_y, &m.norm_z }) a->resize(n);
    const bool quads = m.quad_diag.size() == nt;
    uint32_t k = 0;
    for (uint32_t t = 0; t < nt; t++) {
        if (to[m.indices[t*3]] == UINT32_MAX) continue;
        for (int c = 0; c < 3; c++) m.indices[k*3+c] = to[m.indices[t*3+c]];
        if (quads) m.quad_diag[k] = m.quad_diag[t];
        k++;
    }
    m.indices.resize((size_t)k * 3);
    if (quads) m.quad_diag.resize(k);
    return (uint32_t)dust.size();
}

// ---- Off-band sign flood fill --------------------------------------------
// The winding pass signs only band corners (|f| < band_far) with ±dist; off-band
// corners come back marked |f| == band_far. Each connected off-band region
// touches the band on exactly one side, so its sign is well-defined: multi-source
// BFS from the signed band corners propagates the inside/outside bit into the
// bulk. Off-band corners become ±band_far with the correct sign, so MC never
// produces a false crossing at the band boundary. O(corners).
void flood_fill_sign(std::vector<float>& field, uint32_t R, float band_far) {
    int R1 = (int)R + 1;
    int64_t N = (int64_t)R1 * R1 * R1;
    const float known_thresh = band_far * 0.5f;  // band corners are |f| << band_far

    std::vector<uint8_t> known((size_t)N, 0);
    std::vector<int32_t> work;
    work.reserve((size_t)N / 4 + 16);
    for (int64_t c = 0; c < N; c++) {
        if (std::fabs(field[c]) < known_thresh) { known[c] = 1; work.push_back((int32_t)c); }
    }

    auto decode = [&](int64_t c, int& i, int& j, int& k) {
        i = (int)(c % R1); j = (int)((c / R1) % R1); k = (int)(c / ((int64_t)R1 * R1));
    };
    // Index-based worklist (BFS order irrelevant: each region is sign-uniform).
    for (size_t head = 0; head < work.size(); head++) {
        int64_t c = work[head];
        float s = (field[c] < 0.0f) ? -band_far : band_far;
        int i, j, k; decode(c, i, j, k);
        const int di[6] = {1,-1,0,0,0,0};
        const int dj[6] = {0,0,1,-1,0,0};
        const int dk[6] = {0,0,0,0,1,-1};
        for (int n = 0; n < 6; n++) {
            int ni = i+di[n], nj = j+dj[n], nk = k+dk[n];
            if (ni<0||ni>=R1||nj<0||nj>=R1||nk<0||nk>=R1) continue;
            int64_t nc = ni + (int64_t)R1*(nj + (int64_t)R1*nk);
            if (known[nc]) continue;
            known[nc] = 1;
            field[nc] = s;                 // inherit the touching band side's sign
            work.push_back((int32_t)nc);
        }
    }
    // Any region never reached (no band neighbour at all) defaults to outside.
    for (int64_t c = 0; c < N; c++)
        if (!known[c]) field[c] = band_far;
}

// The same answer without the flood, for any surface that closes: walk each row of
// corners from the padded wall (outside) and give the off-band ones the last band
// sign passed. The flood took 2 s of frozen window on a 385^3 grid and 5.4 s on 513^3.
// Then the proof: an off-band corner agreeing with all six neighbours, everywhere,
// means each off-band region has one sign and it's the one its band side has, which is
// what the flood finds. A surface that leaks (open edges) fails it somewhere; then the
// flood decides, as it always did. It only trusts band corners, and those aren't touched.
void fill_off_band_sign(std::vector<float>& field, uint32_t R, float band_far) {
    const size_t S = (size_t)R + 1;
    const float known_thresh = band_far * 0.5f;
    // Any pair a[i], b[i] of neighbours with opposite signs, not both in the band?
    auto clash = [known_thresh](const float* a, const float* b, size_t n) {
        uint32_t bad = 0;
        for (size_t i = 0; i < n; i++)
            bad |= (uint32_t)((std::fabs(a[i]) >= known_thresh) | (std::fabs(b[i]) >= known_thresh))
                 & (uint32_t)((a[i] < 0.0f) != (b[i] < 0.0f));
        return bad != 0;
    };
    for (size_t k = 0; k < S; k++)
        for (size_t j = 0; j < S; j++) {
            float* row = &field[S * (j + S * k)];
            float s = band_far;
            for (size_t i = 0; i < S; i++) {
                if (std::fabs(row[i]) < known_thresh) s = row[i] < 0.0f ? -band_far : band_far;
                else row[i] = s;
            }
            if (clash(row, row + 1, S - 1) || (j && clash(row, row - S, S)) || (k && clash(row, row - S * S, S))) {
                std::printf("[sdf] the surface has gaps: inside and outside worked out by the slower flood\n");
                flood_fill_sign(field, R, band_far);
                return;
            }
        }
}

// ---- Thin skin wrap ---------------------------------------------------------
// Some imports (AI-generated GLBs) are closed, correctly wound films squeezed flat,
// 4-8x thinner than a voxel at the top resolution. The winding number is right, but
// its "inside" is so thin that hardly any grid corner lands in it, so the sign says
// outside nearly everywhere and the model vanishes. No sign test can fix that: the
// grid has nothing to resolve.
//
// So ignore the sign and find the air instead. Corners further than `t` from the
// surface are air only if a path of such corners reaches the grid wall; everything
// else is solid, sealed pockets included. A 6-connected step across a surface always
// lands within one voxel of it, so with t >= 1 voxel the flood can't slip through,
// and holes narrower than about 2t close by themselves. Every sign change is then
// between reached air (d > t) and a blocked corner (d <= t), which puts the skin on
// d = t: a closed shell about 2t thick.
// Needs t < band (true distance up to the skin) and t < GRID_PAD voxels.
void wrap_thin_skin(std::vector<float>& field, uint32_t R, float t, float band_far) {
    const int R1 = (int)R + 1;
    const size_t N = (size_t)R1 * R1 * R1;
    const float SENT = band_far * 0.5f;

    std::vector<uint8_t> air(N, 0);
    std::vector<int32_t> work;
    work.reserve(N / 4 + 16);
    for (int k = 0; k < R1; k++)
    for (int j = 0; j < R1; j++)
    for (int i = 0; i < R1; i++) {
        if (i != 0 && i != R1-1 && j != 0 && j != R1-1 && k != 0 && k != R1-1) continue;
        const size_t c = (size_t)i + (size_t)R1 * ((size_t)j + (size_t)R1 * k);
        if (std::fabs(field[c]) > t) { air[c] = 1; work.push_back((int32_t)c); }
    }
    for (size_t head = 0; head < work.size(); head++) {
        const int64_t c = work[head];
        const int i = (int)(c % R1), j = (int)((c / R1) % R1), k = (int)(c / ((int64_t)R1 * R1));
        const int di[6] = {1,-1,0,0,0,0};
        const int dj[6] = {0,0,1,-1,0,0};
        const int dk[6] = {0,0,0,0,1,-1};
        for (int n = 0; n < 6; n++) {
            const int ni = i+di[n], nj = j+dj[n], nk = k+dk[n];
            if (ni<0||ni>=R1||nj<0||nj>=R1||nk<0||nk>=R1) continue;
            const size_t nc = (size_t)ni + (size_t)R1 * ((size_t)nj + (size_t)R1 * nk);
            if (air[nc] || std::fabs(field[nc]) <= t) continue;
            air[nc] = 1;
            work.push_back((int32_t)nc);
        }
    }
    for (size_t c = 0; c < N; c++) {
        const float d = std::fabs(field[c]);
        if (d >= SENT) field[c] = air[c] ? band_far : -band_far;
        else           field[c] = air[c] ? d - t : -std::fabs(d - t);
    }
}

// The shell above is a ball round every point of the source, so every bump has swelled
// and every crease filled. Taking the same distance back along the normals undoes that:
// the shell's convex curves all have a radius of at least t, so a drop shorter than t
// can't fold them, and its creases only open. Everything moves at once, as one vert
// moving alone by a few triangle sizes would fold its fan. A crease narrower than 2t
// stays bridged: the flood sealed it, and this only moves the skin.
// Pinned verts keep their x (the mirror seam); the rest stay at x >= seam_tol if that's > 0.
void settle_wrap(Mesh& m, float drop, const std::vector<uint8_t>* pinned, float seam_tol) {
    m.build_adjacency();
    m.recompute_normals();
    const uint32_t vc = m.vertex_count();
    for (uint32_t v = 0; v < vc; v++) {
        Vec3 n(m.norm_x[v], m.norm_y[v], m.norm_z[v]);
        const float l = n.length();
        if (l <= 1e-12f) continue;
        const Vec3 q = m.get_pos(v);
        Vec3 c = q - n * (drop / l);
        if (pinned && v < (uint32_t)pinned->size() && (*pinned)[v]) c.x = q.x;
        else if (seam_tol > 0.0f) c.x = std::max(seam_tol, c.x);
        m.pos_x[v] = c.x; m.pos_y[v] = c.y; m.pos_z[v] = c.z;
    }
}

// ---- Band-limited field smoothing (anti-pimple) -----------------------------
// The distance field is exact AT grid corners but trilinear between them, so the
// zero level set carries a lattice-frequency scallop — the "pimples" visible on
// merge output. The relax can't remove them: it deliberately reprojects every
// vertex back onto that (lumpy) iso-surface. Fix them at the source: a couple of
// gentle Jacobi blur passes over the in-band field corners flattens 1–3-voxel
// bumps while leaving the overall form (many-voxel wavelengths) essentially
// untouched. Everything downstream wins — the extractor sees a smoother surface,
// the relax reprojects onto it, and the cross-field Hessian gets cleaner
// directions. Off-band ±BAND_FAR sentinels are left alone and excluded from the
// averages (mixing one in would swamp a genuine distance).
// Mild global shrink (mean-curvature-flow style) is sub-voxel at these settings.
static void smooth_field_band(std::vector<float>& f, uint32_t R, float band_far,
                              int passes, float blend)
{
    const int R1 = (int)R + 1;
    const float SENT = band_far * 0.5f;      // |f| >= SENT ⇒ off-band sentinel
    std::vector<float> src;
    for (int p = 0; p < passes; p++) {
        src = f;
        for (int k = 0; k < R1; k++)
        for (int j = 0; j < R1; j++)
        for (int i = 0; i < R1; i++) {
            const size_t c = (size_t)i + (size_t)R1 * ((size_t)j + (size_t)R1 * k);
            const float fc = src[c];
            if (std::fabs(fc) >= SENT) continue;
            float acc = fc; int cnt = 1;
            auto tap = [&](int ii, int jj, int kk) {
                if (ii < 0 || ii >= R1 || jj < 0 || jj >= R1 || kk < 0 || kk >= R1) return;
                const float v = src[(size_t)ii + (size_t)R1 * ((size_t)jj + (size_t)R1 * kk)];
                if (std::fabs(v) >= SENT) return;
                acc += v; cnt++;
            };
            tap(i+1,j,k); tap(i-1,j,k);
            tap(i,j+1,k); tap(i,j-1,k);
            tap(i,j,k+1); tap(i,j,k-1);
            f[c] = fc + (acc / (float)cnt - fc) * blend;
        }
    }
}

// ---- Tangential relaxation toward the iso-surface --------------------------
// Trilinearly sample the signed MC field (read back to CPU) at a world point.
// Corner (i,j,k) index = i + S*(j + S*k), S = R+1 — matches the MC shader.
float sample_field(const std::vector<float>& f, const SdfGrid& g, Vec3 p) {
    float gx = (p.x - g.origin.x) / g.voxel;
    float gy = (p.y - g.origin.y) / g.voxel;
    float gz = (p.z - g.origin.z) / g.voxel;
    float maxc = (float)g.R - 1e-4f;          // keep i+1 in [0, R]
    gx = std::min(std::max(gx, 0.0f), maxc);
    gy = std::min(std::max(gy, 0.0f), maxc);
    gz = std::min(std::max(gz, 0.0f), maxc);
    uint32_t i = (uint32_t)gx, j = (uint32_t)gy, k = (uint32_t)gz;
    float fx = gx - i, fy = gy - j, fz = gz - k;
    uint32_t S = g.R + 1;

    // Gather the 8 cell corners. Off-band corners carry the ±BAND_FAR sentinel
    // (set by fill_off_band_sign). Left raw, one such corner would swamp the
    // trilinear blend with a ~1e18 value and fling the relax reprojection off to
    // infinity. Replace each sentinel with a finite, sign-preserving stand-in —
    // the largest genuine |distance| in this stencil (a real band value), or a
    // 1-voxel floor if the whole cell is off-band — so the sample stays bounded
    // and the inside/outside sign is still correct. In-band corners (all MC and
    // the normal relax case ever touch) pass through unchanged, so the blend is
    // bit-identical to before whenever no sentinel is present.
    float c[8] = {
        f[ i   + S*( j    + S* k   )], f[(i+1) + S*( j    + S* k   )],
        f[ i   + S*((j+1) + S* k   )], f[(i+1) + S*((j+1) + S* k   )],
        f[ i   + S*( j    + S*(k+1))], f[(i+1) + S*( j    + S*(k+1))],
        f[ i   + S*((j+1) + S*(k+1))], f[(i+1) + S*((j+1) + S*(k+1))],
    };
    const float SENTINEL = BAND_FAR * 0.5f;
    float maxmag = 0.0f;
    for (float v : c) if (std::fabs(v) < SENTINEL) maxmag = std::max(maxmag, std::fabs(v));
    float fill = (maxmag > 0.0f) ? maxmag : g.voxel;   // floor: cell is wholly off-band
    for (float& v : c) if (std::fabs(v) >= SENTINEL) v = (v < 0.0f ? -fill : fill);

    // c[idx], idx = ii + 2*jj + 4*kk  (ii/jj/kk ∈ {0,1} select corner+0/+1 on x/y/z)
    auto CC = [&](int ii, int jj, int kk) { return c[ii + 2*jj + 4*kk]; };
    float c00 = CC(0,0,0)*(1-fx) + CC(1,0,0)*fx;
    float c10 = CC(0,1,0)*(1-fx) + CC(1,1,0)*fx;
    float c01 = CC(0,0,1)*(1-fx) + CC(1,0,1)*fx;
    float c11 = CC(0,1,1)*(1-fx) + CC(1,1,1)*fx;
    float c0 = c00*(1-fy) + c10*fy;
    float c1 = c01*(1-fy) + c11*fy;
    return c0*(1-fz) + c1*fz;
}

// ---- Pattern report ----------------------------------------------------------
// The yardsticks every mesh pattern is judged by. Console only; runs once per merge.
//
// NEEDLESS POLES. On a closed shell, the sum of (6 - valence) over its verts is
// always 6 * Euler characteristic: 12 on a ball, 0 on a donut. So a ball must keep
// 12 units of pole and a donut none; anything past that the mesher could have
// avoided. A 5/7 pair costs 2 units, so the excess / 2 = needless pairs.
//
// GRAIN. Each regular vert (6 edges) gets the 6-way direction of its edges (mod 60
// degrees) and is compared with its regular neighbours. "agree" is the mean of
// cos(6 * difference): 1 = one coherent grid, 0 = directions at random. "kinks" is the
// share of neighbour pairs more than 10 degrees apart (CHISEL_KINK_DEG): the seams
// between grid patches.
// (A patch count by flood fill was tried: it hinged on the tolerance, 349 patches at
// 2 degrees and 174 at 4 on the same mesh, because curved grain bends gradually.)
static float env_float(const char* name, float def);   // defined below, with the other dev hooks

void report_pattern_stats(const Mesh& m) {
    const uint32_t nv = m.vertex_count();
    const size_t nt = m.indices.size() / 3;
    if (nv == 0 || nt == 0) return;
    const auto t0 = std::chrono::steady_clock::now();

    // Unique edges with their tri count (1 = open rim).
    std::vector<uint64_t> half; half.reserve(nt * 3);
    for (size_t t = 0; t < nt; t++)
        for (int k = 0; k < 3; k++) {
            uint32_t a = m.indices[t*3 + k], b = m.indices[t*3 + (k + 1) % 3];
            if (a > b) std::swap(a, b);
            half.push_back(((uint64_t)a << 32) | b);
        }
    std::sort(half.begin(), half.end());
    std::vector<uint32_t> ea, eb; std::vector<uint8_t> eopen;
    for (size_t i = 0; i < half.size();) {
        size_t j = i; while (j < half.size() && half[j] == half[i]) j++;
        ea.push_back((uint32_t)(half[i] >> 32)); eb.push_back((uint32_t)half[i]);
        eopen.push_back(j - i == 1);
        i = j;
    }
    const size_t ne = ea.size();

    std::vector<uint32_t> val(nv, 0); std::vector<uint8_t> rim(nv, 0);
    for (size_t e = 0; e < ne; e++) {
        val[ea[e]]++; val[eb[e]]++;
        if (eopen[e]) rim[ea[e]] = rim[eb[e]] = 1;
    }

    // Shells (union-find over edges) and each one's Euler characteristic.
    std::vector<uint32_t> uf(nv);
    for (uint32_t v = 0; v < nv; v++) uf[v] = v;
    auto find = [&](uint32_t x) { while (uf[x] != x) { uf[x] = uf[uf[x]]; x = uf[x]; } return x; };
    for (size_t e = 0; e < ne; e++) { uint32_t a = find(ea[e]), b = find(eb[e]); if (a != b) uf[a] = b; }
    std::unordered_map<uint32_t, int64_t> chi;      // root -> V - E + F
    std::unordered_map<uint32_t, int64_t> defect;   // root -> sum |6 - valence|
    std::unordered_map<uint32_t, bool>    open;
    for (uint32_t v = 0; v < nv; v++) {
        if (val[v] == 0) continue;
        uint32_t r = find(v);
        chi[r] += 1;
        defect[r] += std::abs(6 - (int)val[v]);
        if (rim[v]) open[r] = true;
    }
    for (size_t e = 0; e < ne; e++) chi[find(ea[e])] -= 1;
    for (size_t t = 0; t < nt; t++) chi[find(m.indices[t*3])] += 1;

    uint32_t poles = 0, used = 0;
    for (uint32_t v = 0; v < nv; v++) if (val[v]) { used++; if (val[v] != 6 && !rim[v]) poles++; }
    int64_t forced = 0, excess = 0, chi_sum = 0; int closed = 0, opened = 0;
    for (auto& kv : chi) {
        if (open.count(kv.first)) { opened++; continue; }
        closed++;
        chi_sum += kv.second;
        forced += std::llabs(6 * kv.second);
        excess += defect[kv.first] - std::llabs(6 * kv.second);
    }

    // Grain: 6-way direction per regular interior vert, in its own tangent frame.
    std::vector<uint32_t> off(nv + 1, 0), nb(ne * 2);
    for (size_t e = 0; e < ne; e++) { off[ea[e] + 1]++; off[eb[e] + 1]++; }
    for (uint32_t v = 0; v < nv; v++) off[v + 1] += off[v];
    { std::vector<uint32_t> fill(off.begin(), off.end() - 1);
      for (size_t e = 0; e < ne; e++) { nb[fill[ea[e]]++] = eb[e]; nb[fill[eb[e]]++] = ea[e]; } }

    std::vector<Vec3> e1(nv), e2(nv), dir(nv);
    std::vector<uint8_t> reg(nv, 0);
    double hex_sum = 0.0; uint32_t nreg = 0;
    for (uint32_t v = 0; v < nv; v++) {
        if (val[v] != 6 || rim[v]) continue;
        Vec3 n(m.norm_x[v], m.norm_y[v], m.norm_z[v]);
        if (n.length() < 1e-6f) continue;
        n = n.normalized();
        Vec3 seed = (std::fabs(n.x) < 0.9f) ? Vec3(1,0,0) : Vec3(0,1,0);
        Vec3 a = n.cross(seed).normalized(), b = n.cross(a);
        Vec3 p(m.pos_x[v], m.pos_y[v], m.pos_z[v]);
        double zx = 0.0, zy = 0.0;
        for (uint32_t k = off[v]; k < off[v + 1]; k++) {
            uint32_t w = nb[k];
            Vec3 d = Vec3(m.pos_x[w], m.pos_y[w], m.pos_z[w]) - p;
            double th = std::atan2((double)d.dot(b), (double)d.dot(a));
            zx += std::cos(6.0 * th); zy += std::sin(6.0 * th);
        }
        double phi = std::atan2(zy, zx) / 6.0;
        e1[v] = a; e2[v] = b;
        dir[v] = a * (float)std::cos(phi) + b * (float)std::sin(phi);
        reg[v] = 1; nreg++;
        hex_sum += std::sqrt(zx*zx + zy*zy) / 6.0;   // 1 = edges exactly 60 deg apart
    }

    static const float kink_deg = env_float("CHISEL_KINK_DEG", 10.0f);
    const double tol = kink_deg * 3.14159265358979 / 180.0;
    const double sixty = 3.14159265358979 / 3.0;
    double agree_sum = 0.0; uint32_t npairs = 0, kinks = 0;
    for (size_t e = 0; e < ne; e++) {
        uint32_t v = ea[e], w = eb[e];
        if (!reg[v] || !reg[w]) continue;
        // w's direction seen in v's frame (projecting is enough between neighbours).
        double tv = std::atan2((double)dir[v].dot(e2[v]), (double)dir[v].dot(e1[v]));
        double tw = std::atan2((double)dir[w].dot(e2[v]), (double)dir[w].dot(e1[v]));
        double d = std::remainder(tw - tv, sixty);        // into [-30, 30] degrees
        agree_sum += std::cos(6.0 * d); npairs++;
        if (std::fabs(d) > tol) kinks++;
    }

    std::printf("[sdf-pattern] %u verts, %d closed shell(s) (chi sum %lld)%s, poles %u (%.1f%%), forced %lld units, needless pairs %lld\n",
                used, closed, (long long)chi_sum,
                opened ? " + open shell(s), not scored" : "",
                poles, used ? 100.0 * poles / used : 0.0, (long long)forced, (long long)(excess / 2));
    std::printf("[sdf-pattern] grain: regular %.1f%%, hex %.3f, agree %.3f, kinks %.1f%% (>%.0f deg), %.0f ms\n",
                used ? 100.0 * nreg / used : 0.0, nreg ? hex_sum / nreg : 0.0,
                npairs ? agree_sum / npairs : 0.0, npairs ? 100.0 * kinks / npairs : 0.0, kink_deg,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

// ---- Cross-field flow (quad-remesher-style edge alignment + pole placement) -
// The relax below evens triangle SIZES but leaves edge FLOW arbitrary: MC/SN
// inherit grid-diagonal directions, with irregular vertices (poles) scattered
// everywhere. Real quad remeshers get their look from a smoothed 4-RoSy cross
// field aligned to principal curvature — edges follow the form (rings around
// limbs, lines along ridges) and poles migrate to the field's singularities at
// curvature concentrations. We own the SIGNED FIELD the surface came from, so
// principal directions are exact Hessian eigenvectors of the SDF — no noisy
// mesh-based curvature estimation. The smoothed field then (a) steers an
// alignment force inside relax_to_field (vertices drift tangentially until
// their 1-ring edges hug the cross axes; every pass still reprojects onto the
// zero level set, so shape and watertightness are untouched by construction)
// and (b) a valence-flip pass consolidates the leftover irregular vertices.
struct CrossField {
    std::vector<Vec3>  dir;   // unit principal-curvature direction, in the tangent plane
    std::vector<Vec3>  nrm;   // unit field gradient (surface normal) at build time
    std::vector<float> conf;  // anisotropy confidence [0,1) — 0 = umbilic/flat, no say
    // Symmetry: 4 = a cross (quads: the two principal directions are both axes),
    // 6 = three axes 60 degrees apart (a triangle grid looks the same after a 60
    // degree turn). A triangle grid can't line up with a cross everywhere, so the
    // 4-way field measured no better than no field at all for triangles (stage 1).
    int rosy = 4;
};

// Principal curvature direction per vertex from the SDF Hessian: the shape
// operator restricted to the tangent plane is S = (P H P)/|∇f| (P = I − nnᵀ);
// its eigenvectors are the principal directions and |κ1−κ2| (the anisotropy)
// says how meaningful they are. All from 19 trilinear field samples per vertex.
void build_cross_field(const Mesh& m, const std::vector<float>& field,
                       const SdfGrid& grid, CrossField& cf, int rosy = 4) {
    cf.rosy = rosy;
    // 6-way: which principal direction becomes an axis matters (90 degrees is not a
    // multiple of 60, so only one of them can be). Default: the one that bends most,
    // so rows run round a limb. CHISEL_FIELD6_AXIS=1 takes the flatter one (rows along it).
    static const int axis6 = (int)env_float("CHISEL_FIELD6_AXIS", 0.0f);
    uint32_t nv = m.vertex_count();
    cf.dir.assign(nv, Vec3(0,0,0));
    cf.nrm.assign(nv, Vec3(0,0,0));
    cf.conf.assign(nv, 0.0f);

    const float h = grid.voxel;             // Hessian step: full voxel for stability
    std::vector<float> aniso(nv, 0.0f);
    double aniso_sum = 0.0; uint32_t aniso_n = 0;

    for (uint32_t v = 0; v < nv; v++) {
        Vec3 p(m.pos_x[v], m.pos_y[v], m.pos_z[v]);
        auto S = [&](float dx, float dy, float dz) {
            return sample_field(field, grid, Vec3(p.x+dx, p.y+dy, p.z+dz));
        };
        float f0  = S(0,0,0);
        float fxp = S( h,0,0), fxm = S(-h,0,0);
        float fyp = S(0, h,0), fym = S(0,-h,0);
        float fzp = S(0,0, h), fzm = S(0,0,-h);

        Vec3 g((fxp-fxm)/(2*h), (fyp-fym)/(2*h), (fzp-fzm)/(2*h));
        float gl = g.length();
        if (gl < 1e-9f) continue;           // degenerate gradient: leave conf 0
        Vec3 n = g * (1.0f/gl);
        cf.nrm[v] = n;

        float ih2 = 1.0f/(h*h);
        float hxx = (fxp - 2*f0 + fxm)*ih2;
        float hyy = (fyp - 2*f0 + fym)*ih2;
        float hzz = (fzp - 2*f0 + fzm)*ih2;
        float hxy = (S( h, h,0) - S( h,-h,0) - S(-h, h,0) + S(-h,-h,0))*(0.25f*ih2);
        float hxz = (S( h,0, h) - S( h,0,-h) - S(-h,0, h) + S(-h,0,-h))*(0.25f*ih2);
        float hyz = (S(0, h, h) - S(0, h,-h) - S(0,-h, h) + S(0,-h,-h))*(0.25f*ih2);
        auto Hmul = [&](const Vec3& u) {
            return Vec3(hxx*u.x + hxy*u.y + hxz*u.z,
                        hxy*u.x + hyy*u.y + hyz*u.z,
                        hxz*u.x + hyz*u.y + hzz*u.z);
        };

        // Orthonormal tangent basis (seed off the smallest normal component).
        Vec3 seed = (std::fabs(n.x) <= std::fabs(n.y) && std::fabs(n.x) <= std::fabs(n.z))
                    ? Vec3(1,0,0) : (std::fabs(n.y) <= std::fabs(n.z) ? Vec3(0,1,0) : Vec3(0,0,1));
        Vec3 e1 = n.cross(seed).normalized();
        Vec3 e2 = n.cross(e1);

        // 2x2 shape operator in the tangent basis; eigen-direction analytically.
        float a = e1.dot(Hmul(e1)) / gl;
        float b = e1.dot(Hmul(e2)) / gl;
        float c = e2.dot(Hmul(e2)) / gl;
        float th = 0.5f * std::atan2(2.0f*b, a - c);
        // th's eigenvector has the larger SIGNED curvature; it bends most when a + c >= 0.
        if (rosy == 6 && ((a + c < 0.0f) != (axis6 == 1))) th += 1.57079633f;
        cf.dir[v]  = (e1 * std::cos(th) + e2 * std::sin(th)).normalized();
        aniso[v]   = std::sqrt((a-c)*(a-c) + 4.0f*b*b);   // |κ1 − κ2|
        aniso_sum += aniso[v]; aniso_n++;
    }

    // Self-normalizing confidence: aniso/(aniso + mean). Flat/spherical regions
    // (sphere: aniso≡0) get ~0 and the whole system degrades to today's relax.
    float mean = (aniso_n > 0) ? (float)(aniso_sum / aniso_n) : 0.0f;
    if (mean > 1e-12f)
        for (uint32_t v = 0; v < nv; v++)
            cf.conf[v] = aniso[v] / (aniso[v] + mean);
}

// Graph paper: a 4-way cross along the world axes. At each vert, the world axis
// lying flattest in the surface (smallest |n . axis|) is projected into the tangent
// plane; the cross's other arm is the axis turned 90 degrees about the normal. Full
// confidence everywhere and no smoothing: the point is a grid laid over the model,
// whatever its shape. (Stage 3 of the patterns spec: does the Pattern row switch the look?)
void build_graph_field(const Mesh& m, const std::vector<float>& field,
                       const SdfGrid& grid, CrossField& cf) {
    cf.rosy = 4;
    const uint32_t nv = m.vertex_count();
    cf.dir.assign(nv, Vec3(1,0,0));
    cf.nrm.assign(nv, Vec3(0,0,0));
    cf.conf.assign(nv, 0.95f);
    const float h = 0.5f * grid.voxel;
    for (uint32_t v = 0; v < nv; v++) {
        const Vec3 p(m.pos_x[v], m.pos_y[v], m.pos_z[v]);
        Vec3 g(sample_field(field,grid,Vec3(p.x+h,p.y,p.z)) - sample_field(field,grid,Vec3(p.x-h,p.y,p.z)),
               sample_field(field,grid,Vec3(p.x,p.y+h,p.z)) - sample_field(field,grid,Vec3(p.x,p.y-h,p.z)),
               sample_field(field,grid,Vec3(p.x,p.y,p.z+h)) - sample_field(field,grid,Vec3(p.x,p.y,p.z-h)));
        const float gl = g.length();
        if (gl < 1e-12f) { cf.conf[v] = 0.0f; continue; }
        const Vec3 n = g * (1.0f / gl);
        cf.nrm[v] = n;
        const float ax = std::fabs(n.x), ay = std::fabs(n.y), az = std::fabs(n.z);
        Vec3 a = (ax <= ay && ax <= az) ? Vec3(1,0,0) : (ay <= az ? Vec3(0,1,0) : Vec3(0,0,1));
        Vec3 t = a - n * a.dot(n);
        const float tl = t.length();
        if (tl < 1e-6f) { cf.conf[v] = 0.0f; continue; }
        cf.dir[v] = t * (1.0f / tl);
    }
}

// Jacobi 4-RoSy smoothing (extrinsic, Instant-Meshes style): each vertex
// re-averages its neighbours' directions, each first rotated to the best of the
// 4 cross-symmetric representatives, plus a confidence-weighted anchor to its
// own curvature direction. Singularities (poles) migrate out of confident
// anisotropic regions and settle where curvature concentrates — that IS the
// quad-remesher pole placement, emerging from smoothing rather than any
// explicit placement step.
void smooth_cross_field(const Mesh& m, CrossField& cf, int iters) {
    uint32_t nv = m.vertex_count();
    if (nv == 0) return;

    // Unique 1-ring neighbours (same construction as relax_to_field).
    std::vector<std::vector<uint32_t>> nbr(nv);
    {
        std::vector<std::unordered_set<uint32_t>> sets(nv);
        for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
            uint32_t a = m.indices[t], b = m.indices[t+1], c = m.indices[t+2];
            sets[a].insert(b); sets[a].insert(c);
            sets[b].insert(a); sets[b].insert(c);
            sets[c].insert(a); sets[c].insert(b);
        }
        for (uint32_t v = 0; v < nv; v++) nbr[v].assign(sets[v].begin(), sets[v].end());
    }

    const float LAMBDA_DATA = 1.0f;          // curvature-anchor weight
    std::vector<Vec3> dir0 = cf.dir;         // the anchor: unsmoothed curvature dirs
    std::vector<Vec3> next(nv);

    for (int it = 0; it < iters; it++) {
        for (uint32_t v = 0; v < nv; v++) {
            Vec3 n = cf.nrm[v];
            Vec3 d = cf.dir[v];
            if (n.length() < 0.5f || d.length() < 0.5f) { next[v] = d; continue; }

            // Pick the 4-RoSy representative of `x` closest to d (candidates
            // x, n×x and their negations — sign folds into the dot test).
            // 6-RoSy: x turned about n by the multiple of 60 degrees nearest d.
            auto rosy_match = [&](Vec3 x) -> Vec3 {
                if (cf.rosy == 6) {
                    Vec3 dp = n.cross(d);
                    float th = std::atan2(x.dot(dp), x.dot(d));
                    float k = std::round(th / 1.04719755f);
                    float r = -k * 1.04719755f;
                    return x * std::cos(r) + n.cross(x) * std::sin(r);
                }
                Vec3 y = n.cross(x);
                float dx = d.dot(x), dy = d.dot(y);
                Vec3 best = (std::fabs(dx) >= std::fabs(dy)) ? x : y;
                float s   = (std::fabs(dx) >= std::fabs(dy)) ? dx : dy;
                return (s < 0.0f) ? best * -1.0f : best;
            };

            Vec3 acc = rosy_match(dir0[v]) * (LAMBDA_DATA * cf.conf[v]);
            for (uint32_t u : nbr[v]) {
                Vec3 du = cf.dir[u];
                du = du - n * du.dot(n);              // transport into v's tangent plane
                if (du.dot(du) < 1e-12f) continue;
                acc += rosy_match(du.normalized()) * (0.25f + 0.75f * cf.conf[u]);
            }
            acc = acc - n * acc.dot(n);
            float al = acc.length();
            next[v] = (al > 1e-9f) ? acc * (1.0f/al) : d;
        }
        cf.dir.swap(next);
    }
}

static float env_float(const char* name, float def) {
    const char* e = std::getenv(name);
    return e ? (float)std::atof(e) : def;
}

// Even out the marching-cubes triangulation WITHOUT losing shape. Each pass
// moves a vertex toward its 1-ring centroid but only in the tangent plane (the
// normal component, taken from the SDF gradient, is stripped), then snaps the
// residual back onto the field's zero level set. Plain (Laplacian) smoothing
// deflates the form because it moves vertices off-surface; constraining to the
// tangent plane + reprojecting keeps every vertex exactly on the merged surface
// while the triangles spread to uniform spacing. Self-contained — reuses the
// field we already built; no perform_remesh (which would mirror-symmetrise).
// `pinned` (optional): verts flagged 1 are held fixed across every pass. Used by
// the mirror path to lock the x=0 seam loop so the two halves stay weldable.
// `even_area`: weight neighbours by owned surface so tris at poles match the rest.
// `flow` (optional): smoothed cross field; adds a confidence-weighted tangential
// force snapping each 1-ring edge onto its nearest cross axis, so the edge flow
// follows curvature (the quad-remesher look) while the reprojection keeps every
// vertex exactly on the surface.
void relax_to_field(Mesh& m, const std::vector<float>& field,
                    const SdfGrid& grid, int iters, float lambda,
                    const std::vector<uint8_t>* pinned = nullptr,
                    const CrossField* flow = nullptr,
                    bool even_area = false) {
    uint32_t nv = m.vertex_count();
    if (nv == 0 || m.indices.empty() || iters <= 0) return;

    // Unique 1-ring neighbours from the triangle list.
    std::vector<std::vector<uint32_t>> nbr(nv);
    {
        std::vector<std::unordered_set<uint32_t>> sets(nv);
        for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
            uint32_t a = m.indices[t], b = m.indices[t+1], c = m.indices[t+2];
            sets[a].insert(b); sets[a].insert(c);
            sets[b].insert(a); sets[b].insert(c);
            sets[c].insert(a); sets[c].insert(b);
        }
        for (uint32_t v = 0; v < nv; v++) nbr[v].assign(sets[v].begin(), sets[v].end());
    }

    float h = 0.5f * grid.voxel;              // central-difference step for the gradient
    std::vector<float> nx(nv), ny(nv), nz(nv);
    std::vector<float> aw;                    // even_area: surface each vert owns (sum of its tris)
    if (even_area) aw.resize(nv);

    for (int it = 0; it < iters; it++) {
        if (even_area) {
            std::fill(aw.begin(), aw.end(), 0.0f);
            for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
                uint32_t i0 = m.indices[t], i1 = m.indices[t+1], i2 = m.indices[t+2];
                Vec3 p0(m.pos_x[i0], m.pos_y[i0], m.pos_z[i0]);
                Vec3 p1(m.pos_x[i1], m.pos_y[i1], m.pos_z[i1]);
                Vec3 p2(m.pos_x[i2], m.pos_y[i2], m.pos_z[i2]);
                float a = (p1-p0).cross(p2-p0).length();        // 2x area; only ratios matter
                aw[i0] += a; aw[i1] += a; aw[i2] += a;
            }
        }
        for (uint32_t v = 0; v < nv; v++) {
            const std::vector<uint32_t>& N = nbr[v];
            Vec3 p(m.pos_x[v], m.pos_y[v], m.pos_z[v]);
            if (N.empty()) { nx[v]=p.x; ny[v]=p.y; nz[v]=p.z; continue; }

            // Seam vert (mirror path): relax it as a 1D curve in the x=0 plane —
            // average only its seam neighbours, force x=0, reproject onto the
            // surface using the in-plane (x-stripped) gradient. Evens the seam
            // spacing so the first interior row isn't pulled into slivers, while
            // staying exactly on the mirror plane (self-mapped partner preserved).
            if (pinned && (*pinned)[v]) {
                Vec3 c(0,0,0); int cnt = 0;
                for (uint32_t u : N) if ((*pinned)[u]) { c += Vec3(m.pos_x[u],m.pos_y[u],m.pos_z[u]); cnt++; }
                if (cnt == 0) { nx[v]=p.x; ny[v]=p.y; nz[v]=p.z; continue; }
                Vec3 pn = p + (c * (1.0f/(float)cnt) - p) * lambda;
                pn.x = 0.0f;
                Vec3 g(0.0f,
                    sample_field(field,grid,Vec3(pn.x,pn.y+h,pn.z)) - sample_field(field,grid,Vec3(pn.x,pn.y-h,pn.z)),
                    sample_field(field,grid,Vec3(pn.x,pn.y,pn.z+h)) - sample_field(field,grid,Vec3(pn.x,pn.y,pn.z-h)));
                float gl = g.length();
                if (gl > 1e-12f) { Vec3 n = g*(1.0f/gl); pn = pn - n*sample_field(field,grid,pn); pn.x = 0.0f; }
                nx[v]=pn.x; ny[v]=pn.y; nz[v]=pn.z;
                continue;
            }

            // Plain neighbour average packs the tris at a 5-edge vert tight and
            // spreads those at a 7-edge vert wide (they owned 0.56x / 1.42x the average
            // surface; equal tris would give 0.83x / 1.17x). So weight each neighbour
            // by the surface it owns, squared: a vert is drawn toward neighbours that
            // have too much and lets go of those with too little. Squared because the
            // plain weight settled only halfway there. Moving tris toward the mean
            // area directly was tried too; it blew up under the Jacobi update.
            Vec3 c(0,0,0);
            if (even_area) {
                float ws = 0.0f;
                for (uint32_t u : N) {
                    float wu = aw[u] * aw[u];
                    c += Vec3(m.pos_x[u], m.pos_y[u], m.pos_z[u]) * wu; ws += wu;
                }
                c = (ws > 1e-30f) ? c * (1.0f / ws) : p;
            } else {
                for (uint32_t u : N) c += Vec3(m.pos_x[u], m.pos_y[u], m.pos_z[u]);
                c = c * (1.0f / (float)N.size());
            }
            Vec3 d = c - p;                    // umbrella (uniform-Laplacian) vector

            // Surface normal from the SDF gradient (central differences).
            Vec3 grad(
                sample_field(field,grid,Vec3(p.x+h,p.y,p.z)) - sample_field(field,grid,Vec3(p.x-h,p.y,p.z)),
                sample_field(field,grid,Vec3(p.x,p.y+h,p.z)) - sample_field(field,grid,Vec3(p.x,p.y-h,p.z)),
                sample_field(field,grid,Vec3(p.x,p.y,p.z+h)) - sample_field(field,grid,Vec3(p.x,p.y,p.z-h)));
            float gl = grad.length();
            Vec3 pn;
            if (gl > 1e-12f) {
                Vec3 n = grad * (1.0f / gl);
                Vec3 dt = d - n * d.dot(n);     // tangential component only
                pn = p + dt * lambda;
                // Cross-field alignment: pull each 1-ring edge's tangential part
                // onto its nearest cross axis (keep the along-axis component,
                // cancel the across). Confidence-weighted, so umbilic regions
                // (sphere) feel nothing and behave exactly as before.
                if (flow && flow->conf[v] > 0.02f) {
                    Vec3 a1 = flow->dir[v];
                    a1 = a1 - n * a1.dot(n);
                    float a1l = a1.length();
                    if (a1l > 1e-6f) {
                        a1 = a1 * (1.0f/a1l);
                        Vec3 a2 = n.cross(a1);
                        Vec3 al(0,0,0);
                        if (flow->rosy == 6) {
                            // Three axes 60 degrees apart; each edge is pulled onto
                            // the one it is nearest (sign folds into the dot).
                            const Vec3 ax[3] = { a1, a1 * 0.5f + a2 * 0.8660254f,
                                                 a1 * -0.5f + a2 * 0.8660254f };
                            for (uint32_t u : N) {
                                Vec3 e(m.pos_x[u]-p.x, m.pos_y[u]-p.y, m.pos_z[u]-p.z);
                                Vec3 et = e - n * e.dot(n);
                                int bi = 0; float bf = et.dot(ax[0]);
                                for (int k = 1; k < 3; k++) {
                                    float f = et.dot(ax[k]);
                                    if (std::fabs(f) > std::fabs(bf)) { bf = f; bi = k; }
                                }
                                al += (ax[bi] * bf - et);
                            }
                        } else
                        for (uint32_t u : N) {
                            Vec3 e(m.pos_x[u]-p.x, m.pos_y[u]-p.y, m.pos_z[u]-p.z);
                            Vec3 et = e - n * e.dot(n);
                            float f1 = et.dot(a1), f2 = et.dot(a2);
                            Vec3 tgt = (std::fabs(f1) >= std::fabs(f2)) ? a1 * f1 : a2 * f2;
                            al += (tgt - et);
                        }
                        constexpr float MU = 0.5f;   // alignment strength (× conf)
                        pn += al * (MU * flow->conf[v] / (float)N.size());
                    }
                }
                pn = pn - n * sample_field(field, grid, pn);  // reproject onto zero level set
            } else {
                pn = p + d * lambda;            // no usable gradient — fall back to plain move
            }
            nx[v]=pn.x; ny[v]=pn.y; nz[v]=pn.z;
        }
        m.pos_x = nx; m.pos_y = ny; m.pos_z = nz;   // Jacobi update (all verts move together)
    }
}

// ---- Valence-targeting edge flips ------------------------------------------
// How badly edge x-y sits against the field: 0 = on an axis, 1 = halfway between
// two (e.g. 30 degrees off on a 6-way field). Read in each end's tangent frame and
// averaged. Used to steer flips that leave the pole count unchanged (stage 2b):
// a field that only nudges points measured no effect on the grain, because the
// grain is which edges exist, and only the flips decide that.
float field_misalign(const Mesh& m, const CrossField& f, uint32_t x, uint32_t y) {
    const Vec3 e(m.pos_x[y]-m.pos_x[x], m.pos_y[y]-m.pos_y[x], m.pos_z[y]-m.pos_z[x]);
    float s = 0.0f;
    for (uint32_t v : { x, y }) {
        const Vec3 n = f.nrm[v], d = f.dir[v];
        const Vec3 et = e - n * e.dot(n);
        if (n.length() < 0.5f || d.length() < 0.5f || et.dot(et) < 1e-24f) { s += 0.5f; continue; }
        const float th = std::atan2(et.dot(n.cross(d)), et.dot(d));
        s += 0.5f * (1.0f - std::cos((float)f.rosy * th));
    }
    return 0.5f * s;
}

// Rotate interior edges toward the regular valence (6 interior / 4 on the seam
// boundary) so irregular vertices consolidate into few, well-placed poles
// instead of MC's scatter. Flips move NO vertices — positions (and thus the
// mirror partner map) are untouched; watertightness is preserved by the same
// guards the iso remesher uses (existing-edge check ⇒ no non-manifold fuse,
// normal agreement ⇒ no fold-over). Greedy sweeps over a sorted edge list with
// a staleness re-check, table rebuilt per sweep (one-shot op, allocation fine).
// Flow's start line on a whole model: its row of points, flagged per vert. While set,
// the flips and the pole walk never flip an edge between two of them, so the row stays
// one edge loop through the clean-up (it may wiggle; it doesn't break). Set around
// those calls only.
const std::vector<uint8_t>* g_pin = nullptr;
inline bool pinned_edge(uint32_t a, uint32_t b) {
    return g_pin && a < g_pin->size() && b < g_pin->size() && (*g_pin)[a] && (*g_pin)[b];
}

uint32_t flip_valence(Mesh& m, const std::vector<uint8_t>* seam, int sweeps = 3,
                      const CrossField* steer = nullptr) {
    uint32_t nv = m.vertex_count();
    // steer: also take flips that leave the valence energy unchanged when the new
    // diagonal lines up with the field by at least this much (on the 0..1 scale of
    // field_misalign). Each such flip lowers total misalignment, so sweeps end.
    static const float MARGIN  = env_float("CHISEL_FLIP_MARGIN", 0.1f);
    static const float STRETCH = env_float("CHISEL_POLE_Q", 2.5f);   // as the pole walk
    static const int   SEAM_W  = (int)env_float("CHISEL_SEAM_WEIGHT", 2.0f);
    uint32_t flips_total = 0;
    auto ekey = [](uint32_t a, uint32_t b) -> uint64_t {
        if (a > b) std::swap(a, b);
        return ((uint64_t)a << 32) | (uint64_t)b;
    };
    auto target = [&](uint32_t v) -> int { return (seam && (*seam)[v]) ? 4 : 6; };

    for (int sweep = 0; sweep < sweeps; sweep++) {
        // Edge -> its (up to 2) incident tris, + per-vertex valence (edge count).
        std::unordered_map<uint64_t, std::pair<int32_t,int32_t>> etab;
        etab.reserve(m.indices.size());
        for (uint32_t t = 0; t * 3 + 2 < m.indices.size(); t++) {
            uint32_t i0=m.indices[t*3], i1=m.indices[t*3+1], i2=m.indices[t*3+2];
            uint64_t ks[3] = { ekey(i0,i1), ekey(i1,i2), ekey(i2,i0) };
            for (uint64_t k : ks) {
                auto it = etab.find(k);
                if (it == etab.end()) etab.emplace(k, std::make_pair((int32_t)t, -1));
                else if (it->second.second < 0) it->second.second = (int32_t)t;
            }
        }
        std::vector<int> val(nv, 0);
        for (auto& kv : etab) {
            val[(uint32_t)(kv.first >> 32)]++;
            val[(uint32_t)(kv.first & 0xffffffffu)]++;
        }
        // Deterministic order (map iteration isn't).
        std::vector<uint64_t> keys; keys.reserve(etab.size());
        for (auto& kv : etab) if (kv.second.second >= 0) keys.push_back(kv.first);
        std::sort(keys.begin(), keys.end());

        uint32_t flips = 0;
        for (uint64_t k : keys) {
            auto& tt = etab[k];
            uint32_t a = (uint32_t)(k >> 32), b = (uint32_t)(k & 0xffffffffu);
            uint32_t t0 = (uint32_t)tt.first, t1 = (uint32_t)tt.second;
            // Staleness: an earlier flip this sweep may have rewritten t0/t1.
            auto has_edge = [&](uint32_t t) {
                int hit = 0;
                for (int i = 0; i < 3; i++) {
                    uint32_t w = m.indices[t*3+i];
                    if (w == a || w == b) hit++;
                }
                return hit == 2;
            };
            if (!has_edge(t0) || !has_edge(t1)) continue;

            auto other = [&](uint32_t t) -> uint32_t {
                for (int i = 0; i < 3; i++) {
                    uint32_t w = m.indices[t*3+i];
                    if (w != a && w != b) return w;
                }
                return 0xFFFFFFFFu;
            };
            uint32_t c = other(t0);
            uint32_t d = other(t1);
            if (c == d || c == 0xFFFFFFFFu || d == 0xFFFFFFFFu) continue;
            if (etab.count(ekey(c, d))) continue;          // edge exists ⇒ flip = non-manifold
            if (pinned_edge(a, b)) continue;               // keeps the start line's row

            // Valence energy Σ(val−target)² over the four corners, before vs after.
            // A seam vert counts double: reflected, its defect doubles (half-valence 3
            // = a full 4, two 5s fused) and it stands for one vert, not a mirrored pair,
            // so the full mesh's energy is 2 x (sum over the half, seam weighted 2).
            // At weight 1, pushing a seam 4 off as a 5 beside it scored as a wash and the
            // seam kept a column of pinched 4s and 8s (2026-11-27).
            auto E = [&](int va,int vb,int vc,int vd) {
                auto s=[&](int x,uint32_t v){int e=x-target(v);return e*e*((seam && (*seam)[v]) ? SEAM_W : 1);};
                return s(va,a)+s(vb,b)+s(vc,c)+s(vd,d);
            };
            if (val[a] <= 3 || val[b] <= 3) continue;      // never drop below valence 3
            const int e_new = E(val[a]-1, val[b]-1, val[c]+1, val[d]+1), e_old = E(val[a],val[b],val[c],val[d]);
            if (e_new > e_old) continue;
            if (e_new == e_old) {
                if (!steer) continue;
                if (seam && (*seam)[c] && (*seam)[d]) continue;   // no edge in the mirror plane
                if (field_misalign(m, *steer, a, b) - field_misalign(m, *steer, c, d) < MARGIN) continue;
                Vec3 qa(m.pos_x[a],m.pos_y[a],m.pos_z[a]), qb(m.pos_x[b],m.pos_y[b],m.pos_z[b]);
                Vec3 qc(m.pos_x[c],m.pos_y[c],m.pos_z[c]), qd(m.pos_x[d],m.pos_y[d],m.pos_z[d]);
                if ((qd-qc).dot(qd-qc) > STRETCH * (qb-qa).dot(qb-qa)) continue;   // no long new edge
            }

            // Geometric guard: both new tris must agree with the old pair's
            // orientation (no fold-over) and be non-degenerate.
            Vec3 pa(m.pos_x[a],m.pos_y[a],m.pos_z[a]), pb(m.pos_x[b],m.pos_y[b],m.pos_z[b]);
            Vec3 pc(m.pos_x[c],m.pos_y[c],m.pos_z[c]), pd(m.pos_x[d],m.pos_y[d],m.pos_z[d]);
            // t0 wound (a,b,c)-equivalent, t1 (b,a,d)-equivalent by construction.
            Vec3 n_old = (pb-pa).cross(pc-pa) + (pa-pb).cross(pd-pb);
            Vec3 n0 = (pa-pc).cross(pd-pc);                // new tri (c,a,d)
            Vec3 n1 = (pb-pd).cross(pc-pd);                // new tri (d,b,c)
            float area_eps = 1e-12f * n_old.dot(n_old) + 1e-30f;
            if (n0.dot(n_old) <= 0.0f || n1.dot(n_old) <= 0.0f) continue;
            if (n0.dot(n0) < area_eps || n1.dot(n1) < area_eps) continue;

            // Apply: rewrite the two tris across the c–d diagonal, orientation-
            // consistent with the originals (derivation: t0=(a,b,c), t1=(b,a,d)
            // ⇒ new (c,a,d) and (d,b,c) share d→c / c→d opposed half-edges).
            // Preserve t0's actual rotation start? Not needed — winding parity is
            // all that matters and (c,a,d)/(d,b,c) keep it for any rotation of t0/t1.
            bool t0_fwd = false;                            // does t0 wind a→b (vs b→a)?
            for (int i = 0; i < 3; i++)
                if (m.indices[t0*3+i] == a && m.indices[t0*3+(i+1)%3] == b) t0_fwd = true;
            uint32_t A = t0_fwd ? a : b, B = t0_fwd ? b : a;
            // With t0 winding A→B (opposite vert c) and t1 winding B→A (opposite d):
            m.indices[t0*3+0]=c; m.indices[t0*3+1]=A; m.indices[t0*3+2]=d;
            m.indices[t1*3+0]=d; m.indices[t1*3+1]=B; m.indices[t1*3+2]=c;

            val[a]--; val[b]--; val[c]++; val[d]++;
            etab.erase(k);
            etab.emplace(ekey(c,d), std::make_pair((int32_t)t0,(int32_t)t1));
            flips++;
        }
        flips_total += flips;
        if (flips == 0) break;
    }
    return flips_total;
}

// ---- Pole reduction: drift, meet, cancel -----------------------------------
// flip_valence stops at the first local minimum, which on MC output leaves about
// a quarter of the verts irregular. Nearly all of them are 5-7 pairs: a pair has
// no net charge, so nothing about the shape asks for it, yet no single flip that
// lowers the valence energy can remove it. One flip can MOVE a pair a step at no
// cost though, and two pairs that meet cancel (or fuse into one). So: let pairs
// walk on a coin toss until they meet. Steering the walk was tried and dropped:
// toward flat ground (Hessian curvature) and toward opposite charge (a screened
// potential) both ended with MORE poles than the plain coin toss.
// The floor is about 8%: MC lays the surface out in patches whose triangle rows
// run different ways, and the poles left over are the borders between patches.
// No walk removes those; that takes re-laying the verts along one direction field.
// A vert takes part in one flip per round and its neighbourhood is re-relaxed
// onto the field before the next, so the guards always see settled geometry.
// Vertex count never changes. Seam verts (mirror path) stay put and no flip may
// lay an edge along the mirror plane, as the reflection would double it.
struct PoleStats { uint32_t before = 0, after = 0, flips = 0; int rounds = 0; };

PoleStats reduce_poles(Mesh& m, const std::vector<float>& field, const SdfGrid& grid,
                       const std::vector<uint8_t>* seam, int max_rounds,
                       const CrossField* steer = nullptr) {
    PoleStats st;
    const uint32_t nv = m.vertex_count();
    const uint32_t nt = (uint32_t)(m.indices.size() / 3);
    if (nv == 0 || nt == 0) return st;

    static const float WALK_P  = env_float("CHISEL_POLE_P", 0.5f);   // coin toss for a level step
    static const float STRETCH = env_float("CHISEL_POLE_Q", 2.5f);   // new edge^2 / old edge^2 cap
    // steer: among level steps the coin allowed, prefer the one whose new edge lines
    // up with the field (score falls by FW x the alignment gained). Real gains (dE < 0)
    // still always win: dE moves in steps of 2, the field term stays within +-FW.
    static const float FW = env_float("CHISEL_WALK_FIELD", 1.0f);

    auto ekey = [](uint32_t a, uint32_t b) -> uint64_t {
        if (a > b) std::swap(a, b);
        return ((uint64_t)a << 32) | (uint64_t)b;
    };
    auto is_seam = [&](uint32_t v) { return seam && (*seam)[v] != 0; };
    auto target  = [&](uint32_t v) -> int { return is_seam(v) ? 4 : 6; };
    // Seam verts weigh double in the energy (see flip_valence): a pinched seam 4 or 8
    // pushed off the seam as a 5 or 7 beside it is then a real gain, not a coin toss.
    static const int SEAM_W = (int)env_float("CHISEL_SEAM_WEIGHT", 2.0f);
    auto w = [&](uint32_t v) -> int { return is_seam(v) ? SEAM_W : 1; };

    // Edge -> its two tris, and each vert's neighbours. Both kept exact through
    // every flip (flip_valence lets them go stale and skips; here a stale entry
    // would stall a walking pair).
    std::unordered_map<uint64_t, std::pair<int32_t,int32_t>> etab;
    etab.reserve((size_t)nt * 2);
    std::vector<std::vector<uint32_t>> nb(nv);
    for (uint32_t t = 0; t < nt; t++) {
        for (int i = 0; i < 3; i++) {
            uint32_t a = m.indices[t*3+i], b = m.indices[t*3+(i+1)%3];
            auto ins = etab.emplace(ekey(a,b), std::make_pair((int32_t)t, -1));
            if (ins.second) { nb[a].push_back(b); nb[b].push_back(a); }
            else if (ins.first->second.second < 0) ins.first->second.second = (int32_t)t;
        }
    }
    std::vector<int> val(nv);
    for (uint32_t v = 0; v < nv; v++) {
        val[v] = (int)nb[v].size();
        if (val[v] != target(v)) st.before++;
    }

    auto P = [&](uint32_t v) { return Vec3(m.pos_x[v], m.pos_y[v], m.pos_z[v]); };
    auto other = [&](uint32_t t, uint32_t a, uint32_t b) -> uint32_t {
        for (int i = 0; i < 3; i++) {
            uint32_t x = m.indices[t*3+i];
            if (x != a && x != b) return x;
        }
        return 0xFFFFFFFFu;
    };
    auto coin = [](uint64_t k, uint32_t round) -> float {       // deterministic per edge+round
        uint64_t x = k * 0x9E3779B97F4A7C15ull + (uint64_t)round * 0xBF58476D1CE4E5B9ull;
        x ^= x >> 31; x *= 0x94D049BB133111EBull; x ^= x >> 29;
        return (float)(x & 0xFFFFFFu) * (1.0f / 16777216.0f);
    };

    std::vector<uint32_t> stamp(nv, 0), rstamp(nv, 0);
    std::vector<uint32_t> moved, ring;
    const float h = 0.5f * grid.voxel;

    for (uint32_t round = 1; round <= (uint32_t)max_rounds; round++) {
        uint32_t flips = 0;
        moved.clear();

        for (uint32_t v = 0; v < nv; v++) {
            if (val[v] == target(v) || stamp[v] == round) continue;

            // Best flip around v: the edges at v (lower it) and the edges facing it
            // (raise it). Score = valence energy first, curvature-weighted energy second.
            bool   have = false;
            float  best_score = 0.0f;
            uint32_t ba = 0, bb = 0, bc = 0, bd = 0, bt0 = 0, bt1 = 0;
            auto consider = [&](uint32_t a, uint32_t b) {
                auto it = etab.find(ekey(a, b));
                if (it == etab.end() || it->second.second < 0) return;      // seam/boundary edge
                uint32_t t0 = (uint32_t)it->second.first, t1 = (uint32_t)it->second.second;
                uint32_t c = other(t0, a, b), d = other(t1, a, b);
                if (c == d || c == 0xFFFFFFFFu || d == 0xFFFFFFFFu) return;
                if (stamp[a] == round || stamp[b] == round ||
                    stamp[c] == round || stamp[d] == round) return;
                // Never make a valence-3 vert (a vert inside a tri; 2 on the seam half).
                if (val[a] - 1 < (is_seam(a) ? 3 : 4) || val[b] - 1 < (is_seam(b) ? 3 : 4)) return;
                if (is_seam(c) && is_seam(d)) return;                       // edge in the mirror plane
                if (pinned_edge(a, b)) return;                              // the start line's row
                int ea = val[a]-target(a), eb = val[b]-target(b);
                int ec = val[c]-target(c), ed = val[d]-target(d);
                int   dE = w(a)*(1 - 2*ea) + w(b)*(1 - 2*eb) + w(c)*(1 + 2*ec) + w(d)*(1 + 2*ed);
                if (dE > 0) return;
                float toss = coin(ekey(a, b), round);
                if (dE == 0 && toss >= WALK_P) return;
                float score = (float)dE + toss;         // dE is whole, toss < 1: a real gain always wins
                if (steer && dE == 0)
                    score -= FW * (field_misalign(m, *steer, a, b) - field_misalign(m, *steer, c, d));
                if (have && score >= best_score) return;
                if (etab.count(ekey(c, d))) return;                         // would fuse two sheets
                Vec3 pa = P(a), pb = P(b), pc = P(c), pd = P(d);
                // A level step must not stretch: it only shuffles the pair along.
                if (dE == 0 && (pd-pc).dot(pd-pc) > STRETCH * (pb-pa).dot(pb-pa)) return;
                bool fwd = false;                                            // does t0 wind a->b?
                for (int i = 0; i < 3; i++)
                    if (m.indices[t0*3+i] == a && m.indices[t0*3+(i+1)%3] == b) fwd = true;
                uint32_t A = fwd ? a : b, B = fwd ? b : a;
                Vec3 pA = fwd ? pa : pb, pB = fwd ? pb : pa;
                Vec3 n_old = (pB-pA).cross(pc-pA) + (pA-pB).cross(pd-pB);
                Vec3 n0 = (pA-pc).cross(pd-pc);                              // new tri (c,A,d)
                Vec3 n1 = (pB-pd).cross(pc-pd);                              // new tri (d,B,c)
                float area_eps = 1e-12f * n_old.dot(n_old) + 1e-30f;
                if (n0.dot(n_old) <= 0.0f || n1.dot(n_old) <= 0.0f) return;
                if (n0.dot(n0) < area_eps || n1.dot(n1) < area_eps) return;
                have = true; best_score = score;
                ba = A; bb = B; bc = c; bd = d; bt0 = t0; bt1 = t1;
            };
            for (uint32_t u : nb[v]) {
                consider(v, u);
                auto it = etab.find(ekey(v, u));
                if (it == etab.end()) continue;
                consider(u, other((uint32_t)it->second.first, v, u));
                if (it->second.second >= 0)
                    consider(u, other((uint32_t)it->second.second, v, u));
            }
            if (!have) continue;

            // Flip A-B to c-d. Old t0=(A,B,c), t1=(B,A,d); new t0=(c,A,d), t1=(d,B,c).
            // B-c moves from t0 to t1 and A-d from t1 to t0; the other two stay.
            m.indices[bt0*3+0]=bc; m.indices[bt0*3+1]=ba; m.indices[bt0*3+2]=bd;
            m.indices[bt1*3+0]=bd; m.indices[bt1*3+1]=bb; m.indices[bt1*3+2]=bc;
            etab.erase(ekey(ba, bb));
            etab.emplace(ekey(bc, bd), std::make_pair((int32_t)bt0, (int32_t)bt1));
            auto retri = [&](uint32_t x, uint32_t y, uint32_t from, uint32_t to) {
                auto& e = etab[ekey(x, y)];
                if (e.first == (int32_t)from) e.first = (int32_t)to;
                else if (e.second == (int32_t)from) e.second = (int32_t)to;
            };
            retri(bb, bc, bt0, bt1);
            retri(ba, bd, bt1, bt0);
            auto drop = [&](uint32_t x, uint32_t y) {
                auto& L = nb[x];
                for (size_t i = 0; i < L.size(); i++)
                    if (L[i] == y) { L[i] = L.back(); L.pop_back(); break; }
            };
            drop(ba, bb); drop(bb, ba);
            nb[bc].push_back(bd); nb[bd].push_back(bc);
            val[ba]--; val[bb]--; val[bc]++; val[bd]++;
            stamp[ba] = stamp[bb] = stamp[bc] = stamp[bd] = round;
            moved.push_back(ba); moved.push_back(bb); moved.push_back(bc); moved.push_back(bd);
            flips++;
        }

        st.rounds = (int)round;
        if (flips == 0) break;
        st.flips += flips;

        // Settle the flipped verts and their neighbours back onto the field
        // (tangential umbrella + reprojection, same move as relax_to_field).
        ring.clear();
        for (uint32_t x : moved) {
            if (rstamp[x] != round) { rstamp[x] = round; ring.push_back(x); }
            for (uint32_t u : nb[x])
                if (rstamp[u] != round) { rstamp[u] = round; ring.push_back(u); }
        }
        for (int it = 0; it < 2; it++) {
            for (uint32_t x : ring) {
                if (is_seam(x) || nb[x].empty()) continue;
                Vec3 p = P(x), c(0,0,0);
                for (uint32_t u : nb[x]) c += P(u);
                Vec3 dlt = c * (1.0f / (float)nb[x].size()) - p;
                Vec3 g(
                    sample_field(field,grid,Vec3(p.x+h,p.y,p.z)) - sample_field(field,grid,Vec3(p.x-h,p.y,p.z)),
                    sample_field(field,grid,Vec3(p.x,p.y+h,p.z)) - sample_field(field,grid,Vec3(p.x,p.y-h,p.z)),
                    sample_field(field,grid,Vec3(p.x,p.y,p.z+h)) - sample_field(field,grid,Vec3(p.x,p.y,p.z-h)));
                float gl = g.length();
                if (gl < 1e-12f) continue;
                Vec3 n = g * (1.0f / gl);
                Vec3 pn = p + (dlt - n * dlt.dot(n)) * 0.5f;
                pn = pn - n * sample_field(field, grid, pn);
                m.pos_x[x] = pn.x; m.pos_y[x] = pn.y; m.pos_z[x] = pn.z;
            }
        }
    }

    for (uint32_t v = 0; v < nv; v++)
        if (val[v] != target(v)) st.after++;
    return st;
}

// ---- Flow: re-lay the surface on one field-aligned triangle grid -------------
// Pattern "Flow" (sdf-patterns stage 4). Every other pattern only nudges MC's
// points, and nudging can't change which way the triangle rows run: the rows
// are the topology. Flow throws MC's points away and lays a fresh triangle grid
// that follows one smooth 6-way direction field over the whole model:
//   1. direction field (6-way: a triangle grid looks the same after 60 degrees),
//   2. position field (where each grid point sits, agreed between neighbours),
//   3. extraction (MC verts landing on the same grid point merge; neighbouring
//      grid points become edges; closed triplets become triangles),
//   4. repair small holes, snap onto the SDF, then the usual flips + pole walk,
//      which clear the grid's dislocations (5/7 pairs where a row is squeezed in).
// Both fields are solved coarse to fine: from a random start, plain smoothing
// leaves whirlpools that never dissolve (12.6k singular faces on a cube vs 24
// with the hierarchy). The grid is laid 3.3 MC edges apart and split twice: closer,
// too few MC points share a grid point to agree on it and the result tears. Written from the
// published idea (field-aligned meshing), prototype in sdf-patterns-harness/.
namespace flow {

constexpr float kC6[6] = { 1.0f, 0.5f, -0.5f, -1.0f, -0.5f, 0.5f };
constexpr float kS6[6] = { 0.0f, 0.8660254f, 0.8660254f, 0.0f, -0.8660254f, -0.8660254f };

inline Vec3 unit(Vec3 v) { float l = v.length(); return l > 1e-30f ? v * (1.0f / l) : v; }
inline Vec3 tang(Vec3 x, Vec3 n) { return x - n * x.dot(n); }
inline float coin(uint64_t k) {
    uint64_t x = k * 0x9E3779B97F4A7C15ull;
    x ^= x >> 31; x *= 0x94D049BB133111EBull; x ^= x >> 29;
    return (float)(x & 0xFFFFFFu) * (1.0f / 16777216.0f);
}
// Quad flow: the same solver with a 4-way field and a square lattice. Set by
// flow_remesh for the length of one call (merges run one at a time).
inline bool g_quad = false;
// Lattice coords of d (in steps) in the basis a = o, b = frame_b(o, n).
inline void lattice_uv(float da, float db, float& u, float& v) {
    if (g_quad) { u = da; v = db; return; }   // square: a, b orthonormal
    u = (4.0f / 3.0f) * (da - 0.5f * db); v = (4.0f / 3.0f) * (db - 0.5f * da);
}
// The 6 turns of oj (60-degree steps about nj; 4 at 90 for quads): the one closest to oi.
inline Vec3 best_rep(Vec3 oi, Vec3 oj, Vec3 nj) {
    const Vec3 b = nj.cross(oj);
    Vec3 best = oj; float bd = -2.0f;
    if (g_quad) {
        const Vec3 r4[4] = { oj, b, oj * -1.0f, b * -1.0f };
        for (const Vec3& r : r4) { float d = r.dot(oi); if (d > bd) { bd = d; best = r; } }
        return best;
    }
    for (int k = 0; k < 6; k++) {
        Vec3 r = oj * kC6[k] + b * kS6[k];
        float d = r.dot(oi);
        if (d > bd) { bd = d; best = r; }
    }
    return best;
}
// Lattice basis at a point: a = o, b = o turned 60 degrees (90 for quads).
inline Vec3 frame_b(Vec3 o, Vec3 n) { return g_quad ? n.cross(o) : o * 0.5f + n.cross(o) * 0.8660254f; }
// Move p by whole lattice steps (in the o/n frame, spacing s) to land nearest target.
inline Vec3 snap_toward(Vec3 target, Vec3 p, Vec3 o, Vec3 n, float s) {
    const Vec3 a = o, b = frame_b(o, n);
    const Vec3 d = tang(target - p, n) * (1.0f / s);
    float u, v;
    lattice_uv(d.dot(a), d.dot(b), u, v);
    const float fu = std::floor(u), fv = std::floor(v);
    float bu = fu, bv = fv, best = 1e30f;
    for (int i = 0; i < 2; i++)
        for (int k = 0; k < 2; k++) {
            float eu = u - (fu + i), ev = v - (fv + k);
            float d2 = eu * eu + ev * ev + (g_quad ? 0.0f : eu * ev);   // |eu a + ev b|^2
            if (d2 < best) { best = d2; bu = fu + i; bv = fv + k; }
        }
    return p + (a * bu + b * bv) * s;
}

struct Level {
    std::vector<Vec3> V, N;
    std::vector<uint32_t> ea, eb;       // unique edges
    std::vector<uint32_t> parent;       // vert -> cluster on the next level up
};

void unique_edges(std::vector<uint64_t>& keys, Level& L) {
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    L.ea.resize(keys.size()); L.eb.resize(keys.size());
    for (size_t i = 0; i < keys.size(); i++) { L.ea[i] = (uint32_t)(keys[i] >> 32); L.eb[i] = (uint32_t)keys[i]; }
}
// Closest point to q on tri abc (Ericson's region test).
inline Vec3 closest_on_tri(Vec3 q, Vec3 a, Vec3 b, Vec3 c) {
    const Vec3 ab = b - a, ac = c - a, ap = q - a;
    const float d1 = ab.dot(ap), d2 = ac.dot(ap);
    if (d1 <= 0.0f && d2 <= 0.0f) return a;
    const Vec3 bp = q - b;
    const float d3 = ab.dot(bp), d4 = ac.dot(bp);
    if (d3 >= 0.0f && d4 <= d3) return b;
    const float vc = d1*d4 - d3*d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) return a + ab * (d1 / (d1 - d3));
    const Vec3 cp = q - c;
    const float d5 = ab.dot(cp), d6 = ac.dot(cp);
    if (d6 >= 0.0f && d5 <= d6) return c;
    const float vb = d5*d2 - d1*d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) return a + ac * (d2 / (d2 - d6));
    const float va = d3*d6 - d5*d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
        return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const float denom = 1.0f / (va + vb + vc);
    return a + ab * (vb * denom) + ac * (vc * denom);
}
inline uint64_t ekey(uint32_t a, uint32_t b) {
    if (a > b) std::swap(a, b);
    return ((uint64_t)a << 32) | b;
}

// Coarse copies by grid clustering, the cell doubling per level.
void build_hierarchy(std::vector<Level>& H, float e0) {
    float cell = e0;
    for (int lv = 0; lv < 12; lv++) {
        Level& F = H.back();
        cell *= 2.0f;
        const uint32_t n = (uint32_t)F.V.size();
        std::unordered_map<uint64_t, uint32_t> id; id.reserve(n / 2 + 1);
        F.parent.resize(n);
        for (uint32_t v = 0; v < n; v++) {
            const int64_t kx = (int64_t)std::floor(F.V[v].x / cell) + (1 << 20);
            const int64_t ky = (int64_t)std::floor(F.V[v].y / cell) + (1 << 20);
            const int64_t kz = (int64_t)std::floor(F.V[v].z / cell) + (1 << 20);
            const uint64_t key = ((uint64_t)kx << 42) | ((uint64_t)ky << 21) | (uint64_t)kz;
            auto it = id.emplace(key, (uint32_t)id.size()).first;
            F.parent[v] = it->second;
        }
        const uint32_t m = (uint32_t)id.size();
        if (m < 8 || m == n) { F.parent.clear(); break; }
        Level C;
        C.V.assign(m, Vec3(0, 0, 0)); C.N.assign(m, Vec3(0, 0, 0));
        std::vector<float> cnt(m, 0.0f);
        for (uint32_t v = 0; v < n; v++) { C.V[F.parent[v]] += F.V[v]; C.N[F.parent[v]] += F.N[v]; cnt[F.parent[v]] += 1.0f; }
        for (uint32_t c = 0; c < m; c++) { C.V[c] = C.V[c] * (1.0f / cnt[c]); C.N[c] = unit(C.N[c]); }
        std::vector<uint64_t> keys; keys.reserve(F.ea.size());
        for (size_t e = 0; e < F.ea.size(); e++) {
            uint32_t a = F.parent[F.ea[e]], b = F.parent[F.eb[e]];
            if (a != b) keys.push_back(ekey(a, b));
        }
        unique_edges(keys, C);
        H.push_back(std::move(C));
    }
}

// Mirror: the grid direction pinned at the seam, along the seam itself (in the x = 0
// plane and in the tangent plane). A triangle grid with a row on its mirror line
// reflects onto itself, so the reflected half lines up with the kept one.
inline Vec3 seam_dir(Vec3 n) {
    Vec3 t = n.cross(Vec3(1, 0, 0));
    if (t.length() < 1e-6f) t = tang(Vec3(0, 1, 0), n);
    return unit(t);
}
// Slide a seam grid point across the seam direction (in its tangent plane) onto x = 0:
// moves the row, not the point along it.
inline Vec3 onto_seam(Vec3 p, Vec3 n) {
    const Vec3 d = tang(Vec3(1, 0, 0), n);
    if (d.x > 0.1f) p = p - d * (p.x / d.x);
    p.x = 0.0f;
    return p;
}

}  // namespace flow

// A Flow guide: a line the grid starts from. One of its rows is pinned along it (the
// field turned to run along the line, points slid onto it), and the rest of the grid
// grows out from there. The mirror seam is the x = 0 plane as a guide; a plain merge of
// a model that straddles x = 0 gets the same start without the cut and reflection; a
// drawn guide is a set of polylines on the sculpt.
struct FlowGuide {
    bool plane = true;                 // x = 0; else the polylines below
    std::vector<Vec3> pts;             // polyline points, strokes back to back
    std::vector<uint32_t> stroke_end;  // one past each stroke's last point
    float band = 0.0f;                 // a vert this close to the line is on it
    // Nearest point on the polylines and the tangent there.
    void nearest(Vec3 p, Vec3& c, Vec3& t, float& d2) const {
        d2 = 1e30f; c = p; t = Vec3(0, 1, 0);
        uint32_t s0 = 0;
        for (uint32_t e : stroke_end) {
            for (uint32_t i = s0; i + 1 < e; i++) {
                const Vec3 a = pts[i], ab = pts[i + 1] - a;
                const float l2 = ab.dot(ab);
                float u = l2 > 1e-30f ? (p - a).dot(ab) / l2 : 0.0f;
                u = std::min(1.0f, std::max(0.0f, u));
                const Vec3 q = a + ab * u, d = p - q;
                const float dd = d.dot(d);
                if (dd < d2) { d2 = dd; c = q; t = ab; }
            }
            s0 = e;
        }
    }
    bool on(Vec3 p) const {
        if (plane) return std::fabs(p.x) < band;
        Vec3 c, t; float d2; nearest(p, c, t, d2);
        return d2 < band * band;
    }
    Vec3 dir(Vec3 p, Vec3 n) const {
        if (plane) return flow::seam_dir(n);
        Vec3 c, t; float d2; nearest(p, c, t, d2);
        Vec3 r = flow::tang(t, n);
        return r.length() > 1e-12f ? flow::unit(r) : flow::seam_dir(n);
    }
    // Slide p across the line, in its tangent plane, onto it (moves the row, not the
    // point along it).
    Vec3 onto(Vec3 p, Vec3 n) const {
        if (plane) return flow::onto_seam(p, n);
        Vec3 c, t; float d2; nearest(p, c, t, d2);
        const Vec3 tt = flow::unit(flow::tang(t, n));
        const Vec3 off = flow::tang(p - c, n);
        return p - (off - tt * off.dot(tt));
    }
};

namespace flow {

void smooth_orient(const Level& L, std::vector<Vec3>& o, int iters, uint64_t salt,
                   const std::vector<uint8_t>* lock = nullptr) {
    const uint32_t n = (uint32_t)L.V.size();
    std::vector<Vec3> acc(n);
    for (int it = 0; it < iters; it++) {
        acc = o;
        for (size_t e = 0; e < L.ea.size(); e++) {
            const uint32_t a = L.ea[e], b = L.eb[e];
            acc[a] += best_rep(o[a], o[b], L.N[b]);
            acc[b] += best_rep(o[b], o[a], L.N[a]);
        }
        // Half the verts per sweep, so neighbours don't flip-flop in lockstep.
        for (uint32_t v = 0; v < n; v++) {
            if (lock && (*lock)[v]) continue;
            if (coin(salt ^ ((uint64_t)it << 40) ^ v) >= 0.5f) continue;
            Vec3 t = tang(acc[v], L.N[v]);
            if (t.length() > 1e-12f) o[v] = unit(t);
        }
    }
}

void smooth_position(const Level& L, const std::vector<Vec3>& o, std::vector<Vec3>& p,
                     float s, int iters, uint64_t salt, const std::vector<uint8_t>* lock = nullptr,
                     const FlowGuide* g = nullptr) {
    const uint32_t n = (uint32_t)L.V.size();
    std::vector<Vec3> acc(n);
    std::vector<float> cnt(n);
    for (int it = 0; it < iters; it++) {
        acc = p; std::fill(cnt.begin(), cnt.end(), 1.0f);
        for (size_t e = 0; e < L.ea.size(); e++) {
            const uint32_t a = L.ea[e], b = L.eb[e];
            // Neighbour's grid, turned to match ours, moved by whole steps to land nearest us.
            acc[a] += snap_toward(p[a], p[b], best_rep(o[a], o[b], L.N[b]), L.N[b], s); cnt[a] += 1.0f;
            acc[b] += snap_toward(p[b], p[a], best_rep(o[b], o[a], L.N[a]), L.N[a], s); cnt[b] += 1.0f;
        }
        for (uint32_t v = 0; v < n; v++) {
            if (coin(salt ^ ((uint64_t)it << 40) ^ v) >= 0.5f) continue;
            Vec3 q = acc[v] * (1.0f / cnt[v]);
            q = L.V[v] + tang(q - L.V[v], L.N[v]);
            p[v] = snap_toward(L.V[v], q, o[v], L.N[v], s);   // the grid point nearest the vert
            if (lock && (*lock)[v]) p[v] = (g && (*lock)[v] != 3) ? g->onto(p[v], L.N[v]) : onto_seam(p[v], L.N[v]);
        }
    }
}

}  // namespace flow

// Re-lay m on a field-aligned triangle grid (see the block comment above). On
// success m holds the new closed mesh (positions, normals, indices) and the
// call returns true; on anything it can't close, m is untouched and it returns false.
// The coarse Flow grid, kept for "Levels after": Rebuild levels installs it as L0
// instead of remeshing (which would bring back the old grain at every level).
struct FlowBaseStash { std::vector<float> pos; std::vector<uint32_t> idx; int levels = 0; float edge = 0.0f; };
FlowBaseStash g_flow_base;
std::string g_flow_note;   // set when Flow steps aside for the rebuild; the merge passes it on
// Quad flow's result: the diagonals that pair its tris into quads (edge keys over the
// returned mesh's verts). Each quad is two tris sharing one of these.
std::vector<uint64_t> g_quad_diag;
// The start line's row in the returned mesh (per vert, empty without a guide), for the
// merge's own flips and pole walk to keep (g_pin).
std::vector<uint8_t> g_flow_pin;

// ---- Quad clean-up: dissolve doublets, collapse 3-5-3-5 quads, walk 3-5 pairs --------
// Quad flow's grid comes out with ~13% of its points as poles, and nearly all of them
// are 3-5 pairs one step apart (a row that starts or stops: two patches of the position
// field disagreeing by one step). A ball only needs 8. The flips and the pole walk the
// triangle grid gets would cut across the squares, so the quads get their own moves:
//   doublet:  a 2-edge point between two quads -> one quad, the point goes
//   collapse: a quad's two opposite corners fuse into one (3+3 -> 4, and the other two
//             corners lose an edge each: 3-5-3-5 round a quad -> four regular points)
//   rotate:   the edge between two quads turns one step inside their hexagon
// Each is taken when it lowers sum (valence - 4)^2, a seam point counting double with
// target 3 (its reflection doubles it, as in flip_valence). Like reduce_poles, a pair
// can't cancel where it stands, so in walk rounds a rotation that costs nothing moves
// it on a coin toss until it meets another pair. Seam and guide-row points never move
// or merge, a guide row's own edges never turn. Positions of touched points relax to
// their neighbours' mean (snap callback puts them back on the surface). One-shot op:
// the maps are rebuilt each round, allocation is fine here.
// P/seam/pin are per vertex; tri + qd (hidden diagonals) in, same out, vertices compacted
// (remap gives old -> new, 0xFFFFFFFF = gone).
struct QuadCleanStats { uint32_t poles0 = 0, poles1 = 0, tris0 = 0, tris1 = 0, doublets = 0, tripairs = 0, tristeps = 0, collapses = 0, rotations = 0, walks = 0, pairsteps = 0; bool reverted = false; };
QuadCleanStats quad_clean(std::vector<Vec3>& P, std::vector<uint32_t>& tri, std::unordered_set<uint64_t>& qd,
                          std::vector<uint8_t>* seam, std::vector<uint8_t>* pin, int rounds,
                          const std::function<Vec3(Vec3, bool)>& snap,
                          const std::function<Vec3(Vec3)>& normal_at,
                          std::vector<uint32_t>& remap, const std::vector<float>* place = nullptr,
                          const std::vector<uint8_t>* want = nullptr) {
    using namespace flow;
    QuadCleanStats st;
    const uint32_t nv = (uint32_t)P.size();
    auto is_s = [&](uint32_t v) { return seam && v < seam->size() && (*seam)[v]; };
    auto is_p = [&](uint32_t v) { return pin && v < pin->size() && (*pin)[v]; };
    // want: a pole spot's point (its wanted edge count, 0 = none). Its pole is the
    // right state there, so nothing cancels it, and the point never moves.
    auto is_w = [&](uint32_t v) { return want && v < want->size() && (*want)[v] != 0; };
    auto fixed = [&](uint32_t v) { return is_s(v) || is_p(v) || is_w(v); };
    auto target = [&](uint32_t v) { return (is_w(v) && (*want)[v] != 255) ? (int)(*want)[v] : is_s(v) ? 3 : 4; };
    // place: per-point price of a pole (1 = plain). Dearer near small Flow lines, cheaper
    // near big ones, so the moves below push poles off the tight features.
    auto wgt = [&](uint32_t v) { return (is_s(v) ? 2.0f : 1.0f) * (place && v < place->size() ? (*place)[v] : 1.0f); };
    auto cost = [&](uint32_t v, int val) { const int e = val - target(v); return (float)(e * e) * wgt(v); };

    // Faces: quads = tri pairs over a qd diagonal, in tri winding; the rest stay tris.
    struct Face { uint32_t v[4]; uint8_t n; uint8_t alive; };
    std::vector<Face> F;
    // 255 = a corner of a spot's lone tri (the tri is the pole there): it stays put.
    auto frozen = [&](uint32_t f) {
        if (!want || F[f].n != 3) return false;
        for (int i = 0; i < 3; i++) if (!is_w(F[f].v[i]) || (*want)[F[f].v[i]] != 255) return false;
        return true;
    };
    {
        const size_t nt = tri.size() / 3;
        std::unordered_map<uint64_t, uint32_t> diag_tri; diag_tri.reserve(qd.size() * 2);
        std::vector<uint8_t> done(nt, 0);
        for (size_t t = 0; t < nt; t++) {
            for (int i = 0; i < 3 && !done[t]; i++) {   // a tri pairs once, even if two of its edges are flagged
                const uint64_t k = ekey(tri[t*3+i], tri[t*3+(i+1)%3]);
                if (!qd.count(k)) continue;
                auto it = diag_tri.find(k);
                if (it == diag_tri.end()) { diag_tri.emplace(k, (uint32_t)t); continue; }
                if (done[it->second]) continue;
                // t and its mate share diagonal k: quad = (a, b, c, d) with b off it in t0.
                const uint32_t t0 = it->second;
                const uint32_t x = (uint32_t)(k >> 32), y = (uint32_t)k;
                uint32_t a = 0, b = 0, c = 0;
                for (int j = 0; j < 3; j++) {
                    const uint32_t w = tri[t0*3+j];
                    if (w != x && w != y) { b = w; a = tri[t0*3+(j+2)%3]; c = tri[t0*3+(j+1)%3]; }
                }
                uint32_t d = 0;
                for (int j = 0; j < 3; j++) { const uint32_t w = tri[t*3+j]; if (w != x && w != y) d = w; }
                // t0 runs a -> b -> c, so the quad is a b c d.
                F.push_back({{a, b, c, d}, 4, 1});
                done[t0] = done[t] = 1;
            }
        }
        for (size_t t = 0; t < nt; t++)
            if (!done[t]) F.push_back({{tri[t*3], tri[t*3+1], tri[t*3+2], 0}, 3, 1});
    }

    std::unordered_map<uint64_t, std::pair<int32_t, int32_t>> ef;   // polygon edge -> faces
    std::vector<int> val(nv, 0);
    std::vector<std::vector<uint32_t>> vf(nv);                       // vertex -> faces
    std::vector<uint32_t> gone(nv, 0xFFFFFFFFu);                     // merged into
    auto rebuild = [&]() {
        ef.clear(); ef.reserve(F.size() * 4);
        for (auto& L : vf) L.clear();
        for (uint32_t f = 0; f < F.size(); f++) {
            if (!F[f].alive) continue;
            for (int i = 0; i < F[f].n; i++) {
                vf[F[f].v[i]].push_back(f);
                auto ins = ef.emplace(ekey(F[f].v[i], F[f].v[(i+1)%F[f].n]), std::make_pair((int32_t)f, -1));
                if (!ins.second) ins.first->second.second = (int32_t)f;
            }
        }
        std::fill(val.begin(), val.end(), 0);
        for (auto& kv : ef) { val[(uint32_t)(kv.first >> 32)]++; val[(uint32_t)kv.first]++; }
    };
    auto poles = [&]() {
        uint32_t n = 0;
        for (uint32_t v = 0; v < nv; v++) if (gone[v] == 0xFFFFFFFFu && val[v] > 0 && val[v] != target(v)) n++;
        return n;
    };
    // A polygon faces the surface's way (Newell normal . surface normal at its middle) and
    // is convex enough: every corner's turn agrees with it.
    // strict = false (edge rotations, settling): a corner may sit straight for now if its
    // point is free to move, as the settle step and the quad relax straighten it; a point
    // that can't move (seam, Flow line) still needs the full turn, or it stays a sliver.
    // A rotation on a regular grid always leaves a straight corner, so without this no
    // 3-5 pair could ever slide.
    auto face_ok = [&](const uint32_t* v, int n, bool strict = true) {
        Vec3 c(0, 0, 0), nn(0, 0, 0);
        for (int i = 0; i < n; i++) { c = c + P[v[i]]; nn = nn + P[v[i]].cross(P[v[(i+1)%n]]); }
        c = c * (1.0f / (float)n);
        const Vec3 sn = normal_at(c);
        if (nn.dot(sn) <= 0.0f) return false;
        // Every corner must turn the surface's way, and by at least ~6 degrees: a corner
        // that's nearly straight (a quad with three corners in a row) is a sliver.
        const float MIN_TURN = quad_flow_dev().min_turn;   // sin of the turn
        const Vec3 su = unit(sn);
        for (int i = 0; i < n; i++) {
            const Vec3 a = P[v[(i+n-1)%n]], b = P[v[i]], d = P[v[(i+1)%n]];
            const Vec3 e1 = b - a, e2 = d - b;
            const float l = e1.length() * e2.length();
            const float need = (strict || fixed(v[i])) ? MIN_TURN : -0.05f;
            if (l < 1e-30f || e1.cross(e2).dot(su) <= need * l) return false;
        }
        return true;
    };
    rebuild();
    st.poles0 = poles();
    if (place && std::getenv("CHISEL_QUAD_PLACE_DEBUG")) {
        int dear = 0, cheap = 0, mid = 0;
        for (uint32_t v = 0; v < val.size() && v < place->size(); v++) {
            if (vf[v].empty() || val[v] == target(v)) continue;
            const float w = (*place)[v];
            if (w > 1.5f) dear++; else if (w < 0.8f) cheap++; else mid++;
        }
        std::printf("[sdf-flow] place: poles before: %d dear, %d cheap, %d plain\n", dear, cheap, mid);
    }
    for (const Face& f : F) st.tris0 += f.alive && f.n == 3;
    std::vector<uint8_t> busy(nv, 0), fdirty;
    std::vector<uint32_t> touched;
    auto touch = [&](uint32_t v) { if (!busy[v]) { busy[v] = 1; touched.push_back(v); } };
    // x and y already meet in some face (as an edge or across it): a new edge between them
    // would clash with that face's hidden diagonal once quads go back to tri pairs.
    auto share_face = [&](uint32_t x, uint32_t y) {
        for (uint32_t g : vf[x]) { if (!F[g].alive) continue; for (int i = 0; i < F[g].n; i++) if (F[g].v[i] == y) return true; }
        return false;
    };
    // Dev: CHISEL_QUAD_CLEAN_DEBUG=1 checks the polygon mesh after each kind of move.
    static const bool QDBG = std::getenv("CHISEL_QUAD_CLEAN_DEBUG") != nullptr;
    auto poly_bad = [&](const char* what, int round) {
        if (!QDBG) return;
        std::unordered_map<uint64_t, int> c;
        for (const Face& f : F) if (f.alive) for (int i = 0; i < f.n; i++) c[ekey(f.v[i], f.v[(i+1)%f.n])]++;
        int bad = 0; uint64_t ex = 0;
        for (auto& kv : c) {
            const uint32_t a = (uint32_t)(kv.first >> 32), b = (uint32_t)kv.first;
            if (kv.second != ((is_s(a) && is_s(b)) ? 1 : 2)) { bad++; ex = kv.first; }
        }
        // degenerate faces (a corner twice)
        int degen = 0;
        for (const Face& f : F) if (f.alive) for (int i = 0; i < f.n; i++) for (int j = i + 1; j < f.n; j++) degen += f.v[i] == f.v[j];
        if (bad || degen) std::printf("[quad-clean-dbg] round %d after %s: %d bad edges (e.g. %u-%u x%d), %d degenerate faces\n",
                                      round, what, bad, (uint32_t)(ex >> 32), (uint32_t)ex, bad ? c[ex] : 0, degen);
    };
    // Kept to put back if the result isn't a clean surface.
    const std::vector<Vec3> P_in = P;
    const std::vector<uint32_t> tri_in = tri;
    const std::unordered_set<uint64_t> qd_in = qd;

    int idle = 0;
    for (int round = 0; round < rounds; round++) {
        rebuild();
        std::fill(busy.begin(), busy.end(), 0);
        fdirty.assign(F.size(), 0);
        touched.clear();
        const bool walk = round % 2 == 1;
        uint32_t ops = 0;

        // Doublets.
        for (uint32_t v = 0; v < nv; v++) {
            if (val[v] != 2 || fixed(v) || busy[v] || vf[v].size() != 2) continue;
            const uint32_t f1 = vf[v][0], f2 = vf[v][1];
            if (F[f1].n != 4 || F[f2].n != 4 || fdirty[f1] || fdirty[f2]) continue;
            auto from = [&](uint32_t f) {   // the quad rotated to start at v
                int i = 0; while (F[f].v[i] != v) i++;
                return std::array<uint32_t, 4>{ F[f].v[i], F[f].v[(i+1)%4], F[f].v[(i+2)%4], F[f].v[(i+3)%4] };
            };
            const auto q1 = from(f1), q2 = from(f2);   // (v a x b), (v b y a)
            if (q1[1] != q2[3] || q1[3] != q2[1]) continue;
            const uint32_t nq[4] = { q1[1], q1[2], q1[3], q2[2] };   // a x b y
            if (nq[1] == nq[3] || busy[nq[0]] || busy[nq[2]]) continue;
            {   // a and b may meet in no other face
                int both = 0;
                for (uint32_t g : vf[nq[0]]) { if (!F[g].alive) continue;
                    for (int i = 0; i < F[g].n; i++) if (F[g].v[i] == nq[2]) both++; }
                if (both != 2) continue;
            }
            if (!face_ok(nq, 4)) continue;
            F[f1] = {{nq[0], nq[1], nq[2], nq[3]}, 4, 1};
            F[f2].alive = 0;
            fdirty[f1] = fdirty[f2] = 1;
            gone[v] = nq[0];
            touch(v); touch(nq[0]); touch(nq[2]);
            st.doublets++; ops++;
        }

        poly_bad("doublets", round);
        // Lone tris side by side -> one quad (their shared edge goes). Every tri left on the
        // grid becomes a 3-edge pole once split, so this pays even at a small valence cost.
        {
            std::vector<uint64_t> tk;
            for (auto& kv : ef) if (kv.second.second >= 0) tk.push_back(kv.first);
            std::sort(tk.begin(), tk.end());
            for (uint64_t k : tk) {
                const auto fp = ef[k];
                const uint32_t f1 = (uint32_t)fp.first, f2 = (uint32_t)fp.second;
                if (!F[f1].alive || !F[f2].alive || F[f1].n != 3 || F[f2].n != 3 || fdirty[f1] || fdirty[f2]) continue;
                if (frozen(f1) || frozen(f2)) continue;
                const uint32_t a0 = (uint32_t)(k >> 32), b0 = (uint32_t)k;
                if (is_p(a0) && is_p(b0)) continue;            // a guide row's own edge
                if (is_s(a0) && is_s(b0)) continue;
                // f1 runs a -> b -> c, f2 runs b -> a -> d: quad a d b c.
                int i1 = -1;
                for (int i = 0; i < 3; i++) if (F[f1].v[i] == a0 && F[f1].v[(i+1)%3] == b0) i1 = i;
                const uint32_t a = i1 >= 0 ? a0 : b0, b = i1 >= 0 ? b0 : a0;
                if (i1 < 0) for (int i = 0; i < 3; i++) if (F[f1].v[i] == a && F[f1].v[(i+1)%3] == b) i1 = i;
                if (i1 < 0) continue;
                const uint32_t c = F[f1].v[(i1+2)%3];
                uint32_t d = 0xFFFFFFFFu;
                for (int i = 0; i < 3; i++) { const uint32_t w = F[f2].v[i]; if (w != a && w != b) d = w; }
                if (d == 0xFFFFFFFFu || d == c || busy[a] || busy[b] || busy[c] || busy[d]) continue;
                if (val[a] <= 2 || val[b] <= 2 || share_face(c, d)) continue;
                const float dv = cost(a, val[a] - 1) + cost(b, val[b] - 1) - cost(a, val[a]) - cost(b, val[b]);
                if (dv > 1.0f) continue;
                const uint32_t nq[4] = { a, d, b, c };
                if (!face_ok(nq, 4)) continue;
                F[f1] = {{a, d, b, c}, 4, 1};
                F[f2].alive = 0;
                fdirty[f1] = fdirty[f2] = 1;
                touch(a); touch(b); touch(c); touch(d);
                st.tripairs++; ops++;
            }
        }

        poly_bad("tri pairs", round);
        // Lone tris travel. Each still alone picks the nearest other lone tri (greedy
        // matching, closest pairs first, within ~10 grid steps) and takes one step toward
        // it: with a neighbouring quad it makes a pentagon, which splits into tri + quad
        // five ways; the way whose tri lands nearest the partner wins if it gets closer and
        // costs at most TRI_DE in valence. Two that touch pair up next round (above).
        {
            const int TRI_DE = quad_flow_dev().tri_de;
            std::vector<uint32_t> lone;
            std::vector<Vec3> cen;
            double el = 0.0; size_t ne = 0;
            for (uint32_t f = 0; f < F.size(); f++) {
                if (!F[f].alive) continue;
                if (F[f].n == 4 && ne < 4096) { el += (P[F[f].v[0]] - P[F[f].v[1]]).length(); ne++; }
                if (F[f].n != 3 || fdirty[f]) continue;
                lone.push_back(f);
                cen.push_back((P[F[f].v[0]] + P[F[f].v[1]] + P[F[f].v[2]]) * (1.0f / 3.0f));
            }
            const float step_len = ne ? (float)(el / (double)ne) : 1.0f;
            const float D = 10.0f * step_len;
            // Greedy matching via a hash of cell D.
            std::unordered_map<uint64_t, std::vector<uint32_t>> cells;
            auto cell_of = [&](Vec3 p, int dx, int dy, int dz) {
                const int64_t x = (int64_t)std::floor(p.x / D) + dx, y = (int64_t)std::floor(p.y / D) + dy, z = (int64_t)std::floor(p.z / D) + dz;
                return ((uint64_t)(x & 0x1FFFFF) << 42) | ((uint64_t)(y & 0x1FFFFF) << 21) | (uint64_t)(z & 0x1FFFFF);
            };
            for (uint32_t i = 0; i < lone.size(); i++) cells[cell_of(cen[i], 0, 0, 0)].push_back(i);
            std::vector<std::pair<float, uint64_t>> cand;
            for (uint32_t i = 0; i < lone.size(); i++)
                for (int dx = -1; dx <= 1; dx++) for (int dy = -1; dy <= 1; dy++) for (int dz = -1; dz <= 1; dz++) {
                    auto it = cells.find(cell_of(cen[i], dx, dy, dz));
                    if (it == cells.end()) continue;
                    for (uint32_t j : it->second) if (j > i) {
                        const float d = (cen[i] - cen[j]).length();
                        if (d < D) cand.push_back({ d, ((uint64_t)i << 32) | j });
                    }
                }
            std::sort(cand.begin(), cand.end());
            std::vector<int32_t> mate(lone.size(), -1);
            for (auto& c : cand) {
                const uint32_t i = (uint32_t)(c.second >> 32), j = (uint32_t)c.second;
                if (mate[i] < 0 && mate[j] < 0) { mate[i] = (int32_t)j; mate[j] = (int32_t)i; }
            }
            // With a pole price (Flow lines), a tri with no partner in reach, or one that can't
            // get closer to its partner while it sits somewhere dear, drifts downhill in price
            // instead: it will end as a pole, so it should end where poles are cheap.
            auto price3 = [&](uint32_t a, uint32_t b, uint32_t c) {
                return ((*place)[a] + (*place)[b] + (*place)[c]) * (1.0f / 3.0f);
            };
            for (uint32_t i = 0; i < lone.size(); i++) {
                const uint32_t ft = lone[i];
                if (!F[ft].alive || fdirty[ft] || frozen(ft)) continue;
                if (mate[i] < 0 && !place) continue;
              bool found = false;
              uint32_t best_q = 0, bt[3] = {0, 0, 0}, bq[4] = {0, 0, 0, 0};
              for (int pass = mate[i] < 0 ? 1 : 0; pass < 2 && !found; pass++) {
                const bool drift = pass == 1;
                if (drift && (!place || price3(F[ft].v[0], F[ft].v[1], F[ft].v[2]) < 1.05f)) break;
                const Vec3 goal = drift ? Vec3(0, 0, 0) : cen[mate[i]];
                const Vec3 now = (P[F[ft].v[0]] + P[F[ft].v[1]] + P[F[ft].v[2]]) * (1.0f / 3.0f);
                // "distance" = to the partner, or (drifting) the price under the tri
                const float d_now = drift ? price3(F[ft].v[0], F[ft].v[1], F[ft].v[2]) : (now - goal).length();
                const float gain = drift ? 0.02f : 0.25f * step_len;
                float best_de = 1e30f; float best_d = d_now - gain;
                for (int e = 0; e < 3; e++) {
                    const uint32_t a = F[ft].v[e], b = F[ft].v[(e+1)%3], c = F[ft].v[(e+2)%3];
                    if (is_p(a) && is_p(b)) continue;
                    auto it = ef.find(ekey(a, b));
                    if (it == ef.end() || it->second.second < 0) continue;
                    const uint32_t fq = (uint32_t)(it->second.first == (int32_t)ft ? it->second.second : it->second.first);
                    if (!F[fq].alive || F[fq].n != 4 || fdirty[fq]) continue;
                    int k = -1;
                    for (int j = 0; j < 4; j++) if (F[fq].v[j] == b && F[fq].v[(j+1)%4] == a) k = j;
                    if (k < 0) continue;
                    const uint32_t x = F[fq].v[(k+2)%4], y = F[fq].v[(k+3)%4];
                    const uint32_t Pn[5] = { a, x, y, b, c };
                    bool distinct = true;
                    for (int u = 0; u < 5; u++) for (int w = u + 1; w < 5; w++) distinct &= Pn[u] != Pn[w];
                    bool busy5 = false;
                    for (uint32_t w : Pn) busy5 |= busy[w] != 0;
                    if (!distinct || busy5) continue;
                    for (int o = 0; o < 5; o++) {
                        if (o == 3) continue;                       // (b c a) + (a x y b): where it is
                        const uint32_t t0 = Pn[o], t1 = Pn[(o+1)%5], t2 = Pn[(o+2)%5];
                        const uint32_t q0 = t2, q1 = Pn[(o+3)%5], q2 = Pn[(o+4)%5], q3 = t0;
                        if (is_s(t0) && is_s(t2)) continue;         // no edge laid in the mirror plane
                        // the new diagonal t0-t2 may meet in no face but these two
                        bool clash = false;
                        for (uint32_t g : vf[t0]) {
                            if (g == ft || g == fq || !F[g].alive) continue;
                            for (int j = 0; j < F[g].n; j++) clash |= F[g].v[j] == t2;
                        }
                        if (clash) continue;
                        // valence: a-b goes, t0-t2 comes
                        int dv[5] = {0, 0, 0, 0, 0};
                        dv[0]--; dv[3]--; dv[o]++; dv[(o+2)%5]++;
                        float de = 0.0f; bool low = false;
                        for (int u = 0; u < 5; u++) {
                            if (!dv[u]) continue;
                            de += cost(Pn[u], val[Pn[u]] + dv[u]) - cost(Pn[u], val[Pn[u]]);
                            low |= val[Pn[u]] + dv[u] < 3;
                        }
                        if (low || de > TRI_DE) continue;
                        const Vec3 nc = (P[t0] + P[t1] + P[t2]) * (1.0f / 3.0f);
                        const float d = drift ? price3(t0, t1, t2) : (nc - goal).length();
                        if (d >= best_d && !(found && de < best_de && d < d_now - gain)) continue;
                        const uint32_t nt[3] = { t0, t1, t2 }, nq[4] = { q0, q1, q2, q3 };
                        if (!face_ok(nt, 3) || !face_ok(nq, 4)) continue;
                        best_d = d; best_de = de; found = true; best_q = fq;
                        std::copy(nt, nt + 3, bt); std::copy(nq, nq + 4, bq);
                    }
                }
              }
                if (!found) continue;
                F[ft] = {{bt[0], bt[1], bt[2], 0}, 3, 1};
                F[best_q] = {{bq[0], bq[1], bq[2], bq[3]}, 4, 1};
                fdirty[ft] = fdirty[best_q] = 1;
                for (int u = 0; u < 3; u++) touch(bt[u]);
                for (int u = 0; u < 4; u++) touch(bq[u]);
                st.tristeps++; ops++;
            }
        }
        poly_bad("tri steps", round);
        // Diagonal collapses (only where they lower the cost).
        for (uint32_t f = 0; f < F.size(); f++) {
            if (!F[f].alive || F[f].n != 4 || fdirty[f]) continue;
            for (int s = 0; s < 2; s++) {
                const uint32_t a = F[f].v[s], b = F[f].v[s+1], c = F[f].v[(s+2)%4], d = F[f].v[(s+3)%4];
                if (fixed(a) || fixed(c) || busy[a] || busy[b] || busy[c] || busy[d]) continue;
                bool dirty = false;
                for (uint32_t g : vf[a]) dirty |= fdirty[g] != 0;
                for (uint32_t g : vf[c]) dirty |= fdirty[g] != 0;
                if (dirty) continue;
                // Neighbours of a and c may share only b and d (else the fuse is non-manifold).
                std::unordered_set<uint32_t> na;
                for (uint32_t g : vf[a]) for (int i = 0; i < F[g].n; i++)
                    if (F[g].v[i] == a) { na.insert(F[g].v[(i+1)%F[g].n]); na.insert(F[g].v[(i+F[g].n-1)%F[g].n]); }
                bool bad = false;
                for (uint32_t g : vf[c]) for (int i = 0; i < F[g].n && !bad; i++)
                    if (F[g].v[i] == c) {
                        const uint32_t u1 = F[g].v[(i+1)%F[g].n], u2 = F[g].v[(i+F[g].n-1)%F[g].n];
                        if ((na.count(u1) && u1 != b && u1 != d) || (na.count(u2) && u2 != b && u2 != d)) bad = true;
                    }
                if (bad || val[b] <= 3 || val[d] <= 3) continue;
                const int vm = val[a] + val[c] - 2;
                const float e_old = cost(a, val[a]) + cost(c, val[c]) + cost(b, val[b]) + cost(d, val[d]);
                const float e_new = cost(a, vm) + cost(b, val[b] - 1) + cost(d, val[d] - 1);
                if (e_new >= e_old - 1e-6f) continue;
                // Try it: fuse c into a at the middle, check every face round the new point.
                const Vec3 pa = P[a];
                P[a] = snap((P[a] + P[c]) * 0.5f, false);
                bool ok = true;
                for (int pass = 0; pass < 2 && ok; pass++)
                    for (uint32_t g : (pass ? vf[c] : vf[a])) {
                        if (g == f) continue;
                        uint32_t w[4]; for (int i = 0; i < F[g].n; i++) w[i] = F[g].v[i] == c ? a : F[g].v[i];
                        if (!face_ok(w, F[g].n)) { ok = false; break; }
                    }
                if (!ok) { P[a] = pa; continue; }
                for (uint32_t g : vf[c]) for (int i = 0; i < F[g].n; i++) if (F[g].v[i] == c) F[g].v[i] = a;
                F[f].alive = 0;
                for (uint32_t g : vf[a]) fdirty[g] = 1;
                for (uint32_t g : vf[c]) fdirty[g] = 1;
                gone[c] = a;
                touch(a); touch(b); touch(c); touch(d);
                st.collapses++; ops++;
                break;
            }
        }

        poly_bad("collapses", round);
        // Pairs travel. Most poles left by now are 3-5 pairs (a row that ends), and a pair
        // cancels against one facing the other way. Each pair takes the nearest opposite
        // pair within ~12 grid steps (greedy, closest first) and steps toward it by one edge
        // rotation: the rotation whose poles end nearer the partner, with no new poles and
        // at most PAIR_DE more cost (the price may make a step slightly dearer). Two that
        // meet cancel through the downhill rotations and collapses. The random walk can't
        // do this: it almost never carries a pair ten steps the same way.
        // OFF by default: measured 477 -> 469 poles at best (2026-11-30). Pairs only slide
        // across their 3 -> 5 line, few opposite pairs share a line, and the rest would
        // need a "climb" (a row added or taken away), which no rotation does.
        const int PAIR_ON = quad_flow_dev().pairs ? 1 : 0;
        static const float PAIR_DE = env_float("CHISEL_QUAD_PAIR_DE", 0.3f);            // dev
        static const float PAIR_LINE = env_float("CHISEL_QUAD_PAIR_LINE", 1.0f);        // dev
        if (PAIR_ON) {
            struct RotPlan { uint32_t f1, f2, n1[4], n2[4], a[4]; int d[4]; };
            auto runs4 = [&](uint32_t f, uint32_t x, uint32_t y) {
                for (int i = 0; i < 4; i++) if (F[f].v[i] == x && F[f].v[(i+1)%4] == y) return i;
                return -1;
            };
            // Edge u-v rotated (o = 0: new edge r-p, o = 1: s-q), checked like the rotation
            // pass below; out.a/out.d = the four points whose edge count changes, and by how much.
            auto plan_rot = [&](uint64_t k, int o, RotPlan& out) {
                auto it = ef.find(k);
                if (it == ef.end() || it->second.second < 0) return false;
                const uint32_t fa = (uint32_t)it->second.first, fb = (uint32_t)it->second.second;
                if (!F[fa].alive || !F[fb].alive || F[fa].n != 4 || F[fb].n != 4 || fdirty[fa] || fdirty[fb]) return false;
                const uint32_t u = (uint32_t)(k >> 32), v = (uint32_t)k;
                if (is_p(u) && is_p(v)) return false;
                uint32_t f1 = fa, f2 = fb;
                int i1 = runs4(f1, u, v);
                if (i1 < 0) { std::swap(f1, f2); i1 = runs4(f1, u, v); }
                const int i2 = runs4(f2, v, u);
                if (i1 < 0 || i2 < 0) return false;
                const uint32_t p = F[f1].v[(i1+2)%4], q = F[f1].v[(i1+3)%4];
                const uint32_t r = F[f2].v[(i2+2)%4], s2 = F[f2].v[(i2+3)%4];
                const uint32_t H[6] = { u, r, s2, v, p, q };
                for (int i = 0; i < 6; i++) { if (busy[H[i]]) return false; for (int j = i + 1; j < 6; j++) if (H[i] == H[j]) return false; }
                if (val[u] <= 3 || val[v] <= 3) return false;
                const uint32_t x = o ? s2 : r, y = o ? q : p;
                if (ef.count(ekey(x, y)) || share_face(x, y) || (is_s(x) && is_s(y))) return false;
                if (o == 0) { const uint32_t a1[4] = {r, s2, v, p}, a2[4] = {p, q, u, r}; std::copy(a1, a1+4, out.n1); std::copy(a2, a2+4, out.n2); }
                else        { const uint32_t a1[4] = {s2, v, p, q}, a2[4] = {q, u, r, s2}; std::copy(a1, a1+4, out.n1); std::copy(a2, a2+4, out.n2); }
                if (!face_ok(out.n1, 4, false) || !face_ok(out.n2, 4, false)) return false;
                out.f1 = f1; out.f2 = f2;
                out.a[0] = u; out.a[1] = v; out.a[2] = x; out.a[3] = y;
                out.d[0] = -1; out.d[1] = -1; out.d[2] = 1; out.d[3] = 1;
                return true;
            };
            double el = 0.0; size_t ne = 0;
            for (uint32_t f = 0; f < F.size() && ne < 4096; f++)
                if (F[f].alive && F[f].n == 4) { el += (P[F[f].v[0]] - P[F[f].v[1]]).length(); ne++; }
            const float step_len = ne ? (float)(el / (double)ne) : 1.0f;
            const float D = 12.0f * step_len;
            // Pairs: a 3 (one edge short) next to a 5 (one over), along a polygon edge.
            std::vector<uint32_t> pa, pb;                  // the 3, the 5
            std::vector<uint8_t> inpair(nv, 0);
            for (uint32_t a = 0; a < nv; a++) {
                if (vf[a].empty() || gone[a] != 0xFFFFFFFFu || inpair[a] || val[a] != target(a) - 1) continue;
                uint32_t best = 0xFFFFFFFFu;
                for (uint32_t g : vf[a]) for (int i = 0; i < F[g].n; i++) if (F[g].v[i] == a)
                    for (uint32_t b : { F[g].v[(i+1)%F[g].n], F[g].v[(i+F[g].n-1)%F[g].n] })
                        if (!inpair[b] && val[b] == target(b) + 1) best = b;
                if (best == 0xFFFFFFFFu) continue;
                inpair[a] = inpair[best] = 1; pa.push_back(a); pb.push_back(best);
            }
            const uint32_t np = (uint32_t)pa.size();
            std::vector<Vec3> pc(np), pd(np);
            for (uint32_t i = 0; i < np; i++) { pc[i] = (P[pa[i]] + P[pb[i]]) * 0.5f; pd[i] = unit(P[pb[i]] - P[pa[i]]); }
            std::unordered_map<uint64_t, std::vector<uint32_t>> cells;
            auto cell_of = [&](Vec3 p, int dx, int dy, int dz) {
                const int64_t x = (int64_t)std::floor(p.x / D) + dx, y = (int64_t)std::floor(p.y / D) + dy, z = (int64_t)std::floor(p.z / D) + dz;
                return ((uint64_t)(x & 0x1FFFFF) << 42) | ((uint64_t)(y & 0x1FFFFF) << 21) | (uint64_t)(z & 0x1FFFFF);
            };
            for (uint32_t i = 0; i < np; i++) cells[cell_of(pc[i], 0, 0, 0)].push_back(i);
            std::vector<std::pair<float, uint64_t>> cand;
            for (uint32_t i = 0; i < np; i++)
                for (int dx = -1; dx <= 1; dx++) for (int dy = -1; dy <= 1; dy++) for (int dz = -1; dz <= 1; dz++) {
                    auto it = cells.find(cell_of(pc[i], dx, dy, dz));
                    if (it == cells.end()) continue;
                    for (uint32_t j : it->second) if (j > i && pd[i].dot(pd[j]) < -0.5f) {
                        const float d = (pc[i] - pc[j]).length();
                        // A pair only slides across its own 3 -> 5 direction (measured: no
                        // single rotation moves it along), so a partner must sit on that
                        // sliding line, within PAIR_LINE steps of it, or the two never meet.
                        const float off = std::fabs((pc[j] - pc[i]).dot(unit(pd[i] - pd[j])));
                        if (d < D && off < PAIR_LINE * step_len) cand.push_back({ d, ((uint64_t)i << 32) | j });
                    }
                }
            std::sort(cand.begin(), cand.end());
            std::vector<int32_t> mate(np, -1);
            for (auto& c : cand) {
                const uint32_t i = (uint32_t)(c.second >> 32), j = (uint32_t)c.second;
                if (mate[i] < 0 && mate[j] < 0) { mate[i] = (int32_t)j; mate[j] = (int32_t)i; }
            }
            auto dev = [&](uint32_t w, int extra) { return val[w] + extra - target(w); };
            if (std::getenv("CHISEL_QUAD_PAIR_DEBUG") && (round % 10 == 0)) {
                uint32_t nm = 0, n3 = 0, n5 = 0, diag = 0;
                for (uint32_t i = 0; i < np; i++) nm += mate[i] >= 0;
                for (uint32_t a = 0; a < nv; a++) {
                    if (vf[a].empty() || gone[a] != 0xFFFFFFFFu || inpair[a]) continue;
                    if (val[a] == target(a) - 1) {
                        n3++;
                        bool d = false;   // a lone 3 with a lone 5 across a quad
                        for (uint32_t g : vf[a]) if (F[g].n == 4) for (int j = 0; j < 4; j++) if (F[g].v[j] == a) {
                            const uint32_t c = F[g].v[(j+2)%4]; d |= !inpair[c] && val[c] == target(c) + 1; }
                        diag += d;
                    }
                    else if (val[a] == target(a) + 1) n5++;
                }
                int hist[4] = {0, 0, 0, 0};   // matched partner distance in steps: <1.5, <3, <6, more
                for (uint32_t i = 0; i < np; i++) if (mate[i] > (int32_t)i) {
                    const float d = (pc[i] - pc[mate[i]]).length() / step_len;
                    hist[d < 1.5f ? 0 : d < 3.0f ? 1 : d < 6.0f ? 2 : 3]++;
                }
                std::printf("[quad-pairs] round %d: %u edge pairs (%u matched; partners <1.5 %d, <3 %d, <6 %d, farther %d steps), lone 3s %u (%u with a 5 across a quad), lone 5s %u\n",
                            round, np, nm, hist[0], hist[1], hist[2], hist[3], n3, diag, n5);
            }
            for (uint32_t i = 0; i < np; i++) {
                if (mate[i] < 0 || busy[pa[i]] || busy[pb[i]]) continue;
                const Vec3 goal = pc[mate[i]];
                // candidate edges: every polygon edge of the faces round the pair
                std::vector<uint64_t> ks;
                for (uint32_t w : { pa[i], pb[i] })
                    for (uint32_t g : vf[w]) if (F[g].alive)
                        for (int j = 0; j < F[g].n; j++) {
                            const uint32_t c0 = F[g].v[j];
                            for (uint32_t g2 : vf[c0]) if (F[g2].alive)
                                for (int m = 0; m < F[g2].n; m++) ks.push_back(ekey(F[g2].v[m], F[g2].v[(m+1)%F[g2].n]));
                        }
                std::sort(ks.begin(), ks.end()); ks.erase(std::unique(ks.begin(), ks.end()), ks.end());
                RotPlan best{}; bool found = false; float best_gain = 0.25f * step_len;
                for (uint64_t k : ks) for (int o = 0; o < 2; o++) {
                    RotPlan rp;
                    if (!plan_rot(k, o, rp)) continue;
                    // the points this step can change: the pair and the four rotated ones
                    uint32_t W[6] = { pa[i], pb[i], rp.a[0], rp.a[1], rp.a[2], rp.a[3] };
                    int dW[6] = { 0, 0, 0, 0, 0, 0 };
                    for (int m = 0; m < 4; m++) for (int w = 0; w < 6; w++) if (W[w] == rp.a[m]) { dW[w] += rp.d[m]; break; }
                    int n_old = 0, n_new = 0; float s_old = 0.0f, s_new = 0.0f, de = 0.0f; bool low = false;
                    std::vector<uint32_t> seen;
                    for (int w = 0; w < 6; w++) {
                        if (std::find(seen.begin(), seen.end(), W[w]) != seen.end()) continue;
                        seen.push_back(W[w]);
                        int tot = 0;
                        for (int w2 = 0; w2 < 6; w2++) if (W[w2] == W[w]) tot += dW[w2];
                        const float dist = (P[W[w]] - goal).length();
                        if (dev(W[w], 0) != 0) { n_old++; s_old += dist; }
                        if (dev(W[w], tot) != 0) { n_new++; s_new += dist; }
                        de += cost(W[w], val[W[w]] + tot) - cost(W[w], val[W[w]]);
                        low |= val[W[w]] + tot < 3;
                    }
                    if (low || n_new > n_old || de > PAIR_DE) continue;
                    const float gain = n_new < n_old ? 1e3f : (s_old - s_new) / (float)std::max(1, n_new);
                    if (gain <= best_gain) continue;
                    best_gain = gain; best = rp; found = true;
                }
                if (!found) continue;
                F[best.f1] = {{best.n1[0], best.n1[1], best.n1[2], best.n1[3]}, 4, 1};
                F[best.f2] = {{best.n2[0], best.n2[1], best.n2[2], best.n2[3]}, 4, 1};
                fdirty[best.f1] = fdirty[best.f2] = 1;
                for (int m = 0; m < 4; m++) { touch(best.n1[m]); touch(best.n2[m]); }
                touch(pa[i]); touch(pb[i]);
                st.pairsteps++; ops++;
            }
        }
        poly_bad("pair steps", round);
        // Edge rotations: downhill always, sideways (a walk step) on a coin toss.
        std::vector<uint64_t> keys; keys.reserve(ef.size());
        for (auto& kv : ef) if (kv.second.second >= 0) keys.push_back(kv.first);
        std::sort(keys.begin(), keys.end());
        for (uint64_t k : keys) {
            const auto& fp = ef[k];
            const uint32_t fa = (uint32_t)fp.first, fb = (uint32_t)fp.second;
            if (!F[fa].alive || !F[fb].alive || F[fa].n != 4 || F[fb].n != 4 || fdirty[fa] || fdirty[fb]) continue;
            uint32_t u = (uint32_t)(k >> 32), v = (uint32_t)k;
            if (is_p(u) && is_p(v)) continue;                 // a guide row's own edge
            // f1 runs u -> v; swap names so it does.
            auto runs = [&](uint32_t f, uint32_t x, uint32_t y) {
                for (int i = 0; i < 4; i++) if (F[f].v[i] == x && F[f].v[(i+1)%4] == y) return i;
                return -1;
            };
            uint32_t f1 = fa, f2 = fb;
            int i1 = runs(f1, u, v);
            if (i1 < 0) { std::swap(f1, f2); i1 = runs(f1, u, v); }
            const int i2 = runs(f2, v, u);
            if (i1 < 0 || i2 < 0) continue;
            // Hexagon in winding order: u r s v p q (f2 gives u r s v, f1 gives v p q u).
            const uint32_t p = F[f1].v[(i1+2)%4], q = F[f1].v[(i1+3)%4];
            const uint32_t r = F[f2].v[(i2+2)%4], s = F[f2].v[(i2+3)%4];
            const uint32_t H[6] = { u, r, s, v, p, q };
            bool any_busy = false;
            for (int i = 0; i < 6; i++) for (int j = i + 1; j < 6; j++) any_busy |= H[i] == H[j];
            for (uint32_t h : H) any_busy |= busy[h] != 0;
            if (any_busy || val[u] <= 3 || val[v] <= 3) continue;
            const float e_old = cost(u, val[u]) + cost(v, val[v]);
            int best = -1; float best_d = 1e30f;
            for (int o = 0; o < 2; o++) {   // new edge r-p (o = 0) or s-q (o = 1)
                const uint32_t x = o ? s : r, y = o ? q : p;
                if (x == y || ef.count(ekey(x, y)) || share_face(x, y)) continue;
                if (is_s(x) && is_s(y)) continue;             // no edge laid in the mirror plane
                const float dlt = cost(u, val[u] - 1) + cost(v, val[v] - 1) + cost(x, val[x] + 1) + cost(y, val[y] + 1)
                              - e_old - cost(x, val[x]) - cost(y, val[y]);
                if (dlt < best_d) { best_d = dlt; best = o; }
            }
            if (best < 0) continue;
            bool take = best_d < -1e-6f;
            bool moved_pole = false;
            if (!take && std::fabs(best_d) <= 1e-6f && walk) {
                for (uint32_t h : H) moved_pole |= val[h] != target(h);
                take = moved_pole && coin(((uint64_t)round << 40) ^ k) < 0.5f;
            }
            if (!take) continue;
            uint32_t n1[4], n2[4];
            if (best == 0) { const uint32_t a1[4] = {r, s, v, p}, a2[4] = {p, q, u, r}; std::copy(a1, a1+4, n1); std::copy(a2, a2+4, n2); }
            else           { const uint32_t a1[4] = {s, v, p, q}, a2[4] = {q, u, r, s}; std::copy(a1, a1+4, n1); std::copy(a2, a2+4, n2); }
            if (!face_ok(n1, 4, false) || !face_ok(n2, 4, false)) continue;
            F[f1] = {{n1[0], n1[1], n1[2], n1[3]}, 4, 1};
            F[f2] = {{n2[0], n2[1], n2[2], n2[3]}, 4, 1};
            fdirty[f1] = fdirty[f2] = 1;
            for (uint32_t h : H) touch(h);
            if (best_d < -1e-6f) st.rotations++; else st.walks++;
            ops++;
        }

        poly_bad("rotations", round);
        // Settle: touched points (and their rings) to their neighbours' mean, on the surface.
        if (!touched.empty()) {
            rebuild();
            std::vector<uint32_t> ring = touched;
            for (uint32_t t : touched)
                for (uint32_t g : vf[t]) for (int i = 0; i < F[g].n; i++) ring.push_back(F[g].v[i]);
            std::sort(ring.begin(), ring.end()); ring.erase(std::unique(ring.begin(), ring.end()), ring.end());
            for (int it = 0; it < 2; it++)
                for (uint32_t v : ring) {
                    if (fixed(v) || gone[v] != 0xFFFFFFFFu || vf[v].empty()) continue;
                    Vec3 sum(0, 0, 0); int cnt = 0;
                    for (uint32_t g : vf[v]) for (int i = 0; i < F[g].n; i++)
                        if (F[g].v[i] == v) { sum = sum + P[F[g].v[(i+1)%F[g].n]] + P[F[g].v[(i+F[g].n-1)%F[g].n]]; cnt += 2; }
                    const Vec3 n = unit(normal_at(P[v]));
                    Vec3 d = sum * (1.0f / (float)cnt) - P[v];
                    d = d - n * d.dot(n);
                    const Vec3 old = P[v];
                    P[v] = snap(P[v] + d * 0.5f, false);
                    bool ok = true;
                    for (uint32_t g : vf[v]) ok = ok && face_ok(F[g].v, F[g].n, false);
                    if (!ok) P[v] = old;
                }
        }
        // Stop after 10 downhill rounds in a row that found nothing (the walk rounds in
        // between keep moving pairs, so an early quiet round isn't the end).
        if (!walk) { idle = ops == 0 ? idle + 1 : 0; if (idle >= 10) break; }
    }
    rebuild();
    st.poles1 = poles();
    if (place && std::getenv("CHISEL_QUAD_PLACE_DEBUG")) {
        int dear = 0, cheap = 0, mid = 0;
        for (uint32_t v = 0; v < val.size() && v < place->size(); v++) {
            if (vf[v].empty() || val[v] == target(v)) continue;
            const float w = (*place)[v];
            if (w > 1.5f) dear++; else if (w < 0.8f) cheap++; else mid++;
        }
        int dfix = 0, tdear = 0, tall = 0;
        for (uint32_t v = 0; v < val.size() && v < place->size(); v++)
            if (!vf[v].empty() && val[v] != target(v) && (*place)[v] > 1.5f && fixed(v)) dfix++;
        for (const Face& f : F) if (f.alive && f.n == 3) {
            tall++; float w = 0; for (int i = 0; i < 3; i++) w += (*place)[f.v[i]] / 3.0f; tdear += w > 1.5f; }
        std::printf("[sdf-flow] place: poles after: %d dear (%d on a line), %d cheap, %d plain; lone tris %d, %d dear\n",
                    dear, dfix, cheap, mid, tall, tdear);
    }

    // Back to tris + diagonals, vertices compacted.
    remap.assign(nv, 0xFFFFFFFFu);
    std::vector<Vec3> P2; std::vector<uint8_t> s2, p2;
    auto id = [&](uint32_t v) {
        if (remap[v] == 0xFFFFFFFFu) {
            remap[v] = (uint32_t)P2.size(); P2.push_back(P[v]);
            if (seam) s2.push_back((*seam)[v]);
            if (pin) p2.push_back((*pin)[v]);
        }
        return remap[v];
    };
    tri.clear(); qd.clear();
    // Each quad splits along its shorter diagonal, unless that pair of corners is already
    // an edge or another quad's diagonal (after the moves two quads can share opposite
    // corners): then along the other one.
    std::unordered_set<uint64_t> taken;
    for (const Face& f : F) {
        if (!f.alive) continue;
        for (int i = 0; i < f.n; i++) taken.insert(ekey(id(f.v[i]), id(f.v[(i+1)%f.n])));
    }
    for (const Face& f : F) {
        if (!f.alive) continue;
        uint32_t w[4]; for (int i = 0; i < f.n; i++) w[i] = id(f.v[i]);
        if (f.n == 3) { tri.insert(tri.end(), w, w + 3); continue; }
        bool d02 = (P2[w[0]] - P2[w[2]]).length() <= (P2[w[1]] - P2[w[3]]).length();
        if (taken.count(d02 ? ekey(w[0], w[2]) : ekey(w[1], w[3]))) d02 = !d02;
        taken.insert(d02 ? ekey(w[0], w[2]) : ekey(w[1], w[3]));
        const uint32_t a = d02 ? w[0] : w[1], b = d02 ? w[1] : w[2], c = d02 ? w[2] : w[3], d = d02 ? w[3] : w[0];
        const uint32_t q6[6] = { a, b, c, a, c, d };
        tri.insert(tri.end(), q6, q6 + 6);
        qd.insert(ekey(a, c));
    }
    for (const Face& f : F) st.tris1 += f.alive && f.n == 3;
    // Safety net: every edge in two tris (a seam-seam edge in one, its twin comes with the
    // reflection). Anything else -> the grid as it came in.
    {
        std::unordered_map<uint64_t, int> ec; ec.reserve(tri.size());
        for (size_t t = 0; t < tri.size(); t += 3)
            for (int i = 0; i < 3; i++) ec[ekey(tri[t+i], tri[t+(i+1)%3])]++;
        size_t bad = 0;
        for (auto& kv : ec) {
            const uint32_t a = (uint32_t)(kv.first >> 32), b = (uint32_t)kv.first;
            const bool se = seam && s2[a] && s2[b];
            if (kv.second != (se ? 1 : 2)) bad++;
        }
        if (bad) {
            std::printf("[sdf-flow] quad clean-up: %zu bad edges, keeping the grid as it was\n", bad);
            P = P_in; tri = tri_in; qd = qd_in;
            for (uint32_t v = 0; v < nv; v++) remap[v] = v;
            st.reverted = true; st.poles1 = st.poles0; st.tris1 = st.tris0;
            return st;
        }
    }
    P.swap(P2);
    if (seam) seam->swap(s2);
    if (pin) pin->swap(p2);
    return st;
}

// Mirror (seam != nullptr): m is the +x half from clip_to_plus_x, seam its x = 0 verts.
// The grid gets a row along the seam (field pinned there, points slid onto x = 0), the
// half comes back with its seam flags, and the caller reflects it as on the MC path.
// The "Levels after" grid is reflected here before it is kept.
bool flow_remesh(Mesh& m, const std::vector<float>& field, const SdfGrid& grid, int levels_after,
                 std::vector<uint8_t>* seam = nullptr, bool quad = false, const FlowGuide* guide = nullptr) {
    using namespace flow;
    struct QuadScope { QuadScope(bool q) { g_quad = q; } ~QuadScope() { g_quad = false; } } quad_scope(quad);
    g_quad_diag.clear();
    g_flow_pin.clear();
    // 3.3, not 4 (2026-11-27): at 4 the result had a third fewer verts than the plain
    // merge at the same Detail, and fang tips, teeth and ear tips went sparse and soft
    // (orc ear tip tore, 4 voxels off). 3.3 lands on the plain merge's count, poles the
    // same. Spacing isn't monotonic (3.5 and 3.7 left far more folds): measure, don't tune.
    static const float SPACING = env_float("CHISEL_FLOW_SPACING", 3.3f);
    const int SUBDIV = quad_flow_dev().subdiv;   // dev knob (CHISEL_FLOW_SUBDIV / presets)
    static const int   OITERS  = (int)env_float("CHISEL_FLOW_OITERS", 30.0f);
    static const int   PITERS  = (int)env_float("CHISEL_FLOW_PITERS", 50.0f);
    const auto t0 = std::chrono::steady_clock::now();
    const uint32_t nv = m.vertex_count();
    const uint32_t nt = (uint32_t)(m.indices.size() / 3);
    if (nv < 64 || nt < 64) return false;
    {
        const QuadFlowDev& k = quad_flow_dev();
        std::printf("[flow] preset %s: clean %d tri %d corner %.2f price %.1f soft %d sym %d subdiv %d snap %d spring %d mid %d crests %.2f\n",
                    k.preset >= 0 ? quad_flow_preset_info(k.preset).name : "(env)", k.clean, k.tri_de,
                    k.min_turn, k.place_k, k.soft, (int)k.sym, k.subdiv, (int)k.split_snap, k.spring, (int)k.mid_relax, k.refine_sag);
    }

    // Level 0: MC's verts, normals from the SDF, unique edges.
    std::vector<Level> H(1);
    Level& L0 = H[0];
    L0.V.resize(nv); L0.N.resize(nv);
    const float h = 0.5f * grid.voxel;
    auto grad = [&](Vec3 p) {
        return Vec3(sample_field(field,grid,Vec3(p.x+h,p.y,p.z)) - sample_field(field,grid,Vec3(p.x-h,p.y,p.z)),
                    sample_field(field,grid,Vec3(p.x,p.y+h,p.z)) - sample_field(field,grid,Vec3(p.x,p.y-h,p.z)),
                    sample_field(field,grid,Vec3(p.x,p.y,p.z+h)) - sample_field(field,grid,Vec3(p.x,p.y,p.z-h)));
    };
    for (uint32_t v = 0; v < nv; v++) {
        L0.V[v] = Vec3(m.pos_x[v], m.pos_y[v], m.pos_z[v]);
        Vec3 g = grad(L0.V[v]);
        L0.N[v] = g.length() > 1e-12f ? unit(g) : unit(Vec3(m.norm_x[v], m.norm_y[v], m.norm_z[v]));
        // A mirrored surface's normal lies in the mirror plane at the seam.
        if (seam && (*seam)[v]) { L0.N[v].x = 0.0f; L0.N[v] = unit(L0.N[v]); }
    }
    {
        std::vector<uint64_t> keys; keys.reserve((size_t)nt * 3);
        for (uint32_t t = 0; t < nt; t++)
            for (int i = 0; i < 3; i++) keys.push_back(ekey(m.indices[t*3+i], m.indices[t*3+(i+1)%3]));
        unique_edges(keys, L0);
    }
    double esum = 0.0;
    for (size_t e = 0; e < L0.ea.size(); e++) esum += (L0.V[L0.ea[e]] - L0.V[L0.eb[e]]).length();
    const float e0 = (float)(esum / (double)std::max<size_t>(1, L0.ea.size()));
    // Splits: two by default (density); "Levels after" = L asks for L, so the coarse
    // grid is laid that much wider and becomes L0 of the rebuild. Each extra split
    // doubles the spacing: 3.3 MC edges at 2 splits, 6.6 at 3, 13.2 at 4.
    const int splits = std::max(SUBDIV, levels_after);
    const float s = e0 * SPACING * (float)(1u << std::max(0, splits - 2));
    g_flow_base = FlowBaseStash{};
    g_flow_note.clear();
    build_hierarchy(H, e0);
    const Level& L0f = H[0];   // H grew: the L0 reference above is stale from here on

    // Mirror: which verts of each level touch the seam (a coarse cluster does when any
    // of its verts does; the clustering cells start at x = 0, so none straddles it).
    // A guide (plain merge, no cut): the verts on its line play the seam's part for the
    // fields only; the mesh stays whole and nothing else treats them specially. Mirror
    // merge + drawn lines: both, the seam's points marked 3 (rows along x = 0, slid onto
    // it) and the lines' 1 (rows along the line, slid onto it).
    if (seam && guide && guide->plane) guide = nullptr;
    // A drawn line sits on the sculpt it was drawn on, and smoothing cuts its corners
    // inside a curve: snap its points onto this surface, or a stretch more than the band
    // below it would catch no verts at all.
    FlowGuide snapped;
    if (guide && !guide->plane) {
        snapped = *guide;
        for (Vec3& p : snapped.pts)
            for (int it = 0; it < 4; it++) {
                const Vec3 g = grad(p);
                if (g.length() < 1e-12f) break;
                p = p - unit(g) * sample_field(field, grid, p);
            }
        guide = &snapped;
    }
    // Soft lines (dev, CHISEL_FLOW_SOFT): a soft line only turns the field to run along
    // it; its points aren't slid onto it or pinned, so rows may drift off it and poles
    // may cross it. 1 = every line soft, 2 = lines under _R0 of the model's size soft
    // (the eyes), bigger ones stay hard (the mouth), 3 = soft unless the line sits on a
    // crease: the surface turns more than _DEG (median) across it over one grid step
    // (eye rims, mouth, brow edges stay hard; bridges over open surface go soft).
    // pguide = the hard lines left (null when none): it alone moves and pins points;
    // guide still steers the field.
    const int FSOFT = quad_flow_dev().soft;
    const float FSOFT_R0 = quad_flow_dev().soft_r0;
    const float FSOFT_DEG = quad_flow_dev().crease_deg;
    FlowGuide hardg;
    const FlowGuide* pguide = guide;
    // Dev: lines headed "# hard" in the lines file stay hard in every soft mode (landmark
    // creases among soft layout lines). Only when the strokes still match the file 1:1.
    const std::vector<uint8_t>& LHARD = quad_flow_dev().line_hard;
    if (guide && !guide->plane && FSOFT > 0) {
        Vec3 lo = L0f.V[0], hi = L0f.V[0];
        for (const Vec3& q : L0f.V) { lo = Vec3(std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z));
                                      hi = Vec3(std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z)); }
        const float size = (hi - lo).length();
        hardg.plane = false; hardg.band = guide->band;
        uint32_t s0 = 0, nsoft = 0, nhard = 0;
        for (uint32_t e : guide->stroke_end) {
            Vec3 a = guide->pts[s0], b = guide->pts[s0];
            for (uint32_t i = s0; i < e; i++) { const Vec3 q = guide->pts[i];
                a = Vec3(std::min(a.x, q.x), std::min(a.y, q.y), std::min(a.z, q.z));
                b = Vec3(std::max(b.x, q.x), std::max(b.y, q.y), std::max(b.z, q.z)); }
            bool soft = FSOFT == 1 || (FSOFT == 2 && (b - a).length() < FSOFT_R0 * size);
            if (FSOFT == 3) {
                // median turn of the surface normal across the line, one grid step each side
                std::vector<float> turn;
                for (uint32_t i = s0; i + 1 < e; i++) {
                    const Vec3 m = (guide->pts[i] + guide->pts[i + 1]) * 0.5f;
                    const Vec3 n = unit(grad(m));
                    const Vec3 side = unit(n.cross(guide->pts[i + 1] - guide->pts[i]));
                    if (side.length() < 0.5f) continue;
                    Vec3 q[2] = { m + side * s, m - side * s };
                    for (Vec3& p : q) for (int it = 0; it < 3; it++) {   // onto the surface
                        const Vec3 g = grad(p);
                        if (g.length() < 1e-12f) break;
                        p = p - unit(g) * sample_field(field, grid, p);
                    }
                    const float c = std::max(-1.0f, std::min(1.0f, unit(grad(q[0])).dot(unit(grad(q[1])))));
                    turn.push_back(std::acos(c) * 57.29578f);
                }
                float med = 0.0f;
                if (!turn.empty()) { std::nth_element(turn.begin(), turn.begin() + turn.size() / 2, turn.end()); med = turn[turn.size() / 2]; }
                soft = med < FSOFT_DEG;
            }
            if (LHARD.size() == guide->stroke_end.size() && LHARD[nsoft + nhard]) soft = false;
            if (soft) nsoft++;
            else { nhard++; hardg.pts.insert(hardg.pts.end(), guide->pts.begin() + s0, guide->pts.begin() + e);
                   hardg.stroke_end.push_back((uint32_t)hardg.pts.size()); }
            s0 = e;
        }
        pguide = nhard ? &hardg : nullptr;
        std::printf("[sdf-flow] soft lines: %u soft, %u hard\n", nsoft, nhard);
    }
    std::vector<std::vector<uint8_t>> SL;
    if (seam || guide) {
        SL.resize(H.size());
        SL[0].assign(nv, 0);
        if (seam) for (uint32_t v = 0; v < nv && v < seam->size(); v++) if ((*seam)[v]) SL[0][v] = 3;
        if (guide) {
            uint32_t on = 0;
            for (uint32_t v = 0; v < nv; v++) if (!SL[0][v] && guide->on(L0f.V[v])) { SL[0][v] = 1; on++; }
            std::printf("[sdf-flow] guide: %s, %u of %u surface points on it%s\n",
                        guide->plane ? "x = 0" : "drawn", on, nv, seam ? " (+x half, with the seam)" : "");
        }
        for (size_t lv = 0; lv + 1 < H.size(); lv++) {
            SL[lv + 1].assign(H[lv + 1].V.size(), 0);
            for (size_t v = 0; v < H[lv].V.size(); v++) {
                uint8_t& up = SL[lv + 1][H[lv].parent[v]];
                up = std::max(up, SL[lv][v]);   // the seam (3) wins a shared cluster
            }
        }
    }
    auto lock = [&](size_t lv) { return (seam || guide) ? &SL[lv] : nullptr; };
    // Position pins: the field's lock, less the soft lines' points.
    std::vector<std::vector<uint8_t>> SLown;
    if (guide && pguide != guide && (pguide || seam)) {
        SLown.resize(H.size());
        SLown[0].assign(nv, 0);
        if (seam) for (uint32_t v = 0; v < nv && v < seam->size(); v++) if ((*seam)[v]) SLown[0][v] = 3;
        if (pguide) for (uint32_t v = 0; v < nv; v++) if (!SLown[0][v] && pguide->on(L0f.V[v])) SLown[0][v] = 1;
        for (size_t lv = 0; lv + 1 < H.size(); lv++) {
            SLown[lv + 1].assign(H[lv + 1].V.size(), 0);
            for (size_t v = 0; v < H[lv].V.size(); v++) {
                uint8_t& up = SLown[lv + 1][H[lv].parent[v]];
                up = std::max(up, SLown[lv][v]);
            }
        }
    }
    const std::vector<std::vector<uint8_t>>& SLp = (pguide == guide) ? SL : SLown;
    auto plock = [&](size_t lv) { return (seam || pguide) ? &SLp[lv] : nullptr; };
    // mark: 3 = seam (rows along x = 0), else the line's own direction
    auto pin_dir = [&](Vec3 p, Vec3 n, uint8_t mark) { return (guide && mark != 3) ? guide->dir(p, n) : seam_dir(n); };

    // Pole spots (dev, CHISEL_QUAD_POLE_SPOTS=file, rows "x y z [k]"): a pole is where the
    // grid's directions twist, so lock a twist round each spot and the pole must form
    // inside it. In a ring 0.6-2.5 grid steps out, the direction turns k quarter-turns
    // per trip round the spot: k = +1 makes a 3-edge pole (default), -1 a 5-edge one. A
    // closed ball holds +8 in all; spots that sum to less leave the rest to the field.
    struct PoleSpot { Vec3 c, n, e1, e2; int k; float ph = 0.0f; };
    std::vector<PoleSpot> spots;
    const QuadFlowDev& qdev = quad_flow_dev();
    if (const char* sf = qdev.spots > 0 && qdev.spots <= (int)qdev.spot_files.size() ? qdev.spot_files[qdev.spots - 1].c_str() : nullptr) {
        if (FILE* f = std::fopen(sf, "r")) {
            char buf[256];
            while (std::fgets(buf, sizeof buf, f)) {
                float x, y, z; int k = 1;
                const int got = std::sscanf(buf, "%f %f %f %d", &x, &y, &z, &k);
                if (got < 3) continue;
                Vec3 c(x, y, z);
                for (int it = 0; it < 6; it++) {           // onto this surface
                    const Vec3 g = grad(c);
                    if (g.length() < 1e-12f) break;
                    c = c - unit(g) * sample_field(field, grid, c);
                }
                PoleSpot sp; sp.c = c; sp.n = unit(grad(c)); sp.k = k;
                // Start the twist from y (or z): both lie in the mirror plane, so a spot and its
                // x-mirror twin get mirror-image twists (e2 = n x e1 flips with the reflection).
                sp.e1 = unit(tang(std::fabs(sp.n.y) < 0.9f ? Vec3(0, 1, 0) : Vec3(0, 0, 1), sp.n));
                sp.e2 = sp.n.cross(sp.e1);
                spots.push_back(sp);
            }
            std::fclose(f);
            std::printf("[sdf-flow] DEV: %zu pole spot(s) from %s\n", spots.size(), sf);
        }
    }
    // Direction the twist wants at p, or false when p is outside every ring.
    auto spot_dir = [&](Vec3 p, Vec3 n, Vec3& out) {
        for (const PoleSpot& sp : spots) {
            const Vec3 d = p - sp.c;
            const float r = tang(d, sp.n).length();
            const float SPOT_R = quad_flow_dev().spot_r;
            if (r < 0.6f * s || r > SPOT_R * s || std::fabs(d.dot(sp.n)) > SPOT_R * s) continue;
            const float phi = std::atan2(d.dot(sp.e2), d.dot(sp.e1));
            const float a = phi * (float)sp.k * 0.25f + sp.ph;
            const Vec3 t = tang(sp.e1 * std::cos(a) + sp.e2 * std::sin(a), n);
            if (t.length() < 1e-9f) continue;
            out = unit(t);
            return true;
        }
        return false;
    };
    // The field's lock: the start line's points plus every spot ring.
    std::vector<std::vector<uint8_t>> OL;
    if (!spots.empty()) {
        OL.resize(H.size());
        uint32_t nring = 0;
        const int SPOT_LV = quad_flow_dev().spot_lv;
        for (size_t lv = 0; lv < H.size(); lv++) {
            if ((seam || guide) && lv < SL.size()) OL[lv] = SL[lv]; else OL[lv].assign(H[lv].V.size(), 0);
            if ((int)(H.size() - 1 - lv) >= SPOT_LV) continue;
            Vec3 t;
            for (uint32_t v = 0; v < H[lv].V.size(); v++)
                if (spot_dir(H[lv].V[v], H[lv].N[v], t)) { OL[lv][v] = 2; if (lv == 0) nring++; }
        }
        std::printf("[sdf-flow] pole spots: %u surface points in the rings\n", nring);
    }
    auto olock = [&](size_t lv) { return spots.empty() ? lock(lv) : &OL[lv]; };

    // Symmetric solve (dev, quad_flow_dev().sym; not with the mirror merge, which cuts):
    // the whole model is solved, but after every smoothing pass each point's direction
    // and grid point are averaged with its twin across x = 0 (and the twin set to the
    // reflection), so both sides settle into one layout and rows may cross the middle
    // freely. Points on x = 0 are their own twin: their rows run along the plane.
    const bool SYM = quad_flow_dev().sym && !seam;
    std::vector<std::vector<int32_t>> MP;    // per level: twin, -1 none
    if (SYM) {
        MP.resize(H.size());
        uint32_t paired = 0, self = 0, none = 0;
        for (size_t lv = 0; lv < H.size(); lv++) {
            const Level& L = H[lv];
            double el = 0.0; size_t ne = 0;
            for (size_t e = 0; e < L.ea.size() && ne < 4096; e++, ne++) el += (L.V[L.ea[e]] - L.V[L.eb[e]]).length();
            const float h = ne ? (float)(el / (double)ne) : e0;
            std::unordered_map<uint64_t, std::vector<uint32_t>> cells;
            auto key = [&](Vec3 p, int dx, int dy, int dz) {
                const int64_t x = (int64_t)std::floor(p.x / h) + dx, y = (int64_t)std::floor(p.y / h) + dy, z = (int64_t)std::floor(p.z / h) + dz;
                return ((uint64_t)(x & 0x1FFFFF) << 42) | ((uint64_t)(y & 0x1FFFFF) << 21) | (uint64_t)(z & 0x1FFFFF);
            };
            for (uint32_t v = 0; v < L.V.size(); v++) cells[key(L.V[v], 0, 0, 0)].push_back(v);
            MP[lv].assign(L.V.size(), -1);
            for (uint32_t v = 0; v < L.V.size(); v++) {
                if (std::fabs(L.V[v].x) < 0.25f * h) { MP[lv][v] = (int32_t)v; if (lv == 0) self++; continue; }
                const Vec3 q(-L.V[v].x, L.V[v].y, L.V[v].z);
                float bd = 0.5f * h; int32_t b = -1;
                for (int dx = -1; dx <= 1; dx++) for (int dy = -1; dy <= 1; dy++) for (int dz = -1; dz <= 1; dz++) {
                    auto it = cells.find(key(q, dx, dy, dz));
                    if (it == cells.end()) continue;
                    for (uint32_t u : it->second) { const float d = (L.V[u] - q).length(); if (d < bd) { bd = d; b = (int32_t)u; } }
                }
                MP[lv][v] = b;
                if (lv == 0) { if (b >= 0) paired++; else none++; }
            }
        }
        std::printf("[sdf-flow] symmetric solve: %u points with a twin, %u on x = 0, %u without\n", paired, self, none);
    }
    auto refl = [](Vec3 v) { return Vec3(-v.x, v.y, v.z); };
    auto sym_orient = [&](size_t lv, std::vector<Vec3>& o) {
        if (!SYM) return;
        const Level& L = H[lv];
        for (uint32_t v = 0; v < L.V.size(); v++) {
            const int32_t m = MP[lv][v];
            if (m < 0 || (uint32_t)m < v) continue;
            if ((uint32_t)m == v) { o[v] = seam_dir(L.N[v]); continue; }
            const Vec3 b = best_rep(o[v], refl(o[m]), refl(L.N[m]));
            const Vec3 t = tang(o[v] + b, L.N[v]);
            if (t.length() > 1e-9f) o[v] = unit(t);
            const Vec3 r = tang(refl(o[v]), L.N[m]);
            if (r.length() > 1e-9f) o[m] = unit(r);
        }
    };
    auto sym_position = [&](size_t lv, const std::vector<Vec3>& o, std::vector<Vec3>& P) {
        if (!SYM) return;
        const Level& L = H[lv];
        for (uint32_t v = 0; v < L.V.size(); v++) {
            const int32_t m = MP[lv][v];
            if (m < 0 || (uint32_t)m < v) continue;
            if ((uint32_t)m == v) { P[v] = onto_seam(P[v], L.N[v]); continue; }
            const Vec3 b = snap_toward(P[v], refl(P[m]), o[v], L.N[v], s);   // twin's grid point, on our lattice
            P[v] = (P[v] + b) * 0.5f;
            P[m] = refl(P[v]);
        }
    };

    // Fields, coarse to fine.
    const int top = (int)H.size() - 1;
    std::vector<std::vector<Vec3>> O(H.size());
    auto solve_fields = [&](bool use_spots) {
        const Level& T = H[top];
        O[top].resize(T.V.size());
        for (uint32_t v = 0; v < T.V.size(); v++) {
            Vec3 r(coin((uint64_t)v * 3 + 1) - 0.5f, coin((uint64_t)v * 3 + 2) - 0.5f, coin((uint64_t)v * 3 + 3) - 0.5f);
            if (guide && guide->plane) {
                // x = 0 start: each side's random start mirrors the other's (keyed by where
                // the point is, x folded), so a symmetric shape starts symmetric.
                const uint64_t k = ((uint64_t)(int64_t)std::lround(std::fabs(T.V[v].x) / e0) * 73856093u) ^
                                   ((uint64_t)(int64_t)std::lround(T.V[v].y / e0) * 19349663u) ^
                                   ((uint64_t)(int64_t)std::lround(T.V[v].z / e0) * 83492791u);
                r = Vec3(coin(k * 3 + 1) - 0.5f, coin(k * 3 + 2) - 0.5f, coin(k * 3 + 3) - 0.5f);
                if (T.V[v].x < 0.0f) r.x = -r.x;
            }
            Vec3 t = tang(r, T.N[v]);
            if (t.length() < 1e-6f) t = tang(Vec3(1, 0, 0), T.N[v]);
            if (t.length() < 1e-6f) t = tang(Vec3(0, 1, 0), T.N[v]);
            O[top][v] = unit(t);
            if ((seam || guide) && SL[top][v]) O[top][v] = pin_dir(T.V[v], T.N[v], SL[top][v]);
            Vec3 sd;
            if (use_spots && OL[top][v] == 2 && spot_dir(T.V[v], T.N[v], sd)) O[top][v] = sd;
        }
        smooth_orient(T, O[top], OITERS, 0x1000u + top, use_spots ? olock(top) : lock(top));
        sym_orient(top, O[top]);
        for (int lv = top - 1; lv >= 0; lv--) {
            const Level& F = H[lv];
            O[lv].resize(F.V.size());
            for (uint32_t v = 0; v < F.V.size(); v++) {
                Vec3 t = tang(O[lv + 1][F.parent[v]], F.N[v]);
                O[lv][v] = t.length() > 1e-12f ? unit(t) : O[lv + 1][F.parent[v]];
                if ((seam || guide) && SL[lv][v]) O[lv][v] = pin_dir(F.V[v], F.N[v], SL[lv][v]);
                Vec3 sd;
                if (use_spots && OL[lv][v] == 2 && spot_dir(F.V[v], F.N[v], sd)) O[lv][v] = sd;
            }
            smooth_orient(F, O[lv], OITERS, 0x1000u + lv, use_spots ? olock(lv) : lock(lv));
            sym_orient(lv, O[lv]);
        }
    };
    if (spots.empty()) solve_fields(false);
    else {
        // Twist phase: solve once free, read which way the rows already run round each
        // spot, start the twist there, then solve again with it locked. An arbitrary start
        // makes the rows round the ring bend to meet it, which costs extra pole pairs.
        const bool SPOT_PHASE = quad_flow_dev().spot_phase;   // measured worse (593 -> 670 poles)
        if (SPOT_PHASE) {
            solve_fields(false);
            for (PoleSpot& sp : spots) {
                float cx = 0.0f, cy = 0.0f;
                for (uint32_t v = 0; v < H[0].V.size(); v++) {
                    if (OL[0][v] != 2) continue;
                    const Vec3 d = H[0].V[v] - sp.c;
                    if (tang(d, sp.n).length() > 2.5f * s) continue;   // this spot's ring only
                    const float phi = std::atan2(d.dot(sp.e2), d.dot(sp.e1));
                    const Vec3 o = O[0][v];
                    const float th = std::atan2(o.dot(sp.e2), o.dot(sp.e1));
                    const float a = 4.0f * (th - phi * (float)sp.k * 0.25f);   // 4-way: mod 90 deg
                    cx += std::cos(a); cy += std::sin(a);
                }
                sp.ph = std::atan2(cy, cx) * 0.25f;
            }
        }
        solve_fields(true);
    }
    std::vector<Vec3> P, Pc;
    for (int lv = top; lv >= 0; lv--) {
        const Level& F = H[lv];
        P.resize(F.V.size());
        for (uint32_t v = 0; v < F.V.size(); v++) {
            if (lv == top) P[v] = F.V[v];
            else {
                Vec3 q = F.V[v] + tang(Pc[F.parent[v]] - F.V[v], F.N[v]);
                P[v] = snap_toward(F.V[v], q, O[lv][v], F.N[v], s);
            }
            if (seam && SL[lv][v] == 3) P[v] = onto_seam(P[v], F.N[v]);
            else if (pguide && SLp[lv][v] == 1) P[v] = pguide->onto(P[v], F.N[v]);
        }
        smooth_position(F, O[lv], P, s, PITERS, 0x2000u + lv, plock(lv), pguide);
        sym_position(lv, O[lv], P);
        Pc.swap(P);
    }
    P.swap(Pc);     // level 0's grid points
    const std::vector<Vec3>& o = O[0];

    // Extraction: same grid point -> merge (union-find); one grid step -> grid edge.
    std::vector<uint32_t> par(nv);
    for (uint32_t v = 0; v < nv; v++) par[v] = v;
    auto find = [&](uint32_t x) { while (par[x] != x) { par[x] = par[par[x]]; x = par[x]; } return x; };
    std::vector<uint8_t> step(L0f.ea.size(), 0);
    for (size_t e = 0; e < L0f.ea.size(); e++) {
        const uint32_t a = L0f.ea[e], b = L0f.eb[e];
        const Vec3 nm = unit(L0f.N[a] + L0f.N[b]);
        const Vec3 d = tang(P[b] - P[a], nm) * (1.0f / s);
        const Vec3 A = o[a], B = frame_b(o[a], L0f.N[a]);
        float fu, fv;
        lattice_uv(d.dot(A), d.dot(B), fu, fv);
        const int cu = (int)std::lround(fu), cv = (int)std::lround(fv);
        if (cu == 0 && cv == 0) {
            uint32_t ra = find(a), rb = find(b);
            if (ra != rb) par[std::max(ra, rb)] = std::min(ra, rb);
        } else if (quad ? std::abs(cu) + std::abs(cv) == 1
                        : (cu == 1 && cv == 0) || (cu == 0 && cv == 1) || (cu == -1 && cv == 1) ||
                          (cu == -1 && cv == 0) || (cu == 0 && cv == -1) || (cu == 1 && cv == -1)) {
            step[e] = 1;
        }
    }
    std::vector<uint32_t> cl(nv, 0xFFFFFFFFu), root_id(nv, 0xFFFFFFFFu);
    uint32_t nc = 0;
    for (uint32_t v = 0; v < nv; v++) {
        uint32_t r = find(v);
        if (root_id[r] == 0xFFFFFFFFu) root_id[r] = nc++;
        cl[v] = root_id[r];
    }
    // Cut along the gap. Where two walls run closer than a grid step (the lips at a mouth
    // corner, a slot), the dense verts of one grid point wrap round the bottom of the
    // pocket onto BOTH walls: their mean sits in the air between, the snap lands it on one
    // lip, and the pocket closes over as a bridge that every level inherits (orc,
    // 2026-11-27). So a point whose verts face opposing ways splits in two, one per wall,
    // each placed at the mean of its own dense verts (on its wall, not the shared lattice
    // spot). Dev: CHISEL_FLOW_GAPCUT = 0 off, 1 split, 2 split + edge across the floor.
    static const int GAPCUT = (int)env_float("CHISEL_FLOW_GAPCUT", 0.0f);
    std::vector<uint8_t> cut_c;          // per cluster: 1 = one half of a cut point
    std::vector<uint64_t> cut_pairs;     // the two halves, for the floor edge
    if (GAPCUT > 0 && levels_after > 0) {
        std::vector<Vec3> mn(nc, Vec3(0, 0, 0));
        for (uint32_t v = 0; v < nv; v++) mn[cl[v]] += L0f.N[v];
        std::vector<uint32_t> sa(nc, 0xFFFFFFFFu), sb(nc, 0xFFFFFFFFu);
        std::vector<float> da(nc, 2.0f), db(nc, 2.0f);
        for (uint32_t v = 0; v < nv; v++) {      // seed A: the vert facing most away from the mean
            const uint32_t c = cl[v]; const float d = L0f.N[v].dot(unit(mn[c]));
            if (d < da[c]) { da[c] = d; sa[c] = v; }
        }
        for (uint32_t v = 0; v < nv; v++) {      // seed B: the vert facing most away from A
            const uint32_t c = cl[v]; const float d = L0f.N[v].dot(L0f.N[sa[c]]);
            if (d < db[c]) { db[c] = d; sb[c] = v; }
        }
        std::vector<uint32_t> twin(nc, 0xFFFFFFFFu);
        const uint32_t nc0 = nc;
        for (uint32_t c = 0; c < nc0; c++)
            if (sb[c] != 0xFFFFFFFFu && db[c] < -0.3f) twin[c] = nc++;
        for (uint32_t v = 0; v < nv; v++) {
            const uint32_t c = cl[v];
            if (twin[c] == 0xFFFFFFFFu) continue;
            if (L0f.N[v].dot(L0f.N[sb[c]]) > L0f.N[v].dot(L0f.N[sa[c]])) cl[v] = twin[c];
        }
        cut_c.assign(nc, 0);
        for (uint32_t c = 0; c < nc0; c++)
            if (twin[c] != 0xFFFFFFFFu) { cut_c[c] = cut_c[twin[c]] = 1; cut_pairs.push_back(ekey(c, twin[c])); }
        std::printf("[sdf-flow] gap cut: %zu grid points split across opposing walls\n", cut_pairs.size());
    }
    std::vector<Vec3> CP(nc, Vec3(0, 0, 0)), CN(nc, Vec3(0, 0, 0));
    std::vector<float> ccount(nc, 0.0f);
    for (uint32_t v = 0; v < nv; v++) {
        const uint32_t c = cl[v];
        CP[c] += (!cut_c.empty() && cut_c[c]) ? L0f.V[v] : P[v];
        CN[c] += L0f.N[v]; ccount[c] += 1.0f;
    }
    for (uint32_t c = 0; c < nc; c++) { CP[c] = CP[c] * (1.0f / std::max(1.0f, ccount[c])); CN[c] = unit(CN[c]); }
    // Dev (CHISEL_FLOW_HOMEDBG): each grid point's home = the mean of the dense verts it
    // came from, to catch points that end up on the wrong wall of a narrow gap.
    std::vector<Vec3> HOME;
    std::unordered_set<uint64_t> fill_keys;
    static const bool HOMEDBG = std::getenv("CHISEL_FLOW_HOMEDBG") != nullptr;
    if (HOMEDBG) {
        HOME.assign(nc, Vec3(0, 0, 0));
        for (uint32_t v = 0; v < nv; v++) HOME[cl[v]] += L0f.V[v];
        for (uint32_t c = 0; c < nc; c++) HOME[c] = HOME[c] * (1.0f / ccount[c]);
    }
    // Mirror: a grid point is on the seam if any of its verts was, or if it landed on the
    // seam row anyway (the next row sits 0.87 of a step out). Those snap onto x = 0.
    // Guide: a grid point is on the start line if any of its verts was; slide it onto
    // the line so the row lies on it.
    std::vector<uint8_t> GP;
    if (guide) {
        GP.assign(nc, 0);
        if (pguide) {
            for (uint32_t v = 0; v < nv; v++) if (SLp[0][v] == 1) GP[cl[v]] = 1;
            for (uint32_t c = 0; c < nc; c++) if (GP[c]) CP[c] = pguide->onto(CP[c], CN[c]);
        }
    }
    std::vector<uint8_t> CS;
    if (seam) {
        CS.assign(nc, 0);
        for (uint32_t v = 0; v < nv; v++) if ((*seam)[v]) CS[cl[v]] = 1;
        for (uint32_t c = 0; c < nc; c++) {
            if (CP[c].x < 0.25f * s) CS[c] = 1;
            if (CS[c]) { CP[c].x = 0.0f; CN[c].x = 0.0f; CN[c] = unit(CN[c]); }
        }
    }
    auto is_s = [&](uint32_t c) { return seam && CS[c]; };
    std::vector<uint64_t> gk;
    for (size_t e = 0; e < L0f.ea.size(); e++)
        if (step[e]) { uint32_t a = cl[L0f.ea[e]], b = cl[L0f.eb[e]]; if (a != b) gk.push_back(ekey(a, b)); }
    if (GAPCUT >= 2)
        for (uint64_t k : cut_pairs) gk.push_back(k);   // the pocket floor: the two halves stay joined
    std::sort(gk.begin(), gk.end()); gk.erase(std::unique(gk.begin(), gk.end()), gk.end());
    std::vector<std::vector<uint32_t>> adj(nc);
    for (uint64_t k : gk) { uint32_t a = (uint32_t)(k >> 32), b = (uint32_t)k; adj[a].push_back(b); adj[b].push_back(a); }
    for (auto& L : adj) std::sort(L.begin(), L.end());
    std::vector<uint32_t> tri;
    // Quad flow: the faces of the grid graph, traced round each point's neighbours in
    // turn order (the face left of u->v goes on to v's neighbour just before u, counter-
    // clockwise about the normal). Squares come out as two tris whose shared diagonal is
    // flagged in qd; the odd tri stays a tri, 5 to 8 corners are fanned (the scatter of
    // non-quads a field-aligned grid always has), anything longer is left as a hole for
    // the repair below.
    std::unordered_set<uint64_t> qd;
    uint32_t q_faces[3] = {0, 0, 0};   // quads, tris, 5-8 corners
    if (quad) {
        for (uint32_t x = 0; x < nc; x++) {
            auto& L = adj[x];
            if (L.size() < 2) continue;
            Vec3 t1 = tang(CP[L[0]] - CP[x], CN[x]);
            if (t1.length() < 1e-20f) t1 = tang(Vec3(1, 0, 0), CN[x]);
            t1 = unit(t1);
            const Vec3 t2 = CN[x].cross(t1);
            std::vector<std::pair<float, uint32_t>> ang(L.size());
            for (size_t i = 0; i < L.size(); i++) {
                const Vec3 d = CP[L[i]] - CP[x];
                ang[i] = { std::atan2(d.dot(t2), d.dot(t1)), L[i] };
            }
            std::sort(ang.begin(), ang.end());
            for (size_t i = 0; i < L.size(); i++) L[i] = ang[i].second;
        }
        auto slot = [&](uint32_t v, uint32_t u) {          // u's place in v's turn order
            const auto& L = adj[v];
            for (size_t i = 0; i < L.size(); i++) if (L[i] == u) return (int)i;
            return -1;
        };
        std::unordered_set<uint64_t> used; used.reserve(gk.size() * 2);
        std::vector<uint32_t> f;
        for (uint32_t x = 0; x < nc; x++)
            for (uint32_t y0 : adj[x]) {
                if (used.count(((uint64_t)x << 32) | y0)) continue;
                f.clear();
                uint32_t u = x, v = y0;
                bool ok = true;
                while (true) {
                    used.insert(((uint64_t)u << 32) | v);
                    f.push_back(u);
                    const auto& L = adj[v];
                    const int i = slot(v, u);
                    if (i < 0) { ok = false; break; }
                    const uint32_t w = L[(i + L.size() - 1) % L.size()];
                    u = v; v = w;
                    if (u == x && v == y0) break;
                    if (f.size() > 12 || used.count(((uint64_t)u << 32) | v)) { ok = false; break; }
                }
                if (!ok || f.size() > 8 || f.size() < 3) continue;
                bool all_s = true;
                for (uint32_t c : f) all_s = all_s && is_s(c);
                if (all_s) continue;                       // no sail in the mirror plane
                if (f.size() == 4) {
                    const bool d02 = (CP[f[0]] - CP[f[2]]).length() <= (CP[f[1]] - CP[f[3]]).length();
                    const uint32_t a = d02 ? f[0] : f[1], b = d02 ? f[1] : f[2], c = d02 ? f[2] : f[3], d = d02 ? f[3] : f[0];
                    const uint32_t q6[6] = { a, b, c, a, c, d };
                    tri.insert(tri.end(), q6, q6 + 6);
                    qd.insert(ekey(a, c));
                    q_faces[0]++;
                } else {
                    for (size_t i = 1; i + 1 < f.size(); i++) { tri.push_back(f[0]); tri.push_back(f[i]); tri.push_back(f[i + 1]); }
                    q_faces[f.size() == 3 ? 1 : 2]++;
                }
            }
    }
    for (uint64_t k : gk) {                      // closed triplets x < y < z, each found once
        if (quad) break;
        const uint32_t x = (uint32_t)(k >> 32), y = (uint32_t)k;
        const auto& A = adj[x]; const auto& B = adj[y];
        size_t i = 0, j = 0;
        while (i < A.size() && j < B.size()) {
            if (A[i] < B[j]) i++; else if (B[j] < A[i]) j++;
            else {
                const uint32_t z = A[i];
                if (z > y && !(is_s(x) && is_s(y) && is_s(z))) {   // no sail in the mirror plane
                    Vec3 fn = (CP[y] - CP[x]).cross(CP[z] - CP[x]);
                    if (fn.dot(CN[x] + CN[y] + CN[z]) >= 0.0f) { tri.push_back(x); tri.push_back(y); tri.push_back(z); }
                    else { tri.push_back(x); tri.push_back(z); tri.push_back(y); }
                }
                i++; j++;
            }
        }
    }

    // Repair: drop every tri on an edge shared by more than two; where two holes
    // then touch at a vert (two boundary edges leave it), drop that vert's tris so
    // they become one hole; repeat; then fill each small hole with a fan round its
    // middle. Anything it can't untangle in a few passes: give up.
    // Mirror: the half is open along the seam, so there the rule turns over: an edge
    // between two seam points must have ONE tri (its twin comes with the reflection;
    // two would be four once reflected), and every seam point must lie on such an edge
    // (one inside the half would get a second, mirrored fan).
    auto edge_counts = [&](std::unordered_map<uint64_t, int>& ec) {
        ec.clear(); ec.reserve(tri.size());
        for (size_t t = 0; t < tri.size(); t += 3)
            for (int i = 0; i < 3; i++) ec[ekey(tri[t+i], tri[t+(i+1)%3])]++;
    };
    std::unordered_map<uint64_t, int> ec;
    std::unordered_map<uint32_t, uint32_t> next;   // boundary half-edge a->b (tri winds a->b, alone on it)
    // One sweep of the rules above: fills next, collects the verts to drop.
    auto classify = [&](std::unordered_set<uint32_t>& bad_v) {
        edge_counts(ec);
        next.clear();
        bool bad = false;
        std::unordered_set<uint32_t> on_edge;   // seam points on a seam edge
        for (size_t t = 0; t < tri.size(); t += 3)
            for (int i = 0; i < 3; i++) {
                uint32_t a = tri[t+i], b = tri[t+(i+1)%3];
                int c = ec[ekey(a, b)];
                const bool se = is_s(a) && is_s(b);
                if (c > 2 || (se && c == 2)) { bad_v.insert(a); bad_v.insert(b); bad = true; }
                else if (c == 1) {
                    if (next.count(a)) { bad_v.insert(a); bad = true; }
                    next[a] = b;
                    if (se) { on_edge.insert(a); on_edge.insert(b); }
                }
            }
        if (seam)
            for (uint32_t x : tri)
                if (CS[x] && !on_edge.count(x)) { bad_v.insert(x); bad = true; }
        return bad;
    };
    uint32_t dropped = 0, notches = 0;
    bool tangled = true;
    for (int pass = 0; pass < 6 && tangled; pass++) {
        std::unordered_set<uint32_t> bad_v;
        tangled = classify(bad_v);
        if (!tangled) break;
        std::vector<uint32_t> keep; keep.reserve(tri.size());
        for (size_t t = 0; t < tri.size(); t += 3) {
            if (bad_v.count(tri[t]) || bad_v.count(tri[t+1]) || bad_v.count(tri[t+2])) { dropped++; continue; }
            keep.insert(keep.end(), &tri[t], &tri[t] + 3);
        }
        tri.swap(keep);
    }
    uint32_t holes = 0;
    // Zigzag strip across a hole, from both ends of the loop toward the middle: no new
    // vert, every vert gains a couple of edges at most. (A fan round a middle vert made it
    // a pole with one edge per hole edge, and the user found those as pimples once
    // subdivided, 2026-11-27.) Boundary edge a->b in the mesh => each new tri carries b->a.
    // The closing edge L.back() -> L[0] needn't exist: then the strip leaves it open as
    // L[0] -> L.back(), which is how a notch in the seam is closed with a seam edge.
    auto zigzag = [&](const std::vector<uint32_t>& L) {
        size_t i = 0, k = L.size() - 1;
        auto fk = [&](uint32_t a, uint32_t b, uint32_t c) {
            if (!HOMEDBG) return;
            uint32_t x[3] = {a, b, c}; std::sort(x, x + 3);
            fill_keys.insert(((uint64_t)x[0] << 42) ^ ((uint64_t)x[1] << 21) ^ (uint64_t)x[2]);
        };
        while (k - i >= 2) {
            tri.push_back(L[i + 1]); tri.push_back(L[i]); tri.push_back(L[k]); fk(L[i + 1], L[i], L[k]);
            i++;
            if (k - i < 2) break;
            tri.push_back(L[k]); tri.push_back(L[k - 1]); tri.push_back(L[i]); fk(L[k], L[k - 1], L[i]);
            k--;
        }
    };
    if (!tangled) {
        std::unordered_set<uint32_t> seen;
        for (auto& kv : next) {
            if (seen.count(kv.first)) continue;
            std::vector<uint32_t> loop;
            uint32_t v = kv.first;
            // The seam loop runs the whole length of the cut, so no cap on the mirror.
            while (!seen.count(v)) {
                seen.insert(v); loop.push_back(v);
                auto it = next.find(v);
                if (it == next.end() || (!seam && loop.size() > 48)) { tangled = true; break; }
                v = it->second;
            }
            if (tangled) break;
            if (v != kv.first || loop.size() < 3) { tangled = true; break; }
            size_t s0 = loop.size();
            for (size_t i = 0; i < loop.size() && s0 == loop.size(); i++) if (is_s(loop[i])) s0 = i;
            if (s0 == loop.size()) {               // an ordinary hole
                if (loop.size() > 48) { tangled = true; break; }
                zigzag(loop);
                holes++;
                continue;
            }
            // Touches the seam: start at a seam point, and between each seam point and the
            // next fill the dip (if any) up to a new seam edge. A run with no dip is seam already.
            std::rotate(loop.begin(), loop.begin() + s0, loop.end());
            for (size_t i = 0; i < loop.size() && !tangled; ) {
                size_t j = i + 1;
                while (j < loop.size() && !is_s(loop[j])) j++;
                if (j > i + 1) {
                    std::vector<uint32_t> run(loop.begin() + i, loop.begin() + j);
                    const uint32_t B = j < loop.size() ? loop[j] : loop[0];
                    if (B != run[0]) run.push_back(B);
                    if (run.size() < 3 || run.size() > 50) tangled = true;
                    else { zigzag(run); notches++; }
                }
                i = j;
            }
            if (tangled) break;
        }
    }
    if (tangled) {
        std::printf("[sdf-flow] Flow: result has tangled holes, keeping the plain merge\n");
        return false;
    }
    // A lone tri the drops cut free has a 3-edge hole all round it, and the fill above
    // closes that with a back-to-back twin: a two-tri pillow. Its edges count 2, so it
    // passes, but a split turns it into edges shared by four. Drop every tri that comes
    // twice (same three corners), both copies.
    uint32_t pillows = 0;
    {
        std::unordered_map<uint64_t, uint32_t> seen3; seen3.reserve(tri.size() / 3);
        auto key3 = [&](size_t t) {
            uint32_t a = tri[t], b = tri[t+1], c = tri[t+2];
            if (a > b) std::swap(a, b);
            if (b > c) std::swap(b, c);
            if (a > b) std::swap(a, b);
            return ((uint64_t)a * 0x9E3779B97F4A7C15ull) ^ ((uint64_t)b << 21) ^ ((uint64_t)c << 42) ^ c;
        };
        auto same = [&](size_t s, size_t t) {
            uint32_t x[3] = { tri[s], tri[s+1], tri[s+2] }, y[3] = { tri[t], tri[t+1], tri[t+2] };
            std::sort(x, x + 3); std::sort(y, y + 3);
            return x[0] == y[0] && x[1] == y[1] && x[2] == y[2];
        };
        std::vector<uint8_t> dup(tri.size() / 3, 0);
        for (size_t t = 0; t < tri.size(); t += 3) {
            auto ins = seen3.emplace(key3(t), (uint32_t)(t / 3));
            if (!ins.second && same(ins.first->second * 3, t)) { dup[t / 3] = 1; dup[ins.first->second] = 1; }
        }
        std::vector<uint32_t> keep; keep.reserve(tri.size());
        for (size_t t = 0; t < tri.size(); t += 3) {
            if (dup[t / 3]) { pillows++; continue; }
            keep.insert(keep.end(), &tri[t], &tri[t] + 3);
        }
        tri.swap(keep);
    }
    // One winding throughout. Each tri picked its own at extraction (from its corners'
    // normals) and fills follow their hole's loop, so a small patch could come out wound
    // against its neighbours: well-shaped tris facing exactly inward, which no untangle
    // can fix and the splits turn into 16 each (2026-11-27). Walk the tris across shared
    // edges, turning each to agree with the one it was reached from; then turn a whole
    // piece over if most of its area faces against the surface normals.
    uint32_t rewound = 0;
    {
        const size_t ntri = tri.size() / 3;
        std::unordered_map<uint64_t, std::pair<int32_t, int32_t>> et; et.reserve(tri.size());
        for (size_t t = 0; t < ntri; t++)
            for (int i = 0; i < 3; i++) {
                auto ins = et.emplace(ekey(tri[t*3+i], tri[t*3+(i+1)%3]), std::make_pair((int32_t)t, -1));
                if (!ins.second) ins.first->second.second = (int32_t)t;
            }
        auto winds = [&](size_t t, uint32_t a, uint32_t b) {   // does t run a -> b?
            for (int i = 0; i < 3; i++) if (tri[t*3+i] == a && tri[t*3+(i+1)%3] == b) return true;
            return false;
        };
        std::vector<uint8_t> done(ntri, 0);
        std::vector<uint32_t> piece, q;
        for (size_t s0 = 0; s0 < ntri; s0++) {
            if (done[s0]) continue;
            piece.clear(); q.assign(1, (uint32_t)s0); done[s0] = 1;
            uint32_t flipped_here = 0;
            while (!q.empty()) {
                const uint32_t t = q.back(); q.pop_back(); piece.push_back(t);
                for (int i = 0; i < 3; i++) {
                    const uint32_t a = tri[t*3+i], b = tri[t*3+(i+1)%3];
                    const auto& e = et[ekey(a, b)];
                    const int32_t u = e.first == (int32_t)t ? e.second : e.first;
                    if (u < 0 || done[u]) continue;
                    done[u] = 1;
                    if (winds(u, a, b)) { std::swap(tri[u*3+1], tri[u*3+2]); flipped_here++; }   // must run b -> a
                    q.push_back((uint32_t)u);
                }
            }
            double vote = 0.0;
            for (uint32_t t : piece) {
                const Vec3 a = CP[tri[t*3]], b = CP[tri[t*3+1]], c = CP[tri[t*3+2]];
                vote += (double)(b - a).cross(c - a).dot(CN[tri[t*3]] + CN[tri[t*3+1]] + CN[tri[t*3+2]]);
            }
            if (vote < 0.0) {
                for (uint32_t t : piece) std::swap(tri[t*3+1], tri[t*3+2]);
                flipped_here = (uint32_t)piece.size() - flipped_here;
            }
            rewound += flipped_here;
        }
    }
    {
        std::unordered_set<uint32_t> bad_v;
        const bool bad = classify(bad_v);
        size_t bad_edges = 0;
        for (auto& kv : ec) {
            const uint32_t a = (uint32_t)(kv.first >> 32), b = (uint32_t)kv.first;
            if (kv.second != ((is_s(a) && is_s(b)) ? 1 : 2)) bad_edges++;
        }
        if (bad || bad_edges) {
            std::printf("[sdf-flow] Flow: %zu edges still open or shared after repair (%zu bad points), keeping the plain merge\n",
                        bad_edges, bad_v.size());
            return false;
        }
    }

    // Clean the coarse grid itself: flips + pole walk move its dislocations (5/7 pairs)
    // until they cancel. Done here, on the grid, every split level inherits the clean
    // topology (a split never adds a pole), so L0 of a rebuild is as clean as the top.
    // Mirror self-check: edges that would come out wrong once reflected (a seam-seam
    // edge needs exactly one tri, every other edge two). Cheap next to the rest.
    auto seam_faults = [&]() {
        if (!seam) return (size_t)0;
        edge_counts(ec);
        size_t bad = 0;
        for (auto& kv : ec) {
            const uint32_t a = (uint32_t)(kv.first >> 32), b = (uint32_t)kv.first;
            if (kv.second != ((CS[a] && CS[b]) ? 1 : 2)) bad++;
        }
        return bad;
    };
    // on: a seam point, which moves within x = 0 only.
    auto snap_pt = [&](Vec3 p, bool on) {
        if (on) p.x = 0.0f;
        for (int it = 0; it < 4; it++) {
            Vec3 g = grad(p);
            if (on) g.x = 0.0f;
            if (g.length() < 1e-12f) break;
            p = p - unit(g) * sample_field(field, grid, p);
        }
        return p;
    };
    size_t base_folds[2] = {0, 0}, top_folds[2] = {0, 0};
    // Untangle folds. Where a feature (a fang, a lip edge) is narrower than a grid
    // cell, a tri's corners each snap onto the surface but on opposite sides of it, and
    // the tri faces inward. Every corner of a folded tri moves to its neighbours'
    // average and re-snaps; rounds widen to the next ring if a fold holds on. P must
    // already lie on the surface. Returns {folds before, folds after}.
    auto untangle = [&](std::vector<Vec3>& P, const std::vector<uint32_t>& T) {
        const uint32_t nv = (uint32_t)P.size();
        const size_t nt = T.size() / 3;
        std::vector<uint32_t> off(nv + 1, 0), vt(T.size());
        for (uint32_t x : T) off[x + 1]++;
        for (uint32_t v = 0; v < nv; v++) off[v + 1] += off[v];
        { std::vector<uint32_t> fill(off.begin(), off.end() - 1);
          for (size_t t = 0; t < nt; t++) for (int c = 0; c < 3; c++) vt[fill[T[t*3+c]]++] = (uint32_t)t; }
        auto folded = [&](size_t t) {
            const Vec3 a = P[T[t*3]], b = P[T[t*3+1]], c = P[T[t*3+2]];
            const Vec3 n = (b - a).cross(c - a);
            return n.dot(grad((a + b + c) * (1.0f / 3.0f))) < 0.0f;
        };
        std::vector<uint32_t> bad;
        for (size_t t = 0; t < nt; t++) if (folded(t)) bad.push_back((uint32_t)t);
        const size_t before = bad.size();
        std::vector<uint8_t> mark(nv, 0);
        std::vector<uint32_t> verts;
        for (int round = 0; round < 24 && !bad.empty(); round++) {
            verts.clear();
            for (uint32_t t : bad) for (int c = 0; c < 3; c++) {
                const uint32_t v = T[t*3+c];
                if (!mark[v]) { mark[v] = 1; verts.push_back(v); }
            }
            if (round >= 8) {   // stubborn: take the next ring too
                const size_t n0 = verts.size();
                for (size_t i = 0; i < n0; i++)
                    for (uint32_t j = off[verts[i]]; j < off[verts[i] + 1]; j++)
                        for (int c = 0; c < 3; c++) {
                            const uint32_t u = T[vt[j]*3+c];
                            if (!mark[u]) { mark[u] = 1; verts.push_back(u); }
                        }
            }
            std::vector<Vec3> np(verts.size());
            for (size_t i = 0; i < verts.size(); i++) {
                const uint32_t v = verts[i];
                Vec3 sum(0, 0, 0); float w = 0.0f;
                for (uint32_t j = off[v]; j < off[v + 1]; j++)
                    for (int c = 0; c < 3; c++) {
                        const uint32_t u = T[vt[j]*3+c];
                        if (u != v) { sum = sum + P[u]; w += 1.0f; }
                    }
                // A seam point's average with its mirrored neighbours = this one at x = 0.
                np[i] = w > 0.0f ? snap_pt(sum * (1.0f / w), is_s(v)) : P[v];
            }
            for (size_t i = 0; i < verts.size(); i++) { P[verts[i]] = np[i]; mark[verts[i]] = 0; }
            bad.clear();
            for (size_t t = 0; t < nt; t++) if (folded(t)) bad.push_back((uint32_t)t);
        }
        return std::make_pair(before, bad.size());
    };
    // Quads: even the grid out. The position field lays points where the grid lines
    // cross, and where the surface curves hard (an eye socket) a row gets squeezed:
    // bunched squares, some folded. Each point moves halfway to the mean of its
    // squares' edge neighbours (hidden diagonals left out, so a square pulls square), in
    // the tangent plane, then snaps back onto the surface. A point on the seam or on a
    // Flow line averages only its row, so it slides along it. Line ends stay put.
    static const int QRELAX = (int)env_float("CHISEL_QUAD_RELAX", 6.0f);   // dev: rounds
    auto quad_relax = [&](std::vector<Vec3>& P, const std::vector<uint32_t>& T, int rounds) {
        if (!quad || rounds <= 0) return;
        const uint32_t nv = (uint32_t)P.size();
        std::vector<uint64_t> E; E.reserve(T.size());
        for (size_t t = 0; t < T.size(); t += 3)
            for (int i = 0; i < 3; i++) {
                const uint64_t k = ekey(T[t+i], T[t+(i+1)%3]);
                if (!qd.count(k)) E.push_back(k);
            }
        std::sort(E.begin(), E.end());
        E.erase(std::unique(E.begin(), E.end()), E.end());
        std::vector<uint32_t> off(nv + 1, 0), adj(E.size() * 2);
        for (uint64_t k : E) { off[(uint32_t)(k >> 32) + 1]++; off[(uint32_t)k + 1]++; }
        for (uint32_t v = 0; v < nv; v++) off[v + 1] += off[v];
        { std::vector<uint32_t> fill(off.begin(), off.end() - 1);
          for (uint64_t k : E) { const uint32_t a = (uint32_t)(k >> 32), b = (uint32_t)k;
                                 adj[fill[a]++] = b; adj[fill[b]++] = a; } }
        auto row = [&](uint32_t v) -> int {
            if (is_s(v)) return 1;
            if (guide && v < GP.size() && GP[v]) return 2;
            return 0;
        };
        std::vector<Vec3> np(nv);
        // Dev (CHISEL_QUAD_SPRING = rounds, after the plain rounds): every square edge a
        // spring of one rest length, the median edge. A socket crowds the rim (short
        // edges, pushing) and stretches the floor (long ones, pulling), so the points
        // spread rim to floor and sizes even out without changing who joins whom: no
        // new poles. Tangent-plane steps, re-snapped; seam and line points stay put.
        const int SPRING = quad_flow_dev().spring;   // dev knob (CHISEL_QUAD_SPRING / presets)
        float rest = 0.0f;
        if (SPRING > 0) {
            std::vector<float> L; L.reserve(E.size());
            for (uint64_t k : E) L.push_back((P[(uint32_t)(k >> 32)] - P[(uint32_t)k]).length());
            std::nth_element(L.begin(), L.begin() + L.size() / 2, L.end());
            rest = L.empty() ? 0.0f : L[L.size() / 2];
        }
        for (int r = 0; r < SPRING && rest > 0.0f; r++) {
            for (uint32_t v = 0; v < nv; v++) {
                // A seam or line point springs only to its own row's neighbours, so it
                // slides along the row (spacing evens out there too); a line end stays.
                const int rv = row(v);
                Vec3 f(0, 0, 0); int cnt = 0;
                for (uint32_t j = off[v]; j < off[v + 1]; j++) {
                    if (rv != 0 && row(adj[j]) != rv) continue;
                    const Vec3 e = P[adj[j]] - P[v];
                    const float l = e.length();
                    if (l > 1e-12f) { f = f + e * ((l - rest) / l); cnt++; }
                }
                if (cnt == 0 || (rv != 0 && cnt < 2)) { np[v] = P[v]; continue; }
                f = f * (1.0f / (float)cnt);
                const Vec3 n = unit(grad(P[v]));
                f = f - n * f.dot(n);
                const float fl = f.length(), cap = 0.5f * rest;   // no step past half an edge
                if (fl > cap) f = f * (cap / fl);
                Vec3 p = P[v] + f * 0.5f;
                if (rv == 2) p = pguide->onto(p, n);
                np[v] = snap_pt(p, rv == 1);
            }
            P.swap(np);
        }
        for (int r = 0; r < rounds; r++) {
            for (uint32_t v = 0; v < nv; v++) {
                const int rv = row(v);
                Vec3 sum(0, 0, 0); int cnt = 0;
                for (uint32_t j = off[v]; j < off[v + 1]; j++) {
                    const uint32_t u = adj[j];
                    if (rv != 0 && row(u) != rv) continue;
                    sum = sum + P[u]; cnt++;
                }
                if (cnt == 0 || (rv != 0 && cnt < 2)) { np[v] = P[v]; continue; }
                const Vec3 n = unit(grad(P[v]));
                Vec3 d = sum * (1.0f / (float)cnt) - P[v];
                d = d - n * d.dot(n);
                Vec3 p = P[v] + d * 0.5f;
                if (rv == 2) p = pguide->onto(p, n);
                np[v] = snap_pt(p, rv == 1);
            }
            P.swap(np);
        }
    };

    {
        std::vector<uint32_t> remap(CP.size(), 0xFFFFFFFFu);
        Mesh base;
        std::vector<uint32_t> bidx; bidx.reserve(tri.size());
        std::vector<uint8_t> bseam, bpin;
        for (uint32_t x : tri) {
            if (remap[x] == 0xFFFFFFFFu) {
                remap[x] = (uint32_t)base.pos_x.size();
                Vec3 p = snap_pt(CP[x], is_s(x));
                base.pos_x.push_back(p.x); base.pos_y.push_back(p.y); base.pos_z.push_back(p.z);
                if (seam) bseam.push_back(CS[x]);
                if (guide) bpin.push_back(GP[x]);
            }
            bidx.push_back(remap[x]);
        }
        base.indices = std::move(bidx);
        if (seam) CS.swap(bseam);
        if (guide) GP.swap(bpin);
        if (HOMEDBG) {
            std::vector<Vec3> h2(base.pos_x.size());
            for (size_t x = 0; x < remap.size(); x++) if (remap[x] != 0xFFFFFFFFu) h2[remap[x]] = HOME[x];
            HOME.swap(h2);
            uint32_t nj = 0;
            for (size_t v = 0; v < HOME.size(); v++)
                if ((Vec3(base.pos_x[v], base.pos_y[v], base.pos_z[v]) - HOME[v]).length() > 0.5f * s) nj++;
            std::printf("DBGHOME before clean-up: %u of %zu points sit > half a step from home\n", nj, HOME.size());
        }
        if (quad) {   // the flags follow the compaction
            std::unordered_set<uint64_t> q2; q2.reserve(qd.size());
            for (uint64_t k : qd) {
                const uint32_t a = remap[(uint32_t)(k >> 32)], b = remap[(uint32_t)k];
                if (a != 0xFFFFFFFFu && b != 0xFFFFFFFFu) q2.insert(ekey(a, b));
            }
            qd.swap(q2);
        }
        // Quads: their own clean-up (quad_clean above). Dev: CHISEL_QUAD_CLEAN = rounds,
        // 0 = off (the first-cut grid, byte-identical).
        const int QCLEAN = quad_flow_dev().clean;
        if (quad && QCLEAN > 0) {
            const uint32_t n0 = base.vertex_count();
            std::vector<Vec3> P(n0);
            for (uint32_t v = 0; v < n0; v++) P[v] = Vec3(base.pos_x[v], base.pos_y[v], base.pos_z[v]);
            std::vector<uint32_t> rm;
            // Where poles may go (drawn/found Flow lines only). A line's size = its extent over
            // the model's; under PLACE_R0 it pushes poles away (dearer, up to x4 at its
            // feet), over it it draws them in (cheaper, down to x0.5): the eyes keep their
            // loops, the mouth arc and the open surface take the leftovers. Falls off over
            // 3 grid steps. Dev: CHISEL_QUAD_PLACE = strength (0 = off), _R0, _DEBUG (zone counts).
            // Limit: a patch fenced in by lines keeps its poles (its corners fix how many it
            // needs), so poles only move within their patch, never across a line.
            const float PLACE_K  = quad_flow_dev().place_k;
            const float PLACE_R0 = quad_flow_dev().place_r0;
            std::vector<float> place;
            if (guide && !guide->plane && PLACE_K > 0.0f && !guide->stroke_end.empty()) {
                Vec3 lo = P[0], hi = P[0];
                for (const Vec3& q : P) { lo = Vec3(std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z));
                                           hi = Vec3(std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z)); }
                const float size = (hi - lo).length();
                const float R = 3.0f * s;
                place.assign(n0, 1.0f);
                uint32_t s0 = 0;
                for (uint32_t e : guide->stroke_end) {
                    if (e < s0 + 2) { s0 = e; continue; }
                    Vec3 a = guide->pts[s0], b = guide->pts[s0];
                    for (uint32_t i = s0; i < e; i++) { const Vec3 q = guide->pts[i];
                        a = Vec3(std::min(a.x, q.x), std::min(a.y, q.y), std::min(a.z, q.z));
                        b = Vec3(std::max(b.x, q.x), std::max(b.y, q.y), std::max(b.z, q.z)); }
                    const float ext = std::max((b - a).length(), 1e-6f);
                    const float c = std::min(3.0f, std::max(-0.5f, PLACE_K * (PLACE_R0 * size / ext - 1.0f)));
                    for (uint32_t v = 0; v < n0; v++) {
                        float d2 = 1e30f;
                        for (uint32_t i = s0; i < e; i++) d2 = std::min(d2, (P[v] - guide->pts[i]).dot(P[v] - guide->pts[i]));
                        if (d2 < 9.0f * R * R) place[v] += c * std::exp(-d2 / (R * R));
                    }
                    s0 = e;
                }
                for (float& w : place) w = std::min(4.0f, std::max(0.25f, w));
                if (std::getenv("CHISEL_QUAD_PLACE_DEBUG")) {
                    int hi_n = 0, lo_n = 0; double el = 0; size_t ne = 0;
                    for (float w : place) { hi_n += w > 1.5f; lo_n += w < 0.8f; }
                    for (size_t t = 0; t + 2 < base.indices.size(); t += 3) { el += (P[base.indices[t]] - P[base.indices[t+1]]).length(); ne++; }
                    std::printf("[sdf-flow] place: R %.4f, base edge %.4f, size %.3f, %d dear / %d cheap of %u\n",
                                R, ne ? el / ne : 0.0, size, hi_n, lo_n, n0);
                }
            }
            // Pole spots: the grid point holding each spot's pole (the nearest one with the
            // wanted edge count within 2 steps, else the nearest point) is told that count.
            std::vector<uint8_t> want;
            if (!spots.empty()) {
                want.assign(n0, 0);
                std::vector<uint32_t> cnt(n0, 0);
                for (size_t t = 0; t < base.indices.size(); t += 3)
                    for (int j = 0; j < 3; j++) {
                        const uint32_t a = base.indices[t + j], b = base.indices[t + (j+1)%3];
                        if (!qd.count(ekey(a, b))) cnt[a]++;   // each polygon edge once (as a -> b in one of its two tris)
                    }
                for (const PoleSpot& sp : spots) {
                    const int wv = sp.k > 0 ? 3 : 5;
                    uint32_t best = 0, near = 0; float bd = 1e30f, nd = 1e30f;
                    for (uint32_t v = 0; v < n0; v++) {
                        const float d = (P[v] - sp.c).length();
                        if (d < nd) { nd = d; near = v; }
                        if ((int)cnt[v] == wv && d < bd && d < 2.0f * s) { bd = d; best = v; }
                    }
                    // a lone tri nearer than that pole is the pole (its centre becomes a 3 once split)
                    float td = 1e30f; size_t tt = 0;
                    for (size_t t = 0; t < base.indices.size(); t += 3) {
                        const uint32_t a = base.indices[t], b = base.indices[t+1], c = base.indices[t+2];
                        if (qd.count(ekey(a, b)) || qd.count(ekey(b, c)) || qd.count(ekey(c, a))) continue;
                        const float d = ((P[a] + P[b] + P[c]) * (1.0f / 3.0f) - sp.c).length();
                        if (d < td) { td = d; tt = t; }
                    }
                    if (wv == 3 && td < std::min(bd, s)) {
                        for (int j = 0; j < 3; j++) want[base.indices[tt + j]] = 255;
                    } else if (bd < 1e29f) want[best] = (uint8_t)wv;
                    else want[near] = (uint8_t)wv;
                    std::printf("[sdf-flow] pole spot: %s, %.2f steps off\n",
                                (wv == 3 && td < std::min(bd, s)) ? "lone tri" : bd < 1e29f ? "pole" : "plain point (none near)",
                                ((wv == 3 && td < std::min(bd, s)) ? td : bd < 1e29f ? bd : nd) / s);
                }
            }
            const auto qs = quad_clean(P, base.indices, qd, seam ? &CS : nullptr, guide ? &GP : nullptr, QCLEAN,
                                       [&](Vec3 p, bool on) { return snap_pt(p, on); },
                                       [&](Vec3 p) { return unit(grad(p)); }, rm, place.empty() ? nullptr : &place,
                                       want.empty() ? nullptr : &want);
            base.pos_x.resize(P.size()); base.pos_y.resize(P.size()); base.pos_z.resize(P.size());
            for (size_t v = 0; v < P.size(); v++) { base.pos_x[v] = P[v].x; base.pos_y[v] = P[v].y; base.pos_z[v] = P[v].z; }
            if (HOMEDBG) {
                std::vector<Vec3> h2(P.size());
                for (size_t x = 0; x < rm.size(); x++) if (rm[x] != 0xFFFFFFFFu) h2[rm[x]] = HOME[x];
                HOME.swap(h2);
            }
            std::printf("[sdf-flow] quad clean-up: poles %u -> %u, lone tris %u -> %u (%u doublets, %u tri pairs, %u tri steps, %u collapses, %u rotations, %u walk steps, %u pair steps)%s\n",
                        qs.poles0, qs.poles1, qs.tris0, qs.tris1, qs.doublets, qs.tripairs, qs.tristeps, qs.collapses, qs.rotations, qs.walks, qs.pairsteps,
                        qs.reverted ? " REVERTED" : "");
        }
        // Mirror: seam points stay put and no flip lays an edge in the mirror plane.
        // Quads: no flips or walk, they would cut across the squares (the 4-way grid's
        // poles are its own; a triangle walk would only scramble the pairs).
        if (guide) g_pin = &GP;
        if (!quad) flip_valence(base, seam ? &CS : nullptr, 3);
        static const int BWALK = (int)env_float("CHISEL_FLOW_BASE_WALK", 90.0f);   // dev
        if (BWALK > 0 && !quad) reduce_poles(base, field, grid, seam ? &CS : nullptr, BWALK);
        g_pin = nullptr;
        const uint32_t bv = base.vertex_count();
        CP.resize(bv); CN.resize(bv);
        for (uint32_t v = 0; v < bv; v++) CP[v] = snap_pt(Vec3(base.pos_x[v], base.pos_y[v], base.pos_z[v]), is_s(v));
        tri = base.indices;
        if (const size_t f = seam_faults()) {
            std::printf("[sdf-flow] Flow: grid clean-up broke the seam (%zu edges), keeping the plain merge\n", f);
            return false;
        }
        quad_relax(CP, tri, QRELAX);
        const auto uf = untangle(CP, tri);
        base_folds[0] = uf.first; base_folds[1] = uf.second;
        for (uint32_t v = 0; v < bv; v++) {
            CN[v] = grad(CP[v]);
            if (is_s(v)) CN[v].x = 0.0f;
            CN[v] = unit(CN[v]);
        }
    }
    // Tris straying more than half a mean edge off the surface (sampled at 6 points
    // each): where the grid spans a gap narrower than a cell (between two lips, round a
    // hooked fang) or a hole fill lies flat across a crevice. snap: corners onto the
    // surface first (the coarse grid's corners aren't yet).
    auto count_strays = [&](bool snap) {
        double el = 0.0;
        for (size_t t = 0; t < tri.size(); t += 3) el += (CP[tri[t]] - CP[tri[t+1]]).length();
        const float tol = 0.5f * (float)(el / (double)std::max<size_t>(1, tri.size() / 3));
        static const float W[6][3] = {{1/3.f,1/3.f,1/3.f},{.6f,.2f,.2f},{.2f,.6f,.2f},{.2f,.2f,.6f},{.5f,.5f,0},{0,.5f,.5f}};
        auto at = [&](uint32_t v) { return snap ? snap_pt(CP[v], is_s(v)) : CP[v]; };
        uint32_t strays = 0;
        for (size_t t = 0; t < tri.size(); t += 3) {
            const Vec3 a = at(tri[t]), b = at(tri[t+1]), c = at(tri[t+2]);
            for (auto& w : W)
                if (std::fabs(sample_field(field, grid, a * w[0] + b * w[1] + c * w[2])) > tol) { strays++; break; }
        }
        return strays;
    };
    auto stash = [&]() {
        g_flow_base.pos.resize(CP.size() * 3);
        for (size_t v = 0; v < CP.size(); v++) {
            Vec3 p = snap_pt(CP[v], is_s((uint32_t)v));
            g_flow_base.pos[v*3] = p.x; g_flow_base.pos[v*3+1] = p.y; g_flow_base.pos[v*3+2] = p.z;
        }
        g_flow_base.idx = tri;
        if (seam) {   // the rebuild wants the whole model: reflect, seam points shared
            const uint32_t n = (uint32_t)CP.size();
            std::vector<uint32_t> refl(n);
            for (uint32_t v = 0; v < n; v++) {
                if (CS[v]) { refl[v] = v; continue; }
                refl[v] = (uint32_t)(g_flow_base.pos.size() / 3);
                g_flow_base.pos.push_back(-g_flow_base.pos[v*3]);
                g_flow_base.pos.push_back( g_flow_base.pos[v*3+1]);
                g_flow_base.pos.push_back( g_flow_base.pos[v*3+2]);
            }
            const size_t tn = tri.size();
            for (size_t t = 0; t < tn; t += 3) {
                g_flow_base.idx.push_back(refl[tri[t]]);
                g_flow_base.idx.push_back(refl[tri[t+2]]);
                g_flow_base.idx.push_back(refl[tri[t+1]]);
            }
        }
        g_flow_base.levels = levels_after;
        double el = 0.0;
        for (size_t t = 0; t < tri.size(); t += 3) el += (CP[tri[t]] - CP[tri[t+1]]).length();
        g_flow_base.edge = (float)(el / (double)std::max<size_t>(1, tri.size() / 3));
    };

    // Split every tri into 4 (edge midpoints), SUBDIV times: a regular grid stays
    // regular (each new vert has 6 edges), so this buys back the density the wide
    // grid gave up. Spacing 3.3 + 2 splits lands on the plain merge's vertex count at the
    // same Detail (the user saw 1.2M -> 100k without splits, and -33% at spacing 4).
    for (int sd = 0; sd < splits; sd++) {
        // Levels after: hand over only the grid. The merge keeps its dense surface, which
        // the rebuild wraps every level onto; a split-up coarse grid as that target lost
        // anything thinner than a cell (a fang vanished whole).
        if (levels_after > 0 && sd == splits - levels_after) {
            // Adaptive base. A grid this coarse spans any gap narrower than a cell
            // (between two lips, round a hooked fang) and rounds off tips, and every level
            // is this grid split up: L0..L2 carry the bridge however well the top wraps.
            // So refine the base where it strays: split each tri that strays more than
            // half an edge off the surface (neighbours split to match, no T-junctions),
            // and place each new point by casting along the normal onto the surface, not
            // by nearest point: a bridge over a groove then drops INTO the groove instead
            // of snapping back onto a lip. A few rounds (each halves the tris it touches),
            // then flips + pole walk tidy the splits. The levels are even splits of the
            // base, so refined spots stay denser at every level: that's the price.
            // Whatever still strays after that -> step aside as before (the guard).
            // Dev hook: CHISEL_FLOW_ADAPT = rounds (0 = guard only, the old behaviour).
            static const int ADAPT = (int)env_float("CHISEL_FLOW_ADAPT", 0.0f);   // off until L3 comes out clean (see flow-handoff.md)
            if (ADAPT > 0) for (size_t v = 0; v < CP.size(); v++) CP[v] = snap_pt(CP[v], is_s((uint32_t)v));
            float tol;
            {
                double el = 0.0;
                for (size_t t = 0; t < tri.size(); t += 3) el += (CP[tri[t]] - CP[tri[t+1]]).length();
                tol = 0.5f * (float)(el / (double)std::max<size_t>(1, tri.size() / 3));
            }
            // Per tri: does it stray more than tol off the surface (6 samples)?
            static const float SW[6][3] = {{1/3.f,1/3.f,1/3.f},{.6f,.2f,.2f},{.2f,.6f,.2f},{.2f,.2f,.6f},{.5f,.5f,0},{0,.5f,.5f}};
            // A tri strays when a sample lies off the surface by more than tol, or when it
            // faces away from the surface under it (normal . gradient < FACE): a tri laid
            // across a crease can keep every sample near SOME wall and still be a bridge,
            // and the levels wrap it as one (orc lip/cheek crease, 2026-11-27).
            static const float FACE = env_float("CHISEL_FLOW_ADAPT_FACE", -2.0f);   // off: coverage below does this job
            auto tri_stray = [&](Vec3 a, Vec3 b, Vec3 c) {
                const Vec3 nn = (b - a).cross(c - a);
                const float nl = nn.length();
                if (nl < 1e-20f) return true;
                for (auto& w : SW) {
                    const Vec3 q = a * w[0] + b * w[1] + c * w[2];
                    if (std::fabs(sample_field(field, grid, q)) > tol) return true;
                    if (FACE > -1.0f && nn.dot(unit(grad(q))) < FACE * nl) return true;
                }
                return false;
            };
            // Coverage, the other direction: every point of the merge's dense surface needs
            // a base tri facing its way within tol. Where two walls nearly touch (lips at a
            // mouth corner, a fang against the lip) a tri bridging the gap stays within tol
            // of both walls, so the distance test above passes it, yet nothing covers the
            // walls inside the gap and the levels crumple there (orc, 2026-11-27). The tri
            // nearest such a point that faces its way is too far off: it gets split.
            static const bool COVER = env_float("CHISEL_FLOW_ADAPT_COVER", 1.0f) > 0.0f;
            uint32_t uncovered_pts = 0;
            auto cover_flags = [&](std::vector<uint8_t>& flag) {
                uncovered_pts = 0;
                float cs = 0.0f;
                for (size_t t = 0; t < tri.size(); t += 3)
                    for (int i = 0; i < 3; i++) cs = std::max(cs, (CP[tri[t+i]] - CP[tri[t+(i+1)%3]]).length());
                cs = std::max(cs, 1e-6f);
                auto ck = [&](int64_t x, int64_t y, int64_t z) {
                    return ((uint64_t)(x + (1 << 20)) << 42) | ((uint64_t)(y + (1 << 20)) << 21) | (uint64_t)(z + (1 << 20));
                };
                std::unordered_map<uint64_t, std::vector<uint32_t>> cells;
                for (uint32_t t = 0; t < (uint32_t)tri.size(); t += 3) {
                    const Vec3 c = (CP[tri[t]] + CP[tri[t+1]] + CP[tri[t+2]]) * (1.0f / 3.0f);
                    cells[ck((int64_t)std::floor(c.x / cs), (int64_t)std::floor(c.y / cs), (int64_t)std::floor(c.z / cs))].push_back(t);
                }
                for (size_t v = 0; v < L0f.V.size(); v++) {
                    const Vec3 q = L0f.V[v], qn = L0f.N[v];
                    const int64_t x0 = (int64_t)std::floor(q.x / cs), y0 = (int64_t)std::floor(q.y / cs), z0 = (int64_t)std::floor(q.z / cs);
                    float dany = 1e30f, dface = 1e30f; uint32_t tany = 0xFFFFFFFFu, tface = 0xFFFFFFFFu;
                    for (int64_t x = x0 - 1; x <= x0 + 1; x++) for (int64_t y = y0 - 1; y <= y0 + 1; y++) for (int64_t z = z0 - 1; z <= z0 + 1; z++) {
                        auto it = cells.find(ck(x, y, z));
                        if (it == cells.end()) continue;
                        for (uint32_t t : it->second) {
                            const Vec3 a = CP[tri[t]], b = CP[tri[t+1]], c = CP[tri[t+2]];
                            const float d = (closest_on_tri(q, a, b, c) - q).length();
                            if (d < dany) { dany = d; tany = t; }
                            if (d < dface && (b - a).cross(c - a).dot(qn) > 0.0f) { dface = d; tface = t; }
                        }
                    }
                    // Split the same-facing tri that should cover it and sits too far off; the
                    // nearest of any facing is, at a thin gap, the far wall, already fine, and
                    // splitting it again and again only shreds that wall (2026-11-27).
                    if (dface > tol) {
                        const uint32_t t = tface != 0xFFFFFFFFu ? tface : tany;
                        if (t != 0xFFFFFFFFu) { flag[t / 3] = 1; uncovered_pts++; }
                    }
                }
            };
            auto strays_of = [&](std::vector<uint8_t>* flag) {
                std::vector<uint8_t> own;
                std::vector<uint8_t>& f = flag ? *flag : own;
                f.assign(tri.size() / 3, 0);
                for (size_t t = 0; t < tri.size(); t += 3)
                    if (tri_stray(CP[tri[t]], CP[tri[t+1]], CP[tri[t+2]])) f[t / 3] = 1;
                if (COVER) cover_flags(f);
                uint32_t n = 0;
                for (uint8_t b : f) n += b;
                return n;
            };
            // Smallest angle of a tri (as cosine of the largest-cosine corner: bigger = worse).
            auto min_ang = [&](Vec3 a, Vec3 b, Vec3 c) {
                auto ang = [](Vec3 o, Vec3 p, Vec3 q) {
                    const Vec3 u = p - o, v = q - o;
                    const float l = u.length() * v.length();
                    return l > 1e-30f ? std::acos(std::max(-1.0f, std::min(1.0f, u.dot(v) / l))) : 0.0f;
                };
                return std::min(ang(a, b, c), std::min(ang(b, c, a), ang(c, a, b)));
            };
            // Sliver flips: the splits (worst in a narrow groove, where every new point slides
            // to the floor) leave long thin tris, and a level splits a sliver into slivers
            // whose normals swing wildly, so the wrap crumples them. Flip any edge whose
            // flip raises the pair's smallest angle, unless the flip makes a stray, a fold,
            // or an edge that exists already; seam edges stay.
            uint32_t fair_total = 0, bridge_refused = 0;
            // Set once the surface-path machinery below exists: true = edge c-d jumps a gap.
            std::function<bool(uint32_t, uint32_t)> bridge_edge = [](uint32_t, uint32_t) { return false; };
            auto fair_flips = [&]() {
                for (int pass = 0; pass < 12; pass++) {
                    std::unordered_map<uint64_t, std::pair<uint32_t, uint32_t>> et;   // edge -> (tri*3+slot) x2
                    et.reserve(tri.size());
                    for (uint32_t t = 0; t < (uint32_t)tri.size(); t += 3)
                        for (uint32_t i = 0; i < 3; i++) {
                            auto it = et.find(ekey(tri[t+i], tri[t+(i+1)%3]));
                            if (it == et.end()) et.emplace(ekey(tri[t+i], tri[t+(i+1)%3]), std::make_pair(t + i, 0xFFFFFFFFu));
                            else if (it->second.second == 0xFFFFFFFFu) it->second.second = t + i;
                            else it->second.second = 0xFFFFFFFEu;   // nonmanifold: leave alone
                        }
                    std::vector<uint8_t> used(tri.size() / 3, 0);
                    uint32_t flips = 0;
                    for (auto& kv : et) {
                        const uint32_t s0 = kv.second.first, s1 = kv.second.second;
                        if (s1 >= 0xFFFFFFFEu) continue;
                        const uint32_t t0 = s0 - s0 % 3, t1 = s1 - s1 % 3;
                        if (used[t0 / 3] || used[t1 / 3]) continue;
                        const uint32_t a = tri[s0], b = tri[t0 + (s0 % 3 + 1) % 3], c = tri[t0 + (s0 % 3 + 2) % 3];
                        const uint32_t d = tri[t1 + (s1 % 3 + 2) % 3];
                        if (tri[s1] != b || c == d) continue;            // the pair must wind consistently
                        if (seam && is_s(c) && is_s(d)) continue;
                        if (et.count(ekey(c, d))) continue;
                        const float before = std::min(min_ang(CP[a], CP[b], CP[c]), min_ang(CP[b], CP[a], CP[d]));
                        const float after  = std::min(min_ang(CP[c], CP[d], CP[b]), min_ang(CP[d], CP[c], CP[a]));
                        if (after < before + 0.05f) continue;
                        const Vec3 n0 = (CP[d] - CP[c]).cross(CP[b] - CP[c]), n1 = (CP[c] - CP[d]).cross(CP[a] - CP[d]);
                        if (n0.dot(n1) <= 0.0f) continue;
                        if (tri_stray(CP[c], CP[d], CP[b]) || tri_stray(CP[d], CP[c], CP[a])) continue;
                        // A tri dropped into a narrow crease is a tall sliver, and the fairest
                        // flip lays the short edge straight back across the crease mouth: the
                        // refinement then rebuilt the same bridge every round (orc, 2026-11-27).
                        if (bridge_edge(c, d)) { bridge_refused++; continue; }
                        tri[t0] = c; tri[t0+1] = d; tri[t0+2] = b;
                        tri[t1] = d; tri[t1+1] = c; tri[t1+2] = a;
                        used[t0 / 3] = used[t1 / 3] = 1;
                        flips++;
                    }
                    fair_total += flips;
                    if (!flips) break;
                }
            };
            // Where a new point goes. March from p along dir to the first surface crossing
            // within reach (t of it, or -1).
            auto march = [&](Vec3 p, Vec3 dir, float reach) {
                const bool out0 = sample_field(field, grid, p) > 0.0f;
                const float step = 0.25f * grid.voxel;
                float tp = 0.0f;
                for (float t = step; t <= reach; t += step) {
                    if ((sample_field(field, grid, p + dir * t) > 0.0f) != out0) {
                        float lo = tp, hi = t;
                        for (int k = 0; k < 8; k++) {
                            const float m = 0.5f * (lo + hi);
                            if ((sample_field(field, grid, p + dir * m) > 0.0f) == out0) lo = m; else hi = m;
                        }
                        return 0.5f * (lo + hi);
                    }
                    tp = t;
                }
                return -1.0f;
            };
            // The corners' normals n agree (a bridge over a groove, a chord under a tip):
            // cast along n, outside inward, inside outward. They point apart (corners on the
            // two faces of a rim thinner than the edge): the rim lies across the edge, so
            // try 8 directions square to it and take the nearest crossing. Nothing within
            // reach: nearest point, as before.
            auto ray_snap = [&](Vec3 p, Vec3 n, Vec3 e, bool on, float reach) {
                if (on) { p.x = 0.0f; n.x = 0.0f; e.x = 0.0f; }
                if (n.length() >= 1.0f) {
                    n = unit(n);
                    const Vec3 dir = sample_field(field, grid, p) > 0.0f ? n * -1.0f : n;
                    const float t = march(p, dir, reach);
                    return snap_pt(t >= 0.0f ? p + dir * t : p, on);
                }
                e = unit(e);
                Vec3 u = std::fabs(e.x) < 0.9f ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
                if (on) u = std::fabs(e.y) < 0.9f ? Vec3(0, 1, 0) : Vec3(0, 0, 1);   // stay in the plane
                u = unit(u - e * u.dot(e));
                const Vec3 w = e.cross(u);
                float best = -1.0f; Vec3 bdir(0, 0, 0);
                for (int k = 0; k < 8; k++) {
                    const float ang = (float)k * 0.78539816f;
                    Vec3 dir = u * std::cos(ang) + w * std::sin(ang);
                    if (on) { dir.x = 0.0f; if (dir.length() < 0.5f) continue; dir = unit(dir); }
                    const float t = march(p, dir, reach);
                    if (t >= 0.0f && (best < 0.0f || t < best)) { best = t; bdir = dir; }
                }
                return snap_pt(best >= 0.0f ? p + bdir * best : p, on);
            };
            // Where a new point goes, first choice: halfway along the shortest path between
            // its two corners ON the merge's dense surface (the MC mesh Flow started from).
            // Over a groove that path runs down to the floor and back up; across a rim
            // thinner than the edge it runs round the rim. It can't jump through air, which
            // the ray can (to the far wall of a fold): the ray alone left the trollface's
            // folds unconverged and ever more tangled (2026-11-27). Each point keeps its
            // spot on the dense mesh (anc), so the next round's paths start right.
            const uint32_t nmc = (uint32_t)L0f.V.size();
            std::vector<uint32_t> goff(nmc + 1, 0), gadj;
            if (ADAPT > 0) {
                for (size_t e = 0; e < L0f.ea.size(); e++) { goff[L0f.ea[e] + 1]++; goff[L0f.eb[e] + 1]++; }
                for (uint32_t v = 0; v < nmc; v++) goff[v + 1] += goff[v];
                gadj.resize(goff[nmc]);
                std::vector<uint32_t> fill(goff.begin(), goff.end() - 1);
                for (size_t e = 0; e < L0f.ea.size(); e++) { gadj[fill[L0f.ea[e]]++] = L0f.eb[e]; gadj[fill[L0f.eb[e]]++] = L0f.ea[e]; }
            }
            // Nearest MC vert to a point (hash grid, cell = 2 MC edges).
            const float hc = 2.0f * e0;
            std::unordered_map<uint64_t, std::vector<uint32_t>> hgrid;
            auto hkey = [&](int64_t x, int64_t y, int64_t z) {
                return ((uint64_t)(x + (1 << 20)) << 42) | ((uint64_t)(y + (1 << 20)) << 21) | (uint64_t)(z + (1 << 20));
            };
            if (ADAPT > 0) for (uint32_t v = 0; v < nmc; v++)
                hgrid[hkey((int64_t)std::floor(L0f.V[v].x / hc), (int64_t)std::floor(L0f.V[v].y / hc),
                           (int64_t)std::floor(L0f.V[v].z / hc))].push_back(v);
            auto nearest_mc = [&](Vec3 p) {
                const int64_t cx = (int64_t)std::floor(p.x / hc), cy = (int64_t)std::floor(p.y / hc), cz = (int64_t)std::floor(p.z / hc);
                uint32_t best = 0xFFFFFFFFu; float bd = 1e30f;
                for (int r = 1; r <= 4 && best == 0xFFFFFFFFu; r++)
                    for (int64_t x = cx - r; x <= cx + r; x++) for (int64_t y = cy - r; y <= cy + r; y++) for (int64_t z = cz - r; z <= cz + r; z++) {
                        auto it = hgrid.find(hkey(x, y, z));
                        if (it == hgrid.end()) continue;
                        for (uint32_t v : it->second) { const float d = (L0f.V[v] - p).length(); if (d < bd) { bd = d; best = v; } }
                    }
                return best;
            };
            std::vector<uint32_t> anc(CP.size(), 0xFFFFFFFFu);
            auto anchor = [&](uint32_t v) {
                if (v >= anc.size()) anc.resize(CP.size(), 0xFFFFFFFFu);
                if (anc[v] == 0xFFFFFFFFu) anc[v] = nearest_mc(CP[v]);
                return anc[v];
            };
            std::vector<float> gdist(nmc, 1e30f);
            std::vector<uint32_t> gprev(nmc, 0xFFFFFFFFu), gtouched;
            uint32_t geo_hits = 0, geo_miss = 0;
            // Returns the point, and the MC vert nearest it in *mc; false = no path in budget.
            auto geo_mid = [&](uint32_t a, uint32_t b, Vec3& out, uint32_t& mc) {
                const uint32_t A = anchor(a), B = anchor(b);
                if (A == 0xFFFFFFFFu || B == 0xFFFFFFFFu || A == B) return false;
                const float budget = 4.0f * (CP[a] - CP[b]).length() + 4.0f * e0;
                for (uint32_t v : gtouched) { gdist[v] = 1e30f; gprev[v] = 0xFFFFFFFFu; }
                gtouched.clear();
                using QE = std::pair<float, uint32_t>;
                std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
                gdist[A] = 0.0f; gtouched.push_back(A); pq.push({0.0f, A});
                bool found = false;
                while (!pq.empty()) {
                    const auto [d, v] = pq.top(); pq.pop();
                    if (d > gdist[v]) continue;
                    if (v == B) { found = true; break; }
                    if (d > budget) break;
                    for (uint32_t k = goff[v]; k < goff[v + 1]; k++) {
                        const uint32_t u = gadj[k];
                        const float nd = d + (L0f.V[u] - L0f.V[v]).length();
                        if (nd < gdist[u]) {
                            if (gdist[u] >= 1e29f) gtouched.push_back(u);
                            gdist[u] = nd; gprev[u] = v; pq.push({nd, u});
                        }
                    }
                }
                if (!found) return false;
                const float half = 0.5f * gdist[B];
                uint32_t v = B;
                while (gprev[v] != 0xFFFFFFFFu && gdist[gprev[v]] > half) v = gprev[v];
                const uint32_t u = gprev[v];
                if (u == 0xFFFFFFFFu) { out = L0f.V[v]; mc = v; return true; }
                const float span = gdist[v] - gdist[u];
                const float t = span > 1e-12f ? (half - gdist[u]) / span : 0.0f;   // half lies on edge u -> v
                out = L0f.V[u] * (1.0f - t) + L0f.V[v] * t;
                mc = t < 0.5f ? u : v;
                return true;
            };
            // Off: the plain guard, counted exactly as before the adaptive base existed.
            // Bridge test: the shortest path over the dense surface between the two ends runs
            // more than 1.5x their straight distance (down into a crease and back up).
            bridge_edge = [&](uint32_t a, uint32_t b) {
                const uint32_t A = anchor(a), B = anchor(b);
                if (A == 0xFFFFFFFFu || B == 0xFFFFFFFFu || A == B) return false;
                const float budget = 1.5f * (CP[a] - CP[b]).length() + 2.0f * e0;
                for (uint32_t v : gtouched) { gdist[v] = 1e30f; gprev[v] = 0xFFFFFFFFu; }
                gtouched.clear();
                using QE = std::pair<float, uint32_t>;
                std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
                gdist[A] = 0.0f; gtouched.push_back(A); pq.push({0.0f, A});
                while (!pq.empty()) {
                    const auto [d, v] = pq.top(); pq.pop();
                    if (d > gdist[v]) continue;
                    if (v == B) return false;
                    if (d > budget) return true;
                    for (uint32_t k = goff[v]; k < goff[v + 1]; k++) {
                        const uint32_t u = gadj[k];
                        const float nd = d + (L0f.V[u] - L0f.V[v]).length();
                        if (nd < gdist[u] && nd <= budget) {
                            if (gdist[u] >= 1e29f) gtouched.push_back(u);
                            gdist[u] = nd; gprev[u] = v; pq.push({nd, u});
                        }
                    }
                }
                return true;
            };
            uint32_t strays = ADAPT > 0 ? strays_of(nullptr) : count_strays(true);
            const uint32_t strays0 = strays;
            const size_t bv0 = CP.size(), bt0 = tri.size() / 3;
            int adapt_rounds = 0;
            std::vector<uint8_t> sflag;
            auto refine_strays = [&]() {
                strays_of(&sflag);
                std::unordered_map<uint64_t, uint32_t> mark;
                for (size_t t = 0; t < tri.size(); t += 3) {
                    if (!sflag[t / 3]) continue;
                    // Not below the dense mesh's own grain: a surface path can't place a
                    // point between two corners on the same dense vert, and the refinement
                    // ran away from there (orc, 2026-11-27).
                    float lmax = 0.0f;
                    for (int i = 0; i < 3; i++) lmax = std::max(lmax, (CP[tri[t+i]] - CP[tri[t+(i+1)%3]]).length());
                    if (lmax < 2.0f * e0) continue;
                    for (int i = 0; i < 3; i++) mark.emplace(ekey(tri[t+i], tri[t+(i+1)%3]), 0xFFFFFFFFu);
                }
                std::vector<uint64_t> keys; keys.reserve(mark.size());
                for (auto& kv : mark) keys.push_back(kv.first);
                std::sort(keys.begin(), keys.end());   // new points in edge order: repeatable
                for (uint64_t k : keys) {
                    const uint32_t a = (uint32_t)(k >> 32), b = (uint32_t)k;
                    const bool on = is_s(a) && is_s(b);   // only seam edges join two seam points
                    mark[k] = (uint32_t)CP.size();
                    Vec3 p; uint32_t mc = 0xFFFFFFFFu;
                    if (geo_mid(a, b, p, mc)) { p = snap_pt(p, on); geo_hits++; }
                    else { p = ray_snap((CP[a] + CP[b]) * 0.5f, CN[a] + CN[b], CP[b] - CP[a], on, (CP[a] - CP[b]).length()); geo_miss++; }
                    if (anc.size() < CP.size() + 1) anc.resize(CP.size() + 1, 0xFFFFFFFFu);
                    anc[CP.size()] = mc;
                    Vec3 g = grad(p); if (on) g.x = 0.0f;
                    CP.push_back(p); CN.push_back(unit(g));
                    if (seam) CS.push_back(on);
                }
                std::vector<uint32_t> nt2; nt2.reserve(tri.size() * 2);
                auto put = [&](uint32_t p, uint32_t q, uint32_t r) { nt2.push_back(p); nt2.push_back(q); nt2.push_back(r); };
                for (size_t t = 0; t < tri.size(); t += 3) {
                    const uint32_t x[3] = { tri[t], tri[t+1], tri[t+2] };
                    uint32_t m[3]; int n = 0;
                    for (int i = 0; i < 3; i++) {
                        auto it = mark.find(ekey(x[i], x[(i+1)%3]));
                        m[i] = it != mark.end() ? it->second : 0xFFFFFFFFu;
                        if (m[i] != 0xFFFFFFFFu) n++;
                    }
                    if (n == 0) { put(x[0], x[1], x[2]); continue; }
                    if (n == 3) {
                        put(x[0], m[0], m[2]); put(m[0], x[1], m[1]); put(m[2], m[1], x[2]); put(m[0], m[1], m[2]);
                        continue;
                    }
                    // Rotate so edge 0 (x0-x1) is marked and, with two marks, edge 1 is the other.
                    int r = 0;
                    if (n == 1) { while (m[r] == 0xFFFFFFFFu) r++; }
                    else        { while (m[(r + 2) % 3] != 0xFFFFFFFFu) r++; }
                    const uint32_t a = x[r], b = x[(r+1)%3], c = x[(r+2)%3];
                    const uint32_t mab = m[r], mbc = m[(r+1)%3];
                    if (n == 1) { put(a, mab, c); put(mab, b, c); continue; }
                    put(mab, b, mbc);
                    // The quad a, mab, mbc, c: cut along its shorter diagonal.
                    if ((CP[a] - CP[mbc]).length() <= (CP[mab] - CP[c]).length()) { put(a, mab, mbc); put(a, mbc, c); }
                    else                                                          { put(a, mab, c); put(mab, mbc, c); }
                }
                tri.swap(nt2);
            };
            // Tidy: the splits leave valence 4/8 pairs and slivers; flips + the pole walk
            // (seam pinned) clean them, then fold untangle. The tidy can lay a tri back
            // across a groove (a flip, a relaxed point), so strays are counted after it.
            size_t adapt_folds[2] = {0, 0};
            auto tidy = [&]() {
                Mesh b;
                const uint32_t n = (uint32_t)CP.size();
                b.pos_x.resize(n); b.pos_y.resize(n); b.pos_z.resize(n);
                for (uint32_t v = 0; v < n; v++) { b.pos_x[v] = CP[v].x; b.pos_y[v] = CP[v].y; b.pos_z[v] = CP[v].z; }
                b.indices = tri;
                flip_valence(b, seam ? &CS : nullptr, 3);
                reduce_poles(b, field, grid, seam ? &CS : nullptr, 90);
                for (uint32_t v = 0; v < n; v++) CP[v] = Vec3(b.pos_x[v], b.pos_y[v], b.pos_z[v]);
                tri = b.indices;
                const auto uf = untangle(CP, tri); adapt_folds[0] += uf.first; adapt_folds[1] = uf.second;
                fair_flips();
            };
            // Relax the new points on the dense surface itself: each moves toward the middle of
            // its ring, then walks the dense mesh vert to vert to the one nearest that spot. A
            // walk over the surface can't hop to the far wall of a crease, which a nearest-
            // point snap does, and the refinement's points come out bunched and the tris
            // thin: L3 crumpled on that tangle in the mouth (orc, 2026-11-27). Old grid points
            // stay put (the grain); bridge-checked flips follow each sweep.
            static const int ARELAX = (int)env_float("CHISEL_FLOW_ADAPT_RELAX", 0.0f);
            auto relax_on_surface = [&]() {
                if (ARELAX <= 0 || CP.size() <= bv0) return;
                // One point per dense vert: two on the same one made zero-area tris.
                std::unordered_map<uint32_t, uint32_t> owner;
                for (uint32_t v = 0; v < (uint32_t)CP.size(); v++) {
                    const uint32_t w = v < bv0 ? 0xFFFFFFFFu : anchor(v);
                    if (w != 0xFFFFFFFFu) owner[w] = v;
                }
                for (int it = 0; it < ARELAX; it++) {
                    std::vector<Vec3> sum(CP.size(), Vec3(0, 0, 0));
                    std::vector<float> cnt(CP.size(), 0.0f);
                    for (size_t t = 0; t < tri.size(); t += 3)
                        for (int i = 0; i < 3; i++) {
                            const uint32_t a = tri[t+i], b = tri[t+(i+1)%3];
                            sum[a] += CP[b]; cnt[a] += 1.0f; sum[b] += CP[a]; cnt[b] += 1.0f;
                        }
                    for (uint32_t v = (uint32_t)bv0; v < (uint32_t)CP.size(); v++) {
                        if (cnt[v] == 0.0f || is_s(v)) continue;
                        const Vec3 goal = CP[v] * 0.5f + sum[v] * (0.5f / cnt[v]);
                        uint32_t w = anchor(v);
                        if (w == 0xFFFFFFFFu) continue;
                        for (int step = 0; step < 64; step++) {
                            uint32_t best = w; float bd = (L0f.V[w] - goal).length();
                            for (uint32_t k = goff[w]; k < goff[w + 1]; k++) {
                                const float d = (L0f.V[gadj[k]] - goal).length();
                                if (d < bd) { bd = d; best = gadj[k]; }
                            }
                            if (best == w) break;
                            w = best;
                        }
                        auto ow = owner.find(w);
                        if (ow != owner.end() && ow->second != v) continue;
                        owner.erase(anc[v]);
                        owner[w] = v;
                        anc[v] = w;
                        CP[v] = L0f.V[w];
                    }
                    fair_flips();
                }
            };
            // Refine + tidy while it helps; then refine-only passes for what the tidy undid.
            static const int ATIDY = (int)env_float("CHISEL_FLOW_ADAPT_TIDY", 1.0f);
            for (int round = 0; round < ADAPT && strays && tri.size() / 3 < 2 * bt0; round++) {   // cap: base at most doubles
                refine_strays();
                const uint32_t mid_s = strays_of(nullptr);
                if (ATIDY) tidy(); else fair_flips();
                relax_on_surface();
                adapt_rounds++;
                strays = strays_of(nullptr);
                if (std::getenv("CHISEL_FLOW_ADAPTDBG")) std::printf("DBGROUND %d: after split %u, after tidy %u, tris %zu\n", round, mid_s, strays, tri.size() / 3);
            }
            for (int round = 0; round < 4 && strays && ADAPT > 0 && tri.size() / 3 < 2 * bt0; round++) {
                refine_strays();
                adapt_rounds++;
                const auto uf = untangle(CP, tri); adapt_folds[1] = uf.second;
                fair_flips();
                strays = strays_of(nullptr);
            }
            if (adapt_rounds) {
                if (const size_t f = seam_faults()) {
                    std::printf("[sdf-flow] Flow: adaptive base broke the seam (%zu edges), rebuild remeshes as usual\n", f);
                    g_flow_note = "Flow's adaptive base failed: levels rebuilt the usual way";
                    g_flow_base = FlowBaseStash{};
                    return true;
                }
            }
            if (const char* dbo = std::getenv("CHISEL_FLOW_ADAPT_OBJ")) {   // dev: the adapted base, strays as group
                if (FILE* f = std::fopen(dbo, "w")) {
                    strays_of(&sflag);
                    for (auto& p : CP) std::fprintf(f, "v %f %f %f\n", p.x, p.y, p.z);
                    if (HOMEDBG && HOME.size() <= CP.size()) {
                        for (size_t v = 0; v < HOME.size(); v++) std::fprintf(f, "# home %zu %f %f %f\n", v, HOME[v].x, HOME[v].y, HOME[v].z);
                        // jumped verts: farther from home than half a grid step
                        uint32_t nj = 0;
                        for (size_t v = 0; v < HOME.size(); v++)
                            if ((CP[v] - HOME[v]).length() > 0.5f * s) {
                                nj++;
                                std::printf("DBGJUMP v%zu at (%.3f %.3f %.3f) home (%.3f %.3f %.3f) %.2f steps\n", v, CP[v].x, CP[v].y, CP[v].z,
                                            HOME[v].x, HOME[v].y, HOME[v].z, (CP[v] - HOME[v]).length() / s);
                            }
                        uint32_t nf = 0;
                        for (size_t t = 0; t < tri.size(); t += 3) {
                            uint32_t x[3] = {tri[t], tri[t+1], tri[t+2]}; std::sort(x, x + 3);
                            if (fill_keys.count(((uint64_t)x[0] << 42) ^ ((uint64_t)x[1] << 21) ^ (uint64_t)x[2])) {
                                nf++; if (!sflag[t / 3]) sflag[t / 3] = 2;
                            }
                        }
                        std::printf("DBGHOME %u verts jumped > half a step, %u fill tris in the base\n", nj, nf);
                    }
                    for (int pass = 0; pass < 3; pass++) {
                        std::fprintf(f, "g %s\n", pass == 1 ? "stray" : pass == 2 ? "fill" : "ok");
                        for (size_t t = 0; t < tri.size(); t += 3)
                            if ((int)sflag[t / 3] == pass) std::fprintf(f, "f %u %u %u\n", tri[t]+1, tri[t+1]+1, tri[t+2]+1);
                    }
                    std::fclose(f);
                }
            }
            if (strays && std::getenv("CHISEL_FLOW_ADAPTDBG")) {
                strays_of(&sflag);
                for (size_t t = 0; t < tri.size(); t += 3) if (sflag[t / 3]) {
                    const Vec3 a = CP[tri[t]], b = CP[tri[t+1]], c = CP[tri[t+2]];
                    float worst = 0.0f;
                    for (auto& w : SW) worst = std::max(worst, std::fabs(sample_field(field, grid, a * w[0] + b * w[1] + c * w[2])));
                    const Vec3 nn = (b - a).cross(c - a);
                    std::printf("DBGSTRAY tri at (%.3f %.3f %.3f) worst %.2f tol, edges %.3f %.3f %.3f (tol %.4f), facing %.2f, corner sdf %.3f %.3f %.3f\n",
                        (a.x+b.x+c.x)/3, (a.y+b.y+c.y)/3, (a.z+b.z+c.z)/3, worst / tol,
                        (a-b).length(), (b-c).length(), (c-a).length(), tol,
                        nn.dot(unit(grad((a+b+c)*(1.0f/3.0f)))) / (nn.length() + 1e-30f),
                        sample_field(field, grid, a), sample_field(field, grid, b), sample_field(field, grid, c));
                }
            }
            if (ADAPT > 0) std::printf("[sdf-flow] adaptive base: %d rounds, %zu -> %zu verts (+%.0f%%), %zu -> %zu tris, strays %u -> %u (%u surface pts uncovered), folds %zu -> %zu, %u points on surface paths, %u by ray, %u sliver flips (%u refused as bridges)\n",
                        adapt_rounds, bv0, CP.size(), 100.0 * (double)(CP.size() - bv0) / (double)std::max<size_t>(1, bv0),
                        bt0, tri.size() / 3, strays0, strays, uncovered_pts, adapt_folds[0], adapt_folds[1], geo_hits, geo_miss, fair_total, bridge_refused);
            if (strays && std::getenv("CHISEL_FLOW_ADAPT_FORCE")) {   // dev: keep the grid anyway, to measure the levels
                std::printf("[sdf-flow] DEV: %u strays left, grid kept anyway\n", strays);
                strays = 0;
            }
            if (strays) {
                std::printf("[sdf-flow] Flow: grid for %d levels spans gaps (%u tris off the surface by > half an edge): "
                            "the rebuild remeshes as usual, merge keeps its own surface\n", levels_after, strays);
                g_flow_note = "Flow's grid couldn't hold this shape at " + std::to_string(levels_after) +
                              " levels (gaps too narrow): levels rebuilt the usual way";
                return true;
            }
            stash();
            std::printf("[sdf-flow] Flow: grid of %zu verts / %zu tris kept as L0 for %d levels%s (spacing %.2fx, %u tris dropped, %u holes + %u seam notches filled, folds %zu -> %zu); merge keeps its own surface, %.0f ms\n",
                        g_flow_base.pos.size() / 3, g_flow_base.idx.size() / 3, levels_after, seam ? ", mirrored" : "",
                        SPACING * (float)(1u << std::max(0, splits - 2)), dropped, holes, notches, base_folds[0], base_folds[1],
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            return true;
        }
        std::unordered_map<uint64_t, uint32_t> midv; midv.reserve(tri.size());
        // Dev (CHISEL_FLOW_SPLIT_SNAP=1): each split puts its new points on the surface at
        // once, cast along the edge's normal. Left as plain midpoints and snapped to the
        // nearest surface at the end, a point hanging over a socket deeper than it is
        // wide lands on the rim (nearer than the floor), and the floor gets a few long
        // strips. The cast drops it into the socket instead (as the adaptive base does).
        const bool SPLIT_SNAP = quad_flow_dev().split_snap;   // dev knob (CHISEL_FLOW_SPLIT_SNAP / presets)
        auto cast_pt = [&](Vec3 p, Vec3 n, float reach, bool on) {
            if (on) { p.x = 0.0f; n.x = 0.0f; }
            if (n.length() >= 1.0f) {
                n = unit(n);
                const bool out0 = sample_field(field, grid, p) > 0.0f;
                const Vec3 dir = out0 ? n * -1.0f : n;
                const float step = 0.25f * grid.voxel;
                float tp = 0.0f, hit = -1.0f;
                for (float t = step; t <= reach; t += step) {
                    if ((sample_field(field, grid, p + dir * t) > 0.0f) != out0) {
                        float lo = tp, hi = t;
                        for (int k = 0; k < 8; k++) {
                            const float m = 0.5f * (lo + hi);
                            if ((sample_field(field, grid, p + dir * m) > 0.0f) == out0) lo = m; else hi = m;
                        }
                        hit = 0.5f * (lo + hi);
                        break;
                    }
                    tp = t;
                }
                if (hit >= 0.0f) p = p + dir * hit;
            }
            return snap_pt(p, on);
        };
        auto cast_mid = [&](uint32_t a, uint32_t b) {
            return cast_pt((CP[a] + CP[b]) * 0.5f, CN[a] + CN[b], (CP[a] - CP[b]).length(), is_s(a) && is_s(b));
        };
        auto mid = [&](uint32_t a, uint32_t b) {
            auto it = midv.find(ekey(a, b));
            if (it != midv.end()) return it->second;
            const uint32_t c = (uint32_t)CP.size();
            if (SPLIT_SNAP) {
                const Vec3 p = cast_mid(a, b);
                const Vec3 g = grad(p);
                CP.push_back(p); CN.push_back(g.length() > 1e-12f ? unit(g) : unit(CN[a] + CN[b]));
            } else { CP.push_back((CP[a] + CP[b]) * 0.5f); CN.push_back(unit(CN[a] + CN[b])); }
            if (seam) CS.push_back(CS[a] && CS[b]);   // only seam edges join two seam points
            if (guide) GP.push_back(GP[a] && GP[b]);
            midv.emplace(ekey(a, b), c);
            return c;
        };
        // Dev (CHISEL_QUAD_REFINE = k, e.g. 2): one level before the last split, split
        // every square bigger than k x the median 2 x 2 (a socket floor the wide grid
        // could only bridge with a few big cells). The ring round it absorbs the new
        // edge points: one on a side -> a square + a lone tri (one 3-edge point after the
        // last split), two -> two squares; three or four -> that square splits too. Only
        // squares whose 4 neighbours are squares, off the seam and Flow lines, take part.
        // CHISEL_QUAD_REFINE_SAG = t instead picks squares whose middle, cast onto the
        // surface, lies more than t x the square's size off the corners' mean: the ones
        // bridging a socket or a ridge, whatever their area.
        static const float REFINE = env_float("CHISEL_QUAD_REFINE", 0.0f);
        const float RSAG = quad_flow_dev().refine_sag;   // dev knob (CHISEL_QUAD_REFINE_SAG / presets)
        if (quad && (REFINE > 0.0f || RSAG > 0.0f) && sd == splits - 1 && sd > 0) {
            const size_t ntri = tri.size() / 3;
            // Faces: tris paired across a hidden diagonal. corners in winding order.
            std::unordered_map<uint64_t, uint32_t> etri;   // directed edge -> tri
            etri.reserve(tri.size());
            for (size_t t = 0; t < ntri; t++)
                for (int i = 0; i < 3; i++)
                    etri[((uint64_t)tri[t*3+i] << 32) | tri[t*3+(i+1)%3]] = (uint32_t)t;
            std::vector<int32_t> face_of(ntri, -1);
            struct QF { uint32_t c[4]; };
            std::vector<QF> Q;
            std::vector<uint8_t> lone(ntri, 0);
            for (size_t t = 0; t < ntri; t++) {
                if (face_of[t] >= 0) continue;
                int nq = 0, k = -1;
                for (int i = 0; i < 3; i++) if (qd.count(ekey(tri[t*3+i], tri[t*3+(i+1)%3]))) { nq++; k = i; }
                if (nq == 0) { lone[t] = 1; continue; }
                if (nq > 1) continue;                       // part of a 5-8 corner face
                // rotate so the diagonal is z -> x
                const uint32_t x = tri[t*3+(k+1)%3], y = tri[t*3+(k+2)%3], z = tri[t*3+k];
                auto it = etri.find(((uint64_t)x << 32) | z);
                if (it == etri.end()) continue;
                const uint32_t u = it->second;
                int nq2 = 0;
                for (int i = 0; i < 3; i++) if (qd.count(ekey(tri[u*3+i], tri[u*3+(i+1)%3]))) nq2++;
                if (nq2 != 1 || face_of[u] >= 0) continue;
                uint32_t w = 0;
                for (int i = 0; i < 3; i++) if (tri[u*3+i] != x && tri[u*3+i] != z) w = tri[u*3+i];
                face_of[t] = face_of[u] = (int32_t)Q.size();
                Q.push_back(QF{ { x, y, z, w } });
            }
            const size_t nf = Q.size();
            std::vector<float> area(nf);
            for (size_t f = 0; f < nf; f++) {
                const QF& q = Q[f];
                area[f] = 0.5f * (CP[q.c[2]] - CP[q.c[0]]).cross(CP[q.c[3]] - CP[q.c[1]]).length();
            }
            std::vector<float> sorted(area);
            std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
            const float med = sorted.empty() ? 0.0f : sorted[sorted.size() / 2];
            // Neighbour face across each side (-1 = not a square).
            std::vector<int32_t> nb(nf * 4, -1);
            std::vector<uint8_t> ok(nf, 1);
            for (size_t f = 0; f < nf; f++) {
                for (int i = 0; i < 4; i++) {
                    const uint32_t a = Q[f].c[i], b = Q[f].c[(i+1)%4];
                    if ((seam && (CS[a] || CS[b])) || (guide && (GP[a] || GP[b]))) ok[f] = 0;
                    auto it = etri.find(((uint64_t)b << 32) | a);
                    if (it == etri.end() || face_of[it->second] < 0) { ok[f] = 0; continue; }
                    nb[f*4+i] = face_of[it->second];
                }
            }
            std::vector<uint8_t> mk(nf, 0), banned(nf, 0);
            uint32_t picked = 0;
            for (size_t f = 0; f < nf; f++) {
                if (!ok[f]) continue;
                bool pick = REFINE > 0.0f && area[f] > REFINE * med;
                if (!pick && RSAG > 0.0f) {
                    const uint32_t* c = Q[f].c;
                    const Vec3 c4 = (CP[c[0]] + CP[c[1]] + CP[c[2]] + CP[c[3]]) * 0.25f;
                    const Vec3 n4 = CN[c[0]] + CN[c[1]] + CN[c[2]] + CN[c[3]];
                    const float size = std::sqrt(std::max(area[f], 1e-20f));
                    pick = (cast_pt(c4, n4, 2.0f * size, false) - c4).length() > RSAG * size;
                }
                if (pick) { mk[f] = 1; picked++; }
            }
            // A side is split when the face on either side of it is marked.
            auto side_split = [&](size_t f, int i) { return mk[f] || (nb[f*4+i] >= 0 && mk[nb[f*4+i]]); };
            for (bool changed = true; changed; ) {
                changed = false;
                for (size_t f = 0; f < nf; f++) {
                    if (mk[f]) {
                        bool bad = false;   // every side must face a square
                        for (int i = 0; i < 4; i++) if (nb[f*4+i] < 0) bad = true;
                        if (bad) { mk[f] = 0; banned[f] = 1; changed = true; }
                        continue;
                    }
                    int ns = 0;
                    for (int i = 0; i < 4; i++) if (side_split(f, i)) ns++;
                    if (ns < 3) continue;
                    if (ok[f] && !banned[f]) { mk[f] = 1; changed = true; continue; }
                    for (int i = 0; i < 4; i++) {   // can't absorb 3+: drop its marked neighbours
                        const int32_t g = nb[f*4+i];
                        if (g >= 0 && mk[g]) { mk[g] = 0; banned[g] = 1; changed = true; }
                    }
                }
            }
            // Place new points: edge midpoints and square middles, cast onto the surface.
            std::unordered_map<uint64_t, uint32_t> rmid;
            auto push_pt = [&](Vec3 p, Vec3 nfall) {
                const Vec3 g = grad(p);
                CP.push_back(p); CN.push_back(g.length() > 1e-12f ? unit(g) : unit(nfall));
                if (seam) CS.push_back(0);
                if (guide) GP.push_back(0);
                return (uint32_t)CP.size() - 1;
            };
            auto rm = [&](uint32_t a, uint32_t b) {
                auto it = rmid.find(ekey(a, b));
                if (it != rmid.end()) return it->second;
                const uint32_t c = push_pt(cast_mid(a, b), CN[a] + CN[b]);
                rmid.emplace(ekey(a, b), c);
                return c;
            };
            std::vector<uint32_t> nt; nt.reserve(tri.size() + 24 * (size_t)picked);
            std::vector<uint8_t> touched(nf, 0);
            auto put_quad = [&](uint32_t p0, uint32_t p1, uint32_t p2, uint32_t p3) {
                nt.push_back(p0); nt.push_back(p1); nt.push_back(p2);
                nt.push_back(p0); nt.push_back(p2); nt.push_back(p3);
                qd.insert(ekey(p0, p2));
            };
            uint32_t nsplit = 0, ntris = 0, nhex = 0;
            for (size_t f = 0; f < nf; f++) {
                const uint32_t* c = Q[f].c;
                int ns = 0; bool sp[4];
                for (int i = 0; i < 4; i++) { sp[i] = side_split(f, i); if (sp[i]) ns++; }
                if (ns == 0) continue;
                qd.erase(ekey(c[0], c[2]));   // its old diagonal
                if (mk[f]) {
                    const uint32_t m0 = rm(c[0], c[1]), m1 = rm(c[1], c[2]), m2 = rm(c[2], c[3]), m3 = rm(c[3], c[0]);
                    // the middle: cast from the corners' mean along their mean normal
                    const Vec3 n4 = CN[c[0]] + CN[c[1]] + CN[c[2]] + CN[c[3]];
                    const Vec3 c4 = (CP[c[0]] + CP[c[1]] + CP[c[2]] + CP[c[3]]) * 0.25f;
                    const float reach = std::max((CP[c[2]] - CP[c[0]]).length(), (CP[c[3]] - CP[c[1]]).length());
                    const uint32_t o = push_pt(cast_pt(c4, n4, reach, false), n4);
                    put_quad(c[0], m0, o, m3); put_quad(m0, c[1], m1, o);
                    put_quad(o, m1, c[2], m2); put_quad(m3, o, m2, c[3]);
                    nsplit++;
                } else if (ns == 1) {
                    int i = 0; while (!sp[i]) i++;
                    const uint32_t a = c[i], b = c[(i+1)%4], cc = c[(i+2)%4], d = c[(i+3)%4], m = rm(a, b);
                    nt.push_back(a); nt.push_back(m); nt.push_back(d);   // lone tri
                    put_quad(m, b, cc, d);
                    ntris++;
                } else {   // two
                    int i = 0; while (!sp[i]) i++;
                    if (sp[(i+1)%4]) {          // adjacent: sides i, i+1
                        const uint32_t a = c[i], b = c[(i+1)%4], cc = c[(i+2)%4], d = c[(i+3)%4];
                        const uint32_t m1 = rm(a, b), m2 = rm(b, cc);
                        put_quad(a, m1, b, m2); put_quad(a, m2, cc, d);
                    } else if (sp[(i+3)%4]) {   // adjacent: sides i-1, i
                        const uint32_t a = c[(i+3)%4], b = c[i], cc = c[(i+1)%4], d = c[(i+2)%4];
                        const uint32_t m1 = rm(a, b), m2 = rm(b, cc);
                        put_quad(a, m1, b, m2); put_quad(a, m2, cc, d);
                    } else {                    // opposite: sides i, i+2
                        const uint32_t a = c[i], b = c[(i+1)%4], cc = c[(i+2)%4], d = c[(i+3)%4];
                        const uint32_t m1 = rm(a, b), m2 = rm(cc, d);
                        put_quad(a, m1, m2, d); put_quad(m1, b, cc, m2);
                    }
                    nhex++;
                }
                touched[f] = 1;
            }
            for (size_t t = 0; t < ntri; t++)
                if (face_of[t] < 0 || !touched[face_of[t]]) { nt.push_back(tri[t*3]); nt.push_back(tri[t*3+1]); nt.push_back(tri[t*3+2]); }
            tri.swap(nt);
            std::printf("[sdf-flow] refine: %u of %zu squares picked (area > %.1fx median, sag > %.2f) -> %u split, %u ring squares + lone tri, %u ring squares in two\n",
                        picked, nf, REFINE, RSAG, nsplit, ntris, nhex);
        }
        std::vector<uint32_t> nt2; nt2.reserve(tri.size() * 4);
        // Quads: a square's two tris split into 8, which pair into its 2 x 2 squares: the
        // halves of the old diagonal, plus in each tri the middle edge facing the diagonal.
        std::unordered_set<uint64_t> q2;
        for (size_t t = 0; t < tri.size(); t += 3) {
            const uint32_t a = tri[t], b = tri[t+1], c = tri[t+2];
            const uint32_t ab = mid(a, b), bc = mid(b, c), ca = mid(c, a);
            if (quad) {
                if (qd.count(ekey(a, b)))      q2.insert(ekey(bc, ca));
                else if (qd.count(ekey(b, c))) q2.insert(ekey(ca, ab));
                else if (qd.count(ekey(c, a))) q2.insert(ekey(ab, bc));
                else {
                    // A lone tri: three quads round its middle (the Catmull-Clark split),
                    // so after the first split the whole result is quads and the tri
                    // leaves one 3-edge point instead of a patch of 6-edge ones.
                    const uint32_t g = (uint32_t)CP.size();
                    CP.push_back((CP[a] + CP[b] + CP[c]) * (1.0f / 3.0f));
                    CN.push_back(unit(CN[a] + CN[b] + CN[c]));
                    if (seam) CS.push_back(0);
                    if (guide) GP.push_back(0);
                    const uint32_t q[18] = { a, ab, g,  a, g, ca,   b, bc, g,  b, g, ab,   c, ca, g,  c, g, bc };
                    nt2.insert(nt2.end(), q, q + 18);
                    q2.insert(ekey(a, g)); q2.insert(ekey(b, g)); q2.insert(ekey(c, g));
                    continue;
                }
            }
            const uint32_t q[12] = { a, ab, ca,  ab, b, bc,  ca, bc, c,  ab, bc, ca };
            nt2.insert(nt2.end(), q, q + 12);
        }
        if (quad) {
            for (uint64_t k : qd) {
                const uint32_t a = (uint32_t)(k >> 32), b = (uint32_t)k;
                auto it = midv.find(k);
                if (it == midv.end()) continue;
                q2.insert(ekey(a, it->second)); q2.insert(ekey(it->second, b));
            }
            qd.swap(q2);
        }
        tri.swap(nt2);
        // Relax between splits too (quad_flow_dev().mid_relax). A tooth tip or lip rim
        // narrower than a coarse cell is bridged by the coarse grid; only once a split's
        // points land on the tip do its edges come out long, and springs on the final
        // grid then pull points in one small step a round (200 rounds: still 1.5x long
        // there, orc 2026-12-01). On this coarser level each round moves twice as far,
        // and the next split inherits the spread. Who joins whom is unchanged: no poles.
        if (quad && quad_flow_dev().mid_relax && sd < splits - 1) {
            if (!SPLIT_SNAP) for (size_t v = 0; v < CP.size(); v++) CP[v] = snap_pt(CP[v], is_s((uint32_t)v));
            quad_relax(CP, tri, QRELAX);
        }
    }

    // Snap onto the SDF surface, untangle what the splits folded, compact, write back.
    for (size_t v = 0; v < CP.size(); v++) CP[v] = snap_pt(CP[v], is_s((uint32_t)v));
    if (const size_t f = seam_faults()) {
        std::printf("[sdf-flow] Flow: splits broke the seam (%zu edges), keeping the plain merge\n", f);
        return false;
    }
    quad_relax(CP, tri, QRELAX);
    { const auto uf = untangle(CP, tri); top_folds[0] = uf.first; top_folds[1] = uf.second; }
    const uint32_t top_strays = count_strays(false);

    std::printf("[sdf-flow] folds untangled: grid %zu -> %zu, top %zu -> %zu; %u tris off the surface by > half an edge\n",
                base_folds[0], base_folds[1], top_folds[0], top_folds[1], top_strays);
    std::vector<uint32_t> remap(CP.size(), 0xFFFFFFFFu);
    Mesh out;
    std::vector<uint8_t> oseam;
    g_flow_pin.clear();
    for (uint32_t& x : tri) {
        if (remap[x] == 0xFFFFFFFFu) {
            remap[x] = (uint32_t)out.pos_x.size();
            if (guide) g_flow_pin.push_back(x < GP.size() ? GP[x] : 0);
            Vec3 p = CP[x];
            Vec3 n = grad(p);
            if (is_s(x)) { p.x = 0.0f; n.x = 0.0f; oseam.push_back(1); }
            else if (seam) oseam.push_back(0);
            n = unit(n);
            out.pos_x.push_back(p.x); out.pos_y.push_back(p.y); out.pos_z.push_back(p.z);
            out.norm_x.push_back(n.x); out.norm_y.push_back(n.y); out.norm_z.push_back(n.z);
        }
        x = remap[x];
    }
    out.indices = std::move(tri);
    if (quad) {
        // Keep only diagonals that really pair two tris (the repair may have dropped one),
        // each tri in one quad at most.
        std::unordered_map<uint64_t, std::pair<int32_t, int32_t>> et; et.reserve(out.indices.size());
        for (size_t t = 0; t < out.indices.size(); t += 3)
            for (int i = 0; i < 3; i++) {
                auto ins = et.emplace(ekey(out.indices[t+i], out.indices[t+(i+1)%3]), std::make_pair((int32_t)(t / 3), -2));
                if (!ins.second) ins.first->second.second = ins.first->second.second == -2 ? (int32_t)(t / 3) : -1;
            }
        std::vector<uint8_t> taken(out.indices.size() / 3, 0);
        std::vector<uint64_t> keys;
        for (uint64_t k : qd) {
            const uint32_t a = remap[(uint32_t)(k >> 32)], b = remap[(uint32_t)k];
            if (a != 0xFFFFFFFFu && b != 0xFFFFFFFFu) keys.push_back(ekey(a, b));
        }
        std::sort(keys.begin(), keys.end());   // fixed order, same result every run
        for (uint64_t k : keys) {
            auto it = et.find(k);
            if (it == et.end() || it->second.second < 0) continue;
            const int32_t t0 = it->second.first, t1 = it->second.second;
            if (taken[t0] || taken[t1]) continue;
            taken[t0] = taken[t1] = 1;
            g_quad_diag.push_back(k);
        }
        std::printf("[sdf-flow] Quad flow: grid faces %u quads, %u tris, %u with 5-8 corners; result %zu quads + %zu lone tris\n",
                    q_faces[0], q_faces[1], q_faces[2], g_quad_diag.size(),
                    out.indices.size() / 3 - 2 * g_quad_diag.size());
    }
    std::printf("[sdf-flow] Flow%s: %u -> %u verts / %zu tris (spacing %.2fx, %d splits, %zu levels, %u tris dropped, %u holes + %u seam notches filled, %u pillow tris, %u rewound), %.0f ms\n",
                seam ? " (+x half)" : "", nv, out.vertex_count(), out.indices.size() / 3,
                SPACING * (float)(1u << std::max(0, splits - 2)), splits, H.size(), dropped, holes, notches, pillows, rewound,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    if (seam) seam->swap(oseam);
    m.pos_x.swap(out.pos_x); m.pos_y.swap(out.pos_y); m.pos_z.swap(out.pos_z);
    m.norm_x.swap(out.norm_x); m.norm_y.swap(out.norm_y); m.norm_z.swap(out.norm_z);
    m.indices.swap(out.indices);
    m.mask.clear();
    return true;
}

// Quad Patch Layout (patch_layout in the code): the finished merge surface re-laid as quads whose poles
// sit only where a patch layout puts them. The layout is traced (patch_trace.cpp: a cross
// field along the curvature, patch borders traced along it) with chisel-layout's
// "--preset quick" settings; its poles were 3-7x fewer than Crests' on four test sculpts.
// Same density as the merge: one quad per merge vert.
// Native GL: the cross field, the trace's loop searches, the row counts and the relax run on
// the GPU (layout_gpu.cpp, in a context of the layout thread's own). The web runs the same
// stages on the app's device, from a fiber run in slices (web_layout_* below). The row
// counts run on the GPU only, so without one (native WebGPU backend) it's the plain merge.
// fast (the dialog's Quality row, Fast): one size-fit pass, not two. The second only corrects the quad count, for
// about a third of the time on big merges, a few % more quads and no evener sizes; the user picks it.
static bool patch_layout_remesh(Mesh& m, std::string& note, bool gpu, int rings, bool fast) {
    const auto t0 = std::chrono::steady_clock::now();
#ifdef CHISEL_LAYOUT_GPU_APP
    struct Hold { bool on = false; ~Hold() { if (on) layout_gpu::app_end(); } } hold;
    hold.on = gpu && layout_gpu::app_begin();
    const bool gpu_ok = hold.on;
#elif defined(CHISEL_LAYOUT_GPU_WEB)
    if (gpu) layout_gpu::attach(gpu::app_device());
    const bool gpu_ok = gpu;
#else
    (void)gpu;
    const bool gpu_ok = false;
#endif
    if (!gpu_ok) {      // say so now, not after the trace
        note = "Patch Layout needs the GPU (this build has none for it): kept the plain merge";
        std::printf("[patch-layout] %s\n", note.c_str());
        return false;
    }
    patch_layout::Graph g;
    std::vector<double> V; std::vector<int32_t> F;
    {   // Separate pieces: the layout needs a border on every piece, and a small one never gets a path through it,
        // so one leftover piece refused the whole merge. Two kinds are dropped here. Air bubbles: a sealed pocket
        // inside the solid (left where a masked move or inflate pushed the skin through itself) has a skin facing
        // inward, so its enclosed volume has the opposite sign to the main piece's. Specks: outside pieces under
        // 0.5% of the surface. The plain merge, the fallback on failure, keeps them all (2026-12-05).
        const uint32_t nv0 = m.vertex_count();
        const size_t nt = m.indices.size() / 3;
        std::vector<uint32_t> par(nv0);
        for (uint32_t v = 0; v < nv0; v++) par[v] = v;
        auto find = [&](uint32_t x) { while (par[x] != x) { par[x] = par[par[x]]; x = par[x]; } return x; };
        for (size_t t = 0; t < nt; t++) {
            const uint32_t a = find(m.indices[3*t]);
            for (int k = 1; k < 3; k++) { const uint32_t b = find(m.indices[3*t+k]); if (a != b) par[b] = a; }
        }
        std::vector<int> comp_of(nv0, -1); std::vector<double> vol, area;
        std::vector<int> tcomp(nt);
        for (size_t t = 0; t < nt; t++) {
            const uint32_t root = find(m.indices[3*t]);
            if (comp_of[root] < 0) { comp_of[root] = (int)vol.size(); vol.push_back(0.0); area.push_back(0.0); }
            const int c = comp_of[root]; tcomp[t] = c;
            const uint32_t i0 = m.indices[3*t], i1 = m.indices[3*t+1], i2 = m.indices[3*t+2];
            const double ax = m.pos_x[i0], ay = m.pos_y[i0], az = m.pos_z[i0];
            const double bx = m.pos_x[i1] - ax, by = m.pos_y[i1] - ay, bz = m.pos_z[i1] - az;
            const double cx = m.pos_x[i2] - ax, cy = m.pos_y[i2] - ay, cz = m.pos_z[i2] - az;
            const double nx_ = by * cz - bz * cy, ny_ = bz * cx - bx * cz, nz_ = bx * cy - by * cx;
            vol[size_t(c)] += (ax * nx_ + ay * ny_ + az * nz_) / 6.0;
            area[size_t(c)] += 0.5 * std::sqrt(nx_ * nx_ + ny_ * ny_ + nz_ * nz_);
        }
        const size_t nc = vol.size();
        std::vector<char> keep(nc, 1);
        int bubbles = 0, specks = 0;
        if (nc > 1) {
            size_t big = 0; double tot = 0.0;
            for (size_t c = 0; c < nc; c++) { tot += area[c]; if (area[c] > area[big]) big = c; }
            const double out_sign = vol[big] >= 0 ? 1.0 : -1.0;
            for (size_t c = 0; c < nc; c++) {
                if (c == big) continue;
                if (vol[c] * out_sign < 0) { keep[c] = 0; bubbles++; }
                else if (area[c] < 0.005 * tot) { keep[c] = 0; specks++; }
                if (c < 40) std::printf("[patch-layout] piece %zu: %.2f%% of the surface, %s\n", c, 100.0 * area[c] / tot,
                            !keep[c] ? (vol[c] * out_sign < 0 ? "air bubble (faces inward): dropped" : "speck: dropped") : "kept");
            }
        }
        std::vector<int32_t> remap(nv0, -1);
        for (size_t t = 0; t < nt; t++) {
            if (!keep[size_t(tcomp[t])]) continue;
            for (int k = 0; k < 3; k++) {
                const uint32_t v = m.indices[3*t+k];
                if (remap[v] < 0) { remap[v] = int32_t(V.size() / 3); V.push_back(m.pos_x[v]); V.push_back(m.pos_y[v]); V.push_back(m.pos_z[v]); }
                F.push_back(remap[v]);
            }
        }
        if (bubbles || specks) {
            char bb[48] = "", sp[48] = "";
            if (bubbles) std::snprintf(bb, sizeof bb, "%d air bubble%s", bubbles, bubbles == 1 ? "" : "s");
            if (specks) std::snprintf(sp, sizeof sp, "%d floating speck%s", specks, specks == 1 ? "" : "s");
            note = std::string("Patch Layout dropped ") + bb + (bubbles && specks ? " and " : "") + sp;
            std::printf("[patch-layout] %s\n", note.c_str());
        }
    }
    const uint32_t nv = uint32_t(V.size() / 3);
    std::printf("[patch-layout] %u verts\n", nv);
    // Dev: CHISEL_LAYOUT_IN_DUMP=path.obj saves the surface the layout gets, so chisel-layout
    // can iterate on it without the app (orc tuning, 2026-12-01).
    if (const char* dp = std::getenv("CHISEL_LAYOUT_IN_DUMP")) {
        if (FILE* f = std::fopen(dp, "w")) { m.write_obj(f, "layout-in", 0); std::fclose(f); }
    }
    patch_layout::Options o;
    o.quads = (int)std::max<uint32_t>(nv, 500u);
    o.corner_quads = o.quads;
    patch_layout::TraceOptions to;
    to.aniso_ref = 0.5;   // curvature pulls by how one-way it is: ridges steer, round areas don't
#if defined(CHISEL_LAYOUT_GPU_APP) || defined(CHISEL_LAYOUT_GPU_WEB)
    to.field_solver = layout_gpu::solve_field; to.loop_solver = layout_gpu::trace_loops;
    o.count_solver = layout_gpu::solve_counts; o.relax_solver = layout_gpu::relax;
    // Dev: CHISEL_LAYOUT_CPU=bits sends stages back to the CPU (1 field, 2 loop searches, 4 relax)
    // to tell a GPU stage's fault from the layout's own (web vs native A/B, 2026-12-04).
    if (const char* e = std::getenv("CHISEL_LAYOUT_CPU")) {
        const int b = std::atoi(e);
        if (b & 1) to.field_solver = nullptr;
        if (b & 2) to.loop_solver = nullptr;
        if (b & 4) o.relax_solver = nullptr;
        std::printf("[patch-layout] dev: CPU for%s%s%s\n", b & 1 ? " field" : "", b & 2 ? " loop searches" : "", b & 4 ? " relax" : "");
    }
    std::printf("[patch-layout] GPU: cross field, loop searches, row counts, relax\n");
#endif
    if (!patch_layout::trace_layout(V, F, to, g, o.corners)) {
        note = "Patch Layout couldn't trace this surface (it must be closed): kept the plain merge";
        return false;
    }
    // = chisel-layout --preset quick: 2 fills, squared row lengths, steep price on
    // unequal facing sides instead of 3/5 pole pairs, relax moves borders too.
    o.fit_sizes = fast ? 0 : 1; o.mis_w = 20; o.pair_price = 0; o.len_mode = 2; o.relax_all = true;
    if (fast) std::printf("[patch-layout] Quality: Fast, one size-fit pass\n");
    o.relax = patch_layout::relax_rounds(o.quads);
    o.relax_more = 40000;   // as the masked remesh (LocalOptions::relax_more)
    std::printf("[patch-layout] relax: %d rounds for %d quads, then until settled\n", o.relax, o.quads);
    // The Rings row. A closed strip of 4-sided patches carries one row count all the way round,
    // so where the wanted rows vary round it (a temple band, a neck) its quads stretch and shear;
    // only a 3/5 pole pair lets the count change along the ring. Balanced and Even let the row
    // counts buy such pairs on lopsided rings: Even prices a pole low (evenest quads, poles land
    // on simple forms too), Balanced higher. Prices from the 26-model A/B, 2026-12-05.
    if (rings == 1)      { o.pair_price = 5; o.mis_w = 3; }
    else if (rings == 2) { o.pair_price = 5; o.mis_w = 1; }
    std::printf("[patch-layout] rings: %s\n", rings == 1 ? "balanced" : rings == 2 ? "even" : "fewest poles");
    patch_layout::Result r;
    bool built = patch_layout::build(g, o, r);
    if (!built && rings) {      // pole pairs left some model with no row counts (handtest, 2026-12-05): today's way
        std::printf("[patch-layout] no layout with ring pole pairs: trying again without\n");
        o.mis_w = 20; o.pair_price = 0;
        r = patch_layout::Result();
        built = patch_layout::build(g, o, r);
    }
    if (!built) {
        note = "Patch Layout couldn't lay this model: kept the plain merge";
        return false;
    }
    // Each quad (a b c d) goes in as tris (a b c) + (a c d); their shared a-c is the hidden
    // diagonal: edge 2 (c -> a) of the first, edge 0 (a -> c) of the second.
    const size_t nx = r.X.size() / 3, nq = r.Q.size() / 4;
    m.pos_x.resize(nx); m.pos_y.resize(nx); m.pos_z.resize(nx);
    for (size_t i = 0; i < nx; i++) { m.pos_x[i] = (float)r.X[3*i]; m.pos_y[i] = (float)r.X[3*i+1]; m.pos_z[i] = (float)r.X[3*i+2]; }
    m.norm_x.assign(nx, 0.0f); m.norm_y.assign(nx, 0.0f); m.norm_z.assign(nx, 0.0f);
    m.indices.resize(nq * 6); m.quad_diag.resize(nq * 2);
    for (size_t q = 0; q < nq; q++) {
        const uint32_t a = (uint32_t)r.Q[4*q], b = (uint32_t)r.Q[4*q+1], c = (uint32_t)r.Q[4*q+2], d = (uint32_t)r.Q[4*q+3];
        uint32_t* t = &m.indices[6*q];
        t[0] = a; t[1] = b; t[2] = c; t[3] = a; t[4] = c; t[5] = d;
        m.quad_diag[2*q] = 2; m.quad_diag[2*q+1] = 0;
    }
    m.mask.clear();
    std::printf("[patch-layout] %zu quads, %d poles, size spread %.2f, %.1f s\n", nq, r.poles, r.spread,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    return true;
}

// ---- Mirror-symmetric extraction -------------------------------------------
// The MC case table bakes a fixed grid-space diagonal per ambiguous face, so a
// +x feature and its -x twin tessellate the SAME world direction — geometry can
// be symmetric while topology is not, which defeats the vertex partner map. Fix:
// keep ONLY the +x half (the grid is aligned so x=0 is a corner layer, hence no
// straddling cells — every +x tri has all verts at x>=0, seam verts exactly 0),
// relax it, then reflect it to -x with swapped winding. Symmetric by construction.

// Drop -x tris, compact, and report the x=0 seam vert set (post-compaction).
void clip_to_plus_x(Mesh& m, float voxel, std::vector<uint8_t>& seam_out) {
    float seam_tol = voxel * 1e-4f;
    uint32_t vc = m.vertex_count();

    for (uint32_t v = 0; v < vc; v++)
        if (std::fabs(m.pos_x[v]) < seam_tol) m.pos_x[v] = 0.0f;   // snap to the plane

    std::vector<uint32_t> keep;
    keep.reserve(m.indices.size());
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        uint32_t a = m.indices[t], b = m.indices[t+1], c = m.indices[t+2];
        if (m.pos_x[a] < -seam_tol || m.pos_x[b] < -seam_tol || m.pos_x[c] < -seam_tol)
            continue;   // belongs to a -x cell
        if (m.pos_x[a] == 0.0f && m.pos_x[b] == 0.0f && m.pos_x[c] == 0.0f)
            continue;   // degenerate planar sail lying in the seam
        keep.push_back(a); keep.push_back(b); keep.push_back(c);
    }
    m.indices.swap(keep);

    // Compact away verts no kept tri references.
    std::vector<uint32_t> remap(vc, 0xFFFFFFFFu);
    uint32_t nv = 0;
    for (uint32_t idx : m.indices)
        if (remap[idx] == 0xFFFFFFFFu) remap[idx] = nv++;

    std::vector<float> px(nv), py(nv), pz(nv), nxx(nv), nyy(nv), nzz(nv);
    for (uint32_t v = 0; v < vc; v++) {
        uint32_t r = remap[v];
        if (r == 0xFFFFFFFFu) continue;
        px[r]=m.pos_x[v]; py[r]=m.pos_y[v]; pz[r]=m.pos_z[v];
        nxx[r]=m.norm_x[v]; nyy[r]=m.norm_y[v]; nzz[r]=m.norm_z[v];
    }
    m.pos_x.swap(px); m.pos_y.swap(py); m.pos_z.swap(pz);
    m.norm_x.swap(nxx); m.norm_y.swap(nyy); m.norm_z.swap(nzz);
    for (uint32_t& idx : m.indices) idx = remap[idx];

    seam_out.assign(nv, 0);
    for (uint32_t v = 0; v < nv; v++)
        if (m.pos_x[v] == 0.0f) seam_out[v] = 1;
}

// Append the -x reflection: X-negated copies of non-seam verts (seam verts are
// shared), mirrored tris with 2nd/3rd index swapped so they face outward.
void reflect_across_x(Mesh& m, const std::vector<uint8_t>& seam) {
    uint32_t vc = m.vertex_count();
    uint32_t tn = (uint32_t)m.indices.size();
    std::vector<uint32_t> refl(vc);
    for (uint32_t v = 0; v < vc; v++) {
        if (seam[v]) { refl[v] = v; continue; }
        refl[v] = m.vertex_count();
        m.pos_x.push_back(-m.pos_x[v]);
        m.pos_y.push_back( m.pos_y[v]);
        m.pos_z.push_back( m.pos_z[v]);
        m.norm_x.push_back(-m.norm_x[v]);
        m.norm_y.push_back( m.norm_y[v]);
        m.norm_z.push_back( m.norm_z[v]);
    }
    for (uint32_t t = 0; t < tn; t += 3) {
        m.indices.push_back(refl[m.indices[t  ]]);
        m.indices.push_back(refl[m.indices[t+2]]);
        m.indices.push_back(refl[m.indices[t+1]]);
    }
    // Quad flow: the twin tri runs c0 c2 c1, so its edge k is the original's edge 2 - k.
    if (m.quad_diag.size() == tn / 3) {
        m.quad_diag.reserve(tn / 3 * 2);
        for (uint32_t t = 0; t < tn / 3; t++) {
            const uint8_t k = m.quad_diag[t];
            m.quad_diag.push_back(k == 0xFF ? (uint8_t)0xFF : (uint8_t)(2 - k));
        }
    }
}

// Drop verts no tri references; carry the parallel seam mask through the remap.
void compact_with_seam(Mesh& m, std::vector<uint8_t>& seam) {
    uint32_t vc = m.vertex_count();
    std::vector<uint32_t> remap(vc, 0xFFFFFFFFu);
    uint32_t nv = 0;
    for (uint32_t idx : m.indices)
        if (remap[idx] == 0xFFFFFFFFu) remap[idx] = nv++;

    std::vector<float> px(nv), py(nv), pz(nv), nxx(nv), nyy(nv), nzz(nv);
    std::vector<uint8_t> sm(nv, 0);
    for (uint32_t v = 0; v < vc; v++) {
        uint32_t r = remap[v];
        if (r == 0xFFFFFFFFu) continue;
        px[r]=m.pos_x[v]; py[r]=m.pos_y[v]; pz[r]=m.pos_z[v];
        nxx[r]=m.norm_x[v]; nyy[r]=m.norm_y[v]; nzz[r]=m.norm_z[v];
        sm[r]=seam[v];
    }
    m.pos_x.swap(px); m.pos_y.swap(py); m.pos_z.swap(pz);
    m.norm_x.swap(nxx); m.norm_y.swap(nyy); m.norm_z.swap(nzz);
    seam.swap(sm);
    for (uint32_t& idx : m.indices) idx = remap[idx];
}

// H-A: post-reflect seam-band weld. reflect_across_x shares only the FLAGGED
// seam verts; any boundary vert that belonged on the plane but slipped the flag
// got a fresh ±ε twin instead → a hairline seam down x=0. Mop those up
// independently of the flag: snap every vert in the |x|<band slab onto x=0, then
// weld verts that coincide in (y,z) — a reflection pair shares (y,z) exactly, so
// the ±ε twins collapse to one self-symmetric seam vert. Catches whatever clip /
// classify / H-C leaked. Runs after reflection; normals are rebuilt downstream.
// One-shot op — allocation is fine here (zero-alloc rule is stroke-only).
static void weld_seam_band(Mesh& m, float voxel) {
    const float band = voxel * 1e-3f;
    if (band <= 0.0f) return;
    const uint32_t vc = m.vertex_count();

    // Key packs the (y,z) cell with no aliasing: cell_y in the high 32 bits,
    // cell_z in the low 32, so distinct cells never collide. Identical (y,z) (the
    // twins) map to the same cell; real verts are ~voxel apart ≫ band, so they
    // never share one. Representative = first vert seen in the cell.
    std::unordered_map<int64_t, uint32_t> rep;
    std::vector<uint32_t> remap(vc);
    for (uint32_t v = 0; v < vc; v++) remap[v] = v;
    auto cell = [&](float a) -> int64_t { return (int64_t)std::llround(a / band); };

    uint32_t merged = 0;
    for (uint32_t v = 0; v < vc; v++) {
        if (std::fabs(m.pos_x[v]) >= band) continue;
        m.pos_x[v] = 0.0f;                                       // snap onto x=0
        int64_t k = (cell(m.pos_y[v]) << 32) ^ (cell(m.pos_z[v]) & 0xffffffffLL);
        auto it = rep.find(k);
        if (it == rep.end()) rep.emplace(k, v);
        else { remap[v] = it->second; merged++; }
    }
    if (merged == 0) return;

    for (uint32_t& idx : m.indices) idx = remap[idx];

    // Drop tris that collapsed onto the seam (and their quad notes, Quad flow).
    const bool qd = m.quad_diag.size() == m.indices.size() / 3;
    std::vector<uint32_t> keep; keep.reserve(m.indices.size());
    std::vector<uint8_t> qkeep;
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        uint32_t a=m.indices[t], b=m.indices[t+1], c=m.indices[t+2];
        if (a==b || b==c || a==c) continue;
        keep.push_back(a); keep.push_back(b); keep.push_back(c);
        if (qd) qkeep.push_back(m.quad_diag[t / 3]);
    }
    m.indices.swap(keep);
    if (qd) m.quad_diag.swap(qkeep);

    // Compact orphaned verts (pos+norm; mask/colour are built downstream).
    std::vector<uint32_t> vm(vc, 0xFFFFFFFFu);
    uint32_t nv = 0;
    for (uint32_t idx : m.indices) if (vm[idx] == 0xFFFFFFFFu) vm[idx] = nv++;
    std::vector<float> px(nv),py(nv),pz(nv),nx(nv),ny(nv),nz(nv);
    for (uint32_t v = 0; v < vc; v++) {
        uint32_t r = vm[v]; if (r == 0xFFFFFFFFu) continue;
        px[r]=m.pos_x[v]; py[r]=m.pos_y[v]; pz[r]=m.pos_z[v];
        nx[r]=m.norm_x[v]; ny[r]=m.norm_y[v]; nz[r]=m.norm_z[v];
    }
    m.pos_x.swap(px); m.pos_y.swap(py); m.pos_z.swap(pz);
    m.norm_x.swap(nx); m.norm_y.swap(ny); m.norm_z.swap(nz);
    for (uint32_t& idx : m.indices) idx = vm[idx];

    std::printf("[sdf-mirror] seam-band weld: %u escapee vert(s) merged\n", merged);
}

// 1-ring vertex neighbours of v via the vert→tri adjacency (must be built).
static void ring_neighbors(const Mesh& m, uint32_t v, std::unordered_set<uint32_t>& out) {
    out.clear();
    uint32_t s = m.vert_tri_offset[v], e = m.vert_tri_offset[v + 1];
    for (uint32_t j = s; j < e; j++) {
        uint32_t tri = m.vert_tri_list[j];
        for (int k = 0; k < 3; k++) {
            uint32_t w = m.indices[tri*3 + k];
            if (w != v) out.insert(w);
        }
    }
}

// H-C: is a P→S near-seam collapse topology-safe? `weld_near_seam` used to weld
// purely on distance, which could fold a vertex umbrella and leave an edge in 3+
// tris after reflection — the `nonmf` failures the H-D gate now catches. Two
// guards (same idea as the remesher's collapse link-condition in remesh.cpp):
//   (1) Link condition — P and S must share EXACTLY 2 ring-neighbours (the two
//       verts opposite the P–S edge). More shared ⇒ the collapse is non-manifold.
//   (2) Seam-degree — P may only touch S and S's existing seam-loop neighbours;
//       a sliver bridging to a further seam vert would hand S a third seam edge,
//       branching the reflected seam loop (also non-manifold).
// Evaluated against the pre-remap adjacency, so it's order-independent.
static bool collapse_is_seam_safe(const Mesh& m, const std::vector<uint8_t>& seam,
                                  uint32_t P, uint32_t S) {
    std::unordered_set<uint32_t> nP, nS;
    ring_neighbors(m, P, nP);
    ring_neighbors(m, S, nS);

    int shared = 0;
    for (uint32_t w : nP)
        if (w != S && nS.count(w)) shared++;
    if (shared != 2) return false;                 // (1) link condition

    for (uint32_t w : nP) {                         // (2) seam-degree
        if (w == S || !seam[w]) continue;
        if (!nS.count(w)) return false;             // seam vert adjacent to P but not S
    }
    return true;
}

// Kill the seam sliver column: a corner-aligned grid puts the first +x vertex on
// a seam→interior edge at x=voxel·t, and when the iso-crossing sits near the seam
// corner (t→0) that vert is ~coincident with its seam vert → a near-zero-width
// tri. Weld each such near-seam +x vert onto the closest seam vert in its 1-ring
// (short edge only), then drop the tris that collapse to a line and compact.
// Runs on the +x half before reflection, so symmetry is preserved for free.
void weld_near_seam(Mesh& m, float voxel, std::vector<uint8_t>& seam) {
    float band     = voxel * 0.30f;          // x-distance that counts as "on the seam"
    float merge_sq = (voxel * 0.50f) * (voxel * 0.50f);  // only weld genuinely short P–S edges
    m.build_adjacency();
    uint32_t vc = m.vertex_count();

    std::vector<uint32_t> remap(vc);
    for (uint32_t v = 0; v < vc; v++) remap[v] = v;

    uint32_t welded = 0;
    for (uint32_t v = 0; v < vc; v++) {
        if (seam[v] || m.pos_x[v] >= band) continue;
        uint32_t best = 0xFFFFFFFFu; float best_sq = merge_sq;
        uint32_t s = m.vert_tri_offset[v], e = m.vert_tri_offset[v + 1];
        for (uint32_t j = s; j < e; j++) {
            uint32_t tri = m.vert_tri_list[j];
            for (int k = 0; k < 3; k++) {
                uint32_t nv = m.indices[tri*3+k];
                if (nv == v || !seam[nv]) continue;
                float dx=m.pos_x[v]-m.pos_x[nv], dy=m.pos_y[v]-m.pos_y[nv], dz=m.pos_z[v]-m.pos_z[nv];
                float d = dx*dx+dy*dy+dz*dz;
                if (d < best_sq) { best_sq = d; best = nv; }
            }
        }
        // H-C: only collapse when it stays manifold + keeps the seam loop intact;
        // an unsafe sliver is left for the post-reflect band weld / H-D gate.
        if (best != 0xFFFFFFFFu && collapse_is_seam_safe(m, seam, v, best)) {
            remap[v] = best; welded++;
        }
    }
    if (welded == 0) return;

    for (uint32_t& idx : m.indices) idx = remap[idx];

    // Drop tris that collapsed to a line/point (a welded edge).
    std::vector<uint32_t> keep;
    keep.reserve(m.indices.size());
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        uint32_t a=m.indices[t], b=m.indices[t+1], c=m.indices[t+2];
        if (a==b || b==c || a==c) continue;
        keep.push_back(a); keep.push_back(b); keep.push_back(c);
    }
    m.indices.swap(keep);
    compact_with_seam(m, seam);
    std::printf("[sdf-mirror] welded %u near-seam slivers\n", welded);
}

// H-B: validate (and lightly repair) the seam loop on the clipped +x half BEFORE
// reflection. The +x half is an open surface whose ONLY boundary may be the seam
// loop at x=0 — i.e. every boundary edge (an edge used by exactly 1 tri) must have
// both endpoints flagged `seam`. An escapee endpoint still physically on the plane
// (|x|<band) is snapped+flagged here, so reflect_across_x shares it and the seam
// closes by construction — caught earlier/cleaner than the post-reflect H-A band
// weld. A boundary endpoint genuinely off the plane is a real hole in the +x half:
// snapping can't fix it, so it's logged and left for the H-D gate to refuse.
// Acceptance: every boundary edge ends up with both endpoints `seam`.
// One-shot op — allocation is fine here (zero-alloc rule is stroke-only).
static void validate_seam_loop(Mesh& m, float voxel, std::vector<uint8_t>& seam) {
    const float band = voxel * 1e-3f;

    // Edge → incident-tri count (undirected, endpoints packed low/high into key).
    std::unordered_map<int64_t, uint32_t> ecount;
    ecount.reserve(m.indices.size());
    auto key = [](uint32_t a, uint32_t b) -> int64_t {
        if (a > b) std::swap(a, b);
        return ((int64_t)a << 32) | (int64_t)b;
    };
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        uint32_t a=m.indices[t], b=m.indices[t+1], c=m.indices[t+2];
        ecount[key(a,b)]++; ecount[key(b,c)]++; ecount[key(c,a)]++;
    }

    uint32_t snapped = 0;
    std::unordered_set<uint32_t> off_plane;
    float off_min = 1e30f, off_max = 0.0f;                   // |x|/voxel range of escapees
    for (auto& kv : ecount) {
        if (kv.second != 1) continue;                       // not a boundary edge
        uint32_t ends[2] = { (uint32_t)(kv.first >> 32),
                             (uint32_t)(kv.first & 0xffffffffu) };
        for (uint32_t v : ends) {
            if (seam[v]) continue;                          // already on the loop
            if (std::fabs(m.pos_x[v]) < band) {             // escapee still on plane
                m.pos_x[v] = 0.0f; seam[v] = 1; snapped++;
            } else {
                off_plane.insert(v);                        // boundary vert off x=0
                float d = std::fabs(m.pos_x[v]) / voxel;
                off_min = std::min(off_min, d); off_max = std::max(off_max, d);
            }
        }
    }
    if (snapped)
        std::printf("[sdf-mirror] seam validate: %u escapee boundary vert(s) snapped+flagged\n", snapped);
    if (!off_plane.empty())
        std::printf("[sdf-mirror] seam validate: WARNING %zu boundary vert(s) off the plane "
                    "(|x| = %.4f..%.4f voxel; band=%.0e voxel) — genuine hole in +x half (H-D will refuse)\n",
                    off_plane.size(), off_min, off_max, band / voxel);
}

} // namespace

// ============================================================================

// ---- Vertex-attribute transfer (world-space nearest source vertex) ---------
// The voxel merge mints brand-new MC topology with no correspondence to the
// source meshes, so paint can't ride along an index map the way it does through
// remesh. Instead we reproject it: each output vertex copies the colour and
// remesh density of the nearest SOURCE vertex in world space (each attribute
// only if some source had it — an unpainted merge stays attribute-free).
// Unpainted sources contribute neutral values (white / 0.5), so bridge surface
// between a painted and an unpainted blob lands neutral by construction. A
// uniform grid (cell = voxel) over the source verts keeps it near-linear; the
// expanding Chebyshev-ring search stops once no unscanned cell can hold a
// closer vertex. One-shot op — heavier CPU is allowed (the no-readback /
// zero-alloc rules are stroke-only).
static void transfer_attrs_world(Mesh& out,
                                 const std::vector<float>&    src_pos,   // 3 per vert
                                 const std::vector<uint32_t>& src_col,
                                 bool                         carry_col,
                                 const std::vector<float>&    src_dens,
                                 bool                         carry_dens,
                                 Vec3 origin, float cell, uint32_t R,
                                 std::vector<uint32_t>*       pick = nullptr,
                                 const std::vector<uint32_t>* prefer = nullptr) {
    const uint32_t ns = (uint32_t)(src_pos.size() / 3);
    const uint32_t vc = out.vertex_count();
    // pick (optional): the source vertex each output vertex took its attributes from,
    // UINT32_MAX for none — so paint layers can be carried by the exact same choice.
    if (pick) pick->assign(vc, UINT32_MAX);
    if (carry_col)  out.color.assign(vc, 0xFFFFFFFFu);
    if (carry_dens) out.density.assign(vc, 0.5f);
    if (ns == 0 || cell <= 0.0f || (!carry_col && !carry_dens)) return;

    const float inv = 1.0f / cell;
    auto cell_of = [&](float x, float y, float z, int& i, int& j, int& k) {
        i = (int)std::floor((x - origin.x) * inv);
        j = (int)std::floor((y - origin.y) * inv);
        k = (int)std::floor((z - origin.z) * inv);
    };
    // Grid spans the padded AABB plus slop for source verts outside it; bias keeps
    // the packed key positive across the whole range (R <= 256, pad small).
    auto key = [](int i, int j, int k) -> int64_t {
        return (int64_t)(uint32_t)(i + 4096)
             | ((int64_t)(uint32_t)(j + 4096) << 21)
             | ((int64_t)(uint32_t)(k + 4096) << 42);
    };

    std::unordered_map<int64_t, std::vector<uint32_t>> grid;
    grid.reserve(ns);
    for (uint32_t s = 0; s < ns; s++) {
        int i, j, k; cell_of(src_pos[s*3], src_pos[s*3+1], src_pos[s*3+2], i, j, k);
        grid[key(i, j, k)].push_back(s);
    }

    const int RMAX = (int)R + 4;
    for (uint32_t v = 0; v < vc; v++) {
        const float px = out.pos_x[v], py = out.pos_y[v], pz = out.pos_z[v];
        int ci, cj, ck; cell_of(px, py, pz, ci, cj, ck);
        float    best   = std::numeric_limits<float>::max();
        uint32_t best_s = UINT32_MAX;
        // prefer: a skin-aware choice made by the caller (pick_soup_sources). The
        // ring search below is only the fallback for vertices it found nothing for.
        if (prefer && v < prefer->size() && (*prefer)[v] < ns) best_s = (*prefer)[v];
        for (int r = 0; best_s == UINT32_MAX && r <= RMAX; r++) {
            for (int dk = -r; dk <= r; dk++)
            for (int dj = -r; dj <= r; dj++)
            for (int di = -r; di <= r; di++) {
                // Chebyshev shell only — interior cells were scanned at smaller r.
                if (std::abs(di) != r && std::abs(dj) != r && std::abs(dk) != r) continue;
                auto it = grid.find(key(ci + di, cj + dj, ck + dk));
                if (it == grid.end()) continue;
                for (uint32_t s : it->second) {
                    const float dx = px - src_pos[s*3],
                                dy = py - src_pos[s*3+1],
                                dz = pz - src_pos[s*3+2];
                    const float d2 = dx*dx + dy*dy + dz*dz;
                    if (d2 < best) { best = d2; best_s = s; }
                }
            }
            // The nearest point of any cell at Chebyshev radius r+1 is >= r*cell
            // away, so once best <= (r*cell)^2 no farther shell can improve it.
            if (best < std::numeric_limits<float>::max()) {
                const float reach = (float)r * cell;
                if (reach * reach >= best) break;
            }
        }
        if (best_s != UINT32_MAX) {
            if (carry_col)  out.color[v]   = src_col[best_s];
            if (carry_dens) out.density[v] = src_dens[best_s];
            if (pick)       (*pick)[v]     = best_s;
        }
    }
}

// ---- Shared dispatch helper (file scope: tick uses it) ----------------------
// Dispatch `threads` logical invocations through the gpu:: seam. Past the per-dim
// limit (the SDF passes hit it at R>=128) dispatch_1d folds the count into a 2D grid;
// the kernels recover their linear index from num_workgroups.x.
static void sdf_dispatch_seam(gpu::ComputeBatch& b, gpu::ComputePipeline& pipe,
                              gpu::BindGroup& grp, uint32_t threads) {
    gpu::dispatch_1d(b, pipe, grp, (threads + 63u) / 64u);
}

// ---- Per-kernel std140 Params UBO payloads (binding 63) ---------------------
// Byte-identical to the anonymous Params block declared in each sdf_*.comp/.wgsl:
// vec3 origin fills a 16-byte slot, the following float (voxel) packs into bytes
// 12-15, and every block is padded to a 16-byte multiple.
struct SdfCountParamsGPU {
    float ox, oy, oz;     float voxel;       // origin.xyz (0,4,8), voxel (12)
    int32_t R;            int32_t band;      // R (16), band (20)
    uint32_t triCount;    uint32_t _pad0;    // triCount (24)
};
struct SdfExpandParamsGPU {
    float ox, oy, oz;     float voxel;
    int32_t R;            uint32_t triCount;
    uint32_t workCount;   uint32_t workOffset;
    uint32_t triBegin;    uint32_t _p0, _p1, _p2;   // batch's first tri (triCount = its end)
};
struct SdfSignParamsGPU {
    float ox, oy, oz;     float voxel;
    int32_t R;            uint32_t triCount;
    uint32_t cornerCount; float bandFar;
    uint32_t cornerOffset; float beta;     // FWN far-field acceptance (|q-p| > beta*radius ⇒ expand)
    uint32_t _pad1, _pad2;
};
struct SdfMeshParamsGPU {                    // shared by mc + nets (same uniforms)
    float ox, oy, oz;     float voxel;
    int32_t R;            uint32_t cellCount;
    int32_t count_only;   uint32_t cap;
    uint32_t cellOffset;  uint32_t _pad0, _pad1, _pad2;
};
static_assert(sizeof(SdfCountParamsGPU)  == 32, "");
static_assert(sizeof(SdfExpandParamsGPU) == 48, "");
static_assert(sizeof(SdfSignParamsGPU)   == 48, "");
static_assert(sizeof(SdfMeshParamsGPU)   == 48, "");

// Drain + report GL errors after a stage. In CHISEL_DEBUG, glFinish() first so a
// GPU hang/TDR is attributed to THIS dispatch (the last "stage OK" before a crash
// names the dispatch that hung) and report its wall time.
static void sdf_gl_check(const char* stage) {
#if defined(CHISEL_BACKEND_WEBGPU)
    (void)stage;   // GL error-drain has no WebGPU equivalent (validation is async)
#else
#ifdef CHISEL_DEBUG
    auto t0 = std::chrono::steady_clock::now();
    glFinish();
    double ms = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - t0).count();
#endif
    GLenum e;
    while ((e = glGetError()) != GL_NO_ERROR)
        std::printf("[sdf] GL error 0x%04x after %s\n", (unsigned)e, stage);
#ifdef CHISEL_DEBUG
    std::printf("[sdf][dbg] stage OK: %s (%.1f ms)\n", stage, ms);
    std::fflush(stdout);
#endif
#endif // CHISEL_BACKEND_WEBGPU
}

// Cross-frame state for a tick-driven voxel merge. Heap-owned by the caller. Holds
// the GL resources so they survive between frames; the render loop clobbers GL
// *binding* state in between, so each tick re-establishes program + SSBO bindings
// + uniforms before dispatching. Phases advance one step per tick (Sign — the
// dominant pass — is budgeted across several ticks).
// Patch layout runs off the main thread (tens of seconds): it owns its mesh, so a
// cancelled merge can drop the job while the thread finishes on its own copy.
struct LayoutRun {
    Mesh m;
    std::function<void()> job;   // set: the fiber runs this instead (web_layout_run_job: masked remesh)
    int rings = 0;          // SdfPatternOpts::quad_rings
    bool fast = false;      // SdfPatternOpts::quad_fast
    std::string note;
    bool ok = false;
    std::atomic<bool> done{false};
};

#ifdef CHISEL_LAYOUT_GPU_WEB
// The web has no threads, so the layout runs on an emscripten fiber (its own stack, swapped
// with ASYNCIFY): the pump below swaps in, and the layout swaps back at its next
// patch_layout::yield_point() once kLayoutSliceMs is spent, or at once when a GPU readback
// has to wait for its map (the map lands only after the browser gets its turn).
// The window keeps drawing instead of the tab freezing for the whole layout.
// One layout at a time: a merge can't start while one runs, and none is ever cancelled.
// Probe + numbers: trace-fails-and-web-layout-plan.md, W0 and W3.
static constexpr double kLayoutSliceMs = 10.0;
struct WebLayout {
    emscripten_fiber_t frame_f, job_f;
    std::vector<char> cstack, job_as, frame_as;   // C stack, ASYNCIFY save areas
    std::shared_ptr<LayoutRun> run;
    bool inside = false;
    double slice_t0 = 0, start_t = 0, longest = 0;
    int slices = 0, waits = 0;
};
static WebLayout g_wl;
static bool g_wl_waited = false;                     // the last swap out was a readback wait
// The pump (2026-12-04, W3): tasks of its own swap into the layout, not the frame. Tied to the frame,
// every GPU readback cost a whole vsync (~16 ms for a ~1 ms wait: 603 of the orc's 997 frames were
// such waits) and a smaller slice meant more of them. The browser still draws between tasks.
// What resumes the layout. After a spent slice: a posted message (chained timers are clamped to
// >= 4 ms: Firefox took 21 s for the orc's 4600 turns, Chromium 7.4 s; messages aren't clamped).
// After a readback wait: whichever comes first of a timer (Chromium maps in ~1 ms) and the next
// frame (Firefox delivers maps on its refresh tick: timer polls alone took ~7 tries a readback).
// A token makes the loser a no-op, so one layout never runs on two chains. Never while the frame is
// parked in an ASYNCIFY sleep (its own readback): two suspended stacks is what fibers + ASYNCIFY
// can't take; then it tries again 1 ms later.
extern "C" EMSCRIPTEN_KEEPALIVE void web_layout_pump_msg();
EM_JS(void, web_layout_schedule, (int waited), {
    var gen = Module.__wlGen = (Module.__wlGen | 0) + 1;
    var fire = function() {
        if (gen !== Module.__wlGen) return;
        if (typeof Asyncify !== 'undefined' && Asyncify.currData) { setTimeout(fire, 1); return; }
        Module.__wlGen++;
        _web_layout_pump_msg();
    };
    if (waited) { setTimeout(fire, 0); requestAnimationFrame(fire); return; }
    if (!Module.__wlChan) {
        Module.__wlChan = new MessageChannel();
        Module.__wlChan.port1.onmessage = function() { var f = Module.__wlFire; Module.__wlFire = null; if (f) f(); };
    }
    Module.__wlFire = fire;
    Module.__wlChan.port2.postMessage(0);
});
static void web_layout_out() {                       // job -> frame
    const double ran = emscripten_get_now() - g_wl.slice_t0;
    if (ran > g_wl.longest) g_wl.longest = ran;
    g_wl.inside = false;
    emscripten_fiber_swap(&g_wl.job_f, &g_wl.frame_f);
    g_wl.inside = true;
    g_wl.slice_t0 = emscripten_get_now();
}
static void web_layout_yield() { if (emscripten_get_now() - g_wl.slice_t0 >= kLayoutSliceMs) web_layout_out(); }
static bool web_layout_in_job() { return g_wl.inside; }
static void web_layout_wait()   { ++g_wl.waits; g_wl_waited = true; web_layout_out(); }
static void web_layout_pump(void*);
static void web_layout_entry(void*) {
    g_wl.inside = true;
    g_wl.slice_t0 = emscripten_get_now();
    LayoutRun* r = g_wl.run.get();
    if (r->job) r->job();
    else r->ok = patch_layout_remesh(r->m, r->note, true, r->rings, r->fast);
    const double ran = emscripten_get_now() - g_wl.slice_t0;
    if (ran > g_wl.longest) g_wl.longest = ran;
    g_wl.inside = false;
    r->done.store(true);
    emscripten_fiber_swap(&g_wl.job_f, &g_wl.frame_f);   // never resumed: a fiber must not return
}
static void web_layout_start(const std::shared_ptr<LayoutRun>& run) {
    // 8 MB of C stack (native threads get as much; the layout's chains are deep) and 2 MB
    // save areas: the unwound chain's locals land there at every swap.
    // The C stack MUST start 16-aligned: the compiler assumes it and addresses some locals with an
    // OR in place of an ADD, so an 8-aligned stack (all malloc promises on wasm32) silently
    // corrupts them: printf put the decimal point a place off and the GPU relax came back wrong
    // (2026-12-04, W2). Carved 64-aligned out of a slightly bigger block.
    const size_t cbytes = 8u << 20;
    g_wl.cstack.resize(cbytes + 64); g_wl.job_as.resize(2u << 20); g_wl.frame_as.resize(2u << 20);
    char* cbase = (char*)(((uintptr_t)g_wl.cstack.data() + 63) & ~(uintptr_t)63);
    g_wl.run = run;
    g_wl.longest = 0; g_wl.slices = 0; g_wl.waits = 0;
    g_wl.start_t = emscripten_get_now();
    emscripten_fiber_init(&g_wl.job_f, web_layout_entry, nullptr, cbase, cbytes,
                          g_wl.job_as.data(), g_wl.job_as.size());
    emscripten_fiber_init_from_current_context(&g_wl.frame_f, g_wl.frame_as.data(), g_wl.frame_as.size());
    patch_layout::yield_hook = web_layout_yield;
    gpu::webgpu_set_map_wait_hook(web_layout_in_job, web_layout_wait);
    web_layout_schedule(0);
}
static void web_layout_finish() {
    patch_layout::yield_hook = nullptr;
    gpu::webgpu_set_map_wait_hook(nullptr, nullptr);
    std::printf("[patch-layout] web: %.1f s over %d slices, longest slice %.0f ms, %d readback waits\n",
                (emscripten_get_now() - g_wl.start_t) / 1000.0, g_wl.slices, g_wl.longest, g_wl.waits);
    std::fflush(stdout);
    g_wl.run.reset();
    std::vector<char>().swap(g_wl.cstack); std::vector<char>().swap(g_wl.job_as); std::vector<char>().swap(g_wl.frame_as);
}
static void web_layout_pump(void*) {                 // timer -> job, one slice
    if (!g_wl.run || g_wl.run->done.load()) return;
    ++g_wl.slices;
    g_wl_waited = false;
    emscripten_fiber_swap(&g_wl.frame_f, &g_wl.job_f);
    if (g_wl.run->done.load()) { web_layout_finish(); return; }
    web_layout_schedule(g_wl_waited ? 1 : 0);
}
extern "C" EMSCRIPTEN_KEEPALIVE void web_layout_pump_msg() { web_layout_pump(nullptr); }
bool web_layout_run_job(std::function<void()> job) {
    if (g_wl.run) return false;   // one at a time: a merge's layout is running
    auto run = std::make_shared<LayoutRun>();
    run->job = std::move(job);
    layout_gpu::attach(gpu::app_device());
    web_layout_start(run);
    return true;
}
#endif

struct VoxelMergeJob {
    enum class Phase { Splat, Expand, Sign, Mesh, MeshCount, MeshWrite, Finish, Layout, Done, Failed };
    std::shared_ptr<LayoutRun> layout;   // Phase::Layout: the patch layout in flight
    Phase phase = Phase::Splat;

    bool     mirror = false;
    bool     use_nets = false;     // Surface Nets extractor chosen (vs Marching Cubes)
    SdfPatternOpts pat;            // Pattern / Poles rows of the dialog
    std::vector<uint32_t> cutters; // the meshes it carves with
    bool     keep_detail = true;   // snap the extracted surface back onto the source soup
    bool     wrap = false;         // thin skin: shell round the source (see wrap_thin_skin)
    float    wrap_t = 0.0f;        // how far out the flood puts that shell
    float    wrap_keep = 0.0f;     // how far off the source it finally settles; 0 = on it
    SdfGrid  grid;
    int      band = 0;
    uint32_t tri_count    = 0;
    uint32_t corner_count = 0;
    uint32_t cell_count   = 0;
    uint64_t work_count   = 0;     // total voxel-touches, all batches
    uint64_t work_done    = 0;     // touches already dispatched (progress)
    // The splat in runs of < 2^31 touches: past 2^32 the uint32 scan wraps (0.98M tris at
    // R=512 is 6.8e9). off[] restarts at 0 per batch; the expand shader searches inside it.
    struct SplatBatch { uint32_t t0, t1, work; };
    std::vector<SplatBatch> batches;
    uint32_t batch        = 0;     // batch the expand pass is on
    uint32_t out_tris     = 0;
    uint32_t sign_off     = 0;     // resumable winding-sign cursor (corner index)
    uint32_t expand_off   = 0;     // same for the distance splat (work item)
    uint32_t cell_off     = 0;     // same for the extractor's two passes (cell)

    std::vector<float>    pos;     // source soup, kept for relax + paint transfer
    std::vector<uint32_t> idx;     // its tris (cutters already wound backwards), kept for the snap
    std::vector<uint32_t> vcol;    // per-source-vertex paint
    bool                  any_paint = false;
    // A single layered model (SDF used as a remesher) keeps its layers: copies of its
    // stack and active layer, every stored layer dense, indexed like the soup (the one
    // source's verts come first, at offset 0). Empty unless that case applies.
    PaintLayerStack       layers;
    std::vector<uint32_t> layers_act;
    std::vector<float>    vdens;   // per-source-vertex remesh density
    bool                  any_density = false;
    // Textured inputs: per-soup-tri UVs and texture slot (see gather_soup).
    std::vector<float>    soup_uv;
    std::vector<uint32_t> soup_tex;
    std::vector<std::shared_ptr<const MeshTexture>> texs, ntexs;
    std::vector<float>    soup_nrm;

    std::vector<FlowLine> flow_lines;   // Flow lines for Flow / Quad flow (dev hook CHISEL_FLOW_LINES)
    std::vector<float> field_cpu;  // post-flood signed field (read once, reused by relax)
    std::vector<float> soup;       // MC output triangle soup (read once in Mesh)

    // SDF scratch SSBOs — seam-owned gpu::Buffers (buffer-ownership migration Step 5).
    // Created via gpu::create_buffer, bound to the bind groups directly (no view
    // fabrication). Data movement with no seam primitive (the far_bits clear on dist,
    // the mc_out in-place resize, the CPU readbacks) stays raw GL via .handle — a
    // web-stage concern (WebGPU: copy_buffer→MapRead staging + a bind-group rebuild
    // around the mc_out resize). Released explicitly in the destructor.
    gpu::Buffer soup_pos, soup_idx, dist, field, mc_out, mc_cnt, tritab, splat_box, splat_off;

    // Fast-winding-number tree (sign pass): node array + leaf-contiguous tri order.
    gpu::Buffer fwn_nodes, fwn_order;

    // Compute pipelines + their Params UBOs, on the gpu:: seam (Seam Step 2b).
    // mc_pipe is compiled from either sdf_mc or sdf_nets per use_nets. Pipelines/UBOs
    // are POD handles → released in the destructor.
    gpu::ComputePipeline count_pipe, expand_pipe, sign_pipe, mc_pipe;
    gpu::Buffer          count_ubo, expand_ubo, sign_ubo, mc_ubo;

    std::chrono::high_resolution_clock::time_point t0;
    VoxelMergeResult res;

    ~VoxelMergeJob() {
        gpu::release_compute_pipeline(count_pipe);
        gpu::release_compute_pipeline(expand_pipe);
        gpu::release_compute_pipeline(sign_pipe);
        gpu::release_compute_pipeline(mc_pipe);
        gpu::release_buffer(count_ubo);
        gpu::release_buffer(expand_ubo);
        gpu::release_buffer(sign_ubo);
        gpu::release_buffer(mc_ubo);
        gpu::release_buffer(soup_pos);  gpu::release_buffer(soup_idx);
        gpu::release_buffer(dist);      gpu::release_buffer(field);
        gpu::release_buffer(mc_out);    gpu::release_buffer(mc_cnt);
        gpu::release_buffer(tritab);    gpu::release_buffer(splat_box);
        gpu::release_buffer(splat_off);
        gpu::release_buffer(fwn_nodes); gpu::release_buffer(fwn_order);
    }
};

// Mirror the signed field about the x=0 corner layer by copying the kept +x half
// onto the -x half, so an extractor reads an EXACTLY symmetric field. Used by the
// Surface-Nets mirror path: SN has no vertices on the plane to seam (unlike MC), so
// instead of clip/reflect surgery we symmetrise the field and extract the whole
// surface — its vertices come out in exact mirror pairs, continuous through x=0.
// (The grid origin was already snapped so x=0 is a corner layer, hence seam is an
// integer corner index and the mirror is index-exact.)
static void symmetrise_field_x(std::vector<float>& field, const SdfGrid& grid) {
    const int R1   = (int)grid.R + 1;
    const int seam = (int)std::lround(-grid.origin.x / grid.voxel);  // x=0 corner index
    if (seam <= 0 || seam >= (int)grid.R) return;                    // plane off-grid: nothing to do
    for (int k = 0; k < R1; k++)
    for (int j = 0; j < R1; j++)
        for (int i = 0; i < seam; i++) {            // -x corner <- mirrored +x corner
            const int src = 2 * seam - i;
            if (src > (int)grid.R) continue;
            field[i + R1 * (j + R1 * k)] = field[src + R1 * (j + R1 * k)];
        }
}

// ---- Textures through a merge ----------------------------------------------
// The result is one mesh, so it carries one image. UVs come over from the source
// tris (transfer_uv, buried halves avoided). One texture in, one texture out:
// it's simply kept. Otherwise every source island still on the surface is cut
// out of its image and packed into a new one of at most kMaxSide square, all
// shrunk by the same factor until they fit; bare-clay parts point at a white
// patch so they show their paint. Swallowed islands and empty image space drop
// out, so the shrink is usually mild. Normal maps take the same road, a second image
// with the same layout (a part without one stays flat), and the result keeps the
// source's smooth normals under them: the map only reads right on those, and a coarse
// source's merged surface otherwise shows its facets.
#ifdef __EMSCRIPTEN__
static constexpr int kMaxSide = 2048;   // glb.cpp's import cap: the 32-bit WASM heap
#else
static constexpr int kMaxSide = 4096;
#endif

// ---- Colour for closed holes -------------------------------------------------
// A tri with no source in reach sits on a patch the flood made over a hole. Its UV can
// only be a copy from the rim, which shows as flat, stepped colour. So each patch takes
// its colour from its rim instead: rim verts read the texture, the colour walks inward a
// ring at a time, then smooths, so it fades across the hole. Those colours need pixels
// of their own, so every patch tri gets a tiny cell in empty texture space. A cell per
// tri, not a flattened patch, as patches can curve and fold. A cell holds its tri's
// linear colour run out past the tri, which bilinear sampling gives back exactly, so
// even a tiny cell is seamless. No free space left = that tri keeps its rim copy.
// The image is copied, not edited: other meshes and undo share the original.
static void blend_closed_holes(Mesh& m, const std::vector<uint8_t>& filled) {
    if (!m.texture || !m.has_uv() || filled.size() != m.tri_count()) return;
    auto t0 = std::chrono::steady_clock::now();
    const uint32_t tc = m.tri_count(), vc = m.vertex_count();

    std::vector<uint8_t> state(vc, 0);   // 0 = not on a patch, 1 = waiting, 2 = rim, 3 = walked to, 4 = next ring
    uint32_t n_filled = 0;
    for (uint32_t t = 0; t < tc; t++)
        if (filled[t]) {
            n_filled++;
            for (int k = 0; k < 3; k++) state[m.indices[t*3 + k]] = 1;
        }
    if (n_filled == 0) return;
    // That's no hole: a mirror merge of a lopsided model has no source on a whole side.
    // Blending it would fill the image with blur (rubble at grid 512: 40% of the image).
    if (n_filled > tc / 10) {
        std::printf("[sdf] hole colour: skipped, %u of %u tris have no source\n", n_filled, tc);
        return;
    }

    // Rim verts: the average of what the real surface around them shows.
    std::vector<float> col((size_t)vc * 3, 0.0f);
    std::vector<uint16_t> taps(vc, 0);
    for (uint32_t t = 0; t < tc; t++) {
        if (filled[t]) continue;
        for (int k = 0; k < 3; k++) {
            const uint32_t v = m.indices[t*3 + k];
            if (!state[v]) continue;
            const uint32_t p = m.texture->sample(m.uv[t*6 + 2*k], m.uv[t*6 + 2*k + 1]);
            for (int c = 0; c < 3; c++) col[3*v + c] += (float)((p >> (8 * c)) & 0xFF);
            taps[v]++;
        }
    }
    std::vector<uint32_t> ring, next, inner;
    for (uint32_t v = 0; v < vc; v++)
        if (taps[v]) {
            for (int c = 0; c < 3; c++) col[3*v + c] /= (float)taps[v];
            state[v] = 2;
            ring.push_back(v);
        }
    // Mean of v's neighbours across patch tris, among those already coloured.
    auto mean_known = [&](uint32_t v, float out[3]) {
        float sum[3] = { 0.0f, 0.0f, 0.0f };
        int n = 0;
        for (uint32_t j = m.vert_tri_offset[v]; j < m.vert_tri_offset[v+1]; j++) {
            const uint32_t t = m.vert_tri_list[j];
            if (!filled[t]) continue;
            for (int k = 0; k < 3; k++) {
                const uint32_t u = m.indices[t*3 + k];
                if (u == v || (state[u] != 2 && state[u] != 3)) continue;
                for (int c = 0; c < 3; c++) sum[c] += col[3*u + c];
                n++;
            }
        }
        if (n) for (int c = 0; c < 3; c++) out[c] = sum[c] / (float)n;
        return n > 0;
    };
    // Inward, a ring per pass. A ring sees only the rings before it.
    std::vector<float> ring_col;
    while (!ring.empty()) {
        next.clear();
        for (uint32_t v : ring)
            for (uint32_t j = m.vert_tri_offset[v]; j < m.vert_tri_offset[v+1]; j++) {
                const uint32_t t = m.vert_tri_list[j];
                if (!filled[t]) continue;
                for (int k = 0; k < 3; k++) {
                    const uint32_t u = m.indices[t*3 + k];
                    if (state[u] == 1) { state[u] = 4; next.push_back(u); }
                }
            }
        ring_col.resize(next.size() * 3);
        for (size_t i = 0; i < next.size(); i++) mean_known(next[i], &ring_col[3*i]);
        for (size_t i = 0; i < next.size(); i++) {
            for (int c = 0; c < 3; c++) col[3*next[i] + c] = ring_col[3*i + c];
            state[next[i]] = 3;
            inner.push_back(next[i]);
        }
        ring.swap(next);
    }
    // Walking leaves rings; a few sweeps turn them into a fade. The rim stays put.
    for (int pass = 0; pass < 48; pass++)
        for (uint32_t v : inner) {
            float c3[3];
            if (mean_known(v, c3)) for (int c = 0; c < 3; c++) col[3*v + c] = c3[c];
        }

    uint32_t need = 0;
    for (uint32_t t = 0; t < tc; t++)
        if (filled[t] && state[m.indices[t*3]] >= 2 && state[m.indices[t*3+1]] >= 2 && state[m.indices[t*3+2]] >= 2)
            need++;
    if (need == 0) return;

    // Free cells: everything the rest of the surface reads is taken, plus a cell of
    // margin. Judged on this mesh's own UVs: what a merge swallowed is free to reuse.
    const int W = m.texture->w, H = m.texture->h;
    int s = 4, GW = 0, GH = 0;
    std::vector<uint8_t> taken;
    uint32_t free_cells = 0;
    for (;; s--) {
        GW = W / s; GH = H / s;
        taken.assign((size_t)GW * GH, 0);
        for (uint32_t t = 0; t < tc; t++) {
            if (filled[t]) continue;
            float x[3], y[3];
            for (int k = 0; k < 3; k++) {
                x[k] = m.uv[t*6 + 2*k] * (float)W / (float)s;
                y[k] = (1.0f - m.uv[t*6 + 2*k + 1]) * (float)H / (float)s;
            }
            const int x0 = std::max(0, (int)std::floor(std::min({x[0], x[1], x[2]})));
            const int x1 = std::min(GW - 1, (int)std::floor(std::max({x[0], x[1], x[2]})));
            const int y0 = std::max(0, (int)std::floor(std::min({y[0], y[1], y[2]})));
            const int y1 = std::min(GH - 1, (int)std::floor(std::max({y[0], y[1], y[2]})));
            const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
            const float sign = area < 0.0f ? -1.0f : 1.0f;
            for (int gy = y0; gy <= y1; gy++)
                for (int gx = x0; gx <= x1; gx++) {
                    // Past 2 x 2 cells a bounding box overstates a slanted tri: skip a
                    // cell lying wholly outside one of its edges.
                    bool outside = false;
                    if ((x1 - x0 > 1 || y1 - y0 > 1) && area != 0.0f)
                        for (int e = 0; e < 3 && !outside; e++) {
                            const int f = (e + 1) % 3;
                            float best = -1e30f;
                            for (int cx = 0; cx < 2; cx++)
                                for (int cy = 0; cy < 2; cy++)
                                    best = std::max(best, sign * ((x[f] - x[e]) * ((float)(gy + cy) - y[e]) -
                                                                  (y[f] - y[e]) * ((float)(gx + cx) - x[e])));
                            outside = best < 0.0f;
                        }
                    if (!outside) taken[(size_t)gy * GW + gx] = 1;
                }
        }
        std::vector<uint8_t> grown = taken;
        for (int gy = 0; gy < GH; gy++)
            for (int gx = 0; gx < GW; gx++) {
                if (!taken[(size_t)gy * GW + gx]) continue;
                for (int ny = std::max(0, gy - 1); ny <= std::min(GH - 1, gy + 1); ny++)
                    for (int nx = std::max(0, gx - 1); nx <= std::min(GW - 1, gx + 1); nx++)
                        grown[(size_t)ny * GW + nx] = 1;
            }
        taken.swap(grown);
        free_cells = 0;
        for (uint8_t c : taken) free_cells += c ? 0u : 1u;
        if (free_cells >= need || s == 3) break;
    }
    if (free_cells == 0) {
        std::printf("[sdf] hole colour: no free texture space, %u tris keep their rim copy\n", need);
        return;
    }

    auto out = std::make_shared<MeshTexture>();
    out->w = W; out->h = H; out->name = m.texture->name; out->rgba = m.texture->rgba;
    std::shared_ptr<MeshTexture> nout;
    if (m.normal_map) {
        nout = std::make_shared<MeshTexture>();
        nout->w = m.normal_map->w; nout->h = m.normal_map->h;
        nout->name = m.normal_map->name; nout->rgba = m.normal_map->rgba;
    }
    const float leg = (float)(s - 2);
    size_t cursor = 0;
    uint32_t placed = 0;
    for (uint32_t t = 0; t < tc && placed < free_cells; t++) {
        if (!filled[t]) continue;
        const uint32_t vi[3] = { m.indices[t*3], m.indices[t*3+1], m.indices[t*3+2] };
        if (state[vi[0]] < 2 || state[vi[1]] < 2 || state[vi[2]] < 2) continue;
        while (taken[cursor]) cursor++;
        const int X = (int)(cursor % GW) * s, Y = (int)(cursor / GW) * s;
        cursor++;
        for (int j = 0; j < s; j++)
            for (int i = 0; i < s; i++) {
                const float b1 = ((float)i + 0.5f - 1.0f) / leg, b2 = ((float)j + 0.5f - 1.0f) / leg;
                const float b0 = 1.0f - b1 - b2;
                uint8_t* o = &out->rgba[((size_t)(Y + j) * W + (X + i)) * 4];
                for (int c = 0; c < 3; c++) {
                    const float val = b0 * col[3*vi[0] + c] + b1 * col[3*vi[1] + c] + b2 * col[3*vi[2] + c];
                    o[c] = (uint8_t)std::lround(std::min(255.0f, std::max(0.0f, val)));
                }
                o[3] = 255;
            }
        // The normal map shares the UVs, and what's in its empty space is anyone's guess:
        // the cell's patch of it goes flat. It can be a different size to the colour map.
        if (nout) {
            const int NW = nout->w, NH = nout->h;
            const int nx0 = X * NW / W, nx1 = std::min(NW, ((X + s) * NW + W - 1) / W);
            const int ny0 = Y * NH / H, ny1 = std::min(NH, ((Y + s) * NH + H - 1) / H);
            for (int ny = ny0; ny < ny1; ny++)
                for (int nx = nx0; nx < nx1; nx++) {
                    uint8_t* o = &nout->rgba[((size_t)ny * NW + nx) * 4];
                    o[0] = 128; o[1] = 128; o[2] = 255; o[3] = 255;
                }
        }
        const float cx[3] = { (float)X + 1.0f, (float)X + 1.0f + leg, (float)X + 1.0f };
        const float cy[3] = { (float)Y + 1.0f, (float)Y + 1.0f, (float)Y + 1.0f + leg };
        for (int k = 0; k < 3; k++) {
            m.uv[t*6 + 2*k]     = cx[k] / (float)W;
            m.uv[t*6 + 2*k + 1] = 1.0f - cy[k] / (float)H;
        }
        placed++;
    }
    m.texture = out;
    if (nout) m.normal_map = nout;
    std::printf("[sdf] hole colour: %u of %u patch tris blended from the rim, %d px cells, %.1f%% of the image (%.0f ms)\n",
                placed, n_filled, s, 100.0 * placed * s * s / ((double)W * H),
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

void carry_textures(Mesh& m, const std::vector<float>& pos, const std::vector<uint32_t>& idx,
                           const std::vector<float>& soup_uv, const std::vector<uint32_t>& soup_tex,
                           const std::vector<std::shared_ptr<const MeshTexture>>& texs,
                           const std::vector<std::shared_ptr<const MeshTexture>>& ntexs,
                           const std::vector<float>& soup_nrm, float voxel,
                           const std::function<bool(Vec3, Vec3)>& on_skin, float inset = 0.0f) {
    auto t0 = std::chrono::steady_clock::now();
    const uint32_t snt = (uint32_t)(idx.size() / 3), tc = m.tri_count();
    std::vector<uint8_t> buried(snt, 0);
    for (uint32_t t = 0; t < snt; t++) {
        const float* a = &pos[3 * idx[t*3]], *b = &pos[3 * idx[t*3+1]], *c = &pos[3 * idx[t*3+2]];
        Vec3 A(a[0], a[1], a[2]), B(b[0], b[1], b[2]), C(c[0], c[1], c[2]);
        Vec3 n = (B - A).cross(C - A);
        float l = n.length();
        buried[t] = !(l > 1e-20f) || !on_skin((A + B + C) * (1.0f / 3.0f), n * (1.0f / l));
    }
    std::vector<uint32_t> isl;
    std::vector<float> map_n;
    const bool with_n = !soup_nrm.empty();
    std::vector<uint8_t> filled;
    transfer_uv(m, pos, idx, soup_uv, voxel, &buried, &isl, with_n ? &soup_nrm : nullptr, with_n ? &map_n : nullptr, inset, &filled);

    // Which images the surface actually shows (a merged-away part's doesn't count).
    std::vector<uint8_t> used(texs.size() + 1, 0);   // last = bare clay
    for (uint32_t t = 0; t < tc; t++) {
        // A speck with no source and no rim to copy from isn't bare clay: a handful of
        // those (8 of 1.6M tris) used to send the whole image through the shrinking repack.
        if (isl[t] == UINT32_MAX) continue;
        const uint32_t s = soup_tex[isl[t]];
        used[s == UINT32_MAX ? texs.size() : s] = 1;
    }
    int n_used = 0, only = -1;
    for (size_t s = 0; s < texs.size(); s++) if (used[s]) { n_used++; only = (int)s; }
    if (n_used == 0) { m.uv.clear(); return; }
    if (n_used == 1 && !used[texs.size()]) {
        m.texture = texs[only];
        m.normal_map = ntexs[only];
        if (m.normal_map) m.set_map_normals(std::move(map_n));
        std::printf("[sdf] texture kept (%dx%d)%s\n", m.texture->w, m.texture->h, m.normal_map ? " with its normal map" : "");
        blend_closed_holes(m, filled);
        return;
    }

    // Charts: one per source island on the surface, plus the white patch. Bounds
    // in source texels, y down (texel row = (1 - v) * h, as MeshTexture::sample).
    struct Chart { uint32_t slot; float x0, y0, x1, y1; int w, h, X, Y; };
    std::vector<Chart> charts;
    std::unordered_map<uint32_t, uint32_t> chart_of;   // island -> chart
    std::vector<uint32_t> tri_chart(tc);
    const uint32_t white = UINT32_MAX;
    for (uint32_t t = 0; t < tc; t++) {
        const uint32_t s = isl[t] == UINT32_MAX ? UINT32_MAX : soup_tex[isl[t]];
        const uint32_t key = s == UINT32_MAX ? white : isl[t];
        auto it = chart_of.find(key);
        uint32_t ci;
        if (it == chart_of.end()) {
            ci = (uint32_t)charts.size();
            chart_of.emplace(key, ci);
            charts.push_back({ s, 1e30f, 1e30f, -1e30f, -1e30f, 0, 0, 0, 0 });
        } else ci = it->second;
        tri_chart[t] = ci;
        Chart& c = charts[ci];
        if (s == UINT32_MAX) continue;
        const MeshTexture& tex = *texs[s];
        for (int k = 0; k < 3; k++) {
            const float x = m.uv[t*6 + 2*k] * tex.w, y = (1.0f - m.uv[t*6 + 2*k + 1]) * tex.h;
            c.x0 = std::min(c.x0, x); c.x1 = std::max(c.x1, x);
            c.y0 = std::min(c.y0, y); c.y1 = std::max(c.y1, y);
        }
    }
    for (Chart& c : charts) {
        if (c.slot == UINT32_MAX) { c.x0 = c.y0 = 0.0f; c.x1 = c.y1 = 4.0f; continue; }
        // A corner extended across a seam can reach past the island; never let a
        // chart outgrow its whole image.
        const MeshTexture& tex = *texs[c.slot];
        c.x1 = std::min(c.x1, c.x0 + (float)tex.w);
        c.y1 = std::min(c.y1, c.y0 + (float)tex.h);
    }

    // Shelf-pack at scale k, tallest first; binary-search the largest k that fits
    // kMaxSide square. (A skyline packer measured 54% vs 52% on two full AI
    // atlases: the loss is island bounding boxes overlapping in the source
    // layouts, not the shelves.)
    const int pad = 2;
    std::vector<uint32_t> order(charts.size());
    for (uint32_t i = 0; i < order.size(); i++) order[i] = i;
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
        return charts[a].y1 - charts[a].y0 > charts[b].y1 - charts[b].y0;
    });
    auto pack = [&](float k, int& top) {
        int x = 0, y = 0, row_h = 0;
        for (uint32_t ci : order) {
            Chart& c = charts[ci];
            const float sk = c.slot == UINT32_MAX ? 1.0f : k;   // the white patch never shrinks
            c.w = (int)std::ceil((c.x1 - c.x0) * sk) + 1 + 2 * pad;
            c.h = (int)std::ceil((c.y1 - c.y0) * sk) + 1 + 2 * pad;
            if (x + c.w > kMaxSide) { x = 0; y += row_h; row_h = 0; }
            if (c.w > kMaxSide || y + c.h > kMaxSide) return false;
            c.X = x; c.Y = y;
            x += c.w; row_h = std::max(row_h, c.h);
        }
        top = y + row_h;
        return true;
    };
    double area = 0.0;
    for (const Chart& c : charts) area += (double)(c.x1 - c.x0) * (c.y1 - c.y0);
    float lo = 0.0f, hi = std::min(1.0f, (float)std::sqrt((double)kMaxSide * kMaxSide / std::max(area, 1.0)));
    int used_h = 0;
    if (pack(hi, used_h)) lo = hi;
    else {
        for (int it = 0; it < 12; it++) {
            const float mid = 0.5f * (lo + hi);
            int top;
            if (pack(mid, top)) lo = mid; else hi = mid;
        }
    }
    const float k = lo;
    if (!(k > 1e-3f) || !pack(k, used_h)) {   // tens of thousands of specks: give up, show clay
        std::printf("[sdf] textures dropped: %zu islands won't pack\n", charts.size());
        m.uv.clear();
        return;
    }
    const int AW = kMaxSide, AH = std::max(1, used_h);

    // Fill: each atlas texel reads its chart's source image, n x n taps when
    // shrinking so a halved image averages instead of skipping texels.
    auto atlas = std::make_shared<MeshTexture>();
    atlas->w = AW; atlas->h = AH; atlas->name = "merged";
    atlas->rgba.assign((size_t)AW * AH * 4, 255);
    const int taps = std::min(4, (int)std::ceil(1.0f / k - 1e-3f));
    bool any_n = false;
    for (const Chart& c : charts) any_n = any_n || (c.slot != UINT32_MAX && ntexs[c.slot]);
    std::shared_ptr<MeshTexture> natlas;
    if (any_n) {
        natlas = std::make_shared<MeshTexture>();
        natlas->w = AW; natlas->h = AH; natlas->name = "merged-normal";
        natlas->rgba.resize((size_t)AW * AH * 4);
        for (size_t i = 0; i < (size_t)AW * AH; i++) {   // flat
            uint8_t* o = &natlas->rgba[4 * i];
            o[0] = 128; o[1] = 128; o[2] = 255; o[3] = 255;
        }
    }
    for (const Chart& c : charts) {
        if (c.slot == UINT32_MAX) continue;   // stays white
        const MeshTexture& tex = *texs[c.slot];
        const MeshTexture* ntex = ntexs[c.slot].get();
        for (int py = c.Y; py < c.Y + c.h && py < AH; py++)
            for (int px = c.X; px < c.X + c.w; px++) {
                uint32_t sum[4] = { 0, 0, 0, 0 }, nsum[4] = { 0, 0, 0, 0 };
                for (int ty = 0; ty < taps; ty++)
                    for (int tx = 0; tx < taps; tx++) {
                        const float ax = (float)px + (tx + 0.5f) / taps, ay = (float)py + (ty + 0.5f) / taps;
                        const float sx = c.x0 + (ax - (float)(c.X + pad)) / k;
                        const float sy = c.y0 + (ay - (float)(c.Y + pad)) / k;
                        const uint32_t p = tex.sample(sx / tex.w, 1.0f - sy / tex.h);
                        for (int ch = 0; ch < 4; ch++) sum[ch] += (p >> (8 * ch)) & 0xFF;
                        if (!ntex) continue;
                        const uint32_t q = ntex->sample(sx / tex.w, 1.0f - sy / tex.h);
                        for (int ch = 0; ch < 4; ch++) nsum[ch] += (q >> (8 * ch)) & 0xFF;
                    }
                uint8_t* o = &atlas->rgba[((size_t)py * AW + px) * 4];
                for (int ch = 0; ch < 4; ch++) o[ch] = (uint8_t)(sum[ch] / (taps * taps));
                if (!ntex) continue;
                uint8_t* no = &natlas->rgba[((size_t)py * AW + px) * 4];
                for (int ch = 0; ch < 4; ch++) no[ch] = (uint8_t)(nsum[ch] / (taps * taps));
            }
    }

    // Point every corner at its chart's new place.
    for (uint32_t t = 0; t < tc; t++) {
        const Chart& c = charts[tri_chart[t]];
        for (int kk = 0; kk < 3; kk++) {
            float ax, ay;
            if (c.slot == UINT32_MAX) {
                ax = c.X + pad + 2.0f; ay = c.Y + pad + 2.0f;   // the patch's middle
            } else {
                const MeshTexture& tex = *texs[c.slot];
                const float sx = m.uv[t*6 + 2*kk] * tex.w, sy = (1.0f - m.uv[t*6 + 2*kk + 1]) * tex.h;
                ax = c.X + pad + (sx - c.x0) * k;
                ay = c.Y + pad + (sy - c.y0) * k;
            }
            m.uv[t*6 + 2*kk]     = ax / AW;
            m.uv[t*6 + 2*kk + 1] = 1.0f - ay / AH;
        }
    }
    m.texture = atlas;
    m.normal_map = natlas;
    if (natlas) m.set_map_normals(std::move(map_n));
    std::printf("[sdf] textures repacked: %d image(s)%s%s, %zu islands -> %dx%d at %.0f%% scale (%.0f ms)\n",
                n_used, used[texs.size()] ? " + bare clay" : "", natlas ? " + normal maps" : "", charts.size(), AW, AH, 100.0f * k,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    blend_closed_holes(m, filled);
}

// Each step past 256 is a smaller jump: that's where a merge starts to cost real time.
static const int kMergeSteps[] = { 64, 90, 128, 180, 256, 320, 384, 512, 640, 768 };
static double g_merge_ms_per_corner = 0.0;   // this session's last merge, for the prompt's estimate

bool voxel_merge_would_wrap(const std::vector<float>& pos, const std::vector<uint32_t>& idx, float ext,
                            float* thin_share, float* open_ratio) {
    float open = 0.0f;
    const float thin = thin_skin_share(pos, idx, 0.005f * ext, open);
    if (thin_share) *thin_share = thin;
    if (open_ratio) *open_ratio = open;
    return thin >= 0.25f || open >= 2.0f;
}

VoxelMergeJob* voxel_merge_begin(Scene& scene, ComputeState& cs,
                                 int resolution, bool mirror, bool surface_nets,
                                 bool subtract, bool keep_detail, int close_holes,
                                 SdfPatternOpts pattern) {
    VoxelMergeJob* job = new VoxelMergeJob();
    job->mirror = mirror;
    job->pat = pattern;
    g_flow_base = FlowBaseStash{};   // a stale Flow grid must never reach a later rebuild
    job->keep_detail = keep_detail;
    job->t0 = std::chrono::high_resolution_clock::now();

    auto fail = [&](const std::string& msg) -> VoxelMergeJob* {
        job->res.error = msg;
        job->phase = VoxelMergeJob::Phase::Failed;
        return job;
    };

    if (!cs.supported) return fail("GPU compute unavailable");

    // ---- 1. Gather soup ----
    // Cut parts always carve what they reach. The dialog's Subtract adds the unselected meshes that do; the Remesh
    // key works on one mesh as it is and carves nothing.
    std::vector<uint32_t> cutters;
    if (pattern.cut_parts) voxel_merge_cutters(scene, subtract, cutters);
    if (subtract || !cutters.empty())
        std::printf("[sdf] carving with %zu mesh(es)%s\n", cutters.size(),
                    subtract ? ": the Cut parts and the unselected ones touching the selection" : ", the Cut parts that reach it");
    subtract = subtract || !cutters.empty();
    job->cutters = cutters;
    std::vector<uint32_t> idx;
    uint32_t n_additive = 0, n_cutter = 0;
    size_t   additive_floats = 0;
    job->res.in_entities = gather_soup(scene, job->pos, idx, job->vcol, job->any_paint,
                                       job->vdens, job->any_density,
                                       subtract, cutters, n_additive, n_cutter, additive_floats,
                                       job->soup_uv, job->soup_tex, job->texs, job->ntexs, job->soup_nrm);
    job->res.in_tris     = (uint32_t)(idx.size() / 3);
    if (idx.empty()) {
        for (uint32_t id : scene.selected_ids())
            if (const MeshEntity* e = scene.find_entity(id); e && e->cut) return fail("only Cut parts are selected: select what they cut");
        return fail("selection has no triangles");
    }
    // Dev (CHISEL_FLOW_LINES / the Quad flow dev panel): Flow lines for Flow and Quad flow, from a
    // lines file of "x y z" rows, a blank row between lines. The tool that drew them on the model
    // (U) was removed 2026-12-04; this is the only way in.
    {
        const QuadFlowDev& qd = quad_flow_dev();
        if (qd.lines < 0) job->flow_lines.clear();
        if (const char* fl = qd.lines > 0 && qd.lines <= (int)qd.line_files.size() ? qd.line_files[qd.lines - 1].c_str() : nullptr) {
            if (FILE* f = std::fopen(fl, "r")) {
                job->flow_lines.clear();
                std::vector<uint8_t>& hard = quad_flow_dev().line_hard;
                hard.clear();
                FlowLine L; char buf[256]; bool cur_hard = false;
                auto push = [&]() {
                    if (L.pts.size() >= 2) { job->flow_lines.push_back(L); hard.push_back(cur_hard ? 1 : 0); }
                    L = FlowLine{}; cur_hard = false;
                };
                while (std::fgets(buf, sizeof buf, f)) {
                    float x, y, z;
                    if (std::sscanf(buf, "%f %f %f", &x, &y, &z) == 3) { L.pts.push_back(Vec3(x, y, z)); L.nrm.push_back(Vec3(0, 0, 1)); }
                    else {
                        push();
                        if (buf[0] == '#' && std::strstr(buf, "hard")) cur_hard = true;
                    }
                }
                push();
                std::fclose(f);
                std::printf("[sdf-flow] DEV: %zu Flow line(s) from %s\n", job->flow_lines.size(), fl);
            }
        }
    }
    if (n_additive == 1 && n_cutter == 0 && scene.selected_ids().size() == 1) {
        const MeshEntity* src = scene.find_entity(scene.selected_ids().front());
        const Mesh* sm = !src ? nullptr : src->is_copy() ? &src->part->surf : &src->mesh;
        if (sm && !sm->paint_layers.empty()) {
            const uint32_t svc = sm->vertex_count();
            job->layers     = sm->paint_layers;
            job->layers_act = sm->color;
            job->layers_act.resize(svc, 0u);
            paint_layers_begin_carry(job->layers, svc);   // dense, cut to this level
            job->layers.carrying = false;                 // a copy, not a live carry
        }
    } else {
        for (uint32_t id : scene.selected_ids()) {
            const MeshEntity* e = scene.find_entity(id);
            if (e && !(e->is_copy() ? e->part->surf : e->mesh).paint_layers.empty()) {
                std::printf("[paint-layers] merging %u models: layers are flattened into the result\n",
                            n_additive + n_cutter);
                break;
            }
        }
    }
    if (subtract && n_additive == 0)
        return fail("only Cut parts are selected: select what they cut");
    // GPU-side soup: coarse when a mesh is far denser than the grid (see
    // gather_coarse_soup), else the gathered one. pos/idx stay the full soup.
    std::vector<float>    coarse_pos;
    std::vector<uint32_t> coarse_idx;
    size_t coarse_additive = 0;
#if !defined(__EMSCRIPTEN__)
    gather_coarse_soup(scene, subtract, cutters,
                       std::max(16, std::min(resolution, voxel_merge_max_resolution())),
                       coarse_pos, coarse_idx, coarse_additive);
#endif
    const bool coarse = !coarse_idx.empty();
    const std::vector<float>&    gpos = coarse ? coarse_pos : job->pos;
    const std::vector<uint32_t>& gidx = coarse ? coarse_idx : idx;
    const uint32_t tri_count = (uint32_t)(gidx.size() / 3);
    job->tri_count = tri_count;

    // ---- 2. Grid (cubic, padded so the surface never touches the wall) ----
    // Bound to the ADDITIVE (kept) verts: the carve region lives inside them, and
    // cutters poking outside still sum into the winding correctly without stealing
    // resolution. (additive_floats == pos.size() for a plain union.)
    const std::vector<float>& pos = job->pos;
    Vec3 lo(pos[0], pos[1], pos[2]);
    Vec3 hi = lo;
    for (size_t i = 0; i < additive_floats; i += 3) {
        lo.x = std::min(lo.x, pos[i  ]); hi.x = std::max(hi.x, pos[i  ]);
        lo.y = std::min(lo.y, pos[i+1]); hi.y = std::max(hi.y, pos[i+1]);
        lo.z = std::min(lo.z, pos[i+2]); hi.z = std::max(hi.z, pos[i+2]);
    }
    // The coarse soup is a lower level's cage, and a cage bulges OUT past the surface it
    // subdivides into at every tip (sharkface's fin, 2026-12-03: sliced off at the grid wall,
    // 8-20 open edges, plain merge and every pattern alike). The grid must hold it too.
    if (coarse) {
        const Vec3 lo0 = lo, hi0 = hi;
        for (size_t i = 0; i < coarse_additive; i += 3) {
            lo.x = std::min(lo.x, coarse_pos[i  ]); hi.x = std::max(hi.x, coarse_pos[i  ]);
            lo.y = std::min(lo.y, coarse_pos[i+1]); hi.y = std::max(hi.y, coarse_pos[i+1]);
            lo.z = std::min(lo.z, coarse_pos[i+2]); hi.z = std::max(hi.z, coarse_pos[i+2]);
        }
        const float out = std::max(std::max(std::max(lo0.x - lo.x, hi.x - hi0.x), std::max(lo0.y - lo.y, hi.y - hi0.y)),
                                   std::max(lo0.z - lo.z, hi.z - hi0.z));
        if (out > 0.0f) {
            const float ext0 = std::max(hi0.x - lo0.x, std::max(hi0.y - lo0.y, hi0.z - lo0.z));
            std::printf("[sdf] coarse soup pokes %.1f%% of the size past the model: grid grown to hold it\n",
                        100.0 * out / std::max(ext0, 1e-12f));
        }
    }
    // Mirror mode symmetrises about the app's mirror plane (world x=0): widen the
    // x window to [-X, +X] so the kept +x half spans the whole result.
    if (mirror) {
        float X = std::max(std::fabs(lo.x), std::fabs(hi.x));
        lo.x = -X; hi.x = X;
    }

    int R = std::max(16, std::min(resolution, voxel_merge_max_resolution()));
    float ext = std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z));
    if (!(ext > 0.0f)) return fail("degenerate selection bounds");

    SdfGrid& grid = job->grid;
    grid.R     = (uint32_t)R;
    grid.voxel = ext / (float)(R - 2 * GRID_PAD);     // R-2*PAD cells span the AABB
    grid.origin = lo - Vec3(grid.voxel, grid.voxel, grid.voxel) * (float)GRID_PAD;
    job->res.R = grid.R;
    std::printf("[sdf] grid R=%d, voxel %.5f, box %.4f across (%.2f GB a grid)\n",
                (int)grid.R, grid.voxel, grid.voxel * (float)grid.R,
                (double)grid.R * grid.R * grid.R * 4.0 / 1e9);

    // Sign band thickness is a constant ABSOLUTE width, not a constant voxel count:
    // the flood fill assumes the band is a closed separating shell, so at a fixed
    // voxel count it thins in world units as R grows and leaks through thin features.
    // Anchor BAND_DILATE voxels at R=128 and scale; floor at BAND_DILATE.
    job->band = std::max(BAND_DILATE,
        (int)std::lround((double)BAND_DILATE * (R - 2 * GRID_PAD) / (128 - 2 * GRID_PAD)));

    // Thin skin or open sheet -> wrap instead of trusting the sign. Measured on the
    // source, so the choice doesn't move with the resolution slider. Measured share of
    // area with a back within 0.5% of the size: pure film 96-100%, part film (sheds,
    // tyres) 38%, solid AI models and sculpts 0-12%. A subtract keeps the sign pass:
    // its cutters only exist as a backwards winding.
    if (!subtract) {
        float open_ratio = 0.0f, thin = 0.0f;
        job->wrap = voxel_merge_would_wrap(gpos, gidx, ext, &thin, &open_ratio);
        // Just over the one voxel the flood needs to seal. Tied to the voxel and not to a
        // world width, as anything narrower than 2t stays bridged: more resolution has
        // to mean more shape. Close holes widens it for a model full of them, and stops
        // at 2.5: on rubble, 5 tore the shell open, with GRID_PAD at 4.
        if (job->wrap) {
            static const float kFloodVoxels[3] = { 1.25f, 1.875f, 2.5f };
            const float flood = kFloodVoxels[std::min(2, std::max(0, close_holes))];
            job->wrap_t = flood * grid.voxel;
            job->wrap_keep = 0.5f * grid.voxel;
            // The wide band only guards the sign flood, which a wrap doesn't run. Every
            // triangle pays for the band cubed, so this is most of a big wrap's GPU time.
            job->band = std::min(job->band, 3);
            // A wider flood still needs real distances out to its own width.
            if (close_holes > 0) job->band = std::max(job->band, (int)std::ceil(flood) + 1);
        }
        job->res.wrapped = job->wrap;
        std::printf("[sdf] thin skin check: %.0f%% of the surface has a back within 0.5%% of the size, "
                    "open edges %.2f -> %s\n", 100.0f * thin, open_ratio,
                    job->wrap ? "wrapping" : "solid");
    }

    // Snap the x origin so a corner layer lands exactly on x=0 (shift < half voxel),
    // so every cell sits wholly on one side and clip_to_plus_x gives a clean seam.
    if (mirror) {
        int seam_i = (int)std::lround(-grid.origin.x / grid.voxel);
        seam_i = std::max(0, std::min(seam_i, (int)grid.R));
        grid.origin.x = -(float)seam_i * grid.voxel;
    }

    job->corner_count = grid.corners();
    job->cell_count   = grid.cells();

    // ---- 3. Allocate SSBOs + upload soup (seam-owned gpu::Buffers) ----
    using gpu::Usage;
    const uint32_t zero = 0u;
    // Source soup (uploaded at create).
    job->soup_pos = gpu::create_buffer(cs.gpu_dev, gpos.data(), gpos.size()*sizeof(float),  Usage::Storage);
    job->soup_idx = gpu::create_buffer(cs.gpu_dev, gidx.data(), gidx.size()*sizeof(uint32_t), Usage::Storage);

    // Fast-winding-number tree for the sign pass (replaces the brute all-tris sum).
    std::vector<FwnNodeGPU> fwn_nodes;
    std::vector<uint32_t>   fwn_order;
    build_fwn_tree(gpos, gidx, fwn_nodes, fwn_order);
    job->fwn_nodes = gpu::create_buffer(cs.gpu_dev, fwn_nodes.data(),
                                        fwn_nodes.size()*sizeof(FwnNodeGPU), Usage::Storage);
    job->fwn_order = gpu::create_buffer(cs.gpu_dev, fwn_order.data(),
                                        fwn_order.size()*sizeof(uint32_t),  Usage::Storage);

    // Load-balanced splat scratch: per-tri voxel box (6 uints: g0.xyz+span.xyz) +
    // the exclusive scan of footprints (offset). box is GPU-written then read back
    // for a CPU scan (CopySrc); offset is uploaded back for the expand pass's owner search.
    job->splat_box = gpu::create_buffer(cs.gpu_dev, nullptr, (uint64_t)tri_count*6*sizeof(uint32_t), Usage::Storage | Usage::CopySrc);
    job->splat_off = gpu::create_buffer(cs.gpu_dev, nullptr, (uint64_t)tri_count*sizeof(uint32_t),   Usage::Storage);

    // Packed-distance accumulator: atomicMin target in expand, read by sign; wrap mode
    // reads it back instead of running sign (CopySrc). Cleared to BAND_FAR's bit pattern via the seam clear primitive
    // (non-zero fill word: CPU-upload on WebGPU, ClearBuffer-with-pattern on GL).
    job->dist = gpu::create_buffer(cs.gpu_dev, nullptr, (uint64_t)job->corner_count*sizeof(uint32_t), Usage::Storage | Usage::CopySrc);
    uint32_t far_bits;
    { float bf = BAND_FAR; std::memcpy(&far_bits, &bf, sizeof(float)); }
    gpu::clear_buffer(cs.gpu_dev, job->dist, far_bits);

    // Signed field: written by sign, read back for the flood fill, uploaded back, read by MC (CopySrc).
    job->field = gpu::create_buffer(cs.gpu_dev, nullptr, (uint64_t)job->corner_count*sizeof(float), Usage::Storage | Usage::CopySrc);

    // Extractor output-triangle counter (atomic): read back to size mc_out, then reset (CopySrc).
    job->mc_cnt = gpu::create_buffer(cs.gpu_dev, &zero, sizeof(uint32_t), Usage::Storage | Usage::CopySrc);

    // MC/Nets triangle soup output: tiny placeholder, resized in-place after the count pass (CopySrc).
    job->mc_out = gpu::create_buffer(cs.gpu_dev, nullptr, sizeof(float)*18, Usage::Storage | Usage::CopySrc);

    // Static MC case table.
    job->tritab = gpu::create_buffer(cs.gpu_dev, MC_TRI_TABLE, sizeof(MC_TRI_TABLE), Usage::Storage);

#ifndef CHISEL_BACKEND_WEBGPU
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
#endif

    // ---- Compile pipelines (gpu:: seam) ----
    using gpu::BindEntry; using gpu::Bind;
    const BindEntry count_layout[] = {
        { BIND_SDF_SOUP_POS,  Bind::StorageRead,      0 },
        { BIND_SDF_SOUP_IDX,  Bind::StorageRead,      0 },
        { BIND_SDF_SPLAT_BOX, Bind::StorageReadWrite, 0 },  // writeonly box[]
        { BIND_PARAMS,        Bind::Uniform,          sizeof(SdfCountParamsGPU) },
    };
    job->count_pipe = gpu::create_compute_pipeline(cs.gpu_dev,
        gpu::embedded_shader("sdf_count"), count_layout, 4);

    const BindEntry expand_layout[] = {
        { BIND_SDF_SOUP_POS,     Bind::StorageRead,      0 },
        { BIND_SDF_SOUP_IDX,     Bind::StorageRead,      0 },
        { BIND_SDF_DIST,         Bind::StorageReadWrite, 0 },  // atomicMin
        { BIND_SDF_SPLAT_BOX,    Bind::StorageRead,      0 },
        { BIND_SDF_SPLAT_OFFSET, Bind::StorageRead,      0 },
        { BIND_PARAMS,           Bind::Uniform,          sizeof(SdfExpandParamsGPU) },
    };
    job->expand_pipe = gpu::create_compute_pipeline(cs.gpu_dev,
        gpu::embedded_shader("sdf_expand"), expand_layout, 6);

    const BindEntry sign_layout[] = {
        { BIND_SDF_SOUP_POS,    Bind::StorageRead,      0 },
        { BIND_SDF_SOUP_IDX,    Bind::StorageRead,      0 },
        { BIND_SDF_DIST,        Bind::StorageRead,      0 },  // read (written atomically in expand)
        { BIND_SDF_FIELD,       Bind::StorageReadWrite, 0 },
        { BIND_SDF_FWN_NODES,   Bind::StorageRead,      0 },  // FWN tree
        { BIND_SDF_FWN_TRIORDER,Bind::StorageRead,      0 },  // leaf tri order
        { BIND_PARAMS,          Bind::Uniform,          sizeof(SdfSignParamsGPU) },
    };
    job->sign_pipe = gpu::create_compute_pipeline(cs.gpu_dev,
        gpu::embedded_shader("sdf_sign"), sign_layout, 7);

    // Iso-surface extractor: Surface Nets (smoother, quad-dominant) or MC (default,
    // manifold-robust). Either way it drives the same mc_pipe two-pass dispatch in
    // the Mesh phase, so nothing downstream of here cares which one was compiled.
    // Mirror handling differs by extractor. MC lands vertices exactly on the x=0
    // corner layer, so the mirror path keeps the +x half and reflects it (the
    // clip_to_plus_x / reflect / H-D seam machinery). Surface Nets puts vertices at
    // cell centres — none sit on the plane — so that surgery can't seam it. Instead
    // the SN mirror path symmetrises the FIELD about x=0 in the Mesh phase and
    // extracts the whole thing: vertices come out in exact mirror pairs, continuous
    // through the plane, no seam to close. (Handled in Mesh/Finish via use_nets.)
    const bool use_nets = surface_nets;
    job->use_nets       = use_nets;
    if (use_nets) {
        const BindEntry nets_layout[] = {
            { BIND_SDF_FIELD,    Bind::StorageRead,      0 },
            { BIND_SDF_MC_OUT,   Bind::StorageReadWrite, 0 },
            { BIND_SDF_MC_COUNT, Bind::StorageReadWrite, 0 },  // atomic counter
            { BIND_PARAMS,       Bind::Uniform,          sizeof(SdfMeshParamsGPU) },
        };
        job->mc_pipe = gpu::create_compute_pipeline(cs.gpu_dev,
            gpu::embedded_shader("sdf_nets"), nets_layout, 4);
    } else {
        const BindEntry mc_layout[] = {
            { BIND_SDF_FIELD,    Bind::StorageRead,      0 },
            { BIND_SDF_MC_OUT,   Bind::StorageReadWrite, 0 },
            { BIND_SDF_MC_COUNT, Bind::StorageReadWrite, 0 },  // atomic counter
            { BIND_SDF_TRITABLE, Bind::StorageRead,      0 },
            { BIND_PARAMS,       Bind::Uniform,          sizeof(SdfMeshParamsGPU) },
        };
        job->mc_pipe = gpu::create_compute_pipeline(cs.gpu_dev,
            gpu::embedded_shader("sdf_mc"), mc_layout, 5);
    }
    if (!job->count_pipe.handle || !job->expand_pipe.handle ||
        !job->sign_pipe.handle  || !job->mc_pipe.handle)
        return fail("SDF shader compile failed (see stderr)");

    // Persistent Params UBOs (one per kernel; mc + nets share the SdfMeshParamsGPU layout).
    job->count_ubo  = gpu::create_buffer(cs.gpu_dev, nullptr, sizeof(SdfCountParamsGPU),  gpu::Usage::Uniform);
    job->expand_ubo = gpu::create_buffer(cs.gpu_dev, nullptr, sizeof(SdfExpandParamsGPU), gpu::Usage::Uniform);
    job->sign_ubo   = gpu::create_buffer(cs.gpu_dev, nullptr, sizeof(SdfSignParamsGPU),   gpu::Usage::Uniform);
    job->mc_ubo     = gpu::create_buffer(cs.gpu_dev, nullptr, sizeof(SdfMeshParamsGPU),   gpu::Usage::Uniform);

    sdf_gl_check("pre-merge (stale)");   // drain inherited errors so attribution is clean
    job->idx = std::move(idx);           // uploaded + tree built; the CPU snap reads it in Finish
    job->phase = VoxelMergeJob::Phase::Splat;
    return job;
}

// A copy is one GPU job the driver can't interrupt. If it holds the engine past the
// preempt limit while the desktop waits to draw (0.64 s on Linux xe), the engine is reset
// and our context dies. A 0.5 GB grid at R=512 is enough, so big copies go in pieces.
static const uint64_t GPU_COPY_PIECE = 64ull << 20;
static void read_in_pieces(ComputeState& cs, const gpu::Buffer& b, uint64_t bytes, void* out) {
    for (uint64_t off = 0; off < bytes; off += GPU_COPY_PIECE)
        gpu::read_buffer(cs.gpu_dev, b, off, std::min(GPU_COPY_PIECE, bytes - off), (char*)out + off);
}
static void write_in_pieces(ComputeState& cs, gpu::Buffer& b, uint64_t bytes, const void* data) {
    for (uint64_t off = 0; off < bytes; off += GPU_COPY_PIECE) {
        gpu::write_buffer(cs.gpu_dev, b, off, (const char*)data + off, std::min(GPU_COPY_PIECE, bytes - off));
#ifndef CHISEL_BACKEND_WEBGPU
        glFlush();
#endif
    }
}

// Desktop: a merge tick keeps feeding slices until kTickGpuMs of real GPU time has gone
// by, waiting on each slice so the clock is the GPU's and not the submit's. The fixed
// counts below were sized for the old laptop APU: 2 x 32768 corners a frame is ~2000
// frames for a 513^3 grid - half a minute at 16 ms a frame, 22 min behind a 62.9M-tri
// redraw (2026-11-25). Each slice stays its own submission, under the driver's 5 s job
// watchdog. The web keeps the fixed counts: there's no cheap wait there.
static bool merge_tick_budget_left(ComputeState& cs, const gpu::Buffer& fence,
                                   std::chrono::steady_clock::time_point t0) {
#if defined(__EMSCRIPTEN__)
    (void)cs; (void)fence; (void)t0;
    return false;
#else
    constexpr double kTickGpuMs = 40.0;
    uint32_t sink = 0;
    gpu::read_buffer(cs.gpu_dev, fence, 0, sizeof(sink), &sink);   // waits for the slices so far
    const bool left = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - t0).count() < kTickGpuMs;
    return recorder::value("sdf_tick", left ? 1.0 : 0.0) != 0.0;   // a replay splits the work as the recording did
#endif
}

VoxelMergeStatus voxel_merge_tick(Scene& scene, ComputeState& cs,
                                  VoxelMergeJob& j, VoxelMergeResult& out) {
    // Pipelines were compiled in begin; tick dispatches them through cs.gpu_dev.
    using Phase = VoxelMergeJob::Phase;
    const SdfGrid& grid = j.grid;
    const uint32_t zero = 0u;
    auto done = [&](VoxelMergeStatus s) { out = j.res; return s; };
    auto fail = [&](const std::string& msg) {
        j.res.error = msg;
        j.phase = Phase::Failed;
#ifndef CHISEL_BACKEND_WEBGPU
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
        glUseProgram(0);
#endif
        out = j.res;
        return VoxelMergeStatus::Failed;
    };

    // The end of a merge (normals, attributes, splice into the scene): run straight from Finish,
    // or after the patch layout's thread (Phase::Layout).
    auto finish_tail = [&](Mesh& welded) -> VoxelMergeStatus {
        const float wrap_off = (j.mirror && j.use_nets) ? j.wrap_t : j.wrap_keep;
        auto src_on_skin = [&](Vec3 c, Vec3 n) {
            const float hv = 0.5f * grid.voxel;
            if (j.wrap) return sample_field(j.field_cpu, grid, c + n * (j.wrap_t + hv)) > 0.0f;
            return sample_field(j.field_cpu, grid, c + n * hv) > 0.0f &&
                   sample_field(j.field_cpu, grid, c - n * hv) < 0.0f;
        };
            welded.build_adjacency();
            welded.recompute_normals();   // clean per-vertex normals (GPU normals were orientation-only)
            report_pattern_stats(welded);  // needless poles + grain patches (sdf-patterns stage 0)

            if (!j.texs.empty())
                carry_textures(welded, j.pos, j.idx, j.soup_uv, j.soup_tex, j.texs, j.ntexs, j.soup_nrm, grid.voxel,
                               src_on_skin, wrap_off);

            // Reproject vertex paint + remesh density from the source meshes
            // (skipped entirely if no source carries either attribute).
            std::vector<uint32_t> pick;
            const bool carry_layers = !j.layers.empty();
            // Skin-aware pick first, so a coarse input's colour doesn't lose its own
            // surface near a join to a dense neighbour's vertices (see pick_soup_sources).
            std::vector<uint32_t> skin_pick;
            if (j.any_paint || j.any_density) {
                pick_soup_sources(welded, j.pos, j.idx, grid.voxel, src_on_skin, skin_pick, wrap_off);
                transfer_attrs_world(welded, j.pos, j.vcol, j.any_paint,
                                     j.vdens, j.any_density,
                                     grid.origin, grid.voxel, grid.R,
                                     carry_layers ? &pick : nullptr, &skin_pick);
            }
            if (carry_layers) {
                // Every layer takes the same source vertex the composite did, so the
                // result looks the same and every layer survives.
                const uint32_t wvc = welded.vertex_count();
                auto carry = [&](const std::vector<uint32_t>& src) {
                    std::vector<uint32_t> out(wvc, 0u);
                    for (uint32_t v = 0; v < wvc; v++)
                        if (pick[v] != UINT32_MAX && pick[v] < src.size()) out[v] = src[pick[v]];
                    return out;
                };
                welded.color = carry(j.layers_act);
                for (int i = 0; i < (int)j.layers.layers.size(); i++) {
                    if (i == j.layers.active) continue;
                    PaintLayer& L = j.layers.layers[i];
                    L.rgba   = carry(L.rgba);
                    L.vcount = wvc;
                    paint_layer_pack(L);
                }
                welded.paint_layers = std::move(j.layers);
            }

            // The session recorder (recorder.h): this mesh can't be made twice the same - the GPU passes race and
            // the layout runs on a thread - so a replay came out a few thousand verts off and every stroke after it
            // landed on another surface. A recording keeps the result; a replay swaps it in for its own.
            {
                bool replayed = false;
                const std::string rp = recorder::result("sdf", replayed);
                if (!rp.empty()) {
                    ProjectData pd;
                    if (replayed) {
                        if (load_project(rp.c_str(), pd) == LoadResult::OK && pd.entities.size() == 1) {
                            welded = std::move(pd.entities[0].mesh);
                            welded.build_adjacency();
                            welded.recompute_normals();   // not in the file
                        } else std::printf("[replay] %s won't load: keeping the merge as computed\n", rp.c_str());
                    } else if (welded.tri_count() <= 12000000u) {   // past that the copy costs seconds and GBs: replay recomputes
                        pd.entities.resize(1);
                        EntityRecord& e = pd.entities[0];
                        e.id = 1; pd.active_id = 1; pd.next_id = 2; pd.selected_ids = { 1 };
                        e.mesh = std::move(welded);   // moved in and back out: no copy of a big mesh
                        const SaveResult sr = save_project(rp.c_str(), pd);
                        welded = std::move(e.mesh);
                        if (sr != SaveResult::OK) std::printf("[recorder] could not keep the merge result: %s\n", result_string(sr));
                    }
                }
            }

            j.res.out_tris  = welded.tri_count();
            j.res.out_verts = welded.vertex_count();

            // ---- Manifold report (surfaced so a bad merge is visible before print) ----
            manifold_report(welded, j.res.boundary_edges, j.res.nonmanifold_edges, j.res.flipped_edges, j.res.components);

            // ---- H-D: gate the splice on the report (MC mirror path only). A reflected
            //      MC merge MUST be watertight by construction; any boundary/non-manifold
            //      edge means the seam failed to close -> refuse rather than detonate
            //      downstream. SN is exempt: like the faithful path it tolerates the
            //      naive-SN two-sheet non-manifold edges (MC remains the print default). ----
            if (j.mirror && !j.use_nets && (j.res.boundary_edges != 0 || j.res.nonmanifold_edges != 0)) {
                char buf[160];
                std::snprintf(buf, sizeof(buf),
                              "mirror seam did not close (%u bnd, %u nonmf) - merge refused "
                              "to avoid corrupt topology",
                              j.res.boundary_edges, j.res.nonmanifold_edges);
                return fail(buf);
            }

            // ---- Splice into the scene as the merged entity ----
            uint32_t merged_id = scene.merge_selected_into(welded, 0);
            // What carved by its role has done so: out of sight, kept for the next time. Meshes the dialog's Subtract
            // used stay as they were.
            for (uint32_t id : j.cutters)
                if (MeshEntity* e = scene.find_entity(id); e && e->cut) e->visible = false;
            if (merged_id == 0) return fail("scene splice failed");

            auto t1 = std::chrono::high_resolution_clock::now();
            j.res.elapsed_ms = std::chrono::duration<double, std::milli>(t1 - j.t0).count();
            g_merge_ms_per_corner = j.res.elapsed_ms / (double)j.corner_count;
            j.res.success = true;
            j.phase = Phase::Done;
            return done(VoxelMergeStatus::Done);
    };

    switch (j.phase) {
    case Phase::Splat: {

        // ---- Pass A (count): per-tri voxel box, degenerates -> 0 ----
        // GL-owned SSBOs wrapped in transient gpu::Buffer views; the seam's per-dispatch
        // + submit barriers are a superset of the old explicit glMemoryBarrier.
        SdfCountParamsGPU cu = {};
        cu.ox = grid.origin.x; cu.oy = grid.origin.y; cu.oz = grid.origin.z;
        cu.voxel = grid.voxel; cu.R = (int)grid.R; cu.band = j.band; cu.triCount = j.tri_count;
        gpu::write_buffer(cs.gpu_dev, j.count_ubo, 0, &cu, sizeof(cu));

        const gpu::BindBufferEntry cbg[] = {
            { BIND_SDF_SOUP_POS,  &j.soup_pos,  j.soup_pos.size },
            { BIND_SDF_SOUP_IDX,  &j.soup_idx,  j.soup_idx.size },
            { BIND_SDF_SPLAT_BOX, &j.splat_box, j.splat_box.size },
            { BIND_PARAMS,        &j.count_ubo, sizeof(SdfCountParamsGPU) },
        };
        gpu::BindGroup cgrp = gpu::create_bind_group(cs.gpu_dev, j.count_pipe, cbg, 4);
        {
            gpu::ComputeBatch b = gpu::begin_compute(cs.gpu_dev);
            sdf_dispatch_seam(b, j.count_pipe, cgrp, j.tri_count);
            gpu::submit(b);
        }
        gpu::release_bind_group(cgrp);
        sdf_gl_check("count dispatch");

        // ---- Pass B (exclusive scan, CPU): read boxes, scan footprints to offsets,
        //      get total work items. On WebGPU this becomes a GPU scan + mapAsync. ----
        std::vector<uint32_t> box_cpu((size_t)j.tri_count*6), off_cpu(j.tri_count);
        gpu::read_buffer(cs.gpu_dev, j.splat_box, 0,
                         (uint64_t)j.tri_count*6*sizeof(uint32_t), box_cpu.data());
        // The expand pass's owner search needs off[] monotonic inside a batch, and a
        // uint32 offset that wrapped mid-scan gave garbage owners -> OOB atomicMin into
        // dist[] (the old non-deterministic crash). So a batch closes before its offsets
        // could pass 2^31; one tri's box is at most (R+1)^3 = 1.35e8 at R=512, so it
        // always fits in a fresh batch.
        uint64_t kBatchWork = 1ull << 31;
        // Dev: CHISEL_SPLAT_BATCH=<touches> forces small batches, so a small model can
        // prove many batches give the same bytes as one.
        if (const char* e = std::getenv("CHISEL_SPLAT_BATCH"))
            kBatchWork = std::max<uint64_t>(1, std::strtoull(e, nullptr, 10));
        j.batches.clear();
        uint64_t acc = 0, total = 0;
        uint32_t t0 = 0;
        for (uint32_t t = 0; t < j.tri_count; t++) {
            uint64_t footprint = (uint64_t)box_cpu[6*t+3] * box_cpu[6*t+4] * box_cpu[6*t+5];
            if (acc + footprint > kBatchWork) {
                j.batches.push_back({ t0, t, (uint32_t)acc });
                t0 = t; acc = 0;
            }
            off_cpu[t] = (uint32_t)acc;
            acc += footprint;
            total += footprint;
        }
        if (acc > 0) j.batches.push_back({ t0, j.tri_count, (uint32_t)acc });
        j.work_count = total;          // total voxel-touches across all tris
        if (j.batches.size() > 1)
            std::printf("[sdf] splat: %.2fG voxel-touches in %zu batches (tris=%u R=%d band=%d)\n",
                        (double)total / 1e9, j.batches.size(), j.tri_count, grid.R, j.band);
#ifdef CHISEL_DEBUG
        {
            // Validate every counted box stays inside [0,R]^3 (free: box_cpu is on CPU).
            uint32_t bad_box = 0, max_idx = 0;
            for (uint32_t t = 0; t < j.tri_count; t++) {
                uint32_t sx = box_cpu[6*t+3];
                if (sx == 0) continue;
                uint32_t hi_i = box_cpu[6*t  ] + sx            - 1;
                uint32_t hi_j = box_cpu[6*t+1] + box_cpu[6*t+4] - 1;
                uint32_t hi_k = box_cpu[6*t+2] + box_cpu[6*t+5] - 1;
                if (hi_i > (uint32_t)grid.R || hi_j > (uint32_t)grid.R || hi_k > (uint32_t)grid.R) bad_box++;
                uint32_t m = std::max(hi_i, std::max(hi_j, hi_k));
                if (m > max_idx) max_idx = m;
            }
            std::printf("[sdf][dbg] tris=%u corners=%u cells=%u R=%d band=%d | work=%llu batches=%zu | box max-axis-idx=%u out-of-range=%u\n",
                        j.tri_count, j.corner_count, j.cell_count, grid.R, j.band,
                        (unsigned long long)j.work_count, j.batches.size(), max_idx, bad_box);
            if (bad_box)
                std::printf("[sdf][dbg] WARNING %u boxes exceed [0,R] - expand pass writes OOB into dist[]\n", bad_box);
        }
#endif
        gpu::write_buffer(cs.gpu_dev, j.splat_off, 0, off_cpu.data(),
                          (uint64_t)j.tri_count*sizeof(uint32_t));

        j.expand_off = 0;
        j.work_done = 0;
        j.batch = 0;
        j.sign_off = 0;
        j.phase = j.work_count > 0u ? Phase::Expand : (j.wrap ? Phase::Mesh : Phase::Sign);
        return done(VoxelMergeStatus::Working);
    }

    case Phase::Expand: {
        // ---- Pass C (expand + splat): one thread per work item, in slices ----
        // The driver kills any one GPU job that runs too long (5 s on Linux xe), and
        // reads then come back as zeros. A slice is its own submission with its own
        // clock, and a whole number of 64-thread groups so none spills into the next.
        const uint32_t EXPAND_SLICE = 4000000u, SLICES_PER_TICK = 4u;
        SdfExpandParamsGPU eu = {};
        eu.ox = grid.origin.x; eu.oy = grid.origin.y; eu.oz = grid.origin.z;
        eu.voxel = grid.voxel; eu.R = (int)grid.R;

        const gpu::BindBufferEntry ebg[] = {
            { BIND_SDF_SOUP_POS,     &j.soup_pos,  j.soup_pos.size },
            { BIND_SDF_SOUP_IDX,     &j.soup_idx,  j.soup_idx.size },
            { BIND_SDF_DIST,         &j.dist,      j.dist.size },
            { BIND_SDF_SPLAT_BOX,    &j.splat_box, j.splat_box.size },
            { BIND_SDF_SPLAT_OFFSET, &j.splat_off, j.splat_off.size },
            { BIND_PARAMS,           &j.expand_ubo, sizeof(SdfExpandParamsGPU) },
        };
        gpu::BindGroup egrp = gpu::create_bind_group(cs.gpu_dev, j.expand_pipe, ebg, 6);
        const auto tick_t0 = std::chrono::steady_clock::now();
        for (uint32_t s = 0; (s < SLICES_PER_TICK || merge_tick_budget_left(cs, j.mc_cnt, tick_t0)) &&
                             j.batch < j.batches.size(); s++) {
            const VoxelMergeJob::SplatBatch& sb = j.batches[j.batch];
            const uint32_t n = std::min(EXPAND_SLICE, sb.work - j.expand_off);
            eu.triBegin = sb.t0; eu.triCount = sb.t1; eu.workCount = sb.work;
            eu.workOffset = j.expand_off;
            gpu::write_buffer(cs.gpu_dev, j.expand_ubo, 0, &eu, sizeof(eu));
            gpu::ComputeBatch b = gpu::begin_compute(cs.gpu_dev);
            sdf_dispatch_seam(b, j.expand_pipe, egrp, n);
            gpu::submit(b);
#ifndef CHISEL_BACKEND_WEBGPU
            glFlush();
#endif
            j.expand_off += n;
            j.work_done  += n;
            if (j.expand_off >= sb.work) { j.batch++; j.expand_off = 0; }
        }
        gpu::release_bind_group(egrp);
        if (j.batch >= j.batches.size()) {
            sdf_gl_check("expand dispatch");
            // Wrap mode decides inside by flooding air and reads distance only, so the sign
            // pass would be wasted work: most of a merge's time, and its worst slices can
            // outlast the GPU watchdog (a film has no far field for the tree to skip).
            j.phase = j.wrap ? Phase::Mesh : Phase::Sign;
        }
        return done(VoxelMergeStatus::Working);
    }

    case Phase::Sign: {
        // Winding sign + field (one thread per corner). The single heaviest pass
        // (O(band_corners * tris), seconds at R>=128) -> budgeted across frames, a
        // few 32k-corner slices per tick. Each slice is its own ring submission via
        // glFlush so no GPU job approaches the watchdog; the window keeps pumping.
        SdfSignParamsGPU su = {};
        su.ox = grid.origin.x; su.oy = grid.origin.y; su.oz = grid.origin.z;
        su.voxel = grid.voxel; su.R = (int)grid.R;
        su.triCount = j.tri_count; su.cornerCount = j.corner_count; su.bandFar = BAND_FAR;
        su.beta = FWN_BETA;

        const gpu::BindBufferEntry sbg[] = {
            { BIND_SDF_SOUP_POS,     &j.soup_pos,  j.soup_pos.size },
            { BIND_SDF_SOUP_IDX,     &j.soup_idx,  j.soup_idx.size },
            { BIND_SDF_DIST,         &j.dist,      j.dist.size },
            { BIND_SDF_FIELD,        &j.field,     j.field.size },
            { BIND_SDF_FWN_NODES,    &j.fwn_nodes, j.fwn_nodes.size },
            { BIND_SDF_FWN_TRIORDER, &j.fwn_order, j.fwn_order.size },
            { BIND_PARAMS,           &j.sign_ubo,  sizeof(SdfSignParamsGPU) },
        };
        gpu::BindGroup sgrp = gpu::create_bind_group(cs.gpu_dev, j.sign_pipe, sbg, 7);
        const uint32_t SIGN_SLICE      = 32768u;  // worst-case all-band slice ~ <1s on Vega 8
        const uint32_t SLICES_PER_TICK = 2u;      // tune: smaller = smoother window, more ticks.
                                                  // Leaning small on purpose — user prefers a
                                                  // responsive low-FPS window over a multi-second
                                                  // freeze; never let one tick block for seconds.
        const auto tick_t0 = std::chrono::steady_clock::now();
        for (uint32_t s = 0; (s < SLICES_PER_TICK || merge_tick_budget_left(cs, j.mc_cnt, tick_t0)) &&
                             j.sign_off < j.corner_count; s++) {
            uint32_t n = std::min(SIGN_SLICE, j.corner_count - j.sign_off);
            su.cornerOffset = j.sign_off;       // only field that changes per slice
            gpu::write_buffer(cs.gpu_dev, j.sign_ubo, 0, &su, sizeof(su));
            gpu::ComputeBatch b = gpu::begin_compute(cs.gpu_dev);
            sdf_dispatch_seam(b, j.sign_pipe, sgrp, n);
            gpu::submit(b);
#ifndef CHISEL_BACKEND_WEBGPU
            glFlush();   // separate ring submission per slice (own watchdog window)
#endif
            j.sign_off += n;
        }
        gpu::release_bind_group(sgrp);
        if (j.sign_off >= j.corner_count) {
            sdf_gl_check("sign dispatch (chunked)");
            j.phase = Phase::Mesh;
        }
        return done(VoxelMergeStatus::Working);
    }

    case Phase::Mesh: {
        // ---- Off-band sign flood (CPU): read field, propagate inside/outside into
        //      the off-band bulk so MC sees no false crossing, upload for MC. Keep the
        //      CPU copy for the relax in Finish (field SSBO isn't written after this,
        //      so one readback serves both). ----
        j.field_cpu.assign(j.corner_count, 0.0f);
        // dist holds the float bits of the magnitude the sign pass would have copied over,
        // BAND_FAR off-band included.
        read_in_pieces(cs, j.wrap ? j.dist : j.field,
                       (uint64_t)j.corner_count*sizeof(float), j.field_cpu.data());
        if (j.wrap) wrap_thin_skin(j.field_cpu, grid.R, j.wrap_t, BAND_FAR);
        else        fill_off_band_sign(j.field_cpu, grid.R, BAND_FAR);
        // Anti-pimple: flatten the lattice-frequency scallop of the trilinear
        // zero set before anything reads the field (extractor, relax reprojection,
        // cross-field Hessian). Two gentle passes; form stays, pimples go.
        smooth_field_band(j.field_cpu, grid.R, BAND_FAR, /*passes=*/2, /*blend=*/0.5f);
        // Surface-Nets mirror: make the field exactly symmetric here, so the SN
        // dispatch below extracts a continuous mirror-paired surface (no seam to
        // close). MC's mirror path leaves the field as-is and seams at extraction.
        if (j.mirror && j.use_nets)
            symmetrise_field_x(j.field_cpu, grid);
        write_in_pieces(cs, j.field, (uint64_t)j.corner_count*sizeof(float), j.field_cpu.data());

        j.cell_off = 0;
        j.phase = Phase::MeshCount;
        return done(VoxelMergeStatus::Working);
    }

    case Phase::MeshCount:
    case Phase::MeshWrite: {
        // ---- Extractor, tally then emit, in slices across frames (see Phase::Expand).
        //      Each slice's cells mostly hold nothing, so they're cheap: at grid 512 a
        //      single job over all 134M of them is what the watchdog killed. ----
        const bool counting = j.phase == Phase::MeshCount;
        const uint32_t MESH_SLICE = 4000000u, SLICES_PER_TICK = 2u;
        SdfMeshParamsGPU mu = {};
        mu.ox = grid.origin.x; mu.oy = grid.origin.y; mu.oz = grid.origin.z;
        mu.voxel = grid.voxel; mu.R = (int)grid.R; mu.cellCount = j.cell_count;
        mu.count_only = counting ? 1 : 0;
        mu.cap = counting ? 0u : j.out_tris;

        // Built fresh each tick: resizing mc_out between the passes recreates it on
        // WebGPU (new handle). Surface Nets omits the tri-table binding.
        gpu::BindGroup mgrp;
        if (j.use_nets) {
            const gpu::BindBufferEntry mbg[] = {
                { BIND_SDF_FIELD,    &j.field,  j.field.size },
                { BIND_SDF_MC_OUT,   &j.mc_out, j.mc_out.size },
                { BIND_SDF_MC_COUNT, &j.mc_cnt, j.mc_cnt.size },
                { BIND_PARAMS,       &j.mc_ubo, sizeof(SdfMeshParamsGPU) },
            };
            mgrp = gpu::create_bind_group(cs.gpu_dev, j.mc_pipe, mbg, 4);
        } else {
            const gpu::BindBufferEntry mbg[] = {
                { BIND_SDF_FIELD,    &j.field,  j.field.size },
                { BIND_SDF_MC_OUT,   &j.mc_out, j.mc_out.size },
                { BIND_SDF_MC_COUNT, &j.mc_cnt, j.mc_cnt.size },
                { BIND_SDF_TRITABLE, &j.tritab, j.tritab.size },
                { BIND_PARAMS,       &j.mc_ubo, sizeof(SdfMeshParamsGPU) },
            };
            mgrp = gpu::create_bind_group(cs.gpu_dev, j.mc_pipe, mbg, 5);
        }
        const auto tick_t0 = std::chrono::steady_clock::now();
        for (uint32_t s = 0; (s < SLICES_PER_TICK || merge_tick_budget_left(cs, j.mc_cnt, tick_t0)) &&
                             j.cell_off < j.cell_count; s++) {
            const uint32_t n = std::min(MESH_SLICE, j.cell_count - j.cell_off);
            mu.cellOffset = j.cell_off;
            gpu::write_buffer(cs.gpu_dev, j.mc_ubo, 0, &mu, sizeof(mu));
            gpu::ComputeBatch b = gpu::begin_compute(cs.gpu_dev);
            sdf_dispatch_seam(b, j.mc_pipe, mgrp, n);
            gpu::submit(b);
#ifndef CHISEL_BACKEND_WEBGPU
            glFlush();
#endif
            j.cell_off += n;
        }
        gpu::release_bind_group(mgrp);
        if (j.cell_off < j.cell_count) return done(VoxelMergeStatus::Working);
        sdf_gl_check(counting ? "mc-count dispatch" : "mc-write dispatch");

        if (counting) {
            uint32_t out_tris = 0;
            gpu::read_buffer(cs.gpu_dev, j.mc_cnt, 0, sizeof(uint32_t), &out_tris);
            if (out_tris == 0) return fail("merge produced no geometry (raise resolution?)");
            j.out_tris = out_tris;
            // Size MC_OUT exactly, reset the counter, then emit.
            gpu::resize_buffer(cs.gpu_dev, j.mc_out, (uint64_t)out_tris * 18 * sizeof(float),
                               gpu::Usage::Storage | gpu::Usage::CopySrc);
            gpu::write_buffer(cs.gpu_dev, j.mc_cnt, 0, &zero, sizeof(uint32_t));
            j.cell_off = 0;
            j.phase = Phase::MeshWrite;
            return done(VoxelMergeStatus::Working);
        }

        // ---- Readback the MC soup (the only large readback). On WebGPU -> mapAsync. ----
        j.soup.assign((size_t)j.out_tris * 18, 0.0f);
        read_in_pieces(cs, j.mc_out, (uint64_t)j.soup.size()*sizeof(float), j.soup.data());

        j.phase = Phase::Finish;
        return done(VoxelMergeStatus::Working);
    }

    case Phase::Finish: {
        // ---- Hash-weld -> watertight indexed Mesh ----
        // Tight snap (voxel*1e-5): the MC shader canonicalizes edge orientation so a
        // shared edge yields a bit-identical vertex from both cells; a looser tol only
        // risks false fusion of a distinct nearby sheet into a non-manifold edge.
        // Put the soup in a fixed order first. The GPU appends triangles in whatever
        // order its threads finish, and the weld numbers verts in the order it meets
        // them, so two merges of the same model used to differ in vertex order, and
        // with it every order-dependent step after (flips, the pole walk): up to 5%
        // apart in pole counts. Sorted, a merge is repeatable, so pattern A/Bs compare
        // like with like. Each tri's own corner order comes from its cell, so is fixed.
        sort_soup(j.soup, j.out_tris);
        Mesh welded;
        hash_weld(j.soup, j.out_tris, grid.voxel * 1e-5f, welded);
        {   // a tri whose corners the weld fused breaks the surface (holes, 3-face edges): say so
            uint32_t collapsed = 0;
            for (size_t t = 0; t + 2 < welded.indices.size(); t += 3) {
                const uint32_t a = welded.indices[t], b = welded.indices[t + 1], c = welded.indices[t + 2];
                collapsed += a == b || b == c || c == a;
            }
            if (collapsed) std::printf("[sdf] MC weld: %u tris collapsed (corners fused into one point)\n", collapsed);
        }

#ifdef CHISEL_DEBUG
        {
            uint32_t b=0, nm=0, fl=0, comp=0;
            manifold_report(welded, b, nm, fl, comp);
            std::printf("[sdf][dbg] raw MC weld: %u tris, %u verts | boundary_edges=%u nonmanifold=%u flipped=%u components=%u\n",
                        welded.tri_count(), welded.vertex_count(), b, nm, fl, comp);
        }
#endif

        // ---- Relax the MC triangulation onto the (already read-back) signed field ----
        // Spreads the blocky/uneven MC tris to uniform spacing while holding the
        // silhouette. Reuses j.field_cpu from the Mesh phase (no second readback).
        // Cross-field flow: curvature-aligned 4-RoSy field from the SDF Hessian
        // steers the relax (edge flow follows the form) and a valence-flip pass
        // between the two relax halves consolidates poles at the field's
        // singularities. Flips move no vertices, so mirror pairing (position-
        // based) and the H-D watertight gate are unaffected; on a sphere the
        // confidence weight goes to ~0 and this degrades to the old plain relax.
        // Keep detail: pull the relaxed surface back onto the source meshes.
        // Everything above only ever sees the voxel grid, so detail finer than
        // about a voxel is gone by construction; the source soup still has it.
        // A hit counts only if the field says it sits on the result's skin —
        // outside half a voxel out along the normal, inside half a voxel in.
        // That turns away each input's buried half at a join (inside on both
        // sides) and a cutter's sheet in open air (outside on both sides).
        // Reach is one voxel: the snap restores sub-voxel detail, it doesn't
        // reshape. Runs with snap=false too, so both paths print a DRIFT line.
        // Wrapped: the flood's shell settles most of the way back first, as it has no
        // business being a bigger model. It can't land ON the source: both walls would
        // meet in a film thinner than a triangle and poke through each other. The skin
        // test is off there, because every source point lies inside the shell by design.
        auto snap_to_source = [&](Mesh& m, const std::vector<uint8_t>* pinned, float seam_tol) {
            const float hv = 0.5f * grid.voxel;
            if (j.wrap) settle_wrap(m, j.wrap_t - j.wrap_keep, pinned, seam_tol);
            snap_mesh_to_soup(m, j.pos, j.idx, grid.voxel, grid.voxel + j.wrap_keep, j.keep_detail,
                              pinned, seam_tol,
                              [&](Vec3 c, Vec3 n) {
                                  return j.wrap ||
                                         (sample_field(j.field_cpu, grid, c + n * hv) > 0.0f &&
                                          sample_field(j.field_cpu, grid, c - n * hv) < 0.0f);
                              }, j.wrap_keep);
        };
        // The Surface Nets mirror never snaps (it would break the pairing), so its shell
        // stays where the flood put it.
        const float wrap_off = (j.mirror && j.use_nets) ? j.wrap_t : j.wrap_keep;
        // Is this source tri on the result's skin? Wrapped: every source tri sits inside
        // the shell, so ask instead whether open air lies past the shell in front of it.
        auto src_on_skin = [&](Vec3 c, Vec3 n) {
            const float hv = 0.5f * grid.voxel;
            if (j.wrap) return sample_field(j.field_cpu, grid, c + n * (j.wrap_t + hv)) > 0.0f;
            return sample_field(j.field_cpu, grid, c + n * hv) > 0.0f &&
                   sample_field(j.field_cpu, grid, c - n * hv) < 0.0f;
        };

        // Walk rounds: 90 up to 1M result verts, 30 past that. 30 had stopped well short:
        // 90 left 16% fewer needless pole pairs on the suite (hex, agree, kinks all better)
        // for ~8 ms a round per 40k verts; huge merges keep 30 so they don't grow by tens of
        // seconds (2026-11-27). Dev hook: CHISEL_POLE_ROUNDS=n forces n (0 = walk off).
        static const int pole_rounds_env = (int)env_float("CHISEL_POLE_ROUNDS", -1.0f);
        const int pole_rounds = pole_rounds_env >= 0 ? pole_rounds_env
                              : (welded.vertex_count() <= 1000000u ? 90 : 30);
        // Dev hook: CHISEL_EVEN_ITERS=0 puts the last relax back on plain neighbour averaging.
        static const int even_iters = (int)env_float("CHISEL_EVEN_ITERS", 8.0f);
        // The dialog's Poles toggle: off = no walk (as CHISEL_POLE_ROUNDS=0; flips still run).
        // Patch layout lays its own quads over the surface, so the triangles' poles mean nothing to it: no
        // walk. A 606k-vert chameleon saves 7.5 s; six models laid out as well on balance without it
        // (2026-12-03: spread better on 3, worse on 1; poles fewer on 2, more on 2).
        const bool is_patch_layout = j.pat.pattern == (int)SdfPattern::PatchLayout;
        const int walk_rounds = j.pat.poles_on && !is_patch_layout ? pole_rounds : 0;
        // The dialog's Pattern row. Curvature nudge: the 4-way cross field from the SDF's
        // curvature pulls edges along the bends. Plain: the same relax with no field.
        const bool graph = j.pat.pattern == (int)SdfPattern::GraphPaper;
        // Flow re-lays the faithful merge, and the MC mirror's +x half (seam row on x = 0).
        // The Surface Nets mirror pairs verts by position over the whole model, which a
        // re-laid half can't keep, so there it falls back.
        // Quad flow: Flow on a square grid. With mirror it lays the +x half like Flow (a
        // row on x = 0) and the reflection carries which diagonals pair the tris.
        const bool quad  = j.pat.pattern == (int)SdfPattern::QuadFlow;
        const bool flow  = j.pat.pattern == (int)SdfPattern::Flow || quad;
        const bool flow_sn = flow && j.mirror && j.use_nets;
        if (flow_sn) {
            std::printf("[sdf-flow] Flow isn't available with the Surface Nets mirror: using Curvature nudge\n");
            j.res.note = "Flow doesn't work with Surface Nets + mirror: used Curvature nudge";
        }
        // Flow's own verdict, passed on to the user (a merge that falls back says so).
        // Quads: hand the pairing to the mesh, per tri the edge that is its hidden diagonal.
        // True when there are quads, which then skip flips, the pole walk and the tri relax
        // (they would cut across the squares); only the snap onto the source runs.
        auto take_quads = [&]() {
            if (!quad || g_quad_diag.empty()) return false;
            std::unordered_set<uint64_t> dg(g_quad_diag.begin(), g_quad_diag.end());
            const uint32_t tc = welded.tri_count();
            welded.quad_diag.assign(tc, 0xFF);
            for (uint32_t t = 0; t < tc; t++)
                for (int k = 0; k < 3; k++)
                    if (dg.count(flow::ekey(welded.indices[t*3+k], welded.indices[t*3+(k+1)%3]))) { welded.quad_diag[t] = (uint8_t)k; break; }
            return true;
        };
        auto run_flow = [&](std::vector<uint8_t>* seam, const FlowGuide* guide = nullptr) {
            if (flow_remesh(welded, j.field_cpu, grid, j.pat.levels_after, seam, quad, guide)) {
                if (!g_flow_note.empty()) j.res.note = g_flow_note;
                return;
            }
            // Points slid onto a start line can crowd and leave a grid that won't close
            // (predator and a thin blade, 2026-11-27): try once more without it.
            if (guide && flow_remesh(welded, j.field_cpu, grid, j.pat.levels_after, seam, quad, nullptr)) {
                std::printf("[sdf-flow] start line didn't close: laid without it\n");
                j.res.note = g_flow_note.empty() ? "Flow couldn't start from the line here: laid without it" : g_flow_note;
                return;
            }
            std::printf("[sdf-flow] Flow failed on this model: plain merge kept\n");
            j.res.note = "Flow couldn't close this model: kept the plain merge (try another Detail)";
        };
        const bool nudge = j.pat.pattern == (int)SdfPattern::CurvatureNudge
                        || j.pat.pattern == (int)SdfPattern::Curvature6 || graph || flow_sn;
        const int  rosy  = j.pat.pattern == (int)SdfPattern::Curvature6 ? 6 : 4;
        // 6-way also steers the flips and the pole walk (stage 2b). Dev hook
        // CHISEL_FIELD_FLIPS: bit 1 = flips, bit 2 = walk (default 3 = both).
        static const int field_flips = (int)env_float("CHISEL_FIELD_FLIPS", 3.0f);
        std::printf("[sdf-pattern] mode %s, pattern %s, poles %s%s\n",
                    sdf_mode_row().items[j.use_nets ? 1 : 0].name,
                    sdf_pattern_row().items[j.pat.pattern].name,
                    sdf_poles_row().items[j.pat.poles].name, j.pat.poles_on ? "" : " (off)");
        const auto pole_t0 = std::chrono::steady_clock::now();
        if (j.mirror && !j.use_nets) {
            // MC keep-+x-and-reflect: relax that half alone (seam pinned), then
            // mirror it -> both sides identical, exact partner map, no seam fight.
            std::vector<uint8_t> seam;
            clip_to_plus_x(welded, grid.voxel, seam);
            weld_near_seam(welded, grid.voxel, seam);   // B: collapse the seam sliver column
            // Flow lines on a mirror merge: the +x half of each (cut where it crosses to -x),
            // smoothed as on a plain merge; the seam stays the start line beside them.
            FlowGuide mg;
            if (flow && !j.flow_lines.empty()) {
                mg.plane = false;
                const float keep = -0.5f * grid.voxel;
                for (const FlowLine& L : j.flow_lines) {
                    const int n = (int)L.pts.size(), k = 4;
                    uint32_t run = 0;
                    for (int i = 0; i < n; i++) {
                        const int lo = std::max(0, i - k), hi = std::min(n - 1, i + k);
                        const int r = std::min(i - lo, hi - i);
                        Vec3 m(0, 0, 0);
                        for (int q = i - r; q <= i + r; q++) m += L.pts[q];
                        m = m * (1.0f / (float)(2 * r + 1));
                        if (m.x >= keep) { mg.pts.push_back(m); run++; }
                        else if (run) { if (run >= 2) mg.stroke_end.push_back((uint32_t)mg.pts.size()); else mg.pts.pop_back(); run = 0; }
                    }
                    if (run >= 2) mg.stroke_end.push_back((uint32_t)mg.pts.size());
                    else if (run) mg.pts.pop_back();
                }
                mg.band = 0.75f * grid.voxel;
                std::printf("[sdf-flow] mirror merge: %zu Flow line piece(s) on the +x half\n", mg.stroke_end.size());
            }
            if (flow) run_flow(&seam, mg.stroke_end.empty() ? nullptr : &mg);
            if (!take_quads()) {
            CrossField flow_field;
            if (graph) build_graph_field(welded, j.field_cpu, grid, flow_field);
            else if (nudge) {
                build_cross_field(welded, j.field_cpu, grid, flow_field, rosy);
                smooth_cross_field(welded, flow_field, /*iters=*/24);
            }
            const CrossField* fp = nudge ? &flow_field : nullptr;
            relax_to_field(welded, j.field_cpu, grid, /*iters=*/4, /*lambda=*/0.5f, &seam, fp);  // A: 1D seam relax
            const CrossField* st = rosy == 6 ? fp : nullptr;
            uint32_t flips = flip_valence(welded, &seam, 3, (field_flips & 1) ? st : nullptr);
            PoleStats ps = reduce_poles(welded, j.field_cpu, grid, &seam, walk_rounds, (field_flips & 2) ? st : nullptr);
            relax_to_field(welded, j.field_cpu, grid, even_iters > 0 ? even_iters : 4, /*lambda=*/0.5f, &seam, fp, even_iters > 0);
            std::printf("[sdf-flow] cross-field relax: %u valence flips (+x half)\n", flips);
            std::printf("[sdf-flow] poles %u -> %u of %u verts (%u flips, %d rounds, +x half)\n",
                        ps.before, ps.after, welded.vertex_count(), ps.flips, ps.rounds);
            }
            validate_seam_loop(welded, grid.voxel, seam);  // H-B: close seam escapees before reflecting
            // Snap the +x half before it is reflected, seam column pinned and every
            // other vert kept clear of the plane, so the reflect sees the same seam.
            snap_to_source(welded, &seam, 0.02f * grid.voxel);
            reflect_across_x(welded, seam);
            weld_seam_band(welded, grid.voxel);   // H-A: weld any unflagged escapees onto x=0
        } else {
            // Faithful merge, OR the SN mirror path: the field was already made
            // symmetric (Mesh phase) so the full extracted surface is mirror-paired
            // and continuous — a plain relax keeps that symmetry (Jacobi + symmetric
            // field => mirror-paired verts move identically). No seam surgery.
            // (Flips only rewrite indices — vertex positions stay mirror-paired.)
            // Flow: swap MC's mesh for the field-aligned grid; then plain relax, flips
            // and the pole walk as usual (the walk clears the grid's dislocations).
            if (flow && !j.mirror) {
                // Plain merge: Flow starts its grid from x = 0 when the model sits across
                // it (a centre row both sides grow out from; each side then follows its own
                // shape). A model off to one side (an arm, a prop) gets no start line.
                // Dev: CHISEL_FLOW_X0=0 turns the x = 0 start off.
                static const bool x0_env = env_float("CHISEL_FLOW_X0", 1.0f) > 0.5f;
                FlowGuide g;
                bool use = false;
                const uint32_t wv = welded.vertex_count();
                if (!j.flow_lines.empty()) {
                    // Drawn lines (U tool) take over from x = 0.
                    // A hand-drawn line wobbles, and each wobble turns the rows pinned along
                    // it: smooth it first (a running mean over a few neighbours, ends kept).
                    g.plane = false;
                    for (const FlowLine& L : j.flow_lines) {
                        const int n = (int)L.pts.size(), k = 4;
                        for (int i = 0; i < n; i++) {
                            const int lo = std::max(0, i - k), hi = std::min(n - 1, i + k);
                            const int r = std::min(i - lo, hi - i);   // symmetric window: the ends stay put
                            Vec3 m(0, 0, 0);
                            for (int q = i - r; q <= i + r; q++) m += L.pts[q];
                            g.pts.push_back(m * (1.0f / (float)(2 * r + 1)));
                        }
                        g.stroke_end.push_back((uint32_t)g.pts.size());
                    }
                    g.band = 0.75f * grid.voxel;
                    use = true;
                } else if (x0_env && wv > 0) {
                    float lo = 1e30f, hi = -1e30f;
                    uint32_t neg = 0, pos = 0;
                    for (uint32_t v = 0; v < wv; v++) {
                        lo = std::min(lo, welded.pos_x[v]); hi = std::max(hi, welded.pos_x[v]);
                        if (welded.pos_x[v] < 0.0f) neg++; else pos++;
                    }
                    // Both sides carry at least a fifth of the surface.
                    use = lo < 0.0f && hi > 0.0f && neg * 5 >= wv && pos * 5 >= wv;
                    g.plane = true;
                    g.band = 0.5f * grid.voxel;
                    if (!use) std::printf("[sdf-flow] model doesn't straddle x = 0: no start line\n");
                }
                run_flow(nullptr, use ? &g : nullptr);
            }
            const bool quads_out = take_quads();
            if (quads_out) snap_to_source(welded, nullptr, 0.0f);
            CrossField flow_field;
            if (graph) build_graph_field(welded, j.field_cpu, grid, flow_field);
            else if (nudge) {
                build_cross_field(welded, j.field_cpu, grid, flow_field, rosy);
                smooth_cross_field(welded, flow_field, /*iters=*/24);
            }
            const CrossField* fp = nudge ? &flow_field : nullptr;
            if (!quads_out) {
            relax_to_field(welded, j.field_cpu, grid, /*iters=*/4, /*lambda=*/0.5f, nullptr, fp);
            const CrossField* st = rosy == 6 ? fp : nullptr;
            if (flow && g_flow_pin.size() == welded.vertex_count()) g_pin = &g_flow_pin;
            uint32_t flips = flip_valence(welded, nullptr, 3, (field_flips & 1) ? st : nullptr);
            // Not on the Surface-Nets mirror: its pairing is by position, and the
            // walk re-relaxes verts one side at a time.
            PoleStats ps;
            const bool walk = !(j.mirror && j.use_nets);
            if (walk) ps = reduce_poles(welded, j.field_cpu, grid, nullptr, walk_rounds, (field_flips & 2) ? st : nullptr);
            g_pin = nullptr;
            relax_to_field(welded, j.field_cpu, grid, (walk && even_iters > 0) ? even_iters : 4, /*lambda=*/0.5f, nullptr, fp,
                           walk && even_iters > 0);
            std::printf("[sdf-flow] cross-field relax: %u valence flips\n", flips);
            if (walk)
                std::printf("[sdf-flow] poles %u -> %u of %u verts (%u flips, %d rounds)\n",
                            ps.before, ps.after, welded.vertex_count(), ps.flips, ps.rounds);
            // Surface-Nets mirror is made symmetric by the FIELD; the source soup
            // needn't be, so a snap here would break the pairing. Faithful only.
            if (!j.mirror) snap_to_source(welded, nullptr, 0.0f);
            }
        }

        if (const uint32_t dust = drop_dust(welded, grid.voxel))
            std::printf("[sdf] dropped %u loose speck(s) with no body left\n", dust);
        std::printf("[sdf-flow] relax + poles: %.0f ms\n",
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - pole_t0).count());
        if (j.pat.pattern == (int)SdfPattern::PatchLayout) {
#if defined(CHISEL_LAYOUT_GPU_WEB)
            auto run = std::make_shared<LayoutRun>();
            run->m = std::move(welded);        // on failure it comes back untouched = the plain merge
            run->rings = j.pat.quad_rings;
            run->fast = j.pat.quad_fast;
            web_layout_start(run);             // no threads: a fiber, pumped by a timer between frames
            j.layout = run;
            j.phase = Phase::Layout;
            return done(VoxelMergeStatus::Working);
#elif defined(__EMSCRIPTEN__)
            std::string note;                  // no GPU stages in this build: refuses at once
            if (!patch_layout_remesh(welded, note, false, 0, false)) {
                if (j.pat.quads_or_nothing) return fail(note);
                j.res.note = note;
            }
#else
            auto run = std::make_shared<LayoutRun>();
            run->m = std::move(welded);        // on failure it comes back untouched = the plain merge
            run->rings = j.pat.quad_rings;
            run->fast = j.pat.quad_fast;
            bool gpu = false;
#ifdef CHISEL_LAYOUT_GPU_APP
            gpu = layout_gpu::app_context();   // here: the main thread makes windows
#endif
            std::thread([run, gpu]() {
                run->ok = patch_layout_remesh(run->m, run->note, gpu, run->rings, run->fast);
                run->done.store(true);
            }).detach();
            j.layout = run;
            j.phase = Phase::Layout;
            return done(VoxelMergeStatus::Working);
#endif
        }

        return finish_tail(welded);
    }
    case Phase::Layout: {
        // the patch layout's thread (the web: its fiber's pump): wait for it a frame at a time, the window stays live
        if (!j.layout || !recorder::job_done("sdf_layout", j.layout->done)) return done(VoxelMergeStatus::Working);
        std::shared_ptr<LayoutRun> run = std::move(j.layout);
        if (!run->ok && j.pat.quads_or_nothing) return fail(run->note.empty() ? "the quad layout failed" : run->note);
        if (!run->note.empty()) j.res.note = run->note;   // failure, or what the layout dropped
        Mesh welded = std::move(run->m);
        return finish_tail(welded);
    }

    case Phase::Done:   return done(VoxelMergeStatus::Done);
    case Phase::Failed: return done(VoxelMergeStatus::Failed);
    }
    return done(VoxelMergeStatus::Working);  // unreachable
}

int voxel_merge_max_resolution() {
#ifdef __EMSCRIPTEN__
    // 32-bit heap: the CPU side holds about 3 grids at once, 1.6 GB at 512. The browser
    // grants 4 GB buffers, so the heap is the wall, and app_sdf_fits_web_heap refuses a
    // merge that won't fit rather than letting it abort the page. 640 (3.2 GB of grids)
    // would only fit an empty scene: not until a measured peak says the estimate holds.
    const int ceiling = 512;
#else
    // 640 / 768 (2026-11-25): each grid is (R+1)^3 floats, 1.8 GB at 768, so the
    // per-buffer limit below still decides (B570 GL: 2047 MB -> R <= 811). 1024 would
    // be 4.3 GB a grid. Big models aren't redrawn during a merge, so the driver can
    // move their idle buffers aside to make room.
    const int ceiling = 768;
#endif
    const gpu::DeviceLimits dl = gpu::device_limits();
    const uint64_t budget = std::min(dl.max_buffer_size, dl.max_storage_binding_size);
    int best = 64;
    for (int r : kMergeSteps) {
        const uint64_t corners = (uint64_t)(r + 1) * (r + 1) * (r + 1);
        if (r <= ceiling && corners * sizeof(float) <= budget) best = r;
    }
    return best;
}

int voxel_merge_step_resolution(int resolution, int dir) {
    const int cap = voxel_merge_max_resolution();
    if (dir > 0) {
        for (int r : kMergeSteps) if (r > resolution && r <= cap) return r;
        return std::min(resolution, cap);
    }
    int best = resolution;
    for (int r : kMergeSteps) if (r < resolution) best = r;
    return best;
}

void voxel_merge_measure_selection(const Scene& scene, double& area, float& extent, uint64_t& tris) {
    area = 0.0; extent = 0.0f; tris = 0;
    Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
    for (uint32_t id : scene.selected_ids()) {
        const MeshEntity* e = scene.find_entity(id);
        if (!e || !e->alive || e->cut) continue;
        Mesh own;
        const Mesh& m = sculpt_of(*e, own);
        const uint32_t nt = m.tri_count();
        tris += nt;
        for (uint32_t t = 0; t < nt; t++) {
            const Vec3 a = m.get_pos(m.indices[t*3]), b = m.get_pos(m.indices[t*3+1]), c = m.get_pos(m.indices[t*3+2]);
            area += 0.5 * (b - a).cross(c - a).length();
        }
        for (uint32_t v = 0; v < m.vertex_count(); v++) {
            lo.x = std::min(lo.x, m.pos_x[v]); hi.x = std::max(hi.x, m.pos_x[v]);
            lo.y = std::min(lo.y, m.pos_y[v]); hi.y = std::max(hi.y, m.pos_y[v]);
            lo.z = std::min(lo.z, m.pos_z[v]); hi.z = std::max(hi.z, m.pos_z[v]);
        }
    }
    if (tris) extent = std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z));
}

void voxel_merge_cutters(const Scene& scene, bool unselected, std::vector<uint32_t>& out) {
    out.clear();
    auto box = [](const MeshEntity& e, Vec3& lo, Vec3& hi) {
        Vec3 l, h;
        entity_box(e, l, h);
        lo = {std::min(lo.x, l.x), std::min(lo.y, l.y), std::min(lo.z, l.z)};
        hi = {std::max(hi.x, h.x), std::max(hi.y, h.y), std::max(hi.z, h.z)};
    };
    auto selected = [&](uint32_t id) {
        for (uint32_t sid : scene.selected_ids()) if (sid == id) return true;
        return false;
    };
    Vec3 slo(1e30f, 1e30f, 1e30f), shi(-1e30f, -1e30f, -1e30f);
    for (uint32_t id : scene.selected_ids())
        if (const MeshEntity* e = scene.find_entity(id); e && e->alive && !e->cut) box(*e, slo, shi);
    if (!(slo.x <= shi.x)) return;
    // A mesh wholly outside the selection's box takes nothing out of it (A - B = A). The pad
    // keeps one that stops just short, within the distance band, in, so the result can't
    // change for a mesh that nearly touches: 2% of the selection's size, ~ the grid's margin.
    const float pad = 0.02f * std::max(shi.x - slo.x, std::max(shi.y - slo.y, shi.z - slo.z));
    slo = slo - Vec3(pad, pad, pad);
    shi = shi + Vec3(pad, pad, pad);
    for (const auto& up : scene.entities()) {
        if (!up || !up->alive || up->preview) continue;
        if (up->cut ? !up->visible : !unselected || selected(up->id)) continue;   // a hidden Cut part rests
        if (entity_verts(*up) == 0) continue;
        Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
        box(*up, lo, hi);
        if (lo.x > shi.x || hi.x < slo.x || lo.y > shi.y || hi.y < slo.y || lo.z > shi.z || hi.z < slo.z)
            continue;
        out.push_back(up->id);
    }
}

uint64_t voxel_merge_estimate_tris(double area, float extent, int resolution) {
    if (!(extent > 0.0f)) return 0;
    const double voxel = extent / (double)(resolution - 2 * GRID_PAD);
    return (uint64_t)(2.8 * area / (voxel * voxel));   // measured 2.5-3.05 tris per voxel face on real models
}

int voxel_merge_resolution_for(double area, float extent, double tris) {
    if (!(extent > 0.0f) || !(area > 0.0) || !(tris > 0.0)) return 64;
    const double cells = extent * std::sqrt(tris / (2.8 * area));   // voxel_merge_estimate_tris, solved for the voxel
    return (int)std::lround(std::min(cells, 1e6)) + 2 * GRID_PAD;
}

float voxel_merge_estimate_seconds(int resolution) {
    const uint64_t corners = (uint64_t)(resolution + 1) * (resolution + 1) * (resolution + 1);
    return (float)(g_merge_ms_per_corner * (double)corners / 1000.0);
}

bool voxel_merge_waiting(const VoxelMergeJob& j) {
#ifdef CHISEL_LAYOUT_GPU_WEB
    // The web keeps drawing: Firefox hands back GPU readbacks on its frame tick, so with the frame idle
    // the orc's layout took 19.8 s, drawing 8.5 s (Chromium 6.6 s either way; 2026-12-04, W3).
    (void)j; return false;
#endif
    return j.phase == VoxelMergeJob::Phase::Layout && j.layout && !recorder::job_done("sdf_layout", j.layout->done);
}

float voxel_merge_progress(const VoxelMergeJob& j) {
    switch (j.phase) {
        case VoxelMergeJob::Phase::Splat:  return 0.02f;
        case VoxelMergeJob::Phase::Expand: return j.work_count
                                               ? 0.02f + 0.08f * (float)((double)j.work_done / (double)j.work_count)
                                               : 0.10f;
        case VoxelMergeJob::Phase::Sign:   return j.corner_count
                                               ? 0.10f + 0.70f * ((float)j.sign_off / (float)j.corner_count)
                                               : 0.10f;
        case VoxelMergeJob::Phase::Mesh:   return 0.80f;
        case VoxelMergeJob::Phase::MeshCount:
        case VoxelMergeJob::Phase::MeshWrite: {
            const float f = j.cell_count ? (float)j.cell_off / (float)j.cell_count : 1.0f;
            return j.phase == VoxelMergeJob::Phase::MeshCount ? 0.80f + 0.05f * f : 0.85f + 0.10f * f;
        }
        case VoxelMergeJob::Phase::Finish: return 0.95f;
        case VoxelMergeJob::Phase::Layout: return 0.97f;
        case VoxelMergeJob::Phase::Done:   return 1.0f;
        case VoxelMergeJob::Phase::Failed: return 1.0f;
    }
    return 0.0f;
}

void voxel_merge_destroy(VoxelMergeJob* job) { delete job; }

// Synchronous convenience: drive the tick job to completion in one (blocking) call.
VoxelMergeResult voxel_merge_selected(Scene& scene, ComputeState& cs,
                                      int resolution, bool mirror, bool surface_nets,
                                      bool subtract) {
    VoxelMergeJob* job = voxel_merge_begin(scene, cs, resolution, mirror, surface_nets, subtract, true);
    VoxelMergeResult out;
    while (voxel_merge_tick(scene, cs, *job, out) == VoxelMergeStatus::Working) {}
    voxel_merge_destroy(job);
    return out;
}

// ---- Pattern block tables -----------------------------------------------------
// The dialog's rows (sdf.h). Append new entries at the end of a row: the settings
// file stores the index.
namespace {
const SdfChoice kModeItems[] = {
    { "Marching Cubes", "The robust default" },
    { "Surface Nets",   "Smoother, more even surface" },
};
const SdfChoice kPatternItems[] = {
    { "(Tris) Curvature Nudge", "Triangle rows lean along the shape's bends" },
    { "Plain",           "Even triangles, no pull from the shape's bends" },
    { "Curvature, 6-way", "Triangle rows follow the shape's bends in 60-degree steps, the way triangles tile; the clean-up flips edges to match" },
    { "Graph paper",      "Triangle rows run along the world's X, Y and Z, like a grid laid over the model" },
    { "Flow",             "Lays a fresh triangle grid whose rows flow round the shape as one: far fewer poles and kinks. A little slower" },
    { "Quad flow",        "Like Flow, on a square grid: each square is two triangles sharing a diagonal" },
    { "(Quads) Patch Layout", "Quads laid patch by patch along the shape's curvature: few poles, only at the patch corners, mirrored when the model is. Takes a while on big models (Quality: Fast trims that). A model it can't lay yet gets the plain merge" },
};
const SdfChoice kPolesItems[] = {
    { "Walk & cancel", "Needless poles wander until pairs meet and cancel out" },
};
const SdfRow kModeRow    = { "Mode",    kModeItems,    2, 0 };
// The dialog offers two: Curvature Nudge (tris) and Patch Layout (quads). Plain,
// 6-way and Graph paper measured no better than Curvature Nudge; Flow and Quad flow are parked
// (special projects). All stay reachable with CHISEL_MERGE_PATTERN=1..5, and
// kSpecialProjects (input.h) shows them again.
bool pattern_shown(int k) { return kSpecialProjects || k == (int)SdfPattern::CurvatureNudge || k == (int)SdfPattern::PatchLayout; }
const SdfRow kPatternRow = { "Pattern", kPatternItems, 7, (int)SdfPattern::CurvatureNudge, 7, pattern_shown };
const SdfRow kPolesRow   = { "Poles",   kPolesItems,   1, (int)SdfPoles::WalkCancel };
}  // namespace
const SdfRow& sdf_mode_row()    { return kModeRow; }
const SdfRow& sdf_pattern_row() { return kPatternRow; }
const SdfRow& sdf_poles_row()   { return kPolesRow; }

namespace {
// The knob sets behind the panel's Preset row (append only: CHISEL_QUAD_PRESET takes the
// index). Recipes measured on the smiley at R128 (patch-layout-handoff.md "Best recipes").
// Lines and Pole spots are not part of a preset.
const QuadFlowPreset kQuadFlowPresetInfo[] = {
    { "Default",    "The plain Quad flow: clean-up 60, corners >= 6 deg, pole price on, no snap or springs" },
    { "Clean",      "Even quads, poles spread out (orc: 237 poles): surface-snapped splits, 200 spring rounds on two levels, symmetric solve, soft lines" },
    { "Few poles",  "Smiley's fewest poles (96): wider start grid, snapped splits, springs, wider corners; not symmetric" },
    { "Crease sym", "Lines hard only on sharp creases (55 deg), symmetric solve, long clean-up (150), price off" },
    { "Crests",     "Clean, plus extra squares where the grid bridges a crest (tooth tips, lip corners): rounder crests, more poles (orc: 317 vs 237)" },
};
constexpr int kQuadFlowPresetCount = (int)(sizeof kQuadFlowPresetInfo / sizeof kQuadFlowPresetInfo[0]);

void apply_knobs(QuadFlowDev& q, int which) {
    // Every knob a preset owns gets set here, so presets don't leak into each other.
    q.soft = 0; q.soft_r0 = 0.35f; q.crease_deg = 55.0f;
    q.spot_r = 2.5f; q.spot_lv = 99; q.spot_phase = false;
    q.clean = 60; q.tri_de = 2; q.min_turn = 0.1f; q.place_k = 1.0f; q.place_r0 = 0.35f;
    q.pairs = false; q.sym = false; q.subdiv = 2; q.split_snap = false; q.spring = 0; q.mid_relax = false; q.refine_sag = 0.0f;
    switch (which) {
    case 4:  // Crests = Clean + crest refinement (falls through)
        q.refine_sag = 0.35f;
        [[fallthrough]];
    case 1:  // Clean
        q.tri_de = 3; q.place_k = 0.0f; q.split_snap = true; q.spring = 200; q.soft = 1; q.sym = true;
        q.mid_relax = true;   // spring 200 + mid relax, not 80: orc crests (2026-12-01)
        break;
    case 2:  // Few poles
        q.tri_de = 3; q.min_turn = 0.17f; q.place_k = 0.0f; q.subdiv = 3;
        q.split_snap = true; q.spring = 80; q.soft = 1;
        break;
    case 3:  // Crease sym
        q.soft = 3; q.sym = true; q.clean = 150; q.min_turn = 0.05f; q.place_k = 0.0f;
        break;
    default: break;
    }
    q.preset = which;
}

bool same_knobs(const QuadFlowDev& a, const QuadFlowDev& b) {
    return a.soft == b.soft && a.soft_r0 == b.soft_r0 && a.crease_deg == b.crease_deg &&
           a.spot_r == b.spot_r && a.spot_lv == b.spot_lv && a.spot_phase == b.spot_phase &&
           a.clean == b.clean && a.tri_de == b.tri_de && a.min_turn == b.min_turn &&
           a.place_k == b.place_k && a.place_r0 == b.place_r0 && a.pairs == b.pairs &&
           a.sym == b.sym && a.subdiv == b.subdiv && a.split_snap == b.split_snap && a.spring == b.spring &&
           a.mid_relax == b.mid_relax && a.refine_sag == b.refine_sag;
}
}  // namespace

int quad_flow_preset_count() { return kQuadFlowPresetCount; }
const QuadFlowPreset& quad_flow_preset_info(int which) {
    return kQuadFlowPresetInfo[std::clamp(which, 0, kQuadFlowPresetCount - 1)];
}

QuadFlowDev& quad_flow_dev() {
    static QuadFlowDev d = [] {
        QuadFlowDev q;
        auto split = [](const char* v, std::vector<std::string>& out) {
            if (!v) return;
            std::string cur;
            for (const char* c = v; ; c++) {
                if (*c == ':' || *c == 0) { if (!cur.empty()) out.push_back(cur); cur.clear(); if (!*c) break; }
                else cur += *c;
            }
        };
        split(std::getenv("CHISEL_FLOW_LINES"), q.line_files);
        split(std::getenv("CHISEL_QUAD_POLE_SPOTS"), q.spot_files);
        q.lines = q.line_files.empty() ? 0 : 1;
        q.spots = q.spot_files.empty() ? 0 : 1;
        // A preset first, then any single-knob hook on top of it (old recipes still work).
        // Crests unless told otherwise (2026-12-01: the dev panel that picked one is gone).
        apply_knobs(q, std::clamp((int)env_float("CHISEL_QUAD_PRESET", 4.0f), 0, kQuadFlowPresetCount - 1));
        q.soft = (int)env_float("CHISEL_FLOW_SOFT", (float)q.soft);
        q.soft_r0 = env_float("CHISEL_FLOW_SOFT_R0", q.soft_r0);
        q.crease_deg = env_float("CHISEL_FLOW_CREASE_DEG", q.crease_deg);
        q.spot_r = env_float("CHISEL_QUAD_SPOT_R", q.spot_r);
        q.spot_lv = (int)env_float("CHISEL_QUAD_SPOT_LV", (float)q.spot_lv);
        q.spot_phase = env_float("CHISEL_QUAD_SPOT_PHASE", q.spot_phase ? 1.0f : 0.0f) > 0.0f;
        q.clean = (int)env_float("CHISEL_QUAD_CLEAN", (float)q.clean);
        q.tri_de = (int)env_float("CHISEL_QUAD_TRI_DE", (float)q.tri_de);
        q.min_turn = env_float("CHISEL_QUAD_MIN_TURN", q.min_turn);
        q.place_k = env_float("CHISEL_QUAD_PLACE", q.place_k);
        q.place_r0 = env_float("CHISEL_QUAD_PLACE_R0", q.place_r0);
        q.pairs = env_float("CHISEL_QUAD_PAIRS", q.pairs ? 1.0f : 0.0f) > 0.0f;
        q.sym = env_float("CHISEL_FLOW_SYM", q.sym ? 1.0f : 0.0f) > 0.0f;
        q.subdiv = (int)env_float("CHISEL_FLOW_SUBDIV", (float)q.subdiv);
        q.split_snap = env_float("CHISEL_FLOW_SPLIT_SNAP", q.split_snap ? 1.0f : 0.0f) > 0.0f;
        q.spring = (int)env_float("CHISEL_QUAD_SPRING", (float)q.spring);
        q.mid_relax = env_float("CHISEL_QUAD_MID_RELAX", q.mid_relax ? 1.0f : 0.0f) > 0.0f;
        q.refine_sag = env_float("CHISEL_QUAD_REFINE_SAG", q.refine_sag);
        // Hooks that moved the knobs off the preset: show no preset as picked.
        QuadFlowDev ref; apply_knobs(ref, q.preset);
        if (!same_knobs(q, ref)) q.preset = -1;
        return q;
    }();
    return d;
}
void quad_flow_preset(int which) {
    if (which < 0 || which >= kQuadFlowPresetCount) return;
    apply_knobs(quad_flow_dev(), which);
}

// "Levels after" with Flow: the coarse grid the merge stashed, handed over once.
bool sdf_take_flow_base(std::vector<float>& pos, std::vector<uint32_t>& idx, int& levels, float& edge) {
    if (g_flow_base.idx.empty()) return false;
    pos.swap(g_flow_base.pos); idx.swap(g_flow_base.idx);
    levels = g_flow_base.levels; edge = g_flow_base.edge;
    g_flow_base = FlowBaseStash{};
    return true;
}
