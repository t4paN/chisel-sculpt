#include "pose.h"
#include "camera.h"
#include <algorithm>
#include <cmath>

void PoseHinge::on_undo(uint64_t seq) {
    for (const PoseMove& m : moves)
        if (m.seq == seq) lever = m.from;
}

void PoseHinge::on_redo(uint64_t seq) {
    for (const PoseMove& m : moves)
        if (m.seq == seq) lever = m.to;
}

void pose_screen_ray(const Camera& cam, float sx, float sy, int w, int h,
                     Vec3& origin, Vec3& dir) {
    Vec3 cam_pos = cam.get_position();
    Vec3 fwd   = cam.get_view_direction();
    Vec3 right = fwd.cross({0.0f, 1.0f, 0.0f}).normalized();
    Vec3 up    = right.cross(fwd).normalized();
    float aspect = (float)w / (float)std::max(1, h);
    float ndc_x = 2.0f * sx / (float)w - 1.0f;
    float ndc_y = 1.0f - 2.0f * sy / (float)h;
    // Same unprojection as set_anchor: cam + fwd*d + right*ndc_x*hw(d) + up*ndc_y*hh(d).
    // half_height_at is linear in d under perspective and constant under ortho, so
    // the point is linear in d and this splits into origin + d * dir.
    if (cam.perspective) {
        float t = cam.half_height_at(1.0f);
        origin = cam_pos;
        dir = fwd + right * (ndc_x * t * aspect) + up * (ndc_y * t);
    } else {
        float hh = cam.half_height();
        origin = cam_pos + right * (ndc_x * hh * aspect) + up * (ndc_y * hh);
        dir = fwd;
    }
}

bool pose_volume_center(const Mesh& mesh, const Camera& cam, float sx, float sy,
                        int w, int h, Vec3& center, float& radius) {
    Vec3 o, d;
    pose_screen_ray(cam, sx, sy, w, h, o, d);
    // Ortho shows what sits behind the camera point too (near plane is negative),
    // so only perspective cuts the ray at the eye.
    const float t_min = cam.perspective ? 1e-4f : -1e30f;

    // Brute force over every triangle: this runs on a click and while a new sphere
    // is dragged out, never inside a stroke. Two passes: nearest hit, then the
    // nearest hit past it — the wall the ray leaves the volume through.
    const uint32_t nt = (uint32_t)mesh.indices.size() / 3;
    const float* px = mesh.pos_x.data();
    const float* py = mesh.pos_y.data();
    const float* pz = mesh.pos_z.data();
    const uint32_t* ix = mesh.indices.data();
    auto hit = [&](uint32_t t, float& out) {
        const uint32_t a = ix[t * 3], b = ix[t * 3 + 1], c = ix[t * 3 + 2];
        const Vec3 p0(px[a], py[a], pz[a]);
        const Vec3 e1 = Vec3(px[b], py[b], pz[b]) - p0;
        const Vec3 e2 = Vec3(px[c], py[c], pz[c]) - p0;
        const Vec3 pv = d.cross(e2);
        const float det = e1.dot(pv);
        if (std::fabs(det) < 1e-12f) return false;
        const float inv = 1.0f / det;
        const Vec3 tv = o - p0;
        const float u = tv.dot(pv) * inv;
        if (u < 0.0f || u > 1.0f) return false;
        const Vec3 qv = tv.cross(e1);
        const float v = d.dot(qv) * inv;
        if (v < 0.0f || u + v > 1.0f) return false;
        out = e2.dot(qv) * inv;
        return true;
    };

    float t_near = 1e30f;
    for (uint32_t t = 0; t < nt; t++) {
        float s;
        if (hit(t, s) && s > t_min && s < t_near) t_near = s;
    }
    if (t_near >= 1e30f) return false;

    // Past the entry by a hair, so the entry triangle and its neighbours sharing the
    // hit edge can't answer as the far wall.
    const float eps = std::max(1e-5f, std::fabs(t_near) * 1e-5f);
    float t_far = 1e30f;
    for (uint32_t t = 0; t < nt; t++) {
        float s;
        if (hit(t, s) && s > t_near + eps && s < t_far) t_far = s;
    }
    if (t_far >= 1e30f) {
        center = o + d * t_near;
        radius = 0.0f;
        return true;
    }
    const float tm = 0.5f * (t_near + t_far);
    center = o + d * tm;
    radius = 0.5f * (t_far - t_near) * d.length();
    return true;
}

