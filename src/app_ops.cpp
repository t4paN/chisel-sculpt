// The frame's one-shot operations and shared helpers, moved out of main.cpp as is.
#include "bench.h"
#include "debug_console.h"
#include "project_file.h"   // the scripted masked remesh saves its result (CHISEL_AUTO_SAVE)
#include "scene.h"          // first: pulls in glad, which must precede any GL header
#include <GLFW/glfw3.h>
#include "app.h"
#include "recorder.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <algorithm>
#include <string>

#include "mesh.h"
#include "camera.h"
#include "renderer.h"
#include "input.h"
#include "settings.h"
#include "brush.h"
#include "undo.h"
#include "multires_stack.h"
#include "remesh.h"
#include "compute.h"
#include "sdf.h"
#include "insert_controller.h"
#include "ui_overlay.h"
#include "ui_skin.h"
#include "retopo.h"
#include "brush_alpha.h"
#include "scene_snapshot.h"
#include "object_xform.h"
#include "quad_dyntopo.h"
#include "tri_dyntopo.h"
#include "patch_layout.h"
#if defined(CHISEL_LAYOUT_GPU_APP) || defined(CHISEL_LAYOUT_GPU_WEB)
#include "layout_gpu.h"
#endif
#ifdef CHISEL_LAYOUT_GPU_WEB
#include "sdf.h"          // web_layout_run_job: the layout's fiber
#endif
#include <atomic>
#include <unordered_map>
#include <unordered_set>
#include <chrono>
#include <memory>
#ifndef __EMSCRIPTEN__
#include <thread>
#endif
#if defined(__EMSCRIPTEN__)
#include <emscripten/heap.h>
#include <malloc.h>
#endif
#include <cstring>

// Memory probe for the level-down (2026-11-17: the web heap aborted descending a
// 30M-tri model). Native Linux: resident set and its high-water mark, which
// /proc/self/clear_refs "5" resets so the peak is this operation's. Web: the WASM
// heap size, which only grows, so its final size IS the peak.
static size_t proc_status_kb(const char* key) {
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
    size_t kb = 0;
    if (FILE* f = std::fopen("/proc/self/status", "r")) {
        char line[256];
        const size_t kl = std::strlen(key);
        while (std::fgets(line, sizeof(line), f))
            if (std::strncmp(line, key, kl) == 0) { kb = (size_t)std::strtoull(line + kl, nullptr, 10); break; }
        std::fclose(f);
    }
    return kb;
#else
    (void)key; return 0;
#endif
}
static size_t mem_now_mb() {
#if defined(__EMSCRIPTEN__)
    return emscripten_get_heap_size() >> 20;
#else
    return proc_status_kb("VmRSS:") >> 10;
#endif
}
static void mem_peak_reset() {
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
    if (FILE* f = std::fopen("/proc/self/clear_refs", "w")) { std::fputs("5", f); std::fclose(f); }
#endif
}
static size_t mem_peak_mb() {
#if defined(__EMSCRIPTEN__)
    return emscripten_get_heap_size() >> 20;
#else
    return proc_status_kb("VmHWM:") >> 10;
#endif
}

// Reports the projection truth check when it ran (CHISEL_PROJECT_CHECK=1, or a
// CHISEL_DEBUG_MULTIRES build). project_down_to_level promises that cascading back to
// L_max reproduces the pre-projection surface EXACTLY, so any real distance here is a
// broken contract, not a tolerance to tune. Silent when the check did not run, so the
// normal log is unchanged.
//
// The 1e-4 line is a heuristic, not a spec: a few cascade steps of float arithmetic on
// O(1) coordinates land around 1e-6, while a mean edge at L9 is ~5e-3 — so anything at
// 1e-4 is already far outside rounding and heading for visible.
void report_projection_check(const ProjectionStats& ps) {
    if (!ps.checked) return;
    const bool bad = ps.max_reconstruction_error > 1e-4;
    std::printf("[project] CHECK reconstruction max error %.6g (worst vert %u)%s\n",
                ps.max_reconstruction_error, ps.worst_vertex,
                bad ? "  <-- LOSSY, cascade does not reproduce the surface" : "  ok");
    std::fflush(stdout);
}

// Phase 1 GPU residency: full re-upload of the active entity's mirrored
// level after any wholesale CPU mutation (lock, level switch, projection,
// cascade). Cheap no-op until the stack is locked / compute supported.
void app_refresh_active_gpu_residency(App& a) {
    auto& scene = a.scene;
    auto& compute = a.compute;
    MeshEntity& ent = scene.active_entity();
    ent.multires_gpu.supported = compute.supported;
    ent.multires_gpu.dev       = &compute.gpu_dev;
    // Residency dedupe: right after a GPU cascade replay, the target
    // level's disp/frames still sit in the replay's layer scratch —
    // upload_level copies them device-local instead of re-sending from
    // CPU. The handoff is consumed here (one switch only) so no later
    // refresh can copy stale scratch.
    const gpu::Buffer* dsrc = nullptr;
    const gpu::Buffer* fsrc = nullptr;
    if (compute.cascade_out_valid &&
        compute.cascade_out_passes ==
            ent.multires.current_level - ent.multires.base_level) {
        dsrc = &compute.cascade_disp_ssbo;
        fsrc = &compute.cascade_frames_ssbo;
        std::printf("[residency] disp/frames via gpu copy\n");
    }
    ent.multires_gpu.upload_level(ent.multires, ent.multires.current_level, dsrc, fsrc);
    compute.cascade_out_valid = false;
    // Grow-only scratch follows the mesh back down (subd-memory-second-trip-handoff).
    // The shared buffers keep room for the biggest mesh in the scene, so switching
    // between a big sculpt and a small one never frees and regrows them.
    uint32_t biggest = 0;
    for (const auto& e : scene.entities())
        if (e && e->alive) biggest = std::max(biggest, e->mesh.vertex_count());
    compute.trim_scratch(biggest);
    ent.multires_gpu.trim_scratch(ent.mesh.vertex_count());
}

// Debug helper: print undo stack top after key operations
void app_print_undo_top(App& a, const char* tag) {
    auto& scene = a.scene;
    UndoStack& undo_stack = scene.active_undo();
    const UndoEntry* e = undo_stack.peek_undo();
    if (e) {
        if (e->kind == UndoEntry::Kind::PROJECTION)
            std::printf("[undo-trace][%s] depth=%zu top=PROJECTION target_level=%d\n",
                        tag, undo_stack.undo_depth(), e->target_level);
        else if (e->kind == UndoEntry::Kind::LEVEL)
            std::printf("[undo-trace][%s] depth=%zu top=LEVEL from=%d to=%d proj=%d\n",
                        tag, undo_stack.undo_depth(), e->from_level, e->to_level,
                        (int)!e->before.empty());
        else if (e->kind == UndoEntry::Kind::MASK)
            std::printf("[undo-trace][%s] depth=%zu top=MASK verts=%zu\n",
                        tag, undo_stack.undo_depth(), e->verts.size());
        else if (e->kind == UndoEntry::Kind::PAINT)
            std::printf("[undo-trace][%s] depth=%zu top=PAINT verts=%zu\n",
                        tag, undo_stack.undo_depth(), e->verts.size());
        else
            std::printf("[undo-trace][%s] depth=%zu top=STROKE level=%d targets_base=%d disp_index=%d\n",
                        tag, undo_stack.undo_depth(), e->level, (int)e->targets_base, e->disp_index);
    } else {
        std::printf("[undo-trace][%s] depth=%zu (empty)\n", tag, undo_stack.undo_depth());
    }
}

// Prepare + capture the rescue snapshot, shared by '/' and 'J'. Frees the
// undo history, bakes the scene down to the triangle cap, then copies the
// stacks.
// Same 4 GB wall as the level switches: SDF on a 30.8M-tri model aborted the page
// before its first log line (2026-11-25). The merge's CPU side holds the triangle soup
// (~12 B/tri indices + 12 B/vert positions), the splat boxes and offsets read back for
// the scan (28 B/tri), and up to three grids ((R+1)^3 floats each). Native: always fits.
static bool app_sdf_fits_web_heap(App& a) {
#if defined(__EMSCRIPTEN__)
    auto& scene = a.scene;
    auto& input = a.input;
    uint64_t tris = 0, verts = 0;
    for (uint32_t id : scene.selected_ids()) {
        const MeshEntity* e = scene.find_entity(id);
        if (!e || !e->alive) continue;
        tris  += e->mesh.tri_count();
        verts += e->mesh.vertex_count();
    }
    const uint64_t R     = (uint64_t)std::min(input.voxel_merge_resolution,
                                              voxel_merge_max_resolution()) + 1;
    const uint64_t need  = tris * 40 + verts * 24 + 3 * R * R * R * 4;   // 64-bit: size_t is 32 here
    const uint64_t used  = mallinfo().uordblks;
    const uint64_t cap   = emscripten_get_heap_max();
    const uint64_t have  = cap > used ? cap - used : 0;
    const uint64_t slack = (uint64_t)256 << 20;
    std::printf("[sdf] web heap check: %.1fM tris needs ~%u MB, %u MB left\n",
                (double)tris / 1e6, (unsigned)(need >> 20), (unsigned)(have >> 20));
    if (need + slack > have) {
        std::snprintf(input.notification, sizeof(input.notification),
                      "Too big to SDF in the browser (needs %u MB more, %u MB left). "
                      "Go down a level first, or use the desktop app.",
                      (unsigned)(need >> 20), (unsigned)(have >> 20));
        input.notification_timer = 6.0f;
        return false;
    }
#else
    (void)a;
#endif
    return true;
}

void app_take_rescue(App& a, const char* op) {
    auto& scene = a.scene;
    auto& compute = a.compute;
    auto& rescue = a.rescue;
    auto& rescue_shown = a.rescue_shown;
    auto& mesh = a.mesh;
    auto& multires = a.multires;
    auto& mesh_center = a.mesh_center;
    auto& mesh_radius = a.mesh_radius;
    auto& screen_buffers_dirty = a.screen_buffers_dirty;
    auto refresh_active_gpu_residency = [&]() { app_refresh_active_gpu_residency(a); };
    int baked = snapshot_prepare(scene, compute);
    if (baked < 0) { rescue.clear(); return; }   // over cap, unprotected
    if (baked > 0) {
        // snapshot_prepare rebuilt the scene through load_entities to
        // re-cascade the baked stacks, so every cached pointer is stale.
        mesh     = &scene.active_mesh();
        multires = &scene.active_multires();
        scene.refresh_mirror_map();
        scene.sync();
        refresh_active_gpu_residency();
        mesh->compute_bounding_sphere(mesh_center, mesh_radius);
        screen_buffers_dirty = true;
    }
    rescue.levels_baked = baked;
    snapshot_capture(rescue, scene, op);
    rescue_shown = -1;
}

// Arm the renderer's one-shot geometry handoff for the sync following a
// GPU cascade replay: the working VBOs/EBO then fill by GPU→GPU copy from
// the replay scratch (positions/normals) and the VRAM level tables
// (indices). No-op when the replay didn't run (CPU fallback).
void app_arm_geometry_handoff(App& a, const Mesh& m) {
    auto& compute = a.compute;
    auto& renderer = a.renderer;
    if (!compute.cascade_out_valid || !compute.cascade_out_pos) return;
    if (compute.cascade_out_passes <= 0 ||
        compute.cascade_out_passes >= (int)compute.cascade_levels.size()) return;
    renderer.set_geometry_source(compute.cascade_out_pos, &compute.cascade_norm_ssbo,
                                 &compute.cascade_levels[compute.cascade_out_passes].indices,
                                 m.vertex_count(), (uint32_t)m.indices.size());
}

// Colour picker and fill bucket: both read the screen FBO under a click on the active
// entity. (`app`, not `a`: the bucket keeps its own `a`, the gradient's start point.)
void app_ops_paint_clicks(App& app, int win_w, int win_h) {
    auto& input = app.input;
    auto& scene = app.scene;
    auto& camera = app.camera;
    auto& renderer = app.renderer;
    // Colour picker (C in paint mode): sample the stored albedo under the cursor —
    // tri + barycentrics from the screen FBO, colours from the CPU mesh (synced at
    // pen-up), so shading/matcap never leaks into the pick. While the press is held
    // every frame samples into the preview swatch (a 1-px read, like the hover depth
    // read); the release takes the last sample. Off the model the swatch holds.
    if (input.color_pick_dragging || input.color_pick_click) {
        int cx = (int)input.mouse_x;
        int cy = (int)input.mouse_y;
        if (!input.color_pick_active) {
            input.color_pick_dragging = false;
            input.color_pick_click = false;
        } else if (cx >= 0 && cx < win_w && cy >= 0 && cy < win_h) {
            uint32_t tid;
            renderer.read_triid_region(cx, cy, 1, 1, &tid);
            const Mesh& pm = scene.active_mesh();   // screen FBO holds the active entity
            if (tid != 0xFFFFFFFF && tid < pm.tri_count()) {
                float bary[2];
                renderer.read_bary_region(cx, cy, 1, 1, bary);
                float bu = bary[0], bv = bary[1], bw = 1.0f - bu - bv;
                uint32_t i0 = pm.indices[tid*3+0];
                uint32_t i1 = pm.indices[tid*3+1];
                uint32_t i2 = pm.indices[tid*3+2];
                auto vcol = [&](uint32_t v) {   // what you see: the layers' composite
                    return paint_composite_vertex(pm.paint_layers, pm.color, v);
                };
                uint32_t c0 = vcol(i0), c1 = vcol(i1), c2 = vcol(i2);
                // A textured mesh shows paint x texture (the textured draw), so a plain
                // pick takes that: the texture at the cursor's corner UVs. Ctrl picks
                // the paint alone, since repainting the product over the texture
                // darkens each round (red over grey concrete comes back dark red).
                uint32_t tc = 0xFFFFFFFFu;
                const float tmix = input.ctrl_held ? 0.0f
                                 : pm.paint_layers.texture_mix();   // the Texture row
                if (pm.texture && pm.has_uv() && tmix > 0.0f) {
                    const float* uv = &pm.uv[6 * (size_t)tid];
                    tc = pm.texture->sample(bu * uv[0] + bv * uv[2] + bw * uv[4],
                                            bu * uv[1] + bv * uv[3] + bw * uv[5]);
                }
                for (int ch = 0; ch < 3; ch++) {
                    float f0 = (float)((c0 >> (ch*8)) & 0xFF);
                    float f1 = (float)((c1 >> (ch*8)) & 0xFF);
                    float f2 = (float)((c2 >> (ch*8)) & 0xFF);
                    const float t = 1.0f + ((float)((tc >> (ch*8)) & 0xFF) / 255.0f - 1.0f) * tmix;
                    input.color_pick_preview[ch] = (bu*f0 + bv*f1 + bw*f2) / 255.0f * t;
                }
                input.color_pick_have = true;
            }
        }
        // Released: take the last sample. A drag that never touched the model
        // leaves the picker armed.
        if (input.color_pick_click) {
            input.color_pick_click = false;
            if (input.color_pick_have) {
                for (int ch = 0; ch < 3; ch++) input.paint_color[ch] = input.color_pick_preview[ch];
                input.color_pick_active = false;
                input.color_pick_have = false;
                snprintf(input.notification, sizeof(input.notification),
                         "Picked #%02X%02X%02X",
                         (int)(input.paint_color[0]*255.0f + 0.5f),
                         (int)(input.paint_color[1]*255.0f + 0.5f),
                         (int)(input.paint_color[2]*255.0f + 0.5f));
                input.notification_timer = 1.5f;
            }
        }
    }

    // Fill bucket (paint mode): flood the unmasked island under the click on the
    // active layer, flat or through a pattern (main colour to secondary); a gradient
    // runs from the press (A, main) to the release (B, secondary). Points come from the screen FBO exactly as the picker's
    // do (tri + barycentrics); mask and colour are the CPU copies, both synced at
    // pen-up. One PAINT undo entry, so Ctrl+Z takes the fill back.
    if (input.bucket_click) {
        input.bucket_click = false;
        if (!input.bucket_erase) input.note_recent_colour();   // a fill uses the colour too
        Mesh& pm = scene.active_mesh();
        const int pattern = input.fill_pattern;
        const bool gradient = pattern == kFillGradient;
        const bool solid = pattern == kFillSolid || pattern < 0 || pattern >= fill_patterns().count();
        // Hardness below 1 feathers the fill off the mask, measured along the surface.
        const bool feathered = input.brush_hardness < 0.99f;
        // Patterns, gradients and the feather read positions/normals: pull the GPU's
        // back first.
        if (!solid || feathered) scene.materialize_active_cpu();
        // The surface under a screen pixel: nearest corner (the seed) and the point.
        float click_n[3] = {0.0f, 0.0f, 1.0f};   // the surface normal at the last surface_at hit
        auto surface_at = [&](float fx, float fy, uint32_t* seed, float out[3]) -> bool {
            const int cx = (int)fx, cy = (int)fy;
            if (cx < 0 || cx >= win_w || cy < 0 || cy >= win_h) return false;
            uint32_t tid = 0xFFFFFFFF;
            renderer.read_triid_region(cx, cy, 1, 1, &tid);
            if (tid == 0xFFFFFFFF || tid >= pm.tri_count()) return false;
            float bary[2];
            renderer.read_bary_region(cx, cy, 1, 1, bary);
            const float bw[3] = {bary[0], bary[1], 1.0f - bary[0] - bary[1]};
            const uint32_t ix[3] = {pm.indices[tid*3+0], pm.indices[tid*3+1], pm.indices[tid*3+2]};
            if (seed) *seed = (bw[0] >= bw[1] && bw[0] >= bw[2]) ? ix[0] : (bw[1] >= bw[2] ? ix[1] : ix[2]);
            if (out) {
                out[0] = out[1] = out[2] = 0.0f;
                for (int c = 0; c < 3; c++) {
                    out[0] += bw[c] * pm.pos_x[ix[c]];
                    out[1] += bw[c] * pm.pos_y[ix[c]];
                    out[2] += bw[c] * pm.pos_z[ix[c]];
                }
            }
            if (pm.norm_x.size() >= pm.vertex_count()) {
                Vec3 n{0, 0, 0};
                for (int c = 0; c < 3; c++)
                    n = n + Vec3{pm.norm_x[ix[c]], pm.norm_y[ix[c]], pm.norm_z[ix[c]]} * bw[c];
                if (n.length() > 1e-6f) {
                    n = n.normalized();
                    click_n[0] = n.x; click_n[1] = n.y; click_n[2] = n.z;
                }
            }
            return true;
        };
        uint32_t seed = 0;
        float a[3], b[3];
        const float drag_px = std::hypot(input.bucket_bx - input.bucket_ax, input.bucket_by - input.bucket_ay);
        if (!surface_at(input.bucket_ax, input.bucket_ay, &seed, a)) {
            // Missed the model (on_model and the FBO can disagree by a pixel).
        } else if (gradient && drag_px < 4.0f) {
            std::snprintf(input.notification, sizeof(input.notification),
                          "Drag across the model to set the gradient");
            input.notification_timer = 1.5f;
        } else {
            if (gradient && !surface_at(input.bucket_bx, input.bucket_by, nullptr, b)) {
                // Released off the model: B on the view plane through A.
                Vec3 cam_pos = camera.get_position();
                Vec3 fwd = (camera.target - cam_pos).normalized();
                Vec3 right = fwd.cross(Vec3{0, 1, 0}).normalized();
                Vec3 up = right.cross(fwd).normalized();
                const float d = camera.view_depth(Vec3{a[0], a[1], a[2]});
                const float half_h = camera.half_height_at(d);
                const float half_w = half_h * ((float)win_w / (float)win_h);
                const float ndc_x = 2.0f * input.bucket_bx / (float)win_w - 1.0f;
                const float ndc_y = 1.0f - 2.0f * input.bucket_by / (float)win_h;
                Vec3 p = cam_pos + fwd * d + right * (ndc_x * half_w) + up * (ndc_y * half_h);
                b[0] = p.x; b[1] = p.y; b[2] = p.z;
            }
            // Patterns run from the main colour (black) to the secondary (white).
            auto pack = [](const float* rgb) {
                uint32_t c = 0xFFu << 24;
                for (int ch = 0; ch < 3; ch++)
                    c |= (uint32_t)(std::max(0.0f, std::min(1.0f, rgb[ch])) * 255.0f + 0.5f) << (ch * 8);
                return c;
            };
            const uint32_t main_c = pack(input.paint_color), second_c = pack(input.paint_color_alt);
            const double t0 = glfwGetTime();
            static std::vector<uint32_t> island;
            static std::vector<float> value, edge;
            // World size of a screen pixel at the clicked spot: the brush ring there.
            const float wpp = 2.0f * camera.half_height_at(camera.view_depth(Vec3{a[0], a[1], a[2]}))
                            / (float)win_h;
            // Hardness = the edge against the walls; at 0 the fade is one brush radius
            // wide (the bucket's own slot: live_brush_slot() is BUCKET while armed).
            const float feather = feathered ? (1.0f - input.brush_hardness) * input.brush_size * wpp : 0.0f;
            // Repeat fills of one island with the same paint creep the edge further
            // across the walls, half a band per click. A repeat = the undo stack's top
            // is still the fill recorded at that depth, so Ctrl+Z steps the creep back
            // with it, and any other edit in between starts it over.
            // A run of repeats reuses its first fill's walls and island (the chain):
            // with paint as walls, that fill's own soft edge would otherwise read as
            // new walls, or new floor, on the next click and shift them.
            struct BucketRepeat {
                uint32_t entity, chain, main_c, second_c;
                int pattern; bool erase, mirror;
                size_t depth; size_t top_n; uint32_t top_v, top_c;
                int n;
            };
            static std::vector<BucketRepeat> repeats;
            static std::vector<float> chain_block;        // the chain's walls, per vertex
            static std::vector<uint32_t> chain_island;    // its flood, sorted
            static uint32_t chain_id = 0;
            // Mirror X: the other half's fill, its own walls and island (the mirrored
            // click's colour can differ, and a centre island is its own twin).
            static std::vector<float> chain_block_b;
            static std::vector<uint32_t> chain_island_b;   // empty = no mirrored fill
            static uint32_t chain_seed_b = 0xFFFFFFFFu;
            BucketRepeat rep{scene.active_entity().id, 0, main_c, second_c, pattern,
                             input.bucket_erase, input.mirror_x, 0, 0, 0, 0, 0};
            bool repeat = false;
            {
                UndoStack& us = scene.active_undo();
                while (!repeats.empty() && repeats.back().depth > us.undo_depth()) repeats.pop_back();
                const UndoEntry* top = us.peek_undo();
                if (!repeats.empty() && top && top->kind == UndoEntry::Kind::PAINT && !top->verts.empty()) {
                    const BucketRepeat& r = repeats.back();
                    repeat = r.depth == us.undo_depth() && r.top_n == top->verts.size()
                          && r.top_v == top->verts[0] && r.top_c == top->new_color[0]
                          && r.entity == rep.entity && r.chain == chain_id
                          && r.main_c == rep.main_c && r.second_c == rep.second_c
                          && r.pattern == rep.pattern && r.erase == rep.erase
                          && r.mirror == rep.mirror
                          && chain_block.size() == pm.vertex_count()
                          && std::binary_search(chain_island.begin(), chain_island.end(), seed);
                    if (repeat) rep.n = r.n + 1;
                }
            }
            if (!repeat) {
                // Walls: the mask, plus (Stop at paint) paint unlike the clicked colour,
                // read off what the viewport shows, every visible layer.
                static std::vector<uint32_t> shown;
                if (input.bucket_paint_walls) {
                    shown.resize(pm.vertex_count());
                    paint_composite(pm.paint_layers, pm.color, pm.vertex_count(), shown.data());
                }
                constexpr float kPaintTolerance = 0.15f;   // largest channel difference that walls
                paint_bucket_walls(pm, input.bucket_paint_walls ? shown.data() : nullptr, seed,
                                   kPaintTolerance, chain_block);
                paint_bucket_island(pm, chain_block.data(), seed, chain_island);
                std::sort(chain_island.begin(), chain_island.end());
                chain_island_b.clear();
                chain_seed_b = 0xFFFFFFFFu;
                if (input.mirror_x && !chain_island.empty()) {
                    // The twin seed: the vertex nearest the click mirrored across x = 0
                    // (where a mirrored stroke's second dab lands, anchor_b), on a surface
                    // facing the mirrored way so a thin shell's far side can't take it.
                    // One pass over the mesh, user-paced; the walls above already did one.
                    const uint32_t vc = pm.vertex_count();
                    const bool has_n = pm.norm_x.size() >= vc;
                    const float mx = -a[0], my = a[1], mz = a[2];
                    // The seed's own normal: on a gradient click_n is the release point's.
                    const float nx = has_n ? -pm.norm_x[seed] : 0.0f, ny = has_n ? pm.norm_y[seed] : 0.0f,
                                nz = has_n ? pm.norm_z[seed] : 0.0f;
                    float best = 1e30f;
                    for (uint32_t v = 0; v < vc; v++) {
                        const float dx = pm.pos_x[v] - mx, dy = pm.pos_y[v] - my, dz = pm.pos_z[v] - mz;
                        const float d2 = dx * dx + dy * dy + dz * dz;
                        if (d2 >= best) continue;
                        if (has_n && pm.norm_x[v] * nx + pm.norm_y[v] * ny + pm.norm_z[v] * nz < 0.0f) continue;
                        best = d2;
                        chain_seed_b = v;
                    }
                    // Too far from the mirrored point = nothing there (a lopsided model).
                    // Allowed: a few edges (off the seed's own triangle fan) or the brush
                    // ring's radius, whichever is wider, so a remeshed model that's only
                    // roughly symmetric still finds its other half: a fill only needs to
                    // land in the matching island, not on the exact twin vertex.
                    float edge = 0.0f;
                    if (pm.vert_tri_offset.size() == (size_t)vc + 1)
                        for (uint32_t k = pm.vert_tri_offset[seed]; k < pm.vert_tri_offset[seed + 1]; k++) {
                            const uint32_t t = pm.vert_tri_list[k];
                            for (int c = 0; c < 3; c++) {
                                const uint32_t u = pm.indices[t * 3 + c];
                                const float dx = pm.pos_x[u] - pm.pos_x[seed], dy = pm.pos_y[u] - pm.pos_y[seed],
                                            dz = pm.pos_z[u] - pm.pos_z[seed];
                                edge = std::max(edge, std::sqrt(dx * dx + dy * dy + dz * dz));
                            }
                        }
                    const float reach = std::max(3.0f * edge, std::max(4.0f, input.brush_size) * wpp);
                    if (chain_seed_b < vc && best > reach * reach) {
                        std::printf("[bucket] mirror: nothing at the mirrored spot (nearest %.4f away, allowed %.4f)\n",
                                    std::sqrt(best), reach);
                        chain_seed_b = 0xFFFFFFFFu;
                    }
                    if (chain_seed_b < vc
                        && !std::binary_search(chain_island.begin(), chain_island.end(), chain_seed_b)) {
                        paint_bucket_walls(pm, input.bucket_paint_walls ? shown.data() : nullptr, chain_seed_b,
                                           kPaintTolerance, chain_block_b);
                        paint_bucket_island(pm, chain_block_b.data(), chain_seed_b, chain_island_b);
                        // A vertex both floods reach is filled once, by the clicked half.
                        size_t w = 0;
                        for (uint32_t v : chain_island_b)
                            if (!std::binary_search(chain_island.begin(), chain_island.end(), v))
                                chain_island_b[w++] = v;
                        chain_island_b.resize(w);
                    }
                }
                chain_id++;
            }
            rep.chain = chain_id;
            island = chain_island;
            paint_bucket_edge(pm, chain_block.data(), island, input.brush_hardness, feather,
                              0.5f * feather * (float)rep.n, edge);
            const float* cv = nullptr;
            if (gradient) {
                paint_cover_gradient(pm, island, a, b, value);
                cv = value.data();
            } else if (!solid) {
                // The click's frame: its normal, and the camera's up laid onto the
                // surface there, so Rotate 0 reads upright from where you look.
                // (surface_at(A) ran last on this path, so click_n is A's.)
                Vec3 n{click_n[0], click_n[1], click_n[2]};
                Vec3 cam_fwd = (camera.target - camera.get_position()).normalized();
                Vec3 cam_right = cam_fwd.cross(Vec3{0, 1, 0}).normalized();
                Vec3 cam_up = cam_right.cross(cam_fwd).normalized();
                Vec3 up = cam_up - n * n.dot(cam_up);
                if (up.length() < 1e-3f) up = cam_right - n * n.dot(cam_right);
                up = up.normalized();
                Vec3 right = up.cross(n).normalized();
                const float frame[9] = {right.x, right.y, right.z, up.x, up.y, up.z, n.x, n.y, n.z};
                // Size = one tile across the brush circle at the clicked spot, so
                // the ring shows the repeat before you click.
                const AlphaEntry& pe = fill_patterns().get(pattern);
                paint_cover_triplanar(pm, island, pe.data.data(), pe.w, pe.h,
                                      2.0f * input.brush_size * wpp,
                                      input.fill_angle * 3.14159265f / 180.0f, a, frame, value);
                cv = value.data();
            }
            UndoEntry e;
            e.kind = UndoEntry::Kind::PAINT;
            e.paint_layer_id = paint_layers_active_id(pm.paint_layers);
            paint_bucket_apply(pm, island, main_c, second_c, cv, edge.data(), input.bucket_erase,
                               input.brush_strength, e.verts, e.old_color, e.new_color);
            // Mirror X: the other half, the same fill seen in a mirror: gradient ends and
            // the pattern's frame reflected across x = 0 (so a pattern comes out mirrored,
            // as a mirrored stroke does). Same undo entry: one Ctrl+Z takes both halves.
            size_t mirrored = 0;
            if (input.mirror_x && !chain_island_b.empty()) {
                static std::vector<uint32_t> island_b, first;
                static std::vector<float> value_b, edge_b;
                island_b = chain_island_b;
                paint_bucket_edge(pm, chain_block_b.data(), island_b, input.brush_hardness, feather,
                                  0.5f * feather * (float)rep.n, edge_b);
                // The feather band appends walled verts; any the clicked half already
                // painted stay as they are.
                first = island;
                std::sort(first.begin(), first.end());
                size_t w = 0;
                for (size_t k = 0; k < island_b.size(); k++)
                    if (!std::binary_search(first.begin(), first.end(), island_b[k])) {
                        island_b[w] = island_b[k]; edge_b[w] = edge_b[k]; w++;
                    }
                island_b.resize(w); edge_b.resize(w);
                const float* cvb = nullptr;
                const float am[3] = {-a[0], a[1], a[2]};
                if (gradient) {
                    const float bm[3] = {-b[0], b[1], b[2]};
                    paint_cover_gradient(pm, island_b, am, bm, value_b);
                    cvb = value_b.data();
                } else if (!solid) {
                    Vec3 n{-click_n[0], click_n[1], click_n[2]};
                    Vec3 cam_fwd = (camera.target - camera.get_position()).normalized();
                    Vec3 cam_right = cam_fwd.cross(Vec3{0, 1, 0}).normalized();
                    Vec3 cam_up = cam_right.cross(cam_fwd).normalized();
                    // The clicked half's frame, reflected: x of every axis flips.
                    Vec3 n0{click_n[0], click_n[1], click_n[2]};
                    Vec3 up = cam_up - n0 * n0.dot(cam_up);
                    if (up.length() < 1e-3f) up = cam_right - n0 * n0.dot(cam_right);
                    up = up.normalized();
                    Vec3 right = up.cross(n0).normalized();
                    const float frame_b[9] = {-right.x, right.y, right.z, -up.x, up.y, up.z, n.x, n.y, n.z};
                    const AlphaEntry& pe = fill_patterns().get(pattern);
                    paint_cover_triplanar(pm, island_b, pe.data.data(), pe.w, pe.h,
                                          2.0f * input.brush_size * wpp,
                                          input.fill_angle * 3.14159265f / 180.0f, am, frame_b, value_b);
                    cvb = value_b.data();
                }
                const size_t before = e.verts.size();
                paint_bucket_apply(pm, island_b, main_c, second_c, cvb, edge_b.data(), input.bucket_erase,
                                   input.brush_strength, e.verts, e.old_color, e.new_color);
                mirrored = e.verts.size() - before;
                std::printf("[bucket] mirror: seed %u, reached %zu verts, changed %zu\n",
                            chain_seed_b, island_b.size(), mirrored);
            } else if (input.mirror_x) {
                std::printf("[bucket] mirror: no second fill (%s)\n",
                            chain_seed_b < pm.vertex_count() ? "the twin is inside the clicked island"
                                                             : "no surface at the mirrored spot");
            }
            const double ms = (glfwGetTime() - t0) * 1000.0;
            std::printf("[bucket] seed %u, %s, hardness %.2f, repeat %d%s: reached %zu / %u verts, changed %zu, %.1f ms%s\n",
                        seed, fill_patterns().get(solid ? kFillSolid : pattern).name.c_str(),
                        input.brush_hardness, rep.n, input.bucket_paint_walls ? ", stops at paint" : "",
                        island.size(), pm.vertex_count(), e.verts.size(), ms,
                        input.bucket_erase ? " (erase)" : "");
            if (island.empty()) {
                std::snprintf(input.notification, sizeof(input.notification),
                              "That spot is masked");
                input.notification_timer = 1.5f;
            } else if (!e.verts.empty()) {
                rep.top_n = e.verts.size(); rep.top_v = e.verts[0]; rep.top_c = e.new_color[0];
                scene.sync_color_partial_entity(scene.active_entity().id, e.verts);
                scene.active_undo().push(std::move(e));
                rep.depth = scene.active_undo().undo_depth();
                repeats.push_back(rep);
                if (repeats.size() > 64) repeats.erase(repeats.begin());
            }
        }
    }
}

