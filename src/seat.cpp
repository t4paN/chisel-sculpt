#include "seat.h"
#include "camera.h"
#include <algorithm>
#include <cmath>

static void basis(const Camera& cam, Vec3& fwd, Vec3& right, Vec3& up) {
    fwd = cam.get_view_direction();
    right = fwd.cross(Vec3(0, 1, 0)).normalized();
    up = right.cross(fwd).normalized();
}

Vec3 seat_unproject(const Camera& cam, float mx, float my, int w, int h, float depth) {
    Vec3 fwd, right, up;
    basis(cam, fwd, right, up);
    const float hh = cam.half_height_at(depth), hw = hh * (float)w / (float)h;
    return cam.get_position() + fwd * depth + right * ((2.0f * mx / (float)w - 1.0f) * hw)
         + up * ((1.0f - 2.0f * my / (float)h) * hh);
}

bool seat_ray_plane(const Camera& cam, float mx, float my, int w, int h, const Vec3& p, const Vec3& n, Vec3& out) {
    const Vec3 a = seat_unproject(cam, mx, my, w, h, 1.0f), d = seat_unproject(cam, mx, my, w, h, 2.0f) - a;
    const float along = d.dot(n);
    if (std::fabs(along) < 1e-6f) return false;
    const float t = (p - a).dot(n) / along;
    if (cam.perspective && t < -0.999f) return false;
    out = a + d * t;
    return true;
}

namespace {
struct Plane { Vec3 c, n; };

// Least squares: the direction the points spread least in, by inverse iteration on their covariance.
bool fit_plane(const std::vector<Vec3>& pts, const std::vector<uint8_t>& use, const Vec3& guess, Plane& out) {
    double cx = 0, cy = 0, cz = 0;
    size_t k = 0;
    for (size_t i = 0; i < pts.size(); i++) if (use[i]) { cx += pts[i].x; cy += pts[i].y; cz += pts[i].z; k++; }
    if (k < 6) return false;
    cx /= k; cy /= k; cz /= k;
    double a = 0, b = 0, c = 0, d = 0, e = 0, f = 0;   // xx xy xz yy yz zz
    for (size_t i = 0; i < pts.size(); i++) {
        if (!use[i]) continue;
        const double x = pts[i].x - cx, y = pts[i].y - cy, z = pts[i].z - cz;
        a += x * x; b += x * y; c += x * z; d += y * y; e += y * z; f += z * z;
    }
    const double lift = (a + d + f) * 1e-6 + 1e-30;    // a perfect plane has nothing to invert
    a += lift; d += lift; f += lift;
    const double i00 = d * f - e * e, i01 = c * e - b * f, i02 = b * e - c * d;
    const double i11 = a * f - c * c, i12 = b * c - a * e, i22 = a * d - b * b;
    double x = guess.x, y = guess.y, z = guess.z;
    for (int it = 0; it < 24; it++) {
        const double nx = i00 * x + i01 * y + i02 * z, ny = i01 * x + i11 * y + i12 * z, nz = i02 * x + i12 * y + i22 * z;
        const double l = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (!(l > 0)) return false;
        x = nx / l; y = ny / l; z = nz / l;
    }
    out.c = Vec3((float)cx, (float)cy, (float)cz);
    out.n = Vec3((float)x, (float)y, (float)z);
    if (out.n.dot(guess) < 0.0f) out.n = out.n * -1.0f;
    return true;
}
}

Seat seat_fit(const DepthView& v, const Camera& cam, float mx, float my, float radius) {
    Seat s;
    const Vec3 eye = cam.get_view_direction() * -1.0f;
    const int cx = (int)mx, cy = (int)my;
    const bool inside = cx >= 0 && cy >= 0 && cx < v.w && cy < v.h && !v.id.empty();
    const uint32_t host = inside ? v.id[(size_t)cy * v.w + cx] : 0;
    if (!host) {
        s.n = eye;
        if (!seat_ray_plane(cam, mx, my, std::max(v.w, 1), std::max(v.h, 1), cam.target, eye, s.p)) s.p = cam.target;
        return s;
    }
    s.host = host;
    const float z0 = v.depth[(size_t)cy * v.w + cx];
    const float px_per = 0.5f * (float)v.h / std::max(cam.half_height_at(z0), 1e-9f);
    const int R = std::max(3, std::min(200, (int)std::lround(radius * px_per)));
    const int step = std::max(1, R / 20);      // some 1200 samples at most
    std::vector<Vec3> pts;
    std::vector<uint8_t> use;
    for (int y = cy - R; y <= cy + R; y += step)
        for (int x = cx - R; x <= cx + R; x += step) {
            if (x < 0 || y < 0 || x >= v.w || y >= v.h || (x - cx) * (x - cx) + (y - cy) * (y - cy) > R * R) continue;
            const size_t i = (size_t)y * v.w + x;
            // Past the part's own reach is another part of the model showing behind, or in front.
            if (v.id[i] != host || std::fabs(v.depth[i] - z0) > 2.0f * radius) continue;
            pts.push_back(seat_unproject(cam, x + 0.5f, y + 0.5f, v.w, v.h, v.depth[i]));
            use.push_back(1);
        }
    const Vec3 hit = seat_unproject(cam, mx, my, v.w, v.h, z0);
    Plane pl{hit, eye};
    // Start near the pointer, then widen: whatever lies well off the plane (a step down, a lobe behind) drops out.
    bool ok = false;
    for (int pass = 0; pass < 4; pass++) {
        const float reach = pass == 0 ? 0.45f * radius : 1.01f * radius, off = pass == 0 ? 2.0f * radius : 0.35f * radius;
        for (size_t i = 0; i < pts.size(); i++) {
            const Vec3 d = pts[i] - hit;
            use[i] = d.dot(d) <= reach * reach * (pass ? 4.0f : 1.0f) && std::fabs((pts[i] - pl.c).dot(pl.n)) <= off;
        }
        Plane next;
        if (fit_plane(pts, use, pl.n, next)) { pl = next; ok = true; }
    }
    s.n = pl.n.dot(eye) > 0.02f || !ok ? pl.n : eye;
    // Never far off what the pointer touches: the plane of a dome runs under its top.
    if (!ok || !seat_ray_plane(cam, mx, my, v.w, v.h, pl.c, s.n, s.p) || (s.p - hit).length() > radius) s.p = hit;
    return s;
}

Vec3 seat_tangent(const Vec3& n) {
    const Vec3 up = std::fabs(n.y) > 0.95f ? Vec3(0, 0, -1) : Vec3(0, 1, 0);
    return up.cross(n).normalized();
}

void seat_matrix(const Seat& s, float twist, float size, float base, float sink, float m[12]) {
    const Vec3 t = seat_tangent(s.n), b = s.n.cross(t);
    const Vec3 x = t * std::cos(twist) + b * std::sin(twist), z = x.cross(s.n);
    const Vec3 o = s.p - s.n * (base * size + sink);
    const Vec3 c[3] = {x * size, s.n * size, z * size};
    for (int k = 0; k < 3; k++) { m[k] = c[k].x; m[4 + k] = c[k].y; m[8 + k] = c[k].z; }
    m[3] = o.x; m[7] = o.y; m[11] = o.z;
}
