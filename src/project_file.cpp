#include "project_file.h"
#include "part_source.h"
#include <map>
#include "project_file_v1.h"
#include "uv_unwrap.h"
#include "recorder.h"
#include <fstream>
#include <cstdio>
#include <cstring>
#include <vector>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include "stb/stb_image.h"
#include "stb/stb_image_write.h"   // the implementation is in bake.cpp

// Current on-disk format. Bump VERSION whenever the v2 layout below changes;
// older versions are handled by their own decoupled reader modules (see
// project_file_v1.*) so legacy support can be deleted cleanly later.
static constexpr uint32_t MAGIC   = 0x4C534843; // "CHSL" little-endian
// v3 adds per-vertex paint colour after the mask in every mesh body (working +
// multires base). v2 files are still read by the same loader with has_color=false.
// v4: identical byte layout to v3; the version bump marks that multires disp
// layers are encoded under the CANONICAL (sorted-edge-key) midpoint numbering
// of loop_subdivide, which is platform-independent. v<=3 disp data used the
// stdlib hash-map iteration order of whatever platform saved the file.
// v5 appends the finest-level paint planes (colour count+data, mask
// count+data) to each locked multires body, after the disp layers — full
// paint/mask fidelity across levels survives save/load. The v3 base-colour
// field remains in the layout but is written empty (paint lives in the
// planes now). Older files load with empty planes; scene.cpp initialises
// them from the cached working surface (current-level fidelity).
// v6 appends the remesh-density field: per-vertex f32 in each mesh body and a
// finest-level density plane in each locked multires body (both count+data,
// empty when unpainted). Older files load with no field (= neutral 0.5).
// v7 stops writing data the loader throws away. Each mesh body now opens with
// a u8 `derived` flag: 1 means the positions and indices are omitted because
// the entity's locked multires stack regenerates them (scene.cpp cascades the
// stack over the loaded mesh, which never reads the incoming surface). Counts
// are still written either way. Independently, arrays whose every element is
// the neutral value are written as count 0 — an all-zero mask is exactly an
// absent mask, and an all-0.5 density field is exactly an absent one. Together
// these cut typical files by 45-73% losslessly. Older files are unaffected;
// old builds refuse v7 cleanly via the version check.
//
// Paint layers (2026-10-18) did NOT bump the version. A layered entity's colour slots
// still hold the blended picture, so any v7 reader shows it right, and the layers ride
// in an optional LAYR chunk written after the entity's ENTY. Readers that predate it
// skip the unknown chunk and load the flattened picture; this one swaps the layers
// back in (see write_layr_chunk). The chunk carries its own format byte for growth.
static constexpr uint32_t VERSION = 8;
// Copies (2027-01-02, part_source.h) are what 8 is for: a file with any in it says 8, so a build that doesn't know
// them says so instead of opening it with the copies gone. A file without one still says 7 and opens everywhere.
// Each shared mesh is written like an entity (ENTY, MLYR, its retopo) under an id from PART_ID_BASE up, and a COPY
// chunk per copy, after them all, names it: u8 format, u32 copy id, u32 place in the list, u32 shared mesh id,
// 12 f32 (3 rows of 4, part to world), u8 flags (1 = visible), u32 name length + bytes.
static constexpr uint32_t VERSION_NO_COPIES = 7;
static constexpr uint32_t PART_ID_BASE = 0xF0000000u;
static constexpr uint8_t  COPY_FORMAT = 1;
// What a mesh is for in a kitbash (2027-01-02): a ROLE chunk after everything else for each that cuts, sits on a host
// or has a mirror twin: u8 format, u32 id, u8 flags (1 = cut), u32 host id, u32 twin id. Skipped by older readers, so
// there a cutter shows as an ordinary mesh.
static constexpr uint8_t  ROLE_FORMAT = 1;
static constexpr uint8_t  LAYR_FORMAT = 1;
// Retopo (2026-10-23) didn't bump VERSION either: it's an optional RTPO chunk after
// the entities, skipped by readers that predate it (the sculpt loads, the retopo is
// just not there). Its own format byte is for growth: a reader takes formats up to
// its own and fills what an older one lacks with defaults. Format 2 (2026-10-25) adds
// the vertex mask; a format 1 file loads with nothing masked.
static constexpr uint8_t  RTPO_FORMAT = 2;
// UV mode's layout (2026-10-26) rides in its own optional RTUV chunk after RTPO, not in
// a format 3 RTPO: readers up to RTPO 2 refuse a newer RTPO format whole, and that would
// lose an older build its retopo just because the file also has UVs.
// Format 2 adds the seams' key (UvLayout::seam_key); a format 1 layout reads with 0.
// Format 3 adds the island names.
static constexpr uint8_t  RTUV_FORMAT = 3;
// UV seams, the same way: an optional RTSM chunk after RTPO. They're there whether or not
// anything has been unwrapped, so they don't ride in RTUV.
static constexpr uint8_t  RTSM_FORMAT = 1;
// The seams marked but not cut yet (2026-11-03) ride in an RTMK chunk of the same layout,
// so an older build, which skips it, keeps the cut seams and just loses the chalk.
// The mouth seam (2026-12-26) rides in RTMO, again the same: an older build keeps it as a UV seam.
// What's made inside the mouth (2026-12-26) is in RTMW after it: older builds skip that.
static constexpr uint8_t  RTMW_FORMAT = 1;
// Its island (2026-12-29) in RTMU after RTUV: just where it lies, the quads come from RTMW. RTUV
// holds the layout without it, so an older build still reads that.
static constexpr uint8_t  RTMU_FORMAT = 1;
static constexpr uint8_t  RTPN_FORMAT = 1;   // pinned islands (2026-12-31), after RTUV and RTMU
static constexpr uint8_t  RTSQ_FORMAT = 1;   // a mesh's Density and Floor for the packer (2027-01-02), after RTUV
static constexpr uint8_t  RTMP_FORMAT = 1;   // what's painted in it, after RTMW
// Mesh layers (2026-10-29), no VERSION bump either. MLYR after an entity's ENTY carries
// its name and eye. Retopo moved from the project to each mesh: an RTOW chunk (u32
// entity id) heads each mesh's RTPO / RTSM / RTUV group. A file without RTOW (older)
// gives its one retopo to the active mesh. The active mesh's group is written last, so
// a reader that predates RTOW (each RTPO replaces the last) ends up with that one.
static constexpr uint8_t  MLYR_FORMAT = 1;
// Bakes (2026-12-29), again no VERSION bump: a BAKE chunk each after every retopo, naming the
// meshes that share it. Only the maps are in it, the lows they're on are in the RTPO / RTUV.
static constexpr uint8_t  BAKE_FORMAT = 1;

// Textured meshes (2026-10-31, an imported glTF), no VERSION bump: an optional MTEX after
// the entity's MLYR. The UVs are the base level's (the stack's base when locked, else the
// mesh's): every level above is derived from them on the load cascade. The image is its
// file's own bytes, decoded on load exactly as on import. Readers that predate MTEX load
// the sculpt untextured.
static constexpr uint8_t  MTEX_FORMAT = 1;
// A normal map, optional after the MTEX it shares its UVs with (2026-11-04): MNRM, u32 entity
// id, u8 format, u32 name length + bytes, u32 image byte count + bytes, u32 float count +
// map_pos, u32 float count + map_norm. A reader that predates it just skips the chunk.
static constexpr uint8_t  MNRM_FORMAT = 1;
// Which triangles pair up into quads (2026-12-05): QUAD, u32 entity id, u8 format, u32 triangle count, then 2 bits
// per triangle, 4 to a byte, low bits first: 0-2 = the edge that is the quad's hidden diagonal, 3 = a lone triangle.
// The working mesh's triangles. Without it a Patch Layout result reloads as plain triangles, and quad tools refuse
// it. A reader that predates it skips the chunk.
static constexpr uint8_t  QUAD_FORMAT = 1;

struct ChunkHeader {
    char     tag[4];
    uint32_t size;
};

// ------------------------------------------------------------------ writing --

static bool write_raw(std::ofstream& f, const void* data, size_t n) {
    f.write(reinterpret_cast<const char*>(data), (std::streamsize)n);
    return f.good();
}
static bool write_u32(std::ofstream& f, uint32_t v) { return write_raw(f, &v, 4); }
static bool write_i32(std::ofstream& f, int32_t v)  { return write_raw(f, &v, 4); }
static bool write_u8(std::ofstream& f, uint8_t v)   { return write_raw(f, &v, 1); }
static bool write_floats(std::ofstream& f, const float* p, size_t n) {
    return write_raw(f, p, n * sizeof(float));
}

static void write_chunk_begin(std::ofstream& f, const char tag[4], std::streampos& size_pos) {
    f.write(tag, 4);
    size_pos = f.tellp();
    uint32_t placeholder = 0;
    f.write(reinterpret_cast<const char*>(&placeholder), 4);
}
static void write_chunk_end(std::ofstream& f, std::streampos size_pos) {
    auto end = f.tellp();
    uint32_t size = (uint32_t)(end - size_pos - 4);
    f.seekp(size_pos);
    f.write(reinterpret_cast<const char*>(&size), 4);
    f.seekp(end);
}

// v7: an array every element of which is the field's neutral value carries no
// information — the loader treats absent and neutral identically — so it is
// written as count 0. Exact compare, no epsilon: we wrote these values.
static bool all_equal(const std::vector<float>& a, float v) {
    for (float x : a) if (x != v) return false;
    return true;
}

// Mesh / multires *bodies*: the raw field layout with no chunk header, so they
// can be inlined inside an ENTY payload (and reused field-for-field by the v1
// reader's expectations).
//
// v7: `derived` omits the positions and indices — set only when the entity's
// multires stack is locked, in which case scene.cpp regenerates the surface by
// cascading that stack and the stored copy would be dropped on the floor.
// `may_drop_mask` gates the blank-mask elision (see write_enty_chunk).
// A layered entity saves its COMPOSITE in every colour slot, so a reader that doesn't
// know LAYR still shows the right picture (as one flattened layer). The layers
// themselves, and the active layer's own pixels for these same three slots, go in the
// LAYR chunk. Every colour array here is a prefix of one vertex numbering (working
// level, base cage, finest plane), so one stack composites them all.
static const std::vector<uint32_t>& paint_for_file(const PaintLayerStack& layers,
                                                   const std::vector<uint32_t>& act,
                                                   std::vector<uint32_t>& scratch) {
    if (layers.empty() || act.empty()) return act;
    scratch.resize(act.size());
    paint_composite(layers, act, (uint32_t)act.size(), scratch.data());
    return scratch;
}

