#include "mesh.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <algorithm>
#include <unordered_map>
#include <cassert>

// Nelson Max's normal weight for one triangle corner: 1/(|a|^2 * |b|^2), where a
// and b are the two edges leaving that corner. Replaces plain area weighting (the
// raw cross product), which is systematically wrong on ANISOTROPIC tessellations —
// long thin triangles pull a vertex normal toward whichever neighbour happens to be
// biggest. A UV sphere is exactly that away from the equator, where the segments
// converge, and the resulting error varied with latitude (2.79 deg at the poles vs
// 1.91 at the equator) which reads to the eye as an ellipsoid rather than a sphere.
// This weighting is exact for vertices lying on a sphere and measured 0.02 deg on
// both the UV sphere and the icosphere. See CHANGES.md 2026-08-25.
//
// Returns 0 for a degenerate corner so a sliver contributes nothing instead of an
// inf: the <= 0 test also catches the product underflowing to zero in float32.
static inline float max_corner_weight(const Vec3& a, const Vec3& b) {
    float la = a.x*a.x + a.y*a.y + a.z*a.z;
    float lb = b.x*b.x + b.y*b.y + b.z*b.z;
    float denom = la * lb;
    return (denom > 0.0f) ? 1.0f / denom : 0.0f;
}

// Sliver guard. Max weighting scales a face's say by ~1/(edge length)^2, so on bad
// geometry (a fold where verts crossed over, crushing triangles) one tiny, wrong-facing
// sliver can outvote the whole ring and flip the vertex's shading — area weighting
// gave that sliver almost no say, which is why pre-v0.2.10 builds hid it. Each vertex
// sums both; where they agree (clean meshes, the UV sphere included, differ by a few
// degrees) Max wins outright, and as they diverge past 15 deg the result blends to the
// area normal, fully by 35 deg. A size floor on edges can't do this: any floor that
// leaves the UV sphere's legit pole edges alone still lets a crushed sliver carry ~25x
// a normal face. MUST match the WGSL/GLSL compute_normals twins.
// Degenerate means truly zero in f32 (1e-30), never "small": the sums carry length^2
// units, so a fixed 1e-8 zeroed the normal of every fan finer than ~1e-4 — the valence-4
// verts of the startup ball at L8, crease-pinched slivers — which then drew black and gave
// brushes no direction (2026-11-23). With no area direction, the Max normal stands alone.
static inline Vec3 unit_or_zero(const Vec3& v) {   // Vec3::normalized's 1e-8 is too coarse here
    const float l = v.length();
    return l > 1e-30f ? Vec3{v.x / l, v.y / l, v.z / l} : Vec3{0.0f, 0.0f, 0.0f};
}
static inline Vec3 guard_normal(const Vec3& max_sum, const Vec3& area_sum) {
    Vec3 na = unit_or_zero(area_sum);
    Vec3 nm = unit_or_zero(max_sum);
    if (nm.dot(nm) == 0.0f) return na;
    if (na.dot(na) == 0.0f) return nm;
    const float kFull = 0.96592583f;   // cos 15 deg: pure Max at or above
    const float kNone = 0.81915204f;   // cos 35 deg: pure area at or below
    float t = (nm.dot(na) - kNone) / (kFull - kNone);
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    t = t * t * (3.0f - 2.0f * t);     // smoothstep: no visible seam where it kicks in
    return unit_or_zero(na * (1.0f - t) + nm * t);
}
// Per-vertex area-weighted sums for the guard, indexed v*3. Static like the partial
// path's flag arrays: grows once, then no heap churn per stroke.
static std::vector<float> g_area_sum;

void Mesh::map_normals_now(std::vector<float>& out) const {
    const uint32_t nv = vertex_count(), nt = tri_count();
    out.assign((size_t)nv * 3, 0.0f);
    for (uint32_t t = 0; t < nt; t++) {
        const uint32_t a = indices[3 * t], b = indices[3 * t + 1], c = indices[3 * t + 2];
        const Vec3 pa = get_pos(a);
        const Vec3 n = (get_pos(b) - pa).cross(get_pos(c) - pa);   // area-weighted, as the sculpt shades
        for (uint32_t v : {a, b, c}) { out[3 * v] += n.x; out[3 * v + 1] += n.y; out[3 * v + 2] += n.z; }
    }
    for (uint32_t v = 0; v < nv; v++) {
        float* n = &out[3 * v];
        const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (l > 1e-20f) { n[0] /= l; n[1] /= l; n[2] /= l; }
    }
    if (map_pos.size() != (size_t)nv * 3 || map_norm.size() != (size_t)nv * 3) return;
    for (uint32_t v = 0; v < nv; v++) {
        if (pos_x[v] != map_pos[3 * v] || pos_y[v] != map_pos[3 * v + 1] || pos_z[v] != map_pos[3 * v + 2]) continue;
        for (int c = 0; c < 3; c++) out[3 * v + c] = map_norm[3 * v + c];
    }
}

void Mesh::set_map_normals(std::vector<float>&& n) {
    const uint32_t nv = vertex_count();
    map_norm = std::move(n);
    map_pos.resize((size_t)nv * 3);
    for (uint32_t v = 0; v < nv; v++) {
        map_pos[3 * v] = pos_x[v]; map_pos[3 * v + 1] = pos_y[v]; map_pos[3 * v + 2] = pos_z[v];
    }
    recompute_normals();
}

void Mesh::recompute_normals() {
    uint32_t vc = vertex_count();
    uint32_t tc = tri_count();

    // Zero normals
    std::memset(norm_x.data(), 0, vc * sizeof(float));
    std::memset(norm_y.data(), 0, vc * sizeof(float));
    std::memset(norm_z.data(), 0, vc * sizeof(float));
    if (g_area_sum.size() < (size_t)vc * 3) g_area_sum.resize((size_t)vc * 3);
    std::memset(g_area_sum.data(), 0, (size_t)vc * 3 * sizeof(float));
    float* as = g_area_sum.data();

    // Accumulate face normals, Max-weighted per corner (plus the plain area sum the
    // sliver guard compares against). cross(next-k, prev-k) is the
    // SAME vector at all three corners (standard triangle identity), so one face
    // normal serves the whole triangle and only the weight differs.
    for (uint32_t t = 0; t < tc; t++) {
        uint32_t i0 = indices[t*3+0];
        uint32_t i1 = indices[t*3+1];
        uint32_t i2 = indices[t*3+2];

        Vec3 v0 = get_pos(i0);
        Vec3 v1 = get_pos(i1);
        Vec3 v2 = get_pos(i2);

        Vec3 e1 = v1 - v0;
        Vec3 e2 = v2 - v0;
        Vec3 fn = e1.cross(e2);

        float w0 = max_corner_weight(e1,      e2);
        float w1 = max_corner_weight(v2 - v1, v0 - v1);
        float w2 = max_corner_weight(v0 - v2, v1 - v2);

        norm_x[i0] += fn.x*w0; norm_y[i0] += fn.y*w0; norm_z[i0] += fn.z*w0;
        norm_x[i1] += fn.x*w1; norm_y[i1] += fn.y*w1; norm_z[i1] += fn.z*w1;
        norm_x[i2] += fn.x*w2; norm_y[i2] += fn.y*w2; norm_z[i2] += fn.z*w2;
        as[i0*3] += fn.x; as[i0*3+1] += fn.y; as[i0*3+2] += fn.z;
        as[i1*3] += fn.x; as[i1*3+1] += fn.y; as[i1*3+2] += fn.z;
        as[i2*3] += fn.x; as[i2*3+1] += fn.y; as[i2*3+2] += fn.z;
    }

    // Normalize, through the sliver guard
    for (uint32_t i = 0; i < vc; i++) {
        Vec3 n = guard_normal({norm_x[i], norm_y[i], norm_z[i]},
                              {as[i*3], as[i*3+1], as[i*3+2]});
        norm_x[i] = n.x;
        norm_y[i] = n.y;
        norm_z[i] = n.z;
    }

    if (map_pos.size() == (size_t)vc * 3 && map_norm.size() == (size_t)vc * 3) {
        for (uint32_t i = 0; i < vc; i++) {
            if (pos_x[i] != map_pos[i*3] || pos_y[i] != map_pos[i*3+1] || pos_z[i] != map_pos[i*3+2]) continue;
            norm_x[i] = map_norm[i*3]; norm_y[i] = map_norm[i*3+1]; norm_z[i] = map_norm[i*3+2];
        }
    }
}