// The size guards (subdivide, remesh) predict the biggest single GPU buffer a triangle
// count needs and hold it against the device's limit: the index list and the CSR
// adjacency list, 12 B/tri each. (Until 2026-11-11 the pick pass kept a flat copy of
// the mesh at 36 B/tri, which this figure missed; that copy is gone.)
static const uint64_t kBiggestBufferBytesPerTri = 12ull;
// Level switch, delete-top-level, focus and snap views: camera and multires ops that run
// between the pen-down sampling and the stroke.
void app_ops_levels_and_views(App& a) {
    auto& input = a.input;
    auto& scene = a.scene;
    auto& mesh = a.mesh;
    auto& multires = a.multires;
    auto& camera = a.camera;
    auto& compute = a.compute;
    auto& brush_stroke = a.brush_stroke;
    auto& xforms = a.xforms;
    auto& app_state = a.app_state;
    auto& mesh_center = a.mesh_center;
    auto& mesh_radius = a.mesh_radius;
    auto& screen_buffers_dirty = a.screen_buffers_dirty;
    auto& max_level = a.max_level;
    auto& swallow_level_switch = a.swallow_level_switch;
    auto print_undo_top = [&](const char* tag) { app_print_undo_top(a, tag); };
    auto refresh_active_gpu_residency = [&]() { app_refresh_active_gpu_residency(a); };
    auto arm_geometry_handoff = [&](const Mesh& m) { app_arm_geometry_handoff(a, m); };
    gpu::user_memory_gb = input.gpu_memory_gb;   // Settings -> the seam, where the size rules live
    // A remesh job owns the mesh until its last step: no level switch under it.
    if (input.remesh_in_progress || input.qdt_busy) input.level_switch_delta = 0;
    // Multires level switch (D / Shift-D post-lock). Recorded on the undo
    // timeline as a LEVEL entry so Ctrl-Z retraces the literal action sequence
    // (…draw, subd-up, draw, subd-down…) with the view level following along.
    if (input.level_switch_delta != 0 && swallow_level_switch) {
        // Drop input queued while the previous switch froze the frame —
        // keymashing D must not stack further multi-second builds.
        input.level_switch_delta = 0;
    }
    swallow_level_switch = false;
    if (input.level_switch_delta != 0 && app_state != AppState::IDLE) {
        // Mid-stroke D: the cascade would rebuild the mesh under the live
        // brush (pen-down FBO cache, GPU accumulators, dirty lists all
        // reference the old buffers) — crash. Level switch is idle-only.
        input.level_switch_delta = 0;
    }
    // A Yolo whose level-up was dropped above must not wave a later one through.
    if (input.level_switch_delta == 0) input.subdiv_confirmed = false;
    if (input.level_switch_delta != 0) {
        int delta = input.level_switch_delta;
        input.level_switch_delta = 0;
        const int from   = multires->current_level;
        const int target = from + delta;
        bool deferred = false;   // web: a big switch waits one frame behind its notice
        // Subdivision guard: before going up a level, predict the largest
        // resulting GPU buffer against the limits the device actually granted.
        // Subdividing quadruples tris. Refusing here beats attempting the build
        // and losing the device (WebGPU treats an over-limit buffer as a
        // validation error -> device loss).
        if (delta > 0 && target > max_level) {
            // Said here, before the web's "will freeze" notice below, which would
            // otherwise promise a switch that the level cap then silently drops.
            std::snprintf(input.notification, sizeof(input.notification),
                          "Highest subdivision level reached (L%d)", max_level);
            input.notification_timer = 3.0f;
            delta = 0;
        }
        if (delta > 0) {
            const uint64_t tris_next  = (uint64_t)mesh->tri_count() * 4ull;
            const uint64_t bytes_next = tris_next * kBiggestBufferBytesPerTri;
            const gpu::DeviceLimits dl = gpu::device_limits();
            const uint64_t budget = dl.max_buffer_size < dl.max_storage_binding_size
                                  ? dl.max_buffer_size : dl.max_storage_binding_size;
            if (bytes_next > budget) {
                std::snprintf(input.notification, sizeof(input.notification),
                              "Subdivision would exceed GPU limits (%.1fM tris)",
                              (double)tris_next / 1e6);
                input.notification_timer = 4.0f;
                std::printf("[multires] refused L%d -> L%d: %.1fM tris needs %llu MB, device grants %llu MB\n",
                            from, target, (double)tris_next / 1e6,
                            (unsigned long long)(bytes_next >> 20),
                            (unsigned long long)(budget >> 20));
                delta = 0;
            } else if (tris_next > gpu::fits_max_tris() && !input.subdiv_confirmed) {
                // It fits the device's limits, but by the Graphics memory setting it is
                // more than the card holds: the machine may crawl (62.9M tris on 10 GB
                // spilled into system RAM, 650 ms a frame) or the driver may give up. The user's call, not ours: ask
                // (flashing skull). Y comes back here as the same level-up with
                // subdiv_confirmed set.
                input.subdiv_confirm_tris = tris_next;
                input.subdiv_confirm_pending = true;
                std::printf("[multires] L%d -> L%d is %.1fM tris: asking first\n",
                            from, target, (double)tris_next / 1e6);
                delta = 0;
            }
        }
#if defined(__EMSCRIPTEN__)
        // The browser's heap is capped (4 GB, CMakeLists). A level-down on a
        // model with tens of millions of tris can need more than is left, and an
        // allocation failure there aborts the whole page, work and all
        // (2026-11-17). Refuse up front instead. "In use" is malloc's live total, not
        // the heap size: the heap never shrinks, so after one big descent its size
        // would refuse every later one. The slack covers fragmentation (big vectors
        // want contiguous space) and the estimate's rounding.
        if (delta < 0 && target >= multires->base_level) {
            const uint64_t need  = projection_memory_estimate(*multires, target);
            const uint64_t used  = mallinfo().uordblks;
            const uint64_t cap   = emscripten_get_heap_max();
            const uint64_t have  = cap > used ? cap - used : 0;
            const uint64_t slack = (uint64_t)256 << 20;
            if (need + slack > have) {
                std::snprintf(input.notification, sizeof(input.notification),
                              "Too big to go down a level in the browser (needs %u MB "
                              "more, %u MB left). The desktop app can.",
                              (unsigned)(need >> 20), (unsigned)(have >> 20));
                input.notification_timer = 6.0f;
                std::printf("[project] refused L%d -> L%d on web: needs ~%u MB, %u MB "
                            "left under the heap cap\n", from, target, (unsigned)(need >> 20), (unsigned)(have >> 20));
                delta = 0;
            }
        }
        // Same wall going up: 7.7M -> 30.8M tris aborted the page (bench 2026-11-23). The
        // GPU-limit check above passes, the heap is what runs out.
        if (delta > 0) {
            const uint64_t need  = level_up_memory_estimate(*multires, *mesh, target);
            const uint64_t used  = mallinfo().uordblks;
            const uint64_t cap   = emscripten_get_heap_max();
            const uint64_t have  = cap > used ? cap - used : 0;
            const uint64_t slack = (uint64_t)256 << 20;
            if (need + slack > have) {
                std::snprintf(input.notification, sizeof(input.notification),
                              "Too big to subdivide in the browser (needs %u MB more, %u MB "
                              "left). The desktop app can.",
                              (unsigned)(need >> 20), (unsigned)(have >> 20));
                input.notification_timer = 6.0f;
                std::printf("[multires] refused L%d -> L%d on web: needs ~%u MB, %u MB "
                            "left under the heap cap\n", from, target, (unsigned)(need >> 20), (unsigned)(have >> 20));
                delta = 0;
            }
        }
        // A big switch freezes the tab for many seconds (~23 s for 7.7M -> 30.8M) and the
        // page can't draw while it runs, so a user sees a hung tab and clicks into it. Say
        // so first: show the notice this frame, run the switch on the next one.
        {
            // When the notice went up; a switch within a second of it is the deferred one.
            // A time, not a flag: a switch dropped in between (a stroke began) can't leave
            // the next big one without its notice.
            static double notice_at = -1e9;
            const bool notice_shown = glfwGetTime() - notice_at < 1.0;
            const double tris_now  = (double)mesh->tri_count();
            const double tris_then = delta > 0 ? tris_now * 4.0 : tris_now / 4.0;
            const bool big = delta != 0 && std::max(tris_now, tris_then) >= 8e6;
            if (big && !notice_shown) {
                std::snprintf(input.notification, sizeof(input.notification),
                              "%s to %.1fM tris - the page will freeze for a while, "
                              "please wait", delta > 0 ? "Subdividing" : "Going down",
                              tris_then / 1e6);
                input.notification_timer = 4.0f;
                input.level_switch_delta = delta;   // run it next frame; subdiv_confirmed rides along
                notice_at = glfwGetTime();
                delta = 0;
            } else if (big) {
                notice_at = -1e9;
            }
            deferred = input.level_switch_delta != 0;
        }
#endif
        // Good for the one switch it was given for; a deferred switch keeps it for its real run.
        if (!deferred) input.subdiv_confirmed = false;
        const double switch_t0 = glfwGetTime();
        // Level-up memory, logged so level_up_memory_estimate can be calibrated (web: heap
        // size, which never shrinks, so "peak" is the high-water mark; native: VmHWM).
        const size_t up_mem0 = mem_now_mb();
        const size_t up_est  = delta > 0 ? level_up_memory_estimate(*multires, *mesh, target) >> 20 : 0;
        if (delta > 0) mem_peak_reset();
        if (delta != 0 && target >= multires->base_level && target <= max_level) {
            scene.materialize_active_cpu();  // 2b: projection/cascade read disp/base
            multires_adopt_quads(*multires, *mesh);   // quads paired after the lock reach the levels too
            UndoEntry lvl_e;
            lvl_e.kind       = UndoEntry::Kind::LEVEL;
            lvl_e.from_level = from;
            lvl_e.to_level   = target;
            if (delta < 0) {
                // Auto-project before descending: bake detail from L_max down to
                // target. The snapshot rides on the LEVEL entry — undo restores it,
                // redo replays the projection.
                const int L_max = multires->base_level + (int)multires->disp.size();
                const size_t mem0 = mem_now_mb();
                const size_t est  = projection_memory_estimate(*multires, target) >> 20;
                mem_peak_reset();
                // The live mesh is rebuilt below; its level's topology goes back to the
                // cache first so the projection finds it warm (see LevelTopo::on_live).
                multires_reclaim_live_topo(*multires, *mesh);
                capture_projection_snapshot(*multires, target, lvl_e.before);
                ProjectionStats ps = project_down_to_level(*multires, target);
                std::printf("[project] auto L%d -> L%d in %.2f ms | memory %zu MB before, "
                            "peak %zu MB (estimate +%zu), undo copy %zu MB\n", L_max, target,
                            ps.elapsed_ms, mem0, mem_peak_mb(), est,
                            lvl_e.before.bytes() >> 20);
                report_projection_check(ps);
            }
            scene.active_undo().push(std::move(lvl_e));
            multires->current_level = target;
            bench::pd_arm_level(compute.gpu_dev);
            multires_sync_paint(*multires, *mesh);
            bench::pd_mark("level: sync paint"); memtrace_level("app: sync paint");
            if (scene.alive_count() <= 1) {
                // Paint/mask ride the cascade (finest-level planes) — no
                // save/restore needed across the rebuild.
                cascade_to_level(*multires, *mesh, target, &compute, true);
                bench::pd_mark("level: cascade"); memtrace_level("app: cascade done");
                arm_geometry_handoff(*mesh);
                bench::pd_mark("level: geometry handoff"); memtrace_level("app: geometry handoff");
                scene.refresh_mirror_map();
                bench::pd_mark("level: mirror map"); memtrace_level("app: mirror map");
                scene.sync();  // rebinds active: rebuilds adjacency from new topology
                bench::pd_mark("level: scene sync (adjacency)"); memtrace_level("app: scene sync");
            } else {
                Mesh solo;
                multires_reclaim_live_topo(*multires, *mesh);   // *mesh is replaced by solo
                cascade_to_level(*multires, solo, target, &compute, true);
                arm_geometry_handoff(solo);
                scene.splice_active(solo);  // splice_active marks topo dirty
                scene.refresh_mirror_map();
            }
            refresh_active_gpu_residency();
            bench::pd_mark("level: gpu residency"); memtrace_level("app: gpu residency");
            mesh->compute_bounding_sphere(mesh_center, mesh_radius);
            screen_buffers_dirty = true;
            std::printf("[multires] switched to level %d (%u verts, %u tris) in %.1f ms\n",
                        target, mesh->vertex_count(), mesh->tri_count(),
                        (glfwGetTime() - switch_t0) * 1000.0);
            if (delta > 0)
                std::printf("[multires] level-up L%d -> L%d memory %zu MB before, peak %zu MB "
                            "(estimate +%zu)\n", from, target, up_mem0, mem_peak_mb(), up_est);
            print_undo_top("level-switch");
            {
                char tag[48];
                std::snprintf(tag, sizeof tag, "after switch L%d -> L%d", from, target);
                gpu::dump_live_buffers(tag);
            }
            // A switch slow enough to freeze the frame has stale input queued
            // behind it (GLFW delivers it all in the next poll) — swallow it.
            if (glfwGetTime() - switch_t0 > 0.15)
                swallow_level_switch = true;
        }
    }

    // Delete the highest subdivision level (burger menu -> Y/N confirm).
    // Destructive and deliberately NOT undoable: the whole point is to hand
    // the top layer's memory back, and an undo entry holding it would give
    // exactly none of that back. The history is cleared instead — its STROKE
    // entries carry vert ids from a level that no longer exists, and a LEVEL
    // entry replaying upward would resurrect the level as a flat zero layer.
    if (input.drop_level_requested) {
        input.drop_level_requested = false;
        const int L_max = multires->base_level + (int)multires->disp.size();
        if (!multires->locked || multires->disp.empty()) {
            std::snprintf(input.notification, sizeof(input.notification),
                          "No subdivision level to delete");
            input.notification_timer = 2.5f;
        } else if (app_state != AppState::IDLE) {
            // Same reason the level switch is idle-only: the cascade would
            // rebuild the mesh out from under a live stroke.
            std::snprintf(input.notification, sizeof(input.notification),
                          "Finish the stroke first");
            input.notification_timer = 2.0f;
        } else {
            const double drop_t0 = glfwGetTime();
            scene.mark_edited();
            const int target = L_max - 1;
            scene.materialize_active_cpu();  // projection/cascade read disp/base

            // Bake first, then drop: the same inverse-Loop projection a level-down
            // does, so the form survives into the layer below and only the
            // residual detail dies with the layer.
            multires_reclaim_live_topo(*multires, *mesh);   // live mesh is rebuilt below
            ProjectionStats ps = project_down_to_level(*multires, target);
            report_projection_check(ps);
            // Only forced down if the view was ON the layer being removed —
            // deleting L5 while editing at L3 must leave you at L3.
            if (multires->current_level > target) multires->current_level = target;
            const int view = multires->current_level;
            multires_sync_paint(*multires, *mesh);   // fold paint in BEFORE the planes shrink
            multires_drop_top_level(*multires);

            scene.active_undo().clear(&compute);
            xforms.clear();          // history wiped means history wiped
            // Grow-only GPU mirror still sized for the removed level; drop it
            // so the refresh below re-allocates at the new (smaller) level.
            scene.active_entity().multires_gpu.cleanup();

            if (scene.alive_count() <= 1) {
                cascade_to_level(*multires, *mesh, view, &compute, true);
                arm_geometry_handoff(*mesh);
                scene.refresh_mirror_map();
                scene.sync();
            } else {
                Mesh solo;
                cascade_to_level(*multires, solo, view, &compute, true);
                arm_geometry_handoff(solo);
                scene.splice_active(solo);
                scene.refresh_mirror_map();
            }
            refresh_active_gpu_residency();
            mesh->compute_bounding_sphere(mesh_center, mesh_radius);
            screen_buffers_dirty = true;
            std::snprintf(input.notification, sizeof(input.notification),
                          "Deleted subdiv level %d - max is now L%d (%.2fM tris here)",
                          L_max, target, (double)mesh->tri_count() / 1e6);
            input.notification_timer = 3.0f;
            std::printf("[multires] delete L%d: projected in %.2f ms, max now L%d, "
                        "viewing L%d (%u verts, %u tris), total %.1f ms\n",
                        L_max, ps.elapsed_ms, target, view, mesh->vertex_count(),
                        mesh->tri_count(), (glfwGetTime() - drop_t0) * 1000.0);
        }
    }

    // Handle focus request (F key)
    if (input.focus_requested) {
        input.focus_requested = false;
        mesh->compute_bounding_sphere(mesh_center, mesh_radius);
        // Retopo (0) frames the piece being worked on (retopo_focus).
        const bool framed = input.interaction_mode == InputState::InteractionMode::RETOPO
                         && retopo_focus(a.scene.active_entity().retopo, camera, mesh_radius);
        if (!framed) {
            camera.set_target(brush_stroke.last_stroke_valid ? brush_stroke.last_stroke_pos : mesh_center);
            camera.distance = std::max(camera.distance * 0.675f, mesh_radius * 0.05f);
        }
        screen_buffers_dirty = true;
    }

    // Snap views (F1/F2/F3)
    if (input.snap_view_requested != InputState::SnapView::NONE) {
        mesh->compute_bounding_sphere(mesh_center, mesh_radius);
        camera.set_target(mesh_center);
        camera.distance = mesh_radius * 2.5f;
        switch (input.snap_view_requested) {
            case InputState::SnapView::FRONT:
                camera.yaw = 0.0f;
                camera.pitch = 0.0f;
                break;
            case InputState::SnapView::SIDE:
                camera.yaw = (float)(M_PI / 2.0);
                camera.pitch = 0.0f;
                break;
            case InputState::SnapView::TOP:
                camera.yaw = 0.0f;
                camera.pitch = (float)(M_PI / 2.0 - 0.001);
                break;
            default: break;
        }
        input.snap_view_requested = InputState::SnapView::NONE;
        screen_buffers_dirty = true;
    }
}