static void write_mesh_body(std::ofstream& f, const Mesh& m, bool derived,
                            bool may_drop_mask) {
    write_u8(f, derived ? 1 : 0);
    write_u32(f, m.vertex_count());
    write_u32(f, m.tri_count());
    if (!derived) {
        write_floats(f, m.pos_x.data(), m.vertex_count());
        write_floats(f, m.pos_y.data(), m.vertex_count());
        write_floats(f, m.pos_z.data(), m.vertex_count());
        write_raw(f, m.indices.data(), m.indices.size() * sizeof(uint32_t));
    }
    uint32_t mc = (uint32_t)m.mask.size();
    if (may_drop_mask && all_equal(m.mask, 0.0f)) mc = 0;
    write_u32(f, mc);
    if (mc > 0) write_floats(f, m.mask.data(), mc);
    // v3: packed-RGBA8 paint colour (count then data, empty when unpainted).
    // Never elided: "unpainted" and "painted white" are not the same thing to
    // every consumer (matcap tinting), and the measured files show no gain.
    std::vector<uint32_t> flat;
    const std::vector<uint32_t>& col = paint_for_file(m.paint_layers, m.color, flat);
    uint32_t cc = (uint32_t)col.size();
    write_u32(f, cc);
    if (cc > 0) write_raw(f, col.data(), cc * sizeof(uint32_t));
    // v6: remesh-density field (count then data, empty when unpainted).
    // Neutral is 0.5, not 0 — an all-zero density field is real paint.
    uint32_t dc = (uint32_t)m.density.size();
    if (all_equal(m.density, 0.5f)) dc = 0;
    write_u32(f, dc);
    if (dc > 0) write_floats(f, m.density.data(), dc);
}

static void write_multires_body(std::ofstream& f, const MultiresStack& s,
                                const PaintLayerStack& layers) {
    std::vector<uint32_t> flat;
    write_u8(f, s.locked ? 1 : 0);
    if (!s.locked) return;
    write_i32(f, s.base_level);
    write_i32(f, s.current_level);
    write_u32(f, s.base.vertex_count());
    write_u32(f, s.base.tri_count());
    write_floats(f, s.base.pos_x.data(), s.base.vertex_count());
    write_floats(f, s.base.pos_y.data(), s.base.vertex_count());
    write_floats(f, s.base.pos_z.data(), s.base.vertex_count());
    write_raw(f, s.base.indices.data(), s.base.indices.size() * sizeof(uint32_t));
    // v3: base-cage paint colour (count then data), so level switches after a
    // load re-derive painted colour up the cascade. Empty when unpainted.
    const std::vector<uint32_t>& bcol = paint_for_file(layers, s.base.color, flat);
    uint32_t bcc = (uint32_t)bcol.size();
    write_u32(f, bcc);
    if (bcc > 0) write_raw(f, bcol.data(), bcc * sizeof(uint32_t));
    uint32_t num_layers = (uint32_t)s.disp.size();
    write_u32(f, num_layers);
    for (uint32_t k = 0; k < num_layers; k++) {
        uint32_t nv = (uint32_t)s.disp[k].size();
        write_u32(f, nv);
        if (nv > 0)
            write_raw(f, s.disp[k].data(), nv * sizeof(Vec3));
    }
    // v5: finest-level paint planes (count then data, empty when unused).
    const std::vector<uint32_t>& pcol = paint_for_file(layers, s.color, flat);
    uint32_t pcc = (uint32_t)pcol.size();
    write_u32(f, pcc);
    if (pcc > 0) write_raw(f, pcol.data(), pcc * sizeof(uint32_t));
    // v7: a fully-zero mask plane is an unmasked plane — write nothing. Load
    // rebuilds an all-zero plane from the working mesh (or leaves it empty,
    // which cascades to the same unmasked surface).
    uint32_t pmc = (uint32_t)s.mask.size();
    if (all_equal(s.mask, 0.0f)) pmc = 0;
    write_u32(f, pmc);
    if (pmc > 0) write_floats(f, s.mask.data(), pmc);
    // v6: finest-level density plane. v7: elided when uniformly neutral.
    uint32_t pdc = (uint32_t)s.density.size();
    if (all_equal(s.density, 0.5f)) pdc = 0;
    write_u32(f, pdc);
    if (pdc > 0) write_floats(f, s.density.data(), pdc);
}

static void write_camr_chunk(std::ofstream& f, const Camera& c) {
    std::streampos sp;
    write_chunk_begin(f, "CAMR", sp);
    float buf[7] = { c.target.x, c.target.y, c.target.z,
                     c.distance, c.yaw, c.pitch, c.fov };
    write_raw(f, buf, sizeof(buf));
    write_chunk_end(f, sp);
}

static void write_opts_chunk(std::ofstream& f, bool mirror_x, int subdiv_level) {
    std::streampos sp;
    write_chunk_begin(f, "OPTS", sp);
    write_u8(f, mirror_x ? 1 : 0);
    write_i32(f, subdiv_level);
    write_chunk_end(f, sp);
}

static void write_scen_chunk(std::ofstream& f, const ProjectData& d) {
    std::streampos sp;
    write_chunk_begin(f, "SCEN", sp);
    write_u32(f, d.active_id);
    write_u32(f, d.next_id);
    write_u8(f, d.mirror_use_topology ? 1 : 0);
    write_u32(f, (uint32_t)d.selected_ids.size());
    for (uint32_t id : d.selected_ids) write_u32(f, id);
    write_chunk_end(f, sp);
}

static void write_enty_chunk(std::ofstream& f, const EntityRecord& e) {
    std::streampos sp;
    write_chunk_begin(f, "ENTY", sp);
    write_u32(f, e.id);
    write_u32(f, e.subdiv_level);
    // A blank working mask may only be dropped when the finest-level mask
    // plane is blank too. On load an *absent* working mask means "mask
    // cleared" to multires_sync_paint, which wipes the whole plane; an
    // all-zero array that is present folds in as a no-op diff and leaves the
    // plane alone. The difference is real: masking a region finer than the
    // coarse vertex spacing, then switching down a level, leaves an all-zero
    // working mask over a plane that still holds the mask up top.
    const bool may_drop_mask = all_equal(e.multires.mask, 0.0f);
    write_mesh_body(f, e.mesh, e.multires.locked, may_drop_mask);
    write_multires_body(f, e.multires, e.mesh.paint_layers);
    write_chunk_end(f, sp);
}

// One layer's pixels: u8 dense, u32 vcount, u32 n, [n ids if packed], n rgba.
// vcount 0 = an empty array (unpainted), which is not the same as all-zero.
// `empty_slot` (the active layer) writes the flags with no pixels: they're elsewhere.
static void write_layer_pixels(std::ofstream& f, const PaintLayer& L, bool empty_slot = false) {
    const uint32_t n = empty_slot ? 0u : (uint32_t)L.rgba.size();
    write_u8(f, L.dense ? 1 : 0);
    write_u32(f, L.vcount);
    write_u32(f, n);
    if (n && !L.dense) write_raw(f, L.ids.data(), n * sizeof(uint32_t));
    if (n)             write_raw(f, L.rgba.data(), n * sizeof(uint32_t));
}

// A dense colour array, packed on the way out when that's smaller (paint is usually
// sparse on an upper layer). Packing only drops zero-alpha entries, which premultiplied
// paint makes all-zero, so unpacking gives back the same array.
static void write_dense_pixels(std::ofstream& f, const std::vector<uint32_t>& a) {
    PaintLayer L;
    L.dense  = true;
    L.vcount = (uint32_t)a.size();
    L.rgba   = a;
    paint_layer_pack(L);
    write_layer_pixels(f, L);
}

// LAYR: u32 entity id, u8 format, i32 active, u32 next_id, u32 layer count, then per
// layer (bottom first) u32 id, u32 name length + bytes, u8 visible, f32 opacity,
// u8 mode, u8 clip, pixels. The active layer's stack slot is empty by design (its
// pixels live in the colour arrays), so it's written empty and followed, after the
// last layer, by the active layer's raw pixels for the three colour slots the ENTY
// body filled with the composite: working mesh, finest plane, base cage.
static void write_layr_chunk(std::ofstream& f, const EntityRecord& e) {
    const PaintLayerStack& s = e.mesh.paint_layers;
    std::streampos sp;
    write_chunk_begin(f, "LAYR", sp);
    write_u32(f, e.id);
    write_u8(f, LAYR_FORMAT);
    write_i32(f, s.active);
    write_u32(f, s.next_id);
    write_u32(f, (uint32_t)s.layers.size());
    for (int i = 0; i < (int)s.layers.size(); i++) {
        const PaintLayer& L = s.layers[i];
        write_u32(f, L.id);
        write_u32(f, (uint32_t)L.name.size());
        write_raw(f, L.name.data(), L.name.size());
        write_u8(f, L.visible ? 1 : 0);
        write_raw(f, &L.opacity, 4);
        write_u8(f, (uint8_t)L.mode);
        write_u8(f, L.clip ? 1 : 0);
        write_layer_pixels(f, L, i == s.active);
    }
    write_dense_pixels(f, e.mesh.color);
    write_dense_pixels(f, e.multires.color);
    write_dense_pixels(f, e.multires.base.color);
    write_chunk_end(f, sp);
}

// RTPO: u8 format, u32 next_id, u8 built, then the strokes and the result.
// Stroke: u32 id, u32 name length + bytes, u8 flags (1 closed, 2 visible, 4 frozen),
// i32 rings, f32 density, f32 width, u32 point count, then xyz points, xyz normals,
// half widths. Result: u32 vertex count, xyz positions, xyz normals, u32 owner and u32
// mirror twin per vertex; u32 face count, u32 face_off (count + 1), u32 corner count +
// corners, u32 owner per face; (format 2) f32 mask per vertex. Edges, neighbours, outlines and holes are derived: the
// loader works them out again. The built faces are saved as they are, never re-derived
// from the strokes, so a later change to Build can't change an old file's low-poly.
static void write_vec3s(std::ofstream& f, const std::vector<Vec3>& v) {
    for (const Vec3& p : v) { write_raw(f, &p.x, 4); write_raw(f, &p.y, 4); write_raw(f, &p.z, 4); }
}
static void write_u32s(std::ofstream& f, const std::vector<uint32_t>& v) {
    if (!v.empty()) write_raw(f, v.data(), v.size() * 4);
}
static void write_rtpo_chunk(std::ofstream& f, const RetopoSnapshot& r) {
    std::streampos sp;
    write_chunk_begin(f, "RTPO", sp);
    write_u8(f, RTPO_FORMAT);
    write_u32(f, r.next_id);
    write_u8(f, r.built ? 1 : 0);
    write_u32(f, (uint32_t)r.strokes.size());
    for (const RetopoStroke& s : r.strokes) {
        write_u32(f, s.id);
        write_u32(f, (uint32_t)s.name.size());
        write_raw(f, s.name.data(), s.name.size());
        write_u8(f, (s.closed ? 1 : 0) | (s.visible ? 2 : 0) | (s.frozen ? 4 : 0));
        write_i32(f, s.rings);
        write_raw(f, &s.density, 4);
        write_raw(f, &s.width, 4);
        const size_t n = std::min({s.pts.size(), s.nrm.size(), s.half_w.size()});
        write_u32(f, (uint32_t)n);
        for (size_t i = 0; i < n; i++) { write_raw(f, &s.pts[i].x, 4); write_raw(f, &s.pts[i].y, 4); write_raw(f, &s.pts[i].z, 4); }
        for (size_t i = 0; i < n; i++) { write_raw(f, &s.nrm[i].x, 4); write_raw(f, &s.nrm[i].y, 4); write_raw(f, &s.nrm[i].z, 4); }
        write_floats(f, s.half_w.data(), n);
    }
    const RetopoMesh& m = r.result;
    write_u32(f, (uint32_t)m.v.size());
    write_vec3s(f, m.v);
    write_vec3s(f, m.n);
    write_u32s(f, m.v_owner);
    write_u32s(f, m.mirror);
    write_u32(f, m.face_count());
    write_u32s(f, m.face_off);
    write_u32(f, (uint32_t)m.faces.size());
    write_u32s(f, m.faces);
    write_u32s(f, m.face_owner);
    for (uint32_t i = 0; i < (uint32_t)m.v.size(); i++) { const float k = m.mask_at(i); write_raw(f, &k, 4); }
    write_chunk_end(f, sp);
}