void Mesh::compute_bounding_sphere(Vec3& center, float& radius) const {
    uint32_t vc = vertex_count();
    if (vc == 0) { center = {0,0,0}; radius = 1.0f; return; }

    // Compute centroid. Non-finite points skipped: one NaN (a spare vertex slot after a level-up) made the centre
    // NaN, every distance NaN, the radius 0, and the wireframe swelled to its far-away width (2026-12-14).
    auto ok = [&](uint32_t i) { return std::isfinite(pos_x[i]) && std::isfinite(pos_y[i]) && std::isfinite(pos_z[i]); };
    float cx = 0, cy = 0, cz = 0; uint32_t n = 0;
    for (uint32_t i = 0; i < vc; i++) {
        if (!ok(i)) continue;
        cx += pos_x[i]; cy += pos_y[i]; cz += pos_z[i]; ++n;
    }
    if (n == 0) { center = {0,0,0}; radius = 1.0f; return; }
    float inv = 1.0f / n;
    center = {cx*inv, cy*inv, cz*inv};

    // Find max distance from center
    radius = 0;
    for (uint32_t i = 0; i < vc; i++) {
        if (!ok(i)) continue;
        Vec3 d = get_pos(i) - center;
        float dist = d.length();
        if (dist > radius) radius = dist;
    }
}

void build_mirror_spatial(const Mesh& m, std::vector<uint32_t>& out,
                          float* out_mean_edge) {
    uint32_t vc = m.vertex_count();
    out.resize(vc);
    for (uint32_t i = 0; i < vc; i++) out[i] = i;

    // Adaptive tolerance from mean edge length
    float edge_sum = 0.0f;
    uint32_t edge_count = 0;
    uint32_t tc = m.tri_count();
    for (uint32_t t = 0; t < tc; t++) {
        uint32_t i0 = m.indices[t*3+0], i1 = m.indices[t*3+1], i2 = m.indices[t*3+2];
        float dx, dy, dz;
        dx = m.pos_x[i1]-m.pos_x[i0]; dy = m.pos_y[i1]-m.pos_y[i0]; dz = m.pos_z[i1]-m.pos_z[i0];
        edge_sum += std::sqrt(dx*dx+dy*dy+dz*dz);
        dx = m.pos_x[i2]-m.pos_x[i1]; dy = m.pos_y[i2]-m.pos_y[i1]; dz = m.pos_z[i2]-m.pos_z[i1];
        edge_sum += std::sqrt(dx*dx+dy*dy+dz*dz);
        dx = m.pos_x[i0]-m.pos_x[i2]; dy = m.pos_y[i0]-m.pos_y[i2]; dz = m.pos_z[i0]-m.pos_z[i2];
        edge_sum += std::sqrt(dx*dx+dy*dy+dz*dz);
        edge_count += 3;
    }
    float mean_edge = (edge_count > 0) ? edge_sum / (float)edge_count : 1e-3f;
    if (out_mean_edge) *out_mean_edge = mean_edge;
    float tol = mean_edge * 0.5f;
    float tol_sq = tol * tol;
    float seam_tol = std::max(1e-5f, mean_edge * 0.01f);

    // Split vertices into +x, -x, and seam buckets
    std::vector<uint32_t> pos_side, neg_side;
    pos_side.reserve(vc / 2);
    neg_side.reserve(vc / 2);
    for (uint32_t i = 0; i < vc; i++) {
        if (std::fabs(m.pos_x[i]) < seam_tol) { out[i] = i; continue; }
        if (m.pos_x[i] > 0.0f) pos_side.push_back(i);
        else neg_side.push_back(i);
    }

    // Spatial grid for fast nearest-neighbor search. Grid cell size = 2*tol
    // covers search radius with some overlap. Vertices binned by (y, z) since
    // we're matching symmetrically across x.
    float grid_size = 2.0f * tol;
    if (grid_size < 1e-6f) grid_size = 1e-3f;
    float inv_grid = 1.0f / grid_size;

    // Build grid for neg_side
    std::unordered_map<uint64_t, std::vector<uint32_t>> neg_grid;
    auto grid_key = [](int gy, int gz) -> uint64_t {
        return ((uint64_t)(uint32_t)gy << 32) | (uint32_t)gz;
    };
    for (uint32_t ni = 0; ni < neg_side.size(); ni++) {
        uint32_t j = neg_side[ni];
        int gy = (int)std::floor(m.pos_y[j] * inv_grid);
        int gz = (int)std::floor(m.pos_z[j] * inv_grid);
        neg_grid[grid_key(gy, gz)].push_back(j);
    }

    // For each +x vertex, find nearest -x match via grid
    std::vector<uint32_t> pos_best(pos_side.size());
    for (uint32_t pi = 0; pi < pos_side.size(); pi++) {
        uint32_t i = pos_side[pi];
        float mx = -m.pos_x[i], my = m.pos_y[i], mz = m.pos_z[i];
        int gy = (int)std::floor(my * inv_grid);
        int gz = (int)std::floor(mz * inv_grid);

        float best_sq = tol_sq;
        uint32_t best = i;

        // Search 3x3x3 grid neighborhood
        for (int dgy = -1; dgy <= 1; dgy++) {
            for (int dgz = -1; dgz <= 1; dgz++) {
                auto it = neg_grid.find(grid_key(gy + dgy, gz + dgz));
                if (it == neg_grid.end()) continue;
                for (uint32_t j : it->second) {
                    float dx = m.pos_x[j]-mx, dy = m.pos_y[j]-my, dz = m.pos_z[j]-mz;
                    float d2 = dx*dx + dy*dy + dz*dz;
                    if (d2 < best_sq) { best_sq = d2; best = j; }
                }
            }
        }
        pos_best[pi] = best;
    }

    // Build grid for pos_side
    std::unordered_map<uint64_t, std::vector<uint32_t>> pos_grid;
    for (uint32_t pi = 0; pi < pos_side.size(); pi++) {
        uint32_t i = pos_side[pi];
        int gy = (int)std::floor(m.pos_y[i] * inv_grid);
        int gz = (int)std::floor(m.pos_z[i] * inv_grid);
        pos_grid[grid_key(gy, gz)].push_back(i);
    }

    // For each -x vertex, find nearest +x match via grid
    std::vector<uint32_t> neg_best(neg_side.size());
    for (uint32_t ni = 0; ni < neg_side.size(); ni++) {
        uint32_t j = neg_side[ni];
        float mx = -m.pos_x[j], my = m.pos_y[j], mz = m.pos_z[j];
        int gy = (int)std::floor(my * inv_grid);
        int gz = (int)std::floor(mz * inv_grid);

        float best_sq = tol_sq;
        uint32_t best = j;

        // Search 3x3x3 grid neighborhood
        for (int dgy = -1; dgy <= 1; dgy++) {
            for (int dgz = -1; dgz <= 1; dgz++) {
                auto it = pos_grid.find(grid_key(gy + dgy, gz + dgz));
                if (it == pos_grid.end()) continue;
                for (uint32_t i : it->second) {
                    float dx = m.pos_x[i]-mx, dy = m.pos_y[i]-my, dz = m.pos_z[i]-mz;
                    float d2 = dx*dx + dy*dy + dz*dz;
                    if (d2 < best_sq) { best_sq = d2; best = i; }
                }
            }
        }
        neg_best[ni] = best;
    }

    // Only commit mutual pairs: A→B and B→A
    // Build reverse lookup: neg vertex index → its position in neg_side
    std::unordered_map<uint32_t, uint32_t> neg_idx_map;
    neg_idx_map.reserve(neg_side.size());
    for (uint32_t ni = 0; ni < neg_side.size(); ni++)
        neg_idx_map[neg_side[ni]] = ni;

    // Off-plane verts default to UNPAIRED; a committed mutual pair overwrites.
    // Seam verts (bucketed above) keep the self-map, meaning "pinned to x=0".
    for (uint32_t i : pos_side) out[i] = Mesh::MIRROR_UNPAIRED;
    for (uint32_t j : neg_side) out[j] = Mesh::MIRROR_UNPAIRED;

    for (uint32_t pi = 0; pi < pos_side.size(); pi++) {
        uint32_t i = pos_side[pi];
        uint32_t j = pos_best[pi];
        if (j == i) continue;
        auto it = neg_idx_map.find(j);
        if (it == neg_idx_map.end()) continue;
        if (neg_best[it->second] == i) {
            out[i] = j;
            out[j] = i;
        }
    }

    uint32_t paired = 0, seam = 0, unpaired = 0;
    for (uint32_t i = 0; i < vc; i++) {
        if (out[i] == Mesh::MIRROR_UNPAIRED) unpaired++;
        else if (out[i] == i) seam++;
        else paired++;
    }
    std::printf("[mirror] spatial rebuild: %u paired, %u seam, %u unpaired (tol=%.4f, edge=%.4f, "
                "+x=%zu, -x=%zu)\n",
                paired, seam, unpaired, tol, mean_edge,
                pos_side.size(), neg_side.size());
}

void Mesh::build_mirror_x_map() {
    build_mirror_spatial(*this, mirror_x_map, &mirror_mean_edge);
    mirror_topo_version = topo_version;
    invalidate_mirror_symmetry();   // a fresh map means a fresh measurement
}

