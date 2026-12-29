#include "uv_export.h"
#include "retopo.h"
#include "mesh.h"
#include "ui_skin.h"          // uv_island_color: the picture's islands wear the panel's shades
#include "stb/stb_image_write.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <tuple>

// ---- The UV map picture ---------------------------------------------------------------

std::vector<uint8_t> uv_map_rgba(const std::vector<UvExportPart>& parts, int size,
                                 float wire_px, bool fill) {
    size = std::max(64, std::min(8192, size));
    const size_t n = (size_t)size * size;
    std::vector<uint8_t> out(n * 4, 0);
    const float S = (float)size;
    auto px = [&](const float* uv, float& x, float& y) { x = uv[0] * S; y = (1.0f - uv[1]) * S; };

    // Islands: each face fanned, a pixel filled where its centre falls inside. They don't
    // overlap in a packed layout, so the last one simply wins where they would.
    if (fill) {
        for (const UvExportPart& p : parts) {
            if (!p.uv || !p.uv->fits(*p.rm)) continue;
            const RetopoMesh& rm = *p.rm;
            const UvLayout& L = *p.uv;
            for (uint32_t f = 0; f < rm.face_count(); f++) {
                const uint32_t chart = L.face_chart[f];
                if (chart >= L.charts) continue;
                const uint32_t col = uv_island_color(p.id, chart, 0.55f);   // RGBA8, R lowest
                const uint32_t o = rm.face_off[f], k = rm.face_size(f);
                for (uint32_t j = 1; j + 1 < k; j++) {
                    float x[3], y[3];
                    px(&L.uv[2 * o], x[0], y[0]);
                    px(&L.uv[2 * (o + j)], x[1], y[1]);
                    px(&L.uv[2 * (o + j + 1)], x[2], y[2]);
                    const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
                    if (std::fabs(area) < 1e-12f) continue;
                    const int x0 = std::max(0, (int)std::floor(std::min({x[0], x[1], x[2]})));
                    const int x1 = std::min(size - 1, (int)std::ceil(std::max({x[0], x[1], x[2]})));
                    const int y0 = std::max(0, (int)std::floor(std::min({y[0], y[1], y[2]})));
                    const int y1 = std::min(size - 1, (int)std::ceil(std::max({y[0], y[1], y[2]})));
                    const float inv = 1.0f / area;
                    for (int yy = y0; yy <= y1; yy++)
                        for (int xx = x0; xx <= x1; xx++) {
                            const float cx = xx + 0.5f, cy = yy + 0.5f;
                            const float b0 = ((x[1] - cx) * (y[2] - cy) - (x[2] - cx) * (y[1] - cy)) * inv;
                            const float b1 = ((x[2] - cx) * (y[0] - cy) - (x[0] - cx) * (y[2] - cy)) * inv;
                            if (b0 < 0.0f || b1 < 0.0f || b0 + b1 > 1.0f) continue;
                            std::memcpy(&out[4 * ((size_t)yy * size + xx)], &col, 4);
                        }
                }
            }
        }
    }

    // Wire: every face edge, antialiased by distance to the segment. Coverage keeps the
    // most any edge gave a pixel, so an edge shared by two faces isn't drawn darker.
    std::vector<uint8_t> cov(n, 0);
    const float half = std::max(0.25f, wire_px * 0.5f);
    for (const UvExportPart& p : parts) {
        if (!p.uv || !p.uv->fits(*p.rm)) continue;
        const RetopoMesh& rm = *p.rm;
        const UvLayout& L = *p.uv;
        for (uint32_t f = 0; f < rm.face_count(); f++) {
            if (L.face_chart[f] >= L.charts) continue;
            const uint32_t o = rm.face_off[f], k = rm.face_size(f);
            for (uint32_t j = 0; j < k; j++) {
                float ax, ay, bx, by;
                px(&L.uv[2 * (o + j)], ax, ay);
                px(&L.uv[2 * (o + (j + 1) % k)], bx, by);
                const float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
                const int x0 = std::max(0, (int)std::floor(std::min(ax, bx) - half - 1.0f));
                const int x1 = std::min(size - 1, (int)std::ceil(std::max(ax, bx) + half + 1.0f));
                const int y0 = std::max(0, (int)std::floor(std::min(ay, by) - half - 1.0f));
                const int y1 = std::min(size - 1, (int)std::ceil(std::max(ay, by) + half + 1.0f));
                for (int yy = y0; yy <= y1; yy++)
                    for (int xx = x0; xx <= x1; xx++) {
                        const float cx = xx + 0.5f - ax, cy = yy + 0.5f - ay;
                        const float t = len2 > 0.0f ? std::max(0.0f, std::min(1.0f, (cx * dx + cy * dy) / len2)) : 0.0f;
                        const float ex = cx - dx * t, ey = cy - dy * t;
                        const float c = std::max(0.0f, std::min(1.0f, half + 0.5f - std::sqrt(ex * ex + ey * ey)));
                        uint8_t& w = cov[(size_t)yy * size + xx];
                        w = std::max(w, (uint8_t)std::lround(c * 255.0f));
                    }
            }
        }
    }
    // The wire over the islands (straight alpha "over").
    const float wc = 22.0f;
    for (size_t i = 0; i < n; i++) {
        if (!cov[i]) continue;
        uint8_t* q = &out[4 * i];
        const float aw = cov[i] / 255.0f, ab = q[3] / 255.0f;
        const float ao = aw + ab * (1.0f - aw);
        for (int c = 0; c < 3; c++)
            q[c] = (uint8_t)std::lround((wc * aw + q[c] * ab * (1.0f - aw)) / ao);
        q[3] = (uint8_t)std::lround(ao * 255.0f);
    }
    return out;
}

