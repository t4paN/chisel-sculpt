#include "twins.h"
#include "retopo.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

bool twin_sides(const Mesh& m, TwinSides& out) {
    out = TwinSides{};
    const uint32_t nv = m.vertex_count(), nt = m.tri_count();
    if (nt < 2) return false;
    std::vector<uint32_t> up(nv);
    for (uint32_t i = 0; i < nv; i++) up[i] = i;
    auto root = [&](uint32_t x) { while (up[x] != x) x = up[x] = up[up[x]]; return x; };
    float lo = 1e30f, hi = -1e30f;
    std::vector<uint8_t> used(nv, 0);
    for (uint32_t t = 0; t < nt; t++) {
        const uint32_t a = root(m.indices[3 * t]), b = root(m.indices[3 * t + 1]), c = root(m.indices[3 * t + 2]);
        const uint32_t r = std::min({a, b, c});
        up[a] = up[b] = up[c] = r;
        for (int k = 0; k < 3; k++) {
            const uint32_t v = m.indices[3 * t + k];
            used[v] = 1;
            lo = std::min(lo, m.pos_x[v]); hi = std::max(hi, m.pos_x[v]);
        }
    }
    // Every piece clear of the plane through the middle of the lot.
    const float mid = 0.5f * (lo + hi), eps = 1e-4f * (hi - lo);
    std::vector<float> plo(nv, 1e30f), phi(nv, -1e30f);
    for (uint32_t v = 0; v < nv; v++) {
        if (!used[v]) continue;
        const uint32_t r = root(v);
        plo[r] = std::min(plo[r], m.pos_x[v]); phi[r] = std::max(phi[r], m.pos_x[v]);
    }
    out.side.assign(nv, 0);
    for (uint32_t v = 0; v < nv; v++) {
        const uint32_t r = root(v);
        if (!used[v]) { out.side[v] = m.pos_x[v] < mid ? -1 : 1; continue; }
        if (plo[r] < mid - eps && phi[r] > mid + eps) { out.side.clear(); return false; }
        out.side[v] = 0.5f * (plo[r] + phi[r]) < mid ? -1 : 1;
    }
    // Each side's box and its surface's centre (a vertex average would lean to the denser parts).
    Vec3 bl[2] = {{1e30f, 1e30f, 1e30f}, {1e30f, 1e30f, 1e30f}}, bh[2] = {{-1e30f, -1e30f, -1e30f}, {-1e30f, -1e30f, -1e30f}};
    double area[2] = {0, 0}, cx[2] = {0, 0};
    for (uint32_t t = 0; t < nt; t++) {
        const int s = out.side[m.indices[3 * t]] > 0;
        Vec3 p[3];
        for (int k = 0; k < 3; k++) {
            p[k] = m.get_pos(m.indices[3 * t + k]);
            bl[s] = {std::min(bl[s].x, p[k].x), std::min(bl[s].y, p[k].y), std::min(bl[s].z, p[k].z)};
            bh[s] = {std::max(bh[s].x, p[k].x), std::max(bh[s].y, p[k].y), std::max(bh[s].z, p[k].z)};
        }
        const double w = (p[1] - p[0]).cross(p[2] - p[0]).length();
        area[s] += w; cx[s] += w * (p[0].x + p[1].x + p[2].x) / 3.0;
    }
    const Vec3 d0 = bh[0] - bl[0], d1 = bh[1] - bl[1];
    const float l0 = d0.length(), l1 = d1.length(), big = std::max(l0, l1);
    // A big piece with a small one beside it isn't a pair.
    if (area[0] <= 0.0 || area[1] <= 0.0 || big > 2.0f * std::min(l0, l1)) { out.side.clear(); return false; }
    const Vec3 d = d1 - d0;
    const bool alike = std::max({std::fabs(d.x), std::fabs(d.y), std::fabs(d.z)}) < 0.05f * big
                       && std::fabs(bl[0].y - bl[1].y) < 0.05f * big && std::fabs(bl[0].z - bl[1].z) < 0.05f * big;
    out.middle = alike ? (float)(0.5 * (cx[0] / area[0] + cx[1] / area[1])) : 0.0f;
    // Either way no half may end up across the middle.
    if (bh[0].x >= out.middle || bl[1].x <= out.middle) out.middle = mid;
    out.reach[0] = out.middle - bh[0].x;
    out.reach[1] = bl[1].x - out.middle;
    return true;
}