bool Mesh::mirror_world_symmetric() {
    if (mirror_sym_topo == topo_version) return mirror_sym_ok;
    mirror_sym_topo = topo_version;
    mirror_sym_ok   = true;

    uint32_t vc = vertex_count();
    if (mirror_x_map.size() != vc || vc == 0) return mirror_sym_ok;

    // No mean edge recorded means no map was built by us; nothing to judge against.
    // Also covers the degenerate mesh the bounding-sphere check used to catch here.
    if (mirror_mean_edge <= 0.0f) return mirror_sym_ok;

    // A few hundred samples spread by stride is plenty: a rotation moves nearly
    // every vertex, so this is not a needle hunt. Striding rather than taking a
    // prefix matters — vertex order is spatially clustered, and the first 512
    // verts of a symmetrized pair can all be on one lobe.
    constexpr uint32_t WANT = 512;
    uint32_t stride = (vc > WANT) ? (vc / WANT) : 1u;

    // MEDIAN, not mean, and judged against the pairing's own mean edge rather than the
    // bounding radius. Both halves of that matter:
    //
    //   - The MEAN is dragged around by the tail. A handful of badly-paired verts on an
    //     otherwise-symmetric mesh should not condemn it, and — worse in practice — a
    //     mesh where MOST pairs are junk still averages down if enough of them are
    //     exact, because build_mirror_spatial leaves the hopeless ones UNPAIRED and
    //     they are skipped here entirely.
    //   - The THRESHOLD has to be tighter than the tolerance that feeds it. The pairing
    //     refuses to commit anything beyond 0.5 * mean_edge, so no residual this loop
    //     can ever observe exceeds that. The old test (1% of the bounding radius) sat
    //     ABOVE it on any mesh whose mean edge is under ~2% of its radius — i.e. every
    //     real sculpt — and was therefore arithmetically incapable of returning false.
    //     Measured p50 on mirrorduckerry.chisel: 0.313 edges, against 0.05 here.
    //
    // Stack buffer, no allocation: stride caps the sample count at 1023 (worst case is
    // vc just under 2*WANT, where stride is still 1).
    constexpr uint32_t MAXS = 1024;
    float resid[MAXS];
    uint32_t n = 0;
    for (uint32_t v = 0; v < vc && n < MAXS; v += stride) {
        uint32_t mv = mirror_x_map[v];
        if (mv >= vc) continue;            // MIRROR_UNPAIRED: nothing to compare
        if (mv == v) {                     // seam vert: must sit on the plane
            resid[n++] = std::fabs(pos_x[v]);
            continue;
        }
        float dx = pos_x[v] + pos_x[mv];   // reflected x should cancel
        float dy = pos_y[v] - pos_y[mv];
        float dz = pos_z[v] - pos_z[mv];
        resid[n++] = std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    if (n == 0) return mirror_sym_ok;      // no pairs at all — nothing to break

    std::nth_element(resid, resid + n / 2, resid + n);
    const float p50 = resid[n / 2];

    mirror_sym_ok = (p50 <= 0.05f * mirror_mean_edge);
    if (!mirror_sym_ok)
        std::printf("[mirror] not symmetric: p50 residual %.5f > %.5f (0.05 * mean_edge %.5f)\n",
                    p50, 0.05f * mirror_mean_edge, mirror_mean_edge);
    return mirror_sym_ok;
}

void Mesh::build_adjacency() {
    topo_version++;   // adjacency is rebuilt exactly when topology changes
    uint32_t vc = vertex_count();
    uint32_t tc = tri_count();

    // Count triangles per vertex
    vert_tri_offset.assign(vc + 1, 0);
    for (uint32_t t = 0; t < tc; t++) {
        vert_tri_offset[indices[t*3+0] + 1]++;
        vert_tri_offset[indices[t*3+1] + 1]++;
        vert_tri_offset[indices[t*3+2] + 1]++;
    }

    // Prefix sum to get offsets
    for (uint32_t i = 1; i <= vc; i++) {
        vert_tri_offset[i] += vert_tri_offset[i-1];
    }

    // Fill adjacency list
    vert_tri_list.resize(vert_tri_offset[vc]);
    std::vector<uint32_t> cursor(vc, 0);
    for (uint32_t t = 0; t < tc; t++) {
        for (int k = 0; k < 3; k++) {
            uint32_t v = indices[t*3+k];
            vert_tri_list[vert_tri_offset[v] + cursor[v]] = t;
            cursor[v]++;
        }
    }
}

void Mesh::expand_dirty_to_affected(const std::vector<uint32_t>& dirty_verts,
                                     std::vector<uint32_t>& affected_out) {
    if (vert_tri_offset.empty()) return;

    uint32_t vc = vertex_count();
    uint32_t tc = tri_count();

    static std::vector<bool> tri_flag;
    static std::vector<bool> vert_flag;
    static std::vector<uint32_t> affected_tri_list;

    if (tri_flag.size() < tc) tri_flag.resize(tc, false);
    if (vert_flag.size() < vc) vert_flag.resize(vc, false);
    affected_tri_list.clear();
    affected_out.clear();

    for (uint32_t v : dirty_verts) {
        if (v >= vc) {
            std::printf("[CRASH-GUARD] expand_dirty v=%u >= vc=%u\n", v, vc);
            continue;
        }
        uint32_t start = vert_tri_offset[v];
        uint32_t end = vert_tri_offset[v + 1];
        for (uint32_t j = start; j < end; j++) {
            uint32_t t = vert_tri_list[j];
            if (!tri_flag[t]) {
                tri_flag[t] = true;
                affected_tri_list.push_back(t);
            }
        }
    }

    for (uint32_t t : affected_tri_list) {
        uint32_t i0 = indices[t*3+0];
        uint32_t i1 = indices[t*3+1];
        uint32_t i2 = indices[t*3+2];
        if (!vert_flag[i0]) { vert_flag[i0] = true; affected_out.push_back(i0); }
        if (!vert_flag[i1]) { vert_flag[i1] = true; affected_out.push_back(i1); }
        if (!vert_flag[i2]) { vert_flag[i2] = true; affected_out.push_back(i2); }
    }

    for (uint32_t t : affected_tri_list) tri_flag[t] = false;
    for (uint32_t v : affected_out) vert_flag[v] = false;
}

bool Mesh::splice_adjacency(const std::vector<uint32_t>& slots, const std::vector<uint32_t>& old_idx,
                            uint32_t vc0, uint32_t tc0, AdjacencySplice& out) {
    out = AdjacencySplice{};
    const uint32_t vc1 = vertex_count(), tc1 = tri_count();
    if (vert_tri_offset.size() != (size_t)vc0 + 1 || vert_tri_list.size() != (size_t)tc0 * 3
        || old_idx.size() != slots.size() * 3 || slots.empty()
        || !std::is_sorted(slots.begin(), slots.end())) return false;

    // Who changed: every corner a rewritten slot had or has now, and every new vertex.
    // Marks sized to the mesh, kept between calls and cleared by the ids they were set for:
    // no sorting of what the slots already give in order.
    static std::vector<uint32_t> row;      // vertex -> its place in `ids` + 1
    static std::vector<uint8_t> rewritten; // triangle -> in `slots`
    if (row.size() < std::max(vc0, vc1)) row.resize(std::max(vc0, vc1), 0u);
    if (rewritten.size() < std::max(tc0, tc1)) rewritten.resize(std::max(tc0, tc1), 0);
    std::vector<uint32_t> ids;
    ids.reserve(slots.size() * 2);
    auto change = [&](uint32_t v) { if (!row[v]) { row[v] = 1; ids.push_back(v); } };
    for (size_t r = 0; r < slots.size(); r++)
        for (int k = 0; k < 3; k++) {
            if (slots[r] < tc0) change(old_idx[3 * r + k]);
            if (slots[r] < tc1) change(indices[3 * (size_t)slots[r] + k]);
        }
    for (uint32_t v = vc0; v < vc1; v++) change(v);
    std::sort(ids.begin(), ids.end());
    size_t n = ids.size();
    while (n && ids[n - 1] >= vc1) n--;   // vertices the edit drops
    if (n == 0 || n > vc1 / 4) {
        for (uint32_t v : ids) row[v] = 0;
        return false;
    }
    for (uint32_t t : slots) rewritten[t] = 1;
    // Its new triangles, one bucket per changed vertex. Slots come ascending, so each does.
    for (size_t i = 0; i < n; i++) row[ids[i]] = (uint32_t)i + 1;
    std::vector<uint32_t> first(n + 1, 0u), added;
    for (uint32_t t : slots) if (t < tc1)
        for (int k = 0; k < 3; k++) first[row[indices[3 * (size_t)t + k]]]++;
    for (size_t i = 0; i < n; i++) first[i + 1] += first[i];
    added.resize(first[n]);
    {
        std::vector<uint32_t> at(first.begin(), first.end() - 1);
        for (uint32_t t : slots) if (t < tc1)
            for (int k = 0; k < 3; k++) added[at[row[indices[3 * (size_t)t + k]] - 1]++] = t;
    }

    out.vc0 = vc0; out.vc1 = vc1; out.changed = (uint32_t)n;
    std::vector<uint32_t>& e = out.edit;
    e.resize(n * 5);
    e.reserve(n * 5 + n * 7);
    // The unchanged stretches between changed vertices: where in the list, and how far they
    // slide (wraps: "less" is a big number, and adding it still lands right).
    struct Stretch { uint32_t from, count, slide; };
    std::vector<Stretch> runs;
    runs.reserve(n + 1);
    const uint32_t* off = vert_tri_offset.data();
    const uint32_t old_total = off[vc0], old_end = off[std::min(vc0, vc1)];
    uint32_t slide = 0, kept_from = 0;
    for (size_t i = 0; i < n; i++) {
        const uint32_t v = ids[i];
        const uint32_t s0 = v < vc0 ? off[v] : old_total, e0 = v < vc0 ? off[v + 1] : old_total;
        if (s0 > kept_from) runs.push_back({ kept_from, s0 - kept_from, slide });
        kept_from = e0;
        const uint32_t from = (uint32_t)e.size();
        // Its old triangles that weren't rewritten and its new ones, both ascending: merged,
        // they are in the order build_adjacency lists them.
        uint32_t a = first[i];
        const uint32_t a1 = first[i + 1];
        for (uint32_t j = s0; j < e0; j++) {
            const uint32_t t = vert_tri_list[j];
            if (rewritten[t]) continue;
            while (a < a1 && added[a] < t) e.push_back(added[a++]);
            e.push_back(t);
        }
        while (a < a1) e.push_back(added[a++]);
        const uint32_t count = (uint32_t)e.size() - from;
        e[i * 5]     = v;
        e[i * 5 + 1] = s0 + slide;
        e[i * 5 + 2] = s0 + slide + count;
        slide = s0 + slide + count - e0;
        e[i * 5 + 3] = slide;
        e[i * 5 + 4] = from;
    }
    if (old_end > kept_from) runs.push_back({ kept_from, old_end - kept_from, slide });
    for (uint32_t v : ids) row[v] = 0;
    for (uint32_t t : slots) rewritten[t] = 0;
    const uint32_t total = old_end + slide;
    if (total != tc1 * 3) { out = AdjacencySplice{}; return false; }   // a dropped vertex still had triangles
    out.list1 = total;

    // In place: a second table would be 28 bytes a vertex, and the web heap is tight. What
    // slides down goes front to back, what slides up back to front, so each stretch lands
    // only where the one before it has already left.
    auto room = [](std::vector<uint32_t>& v, size_t need) {
        if (v.capacity() < need) v.reserve(need + need / 8);
        if (v.size() < need) v.resize(need);
    };
    room(vert_tri_list, total);
    uint32_t* list = vert_tri_list.data();
    auto move_run = [&](const Stretch& r) {
        std::memmove(list + (uint32_t)(r.from + r.slide), list + r.from, (size_t)r.count * sizeof(uint32_t));
    };
    for (const Stretch& r : runs) if ((int32_t)r.slide < 0) move_run(r);
    for (size_t i = runs.size(); i-- > 0;) if ((int32_t)runs[i].slide > 0) move_run(runs[i]);
    room(vert_tri_offset, (size_t)vc1 + 1);
    uint32_t* o = vert_tri_offset.data();
    for (size_t i = 0; i < n; i++) {
        const uint32_t* w = &e[i * 5];
        std::copy(e.begin() + w[4], e.begin() + w[4] + (w[2] - w[1]), list + w[1]);
        o[w[0]] = w[1];
        const uint32_t next = i + 1 < n ? e[i * 5 + 5] : vc1, by = w[3];
        if (by) for (uint32_t k = w[0] + 1; k < next; k++) o[k] += by;
    }
    o[vc1] = total;
    vert_tri_offset.resize((size_t)vc1 + 1);
    vert_tri_list.resize(total);
    topo_version++;
    return true;
}

void Mesh::recompute_normals_partial(const std::vector<uint32_t>& dirty_verts,
                                     std::vector<uint32_t>* affected_verts_out) {
    if (vert_tri_offset.empty()) {
        // Fallback if adjacency not built
        recompute_normals();
        return;
    }

    // Collect all triangles touching any dirty vertex, and all vertices of those triangles
    // We need to recompute normals for all vertices of affected triangles,
    // not just the dirty ones, because a face normal change affects all 3 verts

    uint32_t vc = vertex_count();
    uint32_t tc = tri_count();

    // Static flat flag arrays — persist across calls, no heap churn
    static std::vector<bool> tri_flag;
    static std::vector<bool> vert_flag;
    static std::vector<bool> recompute_tri_flag;
    static std::vector<uint32_t> affected_tri_list;
    static std::vector<uint32_t> affected_vert_list;
    static std::vector<uint32_t> recompute_tri_list;

    if (tri_flag.size() < tc) tri_flag.resize(tc, false);
    if (vert_flag.size() < vc) vert_flag.resize(vc, false);
    if (recompute_tri_flag.size() < tc) recompute_tri_flag.resize(tc, false);
    affected_tri_list.clear();
    affected_vert_list.clear();
    recompute_tri_list.clear();

    // Collect all triangles touching any dirty vertex
    for (uint32_t v : dirty_verts) {
        uint32_t start = vert_tri_offset[v];
        uint32_t end = vert_tri_offset[v + 1];
        // No triangle left on it (a dyntopo collapse): zero, as the full pass leaves it.
        if (start == end && !vert_flag[v]) { vert_flag[v] = true; affected_vert_list.push_back(v); }
        for (uint32_t j = start; j < end; j++) {
            uint32_t t = vert_tri_list[j];
            if (!tri_flag[t]) {
                tri_flag[t] = true;
                affected_tri_list.push_back(t);
            }
        }
    }

    // Collect all vertices of affected triangles
    for (uint32_t t : affected_tri_list) {
        uint32_t i0 = indices[t*3+0];
        uint32_t i1 = indices[t*3+1];
        uint32_t i2 = indices[t*3+2];
        if (!vert_flag[i0]) { vert_flag[i0] = true; affected_vert_list.push_back(i0); }
        if (!vert_flag[i1]) { vert_flag[i1] = true; affected_vert_list.push_back(i1); }
        if (!vert_flag[i2]) { vert_flag[i2] = true; affected_vert_list.push_back(i2); }
    }

    // Zero normals for affected verts
    if (g_area_sum.size() < (size_t)vc * 3) g_area_sum.resize((size_t)vc * 3);
    float* as = g_area_sum.data();
    for (uint32_t v : affected_vert_list) {
        norm_x[v] = 0.0f;
        norm_y[v] = 0.0f;
        norm_z[v] = 0.0f;
        as[v*3] = 0.0f; as[v*3+1] = 0.0f; as[v*3+2] = 0.0f;
    }

    // Collect all triangles touching affected verts (superset for boundary correctness)
    for (uint32_t v : affected_vert_list) {
        uint32_t start = vert_tri_offset[v];
        uint32_t end = vert_tri_offset[v + 1];
        for (uint32_t j = start; j < end; j++) {
            uint32_t t = vert_tri_list[j];
            if (!recompute_tri_flag[t]) {
                recompute_tri_flag[t] = true;
                recompute_tri_list.push_back(t);
            }
        }
    }

    for (uint32_t t : recompute_tri_list) {
        uint32_t i0 = indices[t*3+0];
        uint32_t i1 = indices[t*3+1];
        uint32_t i2 = indices[t*3+2];

        Vec3 v0 = get_pos(i0);
        Vec3 v1 = get_pos(i1);
        Vec3 v2 = get_pos(i2);

        Vec3 e1 = v1 - v0;
        Vec3 e2 = v2 - v0;
        Vec3 fn = e1.cross(e2);

        // Same Max weighting as the full rebuild above — these two MUST agree, or a
        // stroke's edge would shade differently from the untouched surface beside it.
        if (vert_flag[i0]) {
            float w = max_corner_weight(e1, e2);
            norm_x[i0] += fn.x*w; norm_y[i0] += fn.y*w; norm_z[i0] += fn.z*w;
            as[i0*3] += fn.x; as[i0*3+1] += fn.y; as[i0*3+2] += fn.z;
        }
        if (vert_flag[i1]) {
            float w = max_corner_weight(v2 - v1, v0 - v1);
            norm_x[i1] += fn.x*w; norm_y[i1] += fn.y*w; norm_z[i1] += fn.z*w;
            as[i1*3] += fn.x; as[i1*3+1] += fn.y; as[i1*3+2] += fn.z;
        }
        if (vert_flag[i2]) {
            float w = max_corner_weight(v0 - v2, v1 - v2);
            norm_x[i2] += fn.x*w; norm_y[i2] += fn.y*w; norm_z[i2] += fn.z*w;
            as[i2*3] += fn.x; as[i2*3+1] += fn.y; as[i2*3+2] += fn.z;
        }
    }

    // Normalize, through the sliver guard
    for (uint32_t v : affected_vert_list) {
        Vec3 n = guard_normal({norm_x[v], norm_y[v], norm_z[v]},
                              {as[v*3], as[v*3+1], as[v*3+2]});
        norm_x[v] = n.x;
        norm_y[v] = n.y;
        norm_z[v] = n.z;
    }

    // Output
    if (affected_verts_out) {
        *affected_verts_out = affected_vert_list;
    }

    // Clean up flags (only touch entries we set)
    for (uint32_t t : affected_tri_list) tri_flag[t] = false;
    for (uint32_t v : affected_vert_list) vert_flag[v] = false;
    for (uint32_t t : recompute_tri_list) recompute_tri_flag[t] = false;
}

bool Mesh::export_obj(const char* filename) const {
    FILE* f = std::fopen(filename, "w");
    if (!f) return false;

    std::fprintf(f, "# OBJ export from Chisel\n");
    std::fprintf(f, "# vertices: %u\n", vertex_count());
    std::fprintf(f, "# triangles: %u\n", tri_count());
    write_obj(f, nullptr, 0);

    std::fclose(f);
    return true;
}

bool Mesh::quad_mates(std::vector<int32_t>& mate) const {
    mate.clear();
    const uint32_t tc = tri_count();
    if (tc == 0 || quad_diag.size() != tc) return false;
    std::unordered_map<uint64_t, uint32_t> half;   // directed hidden edge a->b -> its tri
    half.reserve(tc);
    for (uint32_t t = 0; t < tc; t++) {
        const uint8_t k = quad_diag[t];
        if (k == 0xFF) continue;
        if (k > 2) return false;
        const uint32_t a = indices[t*3+k], b = indices[t*3+(k+1)%3];
        half[((uint64_t)a << 32) | b] = t;
    }
    mate.assign(tc, -1);
    size_t pairs = 0;
    for (uint32_t t = 0; t < tc; t++) {
        const uint8_t k = quad_diag[t];
        if (k == 0xFF) continue;
        const uint32_t a = indices[t*3+k], b = indices[t*3+(k+1)%3];
        // No tri flags the same edge the other way: an orphan (its mate was dropped, or
        // the tris changed under the note), drawn as a lone tri.
        auto it = half.find(((uint64_t)b << 32) | a);
        if (it == half.end() || it->second == t) continue;
        mate[t] = (int32_t)it->second;
        pairs++;
    }
    if (pairs == 0) { mate.clear(); return false; }
    return true;
}

uint32_t Mesh::write_obj(std::FILE* f, const char* object, uint32_t base) const {
    if (object) std::fprintf(f, "o %s\n", object);

    for (uint32_t i = 0; i < vertex_count(); i++) {
        std::fprintf(f, "v %f %f %f\n", pos_x[i], pos_y[i], pos_z[i]);
    }

    for (uint32_t i = 0; i < vertex_count(); i++) {
        std::fprintf(f, "vn %f %f %f\n", norm_x[i], norm_y[i], norm_z[i]);
    }

    // Quad flow meshes: each pair sharing a hidden diagonal goes out as one quad.
    std::vector<int32_t> mate;
    quad_mates(mate);
    for (uint32_t t = 0; t < tri_count(); t++) {
        if (!mate.empty() && mate[t] >= 0) {
            if ((uint32_t)mate[t] < t) continue;          // written with its mate
            const uint32_t k = quad_diag[t], u = (uint32_t)mate[t];
            const uint32_t a = indices[t*3+k], b = indices[t*3+(k+1)%3], c = indices[t*3+(k+2)%3];
            uint32_t d = a;
            for (int i = 0; i < 3; i++) { const uint32_t x = indices[u*3+i]; if (x != a && x != b) d = x; }
            // t runs a->b->c, its mate b->a->d: the quad is b, c, a, d.
            const uint32_t q[4] = { base + b + 1, base + c + 1, base + a + 1, base + d + 1 };
            std::fprintf(f, "f %u//%u %u//%u %u//%u %u//%u\n", q[0], q[0], q[1], q[1], q[2], q[2], q[3], q[3]);
            continue;
        }
        uint32_t i0 = base + indices[t*3+0];
        uint32_t i1 = base + indices[t*3+1];
        uint32_t i2 = base + indices[t*3+2];
        std::fprintf(f, "f %u//%u %u//%u %u//%u\n",
                    i0+1, i0+1,
                    i1+1, i1+1,
                    i2+1, i2+1);
    }
    return vertex_count();
}

bool Mesh::export_stl(const char* filename, float scale) const {
    FILE* f = std::fopen(filename, "wb");
    if (!f) return false;

    // 80-byte header (must NOT begin with "solid" or parsers read it as ASCII).
    char header[80];
    std::memset(header, 0, sizeof(header));
    // Z-up: slicers stand a print on Z, so a Y-up file landed on its side. Written turned
    // +90 degrees about X, file (x, y, z) = Chisel (x, -z, y), a proper rotation (winding
    // and mirror-x untouched). "Z-up" in the header tells import_stl; an old Chisel STL
    // without it was written Y-up and comes back as it was.
    std::snprintf(header, sizeof(header), "Chisel binary STL, Z-up");
    std::fwrite(header, 1, sizeof(header), f);

    uint32_t nt = tri_count();
    std::fwrite(&nt, sizeof(uint32_t), 1, f);

    const uint16_t attr = 0;
    for (uint32_t t = 0; t < nt; t++) {
        uint32_t i0 = indices[t*3+0], i1 = indices[t*3+1], i2 = indices[t*3+2];
        auto zup = [&](uint32_t i) { const Vec3 p = get_pos(i) * scale; return Vec3(p.x, -p.z, p.y); };
        Vec3 a = zup(i0);
        Vec3 b = zup(i1);
        Vec3 c = zup(i2);
        Vec3 n = (b - a).cross(c - a).normalized();   // per-tri facet normal
        float rec[12] = {
            n.x, n.y, n.z,
            a.x, a.y, a.z,
            b.x, b.y, b.z,
            c.x, c.y, c.z,
        };
        std::fwrite(rec, sizeof(float), 12, f);
        std::fwrite(&attr, sizeof(uint16_t), 1, f);
    }

    std::fclose(f);
    return true;
}

bool Mesh::export_ply(const char* filename) const {
    FILE* f = std::fopen(filename, "w");
    if (!f) return false;

    uint32_t nv = vertex_count(), nt = tri_count();
    // The colours you see: every paint layer blended (also turns an erased, transparent
    // vertex into the white it shows as, instead of writing its raw zero).
    std::vector<uint32_t> shown(nv);
    paint_composite(paint_layers, color, nv, shown.data());

    std::fprintf(f, "ply\n");
    std::fprintf(f, "format ascii 1.0\n");
    // Z-up: PLY has no agreed up axis, and the usual next app along reads it Z-up,
    // so a Y-up file landed lying on its back. Written turned +90 degrees about X:
    // file (x, y, z) = (x, -z, y), a proper rotation (winding and mirror-x untouched).
    // The comment marks it so import_ply turns our own files back; other PLYs and our
    // pre-Z-up exports carry no marker and import as before.
    std::fprintf(f, "comment Chisel PLY export, Z-up\n");
    std::fprintf(f, "element vertex %u\n", nv);
    std::fprintf(f, "property float x\n");
    std::fprintf(f, "property float y\n");
    std::fprintf(f, "property float z\n");
    std::fprintf(f, "property float nx\n");
    std::fprintf(f, "property float ny\n");
    std::fprintf(f, "property float nz\n");
    std::fprintf(f, "property uchar red\n");
    std::fprintf(f, "property uchar green\n");
    std::fprintf(f, "property uchar blue\n");
    std::fprintf(f, "element face %u\n", nt);
    std::fprintf(f, "property list uchar uint vertex_indices\n");
    std::fprintf(f, "end_header\n");

    for (uint32_t i = 0; i < nv; i++) {
        uint32_t c = shown[i];
        unsigned r = c & 0xFF, g = (c >> 8) & 0xFF, b = (c >> 16) & 0xFF;
        std::fprintf(f, "%f %f %f %f %f %f %u %u %u\n",
                     pos_x[i], -pos_z[i], pos_y[i],
                     norm_x[i], -norm_z[i], norm_y[i], r, g, b);
    }

    for (uint32_t t = 0; t < nt; t++) {
        std::fprintf(f, "3 %u %u %u\n",
                     indices[t*3+0], indices[t*3+1], indices[t*3+2]);
    }

    std::fclose(f);
    return true;
}

uint32_t MeshTexture::sample(float u, float v) const {
    const MeshTexture& t = *this;
    const float fx = u * t.w - 0.5f, fy = (1.0f - v) * t.h - 0.5f;
    const float x0f = std::floor(fx), y0f = std::floor(fy);
    const float ax = fx - x0f, ay = fy - y0f;
    auto wrap = [](long i, int n) { i %= n; return (int)(i < 0 ? i + n : i); };
    const int x0 = wrap((long)x0f, t.w), x1 = wrap((long)x0f + 1, t.w);
    const int y0 = wrap((long)y0f, t.h), y1 = wrap((long)y0f + 1, t.h);
    const uint8_t* p00 = &t.rgba[((size_t)y0 * t.w + x0) * 4], *p10 = &t.rgba[((size_t)y0 * t.w + x1) * 4];
    const uint8_t* p01 = &t.rgba[((size_t)y1 * t.w + x0) * 4], *p11 = &t.rgba[((size_t)y1 * t.w + x1) * 4];
    uint32_t out = 0;
    for (int c = 0; c < 4; c++) {
        const float top = p00[c] + (p10[c] - p00[c]) * ax, bot = p01[c] + (p11[c] - p01[c]) * ax;
        out |= (uint32_t)std::lround(top + (bot - top) * ay) << (8 * c);
    }
    return out;
}

bool Mesh::import_obj(const char* filename, Mesh& out, std::vector<ObjPart>* parts) {
    FILE* f = std::fopen(filename, "r");
    if (!f) return false;

    std::vector<float> vx, vy, vz;
    std::vector<float> nx, ny, nz;
    std::vector<uint32_t> idxs;

    // Faces are collected as polygons and triangulated after the whole file is
    // read, because the diagonal rule below needs vertex positions and a file is
    // not obliged to declare every `v` before the first `f`.
    std::vector<uint32_t> poly_v;       // flat corner list
    std::vector<uint32_t> poly_start;   // offsets into poly_v, size = faces + 1
    poly_start.push_back(0);
    std::vector<uint32_t> poly_obj;     // per face: index into obj_names
    std::vector<uint32_t> poly_vt;      // per corner, parallel to poly_v: its vt, ~0u = none
    std::vector<float> vt;              // 2 per vt line
    std::vector<std::string> obj_names(1);

    char line[512];
    while (std::fgets(line, sizeof(line), f)) {
        if (line[0] == 'o' && line[1] == ' ') {
            std::string n(line + 2);
            while (!n.empty() && (n.back() == '\n' || n.back() == '\r' || n.back() == ' ')) n.pop_back();
            obj_names.push_back(n);
        } else if (line[0] == 'v' && line[1] == ' ') {
            float x, y, z;
            if (std::sscanf(line + 2, "%f %f %f", &x, &y, &z) == 3) {
                vx.push_back(x); vy.push_back(y); vz.push_back(z);
            }
        } else if (line[0] == 'v' && line[1] == 't' && line[2] == ' ') {
            float u = 0.0f, v = 0.0f;
            std::sscanf(line + 3, "%f %f", &u, &v);
            vt.push_back(u); vt.push_back(v);
        } else if (line[0] == 'v' && line[1] == 'n' && line[2] == ' ') {
            float x, y, z;
            if (std::sscanf(line + 3, "%f %f %f", &x, &y, &z) == 3) {
                nx.push_back(x); ny.push_back(y); nz.push_back(z);
            }
        } else if (line[0] == 'f' && line[1] == ' ') {
            const char* p = line + 2;
            uint32_t face_verts[16], face_vts[16];
            int count = 0;
            while (*p && *p != '\n' && *p != '\r' && count < 16) {
                while (*p == ' ') p++;
                if (!*p || *p == '\n' || *p == '\r') break;
                int vi = 0;
                while (*p >= '0' && *p <= '9') { vi = vi * 10 + (*p - '0'); p++; }
                face_vts[count] = ~0u;
                face_verts[count++] = (uint32_t)(vi - 1);
                if (*p == '/') {
                    p++;
                    int ti = 0;
                    while (*p >= '0' && *p <= '9') { ti = ti * 10 + (*p - '0'); p++; }
                    if (ti > 0) face_vts[count - 1] = (uint32_t)(ti - 1);
                    if (*p == '/') {
                        p++;
                        while (*p >= '0' && *p <= '9') p++;
                    }
                }
            }
            if (count >= 3) {
                for (int i = 0; i < count; i++) { poly_v.push_back(face_verts[i]); poly_vt.push_back(face_vts[i]); }
                poly_start.push_back((uint32_t)poly_v.size());
                poly_obj.push_back((uint32_t)obj_names.size() - 1);
            }
        }
    }
    std::fclose(f);

    // ---- Triangulation ----
    // Quads get their diagonal chosen by a key that is INVARIANT under
    // x-mirroring, so a quad and its mirror image necessarily pick the mirrored
    // diagonal. Reflection negates x and leaves y/z alone, so (|x|, y, z) of a
    // diagonal's midpoint is unchanged by it. The old rule — fan from the
    // first-listed corner — depended on which corner the exporter happened to
    // write first, which is not a mirror-symmetric property.
    //
    // This is not cosmetic. An asymmetric diagonal is an edge whose mirror image
    // does not exist, so the subdivision midpoint sitting on it has no mirror
    // either — and build_fine_mirror used to answer that by self-mapping it,
    // which mirror_project reads as "seam" and snaps to x = 0. A stock UV
    // sphere (448 quads) lost 448 vertices to the mirror plane on the first
    // mirrored stroke after a subdivide. See CHANGES.md 2026-08-23.
    //
    // n-gons past 4 corners keep the plain fan: they are rare in practice and a
    // mirror-stable general polygon triangulation is a much bigger problem than
    // the one actually being solved here.
    const uint32_t nv_parsed = (uint32_t)vx.size();
    uint32_t n_quads = 0;
    std::vector<uint32_t> tri_obj;      // per triangle: its face's object
    for (size_t fi = 0; fi + 1 < poly_start.size(); fi++) {
        const uint32_t b = poly_start[fi], e = poly_start[fi + 1];
        const int count = (int)(e - b);
        const uint32_t* fv = &poly_v[b];

        bool in_range = true;
        for (int i = 0; i < count; i++)
            if (fv[i] >= nv_parsed) { in_range = false; break; }

        if (count == 4 && in_range) {
            const uint32_t a = fv[0], b2 = fv[1], c = fv[2], d = fv[3];
            auto key = [&](uint32_t i, uint32_t j, float& kx, float& ky, float& kz) {
                kx = std::fabs((vx[i] + vx[j]) * 0.5f);
                ky = (vy[i] + vy[j]) * 0.5f;
                kz = (vz[i] + vz[j]) * 0.5f;
            };
            float ax, ay, az, bx, by, bz;
            key(a,  c,  ax, ay, az);
            key(b2, d,  bx, by, bz);
            bool use_ac;
            if      (ax != bx) use_ac = (ax < bx);
            else if (ay != by) use_ac = (ay < by);
            else               use_ac = (az <= bz);
            if (use_ac) {
                idxs.push_back(a);  idxs.push_back(b2); idxs.push_back(c);
                idxs.push_back(a);  idxs.push_back(c);  idxs.push_back(d);
            } else {
                idxs.push_back(b2); idxs.push_back(c);  idxs.push_back(d);
                idxs.push_back(b2); idxs.push_back(d);  idxs.push_back(a);
            }
            n_quads++;
        } else {
            for (int i = 1; i + 1 < count; i++) {
                idxs.push_back(fv[0]);
                idxs.push_back(fv[i]);
                idxs.push_back(fv[i + 1]);
            }
        }
        tri_obj.resize(idxs.size() / 3, poly_obj[fi]);
    }

    if (vx.empty() || idxs.empty()) return false;

    out.pos_x = std::move(vx);
    out.pos_y = std::move(vy);
    out.pos_z = std::move(vz);
    out.indices = std::move(idxs);
    out.norm_x.clear(); out.norm_y.clear(); out.norm_z.clear();
    out.mirror_x_map.clear();
    out.vert_tri_offset.clear();
    out.vert_tri_list.clear();

    uint32_t nv = out.vertex_count();
    if (nx.size() == nv) {
        out.norm_x = std::move(nx);
        out.norm_y = std::move(ny);
        out.norm_z = std::move(nz);
    } else {
        out.norm_x.resize(nv, 0.0f);
        out.norm_y.resize(nv, 0.0f);
        out.norm_z.resize(nv, 1.0f);
        out.recompute_normals();
    }

    out.build_adjacency();

    std::printf("[import] loaded %u verts, %u tris (%u quads split on the "
                "mirror-stable diagonal) from %s\n",
                out.vertex_count(), out.tri_count(), n_quads, filename);

    // One mesh per object, each with only the vertices its triangles use (OBJ indices
    // are file-wide, so they are renumbered). Objects without faces are skipped.
    if (parts) {
        parts->clear();
        std::vector<uint32_t> tris_in(obj_names.size(), 0);
        for (uint32_t o : tri_obj) tris_in[o]++;
        uint32_t n_objs = 0;
        for (uint32_t c : tris_in) n_objs += c > 0;
        if (n_objs >= 2) {
            std::vector<uint32_t> remap(nv, UINT32_MAX);
            std::vector<uint32_t> used;     // file-wide ids this object took
            for (uint32_t o = 0; o < (uint32_t)obj_names.size(); o++) {
                if (!tris_in[o]) continue;
                parts->push_back({obj_names[o], Mesh{}});
                Mesh& m = parts->back().mesh;
                m.indices.reserve(tris_in[o] * 3);
                for (uint32_t t = 0; t < (uint32_t)tri_obj.size(); t++) {
                    if (tri_obj[t] != o) continue;
                    for (int k = 0; k < 3; k++) {
                        const uint32_t v = out.indices[t * 3 + k];
                        if (remap[v] == UINT32_MAX) {
                            remap[v] = (uint32_t)m.pos_x.size();
                            used.push_back(v);
                            m.pos_x.push_back(out.pos_x[v]);
                            m.pos_y.push_back(out.pos_y[v]);
                            m.pos_z.push_back(out.pos_z[v]);
                            m.norm_x.push_back(out.norm_x[v]);
                            m.norm_y.push_back(out.norm_y[v]);
                            m.norm_z.push_back(out.norm_z[v]);
                        }
                        m.indices.push_back(remap[v]);
                    }
                }
                // Its faces as written, renumbered the same way; UVs only if all have them.
                ObjPart& part = parts->back();
                bool all_vt = true;
                part.poly_off.push_back(0);
                for (size_t fi = 0; fi < poly_obj.size(); fi++) {
                    if (poly_obj[fi] != o) continue;
                    bool ok = true;
                    for (uint32_t c = poly_start[fi]; c < poly_start[fi + 1]; c++)
                        ok = ok && poly_v[c] < nv && remap[poly_v[c]] != UINT32_MAX;
                    if (!ok) continue;
                    for (uint32_t c = poly_start[fi]; c < poly_start[fi + 1]; c++) {
                        part.poly.push_back(remap[poly_v[c]]);
                        const uint32_t t = poly_vt[c];
                        all_vt = all_vt && t != ~0u && t * 2 + 1 < vt.size();
                        if (all_vt) { part.uv.push_back(vt[t * 2]); part.uv.push_back(vt[t * 2 + 1]); }
                    }
                    part.poly_off.push_back((uint32_t)part.poly.size());
                }
                if (!all_vt) part.uv.clear();
                // Reset only what this object touched, for the next one.
                for (uint32_t v : used) remap[v] = UINT32_MAX;
                used.clear();
                m.build_adjacency();
                std::printf("[import]   object '%s': %u verts, %u tris\n",
                            obj_names[o].c_str(), m.vertex_count(), m.tri_count());
            }
        }
    }
    return true;
}

bool Mesh::import_ply(const char* filename, Mesh& out) {
    FILE* f = std::fopen(filename, "rb");
    if (!f) return false;

    auto type_size = [](const std::string& t) -> int {
        if (t=="char"||t=="uchar"||t=="int8"||t=="uint8") return 1;
        if (t=="short"||t=="ushort"||t=="int16"||t=="uint16") return 2;
        if (t=="int"||t=="uint"||t=="int32"||t=="uint32"||t=="float"||t=="float32") return 4;
        if (t=="double"||t=="float64") return 8;
        return 0;
    };
    auto is_float_type = [](const std::string& t) {
        return t=="float"||t=="float32"||t=="double"||t=="float64";
    };

    struct Prop { std::string name; int size; bool is_float; };
    std::vector<Prop> vprops;
    uint32_t n_vert = 0, n_face = 0;
    int format = -1;                 // 0 ascii, 1 binary_le
    bool z_up = false;               // our own Z-up export (see export_ply): turn it back
    int face_count_size = 1, face_idx_size = 4;
    enum { EL_NONE, EL_VERTEX, EL_FACE } cur = EL_NONE;

    char line[512];
    if (!std::fgets(line, sizeof(line), f) || std::strncmp(line, "ply", 3) != 0) {
        std::fclose(f); return false;
    }
    while (std::fgets(line, sizeof(line), f)) {
        char a[64], b[64], c[64];
        if (std::sscanf(line, "%63s", a) != 1) continue;
        if (std::strcmp(a, "end_header") == 0) break;
        if (std::strcmp(a, "comment") == 0) {
            if (std::strstr(line, "Chisel PLY export, Z-up")) z_up = true;
        } else if (std::strcmp(a, "format") == 0) {
            std::sscanf(line, "format %63s", b);
            if      (std::strcmp(b, "ascii") == 0)                format = 0;
            else if (std::strcmp(b, "binary_little_endian") == 0) format = 1;
            // binary_big_endian intentionally unsupported (format stays -1).
        } else if (std::strcmp(a, "element") == 0) {
            unsigned long n = 0;
            if (std::sscanf(line, "element %63s %lu", b, &n) == 2) {
                if      (std::strcmp(b, "vertex") == 0) { cur = EL_VERTEX; n_vert = (uint32_t)n; }
                else if (std::strcmp(b, "face")   == 0) { cur = EL_FACE;   n_face = (uint32_t)n; }
                else cur = EL_NONE;
            }
        } else if (std::strcmp(a, "property") == 0) {
            if (cur == EL_VERTEX && std::sscanf(line, "property %63s %63s", b, c) == 2) {
                vprops.push_back({ c, type_size(b), is_float_type(b) });
            } else if (cur == EL_FACE && std::sscanf(line, "property list %63s %63s %63s", a, b, c) == 3) {
                face_count_size = type_size(a);
                face_idx_size   = type_size(b);
            }
        }
    }
    if (format < 0 || n_vert == 0) { std::fclose(f); return false; }

    // Locate the properties we care about and their byte offsets within a record.
    int ix=-1,iy=-1,iz=-1, inx=-1,iny=-1,inz=-1, ir=-1,ig=-1,ib=-1;
    std::vector<int> off(vprops.size());
    int stride = 0;
    for (size_t i = 0; i < vprops.size(); i++) {
        off[i] = stride; stride += vprops[i].size;
        const std::string& nm = vprops[i].name;
        if      (nm=="x")  ix=(int)i;  else if (nm=="y")  iy=(int)i;  else if (nm=="z")  iz=(int)i;
        else if (nm=="nx") inx=(int)i; else if (nm=="ny") iny=(int)i; else if (nm=="nz") inz=(int)i;
        else if (nm=="red"||nm=="r") ir=(int)i;
        else if (nm=="green"||nm=="g") ig=(int)i;
        else if (nm=="blue"||nm=="b") ib=(int)i;
    }
    if (ix<0 || iy<0 || iz<0) { std::fclose(f); return false; }
    bool have_n = (inx>=0 && iny>=0 && inz>=0);
    bool have_c = (ir>=0  && ig>=0  && ib>=0);

    std::vector<float> px(n_vert), py(n_vert), pz(n_vert), nx, ny, nz;
    std::vector<uint32_t> col;
    if (have_n) { nx.resize(n_vert); ny.resize(n_vert); nz.resize(n_vert); }
    if (have_c) col.resize(n_vert);

    // Reads property `pidx` from an in-memory record as a double (ints are
    // unsigned little-endian; floats as stored).
    auto rd = [&](const unsigned char* base, int pidx) -> double {
        const unsigned char* q = base + off[pidx];
        const Prop& pr = vprops[pidx];
        if (pr.is_float) {
            if (pr.size == 8) { double d; std::memcpy(&d, q, 8); return d; }
            float fv; std::memcpy(&fv, q, 4); return fv;
        }
        uint64_t u = 0;
        for (int k = 0; k < pr.size; k++) u |= (uint64_t)q[k] << (8*k);
        return (double)u;
    };
    auto to_byte = [&](double val, int pidx) -> uint32_t {
        double s = vprops[pidx].is_float ? val * 255.0 : val;   // float colour is 0..1
        if (s < 0) s = 0; if (s > 255) s = 255;
        return (uint32_t)(s + 0.5);
    };

    std::vector<unsigned char> rec(stride);
    for (uint32_t v = 0; v < n_vert; v++) {
        if (format == 0) {
            if (!std::fgets(line, sizeof(line), f)) { std::fclose(f); return false; }
            // Tokenize the line into the record buffer is overkill; read doubles
            // directly in property order, then pick out the ones we need.
            double vals[64]; char* p = line; int got = 0;
            while (got < (int)vprops.size()) {
                while (*p==' '||*p=='\t') p++;
                if (*p=='\0'||*p=='\n'||*p=='\r') break;
                vals[got++] = std::strtod(p, &p);
            }
            if (got < (int)vprops.size()) { std::fclose(f); return false; }
            px[v]=(float)vals[ix]; py[v]=(float)vals[iy]; pz[v]=(float)vals[iz];
            if (have_n) { nx[v]=(float)vals[inx]; ny[v]=(float)vals[iny]; nz[v]=(float)vals[inz]; }
            if (have_c) {
                uint32_t r=to_byte(vals[ir],ir), g=to_byte(vals[ig],ig), b=to_byte(vals[ib],ib);
                col[v] = r | (g<<8) | (b<<16) | (0xFFu<<24);
            }
        } else {
            if (std::fread(rec.data(), 1, stride, f) != (size_t)stride) { std::fclose(f); return false; }
            px[v]=(float)rd(rec.data(),ix); py[v]=(float)rd(rec.data(),iy); pz[v]=(float)rd(rec.data(),iz);
            if (have_n) { nx[v]=(float)rd(rec.data(),inx); ny[v]=(float)rd(rec.data(),iny); nz[v]=(float)rd(rec.data(),inz); }
            if (have_c) {
                uint32_t r=to_byte(rd(rec.data(),ir),ir), g=to_byte(rd(rec.data(),ig),ig), b=to_byte(rd(rec.data(),ib),ib);
                col[v] = r | (g<<8) | (b<<16) | (0xFFu<<24);
            }
        }
    }

    std::vector<uint32_t> idxs;
    for (uint32_t fc = 0; fc < n_face; fc++) {
        uint32_t fv[32]; int got = 0;
        if (format == 0) {
            if (!std::fgets(line, sizeof(line), f)) break;
            char* p = line;
            long cnt = std::strtol(p, &p, 10);
            for (long k = 0; k < cnt; k++) {
                uint32_t idx = (uint32_t)std::strtol(p, &p, 10);
                if (got < 32) fv[got++] = idx;
            }
        } else {
            unsigned char cb[8] = {0};
            if (std::fread(cb, 1, face_count_size, f) != (size_t)face_count_size) break;
            uint64_t cnt = 0;
            for (int k = 0; k < face_count_size; k++) cnt |= (uint64_t)cb[k] << (8*k);
            for (uint64_t k = 0; k < cnt; k++) {
                unsigned char ibuf[8] = {0};
                if (std::fread(ibuf, 1, face_idx_size, f) != (size_t)face_idx_size) { std::fclose(f); return false; }
                uint64_t idx = 0;
                for (int b = 0; b < face_idx_size; b++) idx |= (uint64_t)ibuf[b] << (8*b);
                if (got < 32) fv[got++] = (uint32_t)idx;
            }
        }
        for (int k = 1; k + 1 < got; k++) {            // fan-triangulate
            idxs.push_back(fv[0]); idxs.push_back(fv[k]); idxs.push_back(fv[k+1]);
        }
    }
    std::fclose(f);
    if (idxs.empty()) return false;

    if (z_up) {                      // file (x, y, z) -> Chisel (x, z, -y)
        for (uint32_t v = 0; v < n_vert; v++) {
            float y = py[v]; py[v] = pz[v]; pz[v] = -y;
            if (have_n) { float ny0 = ny[v]; ny[v] = nz[v]; nz[v] = -ny0; }
        }
    }
    out.pos_x = std::move(px); out.pos_y = std::move(py); out.pos_z = std::move(pz);
    out.indices = std::move(idxs);
    out.mirror_x_map.clear();
    out.vert_tri_offset.clear(); out.vert_tri_list.clear();
    out.mask.clear();

    uint32_t nv = out.vertex_count();
    if (have_n && nx.size() == nv) {
        out.norm_x = std::move(nx); out.norm_y = std::move(ny); out.norm_z = std::move(nz);
    } else {
        out.norm_x.assign(nv, 0.0f); out.norm_y.assign(nv, 0.0f); out.norm_z.assign(nv, 1.0f);
        out.recompute_normals();
    }

    // Keep colour only if something is actually painted; an all-white import is
    // "unpainted" (matches the internal empty-means-unpainted convention).
    out.color.clear();
    if (have_c && col.size() == nv) {
        bool any = false;
        for (uint32_t c : col) if (c != 0xFFFFFFFFu) { any = true; break; }
        if (any) out.color = std::move(col);
    }

    out.build_adjacency();
    std::printf("[import] loaded %u verts, %u tris%s from %s\n",
                out.vertex_count(), out.tri_count(),
                out.color.empty() ? "" : " (+paint)", filename);
    return true;
}

bool Mesh::import_stl(const char* filename, Mesh& out) {
    FILE* f = std::fopen(filename, "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long fsize = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);

    // STL is a triangle soup: three loose corners per facet, no shared vertices.
    std::vector<float> cx, cy, cz;   // corner positions, 3 per facet
    char header[80] = {};
    uint32_t n_bin = 0;
    const bool have_head = fsize >= 84 && std::fread(header, 1, 80, f) == 80 &&
                           std::fread(&n_bin, 4, 1, f) == 1;
    // Binary if the size adds up. Many binary files open with "solid" in the header
    // anyway, so that word alone can't decide it; the size can.
    const bool binary = have_head && (uint64_t)fsize == 84ull + 50ull * n_bin;
    // STL is Z-up (slicers, CAD, and our export since 2026-11-18). The one exception: a
    // Chisel STL from before that, written Y-up, has our header without "Z-up" in it.
    header[79] = '\0';
    const bool ours = binary && std::strncmp(header, "Chisel binary STL", 17) == 0 &&
                      !std::strstr(header, "Z-up");

    if (binary) {
        cx.resize((size_t)n_bin * 3); cy.resize(cx.size()); cz.resize(cx.size());
        unsigned char rec[50];
        for (uint32_t t = 0; t < n_bin; t++) {
            if (std::fread(rec, 1, 50, f) != 50) { std::fclose(f); return false; }
            float v[9];
            std::memcpy(v, rec + 12, 36);   // skip the facet normal: recomputed below
            for (int k = 0; k < 3; k++) {
                cx[t*3+k] = v[k*3+0]; cy[t*3+k] = v[k*3+1]; cz[t*3+k] = v[k*3+2];
            }
        }
    } else {
        // ASCII: only the "vertex x y z" lines matter, three per facet.
        std::fseek(f, 0, SEEK_SET);
        char line[512];
        if (!std::fgets(line, sizeof(line), f)) { std::fclose(f); return false; }
        const char* s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (std::strncmp(s, "solid", 5) != 0) { std::fclose(f); return false; }
        while (std::fgets(line, sizeof(line), f)) {
            s = line;
            while (*s == ' ' || *s == '\t') s++;
            if (std::strncmp(s, "vertex", 6) != 0) continue;
            float x, y, z;
            if (std::sscanf(s + 6, "%f %f %f", &x, &y, &z) != 3) { std::fclose(f); return false; }
            cx.push_back(x); cy.push_back(y); cz.push_back(z);
        }
        const size_t whole = cx.size() / 3 * 3;   // a cut-off last facet is dropped
        cx.resize(whole); cy.resize(whole); cz.resize(whole);
    }
    std::fclose(f);
    if (cx.empty()) return false;

    // Weld corners that sit at exactly the same place (exporters write each shared
    // vertex's bits identically). Open-addressing table: one-shot import, so the
    // allocation is fine, and a printable can be millions of facets.
    const size_t nc = cx.size();
    size_t cap = 1;
    while (cap < nc * 2) cap <<= 1;
    std::vector<uint32_t> table(cap, UINT32_MAX);
    std::vector<float> px, py, pz;
    px.reserve(nc / 4); py.reserve(nc / 4); pz.reserve(nc / 4);
    auto bits = [](float v) { if (v == 0.0f) v = 0.0f; uint32_t u; std::memcpy(&u, &v, 4); return u; };
    std::vector<uint32_t> idxs;
    idxs.reserve(nc);
    uint32_t dropped = 0;
    for (size_t t = 0; t < nc; t += 3) {
        uint32_t tri[3];
        for (int k = 0; k < 3; k++) {
            const float x = cx[t+k], y = cy[t+k], z = cz[t+k];
            uint64_t h = (uint64_t)bits(x) * 73856093u ^ (uint64_t)bits(y) * 19349663u * 0x9E3779B1u
                       ^ (uint64_t)bits(z) * 83492791u * 0x85EBCA77u;
            h ^= h >> 29;
            size_t slot = (size_t)h & (cap - 1);
            for (;;) {
                const uint32_t v = table[slot];
                if (v == UINT32_MAX) {
                    table[slot] = (uint32_t)px.size();
                    tri[k] = (uint32_t)px.size();
                    px.push_back(x); py.push_back(y); pz.push_back(z);
                    break;
                }
                if (px[v] == x && py[v] == y && pz[v] == z) { tri[k] = v; break; }
                slot = (slot + 1) & (cap - 1);
            }
        }
        // Welded flat (a sliver whose corners coincide): a sculpt can't keep it.
        if (tri[0] == tri[1] || tri[1] == tri[2] || tri[2] == tri[0]) { dropped++; continue; }
        idxs.push_back(tri[0]); idxs.push_back(tri[1]); idxs.push_back(tri[2]);
    }
    if (idxs.empty()) return false;

    if (!ours) {                     // file Z-up (x, y, z) -> Chisel Y-up (x, z, -y)
        for (size_t v = 0; v < px.size(); v++) {
            const float y = py[v]; py[v] = pz[v]; pz[v] = -y;
        }
    }

    out.pos_x = std::move(px); out.pos_y = std::move(py); out.pos_z = std::move(pz);
    out.indices = std::move(idxs);
    out.mirror_x_map.clear();
    out.vert_tri_offset.clear(); out.vert_tri_list.clear();
    out.mask.clear();
    out.color.clear();
    const uint32_t nv = out.vertex_count();
    out.norm_x.assign(nv, 0.0f); out.norm_y.assign(nv, 0.0f); out.norm_z.assign(nv, 1.0f);
    out.recompute_normals();
    out.build_adjacency();
    std::printf("[import] loaded %u verts, %u tris from %s STL%s (%u degenerate dropped) %s\n",
                out.vertex_count(), out.tri_count(), binary ? "binary" : "ASCII",
                ours ? ", old Chisel Y-up" : ", Z-up turned", dropped, filename);
    return true;
}