void pose_cap_depth(const Camera& cam, float sx, float sy, int w, int h, float cap,
                    Vec3& center, float& radius) {
    if (radius <= cap) return;
    Vec3 o, d;
    pose_screen_ray(cam, sx, sy, w, h, o, d);
    center = center - d.normalized() * (radius - cap);
    radius = cap;
}

float pose_px_per_world(const Camera& cam, Vec3 p, int h) {
    float hh = cam.half_height_at(std::max(cam.view_depth(p), 1e-4f));
    return (float)h / (2.0f * std::max(hh, 1e-8f));
}

int pose_pick(const PoseHinge& hinge, const Camera& cam, float sx, float sy, int w, int h) {
    if (!hinge.set) return -1;
    int best = -1;
    float best_d2 = 12.0f * 12.0f;   // catch radius, px
    const Vec3 at[2] = { hinge.anchor, hinge.lever };
    for (int k = 0; k < 2; k++) {
        if (cam.perspective && cam.view_depth(at[k]) <= 1e-4f) continue;
        float px, py;
        cam.world_to_screen(at[k], w, h, px, py);
        const float d2 = (sx - px) * (sx - px) + (sy - py) * (sy - py);
        if (d2 < best_d2) { best_d2 = d2; best = k; }
    }
    return best;
}

bool pose_mirror_twin(const PoseHinge& hinge) {
    return std::fabs(hinge.anchor.x) > std::max(hinge.radius, 1e-6f);
}

// ---- pose_bind -------------------------------------------------------------------

namespace {
float smooth01(float x) {
    x = std::min(1.0f, std::max(0.0f, x));
    return x * x * (3.0f - 2.0f * x);
}
}  // namespace

// How the surface joins up, for the floods below. The mesh's own vertex -> triangle
// table when it has one (built here otherwise: with no table to walk, the old
// fallback moved everything past the cut, connected or not). And `weld`: vertices
// sitting on the same spot are one point of the surface. An imported model splits
// its vertices along every UV seam, so without this a flood stops at each seam and
// a hand on its own UV island would be left behind.
namespace {
struct PoseConn {
    const uint32_t* off = nullptr;
    const uint32_t* list = nullptr;
    std::vector<uint32_t> own_off, own_list;
    std::vector<uint32_t> weld;      // next vertex on the same spot, round a ring
    uint32_t welded = 0;             // vertices that share their spot with another
};

void build_conn(const Mesh& mesh, PoseConn& c) {
    const uint32_t vc = mesh.vertex_count();
    const uint32_t nt = (uint32_t)mesh.indices.size() / 3;
    const uint32_t* ix = mesh.indices.data();
    if (mesh.vert_tri_offset.size() == (size_t)vc + 1) {
        c.off = mesh.vert_tri_offset.data();
        c.list = mesh.vert_tri_list.data();
    } else {
        c.own_off.assign(vc + 1, 0);
        for (uint32_t i = 0; i < nt * 3; i++) c.own_off[ix[i] + 1]++;
        for (uint32_t v = 0; v < vc; v++) c.own_off[v + 1] += c.own_off[v];
        c.own_list.resize(nt * 3);
        static std::vector<uint32_t> fill;
        fill.assign(c.own_off.begin(), c.own_off.end() - 1);
        for (uint32_t t = 0; t < nt; t++)
            for (int k = 0; k < 3; k++) c.own_list[fill[ix[t * 3 + k]]++] = t;
        c.off = c.own_off.data();
        c.list = c.own_list.data();
    }

    // Same spot = same position on a fine grid (a millionth of the model's size), so
    // a seam that drifted by float noise under the brushes still joins.
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    const float* p[3] = {mesh.pos_x.data(), mesh.pos_y.data(), mesh.pos_z.data()};
    for (uint32_t v = 0; v < vc; v++)
        for (int k = 0; k < 3; k++) { lo[k] = std::min(lo[k], p[k][v]); hi[k] = std::max(hi[k], p[k][v]); }
    const float size = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-6f});
    const float inv = 1.0f / (size * 1e-6f);
    static std::vector<uint64_t> key;
    static std::vector<uint32_t> order;
    key.resize(vc);
    order.resize(vc);
    for (uint32_t v = 0; v < vc; v++) {
        uint64_t q[3];
        for (int k = 0; k < 3; k++) q[k] = (uint64_t)std::llround((p[k][v] - lo[k]) * inv) & 0x1FFFFF;
        key[v] = (q[0] << 42) | (q[1] << 21) | q[2];
        order[v] = v;
    }
    std::sort(order.begin(), order.end(), [&](uint32_t x, uint32_t y) {
        return key[x] != key[y] ? key[x] < key[y] : x < y;
    });
    c.weld.resize(vc);
    c.welded = 0;
    for (uint32_t i = 0; i < vc;) {
        uint32_t j = i + 1;
        while (j < vc && key[order[j]] == key[order[i]]) j++;
        for (uint32_t k = i; k < j; k++) c.weld[order[k]] = order[k + 1 < j ? k + 1 : i];
        if (j - i > 1) c.welded += j - i;
        i = j;
    }
}
}  // namespace