// Remesh and SDF merge: both span frames, one budgeted step each, so their panels
// show real progress and the window keeps drawing.
void app_topology_changed(App& a);
// ---- Masked remesh: Local Patch Layout (local-patch-layout-spec.md, C4) ----------------------------------------
// Remesh with a mask: what is masked (0.5 and up) stays exactly as it is, the rest is re-laid as quads, each
// unmasked piece both ways (one patch with a support loop along the mask edge; traced like Quad Patch Layout) and
// the better kept. Mirror on: a piece with an unmasked twin across x = 0 is laid once and copied over. The Detail
// slider scales the density (x1 = the mask edge's). Runs on a thread (the web: the layout's fiber, a slice
// between frames), written back as one TOPO undo entry. Not on UVs or paint layers.
namespace {
struct LocalRun {
    patch_layout::LocalMesh in, out;
    std::vector<char> in_r;
    patch_layout::LocalBorder b;
    patch_layout::LocalStats st;
    std::string audit;
    bool ok = false, clean = false;
    std::atomic<bool> done{false};
    uint32_t entity = 0, vc = 0, tc = 0;
    double t0 = 0;
    bool levels = false;      // it had subdivision levels: they go, as with the ordinary remesh (rescue copy for undo)
    bool gpu = false;         // C2 (each piece traced) needs the layout's GPU stages: native GL and the web
    bool mirror = false;      // twin pieces laid once, copied across x = 0
    double detail = 1.0;      // the remesh Detail slider
    bool guide = false;       // the new quads follow the old ones' directions (LocalOptions::guide_old)
    int blend_rings = 0;      // the seam relaxed this many rings into the masked side (local_seam_relax), 0 = off
    patch_layout::MirrorStats ms;
};
std::shared_ptr<LocalRun> g_local;

void local_run(LocalRun& r) {
    r.ok = false;
    patch_layout::local_border(r.in, r.in_r, r.b);
    std::printf("[masked-remesh] border: %s%s | %zu loop(s), %zu piece(s) | fixes: %d split quads, %d pinches, %d parity\n",
                r.b.ok ? "ok" : "NOT LAYABLE: ", r.b.ok ? "" : r.b.why.c_str(), r.b.loops.size(), r.b.comps.size(),
                r.b.pulled_halves, r.b.pinch_fixes, r.b.parity_moves);
    if (r.b.ok) {
        patch_layout::LocalOptions lo;
        lo.trace = false;
        lo.detail = r.detail;
        lo.guide_old = r.guide;
#ifdef CHISEL_LAYOUT_GPU_WEB
        if (r.gpu) {   // the fiber's job: the app's own device
            lo.trace = true;
            lo.count_solver = layout_gpu::solve_counts; lo.field_solver = layout_gpu::solve_field;
            lo.loop_solver = layout_gpu::trace_loops; lo.relax_solver = layout_gpu::relax;
        }
#endif
#ifdef CHISEL_LAYOUT_GPU_APP
        // the traced layout (C2) on the GPU, in the hidden window's context Patch Layout uses (layout_gpu.h);
        // without it, one patch per piece (C1/C3), rings skipped.
        struct Hold { bool on = false; ~Hold() { if (on) layout_gpu::app_end(); } } hold;
        hold.on = r.gpu && layout_gpu::app_begin();
        if (hold.on) {
            lo.trace = true;
            lo.count_solver = layout_gpu::solve_counts; lo.field_solver = layout_gpu::solve_field;
            lo.loop_solver = layout_gpu::trace_loops; lo.relax_solver = layout_gpu::relax;
        }
#endif
        r.ok = r.mirror ? patch_layout::local_lay_mirrored(r.in, r.in_r, r.b, lo, r.out, r.st, r.ms)
                        : patch_layout::local_lay(r.in, r.in_r, r.b, lo, r.out, r.st);
        if (r.ok) r.clean = patch_layout::local_audit(r.in, r.in_r, r.out, r.audit);
        if (r.ok && r.clean && r.blend_rings > 0) {   // after the audit: it checks the kept points never moved
            const auto tb = std::chrono::steady_clock::now();
            const int n = patch_layout::local_seam_relax(r.in, r.in_r, r.out, 10, r.blend_rings);
            std::printf("[masked-remesh] seam blend: %d points, %d kept rings past the mask edge, 10 rounds, %.0f ms\n", n,
                        r.blend_rings, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tb).count());
        }
        std::printf("[masked-remesh] %d piece(s) laid, %d skipped%s%s | %d quads, %d new points (%d spare ids) | poles inside %d"
                    " | stretch p90 %.2f, lean p90 %.0f | %.0f ms\n",
                    r.st.pieces, r.st.skipped, r.st.why.empty() ? "" : ": ", r.st.why.c_str(), r.st.quads, r.st.new_verts,
                    r.st.spare_ids, r.st.poles_in, r.st.stretch_p90, r.st.lean_p90, r.st.ms);
        if (r.ok) std::printf("%s\n", r.audit.c_str());
    }
    r.done.store(true);
}
}  // namespace

static bool app_masked_remesh_start_on(App& a, bool levels);
// The Remesh key with a mask lands here instead of the triangle remesher. True = taken (started or refused).
static bool app_masked_remesh_start(App& a) {
    auto& input = a.input;
    auto& scene = a.scene;
    MeshEntity& ent = scene.active_entity();
    Mesh& m = ent.mesh;
    const uint32_t vc = m.vertex_count(), tc = m.tri_count();
    bool kept = false, free_ = false;
    for (float x : m.mask) { if (x >= 0.5f) kept = true; else free_ = true; }
    if (m.mask.size() != vc || !kept) return false;          // no mask: the ordinary remesh
    auto refuse = [&](const char* why) {
        std::snprintf(input.notification, sizeof(input.notification), "%s", why);
        input.notification_timer = 6.0f;
        std::printf("[masked-remesh] refused: %s\n", why);
        input.remesh_in_progress = false;
        return true;
    };
    if (!free_) return refuse("Masked remesh: everything is masked, nothing to re-lay");
    if (m.has_uv() || m.texture || m.normal_map) return refuse("Masked remesh: not on a mesh with UVs yet");
    if (!m.paint_layers.empty()) return refuse("Masked remesh: not on a mesh with paint layers yet");
    if (g_local) return true;
    // Subdivision levels: the level on screen is re-laid and the stack goes, as with the ordinary remesh (its
    // dialog says so); Undo reaches the rescue copy taken here, which keeps the levels.
    const bool levels = ent.multires.locked && (!ent.multires.disp.empty() || ent.multires.current_level != ent.multires.base_level);
    if (levels) {
        app_take_rescue(a, "masked remesh");
        return app_masked_remesh_start_on(a, true);
    }
    return app_masked_remesh_start_on(a, false);
}

static bool app_masked_remesh_start_on(App& a, bool levels) {
    auto& input = a.input;
    auto& scene = a.scene;
    scene.materialize_active_cpu();   // the rescue may have rebuilt the scene: read it again
    MeshEntity& ent = scene.active_entity();
    Mesh& m = ent.mesh;
    const uint32_t vc = m.vertex_count(), tc = m.tri_count();
    auto refuse = [&](const char* why) {
        std::snprintf(input.notification, sizeof(input.notification), "%s", why);
        input.notification_timer = 6.0f;
        std::printf("[masked-remesh] refused: %s\n", why);
        input.remesh_in_progress = false;
        return true;
    };
    if (m.mask.size() != vc) return refuse("Masked remesh: the mask was lost on the way (rescue copy)");
    auto run = std::make_shared<LocalRun>();
    run->levels = levels;
    run->mirror = input.mirror_x;
    run->detail = input.remesh_detail;
    run->guide = input.masked_remesh_guide;
    run->blend_rings = input.masked_remesh_blend ? 3 : 0;
    if (const char* e = std::getenv("CHISEL_MASKED_BLEND_RINGS")) run->blend_rings = std::max(0, std::atoi(e));
    run->entity = ent.id; run->vc = vc; run->tc = tc;
    run->t0 = glfwGetTime();
    run->in.V.resize(3 * size_t(vc));
    for (uint32_t v = 0; v < vc; ++v) { run->in.V[3 * v] = m.pos_x[v]; run->in.V[3 * v + 1] = m.pos_y[v]; run->in.V[3 * v + 2] = m.pos_z[v]; }
    run->in.F.assign(m.indices.begin(), m.indices.end());
    if (m.quad_diag.size() == tc) run->in.quad_diag = m.quad_diag;
    else run->in.quad_diag.assign(tc, 0xFF);
    // the region: a triangle whose face (its quad, or itself) has every corner under 0.5
    std::vector<int32_t> mate;
    if (!m.quad_mates(mate)) mate.assign(tc, -1);
    auto free_tri = [&](int32_t t) {
        for (int k = 0; k < 3; ++k) if (m.mask[m.indices[3 * size_t(t) + k]] >= 0.5f) return false;
        return true;
    };
    run->in_r.assign(tc, 0);
    int nr = 0;
    for (uint32_t t = 0; t < tc; ++t)
        if (free_tri(int32_t(t)) && (mate[t] < 0 || free_tri(mate[t]))) { run->in_r[t] = 1; ++nr; }
    if (!nr) return refuse("Masked remesh: no whole unmasked face to re-lay");
    // dev: CHISEL_LOCAL_DUMP=PREFIX saves what the layout gets, for chisel-layout MESH local --mask (PREFIX.obj,
    // PREFIX-mask.txt; chisel-debug.sh sets it): a failed hand test replays headless
    if (const char* dp = std::getenv("CHISEL_LOCAL_DUMP")) {
        const std::string pre(dp);
        const bool ok = patch_layout::save_obj_local(pre + ".obj", run->in);
        if (FILE* f = std::fopen((pre + "-mask.txt").c_str(), "w")) {
            for (uint32_t v = 0; v < vc; ++v) std::fprintf(f, "%g\n", double(m.mask[v]));
            std::fclose(f);
        }
        std::printf("[masked-remesh] dev: input saved to %s.obj / -mask.txt%s\n", pre.c_str(), ok ? "" : " (obj FAILED)");
    }
#ifdef CHISEL_LAYOUT_GPU_APP
    run->gpu = layout_gpu::app_context();   // here: the main thread makes windows
#elif defined(CHISEL_LAYOUT_GPU_WEB)
    run->gpu = true;
#endif
    std::printf("[masked-remesh] %u v / %u t, %d tris unmasked: laying them (%s, detail x%.2f%s)\n", vc, tc, nr,
                run->gpu ? "each piece both ways, the better kept" : "one patch per piece, sized to the mask edge",
                run->detail, run->mirror ? ", mirror: twins copied" : "");
    input.remesh_in_progress = true;
    input.remesh_progress = 0.5f;
    g_local = run;
#ifdef CHISEL_LAYOUT_GPU_WEB
    // no threads: the layout's fiber, pumped between frames, so the window keeps drawing
    if (!web_layout_run_job([run]() { local_run(*run); })) {
        g_local.reset();
        return refuse("Masked remesh: a Quad Patch Layout is still running, try again when it's done");
    }
#elif defined(__EMSCRIPTEN__)
    local_run(*run);          // no threads here: the frame waits
#else
    std::thread([run]() { local_run(*run); }).detach();
#endif
    return true;
}

// Each frame: a finished run is written into the mesh (if it's still the mesh it was made from).
static void app_masked_remesh_poll(App& a) {
    if (!g_local || !recorder::job_done("local_remesh", g_local->done)) return;
    std::shared_ptr<LocalRun> run = std::move(g_local);
    // scripted run (CHISEL_AUTO_REMESH + CHISEL_AUTO_QUIT): written back below, then [CHISEL_AUTO_SAVE] and quit
    struct AutoQuit {
        App& a;
        ~AutoQuit() {
            if (!std::getenv("CHISEL_AUTO_REMESH") || !std::getenv("CHISEL_AUTO_QUIT")) return;
            if (const char* sp = std::getenv("CHISEL_AUTO_SAVE")) {
                ProjectData proj;
                app_build_project(a, proj);
                std::printf("[auto-save] %s -> %d\n", sp, (int)save_project(sp, proj));
            }
            std::fflush(stdout);
            debug_console::pump();
            std::_Exit(0);
        }
    } auto_quit{a};
    auto& input = a.input;
    auto& scene = a.scene;
    input.remesh_in_progress = false;
    MeshEntity& ent = scene.active_entity();
    Mesh& m = ent.mesh;
    const double secs = glfwGetTime() - run->t0;
    auto say = [&](const char* fmt, auto... args) {
        std::snprintf(input.notification, sizeof(input.notification), fmt, args...);
        input.notification_timer = 8.0f;
        std::printf("[masked-remesh] %s\n", input.notification);
    };
    if (ent.id != run->entity || m.vertex_count() != run->vc || m.tri_count() != run->tc) {
        say("%s", "Masked remesh: the mesh changed while it ran, nothing written");
        return;
    }
    if (!run->b.ok) { say("Masked remesh: %s", run->b.why.c_str()); return; }
    if (!run->ok) { say("Masked remesh: nothing laid (%s)", run->st.why.c_str()); return; }
    if (!run->clean) { say("%s", "Masked remesh: the kept part would change (audit), nothing written"); return; }
    const patch_layout::LocalMesh& o = run->out;
    const uint32_t vc0 = run->vc, tc0 = run->tc;
    const uint32_t vc1 = uint32_t(o.V.size() / 3), tc1 = uint32_t(o.quad_diag.size());
    auto patch = std::make_shared<quad_dyntopo::TopoPatch>();
    quad_dyntopo::TopoPatch& p = *patch;
    p.vc0 = vc0; p.vc1 = vc1; p.tc0 = tc0; p.tc1 = tc1;
    for (uint32_t sl = 0; sl < std::max(tc0, tc1); ++sl) {
        bool same = sl < tc0 && sl < tc1 && m.quad_diag.size() == tc0 && m.quad_diag[sl] == o.quad_diag[sl];
        for (int k = 0; k < 3 && same; ++k) same = m.indices[3 * size_t(sl) + k] == uint32_t(o.F[3 * size_t(sl) + k]);
        if (same) continue;
        p.slots.push_back(sl);
        for (int k = 0; k < 3; ++k) {
            p.idx0.push_back(sl < tc0 ? m.indices[3 * size_t(sl) + k] : 0);
            p.idx1.push_back(sl < tc1 ? uint32_t(o.F[3 * size_t(sl) + k]) : 0);
        }
        p.qd0.push_back(sl < tc0 && m.quad_diag.size() == tc0 ? m.quad_diag[sl] : 0xFF);
        p.qd1.push_back(sl < tc1 ? o.quad_diag[sl] : 0xFF);
    }
    // the laid vertices: colour / mask / density from the old surface where they landed
    const bool has_c = m.color.size() == vc0, has_m = m.mask.size() == vc0, has_d = m.density.size() == vc0;
    if (vc1 > vc0) {
        p.add_pos.resize(3 * size_t(vc1 - vc0));
        if (has_c) p.add_color.assign(vc1 - vc0, 0xFFFFFFFFu);
        if (has_m) p.add_mask.assign(vc1 - vc0, 0.0f);
        if (has_d) p.add_density.assign(vc1 - vc0, 0.5f);
    }
    const auto& st = run->st;
    for (size_t i = 0; i < st.new_ids.size(); ++i) {
        const uint32_t v = uint32_t(st.new_ids[i]);
        const float x = float(o.V[3 * size_t(v)]), y = float(o.V[3 * size_t(v) + 1]), z = float(o.V[3 * size_t(v) + 2]);
        uint32_t col = 0xFFFFFFFFu; float mk = 0.0f, dn = 0.5f;
        const int t = st.src_tri[i];
        if (t >= 0) {
            const uint32_t* c = &m.indices[3 * size_t(t)];
            const float* w = &st.src_bary[3 * i];
            if (has_c) {
                float ch[4] = {0, 0, 0, 0};
                for (int k = 0; k < 3; ++k)
                    for (int j = 0; j < 4; ++j) ch[j] += w[k] * float((m.color[c[k]] >> (8 * j)) & 0xFF);
                col = 0;
                for (int j = 0; j < 4; ++j) col |= uint32_t(std::min(255.0f, std::max(0.0f, ch[j] + 0.5f))) << (8 * j);
            }
            if (has_m) { mk = 0; for (int k = 0; k < 3; ++k) mk += w[k] * m.mask[c[k]]; }
            if (has_d) { dn = 0; for (int k = 0; k < 3; ++k) dn += w[k] * m.density[c[k]]; }
        }
        if (v >= vc0) {
            const size_t k = v - vc0;
            p.add_pos[3 * k] = x; p.add_pos[3 * k + 1] = y; p.add_pos[3 * k + 2] = z;
            if (has_c) p.add_color[k] = col;
            if (has_m) p.add_mask[k] = mk;
            if (has_d) p.add_density[k] = dn;
        } else {   // an old inside id taken over
            p.moved.push_back(v);
            p.moved0.insert(p.moved0.end(), {m.pos_x[v], m.pos_y[v], m.pos_z[v]});
            p.moved1.insert(p.moved1.end(), {x, y, z});
            p.reused.push_back(v);
            if (has_c) { p.recolor0.push_back(m.color[v]); p.recolor1.push_back(col); }
            if (has_m) { p.remask0.push_back(m.mask[v]); p.remask1.push_back(mk); }
            if (has_d) { p.reden0.push_back(m.density[v]); p.reden1.push_back(dn); }
        }
    }
    {   // old points the seam blend slid (local_seam_relax): positions only, the rest of them stays
        std::vector<char> laid(vc0, 0);
        for (int v : st.new_ids) if (uint32_t(v) < vc0) laid[size_t(v)] = 1;
        int nslid = 0;
        for (uint32_t v = 0; v < vc0 && v < vc1; ++v) {
            if (laid[v]) continue;
            const float x = float(o.V[3 * size_t(v)]), y = float(o.V[3 * size_t(v) + 1]), z = float(o.V[3 * size_t(v) + 2]);
            if (x == m.pos_x[v] && y == m.pos_y[v] && z == m.pos_z[v]) continue;
            p.moved.push_back(v);
            p.moved0.insert(p.moved0.end(), {m.pos_x[v], m.pos_y[v], m.pos_z[v]});
            p.moved1.insert(p.moved1.end(), {x, y, z});
            ++nslid;
        }
        if (nslid) std::printf("[masked-remesh] seam blend wrote %d old points\n", nslid);
    }
    quad_dyntopo::topo_patch_apply(m, p, true);
    const int level = run->levels ? 0 : ent.multires.base_level;
    ent.multires = MultiresStack{};
    multires_stack_init_from_lock(ent.multires, m, level, false);
    if (run->levels) {
        // the stack went: no stroke in the history fits the new topology, Undo reaches the rescue copy
        ent.subdiv_level = 0;
        scene.active_undo().clear(&a.compute);
    } else {
        UndoEntry e;
        e.kind  = UndoEntry::Kind::TOPO;
        e.topo  = patch;
        e.level = level;
        scene.active_undo().push(std::move(e));
    }
    scene.mark_edited();
    app_topology_changed(a);
    a.mesh->compute_bounding_sphere(a.mesh_center, a.mesh_radius);
    say("Masked remesh: %d piece(s) re-laid as %d quads%s%s%s (%.1f s)", st.pieces, st.quads,
        run->ms.pairs ? ", mirrored" : "", st.skipped ? ", skipped: " : "", st.skipped ? st.why.c_str() : "", secs);
    if (run->mirror && run->ms.alone) {   // decision 4: a kept twin is never touched, so that side stays as it was
        const size_t at = std::strlen(input.notification);
        std::snprintf(input.notification + at, sizeof(input.notification) - at,
                      " | %d area(s) without an unmasked twin: laid on one side only", run->ms.alone);
    }
}