namespace {
uint64_t ekey(uint32_t a, uint32_t b) { return a < b ? ((uint64_t)a << 32) | b : ((uint64_t)b << 32) | a; }

// One split as loop_subdivide numbers it: the old vertices, then one per edge in key order; four
// triangles per triangle in its Pass 4 layout.
void split(const std::vector<uint32_t>& idx, uint32_t nv, std::vector<uint64_t>& keys, std::vector<uint32_t>* fine) {
    keys.clear();
    keys.reserve(idx.size());
    for (size_t t = 0; t + 2 < idx.size(); t += 3)
        for (int k = 0; k < 3; k++) keys.push_back(ekey(idx[t + k], idx[t + (k + 1) % 3]));
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    if (!fine) return;
    auto mid = [&](uint32_t a, uint32_t b) {
        return nv + (uint32_t)(std::lower_bound(keys.begin(), keys.end(), ekey(a, b)) - keys.begin());
    };
    fine->resize(idx.size() * 4);
    for (size_t t = 0; t + 2 < idx.size(); t += 3) {
        const uint32_t a = idx[t], b = idx[t + 1], c = idx[t + 2], ab = mid(a, b), bc = mid(b, c), ca = mid(c, a);
        const uint32_t f[12] = {a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca};
        std::copy(f, f + 12, fine->begin() + t * 4);
    }
}
}  // namespace