// RTMP: u8 format, u32 size, then the bumps and the colours, each u32 byte count + a PNG (0 = none). The
// bumps' 16 bits are its two channels, high byte first.
static void write_rtmp_chunk(std::ofstream& f, const MouthPaint& p) {
    if (p.empty()) return;
    const int N = MouthPaint::N;
    std::streampos sp;
    write_chunk_begin(f, "RTMP", sp);
    write_u8(f, RTMP_FORMAT);
    write_u32(f, (uint32_t)N);
    std::vector<uint8_t> px, png;
    auto put = [&](int comp) {
        png.clear();
        if (!px.empty()) stbi_write_png_to_func([](void* c, void* d, int n) {
            auto& o = *(std::vector<uint8_t>*)c;
            o.insert(o.end(), (uint8_t*)d, (uint8_t*)d + n);
        }, &png, N, N, comp, px.data(), N * comp);
        write_u32(f, (uint32_t)png.size());
        write_raw(f, png.data(), png.size());
        px.clear();
    };
    if (p.bump) for (const auto& s : p.bump.strip) for (int16_t h : *s) { px.push_back((uint8_t)((uint16_t)h >> 8)); px.push_back((uint8_t)(h & 255)); }
    put(2);
    if (p.color) for (const auto& s : p.color.strip) for (uint32_t c : *s) for (int k = 0; k < 24; k += 8) px.push_back((uint8_t)(c >> k));
    put(3);
    write_chunk_end(f, sp);
}

// RTUV: u8 format, u64 topology key, u32 islands, f32 used, u32 corner count, then u,v
// per corner (RTPO's corner order), u32 island per face, u64 seam key (v2), then u32 name
// count and each name as u32 length + bytes (v3). Only written with an RTPO
// whose result it was made for; the loader drops it if the counts don't match.
static void write_rtuv_chunk(std::ofstream& f, const RetopoSnapshot& s) {
    struct { UvLayout uv; } r{s.uv};
    uv_mouth_drop(r.uv);
    std::streampos sp;
    write_chunk_begin(f, "RTUV", sp);
    write_u8(f, RTUV_FORMAT);
    write_raw(f, &r.uv.key, 8);
    write_u32(f, r.uv.charts);
    write_raw(f, &r.uv.used, 4);
    write_u32(f, (uint32_t)(r.uv.uv.size() / 2));
    write_floats(f, r.uv.uv.data(), r.uv.uv.size());
    write_u32s(f, r.uv.face_chart);
    write_raw(f, &r.uv.seam_key, 8);
    write_u32(f, (uint32_t)r.uv.names.size());
    for (const std::string& n : r.uv.names) {
        write_u32(f, (uint32_t)n.size());
        write_raw(f, n.data(), n.size());
    }
    write_chunk_end(f, sp);
}

// RTSM: u8 format, u32 seam count, then 2 u32 vertex ids per seam (RTPO's numbering).
// RTMK: the same, for the marks. RTMO: for the mouth seam.
static void write_rtsm_chunk(std::ofstream& f, const char* tag, const std::vector<uint32_t>& ids) {
    std::streampos sp;
    write_chunk_begin(f, tag, sp);
    write_u8(f, RTSM_FORMAT);
    write_u32(f, (uint32_t)(ids.size() / 2));
    write_u32s(f, ids);
    write_chunk_end(f, sp);
}

// RTMW: u8 format, u32 at, u32 middle, u32 columns, f32 depth, u32 loop count + f32 each, u32 move
// count, then per move u32 vertex, i32 row, f32 du, f32 dv (MouthWork; vertices in RTPO's numbering).
static void write_rtmw_chunk(std::ofstream& f, const MouthWork& w) {
    if (w.middle == ~0u && w.loops.empty()) return;
    std::streampos sp;
    write_chunk_begin(f, "RTMW", sp);
    write_u8(f, RTMW_FORMAT);
    write_u32(f, w.at);
    write_u32(f, w.middle);
    write_u32(f, (uint32_t)w.columns);
    write_raw(f, &w.depth, 4);
    write_u32(f, (uint32_t)w.loops.size());
    write_floats(f, w.loops.data(), w.loops.size());
    write_u32(f, (uint32_t)w.moves.size());
    for (const MouthWork::Move& m : w.moves) {
        write_u32(f, m.v);
        write_i32(f, m.row);
        write_raw(f, &m.du, 4);
        write_raw(f, &m.dv, 4);
    }
    write_chunk_end(f, sp);
}

// MTEX: u32 entity id, u8 format, u32 name length + bytes, u32 image byte count + bytes,
// u32 UV float count (2 per index of the base mesh) + floats, then the panel's Texture
// row: u8 visible, f32 opacity.
static const Mesh& mtex_source(const EntityRecord& e) {
    return e.multires.locked ? e.multires.base : e.mesh;
}

