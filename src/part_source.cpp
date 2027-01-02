#include "part_source.h"
#include "mesh_entity.h"
#include "object_xform.h"
#include <algorithm>
#include <cmath>

Vec3 copy_point(const float m[12], const Vec3& p) {
    return Vec3(m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3],
                m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7],
                m[8] * p.x + m[9] * p.y + m[10] * p.z + m[11]);
}

static Vec3 row(const float m[12], int r) { return Vec3(m[r * 4], m[r * 4 + 1], m[r * 4 + 2]); }

float copy_det(const float m[12]) { return row(m, 0).dot(row(m, 1).cross(row(m, 2))); }

void copy_step(float m[12], const PoseStep& s) {
    const ObjectXformTarget& t = s.t;
    switch (s.kind) {
        case ObjectXform::Kind::MOVE: {
            const float k = s.inverse ? -1.0f : 1.0f;
            if (!t.lock_x) m[3] += k * t.delta.x;
            m[7]  += k * t.delta.y;
            m[11] += k * t.delta.z;
            break;
        }
        case ObjectXform::Kind::SCALE: {
            const float f[3] = {t.scale.x, t.scale.y, t.scale.z}, p[3] = {t.pivot.x, t.pivot.y, t.pivot.z};
            for (int r = 0; r < 3; r++) {
                const float k = s.inverse ? 1.0f / f[r] : f[r];
                for (int c = 0; c < 3; c++) m[r * 4 + c] *= k;
                m[r * 4 + 3] = p[r] + (m[r * 4 + 3] - p[r]) * k;
            }
            break;
        }
        case ObjectXform::Kind::SPIN: {
            // The three columns turn as directions, the origin about the pivot.
            const float a = s.inverse ? -t.angle : t.angle;
            float x[3], y[3], z[3];
            for (int c = 0; c < 3; c++) { x[c] = m[c]; y[c] = m[4 + c]; z[c] = m[8 + c]; }
            spin_apply_points(Vec3(0, 0, 0), t.axis, a, false, x, y, z, 3);
            spin_apply_points(t.pivot, t.axis, a, false, &m[3], &m[7], &m[11], 1);
            for (int c = 0; c < 3; c++) { m[c] = x[c]; m[4 + c] = y[c]; m[8 + c] = z[c]; }
            break;
        }
    }
}

void copy_bake(const float m[12], Mesh& mesh) {
    const uint32_t n = mesh.vertex_count();
    for (uint32_t v = 0; v < n; v++) mesh.set_pos(v, copy_point(m, mesh.get_pos(v)));
    const bool mirrored = copy_det(m) < 0.0f;
    if (mesh.norm_x.size() == n) {
        // By the cofactors, as the instanced shader does.
        const float k = mirrored ? -1.0f : 1.0f;
        const Vec3 c0 = row(m, 1).cross(row(m, 2)) * k, c1 = row(m, 2).cross(row(m, 0)) * k, c2 = row(m, 0).cross(row(m, 1)) * k;
        for (uint32_t v = 0; v < n; v++) {
            const Vec3 o(mesh.norm_x[v], mesh.norm_y[v], mesh.norm_z[v]);
            const Vec3 w(c0.dot(o), c1.dot(o), c2.dot(o));
            const float l = std::sqrt(w.dot(w));
            if (l <= 1e-30f) continue;
            mesh.norm_x[v] = w.x / l; mesh.norm_y[v] = w.y / l; mesh.norm_z[v] = w.z / l;
        }
    }
    if (mirrored) {
        const bool uv = mesh.has_uv();
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            std::swap(mesh.indices[t + 1], mesh.indices[t + 2]);
            if (uv) for (int k = 0; k < 2; k++) std::swap(mesh.uv[(t + 1) * 2 + k], mesh.uv[(t + 2) * 2 + k]);
        }
        mesh.quad_diag.clear();   // names edges by corner
    }
}

const Mesh& sculpt_of(const MeshEntity& e, Mesh& scratch) {
    if (!e.is_copy()) return e.mesh;
    scratch = e.part->surf;
    copy_bake(e.part_m, scratch);
    return scratch;
}

const RetopoState& retopo_of(const MeshEntity& e, RetopoState& scratch) {
    if (!e.is_copy()) return e.retopo;
    scratch = RetopoState();
    RetopoSnapshot rec = e.part->rec.retopo;
    retopo_load(scratch, std::move(rec));
    retopo_transform(scratch, [&](Mesh& m) { copy_bake(e.part_m, m); }, std::cbrt(std::fabs(copy_det(e.part_m))));
    return scratch;
}

uint32_t entity_verts(const MeshEntity& e) { return e.is_copy() ? e.part->surf.vertex_count() : e.mesh.vertex_count(); }
uint32_t entity_tris(const MeshEntity& e)  { return e.is_copy() ? e.part->surf.tri_count() : e.mesh.tri_count(); }

void entity_bounds(const MeshEntity& e, Vec3& c, float& r) {
    if (!e.is_copy()) { e.mesh.compute_bounding_sphere(c, r); return; }
    c = copy_point(e.part_m, e.part->centre);
    // The longest a unit vector can come out is at most the root of the largest absolute row sum of MᵀM; exact for a
    // turn with an even scale.
    const float* m = e.part_m;
    float stretch = 0.0f;
    for (int a = 0; a < 3; a++) {
        float sum = 0.0f;
        for (int b = 0; b < 3; b++) sum += std::fabs(m[a] * m[b] + m[4 + a] * m[4 + b] + m[8 + a] * m[8 + b]);
        stretch = std::max(stretch, sum);
    }
    r = e.part->radius * std::sqrt(stretch);
}

void entity_box(const MeshEntity& e, Vec3& lo, Vec3& hi) {
    lo = Vec3(1e30f, 1e30f, 1e30f); hi = Vec3(-1e30f, -1e30f, -1e30f);
    auto grow = [&](const Vec3& p) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return;
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    };
    if (e.is_copy()) {
        const PartSource& s = *e.part;
        for (int i = 0; i < 8; i++)
            grow(copy_point(e.part_m, Vec3(i & 1 ? s.hi.x : s.lo.x, i & 2 ? s.hi.y : s.lo.y, i & 4 ? s.hi.z : s.lo.z)));
        return;
    }
    for (uint32_t v = 0, n = e.mesh.vertex_count(); v < n; v++) grow(e.mesh.get_pos(v));
}