// ---- Partial quad retopo (road_to_05x.md item 3) -----------------------------------------------------------
// The masked part of the sculpt laid as quads and handed to Retopo as a new island; the sculpt itself never
// changes. Masked remesh lays at the mask edge's own spacing (one support quad per border edge), which on a dense
// sculpt is the sculpt's density; a retopo wants far fewer. So on a COPY: the masked area and a margin round it are
// first coarsened to the retopo's quad size by the tri remesher's rules (tri_dyntopo.cpp, every vertex's target
// the same), the mask carried onto the new points, so the selection's edge becomes a clean loop at that spacing;
// the Patch Layout lays that (masked remesh's engine, selection inverted); the laid points are snapped back onto
// the real sculpt. A thread (the web: the layout's fiber), like masked remesh.
namespace {
struct PartialRun {
    std::vector<float> x, y, z, mask;
    std::vector<uint32_t> idx;
    bool mirror = false, gpu = false;
    float size_pct = 3.0f;   // quad size, % of the model's box diagonal
    uint32_t entity = 0;
    // out
    std::vector<Vec3> v, n;
    std::vector<uint32_t> face_off{0}, faces;
    bool ok = false, twin = false;
    int pieces_failed = 0;
    uint32_t twin_v0 = 0, twin_f0 = 0;   // the twinned pieces' points and faces come last, from these on
    std::string why;
    int quads = 0, tris = 0;
    float edge = 0;
    double ms_coarse = 0, ms_lay = 0, ms_snap = 0;
    std::atomic<bool> done{false};
};
std::shared_ptr<PartialRun> g_partial;

// Quads caved in (a corner bent back against the face's own facing).
int partial_caved(const PartialRun& r) {
    int n = 0;
    for (size_t f = 0; f + 1 < r.face_off.size(); ++f) {
        const uint32_t s0 = r.face_off[f], cnt = r.face_off[f + 1] - s0;
        Vec3 nn(0, 0, 0);
        for (uint32_t k = 0; k < cnt; ++k) {
            const Vec3 a = r.v[r.faces[s0 + k]], bb = r.v[r.faces[s0 + (k + 1) % cnt]];
            nn = nn + Vec3(a.y * bb.z - a.z * bb.y, a.z * bb.x - a.x * bb.z, a.x * bb.y - a.y * bb.x);
        }
        for (uint32_t k = 0; k < cnt; ++k) {
            const Vec3 p0 = r.v[r.faces[s0 + k]], p1 = r.v[r.faces[s0 + (k + 1) % cnt]], p2 = r.v[r.faces[s0 + (k + 2) % cnt]];
            if ((p1 - p0).cross(p2 - p1).dot(nn) < 0) { ++n; break; }
        }
    }
    return n;
}

void partial_run(PartialRun& r) {
    using clk = std::chrono::steady_clock;
    auto ms = [](clk::time_point t) { return std::chrono::duration<double, std::milli>(clk::now() - t).count(); };
    const auto t0 = clk::now();
    struct Done { PartialRun& r; ~Done() { r.done.store(true); } } done{r};
    uint32_t vc = uint32_t(r.x.size()), tc = uint32_t(r.idx.size() / 3);
    auto csr = [&](std::vector<uint32_t>& off, std::vector<uint32_t>& list) {
        off.assign(vc + 1, 0);
        for (uint32_t i : r.idx) off[i + 1]++;
        for (uint32_t v = 0; v < vc; ++v) off[v + 1] += off[v];
        list.assign(r.idx.size(), 0);
        std::vector<uint32_t> fill(off.begin(), off.end() - 1);
        for (uint32_t t = 0; t < tc; ++t) for (int k = 0; k < 3; ++k) list[fill[r.idx[3 * t + k]]++] = t;
    };
    std::vector<uint32_t> off, list;
    csr(off, list);
    auto P = [&](uint32_t v) { return Vec3(r.x[v], r.y[v], r.z[v]); };
    auto sel = [&](uint32_t t) {
        for (int k = 0; k < 3; ++k) if (r.mask[r.idx[3 * t + k]] < 0.5f) return false;
        return true;
    };
    // the quad size: a share of the model's size (the panel's Quad size), so every patch on a model comes out alike
    double area = 0, esum = 0; int en = 0;
    float min_ax = 1e30f;
    for (uint32_t t = 0; t < tc; ++t) {
        if (!sel(t)) continue;
        const Vec3 a = P(r.idx[3 * t]), b = P(r.idx[3 * t + 1]), c = P(r.idx[3 * t + 2]);
        area += 0.5 * (b - a).cross(c - a).length();
        esum += (b - a).length() + (c - b).length() + (a - c).length(); en += 3;
        for (int k = 0; k < 3; ++k) min_ax = std::min(min_ax, std::fabs(r.x[r.idx[3 * t + k]]));
    }
    if (area <= 0) { r.why = "nothing masked: paint the part to retopo with the mask first"; return; }
    float lo3[3] = {1e30f, 1e30f, 1e30f}, hi3[3] = {-1e30f, -1e30f, -1e30f};
    for (uint32_t v = 0; v < vc; ++v) {
        lo3[0] = std::min(lo3[0], r.x[v]); hi3[0] = std::max(hi3[0], r.x[v]);
        lo3[1] = std::min(lo3[1], r.y[v]); hi3[1] = std::max(hi3[1], r.y[v]);
        lo3[2] = std::min(lo3[2], r.z[v]); hi3[2] = std::max(hi3[2], r.z[v]);
    }
    const float diag = std::sqrt((hi3[0] - lo3[0]) * (hi3[0] - lo3[0]) + (hi3[1] - lo3[1]) * (hi3[1] - lo3[1])
                                 + (hi3[2] - lo3[2]) * (hi3[2] - lo3[2]));
    const float L = std::max(diag * r.size_pct * 0.01f, 1e-6f);
    const float e0 = float(esum / std::max(1, en));
    r.edge = L;
    // Pieces: the selection's parts not joined to each other (two legs with the knees left out = four). Each is
    // laid on its own, with its own retries: one stubborn piece no longer drags the others through a mended rim.
    // Mirror on: a piece wholly on one side is laid there and twinned in Retopo vertex for vertex (its mirror
    // piece is dropped), one across the middle is laid whole.
    std::vector<int32_t> vpiece(vc, -1);
    int npieces = 0;
    for (uint32_t v0 = 0; v0 < vc; ++v0) {
        if (r.mask[v0] < 0.5f || vpiece[v0] >= 0) continue;
        std::vector<uint32_t> st{v0}; vpiece[v0] = npieces;
        while (!st.empty()) {
            const uint32_t v = st.back(); st.pop_back();
            for (uint32_t j = off[v]; j < off[v + 1]; ++j) {
                const uint32_t t = list[j];
                if (!sel(t)) continue;
                for (int k = 0; k < 3; ++k) {
                    const uint32_t w = r.idx[3 * size_t(t) + k];
                    if (vpiece[w] < 0) { vpiece[w] = npieces; st.push_back(w); }
                }
            }
        }
        ++npieces;
    }
    const float side_eps = 1e-4f * diag;
    std::vector<char> has_pos(size_t(npieces), 0), has_neg(size_t(npieces), 0);
    std::vector<int> pverts(size_t(npieces), 0);
    for (uint32_t v = 0; v < vc; ++v) {
        const int32_t pi = vpiece[v];
        if (pi < 0) continue;
        ++pverts[size_t(pi)];
        if (r.x[v] > side_eps) has_pos[size_t(pi)] = 1;
        if (r.x[v] < -side_eps) has_neg[size_t(pi)] = 1;
    }
    // what each piece gets: 0 = dropped (a mirror image, or a speck smaller than a quad), 1 = laid whole, 2 = twinned
    std::vector<int> plan(size_t(npieces), 1);
    std::vector<double> parea(size_t(npieces), 0.0);
    for (uint32_t t = 0; t < tc; ++t) {
        if (!sel(t)) continue;
        const int32_t pi = vpiece[r.idx[3 * size_t(t)]];
        const Vec3 a = P(r.idx[3 * t]), b = P(r.idx[3 * t + 1]), c = P(r.idx[3 * t + 2]);
        if (pi >= 0) parea[size_t(pi)] += 0.5 * (b - a).cross(c - a).length();
    }
    int specks = 0;
    if (r.mirror) {
        bool any_pos_only = false;
        for (int pi = 0; pi < npieces; ++pi) any_pos_only |= has_pos[size_t(pi)] && !has_neg[size_t(pi)];
        for (int pi = 0; pi < npieces; ++pi) {
            const bool pos_only = has_pos[size_t(pi)] && !has_neg[size_t(pi)], neg_only = has_neg[size_t(pi)] && !has_pos[size_t(pi)];
            if (any_pos_only ? pos_only : neg_only) plan[size_t(pi)] = 2;
            else if (any_pos_only ? neg_only : pos_only) plan[size_t(pi)] = 0;
        }
    }
    for (int pi = 0; pi < npieces; ++pi) if (plan[size_t(pi)] && parea[size_t(pi)] < double(L) * L) { plan[size_t(pi)] = 0; ++specks; }
    if (specks) std::printf("[partial-retopo] %d speck(s) of mask smaller than a quad: left out\n", specks);
    {
        int whole = 0, twin = 0, drop = 0;
        for (int pi = 0; pi < npieces; ++pi) (plan[size_t(pi)] == 2 ? twin : plan[size_t(pi)] == 1 ? whole : drop)++;
        std::printf("[partial-retopo] %d piece(s): %d laid whole, %d laid and twinned, %d left out (twins, specks)\n",
                    npieces, whole, twin, drop);
        r.twin = twin > 0;
    }
    // the area to coarsen for one piece: its points and enough rings round them for the edge to land on coarse ground
    std::vector<uint32_t> touched;
    const std::vector<uint32_t> oidx = r.idx;                 // the sculpt's triangles (attempts swap in the copy's)
    auto grow = [&](int pi, std::vector<char>& inr) {
        touched.clear();
        for (uint32_t v = 0; v < vc; ++v) if (vpiece[v] == pi) { inr[v] = 1; touched.push_back(v); }
        const int rings = std::max(2, std::min(90, int(std::ceil(3.0f * L / std::max(e0, 1e-9f)))));
        size_t a = 0;
        for (int ring = 0; ring < rings; ++ring) {
            const size_t b = touched.size();
            for (size_t i = a; i < b; ++i) {
                const uint32_t v = touched[i];
                for (uint32_t j = off[v]; j < off[v + 1]; ++j) {
                    const uint32_t* c = &oidx[3 * size_t(list[j])];
                    for (int k = 0; k < 3; ++k) if (!inr[c[k]]) { inr[c[k]] = 1; touched.push_back(c[k]); }
                }
            }
            a = b;
        }
    };
    std::vector<char> near_sel(vc, 0);   // the original triangles to snap back onto: those of every laid piece's area
    for (int pi = 0; pi < npieces; ++pi) if (plan[size_t(pi)]) { std::vector<char> inr(vc, 0); grow(pi, inr); for (uint32_t v = 0; v < vc; ++v) near_sel[v] |= inr[v]; }
    const std::vector<float> ox = r.x, oy = r.y, oz = r.z;   // the sculpt as it is (the copy changes below)
    const std::vector<float> mask0 = r.mask;                  // the selection as asked (attempts overwrite r.mask)
    std::vector<float> omask;                                 // the piece being laid's mask
    size_t vbase = 0, fbase = 0, obase = 1;                   // the output so far (earlier pieces)
    int qbase = 0, tbase = 0;
    std::vector<char> face_twin;                              // per output face: its piece is twinned
    // One coarsen + lay at quad size L. The layout picks its own spacing within that, so the count can miss
    // the ask; the caller re-runs once with L corrected by the miss.
    auto attempt = [&](float L, bool mend) -> bool {
    r.x = ox; r.y = oy; r.z = oz; r.idx = oidx; r.mask = omask;
    r.v.resize(vbase); r.faces.resize(fbase); r.face_off.resize(obase); r.quads = qbase; r.tris = tbase;
    r.edge = L;
    // ---- coarsen (the copy) ----
    auto tc0 = clk::now();
    {
        std::vector<float> ref(vc, L);
        tri_dyntopo::Params p;
        p.size = 1.0f;
        p.collapse_lo = 1.0f;   // the bar is then 0.55 x L, under half the split bar
        p.rounds = 40;
        p.max_new = 2000000;
        tri_dyntopo::MeshView mv;
        mv.x = r.x.data(); mv.y = r.y.data(); mv.z = r.z.data(); mv.vc = vc;
        mv.idx = r.idx.data(); mv.tc = tc; mv.vt_off = off.data(); mv.vt_list = list.data();
        tri_dyntopo::Result res;
        tri_dyntopo::Stats st;
        if (!tri_dyntopo::remesh_region(mv, ref, touched, p, res, st)) { r.why = "the selection is already that coarse?"; return false; }
        std::printf("[partial-retopo] coarsened %d tris to %d (quad size %.4f, sculpt edge %.4f): %d collapses, %d splits, "
                    "%d flips, %.0f ms\n", st.region_tris, st.tris_out, L, e0, st.collapses, st.splits, st.flips, st.ms);
        // apply to the copy: new points (their mask from where they landed), the cut-out's triangles replaced
        const size_t na = res.add_pos.size() / 3;
        for (size_t i = 0; i < res.moved.size(); ++i) {
            const uint32_t v = res.moved[i];
            r.x[v] = res.moved_pos[3 * i]; r.y[v] = res.moved_pos[3 * i + 1]; r.z[v] = res.moved_pos[3 * i + 2];
        }
        for (size_t i = 0; i < na; ++i) {
            r.x.push_back(res.add_pos[3 * i]); r.y.push_back(res.add_pos[3 * i + 1]); r.z.push_back(res.add_pos[3 * i + 2]);
            float mk = 0;
            for (int k = 0; k < 3; ++k) mk += res.add_bary[3 * i + k] * r.mask[res.add_src[3 * i + k]];
            r.mask.push_back(mk);
        }
        std::vector<char> gone(tc, 0);
        for (uint32_t t : res.removed_slots) gone[t] = 1;
        std::vector<uint32_t> I;
        I.reserve(r.idx.size());
        for (uint32_t t = 0; t < tc; ++t) if (!gone[t]) I.insert(I.end(), {r.idx[3 * t], r.idx[3 * t + 1], r.idx[3 * t + 2]});
        I.insert(I.end(), res.tris.begin(), res.tris.end());
        r.idx.swap(I);
    }
    r.ms_coarse = ms(tc0);
    // ---- lay (masked remesh's engine on the coarse copy; R = the selection) ----
    auto tl = clk::now();
    // compact: points no triangle uses any more go (the layout's border finder wants a clean mesh)
    const uint32_t nv = uint32_t(r.x.size()), nt = uint32_t(r.idx.size() / 3);
    std::vector<int32_t> remap(nv, -1);
    patch_layout::LocalMesh in;
    for (uint32_t i : r.idx) if (remap[i] < 0) {
        remap[i] = int32_t(in.V.size() / 3);
        in.V.insert(in.V.end(), {double(r.x[i]), double(r.y[i]), double(r.z[i])});
    }
    std::vector<float> cmask(in.V.size() / 3);
    for (uint32_t v = 0; v < nv; ++v) if (remap[v] >= 0) cmask[size_t(remap[v])] = r.mask[v];
    in.F.resize(r.idx.size());
    for (size_t k = 0; k < r.idx.size(); ++k) in.F[k] = remap[r.idx[k]];
    in.quad_diag.assign(nt, 0xFF);
    std::vector<char> in_r(nt, 0);
    int nr = 0;
    for (uint32_t t = 0; t < nt; ++t) {
        bool all = true;
        for (int k = 0; k < 3; ++k) all &= cmask[size_t(in.F[3 * t + k])] >= 0.5f;
        if (all) { in_r[t] = 1; ++nr; }
    }
    if (!nr) { r.why = "the selection is smaller than one quad: mask more, or lower Quad size"; return false; }
    // Rim mending, on the coarse copy (a retry only: the plain rim lays most selections, and mending it moves the
    // whole layout). All-quad patches need an even number of border edges, and a band (a limb's
    // stretch between two unmasked parts) has its two rims tied together by its rows, so they want the same count:
    // a cone-shaped band's short rim is split until it matches the long one (or an odd rim once). A split cuts a
    // rim edge's selected triangle and the one across it in two; the new point sits on the rim, so it is selected.
    if (mend) {
        auto ek = [](int32_t a, int32_t b) { return a < b ? (uint64_t(uint32_t(a)) << 32) | uint32_t(b) : (uint64_t(uint32_t(b)) << 32) | uint32_t(a); };
        auto split = [&](int32_t a, int32_t c, int32_t t0, int32_t t1) {
            const int32_t m = int32_t(in.V.size() / 3);
            for (int k = 0; k < 3; ++k) in.V.push_back(0.5 * (in.V[3 * size_t(a) + k] + in.V[3 * size_t(c) + k]));
            cmask.push_back(1.0f);
            for (int32_t t : {t0, t1}) {
                int32_t* f = &in.F[3 * size_t(t)];
                int k = 0;
                while (!((f[k] == a && f[(k + 1) % 3] == c) || (f[k] == c && f[(k + 1) % 3] == a))) ++k;
                const int32_t p = f[k], q2 = f[(k + 1) % 3], o = f[(k + 2) % 3];
                f[0] = p; f[1] = m; f[2] = o;                              // p -> m -> o, then m -> q2 -> o
                in.F.insert(in.F.end(), {m, q2, o});
                in.quad_diag.push_back(0xFF);
                in_r.push_back(in_r[size_t(t)]);
            }
        };
        int splits = 0;
        for (int round = 0; round < 400; ++round) {
            // the rim: edges between a selected triangle and an unselected one, chained into loops, loops by piece
            std::unordered_map<uint64_t, std::pair<int32_t, int32_t>> et;
            const int32_t ntt = int32_t(in.F.size() / 3);
            for (int32_t t = 0; t < ntt; ++t) for (int k = 0; k < 3; ++k) {
                auto ins = et.emplace(ek(in.F[3 * t + k], in.F[3 * t + (k + 1) % 3]), std::make_pair(t, int32_t(-1)));
                if (!ins.second) ins.first->second.second = t;
            }
            std::unordered_map<int32_t, std::vector<uint64_t>> at;   // rim vertex -> its rim edges
            std::vector<uint64_t> rim;
            for (const auto& e : et) {
                const int32_t t0 = e.second.first, t1 = e.second.second;
                if (bool(in_r[size_t(t0)]) == (t1 >= 0 && in_r[size_t(t1)])) continue;
                rim.push_back(e.first);
                at[int32_t(e.first >> 32)].push_back(e.first);
                at[int32_t(e.first & 0xFFFFFFFFu)].push_back(e.first);
            }
            // pieces: selected triangles joined across edges
            std::vector<int32_t> pc(size_t(ntt), -1);
            int npc = 0;
            for (int32_t t = 0; t < ntt; ++t) {
                if (!in_r[size_t(t)] || pc[size_t(t)] >= 0) continue;
                std::vector<int32_t> st{t}; pc[size_t(t)] = npc;
                while (!st.empty()) {
                    const int32_t u = st.back(); st.pop_back();
                    for (int k = 0; k < 3; ++k) {
                        const auto& pr = et[ek(in.F[3 * u + k], in.F[3 * u + (k + 1) % 3])];
                        const int32_t w = pr.first == u ? pr.second : pr.first;
                        if (w >= 0 && in_r[size_t(w)] && pc[size_t(w)] < 0) { pc[size_t(w)] = npc; st.push_back(w); }
                    }
                }
                ++npc;
            }
            struct Loop { std::vector<uint64_t> e; int piece = -1; double len = 0; };
            std::vector<Loop> loops;
            std::unordered_set<uint64_t> seen;
            bool messy = false;
            for (uint64_t e0 : rim) {
                if (seen.count(e0)) continue;
                Loop L0;
                uint64_t e = e0;
                int32_t v = int32_t(e0 >> 32);
                while (e && !seen.count(e)) {
                    seen.insert(e); L0.e.push_back(e);
                    const int32_t a = int32_t(e >> 32), c = int32_t(e & 0xFFFFFFFFu);
                    double d = 0; for (int k = 0; k < 3; ++k) { const double x = in.V[3 * size_t(a) + k] - in.V[3 * size_t(c) + k]; d += x * x; }
                    L0.len += std::sqrt(d);
                    v = (a == v) ? c : a;
                    const auto& nx = at[v];
                    if (nx.size() != 2) messy = true;   // a pinch (a rim touching itself): leave it to the layout
                    e = 0;
                    for (uint64_t f : nx) if (!seen.count(f)) { e = f; break; }
                }
                const auto& pr = et[e0];
                L0.piece = pc[size_t(in_r[size_t(pr.first)] ? pr.first : pr.second)];
                loops.push_back(std::move(L0));
            }
            if (messy) break;
            // what to split: per piece, two loops -> the shorter count up to the longer; else an odd total -> one
            const Loop* want = nullptr;
            for (int pi = 0; pi < npc && !want; ++pi) {
                std::vector<const Loop*> pl;
                long tot = 0;
                for (const Loop& l : loops) if (l.piece == pi) { pl.push_back(&l); tot += long(l.e.size()); }
                if (pl.size() == 2) {
                    const Loop* lo2 = pl[0]->e.size() < pl[1]->e.size() ? pl[0] : pl[1];
                    const Loop* hi2 = lo2 == pl[0] ? pl[1] : pl[0];
                    if (lo2->e.size() < hi2->e.size() && hi2->e.size() <= 2 * lo2->e.size()) want = lo2;
                } else if (tot & 1) want = pl.empty() ? nullptr : pl[0];
            }
            if (!want) break;
            double best = -1; uint64_t be = 0;
            for (uint64_t e : want->e) {
                if (et[e].second < 0) continue;
                const int32_t a = int32_t(e >> 32), c = int32_t(e & 0xFFFFFFFFu);
                double d = 0; for (int k = 0; k < 3; ++k) { const double x = in.V[3 * size_t(a) + k] - in.V[3 * size_t(c) + k]; d += x * x; }
                if (d > best) { best = d; be = e; }
            }
            if (best <= 0) break;
            split(int32_t(be >> 32), int32_t(be & 0xFFFFFFFFu), et[be].first, et[be].second);
            ++splits;
        }
        if (splits) std::printf("[partial-retopo]   rim mended: %d edge split(s)\n", splits);
    }
    patch_layout::LocalBorder b;
    patch_layout::local_border(in, in_r, b);
    if (!b.ok) { r.why = "the selection's shape can't be laid (" + b.why + ")"; return false; }
    patch_layout::LocalOptions lo;
    lo.trace = false;
    lo.detail = 1.0;
#ifdef CHISEL_LAYOUT_GPU_WEB
    if (r.gpu) {
        lo.trace = true;
        lo.count_solver = layout_gpu::solve_counts; lo.field_solver = layout_gpu::solve_field;
        lo.loop_solver = layout_gpu::trace_loops; lo.relax_solver = layout_gpu::relax;
    }
#endif
#ifdef CHISEL_LAYOUT_GPU_APP
    struct Hold { bool on = false; ~Hold() { if (on) layout_gpu::app_end(); } } hold;
    hold.on = r.gpu && layout_gpu::app_begin();
    if (hold.on) {
        lo.trace = true;
        lo.count_solver = layout_gpu::solve_counts; lo.field_solver = layout_gpu::solve_field;
        lo.loop_solver = layout_gpu::trace_loops; lo.relax_solver = layout_gpu::relax;
    }
#endif
    patch_layout::LocalMesh out;
    patch_layout::LocalStats ls;
    if (!patch_layout::local_lay(in, in_r, b, lo, out, ls)) { r.why = "nothing laid (" + ls.why + ")"; return false; }
    r.ms_lay = ms(tl);
    std::printf("[partial-retopo] laid %d piece(s), %d quads (%s), %.0f ms\n", ls.pieces, ls.quads,
                lo.trace ? "traced" : "one patch each", r.ms_lay);
    // the laid triangles: every output triangle that isn't a kept one
    std::unordered_set<uint64_t> kept;
    auto key = [](int a, int b, int c) {
        int s[3] = {a, b, c};
        std::sort(s, s + 3);
        return (uint64_t(uint32_t(s[0])) * 0x9E3779B97F4A7C15ull) ^ (uint64_t(uint32_t(s[1])) * 0xC2B2AE3D27D4EB4Full)
             ^ (uint64_t(uint32_t(s[2])) * 0x165667B19E3779F9ull);
    };
    for (uint32_t t = 0; t < uint32_t(in.F.size() / 3); ++t)
        if (!in_r[t]) kept.insert(key(in.F[3 * t], in.F[3 * t + 1], in.F[3 * t + 2]));
    const uint32_t ot = uint32_t(out.F.size() / 3);
    std::vector<char> laid(ot, 0);
    std::unordered_map<uint64_t, uint32_t> half;   // directed hidden diagonal -> its laid triangle
    for (uint32_t t = 0; t < ot; ++t) {
        if (kept.count(key(out.F[3 * t], out.F[3 * t + 1], out.F[3 * t + 2]))) continue;
        laid[t] = 1;
        const uint8_t k = t < out.quad_diag.size() ? out.quad_diag[t] : 0xFF;
        if (k <= 2) half[(uint64_t(uint32_t(out.F[3 * t + k])) << 32) | uint32_t(out.F[3 * t + (k + 1) % 3])] = t;
    }
    std::vector<int32_t> lid(out.V.size() / 3, -1);
    auto use = [&](int32_t g) {
        if (lid[size_t(g)] < 0) {
            lid[size_t(g)] = int32_t(r.v.size());
            r.v.push_back(Vec3(float(out.V[3 * size_t(g)]), float(out.V[3 * size_t(g) + 1]), float(out.V[3 * size_t(g) + 2])));
        }
        return uint32_t(lid[size_t(g)]);
    };
    std::vector<char> done_t(ot, 0);
    for (uint32_t t = 0; t < ot; ++t) {
        if (!laid[t] || done_t[t]) continue;
        done_t[t] = 1;
        const int32_t* f = &out.F[3 * size_t(t)];
        const uint8_t k = t < out.quad_diag.size() ? out.quad_diag[t] : 0xFF;
        if (k <= 2) {
            const int32_t a = f[k], bb = f[(k + 1) % 3], c = f[(k + 2) % 3];
            auto it = half.find((uint64_t(uint32_t(bb)) << 32) | uint32_t(a));
            if (it != half.end() && !done_t[it->second]) {
                const uint32_t u = it->second;
                done_t[u] = 1;
                int32_t d = a;
                for (int i = 0; i < 3; ++i) { const int32_t x = out.F[3 * size_t(u) + i]; if (x != a && x != bb) d = x; }
                // t runs a->b->c, its mate b->a->d: the quad is b, c, a, d
                for (int32_t g : {bb, c, a, d}) r.faces.push_back(use(g));
                r.face_off.push_back(uint32_t(r.faces.size()));
                ++r.quads;
                continue;
            }
        }
        for (int i = 0; i < 3; ++i) r.faces.push_back(use(f[i]));
        r.face_off.push_back(uint32_t(r.faces.size()));
        ++r.tris;
    }
    return r.quads > qbase;
    };
    // A rim the layout can't share out between its patch sides fails the lay; a slightly different quad size gives
    // a different rim, which usually can.
    // A band (a piece with exactly two rims: a limb between two unmasked parts) as a ring grid: both rims walked
    // on the sculpt, spaced to the same count (round the limb / the quad size), lined up so the grid doesn't twist,
    // rows filled between them; the smoothing and snap below put it on the surface. Rings round the limb and
    // columns along it, which the general layout doesn't give a tube.
    auto tube = [&](int pi) -> bool {
        auto ek = [](uint32_t a, uint32_t b) { return a < b ? (uint64_t(a) << 32) | b : (uint64_t(b) << 32) | a; };
        auto OP = [&](uint32_t v) { return Vec3(ox[v], oy[v], oz[v]); };
        std::unordered_map<uint64_t, int> ec;
        std::vector<Vec3> vn(vc, Vec3(0, 0, 0));   // the sculpt's facing at the rim points
        for (uint32_t t = 0; t < tc; ++t) {
            const uint32_t* c = &oidx[3 * size_t(t)];
            if (vpiece[c[0]] != pi || mask0[c[0]] < 0.5f || mask0[c[1]] < 0.5f || mask0[c[2]] < 0.5f) continue;
            for (int k = 0; k < 3; ++k) ec[ek(c[k], c[(k + 1) % 3])]++;
            const Vec3 n = (OP(c[1]) - OP(c[0])).cross(OP(c[2]) - OP(c[0]));
            for (int k = 0; k < 3; ++k) vn[c[k]] = vn[c[k]] + n;
        }
        std::unordered_map<uint32_t, std::vector<uint32_t>> nb;
        for (const auto& e : ec) if (e.second == 1) {
            const uint32_t a = uint32_t(e.first >> 32), b = uint32_t(e.first & 0xFFFFFFFFu);
            nb[a].push_back(b); nb[b].push_back(a);
        }
        {
            int pinch = 0;
            for (const auto& kv : nb) if (kv.second.size() != 2) ++pinch;
            if (pinch) { std::printf("[partial-retopo] piece %d: not a band (its rim touches itself at %d point(s))\n", pi, pinch); return false; }
        }
        std::vector<std::vector<Vec3>> loops;
        std::vector<Vec3> loop_n;
        std::unordered_set<uint32_t> seen;
        for (const auto& kv : nb) {
            if (seen.count(kv.first)) continue;
            std::vector<Vec3> L0; Vec3 nsum(0, 0, 0);
            uint32_t prev = ~0u, v = kv.first;
            while (!seen.count(v)) {
                seen.insert(v); L0.push_back(OP(v)); nsum = nsum + vn[v];
                const auto& n2 = nb[v];
                const uint32_t nx = n2[0] != prev ? n2[0] : n2[1];
                prev = v; v = nx;
            }
            loops.push_back(std::move(L0)); loop_n.push_back(nsum);
        }
        // a hole in the mask a few quads round (a missed dab) isn't a rim: the grid covers it
        {
            std::vector<std::vector<Vec3>> keep; std::vector<Vec3> keep_n;
            for (size_t li = 0; li < loops.size(); ++li) {
                double pp = 0; const auto& l = loops[li];
                for (size_t i = 0; i < l.size(); ++i) pp += (l[(i + 1) % l.size()] - l[i]).length();
                if (pp >= 3.0 * L) { keep.push_back(l); keep_n.push_back(loop_n[li]); }
            }
            if (keep.size() == 2 && loops.size() > 2)
                std::printf("[partial-retopo] piece %d: %zu small hole(s) in the mask covered over\n", pi, loops.size() - 2);
            if (keep.size() == 2) { loops.swap(keep); loop_n.swap(keep_n); }
        }
        if (loops.size() != 2) {
            std::printf("[partial-retopo] piece %d: not a band (%zu rims:", pi, loops.size());
            for (const auto& l : loops) { double pp = 0; for (size_t i = 0; i < l.size(); ++i) pp += (l[(i + 1) % l.size()] - l[i]).length(); std::printf(" %.2f", pp / L); }
            std::printf(" quads long)\n");
            return false;
        }
        auto perim = [](const std::vector<Vec3>& Lp) { double s2 = 0; for (size_t i = 0; i < Lp.size(); ++i) s2 += (Lp[(i + 1) % Lp.size()] - Lp[i]).length(); return s2; };
        const double p0 = perim(loops[0]), p1 = perim(loops[1]);
        const int N = std::max(4, int(std::lround(0.5 * (p0 + p1) / L)));
        auto resample = [&](const std::vector<Vec3>& Lp, double per) {
            std::vector<Vec3> out; out.reserve(size_t(N));
            double acc = 0; size_t i = 0;
            for (int k = 0; k < N; ++k) {
                const double want = per * k / N;
                while (true) {
                    const Vec3 a = Lp[i % Lp.size()], b = Lp[(i + 1) % Lp.size()];
                    const double seg = (b - a).length();
                    if (acc + seg >= want || i > 4 * Lp.size()) {
                        const float t = seg > 0 ? float((want - acc) / seg) : 0.0f;
                        out.push_back(a + (b - a) * t);
                        break;
                    }
                    acc += seg; ++i;
                }
            }
            return out;
        };
        // Columns by the clock: each rim point's angle round the band's axis (rim centre to rim centre), one column
        // every 360/N degrees on both rims, so a column stays put round the limb however slanted or long a rim is
        // (spacing by length along a slanted rim shears every column). A rim that doubles back on the clock (not
        // round the axis) falls back to spacing by length, lined up by nearest points.
        Vec3 c0(0, 0, 0), c1(0, 0, 0);
        for (const Vec3& q : loops[0]) c0 = c0 + q;
        for (const Vec3& q : loops[1]) c1 = c1 + q;
        c0 = c0 * (1.0f / float(loops[0].size())); c1 = c1 * (1.0f / float(loops[1].size()));
        Vec3 ax = c1 - c0;
        const float axl = ax.length();
        std::vector<Vec3> A, B2;
        bool clock = axl > 1e-9f;
        if (clock) {
            ax = ax * (1.0f / axl);
            Vec3 u = std::fabs(ax.x) < 0.9f ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
            u = u - ax * u.dot(ax); u = u * (1.0f / u.length());
            const Vec3 w = ax.cross(u);
            auto by_clock = [&](std::vector<Vec3> Lp, const Vec3& c, std::vector<Vec3>& out) {
                const size_t n = Lp.size();
                auto th = [&](const Vec3& q) { const Vec3 d = q - c; return std::atan2(d.dot(w), d.dot(u)); };
                auto unwrap = [&](std::vector<double>& t) {
                    t.resize(n); t[0] = th(Lp[0]);
                    for (size_t i = 1; i < n; ++i) {
                        double d = th(Lp[i]) - th(Lp[i - 1]);
                        while (d > M_PI) d -= 2 * M_PI;
                        while (d < -M_PI) d += 2 * M_PI;
                        t[i] = t[i - 1] + d;
                    }
                };
                std::vector<double> t;
                unwrap(t);
                double d_end = th(Lp[0]) - th(Lp[n - 1]);
                while (d_end > M_PI) d_end -= 2 * M_PI;
                while (d_end < -M_PI) d_end += 2 * M_PI;
                if (t[n - 1] + d_end - t[0] < 0) { std::reverse(Lp.begin(), Lp.end()); unwrap(t); d_end = -d_end; }
                // once round, and never back by more than a little (a rim that isn't round the axis)
                double tn = t[n - 1];
                { double d = th(Lp[0]) - th(Lp[n - 1]); while (d > M_PI) d -= 2 * M_PI; while (d < -M_PI) d += 2 * M_PI; tn += d; }
                if (std::fabs(tn - t[0] - 2 * M_PI) > 0.2) return false;
                double back = 0, run = t[0];
                for (size_t i = 1; i < n; ++i) { run = std::max(run, t[i]); back = std::max(back, run - t[i]); }
                if (back > 0.35) return false;
                // monotone clock: a running max, then sample at each column's angle
                std::vector<double> m(n + 1);
                double mx = t[0];
                for (size_t i = 0; i < n; ++i) { mx = std::max(mx, t[i]); m[i] = mx; }
                m[n] = t[0] + 2 * M_PI;
                out.assign(size_t(N), Vec3(0, 0, 0));
                size_t i = 0;
                for (int k = 0; k < N; ++k) {
                    double want = 2 * M_PI * k / N;   // column k at angle 2 pi k / N
                    while (want < m[0]) want += 2 * M_PI;
                    while (want >= m[0] + 2 * M_PI) want -= 2 * M_PI;
                    i = 0;
                    while (i < n && m[i + 1] < want) ++i;
                    const double t0 = m[i], t1 = m[i + 1];
                    const float f = t1 > t0 ? float((want - t0) / (t1 - t0)) : 0.0f;
                    const Vec3 pa = Lp[i % n], pb = Lp[(i + 1) % n];
                    out[size_t(k)] = pa + (pb - pa) * f;
                }
                return true;
            };
            clock = by_clock(loops[0], c0, A) && by_clock(loops[1], c1, B2);
        }
        if (!clock) {
            A = resample(loops[0], p0);
            std::vector<Vec3> B = resample(loops[1], p1);
            double best = 1e300; int bs = 0, bd = 1;
            for (int d2 : {1, -1}) for (int s0 = 0; s0 < N; ++s0) {
                double c2 = 0;
                for (int i = 0; i < N && c2 < best; ++i) { const Vec3 q = A[size_t(i)] - B[size_t(((s0 + d2 * i) % N + N) % N)]; c2 += q.dot(q); }
                if (c2 < best) { best = c2; bs = s0; bd = d2; }
            }
            B2.assign(size_t(N), Vec3(0, 0, 0));
            for (int i = 0; i < N; ++i) B2[size_t(i)] = B[size_t(((bs + bd * i) % N + N) % N)];
        }
        if (const char* dd = std::getenv("CHISEL_PARTIAL_TUBE_DUMP")) {   // the rims and the matched columns, to look at
            char fn[512]; std::snprintf(fn, sizeof fn, "%s-%d.obj", dd, pi);
            if (FILE* f = std::fopen(fn, "w")) {
                int base2 = 1;
                for (int li = 0; li < 2; ++li) {
                    std::fprintf(f, "o rim%d\n", li);
                    for (const Vec3& q : loops[size_t(li)]) std::fprintf(f, "v %f %f %f\n", q.x, q.y, q.z);
                    std::fprintf(f, "l");
                    for (size_t i = 0; i < loops[size_t(li)].size(); ++i) std::fprintf(f, " %zu", base2 + i);
                    std::fprintf(f, " %d\n", base2);
                    base2 += int(loops[size_t(li)].size());
                }
                std::fprintf(f, "o columns\n");
                for (int i = 0; i < N; ++i) {
                    std::fprintf(f, "v %f %f %f\nv %f %f %f\nl %d %d\n", A[size_t(i)].x, A[size_t(i)].y, A[size_t(i)].z,
                                 B2[size_t(i)].x, B2[size_t(i)].y, B2[size_t(i)].z, base2, base2 + 1);
                    base2 += 2;
                }
                std::fclose(f);
            }
        }
        double span = 0; for (int i = 0; i < N; ++i) span += (A[size_t(i)] - B2[size_t(i)]).length();
        span /= N;
        const int M = std::max(1, int(std::lround(span / L)));
        const uint32_t base = uint32_t(r.v.size());
        for (int j = 0; j <= M; ++j) for (int i = 0; i < N; ++i) {
            const float t = float(j) / float(M);
            r.v.push_back(A[size_t(i)] * (1.0f - t) + B2[size_t(i)] * t);
        }
        // winding: the quads face out from the band's axis (a summed facing round a closed ring cancels to noise,
        // so each quad is weighed against its own way out)
        double outward = 0;
        for (int i = 0; i < N; ++i) {
            const Vec3 e1 = r.v[base + uint32_t((i + 1) % N)] - r.v[base + uint32_t(i)], e2 = r.v[base + uint32_t(N + i)] - r.v[base + uint32_t(i)];
            Vec3 out = r.v[base + uint32_t(i)] - c0;
            if (axl > 1e-9f) out = out - ax * out.dot(ax);
            outward += e1.cross(e2).dot(out);
        }
        const bool flip = outward < 0;
        for (int j = 0; j < M; ++j) for (int i = 0; i < N; ++i) {
            const uint32_t a = base + uint32_t(j * N + i), b = base + uint32_t(j * N + (i + 1) % N);
            const uint32_t c = b + uint32_t(N), d = a + uint32_t(N);
            if (!flip) r.faces.insert(r.faces.end(), {a, b, c, d});
            else       r.faces.insert(r.faces.end(), {a, d, c, b});
            r.face_off.push_back(uint32_t(r.faces.size()));
            ++r.quads;
        }
        std::printf("[partial-retopo] piece %d: a band, laid as rings: %d round x %d along (rims %.0f%% apart in length), "
                    "columns %s\n", pi, N, M, 100.0 * std::fabs(p0 - p1) / std::max(p0, p1), clock ? "by the clock" : "by length");
        return true;
    };
    {
        // Plain first, at the asked size and either side of it (a different rim, often one that lays); only then
        // the rim mended, which lays nearly anything but squeezes the short rim's quads.
        const float tries[][2] = {{1.0f, 0}, {0.93f, 0}, {1.08f, 0}, {1.0f, 1}, {0.93f, 1}, {1.08f, 1}, {0.86f, 1}};
        int laid = 0, failed = 0;
        std::string why;
        for (int pass = 0; pass < 2; ++pass)   // the pieces laid whole first, the twinned ones after (Retopo twins a tail)
        for (int pi = 0; pi < npieces; ++pi) {
            if (plan[size_t(pi)] != (pass == 0 ? 1 : 2)) continue;
            omask.assign(vc, 0.0f);
            for (uint32_t v = 0; v < vc; ++v) if (vpiece[v] == pi) omask[v] = mask0[v];
            std::vector<char> inr(vc, 0);
            grow(pi, inr);
            bool ok = false;
            if (tube(pi)) {
                ok = true;
            } else
            for (const auto& t : tries) {
                r.why.clear();
                if (&t != &tries[0]) std::printf("[partial-retopo] piece %d didn't lay: again%s at quad size x%.2f\n", pi,
                                                 t[1] != 0 ? ", rim mended," : "", t[0]);
                if (attempt(L * t[0], t[1] != 0)) { ok = true; break; }
            }
            if (!ok) {   // this piece left out, the others kept
                r.v.resize(vbase); r.faces.resize(fbase); r.face_off.resize(obase); r.quads = qbase; r.tris = tbase;
                ++failed;
                if (why.empty()) why = r.why;
                continue;
            }
            ++laid;
            face_twin.resize(r.face_off.size() - 1, char(plan[size_t(pi)] == 2));
            vbase = r.v.size(); fbase = r.faces.size(); obase = r.face_off.size(); qbase = r.quads; tbase = r.tris;
        }
        if (!laid) { r.why = why.empty() ? "the lay made no quads" : why; return; }
        if (failed) std::printf("[partial-retopo] %d piece(s) didn't lay (%s): left out\n", failed, why.c_str());
        r.pieces_failed = failed;
    }
    // ---- leftover triangles: two side by side become one quad; one on the open edge becomes a quad by a new
    // point on that edge (nothing lies across it). One inside, alone, stays. ----
    if (r.tris) {
        auto ek = [](uint32_t a, uint32_t b) { return a < b ? (uint64_t(a) << 32) | b : (uint64_t(b) << 32) | a; };
        const size_t nf = r.face_off.size() - 1;
        std::unordered_map<uint64_t, std::vector<uint32_t>> ef;
        for (size_t f = 0; f < nf; ++f) {
            const uint32_t s0 = r.face_off[f], cnt = r.face_off[f + 1] - s0;
            for (uint32_t k = 0; k < cnt; ++k) ef[ek(r.faces[s0 + k], r.faces[s0 + (k + 1) % cnt])].push_back(uint32_t(f));
        }
        auto fsz = [&](size_t f) { return r.face_off[f + 1] - r.face_off[f]; };
        std::vector<std::vector<uint32_t>> F(nf);
        for (size_t f = 0; f < nf; ++f) F[f].assign(r.faces.begin() + r.face_off[f], r.faces.begin() + r.face_off[f + 1]);
        std::vector<char> gone(nf, 0);
        int merged = 0, split = 0;
        for (size_t f = 0; f < nf; ++f) {
            if (gone[f] || F[f].size() != 3) continue;
            for (int k = 0; k < 3 && F[f].size() == 3; ++k) {   // a triangle neighbour across edge k
                const uint32_t a = F[f][size_t(k)], b2 = F[f][size_t((k + 1) % 3)], c = F[f][size_t((k + 2) % 3)];
                for (uint32_t g : ef[ek(a, b2)]) {
                    if (g == f || gone[g] || F[g].size() != 3 || fsz(g) != 3) continue;
                    uint32_t d = ~0u;
                    for (uint32_t x : F[g]) if (x != a && x != b2) d = x;
                    F[f] = {a, d, b2, c};   // f runs a->b2->c; g runs b2->a->d: the quad a, d, b2, c
                    gone[g] = 1; ++merged;
                    break;
                }
            }
        }
        for (size_t f = 0; f < nf; ++f) {
            if (gone[f] || F[f].size() != 3) continue;
            double best = -1; int bk = -1;
            for (int k = 0; k < 3; ++k) {
                const uint32_t a = F[f][size_t(k)], b2 = F[f][size_t((k + 1) % 3)];
                if (ef[ek(a, b2)].size() != 1) continue;
                const Vec3 dv = r.v[a] - r.v[b2];
                if (dv.dot(dv) > best) { best = dv.dot(dv); bk = k; }
            }
            if (bk < 0) continue;
            const uint32_t a = F[f][size_t(bk)], b2 = F[f][size_t((bk + 1) % 3)], c = F[f][size_t((bk + 2) % 3)];
            const uint32_t m = uint32_t(r.v.size());
            r.v.push_back((r.v[a] + r.v[b2]) * 0.5f);
            F[f] = {a, m, b2, c};
            ++split;
        }
        r.faces.clear(); r.face_off.assign(1, 0); r.quads = r.tris = 0;
        std::vector<char> ft;
        for (size_t f = 0; f < nf; ++f) {
            if (gone[f]) continue;
            r.faces.insert(r.faces.end(), F[f].begin(), F[f].end());
            r.face_off.push_back(uint32_t(r.faces.size()));
            ft.push_back(f < face_twin.size() ? face_twin[f] : 0);
            (F[f].size() == 4 ? r.quads : r.tris)++;
        }
        face_twin.swap(ft);
        std::printf("[partial-retopo]   leftover triangles: %d pairs made quads, %d on the edge made quads, %d stay\n",
                    merged, split, r.tris);
    }

    // ---- even it out: the mask's edge on the coarse copy zigzags across its triangles, so the open edge is
    // smoothed along itself and the inside relaxed a little; the snap below puts it all back on the sculpt ----
    const bool raw = std::getenv("CHISEL_PARTIAL_RAW") != nullptr;   // dev: the lay as laid, no finish
    if (raw) r.n.assign(r.v.size(), Vec3(0, 0, 1));
    if (!raw) {
        const size_t nvv = r.v.size();
        std::unordered_map<uint64_t, int> ecount;
        auto ek = [](uint32_t a, uint32_t b) { return a < b ? (uint64_t(a) << 32) | b : (uint64_t(b) << 32) | a; };
        for (size_t f = 0; f + 1 < r.face_off.size(); ++f) {
            const uint32_t s0 = r.face_off[f], cnt = r.face_off[f + 1] - s0;
            for (uint32_t k = 0; k < cnt; ++k) ecount[ek(r.faces[s0 + k], r.faces[s0 + (k + 1) % cnt])]++;
        }
        std::vector<std::vector<uint32_t>> nb(nvv), bnb(nvv);
        for (const auto& e : ecount) {
            const uint32_t a = uint32_t(e.first >> 32), bb = uint32_t(e.first & 0xFFFFFFFFu);
            nb[a].push_back(bb); nb[bb].push_back(a);
            if (e.second == 1) { bnb[a].push_back(bb); bnb[bb].push_back(a); }
        }
        std::vector<Vec3> q(nvv);

        for (int it = 0; it < 8; ++it) {
            for (size_t i = 0; i < nvv; ++i) {
                q[i] = r.v[i];
                if (bnb[i].size() == 2) q[i] = r.v[i] * 0.5f + (r.v[bnb[i][0]] + r.v[bnb[i][1]]) * 0.25f;
                else if (bnb[i].empty() && !nb[i].empty() && it < 3) {
                    Vec3 c(0, 0, 0);
                    for (uint32_t j : nb[i]) c = c + r.v[j];
                    q[i] = r.v[i] * 0.5f + c * (0.5f / float(nb[i].size()));
                }
            }
            r.v.swap(q);
        }
        // The layout leaves a few quads caved in (a corner bent back), mostly at the rim's corners; the smoothing
        // above straightens most. What's left gets more of it, on its own points only.
        for (int pass = 0; pass < 12; ++pass) {
            std::vector<char> hot(nvv, 0);
            int bad = 0;
            for (size_t f = 0; f + 1 < r.face_off.size(); ++f) {
                const uint32_t s0 = r.face_off[f], cnt = r.face_off[f + 1] - s0;
                Vec3 nn(0, 0, 0);
                for (uint32_t k = 0; k < cnt; ++k) {
                    const Vec3 a = r.v[r.faces[s0 + k]], bb = r.v[r.faces[s0 + (k + 1) % cnt]];
                    nn = nn + Vec3(a.y * bb.z - a.z * bb.y, a.z * bb.x - a.x * bb.z, a.x * bb.y - a.y * bb.x);
                }
                bool concave = false;
                for (uint32_t k = 0; k < cnt && !concave; ++k) {
                    const Vec3 p0 = r.v[r.faces[s0 + k]], p1 = r.v[r.faces[s0 + (k + 1) % cnt]], p2 = r.v[r.faces[s0 + (k + 2) % cnt]];
                    concave = (p1 - p0).cross(p2 - p1).dot(nn) < 0;
                }
                if (!concave) continue;
                ++bad;
                for (uint32_t k = 0; k < cnt; ++k) hot[r.faces[s0 + k]] = 1;
            }
            if (!bad) break;
            for (size_t i = 0; i < nvv; ++i) {
                q[i] = r.v[i];
                if (!hot[i]) continue;
                if (bnb[i].size() == 2) q[i] = r.v[i] * 0.5f + (r.v[bnb[i][0]] + r.v[bnb[i][1]]) * 0.25f;
                else if (bnb[i].empty() && !nb[i].empty()) {
                    Vec3 c(0, 0, 0);
                    for (uint32_t j : nb[i]) c = c + r.v[j];
                    q[i] = c * (1.0f / float(nb[i].size()));
                }
            }
            r.v.swap(q);
        }

    }
    // ---- snap back onto the real sculpt (the copy's coarse triangles cut inside its curves) ----
    auto ts = clk::now();
    if (!raw) {
        // the original triangles of the coarsened area, bucketed by their boxes
        const float cell = std::max(r.edge, 1e-6f), inv = 1.0f / cell;
        auto kc = [](int i, int j, int k) {
            return (uint64_t(uint32_t(i + 1048576)) << 42) | (uint64_t(uint32_t(j + 1048576)) << 21) | uint64_t(uint32_t(k + 1048576));
        };
        auto OP = [&](uint32_t v) { return Vec3(ox[v], oy[v], oz[v]); };
        std::unordered_map<uint64_t, std::vector<uint32_t>> grid;
        std::vector<char> seen(tc, 0);
        for (uint32_t v = 0; v < vc; ++v) {
            if (!near_sel[v]) continue;
            for (uint32_t j = off[v]; j < off[v + 1]; ++j) {
                const uint32_t t = list[j];
                if (seen[t]) continue;
                seen[t] = 1;
                Vec3 lo3 = OP(oidx[3 * t]), hi3 = lo3;
                for (int k = 1; k < 3; ++k) {
                    const Vec3 q = OP(oidx[3 * t + k]);
                    lo3 = Vec3(std::min(lo3.x, q.x), std::min(lo3.y, q.y), std::min(lo3.z, q.z));
                    hi3 = Vec3(std::max(hi3.x, q.x), std::max(hi3.y, q.y), std::max(hi3.z, q.z));
                }
                for (int i = int(std::floor(lo3.x * inv)); i <= int(std::floor(hi3.x * inv)); ++i)
                    for (int jj = int(std::floor(lo3.y * inv)); jj <= int(std::floor(hi3.y * inv)); ++jj)
                        for (int k = int(std::floor(lo3.z * inv)); k <= int(std::floor(hi3.z * inv)); ++k)
                            grid[kc(i, jj, k)].push_back(t);
            }
        }
        // neighbours, for the relax between snaps (rim points slide along the rim only)
        std::vector<std::vector<uint32_t>> rnb(r.v.size()), rbn(r.v.size());
        {
            std::unordered_map<uint64_t, int> ec;
            auto ek = [](uint32_t a2, uint32_t b2) { return a2 < b2 ? (uint64_t(a2) << 32) | b2 : (uint64_t(b2) << 32) | a2; };
            for (size_t f = 0; f + 1 < r.face_off.size(); ++f) {
                const uint32_t s0 = r.face_off[f], cnt = r.face_off[f + 1] - s0;
                for (uint32_t k = 0; k < cnt; ++k) ec[ek(r.faces[s0 + k], r.faces[s0 + (k + 1) % cnt])]++;
            }
            for (const auto& e : ec) {
                const uint32_t a2 = uint32_t(e.first >> 32), b2 = uint32_t(e.first & 0xFFFFFFFFu);
                rnb[a2].push_back(b2); rnb[b2].push_back(a2);
                if (e.second == 1) { rbn[a2].push_back(b2); rbn[b2].push_back(a2); }
            }
        }
        int snapped = 0;
        // Snap, then a few rounds of relax-and-snap: each point moves toward its neighbours' middle within the
        // surface's tangent plane only (never into the limb), and is snapped again. Evens a coarse grid wrapped
        // round a curve without shrinking it.
        for (int round = 0; round < 5; ++round) {
        if (round > 0) {
            std::vector<Vec3> q2 = r.v;
            for (size_t i = 0; i < r.v.size(); ++i) {
                const auto& ns = rbn[i].size() == 2 ? rbn[i] : rnb[i];
                if (ns.empty() || (!rbn[i].empty() && rbn[i].size() != 2)) continue;
                Vec3 c(0, 0, 0);
                for (uint32_t j : ns) c = c + r.v[j];
                Vec3 d = c * (1.0f / float(ns.size())) - r.v[i];
                const Vec3 n = r.n[i];
                d = d - n * d.dot(n);
                q2[i] = r.v[i] + d * 0.6f;
            }
            r.v.swap(q2);
        }
        // each laid point's facing, from the laid faces round it
        std::vector<Vec3> fn(r.v.size(), Vec3(0, 0, 0));
        for (size_t f = 0; f + 1 < r.face_off.size(); ++f) {
            const uint32_t s0 = r.face_off[f], cnt = r.face_off[f + 1] - s0;
            Vec3 nsum(0, 0, 0);
            for (uint32_t k = 0; k < cnt; ++k) {
                const Vec3 a = r.v[r.faces[s0 + k]], bb = r.v[r.faces[s0 + (k + 1) % cnt]];
                nsum = nsum + Vec3(a.y * bb.z - a.z * bb.y, a.z * bb.x - a.x * bb.z, a.x * bb.y - a.y * bb.x);   // Newell
            }
            for (uint32_t k = 0; k < cnt; ++k) fn[r.faces[s0 + k]] = fn[r.faces[s0 + k]] + nsum;
        }
        r.n.resize(r.v.size());
        snapped = 0;
        for (size_t i = 0; i < r.v.size(); ++i) {
            const Vec3 p = r.v[i];
            Vec3 nn = fn[i];
            const float nl = nn.length();
            nn = nl > 0 ? nn * (1.0f / nl) : Vec3(0, 0, 1);
            const int ci = int(std::floor(p.x * inv)), cj = int(std::floor(p.y * inv)), ck = int(std::floor(p.z * inv));
            float best = 1e30f; Vec3 bq = p, bn = nn;
            for (int i2 = ci - 1; i2 <= ci + 1; ++i2) for (int j2 = cj - 1; j2 <= cj + 1; ++j2) for (int k2 = ck - 1; k2 <= ck + 1; ++k2) {
                auto it = grid.find(kc(i2, j2, k2));
                if (it == grid.end()) continue;
                for (uint32_t t : it->second) {
                    const Vec3 a = OP(oidx[3 * t]), bb = OP(oidx[3 * t + 1]), c = OP(oidx[3 * t + 2]);
                    Vec3 tn = (bb - a).cross(c - a);
                    const float tl = tn.length();
                    if (tl <= 0) continue;
                    tn = tn * (1.0f / tl);
                    if (tn.dot(nn) < 0.2f) continue;   // the other side of a thin wall
                    // closest point on the triangle (Ericson 5.1.5)
                    const Vec3 ab = bb - a, ac = c - a, ap = p - a;
                    const float d1 = ab.dot(ap), d2 = ac.dot(ap);
                    Vec3 q;
                    const Vec3 bp = p - bb; const float d3 = ab.dot(bp), d4 = ac.dot(bp);
                    const Vec3 cp = p - c;  const float d5 = ab.dot(cp), d6 = ac.dot(cp);
                    const float vc_ = d1 * d4 - d3 * d2, vb_ = d5 * d2 - d1 * d6, va_ = d3 * d6 - d5 * d4;
                    if (d1 <= 0 && d2 <= 0) q = a;
                    else if (d3 >= 0 && d4 <= d3) q = bb;
                    else if (vc_ <= 0 && d1 >= 0 && d3 <= 0) q = a + ab * (d1 / (d1 - d3));
                    else if (d6 >= 0 && d5 <= d6) q = c;
                    else if (vb_ <= 0 && d2 >= 0 && d6 <= 0) q = a + ac * (d2 / (d2 - d6));
                    else if (va_ <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) q = bb + (c - bb) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
                    else { const float den = 1.0f / (va_ + vb_ + vc_); q = a + ab * (vb_ * den) + ac * (vc_ * den); }
                    const float dd = (q - p).dot(q - p);
                    if (dd < best) { best = dd; bq = q; bn = tn; }
                }
            }
            if (best < 1e29f) { r.v[i] = bq; r.n[i] = bn; ++snapped; }
            else r.n[i] = nn;
        }
        }
        if (snapped < int(r.v.size())) std::printf("[partial-retopo]   %zu of %zu points found no sculpt within a quad: left on the copy\n",
                                                   r.v.size() - size_t(snapped), r.v.size());
    }
    if (const int cv = partial_caved(r)) std::printf("[partial-retopo]   %d quad(s) bent at a sharp spot (Retopo Smooth evens them)\n", cv);
    r.ms_snap = ms(ts);
    // the twinned pieces last, points and faces, so Retopo reflects exactly them (pieces share no points)
    if (r.twin) {
        const size_t nf = r.face_off.size() - 1, nvv = r.v.size();
        std::vector<char> vt(nvv, 0);
        for (size_t f = 0; f < nf; ++f) if (face_twin[f]) for (uint32_t k = r.face_off[f]; k < r.face_off[f + 1]; ++k) vt[r.faces[k]] = 1;
        std::vector<uint32_t> nid(nvv);
        std::vector<Vec3> nv2, nn2;
        for (int pass = 0; pass < 2; ++pass) {
            if (pass == 1) r.twin_v0 = uint32_t(nv2.size());
            for (size_t i = 0; i < nvv; ++i) if (vt[i] == pass) { nid[i] = uint32_t(nv2.size()); nv2.push_back(r.v[i]); nn2.push_back(r.n[i]); }
        }
        std::vector<uint32_t> nf2, no2{0};
        for (int pass = 0; pass < 2; ++pass) {
            if (pass == 1) r.twin_f0 = uint32_t(no2.size() - 1);
            for (size_t f = 0; f < nf; ++f) {
                if (face_twin[f] != pass) continue;
                for (uint32_t k = r.face_off[f]; k < r.face_off[f + 1]; ++k) nf2.push_back(nid[r.faces[k]]);
                no2.push_back(uint32_t(nf2.size()));
            }
        }
        r.v.swap(nv2); r.n.swap(nn2); r.faces.swap(nf2); r.face_off.swap(no2);
        if (r.twin_f0 + 1 >= r.face_off.size()) r.twin = false;   // every twinned piece failed
    }
    r.ok = true;
    std::printf("[partial-retopo] %d quads + %d triangles, %zu points%s | coarsen %.0f ms, lay %.0f ms, snap %.0f ms, all %.0f ms\n",
                r.quads, r.tris, r.v.size(), r.twin ? ", +x half (twin in Retopo)" : "", r.ms_coarse, r.ms_lay,
                r.ms_snap, ms(t0));
}
}  // namespace