bool uv_map_write_png(const std::vector<UvExportPart>& parts, int size, float wire_px,
                      bool fill, const char* path) {
    size = std::max(64, std::min(8192, size));
    const std::vector<uint8_t> px = uv_map_rgba(parts, size, wire_px, fill);
    return stbi_write_png(path, size, size, 4, px.data(), size * 4) != 0;
}

// ---- GLB ------------------------------------------------------------------------------

namespace {
// One piece of the binary chunk. A sculpt's is written straight from its arrays when its turn comes
// (a copy of a 30M-triangle one would be a gigabyte, and the web heap is 32-bit).
struct View { uint64_t len; int target; std::function<void(std::FILE*)> write; };   // target 0 = none (an image)
struct Acc { int view; int comp; uint32_t count; const char* type; bool norm; bool minmax; float lo[3], hi[3]; };

struct Glb {
    std::vector<View> views;
    std::vector<Acc> accs;
    std::string images, textures, mats;
    int n_img = 0, n_mat = 0;

    int view(uint64_t len, int target, std::function<void(std::FILE*)> write) {
        views.push_back({len, target, std::move(write)});
        return (int)views.size() - 1;
    }
    template <class T> int view(std::vector<T> data, int target) {
        auto keep = std::make_shared<std::vector<T>>(std::move(data));
        return view((uint64_t)keep->size() * sizeof(T), target,
                    [keep](std::FILE* f) { std::fwrite(keep->data(), sizeof(T), keep->size(), f); });
    }
    int acc(int v, int comp, uint32_t count, const char* type, bool norm = false) {
        Acc a{};
        a.view = v; a.comp = comp; a.count = count; a.type = type; a.norm = norm;
        accs.push_back(a);
        return (int)accs.size() - 1;
    }
    // `count` vertices of N floats each, get(i, out) fills one: in blocks, never all at once.
    template <int N, class Get> int floats(uint32_t count, const char* type, Get get) {
        const int v = view((uint64_t)count * N * 4, 34962, [count, get](std::FILE* f) {
            float buf[N * 1024];
            for (uint32_t i = 0; i < count;) {
                uint32_t n = 0;
                for (; n < 1024 && i < count; n++, i++) get(i, &buf[n * N]);
                std::fwrite(buf, 4 * N, n, f);
            }
        });
        return acc(v, 5126, count, type);
    }
    template <class Get> int positions(uint32_t count, Get get) {
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, p[3];
        for (uint32_t i = 0; i < count; i++) {
            get(i, p);
            for (int c = 0; c < 3; c++) { lo[c] = std::min(lo[c], p[c]); hi[c] = std::max(hi[c], p[c]); }
        }
        const int a = floats<3>(count, "VEC3", get);
        accs[a].minmax = true;
        std::copy(lo, lo + 3, accs[a].lo);
        std::copy(hi, hi + 3, accs[a].hi);
        return a;
    }
    int image(const std::vector<uint8_t>& bytes) {   // -> the texture's index, -1 = no bytes
        if (bytes.empty()) return -1;
        const bool jpg = bytes.size() > 2 && bytes[0] == 0xFF && bytes[1] == 0xD8;
        char buf[160];
        std::snprintf(buf, sizeof buf, "%s{\"bufferView\":%d,\"mimeType\":\"image/%s\"}", n_img ? "," : "",
                      view(bytes, 0), jpg ? "jpeg" : "png");
        images += buf;
        std::snprintf(buf, sizeof buf, "%s{\"sampler\":0,\"source\":%d}", n_img ? "," : "", n_img);
        textures += buf;
        return n_img++;
    }
    int material(const char* name, int color, int normal) {
        char buf[160];
        mats += std::string(n_mat ? "," : "") + "{\"name\":\"" + name + "\",\"pbrMetallicRoughness\":{";
        if (color >= 0) { std::snprintf(buf, sizeof buf, "\"baseColorTexture\":{\"index\":%d},", color); mats += buf; }
        mats += "\"metallicFactor\":0,\"roughnessFactor\":1}";
        if (normal >= 0) { std::snprintf(buf, sizeof buf, ",\"normalTexture\":{\"index\":%d}", normal); mats += buf; }
        mats += "}";
        return n_mat++;
    }
};

// JSON string body: the names come from the user.
std::string esc(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
        else if (c < 0x20) o += ' ';
        else o += (char)c;
    }
    return o;
}