// The skin hugging the drawn line, where the neighbour walk below starts: both faces of a
// thin limb, all round a round one. That is everything about as near as the nearest skin
// at that point of the line (or within the girth at the anchor, so a hollow the line dips
// into doesn't pinch it). A stretch of line out in the open air has no skin of its own.
// Only the piece the lever is on counts (from[v] == 1).
static void skin_along_line(const Mesh& mesh, Vec3 a, Vec3 u, float len, float girth,
                            const std::vector<uint8_t>& from, std::vector<uint32_t>& out) {
    const uint32_t vc = mesh.vertex_count();
    constexpr int kBins = 16;
    float near_d[kBins];
    std::fill(near_d, near_d + kBins, 1e30f);
    auto off_line = [&](uint32_t v, float& at) {
        const Vec3 q = Vec3(mesh.pos_x[v], mesh.pos_y[v], mesh.pos_z[v]) - a;
        const float along = std::max(0.0f, std::min(len, q.dot(u)));
        at = along / len * (float)(kBins - 1);
        return (q - u * along).length();
    };
    for (uint32_t v = 0; v < vc; v++) {
        if (from[v] != 1) continue;
        float at;
        const float d = off_line(v, at);
        float& b = near_d[(int)(at + 0.5f)];
        b = std::min(b, d);
    }
    for (float& b : near_d) b = b > 1.5f * girth ? 0.0f : std::max(1.35f * b, girth);
    out.clear();
    for (uint32_t v = 0; v < vc; v++) {
        if (from[v] != 1) continue;
        float at;
        const float d = off_line(v, at);
        const int b = std::min(kBins - 2, (int)at);
        if (d <= near_d[b] + (near_d[b + 1] - near_d[b]) * (at - (float)b)) out.push_back(v);
    }
}