// The floating button's press (input.partial_retopo_requested): the copy taken here, the work on a thread.
static void app_partial_retopo_start(App& a) {
    auto& input = a.input;
    auto& scene = a.scene;
    auto say = [&](const char* fmt, auto... args) {
        std::snprintf(input.notification, sizeof(input.notification), fmt, args...);
        input.notification_timer = 6.0f;
        std::printf("[partial-retopo] %s\n", input.notification);
    };
    if (g_partial) return;
    if (g_local || input.remesh_in_progress || input.qdt_busy) { say("%s", "Partial retopo: wait for the remesh to finish"); return; }
    scene.materialize_active_cpu();
    MeshEntity& ent = scene.active_entity();
    Mesh& m = ent.mesh;
    const uint32_t vc = m.vertex_count();
    if (m.mask.size() != vc) { say("%s", "Partial retopo: mask the part to retopo first"); return; }
    auto run = std::make_shared<PartialRun>();
    run->x = m.pos_x; run->y = m.pos_y; run->z = m.pos_z;
    run->idx = m.indices;
    run->mask = m.mask;
    run->mirror = input.mirror_x;
    run->size_pct = input.partial_retopo_size;
    run->entity = ent.id;
#ifdef CHISEL_LAYOUT_GPU_APP
    run->gpu = layout_gpu::app_context();
#elif defined(CHISEL_LAYOUT_GPU_WEB)
    run->gpu = true;
#endif
    std::printf("[partial-retopo] %u v / %zu t, quad size %.1f%%%s\n", vc, m.indices.size() / 3, run->size_pct,
                run->mirror ? ", mirror" : "");
    // CHISEL_PARTIAL_DUMP=<file>: this press's input as it goes in (CHISEL_PARTIAL_LOAD runs it again, alone)
    if (const char* dp = std::getenv("CHISEL_PARTIAL_DUMP")) {
        if (FILE* f = std::fopen(dp, "wb")) {
            const uint64_t nv = run->x.size(), ni = run->idx.size();
            const int32_t mir = run->mirror;
            std::fwrite(&nv, 8, 1, f); std::fwrite(&ni, 8, 1, f);
            std::fwrite(&run->size_pct, 4, 1, f); std::fwrite(&mir, 4, 1, f);
            std::fwrite(run->x.data(), 4, nv, f); std::fwrite(run->y.data(), 4, nv, f); std::fwrite(run->z.data(), 4, nv, f);
            std::fwrite(run->mask.data(), 4, nv, f); std::fwrite(run->idx.data(), 4, ni, f);
            std::fclose(f);
            std::printf("[partial-retopo] input written to %s\n", dp);
        }
    }
    g_partial = run;
    input.partial_retopo_running = true;
#ifdef CHISEL_LAYOUT_GPU_WEB
    if (!web_layout_run_job([run]() { partial_run(*run); })) {
        g_partial.reset();
        input.partial_retopo_running = false;
        say("%s", "Partial retopo: a Patch Layout is still running, try again when it's done");
    }
#elif defined(__EMSCRIPTEN__)
    partial_run(*run);
#else
    std::thread([run]() { partial_run(*run); }).detach();
#endif
}

