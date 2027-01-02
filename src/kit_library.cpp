#include "kit_library.h"
#include "multires_stack.h"
#include "project_file.h"
#include "scene_snapshot.h"
#include "settings.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace fs = std::filesystem;

KitLibrary& kit_library() {
    static KitLibrary k;
    if (k.parts.empty()) k.refresh(false);   // never without parts: the dock asks for the one in hand every frame
    return k;
}

// A little picture of it from above and in front: flat-shaded triangles into a small depth buffer.
static std::vector<uint8_t> draw_icon(const Mesh& m) {
    constexpr int N = KitPart::kIcon;
    const Vec3 f = Vec3(-0.55f, -0.6f, -0.8f).normalized(), r = f.cross(Vec3(0, 1, 0)).normalized(), u = r.cross(f);
    Vec3 c; float rad;
    m.compute_bounding_sphere(c, rad);
    std::vector<uint8_t> px(N * N, 0);
    std::vector<float> z(N * N, 1e30f);
    const float k = 0.5f * N * 0.98f / std::max(rad, 1e-9f);
    const Vec3 light = Vec3(-0.3f, 0.8f, 0.55f).normalized();
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const Vec3 p[3] = {m.get_pos(m.indices[t]) - c, m.get_pos(m.indices[t + 1]) - c, m.get_pos(m.indices[t + 2]) - c};
        const Vec3 n = (p[1] - p[0]).cross(p[2] - p[0]);
        const float nl = n.length();
        if (nl <= 0 || n.dot(f) >= 0) continue;
        const uint8_t shade = (uint8_t)(70 + 180 * std::max(0.0f, n.dot(light) / nl));
        float x[3], y[3], d[3];
        for (int i = 0; i < 3; i++) { x[i] = 0.5f * N + p[i].dot(r) * k; y[i] = 0.5f * N - p[i].dot(u) * k; d[i] = p[i].dot(f); }
        const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        if (std::fabs(area) < 1e-9f) continue;
        const int x0 = std::max(0, (int)std::floor(std::min({x[0], x[1], x[2]}))), x1 = std::min(N - 1, (int)std::ceil(std::max({x[0], x[1], x[2]})));
        const int y0 = std::max(0, (int)std::floor(std::min({y[0], y[1], y[2]}))), y1 = std::min(N - 1, (int)std::ceil(std::max({y[0], y[1], y[2]})));
        for (int yy = y0; yy <= y1; yy++)
            for (int xx = x0; xx <= x1; xx++) {
                const float X = xx + 0.5f, Y = yy + 0.5f;
                const float a = ((x[1] - X) * (y[2] - Y) - (x[2] - X) * (y[1] - Y)) / area;
                const float b = ((x[2] - X) * (y[0] - Y) - (x[0] - X) * (y[2] - Y)) / area, g = 1 - a - b;
                if (a < 0 || b < 0 || g < 0) continue;
                const float dd = a * d[0] + b * d[1] + g * d[2];
                if (dd < z[yy * N + xx]) { z[yy * N + xx] = dd; px[yy * N + xx] = shade; }
            }
    }
    return px;
}