// The neighbour walk: how far each vertex is from `starts`, measured over the surface, out
// to `grip`. Skin that is near through the air (the skull beside an ear) is a long way
// round on foot, so a thin limb keeps to itself. It never crosses the hinge (past[v] == 0).
// Fast marching rather than edge lengths: edges zigzag, and the ripples in that
// distance would show in the bend.
static void surface_walk(const Mesh& mesh, const PoseConn& conn, const std::vector<uint32_t>& starts,
                         float grip, const std::vector<uint8_t>& past, std::vector<float>& dist) {
    const float* px = mesh.pos_x.data();
    const float* py = mesh.pos_y.data();
    const float* pz = mesh.pos_z.data();
    const uint32_t* ix = mesh.indices.data();
    auto pos = [&](uint32_t v) { return Vec3(px[v], py[v], pz[v]); };

    static std::vector<std::pair<float, uint32_t>> heap;   // nearest first
    heap.clear();
    dist.assign(mesh.vertex_count(), 1e30f);
    auto later = [](const std::pair<float, uint32_t>& x, const std::pair<float, uint32_t>& y) {
        return x.first > y.first;
    };
    auto reach = [&](uint32_t v, float d) {
        if (!past[v] || d >= dist[v] || d > grip) return;
        dist[v] = d;
        heap.push_back({d, v});
        std::push_heap(heap.begin(), heap.end(), later);
    };
    for (uint32_t v : starts) reach(v, 0.0f);

    // Across a triangle: the front reaches c from the edge v-w, both already timed, as a
    // straight line over the flat triangle (Kimmel & Sethian); else along an edge.
    auto across = [&](uint32_t v, uint32_t w, uint32_t c) {
        if (dist[w] >= 1e29f || !past[c]) return;
        uint32_t A = v, B = w;
        if (dist[A] > dist[B]) std::swap(A, B);
        const Vec3 ca = pos(A) - pos(c), cb = pos(B) - pos(c);
        const float lb = ca.length(), la = cb.length();
        if (lb < 1e-12f || la < 1e-12f) return;
        const float du = dist[B] - dist[A];
        const float cs = std::max(-1.0f, std::min(1.0f, ca.dot(cb) / (la * lb)));
        const float qa = la * la + lb * lb - 2.0f * la * lb * cs;
        const float qb = 2.0f * lb * du * (la * cs - lb);
        const float qc = lb * lb * (du * du - la * la * (1.0f - cs * cs));
        const float disc = qb * qb - 4.0f * qa * qc;
        if (qa <= 1e-20f || disc < 0.0f) return;
        const float t = (-qb + std::sqrt(disc)) / (2.0f * qa);
        if (t <= du || t <= 0.0f) return;
        const float x = lb * (t - du) / t;
        const float hi = cs > 1e-6f ? la / cs : 1e30f;
        if (x > la * cs && x < hi) reach(c, dist[A] + t);
    };
    while (!heap.empty()) {
        std::pop_heap(heap.begin(), heap.end(), later);
        const auto [d, v] = heap.back();
        heap.pop_back();
        if (d > dist[v]) continue;
        for (uint32_t x = conn.weld[v]; x != v; x = conn.weld[x]) reach(x, d);
        for (uint32_t k = conn.off[v]; k < conn.off[v + 1]; k++) {
            const uint32_t* c = ix + conn.list[k] * 3;
            const int i = c[0] == v ? 0 : c[1] == v ? 1 : 2;
            const uint32_t w1 = c[(i + 1) % 3], w2 = c[(i + 2) % 3];
            reach(w1, d + (pos(w1) - pos(v)).length());
            reach(w2, d + (pos(w2) - pos(v)).length());
            across(v, w1, w2);
            across(v, w2, w1);
        }
    }
}

// Skin that can only get back to the hinge through better held skin is held as well as the
// weakest stretch of that way: the far face of a finger, the hand past the end of the
// line. What reaches the hinge on its own (the skull behind an ear) is the body, and stays.
// It is lake filling on a height map: the water comes in at the hinge, lowest way first.
static void fill_dips(const Mesh& mesh, const PoseConn& conn, const std::vector<uint8_t>& past,
                      std::vector<float>& hold) {
    const uint32_t* ix = mesh.indices.data();
    const uint32_t nt = (uint32_t)mesh.indices.size() / 3;
    static std::vector<std::pair<float, uint32_t>> heap;   // lowest first
    static std::vector<uint32_t> level;                    // reached at the height in hand
    static std::vector<uint8_t> wet;
    heap.clear();
    level.clear();
    wet.assign(mesh.vertex_count(), 0);
    auto higher = [](const std::pair<float, uint32_t>& x, const std::pair<float, uint32_t>& y) {
        return x.first > y.first;
    };
    auto reach = [&](uint32_t v, float h) {
        if (wet[v] || !past[v]) return;
        wet[v] = 1;
        if (hold[v] > h) {
            heap.push_back({hold[v], v});
            std::push_heap(heap.begin(), heap.end(), higher);
        } else {
            hold[v] = h;
            level.push_back(v);
        }
    };
    for (uint32_t t = 0; t < nt; t++) {
        const uint32_t* c = ix + t * 3;
        if (past[c[0]] && past[c[1]] && past[c[2]]) continue;
        for (int i = 0; i < 3; i++) reach(c[i], 0.0f);
    }
    while (!level.empty() || !heap.empty()) {
        uint32_t v;
        if (!level.empty()) {
            v = level.back();
            level.pop_back();
        } else {
            std::pop_heap(heap.begin(), heap.end(), higher);
            v = heap.back().second;
            heap.pop_back();
        }
        const float h = hold[v];
        for (uint32_t x = conn.weld[v]; x != v; x = conn.weld[x]) reach(x, h);
        for (uint32_t k = conn.off[v]; k < conn.off[v + 1]; k++)
            for (int i = 0; i < 3; i++) reach(ix[conn.list[k] * 3 + i], h);
    }
}