// Each frame: a press starts a run; a finished one goes into the mesh's retopo, and Retopo mode shows it.
static void app_partial_retopo_poll(App& a) {
    auto& input = a.input;
    // CHISEL_PARTIAL_LOAD=<file> (from CHISEL_PARTIAL_DUMP): that input laid alone, on this thread, the result to
    // CHISEL_AUTO_PARTIAL_OBJ, then quit. A test bench on the user's own selection.
    static bool bench_done = false;
    if (!bench_done) {
        bench_done = true;
        if (const char* lp = std::getenv("CHISEL_PARTIAL_LOAD")) {
            PartialRun r;
            if (FILE* f = std::fopen(lp, "rb")) {
                uint64_t nv = 0, ni = 0; int32_t mir = 0;
                bool ok = std::fread(&nv, 8, 1, f) == 1 && std::fread(&ni, 8, 1, f) == 1 && std::fread(&r.size_pct, 4, 1, f) == 1
                       && std::fread(&mir, 4, 1, f) == 1;
                r.x.resize(nv); r.y.resize(nv); r.z.resize(nv); r.mask.resize(nv); r.idx.resize(ni);
                ok = ok && std::fread(r.x.data(), 4, nv, f) == nv && std::fread(r.y.data(), 4, nv, f) == nv
                        && std::fread(r.z.data(), 4, nv, f) == nv && std::fread(r.mask.data(), 4, nv, f) == nv
                        && std::fread(r.idx.data(), 4, ni, f) == ni;
                std::fclose(f);
                r.mirror = mir != 0;
                if (const char* q = std::getenv("CHISEL_AUTO_PARTIAL_SIZE")) r.size_pct = (float)std::atof(q);
#ifdef CHISEL_LAYOUT_GPU_APP
                r.gpu = layout_gpu::app_context();
#endif
                if (ok) { std::thread t([&r]() { partial_run(r); }); t.join(); }   // as the app runs it (its own GPU context)
                std::printf("[partial-bench] %s: %s, %d quads, %d triangles, %d bent\n", lp, r.ok ? "laid" : r.why.c_str(),
                            r.quads, r.tris, r.ok ? partial_caved(r) : 0);
                if (const char* op = std::getenv("CHISEL_AUTO_PARTIAL_OBJ"); op && r.ok) {
                    if (FILE* o = std::fopen(op, "w")) {
                        for (const Vec3& v : r.v) std::fprintf(o, "v %f %f %f\n", v.x, v.y, v.z);
                        for (size_t fi = 0; fi + 1 < r.face_off.size(); fi++) {
                            std::fprintf(o, "f");
                            for (uint32_t k = r.face_off[fi]; k < r.face_off[fi + 1]; k++) std::fprintf(o, " %u", r.faces[k] + 1);
                            std::fprintf(o, "\n");
                        }
                        std::fclose(o);
                    }
                }
            } else std::printf("[partial-bench] can't read %s\n", lp);
            std::fflush(stdout);
            debug_console::pump();
            std::_Exit(0);
        }
    }
    if (input.partial_retopo_requested) {
        input.partial_retopo_requested = false;
        app_partial_retopo_start(a);
    }
    if (!g_partial || !recorder::job_done("partial_retopo", g_partial->done)) return;
    std::shared_ptr<PartialRun> run = std::move(g_partial);
    input.partial_retopo_running = false;
    auto say = [&](float secs, const char* fmt, auto... args) {
        std::snprintf(input.notification, sizeof(input.notification), fmt, args...);
        input.notification_timer = secs;
        std::printf("[partial-retopo] %s\n", input.notification);
    };
    MeshEntity& ent = a.scene.active_entity();
    if (ent.id != run->entity) { say(5.0f, "%s", "Partial retopo: the mesh changed while it ran, nothing added"); return; }
    if (!run->ok) { say(6.0f, "Partial retopo: %s", run->why.c_str()); return; }
    if (const char* why = retopo_add_island(ent.retopo, run->v, run->n, run->face_off, run->faces, "Quad patch",
                                            run->twin, run->twin_v0, run->twin_f0)) {
        say(5.0f, "Partial retopo: %s", why);
        return;
    }
    input.partial_retopo = false;
    input.enter_retopo_mode();
    if (run->pieces_failed)
        say(8.0f, "Partial retopo: %d quads added%s; %d part(s) wouldn't lay, try another Quad size for them", run->quads,
            run->twin ? ", mirrored" : "", run->pieces_failed);
    else
        say(6.0f, "Partial retopo: %d quads added as a Retopo island%s (Ctrl+Z takes it back)", run->quads,
            run->twin ? ", mirrored" : "");
    a.scene.mark_edited();
}

static void app_quad_dyntopo_collapse(App& a);   // quad dyntopo section below