// The attributes and indices of a low, as a JSON primitive without its material.
std::string low_primitive(Glb& g, const RetopoMesh& low, const UvLayout* uv) {
    const UvLayout* L = uv && uv->fits(low) ? uv : nullptr;
    // The inside of the mouth: last, its UVs all 0. The lips' normals stay the ones it was baked with.
    const RetopoMesh rm = retopo_with_mouth(low);
    std::vector<Vec3> vn, baked;
    retopo_smooth_normals(rm, vn);
    retopo_smooth_normals(low, baked);
    std::copy(baked.begin(), baked.end(), vn.begin());
    // One glTF vertex per (vertex, UV) pair: a seam vertex sits in two islands.
    std::map<std::tuple<uint32_t, uint32_t, uint32_t>, uint32_t> at;
    std::vector<float> pos, nrm, tex;
    std::vector<uint32_t> idx;
    auto corner = [&](uint32_t k) {
        const uint32_t v = rm.faces[k];
        uint32_t bu = 0, bv = 0;
        const bool has = L && k < low.faces.size();
        if (has) {
            std::memcpy(&bu, &L->uv[2 * k], 4);
            std::memcpy(&bv, &L->uv[2 * k + 1], 4);
        }
        const auto key = std::make_tuple(v, bu, bv);
        auto it = at.find(key);
        if (it != at.end()) return it->second;
        const uint32_t i = (uint32_t)(pos.size() / 3);
        at.emplace(key, i);
        pos.insert(pos.end(), {rm.v[v].x, rm.v[v].y, rm.v[v].z});
        nrm.insert(nrm.end(), {vn[v].x, vn[v].y, vn[v].z});
        if (L) tex.insert(tex.end(), {has ? L->uv[2 * k] : 0.0f, has ? 1.0f - L->uv[2 * k + 1] : 1.0f});   // glTF's v runs down
        return i;
    };
    for (uint32_t f = 0; f < rm.face_count(); f++) {
        const uint32_t o = rm.face_off[f], k = rm.face_size(f);
        for (uint32_t j = 1; j + 1 < k; j++) {
            idx.push_back(corner(o));
            idx.push_back(corner(o + j));
            idx.push_back(corner(o + j + 1));
        }
    }
    if (idx.empty()) return {};
    const uint32_t nv = (uint32_t)(pos.size() / 3), ni = (uint32_t)idx.size();
    auto p = std::make_shared<std::vector<float>>(std::move(pos));
    char buf[160];
    const int a_pos = g.positions(nv, [p](uint32_t i, float* o) { std::copy(&(*p)[3 * (size_t)i], &(*p)[3 * (size_t)i] + 3, o); });
    const int a_nrm = g.acc(g.view(std::move(nrm), 34962), 5126, nv, "VEC3");
    std::snprintf(buf, sizeof buf, "\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d", a_pos, a_nrm);
    std::string out = buf;
    if (L) { std::snprintf(buf, sizeof buf, ",\"TEXCOORD_0\":%d", g.acc(g.view(std::move(tex), 34962), 5126, nv, "VEC2")); out += buf; }
    std::snprintf(buf, sizeof buf, "},\"indices\":%d", g.acc(g.view(std::move(idx), 34963), 5125, ni, "SCALAR"));
    return out + buf;
}