// One side of the binding: t[v] = how far through the bend v is (0 stays, 1 rides
// the lever rigidly), for every v the swing reaches (has[v] = 1). Returns how many,
// and whether the grip had to hold it (`walked`): the cut alone doesn't part the limb.
static uint32_t bind_side(const Mesh& mesh, const PoseConn& conn, Vec3 a, Vec3 l,
                          float r, float grip, float hardness, float strength, std::vector<float>& t,
                          std::vector<uint8_t>& has, bool& walked) {
    walked = false;
    const uint32_t vc = mesh.vertex_count();
    Vec3 axis = l - a;
    const float len = axis.length();
    if (len < 1e-6f || vc == 0) return 0;
    const Vec3 u = axis * (1.0f / len);
    r = std::max(r, 1e-6f);

    const float* px = mesh.pos_x.data();
    const float* py = mesh.pos_y.data();
    const float* pz = mesh.pos_z.data();
    const uint32_t* ix = mesh.indices.data();
    auto pos = [&](uint32_t v) { return Vec3(px[v], py[v], pz[v]); };

    static std::vector<uint8_t> seen;
    static std::vector<uint32_t> stack, ball;
    auto nearest = [&](Vec3 q) {
        uint32_t best_v = UINT32_MAX;
        float best = 1e30f;
        for (uint32_t v = 0; v < vc; v++) {
            const Vec3 d = pos(v) - q;
            const float d2 = d.dot(d);
            if (d2 < best) { best = d2; best_v = v; }
        }
        return best_v;
    };
    // Surface flood from `seed` through every vertex `ok` lets in; seen[v] = 1 for
    // those, 2 for the ones it looked at and turned away. A vertex on the same spot
    // as one let in is let in with it.
    auto flood = [&](uint32_t seed, auto&& ok) {
        seen.assign(vc, 0);
        stack.clear();
        if (seed == UINT32_MAX || !ok(seed)) return;
        auto take = [&](uint32_t w) {
            for (uint32_t x = w;;) {
                seen[x] = 1;
                stack.push_back(x);
                x = conn.weld[x];
                if (x == w || seen[x]) break;
            }
        };
        take(seed);
        while (!stack.empty()) {
            const uint32_t v = stack.back();
            stack.pop_back();
            for (uint32_t k = conn.off[v]; k < conn.off[v + 1]; k++) {
                const uint32_t tri = conn.list[k];
                for (int c = 0; c < 3; c++) {
                    const uint32_t w = ix[tri * 3 + c];
                    if (seen[w]) continue;
                    seen[w] = 2;   // looked at; 1 only once it is let in
                    if (ok(w)) take(w);
                }
            }
        }
    };

    // The cut. Square to the line is right for a straight limb, but on a bent joint
    // that plane runs along the limb behind it (square to the forearm, it slices the
    // upper arm lengthwise). So the cut leans to the bisector of the two segments:
    // the one behind is read off the skin round the anchor, as the centre of what
    // lies behind the current cut, a few rounds so the two settle together.
    const float reach = 3.0f * r;
    flood(nearest(a), [&](uint32_t v) { return (pos(v) - a).length() < reach; });
    ball.clear();
    for (uint32_t v = 0; v < vc; v++) if (seen[v] == 1) ball.push_back(v);
    Vec3 n = u;
    for (int round = 0; round < 4; round++) {
        Vec3 sum(0, 0, 0);
        int cnt = 0;
        for (uint32_t v : ball) {
            const Vec3 q = pos(v) - a;
            if (q.dot(n) < 0.0f) { sum = sum + q; cnt++; }
        }
        if (cnt == 0) break;
        const Vec3 back = sum * (1.0f / (float)cnt);
        if (back.length() < 1e-6f) break;
        Vec3 m = (u - back.normalized()).normalized();
        // A joint folded tighter than ~40 degrees has no sensible bisector left;
        // keep the cut within 70 degrees of square to the line.
        const float c = m.dot(u);
        if (c < 0.342f) m = (u * 0.342f + (m - u * c).normalized() * 0.94f).normalized();
        n = m;
    }

    // The bend straddles the cut: from -band (still) to +front (all the way).
    // Hardness 1 is a crisp hinge, 0 spreads the bend two girths each way. Below half, the far side also
    // stretches toward the lever and reaches it at 0: two girths are over by the knee of a
    // long leg, and all below it swung as one stiff piece however soft the bend was set.
    const float band = r * (0.05f + 1.95f * (1.0f - hardness));
    const float soft = std::max(0.0f, 1.0f - 2.0f * hardness);
    const float front = band + std::max(0.0f, len * u.dot(n) - band) * soft;
    // Behind the cut, a vertex also has to lie within the limb's girth round the line
    // to bend: the chest beside a shoulder stays put while the arm turns. Past the cut
    // the girth opens out as a cone, so a hand flaring past a wrist rides along whole.
    const float girth_in = 1.1f * r, girth_out = 1.75f * r;
    auto held = [&](Vec3 q, float d) {
        const float rad = (q - u * q.dot(u)).length();
        const float open = 2.0f * std::max(d, 0.0f);
        return 1.0f - smooth01((rad - girth_in - open) / (girth_out - girth_in));
    };
    auto allowed = [&](uint32_t v) {
        const Vec3 q = pos(v) - a;
        const float d = q.dot(n);
        if (d <= -band) return false;
        // Past the girth the weight is zero: stop there, so the flood can't run on
        // round the body behind the cut.
        if (d < 0.0f && held(q, d) <= 0.0f) return false;
        return true;
    };

    // Seed: the skin nearest the lever, which sits inside the limb being swung.
    const uint32_t seed = nearest(l);
    flood(seed, allowed);

    // Connected only through the limb's own ring. If what the flood reached also
    // meets the cut well away from the anchor, it isn't just the limb: an arm hanging
    // down the body has the whole torso past the cut, joined at the armpit, and an ear
    // has the skull. No shape says where such a limb ends, so the user does: the grip
    // (Size) is how far over the skin from the drawn line it holds.
    static std::vector<float> hold;
    {
        uint32_t wide = 0;
        for (uint32_t v = 0; v < vc && wide < 8; v++) {
            if (seen[v] != 1) continue;
            const Vec3 pv = pos(v);
            const float dv = (pv - a).dot(n);
            if (dv <= 0.0f) continue;
            for (uint32_t k = conn.off[v]; k < conn.off[v + 1] && wide < 8; k++) {
                const uint32_t tri = conn.list[k];
                for (int c = 0; c < 3; c++) {
                    const Vec3 pw = pos(ix[tri * 3 + c]);
                    const float dw = (pw - a).dot(n);
                    if (dw > 0.0f) continue;
                    const Vec3 x = pv + (pw - pv) * (dv / (dv - dw));
                    if ((x - a).length() > 3.0f * r) wide++;
                }
            }
        }
        if (wide >= 8) {
            walked = true;
            // Behind the cut the grip is the only limit: the girth above stops dead at the
            // cut, and a hold ending on that edge would tear.
            static std::vector<uint8_t> past;
            past.resize(vc);
            for (uint32_t v = 0; v < vc; v++) past[v] = (pos(v) - a).dot(n) > -band;
            static std::vector<uint32_t> starts;
            skin_along_line(mesh, a, u, len, r, seen, starts);
            surface_walk(mesh, conn, starts, grip, past, hold);
            // Strength is how much of the grip holds fully; the rest eases off to nothing.
            // A quarter is always left to ease over: a full hold right up to the edge
            // drops to nothing inside one triangle, and tears.
            const float full = 0.75f * strength * grip;
            for (float& x : hold) x = 1.0f - smooth01((x - full) / (grip - full));
            fill_dips(mesh, conn, past, hold);
        }
    }

    uint32_t count = 0;
    for (uint32_t v = 0; v < vc; v++) {
        if (walked ? hold[v] <= 0.0f : seen[v] != 1) continue;
        const Vec3 q = pos(v) - a;
        const float d = q.dot(n);
        const float w = smooth01((d + band) / (band + front)) * (walked ? hold[v] : held(q, d));
        if (w < 1e-4f) continue;
        t[v] = w;
        has[v] = 1;
        count++;
    }
    return count;
}