void app_ops_remesh_and_merge(App& a) {
    auto& input = a.input;
    if (input.qdt_collapse_requested) {
        input.qdt_collapse_requested = false;
        app_quad_dyntopo_collapse(a);
    }
    auto& scene = a.scene;
    auto& mesh = a.mesh;
    auto& multires = a.multires;
    auto& compute = a.compute;
    auto& brush_stroke = a.brush_stroke;
    auto& xforms = a.xforms;
    auto& vmerge_job = a.vmerge_job;
    auto& app_state = a.app_state;
    auto& mesh_center = a.mesh_center;
    auto& mesh_radius = a.mesh_radius;
    auto& screen_buffers_dirty = a.screen_buffers_dirty;
    auto& rescue = a.rescue;
    auto& remesh_chained_from_merge = a.remesh_chained_from_merge;
    auto refresh_active_gpu_residency = [&]() { app_refresh_active_gpu_residency(a); };
    auto take_rescue = [&](const char* op) { app_take_rescue(a, op); };
    auto arm_geometry_handoff = [&](const Mesh& m) { app_arm_geometry_handoff(a, m); };
    // ---- Remesh execution ----
    // The remesh is a job: setup, each outer iteration and the two finishing
    // passes are one step a frame. The first frame only raises remesh_in_progress
    // so the panel is up before setup (the slowest step) runs.
    static bool remesh_shown = false;
    static RemeshJob* remesh_job = nullptr;
    if (input.qdt_busy) {
        // a dyntopo pen-up is still laying (its thread, or the web's fiber): a remesh waits for it
    } else if (input.remesh_requested && !remesh_shown) {
        remesh_shown = true;
        input.remesh_in_progress = true;
        input.remesh_progress = 0.0f;
    } else if (input.remesh_requested) {
        remesh_shown = false;
        input.remesh_requested = false;
        input.remesh_in_progress = true;

        scene.materialize_active_cpu();  // 2b: remesh reads the live surface (mesh.pos)
        mesh = &scene.active_mesh();
        multires = &scene.active_multires();

        // A mask: the masked part stays exactly as it is, the rest is re-laid as quads (app_masked_remesh_start)
        if (remesh_chained_from_merge || !app_masked_remesh_start(a)) {
        // Adaptive-remesh guard (density spec Q2): a red-heavy field at a
        // small fine-mult can explode tri counts the same way keymashed
        // subdivision does. Same predicted-size check, same refusal toast.
        bool remesh_refused = false;
        // The detail slider multiplies the count on either path, so it rides
        // the same guard — a x4 on a big mesh is the uniform version of the
        // red-heavy field this was written for.
        const float detail = input.remesh_detail;
        if (!mesh->density.empty() || detail > 1.0f) {
            const uint64_t base_pred = mesh->density.empty()
                ? (uint64_t)mesh->tri_count()
                : predict_adaptive_tris(*mesh, 0.0f, input.density_coarse_mult,
                                        input.density_fine_mult);
            const uint64_t tris_pred = (uint64_t)((double)base_pred * std::max(1.0f, detail));
            const uint64_t bytes_pred = tris_pred * kBiggestBufferBytesPerTri;
            const gpu::DeviceLimits dl = gpu::device_limits();
            const uint64_t budget = dl.max_buffer_size < dl.max_storage_binding_size
                                  ? dl.max_buffer_size : dl.max_storage_binding_size;
            if (bytes_pred > budget) {
                std::snprintf(input.notification, sizeof(input.notification),
                              "Remesh would exceed GPU limits (%.1fM tris)",
                              (double)tris_pred / 1e6);
                input.notification_timer = 4.0f;
                std::printf("[remesh] refused: %.1fM predicted tris needs %llu MB, device grants %llu MB\n",
                            (double)tris_pred / 1e6,
                            (unsigned long long)(bytes_pred >> 20),
                            (unsigned long long)(budget >> 20));
                remesh_refused = true;
            }
        }

        // Rescue copy before the topology goes. A second remesh replaces the
        // first's snapshot — one step back means the LAST remesh — but a
        // remesh chained off a merge leaves the merge's snapshot alone.
        if (!remesh_refused && !remesh_chained_from_merge) take_rescue("remesh");

        // Destructive remesh breaks topology mirror — switch to spatial
        // mode afterward. Mirror setting (input.mirror_x) is preserved.
        // Dev hook: CHISEL_REMESH_SRC_DUMP=<path.obj> writes the mesh going IN.
        if (!remesh_refused)
            if (const char* dump = std::getenv("CHISEL_REMESH_SRC_DUMP"))
                mesh->export_obj(dump);
        if (!remesh_refused)
            remesh_job = remesh_begin(*mesh, *multires, 0.0f, 10,
                                      compute.supported ? &compute : nullptr,
                                      input.density_coarse_mult,
                                      input.density_fine_mult,
                                      input.remesh_keep_detail,
                                      input.remesh_detail,
                                      // A chained remesh finishes the merge, so it
                                      // keeps the side the merge dialog picked.
                                      remesh_chained_from_merge ? input.voxel_merge_mirror
                                                                : input.mirror_x);
        else {
            remesh_chained_from_merge = false;
            input.remesh_in_progress = false;
            if (std::getenv("CHISEL_AUTO_QUIT")) {   // scripted run: a refusal ends it too
                std::fflush(stdout);
                debug_console::pump();
                std::_Exit(3);
            }
        }
        }   // not a masked remesh
    }
    app_masked_remesh_poll(a);
    app_partial_retopo_poll(a);
    app_quad_dyntopo_poll(a);

    // ---- Rebuild levels ----
    // A dense mesh with no levels gets a stack under it, in three phases a frame or
    // more apart: (1) the normal remesh job takes it down to a coarse base, (2) one
    // level a frame is subdivided back up and shrinkwrapped onto the original, kept
    // here as a soup, (3) the lower levels are fitted to the top and the paint is
    // carried. After that it is an ordinary stack: D / Shift+D, cascade, projection.
    struct RebuildLevels {
        int stage = 0;                 // 0 idle, 1 remeshing down, 2 wrapping levels
        int levels = 0, done = 0;
        std::vector<float> pos;        // the original, xyz per vertex
        std::vector<uint32_t> idx, color;
        float base_edge = 0.0f, src_edge = 0.0f;
        double t0 = 0.0;
        bool flow_base = false;        // L0 is a Flow merge's grid, not a remesh
        std::string note;              // the chaining merge's note, repeated when the levels are done
    };
    static RebuildLevels rb;
    static std::string merge_note;     // a merge's note, handed to the Rebuild levels it chains
    if (input.rebuild_levels_requested) {
        input.rebuild_levels_requested = false;
        const bool chained = input.rebuild_levels_chained;
        input.rebuild_levels_chained = false;
        int N = std::min(MULTIRES_MAX_LEVEL, std::max(1, input.rebuild_levels_count));
        const uint64_t T = mesh->tri_count();
        // A Flow merge laid its grid for exactly these levels: that grid is L0, no remesh.
        std::vector<float> fb_pos; std::vector<uint32_t> fb_idx; int fb_levels = 0; float fb_edge = 0.0f;
        const bool flow_base = chained && sdf_take_flow_base(fb_pos, fb_idx, fb_levels, fb_edge)
                            && fb_levels == N;
        if (flow_base) {
            scene.materialize_active_cpu();
            mesh = &scene.active_mesh();
            multires = &scene.active_multires();
            const uint32_t vc = mesh->vertex_count();
            double area = 0.0;
            for (uint32_t t = 0; t < mesh->tri_count(); t++) {
                const Vec3 p0 = mesh->get_pos(mesh->indices[t*3]);
                area += 0.5 * (double)(mesh->get_pos(mesh->indices[t*3+1]) - p0)
                                  .cross(mesh->get_pos(mesh->indices[t*3+2]) - p0).length();
            }
            rb = RebuildLevels{};
            rb.stage = 2; rb.levels = N; rb.t0 = glfwGetTime(); rb.flow_base = true;
            rb.note.swap(merge_note);
            rb.base_edge = fb_edge;
            rb.src_edge  = (float)std::sqrt(4.0 * area / (std::sqrt(3.0) * std::max<double>(1.0, (double)T)));
            rb.pos.resize((size_t)vc * 3);
            for (uint32_t v = 0; v < vc; v++) {
                rb.pos[v*3] = mesh->pos_x[v]; rb.pos[v*3+1] = mesh->pos_y[v]; rb.pos[v*3+2] = mesh->pos_z[v];
            }
            rb.idx = mesh->indices;
            if (mesh->color.size() == vc) rb.color = mesh->color;
            // Install the grid as the live mesh and a fresh level-0 lock, as a remesh
            // would leave it (see the end of remesh_tick).
            Mesh b;
            const uint32_t bv = (uint32_t)(fb_pos.size() / 3);
            b.pos_x.resize(bv); b.pos_y.resize(bv); b.pos_z.resize(bv);
            b.norm_x.resize(bv); b.norm_y.resize(bv); b.norm_z.resize(bv);   // recompute_normals fills, doesn't size
            for (uint32_t v = 0; v < bv; v++) { b.pos_x[v] = fb_pos[v*3]; b.pos_y[v] = fb_pos[v*3+1]; b.pos_z[v] = fb_pos[v*3+2]; }
            b.indices = std::move(fb_idx);
            b.build_adjacency();
            b.recompute_normals();
            if (const char* dump = std::getenv("CHISEL_FLOW_BASE_DUMP")) b.export_obj(dump);   // dev: the grid as handed over
            scene.splice_active(b);
            scene.set_mirror_topology(false);
            scene.active_entity().subdiv_level = 0;
            scene.collapse_selection_to_active();
            mesh = &scene.active_mesh();
            multires = &scene.active_multires();
            paint_layers_drop_stale(mesh->paint_layers, mesh->vertex_count());
            MultiresStack& stack = *multires;
            stack.base = *mesh;
            stack.base.paint_layers = PaintLayerStack{};
            stack.base_level = 0; stack.current_level = 0;
            stack.disp.clear(); stack.frames.clear(); stack.mirror.clear(); stack.base_mirror.clear();
            stack.midpoint_parents.clear(); stack.topo_cache.clear(); stack.lock_stamp = 0;
            stack.color.clear(); stack.mask.clear(); stack.density.clear();
            stack.base.color.clear(); stack.base.mask.clear(); stack.base.density.clear();
            stack.locked = true;
            mesh->mask.clear();
            scene.refresh_mirror_map();
            scene.sync();
            mesh = &scene.active_mesh();
            multires = &scene.active_multires();
            refresh_active_gpu_residency();
            screen_buffers_dirty = true;
            input.rebuild_levels_running = true;
            input.remesh_in_progress = true;
            input.remesh_progress = 0.0f;
            std::printf("[rebuild] %d levels over %llu tris: Flow grid as the base (%u verts, %zu tris, edge %.4f), source edge %.4f\n",
                        N, (unsigned long long)T, bv, b.indices.size() / 3, rb.base_edge, rb.src_edge);
        } else {
        // Chained off an SDF merge, the dialog couldn't know the result's size: take as
        // many of the asked-for levels as the result has room for, rather than refuse.
        if (chained)
            while (N > 1 && (double)T / std::pow(4.0, N) < 400.0) N--;
        const double base_tris = (double)T / std::pow(4.0, N);
        const char* refuse = nullptr;
        if (rb.stage || remesh_job || input.remesh_requested || input.remesh_in_progress || vmerge_job)
            refuse = "Busy - try again when it finishes";
        else if (app_state != AppState::IDLE) refuse = "Finish the stroke first";
        else if (!multires->locked)           refuse = "Nothing to rebuild";
        else if (!multires->disp.empty())     refuse = "It already has subdiv levels - delete them first";
        // Below a few hundred tris the remesher can't hold a shape at all.
        else if (base_tris < 400.0)           refuse = "Too few triangles for that many levels";
        if (refuse) {
            std::snprintf(input.notification, sizeof(input.notification), "Rebuild levels: %s", refuse);
            input.notification_timer = 3.0f;
            std::printf("[rebuild] refused: %s\n", refuse);
        } else {
            scene.materialize_active_cpu();   // reads the live surface
            // After a merge, Undo should reach back past both, so the merge's copy stays.
            if (!chained) take_rescue("rebuild levels");
            mesh = &scene.active_mesh();       // the rescue may have rebuilt the scene
            multires = &scene.active_multires();
            const uint32_t vc = mesh->vertex_count();
            double area = 0.0;
            for (uint32_t t = 0; t < mesh->tri_count(); t++) {
                const Vec3 p0 = mesh->get_pos(mesh->indices[t*3]);
                area += 0.5 * (double)(mesh->get_pos(mesh->indices[t*3+1]) - p0)
                                  .cross(mesh->get_pos(mesh->indices[t*3+2]) - p0).length();
            }
            // Edge of an even mesh of n tris over this area. 0.87: the remesher settles
            // ~15% longer than it is aimed (same correction as its detail slider).
            auto edge_for = [&](double n) {
                return (float)std::sqrt(4.0 * area / (std::sqrt(3.0) * std::max(1.0, n)));
            };
            rb = RebuildLevels{};
            rb.stage = 1; rb.levels = N; rb.t0 = glfwGetTime();
            if (chained) rb.note.swap(merge_note);
            rb.base_edge = 0.87f * edge_for(base_tris);
            rb.src_edge  = edge_for((double)T);
            rb.pos.resize((size_t)vc * 3);
            for (uint32_t v = 0; v < vc; v++) {
                rb.pos[v*3] = mesh->pos_x[v]; rb.pos[v*3+1] = mesh->pos_y[v]; rb.pos[v*3+2] = mesh->pos_z[v];
            }
            rb.idx = mesh->indices;
            if (mesh->color.size() == vc) rb.color = mesh->color;
            mesh->mask.clear();                // the whole mesh is rebuilt; a mask would pin parts
            std::printf("[rebuild] %d levels over %llu tris: base edge %.4f (~%.0f tris), source edge %.4f\n",
                        N, (unsigned long long)T, rb.base_edge, base_tris, rb.src_edge);
            remesh_job = remesh_begin(*mesh, *multires, rb.base_edge, 10 + 4 * N,
                                      compute.supported ? &compute : nullptr,
                                      input.density_coarse_mult, input.density_fine_mult,
                                      true, 1.0f,
                                      // chained: the merge's own mirror pick, as its remesh does
                                      chained ? input.voxel_merge_mirror : input.mirror_x);
            // The top comes out at base x 4^N: a base that stops short of its target
            // puts the top that far over the original's count.
            remesh_set_target_tris(*remesh_job, (uint32_t)base_tris);
            input.rebuild_levels_running = true;
            input.remesh_in_progress = true;
            input.remesh_progress = 0.0f;
        }
        }
    }

    // Advance an in-flight remesh by one step; the rest runs once it is done.
    RemeshResult result;
    if (remesh_job && remesh_tick(*remesh_job, result)) {
        remesh_destroy(remesh_job);
        remesh_job = nullptr;

        // Dev hook: CHISEL_REMESH_DUMP=<path.obj> writes the remesh result;
        // CHISEL_AUTO_QUIT=1 then exits, so a scripted run ends on its own.
        if (result.success)
            if (const char* dump = std::getenv("CHISEL_REMESH_DUMP"))
                mesh->export_obj(dump);
        if (std::getenv("CHISEL_AUTO_QUIT") && rb.stage != 1) {
            std::fflush(stdout);
            debug_console::pump();   // stdout is piped through the ~ console
            std::_Exit(result.success ? 0 : 3);
        }
        if (result.success) {
            scene.mark_edited();
            mesh->mask.clear();
            // The remesh rebuilt the ACTIVE entity's mesh + multires base. Leave every other entity untouched — only the active
            // one was remeshed. Its topology is fresh (base level 0), so reset
            // its subdiv level, refresh its mirror map, and re-sync the working
            // set. Spatial mirror mode: destructive remesh breaks topology mirror.
            scene.set_mirror_topology(false);
            scene.active_entity().subdiv_level = 0;
            // Remesh is single-entity: it only rebuilt the active mesh, so a
            // leftover multi-selection is stale. Collapse it to the active
            // entity now — clears the deselected tint and keeps downstream
            // ops (edit-mode entry, merge) from acting on a mixed set.
            scene.collapse_selection_to_active();
            scene.refresh_mirror_map();
            scene.sync();
            mesh = &scene.active_mesh();
            multires = &scene.active_multires();
            // Same resync as the voxel merge: the GPU copy of the base still
            // holds the PRE-remesh mesh, and strokes at the base level are
            // diffed against it and later materialized from it. Without this,
            // every stroke after a remesh landed as old-mesh positions at the
            // new mesh's ids — invisible until the next level change rebuilt
            // the model from them (2026-09-25).
            refresh_active_gpu_residency();
            screen_buffers_dirty = true;
            brush_stroke.vertex_count = 0;
            brush_stroke.phase = StrokePhase::NONE;
            app_state = AppState::IDLE;
            if (result.selected_tris > 0) { scene.active_undo().clear(&compute); xforms.clear(); }
            std::snprintf(input.notification, sizeof(input.notification),
                          "Remesh: %u sel, %u/%u -> %u/%u v/t",
                          result.selected_tris,
                          result.old_verts, result.old_tris,
                          result.new_verts, result.new_tris);
            input.notification_timer = 4.0f;
        } else {
            // Nothing changed, so there is nothing this remesh can rescue —
            // but a chained one must leave the merge's snapshot standing.
            if (!remesh_chained_from_merge) rescue.clear();
            std::printf("[remesh] FAILED: %s\n", result.error.c_str());
            std::snprintf(input.notification, sizeof(input.notification),
                          "Remesh failed: %.200s",
                          result.error.empty() ? "check console" : result.error.c_str());
            input.notification_timer = 4.0f;
        }

        remesh_chained_from_merge = false;
        input.remesh_in_progress = false;
        if (rb.stage == 1) {
            if (result.success) {
                rb.stage = 2;                       // levels from next frame
                input.remesh_in_progress = true;    // keeps the guards and the panel up
            } else {
                rb = RebuildLevels{};
                input.rebuild_levels_running = false;
            }
        }
    }
    if (remesh_job) input.remesh_progress = remesh_progress(*remesh_job) / (float)(rb.stage == 1 ? rb.levels + 1 : 1);

    // Rebuild levels, phase 2-3: one level a frame, then the fit.
    if (rb.stage == 2 && !remesh_job) {
        // The gap between a fresh subdivided level and the original is a fraction of
        // the level below's edge; reach one whole edge. The grid cell stays near the
        // source's own edge, or every lookup at the coarse levels scans thousands of tris.
        const float parent_edge = rb.base_edge / (float)(1u << rb.done);
        const float reach = std::max(parent_edge, 3.0f * rb.src_edge);
        const float cell  = std::max(2.0f * rb.src_edge, 0.25f * reach);
        uint32_t filled = 0;
        static const bool lin_env = std::getenv("CHISEL_REBUILD_LINWRAP") != nullptr;   // dev: linear wrap for Flow bases (worse on the orc, 2026-11-27)
        rebuild_wrap_level(*multires, rb.pos, rb.idx, reach, cell, filled, rb.flow_base && lin_env);
        rb.done++;
        input.remesh_progress = (float)(rb.done + 1) / (float)(rb.levels + 1);
        if (rb.done >= rb.levels || multires->base_level + (int)multires->disp.size() >= MULTIRES_MAX_LEVEL) {
            rebuild_finish(*multires, rb.pos, rb.idx, rb.color, 2.0f * std::max(rb.src_edge, parent_edge * 0.5f),
                           !rb.flow_base);   // a Flow base stays as laid: fitting it only grew spikes, the top came out identical
            const int top = multires->base_level + (int)multires->disp.size();
            multires->current_level = top;
            if (scene.alive_count() <= 1) {
                cascade_to_level(*multires, *mesh, top, &compute, true);
                arm_geometry_handoff(*mesh);
                scene.refresh_mirror_map();
                scene.sync();
            } else {
                Mesh solo;
                multires_reclaim_live_topo(*multires, *mesh);
                cascade_to_level(*multires, solo, top, &compute, true);
                arm_geometry_handoff(solo);
                scene.splice_active(solo);
                scene.refresh_mirror_map();
            }
            mesh = &scene.active_mesh();
            multires = &scene.active_multires();
            // New topology at every level: no stroke or transform in the history fits it.
            // The rescue copy (taken at the start) is what Undo reaches instead.
            scene.active_undo().clear(&compute);
            xforms.clear();
            scene.mark_edited();
            refresh_active_gpu_residency();
            mesh->compute_bounding_sphere(mesh_center, mesh_radius);
            screen_buffers_dirty = true;
            std::snprintf(input.notification, sizeof(input.notification),
                          "Rebuilt %d subdiv levels: base %u tris, top %u tris",
                          top - multires->base_level, multires->base.tri_count(), mesh->tri_count());
            input.notification_timer = 4.0f;
            if (!rb.note.empty()) {   // e.g. Flow stepped aside: the levels aren't on its grid
                const size_t at = std::strlen(input.notification);
                std::snprintf(input.notification + at, sizeof(input.notification) - at, " | %s", rb.note.c_str());
                input.notification_timer = 10.0f;
            }
            std::printf("[rebuild] done in %.0f ms: L%d..L%d, base %u tris, top %u tris\n",
                        (glfwGetTime() - rb.t0) * 1000.0, multires->base_level, top,
                        multires->base.tri_count(), mesh->tri_count());
            if (const char* dump = std::getenv("CHISEL_REBUILD_DUMP")) {
                mesh->export_obj(dump);
                Mesh base_view;
                cascade_to_level(*multires, base_view, multires->base_level);
                std::string bp = std::string(dump) + ".base.obj";
                base_view.export_obj(bp.c_str());
            }
            rb = RebuildLevels{};
            input.rebuild_levels_running = false;
            input.remesh_in_progress = false;
            if (std::getenv("CHISEL_AUTO_QUIT")) {
                std::fflush(stdout);
                debug_console::pump();
                std::_Exit(0);
            }
        }
    }

    // ---- Voxel merge execution (SDF join-for-print) ----
    // Kick off a merge: build the job (gather/grid/alloc/compile), then let the
    // per-frame advance below tick it to completion. The merge spans frames so the
    // window stays responsive and the progress HUD animates (the winding-sign pass
    // alone is seconds at R>=128).
    if (input.voxel_merge_requested) {
        input.voxel_merge_requested = false;
        if (!compute.supported) {
            std::snprintf(input.notification, sizeof(input.notification),
                          "SDF remesh needs GPU compute (unavailable)");
            input.notification_timer = 4.0f;
        } else if (!vmerge_job && !app_sdf_fits_web_heap(a)) {
            // refused: the toast and log line are set inside
        } else if (!vmerge_job) {
            take_rescue("SDF remesh");
            scene.materialize_active_cpu();  // 2b: merge reads the live surface (mesh.pos)
            if (const char* dump = std::getenv("CHISEL_MERGE_SRC_DUMP"))   // dev: pre-merge mesh
                scene.active_mesh().export_obj(dump);
            vmerge_job = voxel_merge_begin(scene, compute,
                                           input.voxel_merge_resolution,
                                           input.voxel_merge_mirror,
                                           input.voxel_merge_surface_nets,
                                           input.voxel_merge_subtract,
                                           input.remesh_keep_detail,
                                           input.voxel_merge_close_holes,
                                           SdfPatternOpts{ input.voxel_merge_pattern, input.voxel_merge_poles,
                                                           input.voxel_merge_poles_on,
                                                           input.voxel_merge_rebuild_levels,
                                                           input.voxel_merge_quad_rings });
            input.voxel_merge_in_progress = true;
        }
    }

    // Advance an in-flight merge by one budgeted step.
    if (vmerge_job) {
        VoxelMergeResult vm;
        VoxelMergeStatus st = voxel_merge_tick(scene, compute, *vmerge_job, vm);
        if (st != VoxelMergeStatus::Working) {
            voxel_merge_destroy(vmerge_job);
            vmerge_job = nullptr;
            input.voxel_merge_in_progress = false;

            if (st == VoxelMergeStatus::Done && vm.success) {
                scene.mark_edited();
                // Mirror merge yields a tessellation-symmetric mesh → topology
                // mirror gives an exact partner map. Faithful merge is generic
                // geometry → spatial mirror. Either way refresh from the fresh mesh.
                scene.set_mirror_topology(input.voxel_merge_mirror);
                scene.refresh_mirror_map();
                scene.sync();
                mesh = &scene.active_mesh();
                multires = &scene.active_multires();
                // The merge replaces the active entity wholesale; resync the
                // GPU-residency mirror to the fresh mesh's current level so the
                // Phase-2 diff/apply shaders read a valid disp/base layer.
                refresh_active_gpu_residency();
                mesh->compute_bounding_sphere(mesh_center, mesh_radius);
                screen_buffers_dirty = true;
                brush_stroke.vertex_count = 0;
                brush_stroke.phase = StrokePhase::NONE;
                app_state = AppState::IDLE;
                bool watertight = (vm.boundary_edges == 0 && vm.nonmanifold_edges == 0);
                std::snprintf(input.notification, sizeof(input.notification),
                              "SDF remesh %u -> %u v / %u t (R=%u, %.0f ms) | %s: %u comp, %u bnd, %u nonmf",
                              vm.in_entities, vm.out_verts, vm.out_tris,
                              vm.R, vm.elapsed_ms,
                              watertight ? "watertight" : "NOT watertight",
                              vm.components, vm.boundary_edges, vm.nonmanifold_edges);
                if (vm.wrapped) {
                    const size_t at = std::strlen(input.notification);
                    std::snprintf(input.notification + at, sizeof(input.notification) - at,
                                  " | thin skin: wrapped");
                }
                if (scene.merge_uv_dropped()) {
                    const size_t at = std::strlen(input.notification);
                    std::snprintf(input.notification + at, sizeof(input.notification) - at,
                                  " | retopos joined, UVs need a re-unwrap");
                }
                input.notification_timer = 6.0f;
                if (!vm.note.empty()) {   // the merge did less than asked: say so on screen, not just the log
                    const size_t at = std::strlen(input.notification);
                    std::snprintf(input.notification + at, sizeof(input.notification) - at, " | %s", vm.note.c_str());
                    input.notification_timer = 10.0f;
                }
                merge_note = vm.note;
                std::printf("[voxel-merge] %s\n", input.notification);
                // Dev hook: CHISEL_MERGE_DUMP=<path.obj> writes the result for offline checks.
                if (const char* dump = std::getenv("CHISEL_MERGE_DUMP"))
                    mesh->export_obj(dump);
                // Chain the adaptive remesh: the merge output is uniform-dense
                // MC soup; when it carries a painted density field the user
                // wants the topology to follow it right away (D in the merge
                // dialog opts out). Runs through the normal remesh block next
                // frame — same GPU-limit guard, same notification.
                // Not after Patch Layout: the rebuild would remesh its quads into triangles
                // (the dialog greys Levels after out; this keeps a saved pick from sneaking in).
                const bool quads = input.voxel_merge_pattern == (int)SdfPattern::PatchLayout;
                if (input.voxel_merge_rebuild_levels > 0 && !quads) {
                    // Fresh subdiv levels under the merge result, the top kept near the
                    // merge's own count. Its remesh follows a density field too, so it
                    // stands in for the adaptive remesh below.
                    std::printf("[voxel-merge] chaining Rebuild levels (%d)\n",
                                input.voxel_merge_rebuild_levels);
                    input.rebuild_levels_count = input.voxel_merge_rebuild_levels;
                    input.rebuild_levels_requested = true;
                    input.rebuild_levels_chained = true;
                } else if (input.voxel_merge_adaptive && !mesh->density.empty()) {
                    std::printf("[voxel-merge] density field present -> chaining adaptive remesh\n");
                    input.remesh_requested = true;
                    remesh_chained_from_merge = true;
                }
            } else {
                // Untouched on the desktop: the rescue copy no longer bakes levels there.
                // The browser does not either: over its 1M cap there is no copy at all.
                rescue.clear();
                std::printf("[voxel-merge] FAILED: %s\n", vm.error.c_str());
                std::snprintf(input.notification, sizeof(input.notification),
                              "SDF remesh failed: %.200s", vm.error.c_str());
                input.notification_timer = 12.0f;   // 4 s went by unread (2026-11-25)
            }
            // CHISEL_AUTO_QUIT: a scripted merge ends on its own, like a scripted remesh
            // (a chained Rebuild levels ends it instead).
            if (std::getenv("CHISEL_AUTO_QUIT") && !input.rebuild_levels_requested) {
                std::fflush(stdout);
                debug_console::pump();   // stdout is piped through the ~ console
                std::_Exit(vm.success ? 0 : 3);
            }
        }
    }
}

// ---- Quad dyntopo -------------------------------------------------------------


namespace {
quad_dyntopo::Cache g_qdt;
bool g_qdt_ok = false;   // this stroke's pen-down found a mesh it can refine
// Tri dyntopo (tri_dyntopo.h): the dyntopo switch on a triangle mesh (anything that isn't mostly quads), or on any
// mesh with CHISEL_TDT=1. Each vertex's edge length before any stroke, kept while the mesh it was measured on is.
struct TriCache {
    std::vector<float> ref;
    bool valid = false;
    uint32_t entity = 0, vc = 0, tc = 0, topo = 0;
};
TriCache g_tdt;
bool g_tdt_on = false;   // this stroke's pen-down chose the triangle path
}
static void app_tri_dyntopo_after_stroke(App& a);

// Mostly quads (half its triangles paired, or more): quad dyntopo's. Anything else is a triangle mesh.
static bool mesh_is_quads(const Mesh& m) {
    std::vector<int32_t> mate;
    if (!m.quad_mates(mate)) return false;
    size_t paired = 0;
    for (int32_t x : mate) paired += x >= 0;
    return paired * 2 >= mate.size();
}

void app_topology_changed(App& a) {
    auto& scene = a.scene;
    // Same fixups as after a remesh: mirror pairs go by position from here on (and are
    // dropped: nothing reads them while quad dyntopo is on), the working buffers,
    // adjacency and the GPU's copy of the base come from the CPU mesh, the pick
    // buffers are stale.
    scene.set_mirror_topology(false);
    Mesh& m = scene.active_mesh();
    m.mirror_x_map.clear();
    a.compute.mirror_map_vertex_count = 0;      // the GPU's copy is for the old numbering
    scene.sync();
    a.mesh     = &scene.active_mesh();
    a.multires = &scene.active_multires();
    app_refresh_active_gpu_residency(a);
    a.screen_buffers_dirty = true;
    a.brush_stroke.vertex_count = 0;
    a.brush_stroke.phase = StrokePhase::NONE;
}

bool app_quad_dyntopo_ask_collapse(App& a) {
    auto& input = a.input;
    static uint32_t asked = 0xFFFFFFFFu;   // the mesh already asked about (Cancel = don't ask again)
    static bool was_on = false;
    if (!input.quad_dyntopo) { was_on = false; return false; }
    if (!was_on) { was_on = true; asked = 0xFFFFFFFFu; }   // switched on again: ask afresh
    if (input.interaction_mode != InputState::InteractionMode::EDIT || input.paint_mode) return false;
    MeshEntity& ent = a.scene.active_entity();
    const MultiresStack& mr = ent.multires;
    // no levels (collapsed, or never had any): forget the answer, so levels added later are asked about again
    // (it stuck on the mesh id: after one collapse, subdividing up again got the refusal with no question)
    if (!(mr.locked && (!mr.disp.empty() || mr.current_level != mr.base_level))) {
        if (asked == ent.id) asked = 0xFFFFFFFFu;
        return false;
    }
    if (asked == ent.id) return false;
    // Only where collapsing is all it takes: no UVs, no paint layers. A quad mesh's levels are quads (quad dyntopo),
    // a triangle mesh's triangles (tri dyntopo).
    const Mesh& m = ent.mesh;
    if (m.has_uv() || m.texture || m.normal_map || !m.paint_layers.empty())
        return false;
    asked = ent.id;
    static const bool force_tri = std::getenv("CHISEL_TDT") && std::atoi(std::getenv("CHISEL_TDT")) != 0;
    input.qdt_collapse_tris = force_tri || !mesh_is_quads(m);
    input.qdt_collapse_level = mr.current_level;
    input.qdt_collapse_quads = input.qdt_collapse_tris ? m.tri_count() : m.tri_count() / 2;
    input.qdt_collapse_confirm_pending = true;
    std::printf("[quad-dyntopo] mesh %u has subdivision levels: asking to collapse at L%d\n", ent.id, mr.current_level);
    return true;
}

// The prompt's Y: the level on screen becomes the mesh, the stack goes (as after a remesh). Undo reaches the
// rescue copy taken first, which keeps the levels.
static void app_quad_dyntopo_collapse(App& a) {
    auto& scene = a.scene;
    auto& input = a.input;
    app_take_rescue(a, "collapse levels");
    scene.materialize_active_cpu();   // the rescue may have rebuilt the scene: read it again
    MeshEntity& ent = scene.active_entity();
    Mesh& m = ent.mesh;
    const int level = ent.multires.current_level, top = ent.multires.base_level + int(ent.multires.disp.size());
    // Dyntopo's spare vertex slots (no face on them) come out of a level-up as NaN: the subdivision averages
    // their zero neighbours. Collapsed, they'd stay NaN in the base mesh for good; put them on the mesh's centre.
    {
        double c[3] = { 0, 0, 0 }; uint32_t nf = 0, nbad = 0;
        const uint32_t vc = m.vertex_count();
        for (uint32_t i = 0; i < vc; ++i)
            if (std::isfinite(m.pos_x[i]) && std::isfinite(m.pos_y[i]) && std::isfinite(m.pos_z[i])) { c[0] += m.pos_x[i]; c[1] += m.pos_y[i]; c[2] += m.pos_z[i]; ++nf; }
        if (nf) for (uint32_t i = 0; i < vc; ++i)
            if (!(std::isfinite(m.pos_x[i]) && std::isfinite(m.pos_y[i]) && std::isfinite(m.pos_z[i]))) {
                m.pos_x[i] = float(c[0] / nf); m.pos_y[i] = float(c[1] / nf); m.pos_z[i] = float(c[2] / nf); ++nbad;
            }
        if (nbad) std::printf("[quad-dyntopo] collapse: %u spare vertex slot(s) had no position (NaN), set to the centre\n", nbad);
    }
    ent.multires = MultiresStack{};
    multires_stack_init_from_lock(ent.multires, m, 0, false);
    ent.subdiv_level = 0;
    scene.active_undo().clear(&a.compute);   // no entry in it fits the stack that went
    scene.mark_edited();
    app_topology_changed(a);
    a.mesh->compute_bounding_sphere(a.mesh_center, a.mesh_radius);
    std::printf("[quad-dyntopo] collapsed levels L0..L%d at L%d: %u verts, %u quads\n",
                top, level, m.vertex_count(), m.tri_count() / 2);
    std::snprintf(input.notification, sizeof(input.notification),
                  "Levels collapsed: L%d is the mesh now - dyntopo is on", level);
    input.notification_timer = 3.0f;
}