// Where a part stands on a surface and how big it is: PartSource::seat, mid, unit.
static void measure(PartSource& s, const Mesh& m) {
    Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
    for (uint32_t v = 0, n = m.vertex_count(); v < n; v++) {
        const Vec3 p = m.get_pos(v);
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    s.mid = (lo + hi) * 0.5f;
    // Its own origin when that's at its foot, where whoever made it put it; else the middle of its underside.
    const float h = hi.y - lo.y;
    const bool own = lo.x <= 0 && hi.x >= 0 && lo.z <= 0 && hi.z >= 0 && lo.y <= 0.02f * h && 0 <= lo.y + 0.25f * h;
    s.seat = own ? Vec3(0, 0, 0) : Vec3(s.mid.x, lo.y, s.mid.z);
    float r2 = 0;
    for (uint32_t v = 0, n = m.vertex_count(); v < n; v++) { const Vec3 d = m.get_pos(v) - s.mid; r2 = std::max(r2, d.dot(d)); }
    s.unit = r2 > 0 ? std::sqrt(r2) : 1.0f;
}

void KitLibrary::builtin_(bool uv_ball) {
    kits.clear(); parts.clear();
    for (int i = 0; i < kStarterPartCount; i++) {
        const StarterPart& sp = kStarterParts[i];
        if (kits.empty() || kits.back().name != sp.kit) kits.push_back({sp.kit, "", (int)parts.size(), 0});
        Mesh m = i == 0 && uv_ball ? uv_sphere(32, 16) : sp.make();
        for (auto* n : {&m.norm_x, &m.norm_y, &m.norm_z}) n->resize(m.vertex_count());
        m.recompute_normals();
        m.build_adjacency();
        KitPart p;
        p.name = sp.name; p.cut = sp.cut; p.half = sp.half;
        p.src = std::make_shared<PartSource>();
        p.src->rec.name = sp.name;
        p.src->rec.subdiv_level = 0;
        measure(*p.src, m);
        p.icon = draw_icon(m);
        multires_stack_init_from_lock(p.src->rec.multires, m, 0);
        p.src->rec.mesh = std::move(m);
        kits.back().count++;
        parts.push_back(std::move(p));
    }
    builtin_kits_ = kits.size();
    builtin_parts_ = parts.size();
}

void KitLibrary::load_(const std::string& path) {
    const auto t0 = std::chrono::steady_clock::now();
    ProjectData data;
    const LoadResult r = load_project(path.c_str(), data);
    if (r != LoadResult::OK) {
        std::printf("[kit] %s: %s\n", path.c_str(), result_string(r));
        return;
    }
    Kit k{fs::path(path).stem().string(), path, (int)parts.size(), 0};
    int skipped = 0;
    for (EntityRecord& e : data.entities) {
        KitPart p;
        p.name = e.name.empty() ? "Part " + std::to_string(k.count + 1) : e.name;
        p.cut = p.half = e.cut;
        if (e.part) p.src = e.part;      // already a shared mesh in there
        else if (e.mesh.texture || e.multires.base.texture || e.legacy_numbering) { skipped++; continue; }
        else {
            p.src = std::make_shared<PartSource>();
            p.src->rec = std::move(e);
        }
        EntityRecord& rec = p.src->rec;
        rec.id = 0; rec.visible = true; rec.cut = false; rec.host = rec.twin = 0; rec.bake.reset();
        rec.name = p.name;
        Mesh surf;
        if (rec.multires.locked) {
            MultiresStack st = rec.multires;
            cascade_to_level(st, surf, st.current_level, nullptr, true);
        }
        const Mesh& m = rec.multires.locked ? surf : rec.mesh;
        if (m.vertex_count() == 0) { skipped++; continue; }
        bool twice = false;              // several copies of one mesh are one part
        for (int i = k.first; i < (int)parts.size(); i++) twice |= parts[i].src == p.src;
        if (twice) continue;
        measure(*p.src, m);
        p.icon = draw_icon(m);
        parts.push_back(std::move(p));
        k.count++;
    }
    std::printf("[kit] %s: %d part(s)%s, %.0f ms\n", k.name.c_str(), k.count,
                skipped ? (", " + std::to_string(skipped) + " left out (textured or empty)").c_str() : "",
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    if (k.count) kits.push_back(k);
}

static std::string kits_dir() {
    const std::string d = settings_dir();
    return d.empty() ? d : d + "/kits";
}

void KitLibrary::refresh(bool uv_ball) {
    std::vector<std::string> files;
    std::string now;
    std::error_code ec;
    if (const std::string dir = kits_dir(); !dir.empty())
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".chisel") files.push_back(it->path().string());
    std::sort(files.begin(), files.end());
    for (const std::string& f : files) {
        const auto t = fs::last_write_time(f, ec);
        now += f + "|" + std::to_string(ec ? 0 : (long long)t.time_since_epoch().count()) + "\n";
    }
    if (made_ && now == seen_ && uv_ball == uv_ball_) return;
    if (!made_ || uv_ball != uv_ball_) { builtin_(uv_ball); made_ = true; uv_ball_ = uv_ball; }
    kits.resize(builtin_kits_);
    parts.resize(builtin_parts_);
    for (const std::string& f : files) load_(f);
    seen_ = now;
}

bool KitLibrary::add_mine(const PartSource& s, const std::string& name, std::string& msg) {
    const std::string dir = kits_dir();
    if (dir.empty()) { msg = "There's no folder to keep kits in here"; return false; }
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string path = dir + "/" + kMine + ".chisel";
    ProjectData data;
    if (fs::exists(path, ec)) {
        const LoadResult r = load_project(path.c_str(), data);
        if (r != LoadResult::OK) { msg = std::string(kMine) + " didn't open, so nothing was added: " + result_string(r); return false; }
    }
    EntityRecord rec = s.rec;
    rec.id = std::max(1u, data.next_id);
    rec.name = name;
    for (int i = 2; std::any_of(data.entities.begin(), data.entities.end(), [&](const EntityRecord& e) { return e.name == rec.name; }); i++)
        rec.name = name + " " + std::to_string(i);
    const std::string as = rec.name;
    // The file remembers sizes the reader checks the levels against.
    rec.visible = true;
    data.next_id = rec.id + 1;
    data.active_id = rec.id;
    data.selected_ids = {rec.id};
    data.entities.push_back(std::move(rec));
    // Written beside it and moved over: a full disk can't take the kit with it.
    const std::string tmp = path + ".new";
    const SaveResult w = save_project(tmp.c_str(), data);
    if (w == SaveResult::OK) fs::rename(tmp, path, ec);
    if (w != SaveResult::OK || ec) { fs::remove(tmp, ec); msg = std::string("Couldn't write ") + path; return false; }
    msg = as + " is in the kit " + kMine;
    return true;
}