// t through the bend -> weights on pose_apply's four lanes (the swing at 1/4 .. 4/4
// of its angle). Between two lanes the vertex blends the neighbouring pair, below
// the first it blends lane 0 with standing still.
static void lanes_of(float t, float* w) {
    w[0] = w[1] = w[2] = w[3] = 0.0f;
    if (t <= 0.0f) return;
    const float s = std::min(t, 1.0f) * 4.0f;
    if (s >= 4.0f) { w[3] = 1.0f; return; }
    const int k = (int)s;
    const float f = s - (float)k;
    w[k] = f;
    if (k > 0) w[k - 1] = 1.0f - f;
}

float pose_weight(const float* w) {
    float t = 0.0f;
    for (int k = 0; k < 4; k++) t += 0.25f * (float)(k + 1) * (w[k] + w[4 + k]);
    return t;
}

uint32_t pose_weight_color(float t, uint32_t base, float show) {
    static const float stop[5][4] = {   // weight, r, g, b
        {0.00f,  30.0f,  70.0f, 245.0f}, {0.30f,  20.0f, 180.0f, 190.0f},
        {0.55f, 245.0f, 225.0f,  30.0f}, {0.78f, 255.0f, 140.0f,  20.0f},
        {1.00f, 235.0f,  25.0f,  20.0f}};
    if (t <= 0.0f) return base;
    t = std::min(t, 1.0f);
    int k = 0;
    while (k < 3 && t > stop[k + 1][0]) k++;
    const float f = (t - stop[k][0]) / (stop[k + 1][0] - stop[k][0]);
    const float over = show * std::min(1.0f, t / 0.06f);   // the faint end sinks into the skin
    uint32_t px = 0xFF000000u;
    for (int c = 0; c < 3; c++) {
        const float heat = stop[k][c + 1] + (stop[k + 1][c + 1] - stop[k][c + 1]) * f;
        const float skin = (float)((base >> (8 * c)) & 0xFFu);
        px |= (uint32_t)(skin + (heat - skin) * over + 0.5f) << (8 * c);
    }
    return px;
}