// The same for a sculpt: its paint as vertex colours (left out when it has none), and with `textured`
// its UVs. `m` must outlive the writing.
std::string sculpt_primitive(Glb& g, const Mesh& m, bool textured) {
    if (m.indices.empty()) return {};
    // glTF vertex i = Chisel vertex src[i]; empty = the same. Only a texture needs more: one per
    // (vertex, UV) pair, found by a chain from each vertex through the ones already made of it.
    auto src = std::make_shared<std::vector<uint32_t>>();
    std::vector<float> tex;
    std::vector<uint32_t> idx;
    if (textured) {
        std::vector<uint32_t> first(m.vertex_count(), ~0u), next;
        idx.resize(m.indices.size());
        for (size_t k = 0; k < m.indices.size(); k++) {
            const uint32_t v = m.indices[k];
            const float tu = m.uv[2 * k], tv = 1.0f - m.uv[2 * k + 1];   // glTF's v runs down
            uint32_t i = first[v];
            while (i != ~0u && (tex[2 * (size_t)i] != tu || tex[2 * (size_t)i + 1] != tv)) i = next[i];
            if (i == ~0u) {
                i = (uint32_t)src->size();
                src->push_back(v);
                tex.push_back(tu); tex.push_back(tv);
                next.push_back(first[v]);
                first[v] = i;
            }
            idx[k] = i;
        }
    }
    const uint32_t nv = textured ? (uint32_t)src->size() : m.vertex_count();
    const Mesh* mp = &m;
    auto at = [src, textured](uint32_t i) { return textured ? (*src)[i] : i; };
    char buf[160];
    const int a_pos = g.positions(nv, [mp, at](uint32_t i, float* o) { const uint32_t v = at(i); o[0] = mp->pos_x[v]; o[1] = mp->pos_y[v]; o[2] = mp->pos_z[v]; });
    const int a_nrm = g.floats<3>(nv, "VEC3", [mp, at](uint32_t i, float* o) { const uint32_t v = at(i); o[0] = mp->norm_x[v]; o[1] = mp->norm_y[v]; o[2] = mp->norm_z[v]; });
    std::snprintf(buf, sizeof buf, "\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d", a_pos, a_nrm);
    std::string out = buf;
    if (textured) { std::snprintf(buf, sizeof buf, ",\"TEXCOORD_0\":%d", g.acc(g.view(std::move(tex), 34962), 5126, nv, "VEC2")); out += buf; }

    auto shown = std::make_shared<std::vector<uint32_t>>(m.vertex_count());
    paint_composite(m.paint_layers, m.color, m.vertex_count(), shown->data());
    if (std::any_of(shown->begin(), shown->end(), [](uint32_t c) { return (c & 0xFFFFFFu) != 0xFFFFFFu; })) {
        // glTF wants vertex colours linear; paint is sRGB bytes. 16 bits a channel, so that the dark
        // ones survive the trip there and back exactly.
        std::array<uint16_t, 256> lin;
        for (int i = 0; i < 256; i++) {
            const float c = i / 255.0f;
            lin[i] = (uint16_t)std::lround((c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f)) * 65535.0f);
        }
        const int v = g.view((uint64_t)nv * 8, 34962, [shown, at, lin, nv](std::FILE* f) {
            uint16_t px[4 * 1024];
            for (uint32_t i = 0; i < nv;) {
                uint32_t n = 0;
                for (; n < 1024 && i < nv; n++, i++) {
                    const uint32_t c = (*shown)[at(i)];
                    px[4 * n] = lin[c & 255]; px[4 * n + 1] = lin[(c >> 8) & 255]; px[4 * n + 2] = lin[(c >> 16) & 255]; px[4 * n + 3] = 65535;
                }
                std::fwrite(px, 8, n, f);
            }
        });
        std::snprintf(buf, sizeof buf, ",\"COLOR_0\":%d", g.acc(v, 5123, nv, "VEC4", true));
        out += buf;
    }
    const uint32_t ni = (uint32_t)m.indices.size();
    const int v_idx = textured ? g.view(std::move(idx), 34963)
                               : g.view((uint64_t)ni * 4, 34963, [mp](std::FILE* f) { std::fwrite(mp->indices.data(), 4, mp->indices.size(), f); });
    std::snprintf(buf, sizeof buf, "},\"indices\":%d", g.acc(v_idx, 5125, ni, "SCALAR"));
    return out + buf;
}