// A texture with no file bytes of its own (made by a merge): PNG, lossless. Seconds
// for a 4K image, so it's done on the first save only and kept (see MeshTexture).
static void encode_png(const MeshTexture& t) {
    auto t0 = std::chrono::steady_clock::now();
    stbi_write_png_to_func([](void* ctx, void* data, int size) {
        auto* out = (std::vector<uint8_t>*)ctx;
        out->insert(out->end(), (uint8_t*)data, (uint8_t*)data + size);
    }, &t.encoded, t.w, t.h, 4, t.rgba.data(), t.w * 4);
    std::printf("[save] texture %dx%d encoded as PNG: %.1f MB (%.0f ms)\n", t.w, t.h,
                t.encoded.size() / 1e6,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

static void write_mtex_chunk(std::ofstream& f, const EntityRecord& e) {
    const Mesh& m = mtex_source(e);
    const MeshTexture& t = *m.texture;
    std::streampos sp;
    write_chunk_begin(f, "MTEX", sp);
    write_u32(f, e.id);
    write_u8(f, MTEX_FORMAT);
    write_u32(f, (uint32_t)t.name.size());
    if (!t.name.empty()) write_raw(f, t.name.data(), t.name.size());
    write_u32(f, (uint32_t)t.encoded.size());
    write_raw(f, t.encoded.data(), t.encoded.size());
    write_u32(f, (uint32_t)m.uv.size());
    write_raw(f, m.uv.data(), m.uv.size() * sizeof(float));
    write_u8(f, e.mesh.paint_layers.tex_visible ? 1 : 0);
    write_raw(f, &e.mesh.paint_layers.tex_opacity, 4);
    write_chunk_end(f, sp);
}

static void write_mnrm_chunk(std::ofstream& f, const EntityRecord& e) {
    const Mesh& m = mtex_source(e);
    const MeshTexture& t = *m.normal_map;
    std::streampos sp;
    write_chunk_begin(f, "MNRM", sp);
    write_u32(f, e.id);
    write_u8(f, MNRM_FORMAT);
    write_u32(f, (uint32_t)t.name.size());
    if (!t.name.empty()) write_raw(f, t.name.data(), t.name.size());
    write_u32(f, (uint32_t)t.encoded.size());
    write_raw(f, t.encoded.data(), t.encoded.size());
    write_u32(f, (uint32_t)m.map_pos.size());
    write_raw(f, m.map_pos.data(), m.map_pos.size() * sizeof(float));
    write_u32(f, (uint32_t)m.map_norm.size());
    write_raw(f, m.map_norm.data(), m.map_norm.size() * sizeof(float));
    write_chunk_end(f, sp);
}

static void write_quad_chunk(std::ofstream& f, const EntityRecord& e) {
    const Mesh& m = e.mesh;
    const uint32_t tc = m.tri_count();
    std::vector<uint8_t> packed((tc + 3) / 4, 0);
    for (uint32_t t = 0; t < tc; ++t) {
        const uint8_t k = m.quad_diag[t] > 2 ? 3 : m.quad_diag[t];
        packed[t >> 2] |= uint8_t(k << ((t & 3) * 2));
    }
    std::streampos sp;
    write_chunk_begin(f, "QUAD", sp);
    write_u32(f, e.id);
    write_u8(f, QUAD_FORMAT);
    write_u32(f, tc);
    write_raw(f, packed.data(), packed.size());
    write_chunk_end(f, sp);
}

// MLYR: u32 entity id, u8 format, u32 name length + bytes, u8 flags (1 = visible).
static void write_copy_chunk(std::ofstream& f, const EntityRecord& e, uint32_t at, uint32_t part_id) {
    std::streampos sp;
    write_chunk_begin(f, "COPY", sp);
    write_u8(f, COPY_FORMAT);
    write_u32(f, e.id);
    write_u32(f, at);
    write_u32(f, part_id);
    write_floats(f, e.part_m, 12);
    write_u8(f, e.visible ? 1 : 0);
    write_u32(f, (uint32_t)e.name.size());
    if (!e.name.empty()) write_raw(f, e.name.data(), e.name.size());
    write_chunk_end(f, sp);
}

static void write_mlyr_chunk(std::ofstream& f, const EntityRecord& e) {
    std::streampos sp;
    write_chunk_begin(f, "MLYR", sp);
    write_u32(f, e.id);
    write_u8(f, MLYR_FORMAT);
    write_u32(f, (uint32_t)e.name.size());
    if (!e.name.empty()) write_raw(f, e.name.data(), e.name.size());
    write_u8(f, e.visible ? 1 : 0);
    write_chunk_end(f, sp);
}

// RTMU: u8 format, 6 f32 (uv_mouth_place), u32 name length + bytes, u32 corner count + u,v each (the
// exact ones, or a kept bake would read as out of date by a last digit).
static void write_rtmu_chunk(std::ofstream& f, const UvLayout& L) {
    float m[6];
    if (!uv_mouth_place(L, m)) return;
    const std::string name = L.names.size() == L.charts ? L.names.back() : std::string();
    std::streampos sp;
    write_chunk_begin(f, "RTMU", sp);
    write_u8(f, RTMU_FORMAT);
    write_floats(f, m, 6);
    write_u32(f, (uint32_t)name.size());
    write_raw(f, name.data(), name.size());
    const uint32_t nc = L.mouth_faces * 4;
    write_u32(f, nc);
    write_floats(f, L.uv.data() + L.uv.size() - nc * (size_t)2, nc * (size_t)2);
    write_chunk_end(f, sp);
}

// RTPN: u8 format, u32 island count (the mouth's too), u8 each: 1 = pinned. Only when one is.
static void write_rtpn_chunk(std::ofstream& f, const UvLayout& L) {
    if (!L.pin_count()) return;
    std::streampos sp;
    write_chunk_begin(f, "RTPN", sp);
    write_u8(f, RTPN_FORMAT);
    write_u32(f, L.charts);
    for (uint32_t c = 0; c < L.charts; c++) write_u8(f, L.pinned(c));
    write_chunk_end(f, sp);
}

// RTSQ: u8 format, f32 density, u32 floor (pixels), u8 1 = set since the last pack. Only when it isn't the default.
static void write_rtsq_chunk(std::ofstream& f, const UvSquare& q) {
    if (q.is_default()) return;
    std::streampos sp;
    write_chunk_begin(f, "RTSQ", sp);
    write_u8(f, RTSQ_FORMAT);
    write_raw(f, &q.density, 4);
    write_u32(f, (uint32_t)q.floor_px);
    write_u8(f, q.stale);
    write_chunk_end(f, sp);
}

// BAKE: u8 format, u32 size, u8 flags (1 normal, 2 colour, 4 Color ID, 8 green down), f32 reach, f32 missed,
// f32 overlap, f32 ms, u32 sculpt triangles, u32 mesh count + their ids, then per map: u32 length + its PNG.
static void write_bake_chunk(std::ofstream& f, const BakeResult& r, const std::vector<uint32_t>& ids) {
    const bool has[3] = {r.has_normal, r.has_color, r.has_id};
    for (int m = 0; m < 3; m++) if (has[m] && bake_png(r, m).empty()) return;
    std::streampos sp;
    write_chunk_begin(f, "BAKE", sp);
    write_u8(f, BAKE_FORMAT);
    write_u32(f, (uint32_t)r.res);
    write_u8(f, (uint8_t)((r.has_normal ? 1 : 0) | (r.has_color ? 2 : 0) | (r.has_id ? 4 : 0) | (r.flip_green ? 8 : 0)));
    const float n[4] = {r.reach, r.missed, r.overlap, (float)r.ms};
    write_floats(f, n, 4);
    write_u32(f, r.high_tris);
    write_u32(f, (uint32_t)ids.size());
    write_u32s(f, ids);
    for (int m = 0; m < 3; m++) {
        if (!has[m]) continue;
        const std::vector<uint8_t>& png = bake_png(r, m);
        write_u32(f, (uint32_t)png.size());
        write_raw(f, png.data(), png.size());
    }
    write_chunk_end(f, sp);
}

SaveResult save_project(const char* path, const ProjectData& data) {
    if (!recorder::may_write(path)) return SaveResult::OK;   // a replay "saves" without touching the user's file
    std::ofstream f(path, std::ios::binary);
    if (!f.is_open()) return SaveResult::ERR_OPEN;

    write_raw(f, &MAGIC, 4);
    // The shared meshes behind the copies, each once, in the order the copies name them.
    std::vector<EntityRecord> parts;
    std::vector<const PartSource*> part_of;
    for (const EntityRecord& e : data.entities)
        if (e.part && std::find(part_of.begin(), part_of.end(), e.part.get()) == part_of.end()) {
            part_of.push_back(e.part.get());
            parts.push_back(e.part->rec);
            parts.back().id = PART_ID_BASE + (uint32_t)parts.size() - 1;
        }
    write_raw(f, parts.empty() ? &VERSION_NO_COPIES : &VERSION, 4);

    write_camr_chunk(f, data.camera);
    write_opts_chunk(f, data.mirror_x, data.subdiv_level);
    write_scen_chunk(f, data);
    auto write_entity = [&](const EntityRecord& e) {
        write_enty_chunk(f, e);
        if (!e.mesh.paint_layers.empty()) write_layr_chunk(f, e);
        write_mlyr_chunk(f, e);
        if (!e.mesh.quad_diag.empty() && e.mesh.quad_diag.size() == e.mesh.tri_count()) write_quad_chunk(f, e);
        const Mesh& tm = mtex_source(e);
        if (tm.texture && tm.has_uv()) {
            if (tm.texture->encoded.empty()) encode_png(*tm.texture);
            if (!tm.texture->encoded.empty()) write_mtex_chunk(f, e);
            if (tm.normal_map && tm.normal_map->encoded.empty()) encode_png(*tm.normal_map);
            if (tm.normal_map && !tm.normal_map->encoded.empty()) write_mnrm_chunk(f, e);
        }
    };
    for (const EntityRecord& e : data.entities) if (!e.part) write_entity(e);
    for (const EntityRecord& e : parts) write_entity(e);
    auto write_retopo = [&](const EntityRecord& e) {
        const RetopoSnapshot& r = e.retopo;
        if (r.strokes.empty() && r.result.face_count() == 0) return;
        std::streampos sp;
        write_chunk_begin(f, "RTOW", sp);
        write_u32(f, e.id);
        write_chunk_end(f, sp);
        write_rtpo_chunk(f, r);
        if (r.result.face_count() > 0 && !r.result.seams.empty()) write_rtsm_chunk(f, "RTSM", r.result.seams);
        if (r.result.face_count() > 0 && !r.result.marks.empty()) write_rtsm_chunk(f, "RTMK", r.result.marks);
        if (r.result.face_count() > 0 && !r.result.mouth.empty()) write_rtsm_chunk(f, "RTMO", r.result.mouth);
        if (r.result.face_count() > 0 && !r.result.mouth.empty()) { write_rtmw_chunk(f, r.result.mouth_work); write_rtmp_chunk(f, r.result.mouth_work.paint); }
        if (!r.uv.empty() && r.uv.fits(r.result)) { write_rtuv_chunk(f, r); write_rtmu_chunk(f, r.uv); write_rtpn_chunk(f, r.uv); }
        write_rtsq_chunk(f, r.uv.square);
    };
    for (const EntityRecord& e : parts) write_retopo(e);
    for (const EntityRecord& e : data.entities) if (e.id != data.active_id) write_retopo(e);
    for (const EntityRecord& e : data.entities) if (e.id == data.active_id) write_retopo(e);
    std::vector<const BakeResult*> baked;   // an atlas goes in once
    for (const EntityRecord& e : data.entities) {
        if (!e.bake || std::find(baked.begin(), baked.end(), e.bake.get()) != baked.end()) continue;
        baked.push_back(e.bake.get());
        std::vector<uint32_t> ids;   // in the bake's order
        for (const BakeResult::Part& p : e.bake->parts)
            for (const EntityRecord& o : data.entities) if (o.id == p.id && o.bake == e.bake) ids.push_back(p.id);
        if (!ids.empty()) write_bake_chunk(f, *e.bake, ids);
    }
    for (size_t i = 0; i < data.entities.size(); i++) {
        const EntityRecord& e = data.entities[i];
        if (!e.part) continue;
        const size_t k = std::find(part_of.begin(), part_of.end(), e.part.get()) - part_of.begin();
        write_copy_chunk(f, e, (uint32_t)i, PART_ID_BASE + (uint32_t)k);
    }
    for (const EntityRecord& e : data.entities) {
        if (!e.cut && !e.host && !e.twin) continue;
        std::streampos sp;
        write_chunk_begin(f, "ROLE", sp);
        write_u8(f, ROLE_FORMAT);
        write_u32(f, e.id);
        write_u8(f, e.cut ? 1 : 0);
        write_u32(f, e.host);
        write_u32(f, e.twin);
        write_chunk_end(f, sp);
    }

    // Flush and close before judging: the last buffered block only hits the disk here,
    // and a full disk shows up then, not at the last write call.
    f.flush();
    if (!f.good()) return SaveResult::ERR_WRITE;
    f.close();
    if (f.fail()) return SaveResult::ERR_WRITE;
    return SaveResult::OK;
}

// ------------------------------------------------------------------ reading --

class ChunkReader {
    const char* p;
    const char* end;
public:
    ChunkReader(const std::vector<char>& buf)
        : p(buf.data()), end(buf.data() + buf.size()) {}

    size_t remaining() const { return (size_t)(end - p); }

    bool read_raw(void* dst, size_t n) {
        if (remaining() < n) return false;
        std::memcpy(dst, p, n);
        p += n;
        return true;
    }
    bool read_u32(uint32_t& v) { return read_raw(&v, 4); }
    bool read_i32(int32_t& v)  { return read_raw(&v, 4); }
    bool read_u8(uint8_t& v)   { return read_raw(&v, 1); }

    bool read_float_vec(std::vector<float>& out, size_t n) {
        out.resize(n);
        return n == 0 || read_raw(out.data(), n * sizeof(float));
    }
    bool read_u32_vec(std::vector<uint32_t>& out, size_t n) {
        out.resize(n);
        return n == 0 || read_raw(out.data(), n * sizeof(uint32_t));
    }
};

// v7+ writes a leading `derived` byte (has_derived); when set, the surface is
// absent from the stream and the caller must regenerate it from the multires
// stack. `stored_vc` reports the vertex count the writer recorded — the only
// cross-check left on a derived body.
static bool read_mesh_body(ChunkReader& r, Mesh& m, bool has_color, bool has_density,
                           bool has_derived, bool& derived, uint32_t& stored_vc) {
    derived = false;
    if (has_derived) {
        uint8_t d;
        if (!r.read_u8(d)) return false;
        derived = (d != 0);
    }
    uint32_t vc, tc;
    if (!r.read_u32(vc) || !r.read_u32(tc)) return false;
    stored_vc = vc;
    if (derived) {
        // Leave the surface empty rather than zero-filling it: cascade_to_level
        // overwrites these arrays wholesale, vertex_count() reads pos_x.size(),
        // and a phantom-sized mesh would only hide bugs and waste RAM.
        m.pos_x.clear(); m.pos_y.clear(); m.pos_z.clear();
        m.indices.clear();
    } else {
        if (!r.read_float_vec(m.pos_x, vc)) return false;
        if (!r.read_float_vec(m.pos_y, vc)) return false;
        if (!r.read_float_vec(m.pos_z, vc)) return false;
        if (!r.read_u32_vec(m.indices, (size_t)tc * 3)) return false;
    }
    uint32_t mc;
    if (!r.read_u32(mc)) return false;
    if (mc > 0) {
        if (!r.read_float_vec(m.mask, mc)) return false;
    } else {
        m.mask.clear();
    }
    m.color.clear();
    if (has_color) {
        uint32_t cc;
        if (!r.read_u32(cc)) return false;
        if (cc > 0 && !r.read_u32_vec(m.color, cc)) return false;
    }
    m.density.clear();
    if (has_density) {
        uint32_t dc;
        if (!r.read_u32(dc)) return false;
        if (dc > 0 && !r.read_float_vec(m.density, dc)) return false;
    }
    const uint32_t nv = derived ? 0u : vc;
    m.norm_x.resize(nv, 0.0f); m.norm_y.resize(nv, 0.0f); m.norm_z.resize(nv, 0.0f);
    m.mirror_x_map.clear();
    m.vert_tri_offset.clear(); m.vert_tri_list.clear();
    return true;
}

static bool read_multires_body(ChunkReader& r, MultiresStack& s, bool has_color,
                               bool has_planes, bool has_density) {
    uint8_t locked_byte;
    if (!r.read_u8(locked_byte)) return false;
    s.locked = (locked_byte != 0);
    if (!s.locked) return true;

    int32_t bl, cl;
    if (!r.read_i32(bl) || !r.read_i32(cl)) return false;
    s.base_level = bl;
    s.current_level = cl;

    uint32_t bvc, btc;
    if (!r.read_u32(bvc) || !r.read_u32(btc)) return false;
    if (!r.read_float_vec(s.base.pos_x, bvc)) return false;
    if (!r.read_float_vec(s.base.pos_y, bvc)) return false;
    if (!r.read_float_vec(s.base.pos_z, bvc)) return false;
    if (!r.read_u32_vec(s.base.indices, (size_t)btc * 3)) return false;
    s.base.color.clear();
    if (has_color) {
        uint32_t bcc;
        if (!r.read_u32(bcc)) return false;
        if (bcc > 0 && !r.read_u32_vec(s.base.color, bcc)) return false;
    }
    s.base.norm_x.resize(bvc, 0.0f); s.base.norm_y.resize(bvc, 0.0f); s.base.norm_z.resize(bvc, 0.0f);
    s.base.mask.clear();
    s.base.mirror_x_map.clear();
    s.base.vert_tri_offset.clear(); s.base.vert_tri_list.clear();

    uint32_t num_layers;
    if (!r.read_u32(num_layers)) return false;
    s.disp.resize(num_layers);
    s.frames.resize(num_layers);
    s.mirror.resize(num_layers);
    for (uint32_t k = 0; k < num_layers; k++) {
        uint32_t nv;
        if (!r.read_u32(nv)) return false;
        s.disp[k].resize(nv);
        if (nv > 0 && !r.read_raw(s.disp[k].data(), nv * sizeof(Vec3))) return false;
        s.frames[k].clear();
        s.mirror[k].clear();
    }
    s.base_mirror.clear();
    s.midpoint_parents.clear();
    // v5: finest-level paint planes. Non-empty planes must be sized for L_max
    // (= last disp layer's vertex count, or the base when no layers); anything
    // else is dropped — scene.cpp re-initialises planes from the cached
    // working surface, same as a pre-v5 load.
    s.color.clear();
    s.mask.clear();
    s.density.clear();
    if (has_planes) {
        const size_t v_top = num_layers ? s.disp[num_layers - 1].size() : (size_t)bvc;
        uint32_t pcc, pmc;
        if (!r.read_u32(pcc)) return false;
        if (pcc > 0 && !r.read_u32_vec(s.color, pcc)) return false;
        if (!r.read_u32(pmc)) return false;
        if (pmc > 0 && !r.read_float_vec(s.mask, pmc)) return false;
        if (!s.color.empty() && s.color.size() != v_top) s.color.clear();
        if (!s.mask.empty()  && s.mask.size()  != v_top) s.mask.clear();
        // v6: density plane, same size validation.
        if (has_density) {
            uint32_t pdc;
            if (!r.read_u32(pdc)) return false;
            if (pdc > 0 && !r.read_float_vec(s.density, pdc)) return false;
            if (!s.density.empty() && s.density.size() != v_top) s.density.clear();
        }
    }
    return true;
}

static bool read_camr_chunk(ChunkReader& r, Camera& c) {
    float buf[7];
    if (!r.read_raw(buf, sizeof(buf))) return false;
    c.target = { buf[0], buf[1], buf[2] };
    c.distance = buf[3];
    c.yaw   = buf[4];
    c.pitch = buf[5];
    c.fov   = buf[6];
    return true;
}

static bool read_opts_chunk(ChunkReader& r, bool& mirror_x, int& subdiv_level) {
    uint8_t mx;
    int32_t sl;
    if (!r.read_u8(mx) || !r.read_i32(sl)) return false;
    mirror_x = (mx != 0);
    subdiv_level = sl;
    return true;
}

static bool read_scen_chunk(ChunkReader& r, ProjectData& d) {
    uint8_t topo;
    uint32_t nsel;
    if (!r.read_u32(d.active_id) || !r.read_u32(d.next_id) ||
        !r.read_u8(topo) || !r.read_u32(nsel))
        return false;
    d.mirror_use_topology = (topo != 0);
    d.selected_ids.clear();
    d.selected_ids.reserve(nsel);
    for (uint32_t i = 0; i < nsel; i++) {
        uint32_t id;
        if (!r.read_u32(id)) return false;
        d.selected_ids.push_back(id);
    }
    return true;
}

static bool read_enty_chunk(ChunkReader& r, EntityRecord& e, bool has_color,
                            bool has_planes, bool has_density, bool has_derived) {
    if (!r.read_u32(e.id) || !r.read_u32(e.subdiv_level)) return false;
    bool derived = false;
    if (!read_mesh_body(r, e.mesh, has_color, has_density, has_derived,
                        derived, e.stored_vertex_count)) return false;
    if (!read_multires_body(r, e.multires, has_color, has_planes, has_density)) return false;
    // The honesty valve: a derived body promises the stack can regenerate it.
    // No stack, nothing to regenerate — corrupt rather than silently empty. A
    // future writer that can't make that promise just writes derived = 0.
    if (derived && !e.multires.locked) return false;
    return true;
}

// Pixels as write_layer_pixels laid them out. Every count is checked against what's
// left in the chunk BEFORE anything is allocated, so a damaged file can't ask for 4 GB.
static bool read_layer_pixels(ChunkReader& r, PaintLayer& L, bool empty_slot = false) {
    uint8_t dense;
    uint32_t vcount, n;
    if (!r.read_u8(dense) || !r.read_u32(vcount) || !r.read_u32(n)) return false;
    L.dense  = dense != 0;
    L.vcount = vcount;
    L.ids.clear();
    L.rgba.clear();
    if (empty_slot) return n == 0;
    if (n > vcount) return false;
    if (L.dense && n != vcount) return false;
    const size_t need = (size_t)n * (L.dense ? 4 : 8);
    if (need > r.remaining()) return false;
    if (!L.dense) {
        if (!r.read_u32_vec(L.ids, n)) return false;
        for (uint32_t k = 0; k < n; k++)                      // ascending, in range
            if (L.ids[k] >= vcount || (k && L.ids[k] <= L.ids[k - 1])) return false;
    }
    return r.read_u32_vec(L.rgba, n);
}

// The active layer's raw pixels for one colour slot. They must describe the same array
// the ENTY body filled with the composite; a slot the body reader dropped (a v5 plane
// of the wrong size) drops its raw copy too.
static bool read_raw_slot(ChunkReader& r, const std::vector<uint32_t>& slot,
                          std::vector<uint32_t>& out) {
    PaintLayer L;
    if (!read_layer_pixels(r, L)) return false;
    if (slot.empty()) { out.clear(); return true; }
    if (L.vcount != slot.size()) return false;
    paint_layer_unpack(L, L.vcount);
    out = std::move(L.rgba);
    return true;
}

// LAYR (see write_layr_chunk). Anything off and the entity keeps the flattened
// picture its colour slots already hold: a damaged layer section costs the layers,
// never the model. Returns false only to say so on the console.
static bool read_layr_chunk(ChunkReader& r, ProjectData& data) {
    uint32_t eid;
    uint8_t  format;
    if (!r.read_u32(eid) || !r.read_u8(format)) return false;
    EntityRecord* e = nullptr;
    for (EntityRecord& c : data.entities) if (c.id == eid) e = &c;
    if (!e || format != LAYR_FORMAT) return false;

    PaintLayerStack s;
    int32_t  active;
    uint32_t count;
    if (!r.read_i32(active) || !r.read_u32(s.next_id) || !r.read_u32(count)) return false;
    if (count == 0 || count > (uint32_t)kMaxPaintLayers) return false;
    if (active < 0 || active >= (int32_t)count) return false;
    s.active = active;
    s.layers.resize(count);
    for (uint32_t i = 0; i < count; i++) {
        PaintLayer& L = s.layers[i];
        uint32_t len;
        uint8_t  vis, mode, clip;
        if (!r.read_u32(L.id) || !r.read_u32(len)) return false;
        if (len > 256 || len > r.remaining()) return false;
        L.name.resize(len);
        if (!r.read_raw(&L.name[0], len)) return false;
        if (!r.read_u8(vis) || !r.read_raw(&L.opacity, 4) ||
            !r.read_u8(mode) || !r.read_u8(clip)) return false;
        if (mode >= (uint8_t)BlendMode::Count) return false;
        if (!(L.opacity >= 0.0f && L.opacity <= 1.0f)) return false;   // also catches NaN
        L.visible = vis != 0;
        L.mode    = (BlendMode)mode;
        L.clip    = clip != 0;
        if (!read_layer_pixels(r, L, (int32_t)i == active)) return false;
        for (uint32_t j = 0; j < i; j++) if (s.layers[j].id == L.id) return false;
        if (L.id >= s.next_id) return false;
    }
    std::vector<uint32_t> work, plane, base;
    if (!read_raw_slot(r, e->mesh.color, work) ||
        !read_raw_slot(r, e->multires.color, plane) ||
        !read_raw_slot(r, e->multires.base.color, base)) return false;

    e->mesh.paint_layers  = std::move(s);
    e->mesh.color         = std::move(work);
    e->multires.color     = std::move(plane);
    e->multires.base.color = std::move(base);
    std::printf("[paint-layers] entity %u: %zu layers loaded, \"%s\" active\n",
                e->id, e->mesh.paint_layers.layers.size(),
                e->mesh.paint_layers.layers[active].name.c_str());
    return true;
}

// RTPO (see write_rtpo_chunk). Everything is checked before it's kept: counts against
// what's left of the chunk, every corner and face offset in range, arrays the sizes the
// counts say. Anything off and the project loads without its retopo (never without
// its sculpt). Returns false only to say so on the console.
static bool read_vec3s(ChunkReader& r, std::vector<Vec3>& out, size_t n) {
    if (r.remaining() / 12 < n) return false;
    out.resize(n);
    for (Vec3& p : out) if (!r.read_raw(&p.x, 4) || !r.read_raw(&p.y, 4) || !r.read_raw(&p.z, 4)) return false;
    return true;
}
static bool read_rtpo_chunk(ChunkReader& r, RetopoSnapshot& out) {
    uint8_t format, built;
    RetopoSnapshot s;
    uint32_t ns;
    if (!r.read_u8(format) || format == 0 || format > RTPO_FORMAT) return false;
    if (!r.read_u32(s.next_id) || !r.read_u8(built) || !r.read_u32(ns)) return false;
    if (ns > r.remaining() / 25) return false;   // a stroke takes at least 25 bytes
    s.built = built != 0;
    s.strokes.resize(ns);
    for (RetopoStroke& k : s.strokes) {
        uint32_t len, npts;
        uint8_t flags;
        if (!r.read_u32(k.id) || !r.read_u32(len) || len > r.remaining()) return false;
        k.name.resize(len);
        if (len && !r.read_raw(&k.name[0], len)) return false;
        if (!r.read_u8(flags) || !r.read_i32(k.rings) || !r.read_raw(&k.density, 4)
            || !r.read_raw(&k.width, 4) || !r.read_u32(npts)) return false;
        k.closed = flags & 1;
        k.visible = (flags & 2) != 0;
        k.frozen = (flags & 4) != 0;
        k.selected = false;
        k.rings = std::max(1, std::min(8, k.rings));
        if (!(k.density >= 0.1f && k.density <= 2.0f)) k.density = 1.0f;   // NaN lands here too
        if (!(k.width >= 0.1f && k.width <= 2.0f))     k.width = 1.0f;
        if (npts > r.remaining() / 28) return false;
        if (!read_vec3s(r, k.pts, npts) || !read_vec3s(r, k.nrm, npts) || !r.read_float_vec(k.half_w, npts))
            return false;
    }
    RetopoMesh& m = s.result;
    uint32_t nv, nf, nc;
    if (!r.read_u32(nv) || nv > r.remaining() / 32) return false;
    if (!read_vec3s(r, m.v, nv) || !read_vec3s(r, m.n, nv) || !r.read_u32_vec(m.v_owner, nv)
        || !r.read_u32_vec(m.mirror, nv)) return false;
    if (!r.read_u32(nf) || nf > r.remaining() / 8) return false;
    if (!r.read_u32_vec(m.face_off, (size_t)nf + 1)) return false;
    if (!r.read_u32(nc) || nc > r.remaining() / 4 || !r.read_u32_vec(m.faces, nc)) return false;
    if (!r.read_u32_vec(m.face_owner, nf)) return false;
    if (m.face_off[0] != 0 || m.face_off[nf] != nc) return false;
    for (uint32_t i = 0; i < nf; i++) if (m.face_off[i + 1] < m.face_off[i]) return false;
    for (uint32_t c : m.faces) if (c >= nv) return false;
    for (uint32_t& t : m.mirror) if (t >= nv) t = ~0u;   // no twin, rather than a wild one
    if (format >= 2) {
        if (!r.read_float_vec(m.mask, nv)) return false;
        for (float& k : m.mask) if (!(k >= 0.0f && k <= 1.0f)) k = 0.0f;   // NaN lands here too
    }
    out = std::move(s);
    std::printf("[retopo] loaded: %zu stroke(s), %u faces, %u verts\n",
                out.strokes.size(), nf, nv);
    return true;
}

// RTUV (see write_rtuv_chunk). Read after RTPO: it must fit the result just loaded.
static bool read_rtuv_chunk(ChunkReader& r, RetopoSnapshot& out) {
    uint8_t format;
    UvLayout L;
    uint32_t nc;
    if (!r.read_u8(format) || format == 0 || format > RTUV_FORMAT) return false;
    if (!r.read_raw(&L.key, 8) || !r.read_u32(L.charts) || !r.read_raw(&L.used, 4) || !r.read_u32(nc)) return false;
    const RetopoMesh& m = out.result;
    if (nc != m.faces.size() || nc > r.remaining() / 8) return false;
    if (!r.read_float_vec(L.uv, (size_t)nc * 2) || !r.read_u32_vec(L.face_chart, m.face_count())) return false;
    for (float& t : L.uv) if (!(t >= 0.0f && t <= 1.0f)) t = 0.0f;   // NaN lands here too
    for (uint32_t& c : L.face_chart) if (c >= L.charts) c = ~0u;
    if (format >= 2 && !r.read_raw(&L.seam_key, 8)) return false;
    if (format >= 3) {
        uint32_t nn;
        if (!r.read_u32(nn) || nn > L.charts) return false;
        L.names.resize(nn);
        for (std::string& n : L.names) {
            uint32_t len;
            if (!r.read_u32(len) || len > r.remaining()) return false;
            n.resize(len);
            if (len && !r.read_raw(&n[0], len)) return false;
        }
    }
    if (!L.fits(m)) return false;
    out.uv = std::move(L);
    std::printf("[uv] loaded: %u islands over %u faces\n", out.uv.charts, m.face_count());
    return true;
}

// After RTUV and RTMW. Off = the mouth has no island: Re-pack puts one in.
static bool read_rtmu_chunk(ChunkReader& r, RetopoSnapshot& out) {
    uint8_t format;
    float m[6];
    uint32_t len;
    if (!r.read_u8(format) || format == 0 || format > RTMU_FORMAT || !r.read_raw(m, sizeof m) || !r.read_u32(len) || len > r.remaining()) return false;
    for (float x : m) if (!std::isfinite(x)) return false;
    std::string name(len, '\0');
    if (len && !r.read_raw(&name[0], len)) return false;
    uint32_t nc;
    std::vector<float> uv;
    if (!r.read_u32(nc) || nc > r.remaining() / 8 || !r.read_float_vec(uv, nc * (size_t)2)) return false;
    for (float x : uv) if (!(x >= 0.0f && x <= 1.0f)) return false;
    if (out.uv.empty()) return false;
    retopo_rebuild_edges(out.result);
    if (!uv_mouth_put(out.result, out.uv, m)) return false;
    if (nc == out.uv.mouth_faces * 4) std::copy(uv.begin(), uv.end(), out.uv.uv.end() - nc * (size_t)2);
    if (len) out.uv.names.back() = std::move(name);
    return true;
}

// After RTUV and RTMU: a file whose mouth island didn't read back has one island fewer.
static bool read_rtpn_chunk(ChunkReader& r, UvLayout& L) {
    uint8_t format;
    uint32_t n;
    if (!r.read_u8(format) || format == 0 || format > RTPN_FORMAT || !r.read_u32(n) || n > r.remaining()) return false;
    if (L.empty()) return true;
    std::vector<uint8_t> pins(n);
    for (uint8_t& p : pins) { if (!r.read_u8(p)) return false; p = p != 0; }
    pins.resize(L.charts, 0);
    L.pins = std::move(pins);
    return true;
}

// Values from a file go through the same limits as the panel's.
static bool read_rtsq_chunk(ChunkReader& r, UvSquare& q) {
    uint8_t format, stale;
    float density;
    uint32_t floor_px;
    if (!r.read_u8(format) || format == 0 || format > RTSQ_FORMAT || !r.read_raw(&density, 4) || !r.read_u32(floor_px) || !r.read_u8(stale)) return false;
    if (!(density >= kUvDensities[0] && density <= kUvDensities[4]) || floor_px > (uint32_t)kUvFloorMax) return false;
    q.density = density;
    q.floor_px = (int)floor_px;
    q.stale = stale != 0;
    return true;
}

// RTSM (see write_rtsm_chunk). Read after RTPO: every id must be one of its vertices.
static bool read_rtsm_chunk(ChunkReader& r, const RetopoSnapshot& out, std::vector<uint32_t>& seams, const char* what) {
    uint8_t format;
    uint32_t n;
    if (!r.read_u8(format) || format == 0 || format > RTSM_FORMAT || !r.read_u32(n) || n > r.remaining() / 8) return false;
    std::vector<uint32_t> ids;
    if (!r.read_u32_vec(ids, (size_t)n * 2)) return false;
    const size_t nv = out.result.v.size();
    std::vector<uint64_t> keys;
    for (size_t i = 0; i < ids.size(); i += 2) {
        const uint32_t a = std::min(ids[i], ids[i + 1]), b = std::max(ids[i], ids[i + 1]);
        if (b >= nv || a == b) return false;
        keys.push_back(((uint64_t)a << 32) | b);
    }
    std::sort(keys.begin(), keys.end());   // the users binary-search them
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    seams.clear();
    for (uint64_t k : keys) { seams.push_back((uint32_t)(k >> 32)); seams.push_back((uint32_t)k); }
    std::printf("[uv] loaded: %zu %s edge(s)\n", keys.size(), what);
    return true;
}

// RTMW (see write_rtmw_chunk). Read after RTPO: every vertex must be one of its.
static bool read_rtmw_chunk(ChunkReader& r, RetopoMesh& rm) {
    uint8_t format;
    uint32_t columns, n;
    MouthWork w;
    const size_t nv = rm.v.size();
    if (!r.read_u8(format) || format == 0 || format > RTMW_FORMAT || !r.read_u32(w.at) || !r.read_u32(w.middle)
        || !r.read_u32(columns) || !r.read_raw(&w.depth, 4) || !r.read_u32(n) || n > 64 || !r.read_float_vec(w.loops, n)) return false;
    if (w.at >= nv || (w.middle != ~0u && w.middle >= nv) || columns < 1 || columns > 8 || !(w.depth >= 0.0f && w.depth <= 4.0f)) return false;
    w.columns = (int)columns;
    float out = 2.0f;   // each loop inside the one before
    for (float l : w.loops) { if (!(l > 0.0f && l < out)) return false; out = l; }
    if (!r.read_u32(n) || n > r.remaining() / 16) return false;
    for (uint32_t i = 0; i < n; i++) {
        MouthWork::Move m;
        if (!r.read_u32(m.v) || !r.read_i32(m.row) || !r.read_raw(&m.du, 4) || !r.read_raw(&m.dv, 4)) return false;
        if (m.v >= nv || !std::isfinite(m.du) || !std::isfinite(m.dv)) return false;
        w.moves.push_back(m);
    }
    rm.mouth_work = std::move(w);
    return true;
}

// RTMP (see write_rtmp_chunk).
static bool read_rtmp_chunk(ChunkReader& r, MouthPaint& out) {
    uint8_t format;
    uint32_t size;
    const size_t n = (size_t)MouthPaint::N * MouthPaint::N;
    if (!r.read_u8(format) || format == 0 || format > RTMP_FORMAT || !r.read_u32(size) || size != (uint32_t)MouthPaint::N) return false;
    MouthPaint p;
    for (int comp : {2, 3}) {
        uint32_t len;
        if (!r.read_u32(len) || len > r.remaining()) return false;
        if (!len) continue;
        std::vector<uint8_t> png(len);
        if (!r.read_raw(png.data(), len)) return false;
        int w = 0, h = 0, c = 0;
        stbi_uc* px = stbi_load_from_memory(png.data(), (int)len, &w, &h, &c, comp);
        const bool ok = px && w == MouthPaint::N && h == MouthPaint::N;
        if (ok && comp == 2) {
            std::vector<int16_t> b(n);
            for (size_t i = 0; i < n; i++) b[i] = (int16_t)(uint16_t)(px[2 * i] << 8 | px[2 * i + 1]);
            p.bump = MouthPaint::Picture<int16_t>::of(b, {});
        } else if (ok) {
            std::vector<uint32_t> b(n);
            for (size_t i = 0; i < n; i++) b[i] = 0xFF000000u | px[3 * i] | (uint32_t)px[3 * i + 1] << 8 | (uint32_t)px[3 * i + 2] << 16;
            p.color = MouthPaint::Picture<uint32_t>::of(b, {});
        }
        if (px) stbi_image_free(px);
        if (!ok) return false;
    }
    p.seal();
    out = std::move(p);
    return true;
}

// MLYR (see write_mlyr_chunk). Off = the mesh just keeps no name and stays shown.
static bool read_mlyr_chunk(ChunkReader& r, ProjectData& data) {
    uint32_t eid, len;
    uint8_t format, flags;
    if (!r.read_u32(eid) || !r.read_u8(format) || format == 0 || format > MLYR_FORMAT) return false;
    EntityRecord* e = nullptr;
    for (EntityRecord& c : data.entities) if (c.id == eid) e = &c;
    if (!e || !r.read_u32(len) || len > 256 || len > r.remaining()) return false;
    std::string name(len, '\0');
    if (len && !r.read_raw(&name[0], len)) return false;
    if (!r.read_u8(flags)) return false;
    e->name = std::move(name);
    e->visible = (flags & 1) != 0;
    return true;
}

// COPY (see write_copy_chunk). `at` comes back as the record's subdiv_level, which a copy has no use for.
static bool read_copy_chunk(ChunkReader& r, std::vector<std::pair<uint32_t, EntityRecord>>& copies) {
    uint8_t format, flags;
    uint32_t part_id, len;
    EntityRecord e;
    if (!r.read_u8(format) || format == 0 || format > COPY_FORMAT || !r.read_u32(e.id) || !r.read_u32(e.subdiv_level)
        || !r.read_u32(part_id) || !r.read_raw(e.part_m, sizeof e.part_m) || !r.read_u8(flags)
        || !r.read_u32(len) || len > 256 || len > r.remaining()) return false;
    for (float x : e.part_m) if (!std::isfinite(x)) return false;
    e.name.resize(len);
    if (len && !r.read_raw(&e.name[0], len)) return false;
    e.visible = (flags & 1) != 0;
    copies.emplace_back(part_id, std::move(e));
    return true;
}

// MTEX (see write_mtex_chunk). Off = the mesh loads untextured; the sculpt is untouched.
static bool read_mtex_chunk(ChunkReader& r, ProjectData& data) {
    uint32_t eid, len, nbytes, nuv;
    uint8_t format;
    if (!r.read_u32(eid) || !r.read_u8(format) || format == 0 || format > MTEX_FORMAT) return false;
    EntityRecord* e = nullptr;
    for (EntityRecord& c : data.entities) if (c.id == eid) e = &c;
    if (!e || !r.read_u32(len) || len > 4096 || len > r.remaining()) return false;
    std::string name(len, '\0');
    if (len && !r.read_raw(&name[0], len)) return false;
    if (!r.read_u32(nbytes) || nbytes > r.remaining()) return false;
    std::vector<uint8_t> bytes(nbytes);
    if (nbytes && !r.read_raw(bytes.data(), nbytes)) return false;
    Mesh& m = e->multires.locked ? e->multires.base : e->mesh;
    if (!r.read_u32(nuv) || nuv != m.indices.size() * 2) return false;
    if (!r.read_float_vec(m.uv, nuv)) { m.uv.clear(); return false; }
    uint8_t vis = 1;
    float op = 1.0f;
    if (r.read_u8(vis) && r.read_raw(&op, 4)) {
        e->mesh.paint_layers.tex_visible = vis != 0;
        e->mesh.paint_layers.tex_opacity = std::min(1.0f, std::max(0.0f, op));
    }
    std::string note;
    m.texture = decode_mesh_texture(std::move(bytes), name, &note);
    if (!m.texture) { m.uv.clear(); return false; }
    std::printf("[load] mesh %u: texture %dx%d%s%s\n", eid, m.texture->w, m.texture->h,
                note.empty() ? "" : ", ", note.c_str());
    return true;
}

// QUAD (see write_quad_chunk). It lands on the record's mesh; load_entities puts it back after a locked stack
// rebuilds the working mesh, and drops it there if the triangle count doesn't match.
static bool read_quad_chunk(ChunkReader& r, ProjectData& data) {
    uint32_t eid, tc;
    uint8_t format;
    if (!r.read_u32(eid) || !r.read_u8(format) || format == 0 || format > QUAD_FORMAT) return false;
    EntityRecord* e = nullptr;
    for (EntityRecord& c : data.entities) if (c.id == eid) e = &c;
    if (!e || !r.read_u32(tc) || (size_t(tc) + 3) / 4 > r.remaining()) return false;
    std::vector<uint8_t> packed((size_t(tc) + 3) / 4);
    if (!packed.empty() && !r.read_raw(packed.data(), packed.size())) return false;
    std::vector<uint8_t>& qd = e->mesh.quad_diag;
    qd.resize(tc);
    for (uint32_t t = 0; t < tc; ++t) {
        const uint8_t k = (packed[t >> 2] >> ((t & 3) * 2)) & 3;
        qd[t] = k == 3 ? 0xFF : k;
    }
    return true;
}

// MNRM (see write_mnrm_chunk). Off = the mesh keeps its colour and loses only the map.
static bool read_mnrm_chunk(ChunkReader& r, ProjectData& data) {
    uint32_t eid, len, nbytes, npos, nnorm;
    uint8_t format;
    if (!r.read_u32(eid) || !r.read_u8(format) || format == 0 || format > MNRM_FORMAT) return false;
    EntityRecord* e = nullptr;
    for (EntityRecord& c : data.entities) if (c.id == eid) e = &c;
    if (!e || !r.read_u32(len) || len > 4096 || len > r.remaining()) return false;
    std::string name(len, '\0');
    if (len && !r.read_raw(&name[0], len)) return false;
    if (!r.read_u32(nbytes) || nbytes > r.remaining()) return false;
    std::vector<uint8_t> bytes(nbytes);
    if (nbytes && !r.read_raw(bytes.data(), nbytes)) return false;
    Mesh& m = e->multires.locked ? e->multires.base : e->mesh;
    if (!r.read_u32(npos) || !r.read_float_vec(m.map_pos, npos)) { m.map_pos.clear(); return false; }
    if (!r.read_u32(nnorm) || !r.read_float_vec(m.map_norm, nnorm)) { m.map_pos.clear(); m.map_norm.clear(); return false; }
    std::string note;
    m.normal_map = decode_mesh_texture(std::move(bytes), name, &note);
    if (!m.normal_map) { m.map_pos.clear(); m.map_norm.clear(); return false; }
    std::printf("[load] mesh %u: normal map %dx%d%s%s\n", eid, m.normal_map->w, m.normal_map->h,
                note.empty() ? "" : ", ", note.c_str());
    return true;
}

// BAKE (see write_bake_chunk). Off = the lows load unbaked.
static bool read_bake_chunk(ChunkReader& r, ProjectData& data) {
    uint8_t format, flags;
    uint32_t res, n;
    float num[4];
    auto b = std::make_shared<BakeResult>();
    if (!r.read_u8(format) || format == 0 || format > BAKE_FORMAT || !r.read_u32(res) || res < 64 || res > 4096
        || !r.read_u8(flags) || !r.read_raw(num, 16) || !r.read_u32(b->high_tris) || !r.read_u32(n) || n > r.remaining() / 4) return false;
    for (float x : num) if (!std::isfinite(x)) return false;
    b->res = (int)res;
    b->has_normal = flags & 1; b->has_color = flags & 2; b->has_id = flags & 4; b->flip_green = flags & 8;
    b->reach = num[0]; b->missed = num[1]; b->overlap = num[2]; b->ms = num[3];
    std::vector<uint32_t> ids;
    if (!r.read_u32_vec(ids, n)) return false;
    std::vector<BakeInput> in;
    for (uint32_t id : ids) {
        b->parts.push_back({id, 0, 0, 0});
        for (EntityRecord& e : data.entities) if (e.id == id) in.push_back({id, &e.retopo.result, &e.retopo.uv, nullptr});
    }
    for (int m = 0; m < 3; m++) {
        uint32_t len;
        if (!(flags & (1 << m))) continue;
        if (!r.read_u32(len) || len > r.remaining()) return false;
        b->png[m].resize(len);
        if (len && !r.read_raw(b->png[m].data(), len)) return false;
    }
    if (!bake_restore(*b, in)) return false;
    for (const BakeResult::Part& p : b->parts)
        for (EntityRecord& e : data.entities) if (e.id == p.id) e.bake = b;
    std::printf("[load] bake: %ux%u on %zu mesh%s\n", res, res, b->parts.size(), b->parts.size() == 1 ? "" : "es");
    return true;
}

// v2+ reader: file already validated (magic + version ok) and `f` positioned
// just past the 8-byte header. Layout differences are feature-gated: v3+
// carries per-vertex paint colour in each mesh body (has_color), v5+ carries
// finest-level paint planes in each locked multires body (has_planes), v6+
// the remesh-density field in both (has_density).
static LoadResult load_project_v2(std::ifstream& f, std::streamoff file_size,
                                  ProjectData& data, bool has_color,
                                  bool has_planes, bool has_density,
                                  bool has_derived) {
    bool has_scen = false;
    // Retopo groups: RTOW names the owner of the RTPO after it; RTSM / RTUV belong to
    // the last RTPO read. Writers put every RTPO after all the ENTYs and the SCEN, so the
    // owner (or the active mesh) is already loaded when one arrives.
    uint32_t rt_owner = 0;
    std::vector<std::pair<uint32_t, EntityRecord>> copies;   // shared mesh id, the copy
    struct Role { uint32_t id = 0, host = 0, twin = 0; bool cut = false; };
    std::vector<Role> roles;
    RetopoSnapshot* rt_target = nullptr;
    auto retopo_owner = [&](uint32_t id) -> RetopoSnapshot* {
        if (!id) id = data.active_id;
        for (EntityRecord& e : data.entities) if (e.id == id) return &e.retopo;
        return data.entities.empty() || id != data.active_id ? nullptr : &data.entities.front().retopo;
    };

    while ((std::streamoff)f.tellg() < file_size) {
        ChunkHeader hdr;
        f.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
        if (!f.good()) break;

        if ((std::streamoff)f.tellg() + hdr.size > file_size)
            return LoadResult::ERR_CORRUPT;

        std::vector<char> payload(hdr.size);
        if (hdr.size > 0) {
            f.read(payload.data(), hdr.size);
            if (!f.good()) return LoadResult::ERR_READ;
        }
        ChunkReader cr(payload);

        if (std::memcmp(hdr.tag, "ENTY", 4) == 0) {
            EntityRecord e;
            if (!read_enty_chunk(cr, e, has_color, has_planes, has_density, has_derived))
                return LoadResult::ERR_CORRUPT;
            data.entities.push_back(std::move(e));
            rt_target = nullptr;   // the push may have moved every record
        } else if (std::memcmp(hdr.tag, "LAYR", 4) == 0) {
            if (!read_layr_chunk(cr, data))
                std::printf("[load] a paint layer section didn't read back: that model "
                            "keeps its flattened picture\n");
        } else if (std::memcmp(hdr.tag, "MLYR", 4) == 0) {
            if (!read_mlyr_chunk(cr, data))
                std::printf("[load] a mesh layer's name didn't read back: it loads unnamed\n");
        } else if (std::memcmp(hdr.tag, "MTEX", 4) == 0) {
            if (!read_mtex_chunk(cr, data))
                std::printf("[load] a mesh's texture didn't read back: it loads untextured\n");
        } else if (std::memcmp(hdr.tag, "QUAD", 4) == 0) {
            if (!read_quad_chunk(cr, data))
                std::printf("[load] a mesh's quad pairing didn't read back: it loads as triangles\n");
        } else if (std::memcmp(hdr.tag, "MNRM", 4) == 0) {
            if (!read_mnrm_chunk(cr, data))
                std::printf("[load] a mesh's normal map didn't read back: it loads without it\n");
        } else if (std::memcmp(hdr.tag, "RTOW", 4) == 0) {
            if (!cr.read_u32(rt_owner)) rt_owner = 0;
        } else if (std::memcmp(hdr.tag, "RTPO", 4) == 0) {
            // Its owner: the RTOW just before it, else (an older file) the active mesh.
            rt_target = retopo_owner(rt_owner);
            rt_owner = 0;
            if (rt_target && !read_rtpo_chunk(cr, *rt_target)) {
                *rt_target = RetopoSnapshot{};
                std::printf("[load] the retopo section didn't read back: the project "
                            "loads without it\n");
            }
            if (!rt_target) std::printf("[load] a retopo section names no mesh: skipped\n");
        } else if (std::memcmp(hdr.tag, "RTSM", 4) == 0) {
            if (rt_target && !read_rtsm_chunk(cr, *rt_target, rt_target->result.seams, "seam")) {
                rt_target->result.seams.clear();
                std::printf("[load] the UV seams didn't read back: the project loads without them\n");
            }
        } else if (std::memcmp(hdr.tag, "RTMK", 4) == 0) {
            if (rt_target && !read_rtsm_chunk(cr, *rt_target, rt_target->result.marks, "marked seam")) {
                rt_target->result.marks.clear();
                std::printf("[load] the marked UV seams didn't read back: the project loads without them\n");
            }
        } else if (std::memcmp(hdr.tag, "RTMO", 4) == 0) {
            if (rt_target && !read_rtsm_chunk(cr, *rt_target, rt_target->result.mouth, "mouth seam")) {
                rt_target->result.mouth.clear();
                std::printf("[load] the mouth seam didn't read back: it loads as a plain UV seam\n");
            }
        } else if (std::memcmp(hdr.tag, "RTMW", 4) == 0) {
            if (rt_target && !read_rtmw_chunk(cr, rt_target->result)) {
                rt_target->result.mouth_work = {};
                std::printf("[load] the inside of the mouth didn't read back: the project loads without it\n");
            }
        } else if (std::memcmp(hdr.tag, "RTMP", 4) == 0) {
            if (rt_target && !read_rtmp_chunk(cr, rt_target->result.mouth_work.paint))
                std::printf("[load] the mouth's paint didn't read back: the project loads without it\n");
        } else if (std::memcmp(hdr.tag, "RTUV", 4) == 0) {
            if (rt_target && !read_rtuv_chunk(cr, *rt_target)) {
                rt_target->uv.clear();
                std::printf("[load] the UV layout didn't read back: unwrap again in UV mode\n");
            }
        } else if (std::memcmp(hdr.tag, "RTMU", 4) == 0) {
            if (rt_target && !read_rtmu_chunk(cr, *rt_target))
                std::printf("[load] the mouth's island didn't read back: Re-pack puts it in again\n");
        } else if (std::memcmp(hdr.tag, "RTPN", 4) == 0) {
            if (rt_target && !read_rtpn_chunk(cr, rt_target->uv))
                std::printf("[load] the pinned UV islands didn't read back: none are pinned\n");
        } else if (std::memcmp(hdr.tag, "RTSQ", 4) == 0) {
            if (rt_target && !read_rtsq_chunk(cr, rt_target->uv.square))
                std::printf("[load] a UV density didn't read back: the mesh is at 1x\n");
        } else if (std::memcmp(hdr.tag, "BAKE", 4) == 0) {
            if (!read_bake_chunk(cr, data))
                std::printf("[load] a bake didn't read back: bake again in UV mode\n");
        } else if (std::memcmp(hdr.tag, "COPY", 4) == 0) {
            if (!read_copy_chunk(cr, copies)) return LoadResult::ERR_CORRUPT;
        } else if (std::memcmp(hdr.tag, "ROLE", 4) == 0) {
            uint8_t format, flags; Role r;
            if (cr.read_u8(format) && format == ROLE_FORMAT && cr.read_u32(r.id) && cr.read_u8(flags) && cr.read_u32(r.host)
                && cr.read_u32(r.twin)) { r.cut = flags & 1; roles.push_back(r); }
        } else if (std::memcmp(hdr.tag, "SCEN", 4) == 0) {
            if (!read_scen_chunk(cr, data)) return LoadResult::ERR_CORRUPT;
            has_scen = true;
        } else if (std::memcmp(hdr.tag, "CAMR", 4) == 0) {
            if (!read_camr_chunk(cr, data.camera)) return LoadResult::ERR_CORRUPT;
        } else if (std::memcmp(hdr.tag, "OPTS", 4) == 0) {
            if (!read_opts_chunk(cr, data.mirror_x, data.subdiv_level)) return LoadResult::ERR_CORRUPT;
        }
        // Unknown chunks: silently skipped.
    }

    // The shared meshes leave the list, and the copies take their places in it.
    std::map<uint32_t, std::shared_ptr<PartSource>> parts;
    if (!copies.empty()) {
        std::vector<EntityRecord> own;
        for (EntityRecord& e : data.entities) {
            if (e.id < PART_ID_BASE) { own.push_back(std::move(e)); continue; }
            auto s = std::make_shared<PartSource>();
            const uint32_t id = e.id;
            s->rec = std::move(e);
            s->rec.id = 0;
            parts[id] = std::move(s);
        }
        data.entities = std::move(own);
        for (auto& [part_id, e] : copies) {
            auto it = parts.find(part_id);
            if (it == parts.end()) return LoadResult::ERR_CORRUPT;
            e.part = it->second;
            const size_t at = std::min<size_t>(e.subdiv_level, data.entities.size());
            data.entities.insert(data.entities.begin() + at, std::move(e));
        }
    }

    for (const Role& r : roles)
        for (EntityRecord& e : data.entities)
            if (e.id == r.id) { e.cut = r.cut; e.host = r.host; e.twin = r.twin; }

    if (data.entities.empty()) return LoadResult::ERR_CORRUPT;

    // SCEN is optional defensively: fall back to a sane selection if missing.
    if (!has_scen) {
        data.active_id = data.entities.front().id;
        data.selected_ids = { data.active_id };
        uint32_t mx = 0;
        for (const EntityRecord& e : data.entities) mx = std::max(mx, e.id);
        data.next_id = mx + 1;
    }
    return LoadResult::OK;
}

LoadResult load_project(const char* path, ProjectData& data) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.is_open()) return LoadResult::ERR_OPEN;

    auto file_size = f.tellg();
    if (file_size < 8) return LoadResult::ERR_CORRUPT;
    f.seekg(0);

    uint32_t magic, version;
    f.read(reinterpret_cast<char*>(&magic), 4);
    f.read(reinterpret_cast<char*>(&version), 4);
    if (magic != MAGIC) return LoadResult::ERR_MAGIC;

    // Legacy versions live in their own removable modules. Delete the branch +
    // the module together when support is dropped.
    LoadResult lr;
    if (version == 1) {
        lr = load_project_v1(path, data);
    } else {
        if (version < 2 || version > VERSION) return LoadResult::ERR_VERSION;
        lr = load_project_v2(f, (std::streamoff)file_size, data,
                             version >= 3, version >= 5, version >= 6,
                             version >= 7);
    }

    // v<=3 multires disp layers are indexed under the saving platform's legacy
    // (hash-order) midpoint numbering; flag them for migration on scene rebuild.
    // v4+ files are canonical by definition.
    if (lr == LoadResult::OK && version <= 3)
        for (EntityRecord& e : data.entities)
            e.legacy_numbering = true;
    return lr;
}

// ------------------------------------------------------------------ strings --

const char* result_string(SaveResult r) {
    switch (r) {
        case SaveResult::OK:        return "OK";
        case SaveResult::ERR_OPEN:  return "Could not open file for writing";
        case SaveResult::ERR_WRITE: return "Write error";
    }
    return "Unknown error";
}

const char* result_string(LoadResult r) {
    switch (r) {
        case LoadResult::OK:          return "OK";
        case LoadResult::ERR_OPEN:    return "Could not open file";
        case LoadResult::ERR_READ:    return "Read error";
        case LoadResult::ERR_MAGIC:   return "Not a .chisel file";
        case LoadResult::ERR_VERSION: return "Unsupported file version";
        case LoadResult::ERR_CORRUPT: return "File is corrupt or truncated";
    }
    return "Unknown error";
}