void pose_bind(const Mesh& mesh, const PoseHinge& hinge, float hardness, float strength, bool mirror,
               PoseBinding& out) {
    out.ids.clear(); out.init.clear(); out.w.clear();
    out.walked = false;
    const uint32_t vc = mesh.vertex_count();
    if (!hinge.set || vc == 0) return;

    static std::vector<float> own, mir;
    static std::vector<uint8_t> has_own, has_mir;
    static PoseConn conn;
    build_conn(mesh, conn);
    own.assign(vc, 0.0f);
    has_own.assign(vc, 0);
    bool walked = false, walked_m = false;
    const float grip = std::max(hinge.grip, 1e-6f);
    strength = std::max(0.0f, std::min(1.0f, strength));
    bind_side(mesh, conn, hinge.anchor, hinge.lever, hinge.radius, grip, hardness, strength,
              own, has_own, walked);

    // Mirror: the hinge reflected in x = 0 binds the other side the same way, and
    // pose_apply carries those vertices through the reflected swing. Every pair then
    // moves as each other's reflection, which the pair-map projection (built for
    // brushes that always grab both sides) needs: fed one side only, it averages half
    // the pairs and skips the rest, and tears the mesh.
    mirror = mirror && pose_mirror_twin(hinge);
    if (mirror) {
        const Vec3 fa(-hinge.anchor.x, hinge.anchor.y, hinge.anchor.z);
        const Vec3 fl(-hinge.lever.x, hinge.lever.y, hinge.lever.z);
        mir.assign(vc, 0.0f);
        has_mir.assign(vc, 0);
        bind_side(mesh, conn, fa, fl, hinge.radius, grip, hardness, strength, mir, has_mir, walked_m);
    }

    for (uint32_t v = 0; v < vc; v++) {
        const bool a = has_own[v] != 0, b = mirror && has_mir[v];
        if (!a && !b) continue;
        float w[8];
        lanes_of(a ? own[v] : 0.0f, w);
        lanes_of(b ? mir[v] : 0.0f, w + 4);
        // Where both reach (the two hinges' limbs touch), they share the vertex by how much
        // each holds it. Half each cut a full hold to half wherever the twin's faint edge
        // began: a step in the weights, and a tear on a big swing.
        if (a && b) {
            const float k = own[v] / (own[v] + mir[v]);
            for (int i = 0; i < 4; i++) { w[i] *= k; w[4 + i] *= 1.0f - k; }
        }
        out.ids.push_back(v);
        out.init.push_back(mesh.pos_x[v]); out.init.push_back(mesh.pos_y[v]);
        out.init.push_back(mesh.pos_z[v]);
        out.w.insert(out.w.end(), w, w + 8);
    }
    out.walked = walked || walked_m;
}