void app_quad_dyntopo_pen_down(App& a) {
    auto& input = a.input;
    auto& scene = a.scene;
    g_qdt_ok = false;
    g_tdt_on = false;
    if (input.interaction_mode != InputState::InteractionMode::EDIT || input.paint_mode) return;
    MeshEntity& ent = scene.active_entity();
    const char* why = nullptr;
    const MultiresStack& mr = ent.multires;
    if (mr.locked && (!mr.disp.empty() || mr.current_level != mr.base_level))
        why = "Dyntopo: not on a mesh with subdivision levels";
    else if (ent.mesh.has_uv() || ent.mesh.texture || ent.mesh.normal_map)
        why = "Dyntopo: not on a mesh with UVs";
    else if (!ent.mesh.paint_layers.empty())
        why = "Dyntopo: not on a mesh with paint layers yet";
    if (!why) {
        scene.materialize_active_cpu();
        static const bool force_tri = std::getenv("CHISEL_TDT") && std::atoi(std::getenv("CHISEL_TDT")) != 0;
        if (force_tri || !mesh_is_quads(ent.mesh)) {
            // the triangle path: (re)measure each vertex's edge length if the mesh isn't the one it was measured on
            Mesh& m = ent.mesh;
            if (!g_tdt.valid || g_tdt.entity != ent.id || g_tdt.vc != m.vertex_count() || g_tdt.tc != m.tri_count()
                || g_tdt.topo != m.topo_version || g_tdt.ref.size() < m.vertex_count()) {
                const auto t0 = std::chrono::steady_clock::now();
                if (m.vert_tri_offset.size() != size_t(m.vertex_count()) + 1) m.build_adjacency();
                tri_dyntopo::MeshView mv;
                mv.x = m.pos_x.data(); mv.y = m.pos_y.data(); mv.z = m.pos_z.data(); mv.vc = m.vertex_count();
                mv.idx = m.indices.data(); mv.tc = m.tri_count();
                tri_dyntopo::measure_ref(mv, g_tdt.ref);
                g_tdt.valid = true; g_tdt.entity = ent.id; g_tdt.vc = m.vertex_count(); g_tdt.tc = m.tri_count();
                g_tdt.topo = m.topo_version;
                std::printf("[tri-dyntopo] measured %u verts' edge lengths (%.1f ms)\n", m.vertex_count(),
                            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            }
            g_tdt_on = true;
            return;
        }
        g_qdt_ok = quad_dyntopo::cache_ensure(g_qdt, ent.mesh, ent.id, why);
    }
    if (why) {
        static uint32_t told = 0xFFFFFFFFu;   // once per mesh, not every stroke
        if (told != ent.id) {
            told = ent.id;
            std::snprintf(input.notification, sizeof(input.notification), "%s", why);
            input.notification_timer = 4.0f;
        }
        std::printf("[quad-dyntopo] off for this stroke: %s\n", why);
    }
}

void app_quad_dyntopo_after_smooth(App& a) {
    g_tdt_on = false;   // tri: a Smooth stroke evens triangles out, nothing to refine
    if (!g_qdt_ok) return;
    g_qdt_ok = false;
    MeshEntity& ent = a.scene.active_entity();
    a.scene.materialize_active_cpu();
    quad_dyntopo::cache_sync_positions(g_qdt, ent.mesh, ent.id);
}

// One pen-up's re-lay. The web: all of it on the layout's fiber. Native: the lay (the slow part, seconds for a
// big traced one) on a thread of its own; reading the stroke in and writing the lay back on the main thread.
// app_quad_dyntopo_poll writes it back either way.
struct QdtRun {
    quad_dyntopo::Params p;
    std::vector<uint32_t> touched;
    std::shared_ptr<quad_dyntopo::TopoPatch> patch = std::make_shared<quad_dyntopo::TopoPatch>();
    quad_dyntopo::AppStats st;
    quad_dyntopo::StrokeLay lay;
    uint32_t v0 = 0, t0n = 0, entity = 0;
    double ms_pull = 0;
    double t_start = 0;       // glfwGetTime() at pen-up: how long the window kept going while it laid
    bool changed = false;
    bool trace_gpu = false;   // native: the lay thread borrows the layout's hidden GL context
    bool threaded = false;
    std::atomic<bool> done{false};
};
static std::shared_ptr<QdtRun> g_qdt_job;

static void qdt_report(QdtRun& r, Mesh& m);
// The re-lay in one go (the web's fiber, and native when the thread can't be had): the mesh and the dyntopo cache
// change, nothing else of the app's.
static void qdt_core(QdtRun& r, Mesh& m) {
    r.v0 = m.vertex_count(); r.t0n = m.tri_count();
    r.changed = quad_dyntopo::after_stroke(g_qdt, m, r.entity, r.touched, r.p, *r.patch, r.st);
    qdt_report(r, m);
}

static void qdt_report(QdtRun& r, Mesh& m) {
    const quad_dyntopo::Params& p = r.p;
    quad_dyntopo::AppStats& st = r.st;
    const bool changed = r.changed;
    std::printf("[quad-dyntopo] stroke touched %zu verts: %d splits (%d refused), %d paths, %d turns, %d rotations, "
                "%d stuck, %d squared, %d gated | poles %d -> %d | %u v / %u t -> %u v / %u t\n",
                r.touched.size(), st.refine.splits + st.close.splits, st.refine.refused + st.close.refused,
                st.close.paths, st.close.turns, st.close.rotations, st.close.stuck, st.squared, st.refine.gated, st.poles0, changed ? st.poles1 : st.poles0,
                r.v0, r.t0n, m.vertex_count(), m.tri_count());
    if (p.local_lay) {
        const quad_dyntopo::RegridStats& rg = st.regrid;
        if (rg.why) std::printf("[quad-dyntopo]   no local lay (%s): %s, %.1f ms\n", p.cuts ? "cuts instead" : "left as it is",
                                rg.note.c_str(), rg.ms);
        else std::printf("[quad-dyntopo]   local lay: %s; %zu verts laid (%zu on old ids, %zu left over), %.1f ms\n",
                         rg.note.c_str(), rg.made.size(), rg.reused.size(), rg.orphans.size(), rg.ms);
    } else if (p.regrid) {
        const quad_dyntopo::RegridStats& rg = st.regrid;
        if (rg.why) std::printf("[quad-dyntopo]   no regrid: %s (length %.3f, opening radius %.3f)\n", rg.why, rg.length, rg.opening_radius);
        else std::printf("[quad-dyntopo]   regrid: %d tube(s), %d rings, %d -> %d columns in %d bands, cap %dx%d, %d quads out, "
                         "%d in, %zu verts laid (%zu on old ids, %zu left over), %.1f ms\n",
                         rg.tubes, rg.rings, rg.columns, rg.tip_columns, rg.reductions, rg.cap_a, rg.cap_b, rg.faces_removed,
                         rg.faces_added, rg.made.size(), rg.reused.size(), rg.orphans.size(), rg.ms);
    }
    if (!changed)
        std::printf("[quad-dyntopo]   nothing stretched past x%.2f (pull %.1f ms, sync %.1f ms)\n", p.grow, r.ms_pull, st.ms_sync);
}

// The app's side of a re-lay that changed the mesh: levels, the undo entry (with the stroke under it), the GPU.
static void qdt_finish(App& a, QdtRun& r) {
    // Mirrored dyntopo lays each twin piece once and copies it across, which needs the halves' quads to line up.
    // A mesh remeshed without M (or drifted far) has few twins: each half is laid alone and the two drift apart
    // in topology and then in shape. Say so once per mesh per session; a mirror-remeshed mesh twins ~100%.
    {
        static std::vector<uint32_t> warned;
        const quad_dyntopo::RegridStats& rg = r.st.regrid;
        if (r.p.local_mirror && rg.mirror_points >= 100 && rg.mirror_twinned * 10 < rg.mirror_points * 7
            && std::find(warned.begin(), warned.end(), r.entity) == warned.end()) {
            warned.push_back(r.entity);
            std::snprintf(a.input.notification, sizeof(a.input.notification),
                          "Mirror: this mesh's halves don't line up, so dyntopo lays them differently. Remesh with M to even them.");
            a.input.notification_timer = 8.0f;
            std::printf("[quad-dyntopo]   mirror: only %d of %d points have a twin: asked for a mirror-remesh (once per mesh)\n",
                        rg.mirror_twinned, rg.mirror_points);
        }
    }
    if (!r.changed) return;
    auto& scene = a.scene;
    MeshEntity& ent = scene.active_entity();
    Mesh& m = ent.mesh;
    const quad_dyntopo::AppStats& st = r.st;
    const auto t1 = std::chrono::steady_clock::now();
    const int level = ent.multires.base_level;
    ent.multires = MultiresStack{};
    multires_stack_init_from_lock(ent.multires, m, level, false);
    UndoEntry e;
    e.kind          = UndoEntry::Kind::TOPO;
    e.topo          = r.patch;
    e.with_previous = true;      // one Ctrl+Z takes it and the stroke under it
    e.level         = level;
    scene.active_undo().push(std::move(e));
    scene.mark_edited();
    app_topology_changed(a);
    quad_dyntopo::cache_stamp(g_qdt, scene.active_mesh(), ent.id);
    std::printf("[quad-dyntopo]   pull %.1f ms, sync %.1f ms, square-up %.1f ms, refine %.2f ms, close %.1f ms, write %.1f ms, "
                "refresh %.1f ms, undo %zu KB\n",
                r.ms_pull, st.ms_sync, st.ms_square, st.refine.ms, st.close.ms, st.ms_write,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count(),
                r.patch->bytes() >> 10);
}

void app_quad_dyntopo_after_stroke(App& a) {
    auto& input = a.input;
    auto& scene = a.scene;
    if (g_tdt_on) { g_tdt_on = false; app_tri_dyntopo_after_stroke(a); return; }
    if (!g_qdt_ok) return;
    g_qdt_ok = false;
    UndoStack& undo = scene.active_undo();
    const UndoEntry* top = undo.peek_undo();
    if (!top || top->kind != UndoEntry::Kind::STROKE) return;      // a paint or mask stroke
    MeshEntity& ent = scene.active_entity();
    Mesh& m = ent.mesh;
    const auto t0 = std::chrono::steady_clock::now();
    // What the stroke touched: a GPU-resident stroke hands it over with its positions;
    // one that came down at pen-up left it in its own entry.
    std::vector<uint32_t> touched;
    scene.materialize_active_cpu(&touched);
    if (touched.empty()) touched = top->verts;
    const double ms_pull = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    quad_dyntopo::Params p;
    p.grow = input.quad_dyntopo_grow;
    p.turn_cost = 10.0f;
    p.regrid = input.quad_dyntopo_horns;
    p.local_lay = input.quad_dyntopo_relay;
    p.local_size = input.quad_dyntopo_size;
    p.local_mirror = input.mirror_x;
    if (const char* e = std::getenv("CHISEL_QDT_MARGIN")) p.local_margin = std::atoi(e);   // dev: rectangle margin
    if (const char* e = std::getenv("CHISEL_QDT_CHOP")) p.local_chop = std::atoi(e) != 0;   // dev: 0 = no chop at poles
    // Dev: force the re-lay on or off (CHISEL_REPLAY_SET=CHISEL_QDT_RELAY=1 replays a session with it on).
    if (const char* e = std::getenv("CHISEL_QDT_RELAY")) p.local_lay = std::atoi(e) != 0;
    if (const char* e = std::getenv("CHISEL_QDT_CUTS")) p.cuts = std::atoi(e) != 0;   // dev: the parked row cuts
    if (const char* e = std::getenv("CHISEL_QDT_SIZE")) p.local_size = float(std::atof(e));   // dev: laid quads' size vs the quads round them
    if (const char* e = std::getenv("CHISEL_QDT_BETTER")) p.local_better = float(std::atof(e));   // dev: keep lays that beat the stroke
    if (const char* e = std::getenv("CHISEL_QDT_SKIP_BAD")) p.local_skip_bad = float(std::atof(e));   // dev: 0 = always try the lay
    if (const char* e = std::getenv("CHISEL_QDT_BUDGET")) p.local_budget_ms = float(std::atof(e));   // dev: 0 = no pen-up time limit
    if (const char* e = std::getenv("CHISEL_QDT_BAD")) p.local_bad = float(std::atof(e));   // dev: 0 = keep every lay, however it came out
    if (const char* e = std::getenv("CHISEL_QDT_BAND")) p.local_band = std::atoi(e) != 0;   // dev: lay a band along the stroke
    if (const char* e = std::getenv("CHISEL_QDT_BAND_W")) p.local_band_w = float(std::atof(e));
    if (const char* e = std::getenv("CHISEL_QDT_SQUARE_UNLAID")) p.square_unlaid = std::atoi(e) != 0;   // dev: square up without a lay
    if (const char* e = std::getenv("CHISEL_QDT_REGRID_LEN")) p.regrid_length = float(std::atof(e));   // dev: tube cutoff
    if (const char* e = std::getenv("CHISEL_QDT_REGRID_GROW")) p.regrid_growth = float(std::atof(e));
    if (std::getenv("CHISEL_QDT_BOTH")) p.mode = quad_dyntopo::Split::Both;
    // Trace lay (dyntopo-v050-sketch.md): the remesher's own lay at pen-up. Its GPU stages run in the hidden
    // window's context Patch Layout uses (layout_gpu.h), borrowed here on the main thread for the pen-up and the
    // app's context made current again after. Native GL only for now; elsewhere the one-patch lay as before.
#if defined(CHISEL_LAYOUT_GPU_APP) || defined(CHISEL_LAYOUT_GPU_WEB)
    p.local_trace = input.quad_dyntopo_trace;
    p.local_guide = input.quad_dyntopo_guide;
    if (const char* e = std::getenv("CHISEL_QDT_TRACE")) p.local_trace = std::atoi(e) != 0;
    if (const char* e = std::getenv("CHISEL_QDT_TRACE_RELAX")) p.local_trace_relax = std::atoi(e);
#endif
    auto run = std::make_shared<QdtRun>();
    run->p = p; run->touched = std::move(touched); run->ms_pull = ms_pull; run->entity = ent.id;
    run->t_start = glfwGetTime();
#if !defined(__EMSCRIPTEN__)
    // Native: the lay runs on its own thread, so the window keeps drawing and answering the system while it works
    // (Windows greys out a window that hasn't read its messages for ~5 s; a big traced lay took 7 s there).
    // Strokes, undo, level switches and remeshes wait for it (input.qdt_busy), as on the web; a press meanwhile
    // starts its stroke once the lay is written back. The traced lay's GPU stages borrow the hidden context
    // Patch Layout uses (layout_gpu.h), on that thread: app_context() here, the main thread makes windows.
    // The 300 ms limit was there to bound the freeze; with none, the lay runs to the end, as on the web.
    run->v0 = m.vertex_count(); run->t0n = m.tri_count();
    if (!quad_dyntopo::after_stroke_begin(g_qdt, m, run->entity, run->touched, run->lay, run->st)) {
        qdt_report(*run, m);   // "nothing stretched" (or a stale cache): nothing to lay
        return;
    }
#ifdef CHISEL_LAYOUT_GPU_APP
    run->trace_gpu = p.local_trace && p.local_lay && layout_gpu::app_context();
#endif
    run->p.local_budget_ms = 0;
    run->threaded = true;
    g_qdt_job = run;
    input.qdt_busy = true;
    std::thread([run]() {
#ifdef CHISEL_LAYOUT_GPU_APP
        struct Hold { bool on = false; ~Hold() { if (on) layout_gpu::app_end(); } } hold;
        if (run->trace_gpu && layout_gpu::app_begin()) {
            hold.on = true;
            run->p.trace_counts = layout_gpu::solve_counts; run->p.trace_field = layout_gpu::solve_field;
            run->p.trace_loops = layout_gpu::trace_loops;   run->p.trace_relax = layout_gpu::relax;
        }
#endif
        quad_dyntopo::after_stroke_lay(g_qdt, run->p, run->lay, run->st);
#ifdef CHISEL_LAYOUT_GPU_APP
        if (hold.on) { layout_gpu::app_end(); hold.on = false; }   // before done: the context is free again
#endif
        run->done.store(true);
    }).detach();
    return;
#endif
#ifdef CHISEL_LAYOUT_GPU_WEB
    // The web: the traced lay's GPU readbacks land only once the browser gets its turn, so the pen-up runs on the
    // layout's fiber, a slice between frames (as the masked remesh), and is written back by app_quad_dyntopo_poll.
    // Strokes, undo, level switches and remeshes wait for it (input.qdt_busy). A Patch Layout already on the
    // fiber: this pen-up runs here, one patch as before.
    if (p.local_trace && p.local_lay) {
        // Only the row counts on the GPU: every GPU stage waits a round trip through the browser per readback
        // (600-1500 waits a pen-up, 0.3-2.8 s), and on a stroke-sized piece the field, loops and relax are quick
        // on the CPU (their fallbacks). Dev: CHISEL_QDT_WEB_GPU_ALL=1 puts them back on the GPU.
        run->p.trace_counts = layout_gpu::solve_counts;
        if (std::getenv("CHISEL_QDT_WEB_GPU_ALL")) {
            run->p.trace_field = layout_gpu::solve_field;
            run->p.trace_loops = layout_gpu::trace_loops; run->p.trace_relax = layout_gpu::relax;
        }
        run->p.local_budget_ms = 0;   // wall time runs on between slices; the pen-up no longer freezes the page
        Mesh* mp = &m;
        if (web_layout_run_job([run, mp]() { qdt_core(*run, *mp); run->done.store(true); })) {
            g_qdt_job = run;
            input.qdt_busy = true;
            return;
        }
        run->p = p;
        std::printf("[quad-dyntopo]   web: the layout's fiber is busy, one patch this stroke\n");
    }
#endif
    qdt_core(*run, m);
    qdt_finish(a, *run);
}

// Each frame: a pen-up the lay thread (native) or the fiber (web) finished is written back, if it's still the
// mesh it ran on.
void app_quad_dyntopo_poll(App& a) {
    if (!g_qdt_job || !recorder::job_done("quad_dyntopo", g_qdt_job->done)) return;
    std::shared_ptr<QdtRun> run = std::move(g_qdt_job);
    a.input.qdt_busy = false;
    MeshEntity& ent = a.scene.active_entity();
    if (ent.id != run->entity) {
        if (run->threaded) g_qdt.valid = false;   // the cache holds the lay, the mesh doesn't
        std::printf("[quad-dyntopo]   the active mesh changed while the lay ran, nothing kept\n");
        return;
    }
    if (run->threaded) {
        Mesh& m = ent.mesh;
        run->changed = quad_dyntopo::after_stroke_write(g_qdt, m, run->entity, run->touched, run->lay, *run->patch, run->st);
        qdt_report(*run, m);
        const double secs = glfwGetTime() - run->t_start;
        if (secs > 0.25) std::printf("[quad-dyntopo]   laid in the background: %.2f s from pen-up to written back\n", secs);
    }
    qdt_finish(a, *run);
}

// ---- Tri dyntopo ------------------------------------------------------------------------------------------------
// Pen-up on a triangle mesh: what the stroke stretched is remeshed in place (tri_dyntopo.cpp) and written as one
// TOPO undo entry riding on the stroke's, like quad dyntopo's. Fast enough to run right here on the main thread
// (a stroke's few thousand triangles: a few ms), on every platform.
static void app_tri_dyntopo_after_stroke(App& a) {
    auto& input = a.input;
    auto& scene = a.scene;
    UndoStack& undo = scene.active_undo();
    const UndoEntry* top = undo.peek_undo();
    if (!top || top->kind != UndoEntry::Kind::STROKE) return;      // a paint or mask stroke
    MeshEntity& ent = scene.active_entity();
    Mesh& m = ent.mesh;
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<uint32_t> touched;
    scene.materialize_active_cpu(&touched);
    if (touched.empty()) touched = top->verts;
    const double ms_pull = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (!g_tdt.valid || g_tdt.entity != ent.id || g_tdt.ref.size() < m.vertex_count()) return;
    if (m.vert_tri_offset.size() != size_t(m.vertex_count()) + 1) m.build_adjacency();

    tri_dyntopo::Params p;
    p.size = input.quad_dyntopo_size / 1.2f;   // the meter's 50% (x1.2 for quads) = x1: what stretched, at the mesh's own density
    if (const char* e = std::getenv("CHISEL_TDT_SIZE")) p.size = float(std::atof(e));
    if (const char* e = std::getenv("CHISEL_TDT_ROUNDS")) p.rounds = std::atoi(e);
    tri_dyntopo::MeshView mv;
    mv.x = m.pos_x.data(); mv.y = m.pos_y.data(); mv.z = m.pos_z.data(); mv.vc = m.vertex_count();
    mv.idx = m.indices.data(); mv.tc = m.tri_count();
    mv.vt_off = m.vert_tri_offset.data(); mv.vt_list = m.vert_tri_list.data();
    mv.mask = m.mask.size() == m.vertex_count() ? m.mask.data() : nullptr;
    tri_dyntopo::Result r;
    tri_dyntopo::Stats st;
    const bool changed = tri_dyntopo::remesh_region(mv, g_tdt.ref, touched, p, r, st);
    std::printf("[tri-dyntopo] stroke touched %zu verts: %d tris (%d rim verts) -> %d | %d splits, %d collapses (%d refused), "
                "%d flips | +%d -%d verts%s | %.1f ms (cut %.1f, remesh %.1f, snap %.1f), pull %.1f ms\n",
                touched.size(), st.region_tris, st.pinned, st.tris_out, st.splits, st.collapses, st.refused_collapse,
                st.flips, st.verts_added, st.verts_gone, st.capped ? " CAPPED" : "", st.ms, st.ms_cut, st.ms_remesh,
                st.ms_project, ms_pull);
    if (!changed) return;

    // ---- the TopoPatch: removed slots take the new triangles, more go on the end; slots left over are filled
    // from the end of the list, which then shrinks
    const auto t1 = std::chrono::steady_clock::now();
    const uint32_t vc0 = m.vertex_count(), tc0 = m.tri_count();
    if (m.quad_diag.size() != tc0) m.quad_diag.assign(tc0, 0xFF);   // no quads: the same as no list, sized for the patch
    const size_t nn = r.tris.size() / 3;
    std::vector<uint32_t> idx1;             // the new list's rows for the slots that change
    std::vector<uint8_t>  qd1;
    std::vector<uint32_t> slots;
    const std::vector<uint32_t>& freed = r.removed_slots;   // ascending
    uint32_t tc1 = tc0;
    {
        size_t k = 0;
        for (size_t i = 0; i < freed.size() && k < nn; ++i, ++k) {
            slots.push_back(freed[i]);
            idx1.insert(idx1.end(), {r.tris[3 * k], r.tris[3 * k + 1], r.tris[3 * k + 2]});
            qd1.push_back(0xFF);
        }
        if (k < nn) {   // more than went: on the end
            for (; k < nn; ++k) {
                slots.push_back(tc1++);
                idx1.insert(idx1.end(), {r.tris[3 * k], r.tris[3 * k + 1], r.tris[3 * k + 2]});
                qd1.push_back(0xFF);
            }
        } else if (nn < freed.size()) {   // fewer: the list shrinks, rows past its new end move into the holes below it
            const std::vector<uint32_t> holes(freed.begin() + nn, freed.end());   // ascending
            tc1 = tc0 - uint32_t(holes.size());
            std::vector<char> gone(tc0 - tc1, 0);
            for (uint32_t h : holes) if (h >= tc1) gone[h - tc1] = 1;
            uint32_t src = tc1;
            for (uint32_t dst : holes) {
                if (dst >= tc1) break;
                while (gone[src - tc1]) ++src;
                slots.push_back(dst);
                idx1.insert(idx1.end(), {m.indices[3 * size_t(src)], m.indices[3 * size_t(src) + 1], m.indices[3 * size_t(src) + 2]});
                qd1.push_back(m.quad_diag[src]);
                ++src;
            }
        }
    }
    auto patch = std::make_shared<quad_dyntopo::TopoPatch>();
    quad_dyntopo::TopoPatch& tp = *patch;
    tp.vc0 = vc0; tp.vc1 = vc0 + uint32_t(r.add_pos.size() / 3); tp.tc0 = tc0; tp.tc1 = tc1;
    {   // slots in ascending order, and every slot past the shorter count in it (topo_patch_apply's rule)
        std::vector<size_t> ord(slots.size());
        for (size_t i = 0; i < ord.size(); ++i) ord[i] = i;
        std::sort(ord.begin(), ord.end(), [&](size_t x, size_t y) { return slots[x] < slots[y]; });
        for (size_t i : ord) {
            const uint32_t sl = slots[i];
            tp.slots.push_back(sl);
            for (int k = 0; k < 3; ++k) {
                tp.idx0.push_back(sl < tc0 ? m.indices[3 * size_t(sl) + k] : 0);
                tp.idx1.push_back(sl < tc1 ? idx1[3 * i + k] : 0);
            }
            tp.qd0.push_back(sl < tc0 ? m.quad_diag[sl] : 0xFF);
            tp.qd1.push_back(sl < tc1 ? qd1[i] : 0xFF);
        }
        // rows cut off the end (tc1 < tc0) that no move touched: still in the patch, so undo puts them back
        if (tc1 < tc0) {
            std::vector<char> in(tc0 - tc1, 0);
            for (uint32_t sl : tp.slots) if (sl >= tc1 && sl < tc0) in[sl - tc1] = 1;
            for (uint32_t sl = tc1; sl < tc0; ++sl) if (!in[sl - tc1]) {
                tp.slots.push_back(sl);
                for (int k = 0; k < 3; ++k) { tp.idx0.push_back(m.indices[3 * size_t(sl) + k]); tp.idx1.push_back(0); }
                tp.qd0.push_back(m.quad_diag[sl]); tp.qd1.push_back(0xFF);
            }
        }
    }
    for (size_t i = 0; i < r.moved.size(); ++i) {
        const uint32_t v = r.moved[i];
        tp.moved.push_back(v);
        tp.moved0.insert(tp.moved0.end(), {m.pos_x[v], m.pos_y[v], m.pos_z[v]});
        tp.moved1.insert(tp.moved1.end(), {r.moved_pos[3 * i], r.moved_pos[3 * i + 1], r.moved_pos[3 * i + 2]});
    }
    const size_t na = r.add_pos.size() / 3;
    const bool has_c = m.color.size() == vc0, has_m = m.mask.size() == vc0, has_d = m.density.size() == vc0;
    tp.add_pos = r.add_pos;
    if (has_c) tp.add_color.resize(na);
    if (has_m) tp.add_mask.resize(na);
    if (has_d) tp.add_density.resize(na);
    for (size_t i = 0; i < na; ++i) {
        const uint32_t* c = &r.add_src[3 * i];
        const float* w = &r.add_bary[3 * i];
        if (has_c) {
            float ch[4] = {0, 0, 0, 0};
            for (int k = 0; k < 3; ++k)
                for (int j = 0; j < 4; ++j) ch[j] += w[k] * float((m.color[c[k]] >> (8 * j)) & 0xFF);
            uint32_t col = 0;
            for (int j = 0; j < 4; ++j) col |= uint32_t(std::min(255.0f, std::max(0.0f, ch[j] + 0.5f))) << (8 * j);
            tp.add_color[i] = col;
        }
        if (has_m) { float mk = 0; for (int k = 0; k < 3; ++k) mk += w[k] * m.mask[c[k]]; tp.add_mask[i] = mk; }
        if (has_d) { float dn = 0; for (int k = 0; k < 3; ++k) dn += w[k] * m.density[c[k]]; tp.add_density[i] = dn; }
    }
    const double ms_patch = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
    const auto t2 = std::chrono::steady_clock::now();
    quad_dyntopo::topo_patch_apply(m, tp, true);
    const int level = ent.multires.base_level;
    ent.multires = MultiresStack{};
    multires_stack_init_from_lock(ent.multires, m, level, false);
    UndoEntry e;
    e.kind          = UndoEntry::Kind::TOPO;
    e.topo          = patch;
    e.with_previous = true;      // one Ctrl+Z takes it and the stroke under it
    e.level         = level;
    undo.push(std::move(e));
    scene.mark_edited();
    app_topology_changed(a);
    // the new vertices' edge lengths before any stroke = their parents'; the cache follows the mesh it now is
    Mesh& m2 = scene.active_mesh();
    g_tdt.ref.resize(vc0);
    g_tdt.ref.insert(g_tdt.ref.end(), r.add_ref.begin(), r.add_ref.end());
    g_tdt.vc = m2.vertex_count(); g_tdt.tc = m2.tri_count(); g_tdt.topo = m2.topo_version;
    std::printf("[tri-dyntopo]   %u v / %u t -> %u v / %u t | patch %.1f ms, write + refresh %.1f ms, undo %zu KB\n",
                vc0, tc0, m2.vertex_count(), m2.tri_count(), ms_patch,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t2).count(), tp.bytes() >> 10);
}