// A sculpt texture's file bytes: as it came, else a PNG made once and kept (see MeshTexture).
const std::vector<uint8_t>& texture_bytes(const MeshTexture& t) {
    if (t.encoded.empty())
        stbi_write_png_to_func([](void* ctx, void* data, int size) {
            auto* out = (std::vector<uint8_t>*)ctx;
            out->insert(out->end(), (uint8_t*)data, (uint8_t*)data + size);
        }, &t.encoded, t.w, t.h, 4, t.rgba.data(), t.w * 4);
    return t.encoded;
}
}  // namespace

bool glb_write(const char* path, const std::vector<GlbPart>& parts) {
    Glb g;
    std::string meshes, nodes, scene_nodes;
    int written = 0, plain = -1;
    std::map<const void*, int> mat_of;   // one material per bake or texture, however many meshes wear it
    for (const GlbPart& p : parts) {
        const Mesh* m = p.sculpt;
        const bool textured = m && m->has_uv() && m->texture && m->paint_layers.texture_mix() > 0.0f;
        const std::string prim = m ? sculpt_primitive(g, *m, textured) : low_primitive(g, *p.low, p.uv);
        if (prim.empty()) continue;
        const bool maps = !m && p.maps && (!p.maps->color_png.empty() || !p.maps->normal_png.empty());
        int mat;
        if (textured || maps) {
            const void* key = textured ? (const void*)m->texture.get() : (const void*)p.maps;
            auto it = mat_of.find(key);
            if (it == mat_of.end()) {
                const int c = g.image(textured ? texture_bytes(*m->texture) : p.maps->color_png);
                const int n = textured ? (m->normal_map ? g.image(texture_bytes(*m->normal_map)) : -1) : g.image(p.maps->normal_png);
                it = mat_of.emplace(key, g.material(textured ? "texture" : "baked", c, n)).first;
            }
            mat = it->second;
        } else {   // without one a viewer falls back on glTF's default: bare metal, nearly black
            if (plain < 0) plain = g.material("plain", -1, -1);
            mat = plain;
        }
        const std::string name = esc(p.name), n = std::to_string(written), sep = written ? "," : "";
        meshes += sep + "{\"name\":\"" + name + "\",\"primitives\":[{" + prim + ",\"mode\":4,\"material\":" + std::to_string(mat) + "}]}";
        nodes += sep + "{\"name\":\"" + name + "\",\"mesh\":" + n + "}";
        scene_nodes += sep + n;
        written++;
    }
    if (!written) return false;

    std::string json = "{\"asset\":{\"version\":\"2.0\",\"generator\":\"Chisel\"},\"scene\":0,\"scenes\":[{\"nodes\":[" + scene_nodes
                     + "]}],\"nodes\":[" + nodes + "],\"meshes\":[" + meshes + "]";
    char buf[320];
    json += ",\"accessors\":[";
    for (size_t i = 0; i < g.accs.size(); i++) {
        const Acc& a = g.accs[i];
        std::snprintf(buf, sizeof buf, "%s{\"bufferView\":%d,\"componentType\":%d,\"count\":%u,\"type\":\"%s\"%s",
                      i ? "," : "", a.view, a.comp, a.count, a.type, a.norm ? ",\"normalized\":true" : "");
        json += buf;
        if (a.minmax) {
            std::snprintf(buf, sizeof buf, ",\"min\":[%.9g,%.9g,%.9g],\"max\":[%.9g,%.9g,%.9g]",
                          a.lo[0], a.lo[1], a.lo[2], a.hi[0], a.hi[1], a.hi[2]);
            json += buf;
        }
        json += "}";
    }
    json += "],\"bufferViews\":[";
    uint64_t bin = 0;
    for (size_t i = 0; i < g.views.size(); i++) {
        std::snprintf(buf, sizeof buf, "%s{\"buffer\":0,\"byteOffset\":%llu,\"byteLength\":%llu", i ? "," : "",
                      (unsigned long long)bin, (unsigned long long)g.views[i].len);
        json += buf;
        if (g.views[i].target) { std::snprintf(buf, sizeof buf, ",\"target\":%d", g.views[i].target); json += buf; }
        json += "}";
        bin += (g.views[i].len + 3) & ~3ull;
    }
    std::snprintf(buf, sizeof buf, "],\"buffers\":[{\"byteLength\":%llu}]", (unsigned long long)bin);
    json += buf;
    json += ",\"materials\":[" + g.mats + "]";
    if (g.n_img) {
        json += ",\"images\":[" + g.images + "],\"textures\":[" + g.textures
              + "],\"samplers\":[{\"magFilter\":9729,\"minFilter\":9987,\"wrapS\":10497,\"wrapT\":10497}]";
    }
    json += "}";
    while (json.size() % 4) json += ' ';
    const uint64_t total = 12 + 8 + json.size() + 8 + bin;
    if (total > 0xFFFFFFFFull) {   // the header counts in 32 bits
        std::printf("[export] %.1f GB is more than a .glb can hold\n", total / 1e9);
        return false;
    }

    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    auto u32 = [&](uint32_t x) { std::fwrite(&x, 4, 1, f); };
    u32(0x46546C67u);   // "glTF"
    u32(2);
    u32((uint32_t)total);
    u32((uint32_t)json.size());
    u32(0x4E4F534Au);   // "JSON"
    std::fwrite(json.data(), 1, json.size(), f);
    u32((uint32_t)bin);
    u32(0x004E4942u);   // "BIN"
    for (const View& v : g.views) {
        v.write(f);
        const uint32_t zero = 0;
        std::fwrite(&zero, 1, (size_t)(((v.len + 3) & ~3ull) - v.len), f);
    }
    const bool ok = !std::ferror(f);   // a full disk
    return std::fclose(f) == 0 && ok;
}