bool twins_from_side(EntityRecord& rec, const TwinSides& t, int keep) {
    const bool levels = rec.multires.locked;
    const Mesh& b = levels ? rec.multires.base : rec.mesh;
    const uint32_t nv = b.vertex_count(), nt = b.tri_count();
    const int8_t s = keep < 0 ? -1 : 1;
    if (!nt || t.side.size() < nv) return false;
    const size_t passes = levels ? rec.multires.disp.size() : 0;

    // The kept half's vertices in their old order, then their reflections in the same order. That
    // order is what keeps the finer levels: a level's vertices are numbered by their edges' ends
    // and its detail is measured from each vertex's lowest neighbour, and both come out as before.
    Mesh n;
    std::vector<uint32_t> at(nv, ~0u), src;   // old -> new kept; new -> old
    for (uint32_t v = 0; v < nv; v++) if (t.side[v] == s) { at[v] = (uint32_t)src.size(); src.push_back(v); }
    const uint32_t half = (uint32_t)src.size();
    if (!half || half == nv) return false;
    src.resize(half * 2);
    for (uint32_t i = 0; i < half; i++) src[half + i] = src[i];
    std::vector<uint8_t> refl(half * 2, 0);
    std::fill(refl.begin() + half, refl.end(), 1);

    std::vector<uint32_t> tri;   // the kept triangles
    for (uint32_t f = 0; f < nt; f++) {
        const uint32_t* c = &b.indices[3 * f];
        if (at[c[0]] == ~0u) continue;
        if (at[c[1]] == ~0u || at[c[2]] == ~0u) return false;   // it joins the halves: not twins
        tri.push_back(f);
    }
    const bool uv = b.has_uv(), quads = b.quad_diag.size() == nt;
    for (int side = 0; side < 2; side++)
        for (uint32_t f : tri) {
            // Reflected, a triangle runs a c b: its edges come in the order ca bc ab.
            static const int order[2][3] = {{0, 1, 2}, {0, 2, 1}};
            for (int k = 0; k < 3; k++) {
                const uint32_t c = 3 * f + order[side][k];
                n.indices.push_back(at[b.indices[c]] + side * half);
                if (uv) { n.uv.push_back(b.uv[2 * c]); n.uv.push_back(b.uv[2 * c + 1]); }
            }
            if (quads) {
                const uint8_t q = b.quad_diag[f];
                n.quad_diag.push_back(q < 3 && side ? (uint8_t)(2 - q) : q);
            }
        }

    // Level by level, which old vertex each new one stands for.
    std::vector<std::vector<Vec3>> disp(passes);
    std::vector<uint32_t> src_top = src, oi, ni, of, nf;
    std::vector<uint8_t> refl_top = refl;
    if (passes) { oi = b.indices; ni = n.indices; }
    uint32_t ov = nv, nn = half * 2;
    std::vector<uint64_t> ok, nk;
    for (size_t p = 0; p < passes; p++) {
        const bool more = p + 1 < passes;
        split(oi, ov, ok, more ? &of : nullptr);
        split(ni, nn, nk, more ? &nf : nullptr);
        const std::vector<Vec3>& od = rec.multires.disp[p];
        if (od.size() != ov + ok.size()) {
            std::printf("[twins] level %zu has %zu vertices, its topology %zu: left alone\n", p + 1, od.size(), ov + ok.size());
            return false;
        }
        src_top.reserve(nn + nk.size());
        for (uint64_t k : nk) {
            const uint32_t a = (uint32_t)(k >> 32), c = (uint32_t)k;
            const uint64_t want = ekey(src_top[a], src_top[c]);
            const auto it = std::lower_bound(ok.begin(), ok.end(), want);
            if (it == ok.end() || *it != want) return false;
            src_top.push_back(ov + (uint32_t)(it - ok.begin()));
            refl_top.push_back(refl_top[a]);
        }
        ov += (uint32_t)ok.size();
        nn += (uint32_t)nk.size();
        // Detail is along (tangent, normal x tangent, normal): reflected, the middle one turns round.
        disp[p].resize(nn);
        for (uint32_t v = 0; v < nn; v++) {
            const Vec3& d = od[src_top[v]];
            disp[p][v] = refl_top[v] ? Vec3(d.x, -d.y, d.z) : d;
        }
        if (more) { oi.swap(of); ni.swap(nf); }
    }

    // A plane may be shorter than the finest level (it's filled in on the next rebuild): the same
    // level's worth of the new one then, or it goes as a stale one would.
    std::vector<uint32_t> ocount{nv}, ncount{half * 2};
    for (size_t p = 0; p < passes; p++) { ocount.push_back((uint32_t)rec.multires.disp[p].size()); ncount.push_back((uint32_t)disp[p].size()); }
    auto carried = [&](size_t old_size) -> uint32_t {
        for (size_t k = 0; k < ocount.size(); k++) if (ocount[k] == old_size) return ncount[k];
        return 0;
    };
    auto plane = [&](auto& a) {
        if (a.empty()) return;
        typename std::remove_reference<decltype(a)>::type o(carried(a.size()));
        for (size_t v = 0; v < o.size(); v++) o[v] = a[src_top[v]];
        a.swap(o);
    };
    const uint32_t active = rec.mesh.paint_layers.active;
    for (uint32_t i = 0; i < rec.mesh.paint_layers.layers.size(); i++) {
        PaintLayer& L = rec.mesh.paint_layers.layers[i];
        if (i == active || (L.ids.empty() && L.rgba.empty())) { if (i != active) L.vcount = nn; continue; }
        const uint32_t vc = carried(L.vcount);
        paint_layer_unpack(L, L.vcount);
        std::vector<uint32_t> o(vc);
        for (uint32_t v = 0; v < vc; v++) o[v] = L.rgba[src_top[v]];
        L.rgba.swap(o);
        L.vcount = vc;
        paint_layer_pack(L);
    }

    n.pos_x.resize(half * 2); n.pos_y.resize(half * 2); n.pos_z.resize(half * 2);
    for (uint32_t v = 0; v < half; v++) {
        const uint32_t o = src[v];
        const float x = b.pos_x[o] - t.middle;
        n.pos_x[v] = x; n.pos_x[half + v] = -x;
        n.pos_y[v] = n.pos_y[half + v] = b.pos_y[o];
        n.pos_z[v] = n.pos_z[half + v] = b.pos_z[o];
    }
    n.norm_x.assign(half * 2, 0.0f); n.norm_y.assign(half * 2, 0.0f); n.norm_z.assign(half * 2, 0.0f);
    n.recompute_normals();
    n.build_adjacency();
    n.texture = b.texture;
    n.normal_map = b.normal_map;
    if (b.map_pos.size() == (size_t)nv * 3 && b.map_norm.size() == (size_t)nv * 3) {
        n.map_pos.resize((size_t)half * 6); n.map_norm.resize((size_t)half * 6);
        for (uint32_t v = 0; v < half * 2; v++)
            for (int k = 0; k < 3; k++) {
                const float q = b.map_pos[(size_t)src[v] * 3 + k] - (k ? 0.0f : t.middle), d = b.map_norm[(size_t)src[v] * 3 + k];
                n.map_pos[(size_t)v * 3 + k] = !k && refl[v] ? -q : q;
                n.map_norm[(size_t)v * 3 + k] = !k && refl[v] ? -d : d;
            }
    }

    if (levels) {
        MultiresStack& st = rec.multires;
        plane(st.color); plane(st.mask); plane(st.density);
        if (st.base.color.size() == nv || st.base.mask.size() == nv || st.base.density.size() == nv) {
            auto low = [&](auto& from, auto& to) { if (from.size() == nv) for (uint32_t o : src) to.push_back(from[o]); };
            low(st.base.color, n.color); low(st.base.mask, n.mask); low(st.base.density, n.density);
        }
        const int bl = st.base_level, cl = st.current_level;
        auto color = std::move(st.color); auto mask = std::move(st.mask); auto density = std::move(st.density);
        st = MultiresStack{};
        st.base = std::move(n);
        st.base_level = bl; st.current_level = cl; st.locked = true;
        st.frames.resize(passes);
        st.disp = std::move(disp);
        st.color = std::move(color); st.mask = std::move(mask); st.density = std::move(density);
        PaintLayerStack layers = std::move(rec.mesh.paint_layers);
        rec.mesh = Mesh{};   // the surface and its quads come back out of the stack
        rec.mesh.paint_layers = std::move(layers);
    } else {
        plane(rec.mesh.color); plane(rec.mesh.mask); plane(rec.mesh.density);
        n.color = std::move(rec.mesh.color); n.mask = std::move(rec.mesh.mask); n.density = std::move(rec.mesh.density);
        n.paint_layers = std::move(rec.mesh.paint_layers);
        rec.mesh = std::move(n);
    }
    rec.stored_vertex_count = 0;
    return true;
}
