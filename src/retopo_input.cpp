// Retopo mode's (key 0) share of the main loop: what the pen, clicks and panel
// requests do to the retopo state each frame, the F framing, the ring, and the
// overlay + dock. retopo.cpp is the geometry; this is the wiring, kept out of main.cpp.
#include "scene.h"          // first: pulls in glad, which must precede any GL header
#include "retopo.h"
#include "uv_unwrap.h"
#include "input.h"
#include "renderer.h"
#include "tablet.h"
#include "ui_overlay.h"
#include "ui_skin.h"
#if defined(__EMSCRIPTEN__)
#include "web_bridge.h"
#endif
#include <GLFW/glfw3.h>
#include <algorithm>
#include <cctype>
#include <map>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

// F in retopo: frame the piece being worked on, whole, from the current angle:
// the connected faces nearest the last press (a mirror twin is a piece of its
// own, so only this side), or an unbuilt stroke if one of those is nearer.
// A piece bigger than a few quads round the press (a cage over the whole
// model) frames just that neighbourhood, centred on the press: framing it
// whole is framing the sculpt. No press yet: the newest stroke as drawn.
bool retopo_focus(const RetopoState& retopo, Camera& camera, float mesh_radius) {
    if (retopo.strokes.empty()) return false;
    const RetopoMesh& rm = retopo.result;
    const RetopoStroke* stroke = nullptr;
    uint32_t vert = ~0u;
    if (retopo.work_valid) {
        float best = 1e30f;
        if (retopo.built)
            for (size_t i = 0; i < rm.v.size(); i++) {
                const float d = (rm.v[i] - retopo.work_pos).length();
                if (d < best) { best = d; vert = (uint32_t)i; }
            }
        for (const RetopoStroke& s : retopo.strokes) {
            if (s.frozen) continue;
            bool has_faces = false;
            for (uint32_t o : rm.face_owner) if (o == s.id) { has_faces = true; break; }
            if (has_faces && retopo.built) continue;   // its faces stand for it
            for (const Vec3& p : s.pts) {
                const float d = (p - retopo.work_pos).length();
                if (d < best) { best = d; stroke = &s; vert = ~0u; }
            }
        }
    } else {
        for (const RetopoStroke& s : retopo.strokes)
            if (!stroke || s.id > stroke->id) stroke = &s;
    }
    Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
    auto grow = [&](Vec3 p) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    };
    if (vert != ~0u) {
        // The piece: vertices joined through faces (union-find over corners).
        std::vector<uint32_t> up(rm.v.size());
        for (uint32_t i = 0; i < up.size(); i++) up[i] = i;
        auto root = [&](uint32_t x) {
            while (up[x] != x) x = up[x] = up[up[x]];
            return x;
        };
        for (uint32_t f = 0; f < rm.face_count(); f++) {
            const uint32_t* q = rm.face(f);
            for (uint32_t i = 1; i < rm.face_size(f); i++) up[root(q[i])] = root(q[0]);
        }
        const uint32_t r0 = root(vert);
        for (uint32_t i = 0; i < up.size(); i++) if (root(i) == r0) grow(rm.v[i]);
    } else if (stroke) {
        for (const Vec3& p : stroke->pts) grow(p);
    }
    if (lo.x <= hi.x) {
        float r = std::max(0.5f * (hi - lo).length(), mesh_radius * 0.02f);
        Vec3 c = (lo + hi) * 0.5f;
        if (vert != ~0u) {
            float edge = 0.0f;
            for (size_t e = 0; e + 1 < rm.edges.size(); e += 2)
                edge += (rm.v[rm.edges[e]] - rm.v[rm.edges[e + 1]]).length();
            edge /= (float)std::max<size_t>(1, rm.edges.size() / 2);
            const float near_r = std::max(6.0f * edge, mesh_radius * 0.02f);
            if (r > near_r) { r = near_r; c = retopo.work_pos; }
        }
        camera.set_target(c);
        camera.distance = r * 2.5f;
        std::printf("[retopo] focus: %s, radius %.3f\n", vert != ~0u ? "built piece" : "stroke", r);
        return true;
    }
    return false;
}

// Stroke capture, its own undo, Build.
// Strokes are sampled off the pen-down plane cache like a brush anchor, so
// capture never reads the GPU back. Retopo never edits the sculpt, so the
// cache stays good for the whole stroke.
void retopo_frame(RetopoState& retopo, InputState& input, Scene& scene, Mesh& mesh,
                  Renderer& renderer, const Camera& camera, const Tablet& tablet,
                  int win_w, int win_h, bool screen_buffers_dirty, bool imgui_wants_mouse) {
    // UV mode (key 9) is RETOPO without the tools: nothing here acts on the pen there.
    const bool retopo_on = input.retopo_tools_on();
    // The sculpt under screen point (mx, my), off the pen-down plane cache: the point,
    // its normal, and world units per pixel at that depth. False off the model.
    auto retopo_surface_at = [&](float mx, float my, Vec3& p, Vec3& n, float& world_per_px) {
        float d = 0.0f;
        if (!renderer.sample_depth_bilinear(mx, my, &d, 0.0f) || d >= 500.0f) return false;
        Vec3 cam_pos = camera.get_position();
        Vec3 fwd = (camera.target - cam_pos).normalized();
        Vec3 right = fwd.cross(Vec3(0, 1, 0)).normalized();
        Vec3 up = right.cross(fwd).normalized();
        const float half_h = camera.half_height_at(d);
        const float half_w = half_h * ((float)win_w / (float)win_h);
        const float ndc_x = 2.0f * mx / (float)win_w - 1.0f;
        const float ndc_y = 1.0f - 2.0f * my / (float)win_h;
        p = cam_pos + fwd * d + right * (ndc_x * half_w) + up * (ndc_y * half_h);
        float nt[3];
        n = renderer.sample_normal((int)mx, (int)my, nt)
          ? Vec3(nt[0], nt[1], nt[2]).normalized() : fwd * -1.0f;
        world_per_px = 2.0f * half_h / (float)win_h;
        return true;
    };
    // Smooth (Shift / double Shift) works on the built quads, not the strokes.
    // Decided at the press: letting go of Shift mid-drag doesn't start a stroke.
    static bool retopo_smoothing = false;
    static bool retopo_grabbing = false;
    static bool retopo_erasing = false;
    static bool retopo_erasing_faces = false;   // Ctrl was held at the press
    static bool retopo_masking = false;
    static bool retopo_mask_smooth = false;     // Shift was held at the press: soften the edge
    static bool retopo_pointing = false;        // Points: this press has placed (or dropped) its point
    retopo.refresh_hidden();   // and locked: the selection may have changed since last frame
    // A press on an island outside the selection selects it and works on it, whatever the tool. Ctrl adds
    // it at the click instead. Not while something is half made (a line, an open grid or wand, Points
    // picks, the contour counts), which a press finishes.
    {
        static bool was_down = false;
        const bool down = retopo_on && input.drag_mode == InputState::DragMode::RETOPO;
        if (down && !was_down && !retopo.drawing && !retopo.extruding && !retopo.cutting && !retopo.grid_open
            && !retopo.wand_open && retopo.points.empty() && !input.retopo_contour_panel) {
            const uint32_t id = retopo_pick(retopo, camera, win_w, win_h, (float)input.mouse_x,
                                            (float)input.mouse_y, input.mirror_x);
            const RetopoStroke* s = id ? retopo.find(id) : nullptr;
            if (s && !s->selected) {
                if (!input.ctrl_held || input.retopo_tool == InputState::RetopoTool::ERASE)
                    retopo.click_select(id, false);
            }
        }
        was_down = down;
    }
    const bool retopo_press = retopo_on && input.drag_mode == InputState::DragMode::RETOPO;
    // No undo or redo under a held button (UV mode's seam strokes too): a drag keeps the
    // numbers of the vertices it holds, and in the mesh an undo brings back those are other
    // vertices. A Grab threw them across the model.
    if (input.interaction_mode == InputState::InteractionMode::RETOPO
        && input.drag_mode == InputState::DragMode::RETOPO)
        input.undo_requested = input.redo_requested = false;
    // Mouths (a capped tube's open end) are holes too, but telling one takes the sculpt:
    // marked once an edit settles, so the wash shows on them. Every rebuild unmarks them.
    {
        static uint64_t mouth_key = ~0ull;
        const RetopoMesh& rm = retopo.result;
        const uint64_t key = ((uint64_t)retopo.rev << 40) ^ ((uint64_t)rm.face_count() << 20) ^ rm.v.size();
        if (retopo_on && !retopo_press && retopo.built && key != mouth_key) {
            scene.materialize_active_cpu();
            retopo_mark_mouths(retopo, mesh);
            mouth_key = key;
        }
    }
    // Shift+Ctrl in Draw: a path-pick click (below), never a stroke. Decided at the press.
    static bool retopo_path_press = false;
    // Where the pen went down. A stroke can start a few frames later (plane cache
    // still dirty) with the pen already moving; what it starts on is judged here.
    static float retopo_press_x = 0.0f, retopo_press_y = 0.0f;
    // The press landed on a lit vertex or edge: the line's first point goes there.
    static bool retopo_snap_first = false;
    static Vec3 retopo_snap_p, retopo_snap_n;
    {
        static bool was_press = false;
        if (retopo_press && !was_press) {
            retopo_path_press = input.shift_held && input.ctrl_held
                             && input.retopo_tool == InputState::RetopoTool::DRAW;
            retopo_press_x = (float)input.mouse_x;
            retopo_press_y = (float)input.mouse_y;
        }
        Vec3 p, n;
        float wpp;
        if (retopo_press && !was_press && !screen_buffers_dirty
            && retopo_surface_at((float)input.mouse_x, (float)input.mouse_y, p, n, wpp)) {
            retopo.work_pos = p;
            retopo.work_valid = true;
        }
        was_press = retopo_press;
    }
    // Points: picks made toward a quad last only while nothing else changes the retopo
    // (a renumber would leave their vertex ids pointing anywhere) and the tool stays out.
    if (!retopo.points.empty()
        && (!retopo_on || input.retopo_tool != InputState::RetopoTool::POINTS || retopo.rev != retopo.points_rev))
        retopo.points.clear();
    // Wand lasso let go: clean up what it holds. A few pixels is a click (the menu).
    if (!retopo_press && !retopo.lasso.empty()) {
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        for (size_t i = 0; i + 1 < retopo.lasso.size(); i += 2) {
            x0 = std::min(x0, retopo.lasso[i]); x1 = std::max(x1, retopo.lasso[i]);
            y0 = std::min(y0, retopo.lasso[i + 1]); y1 = std::max(y1, retopo.lasso[i + 1]);
        }
        const std::vector<float>& L = retopo.lasso;
        auto inside = [&](float x, float y) {
            bool in = false;
            for (size_t i = 0, j = L.size() - 2; i + 1 < L.size(); j = i, i += 2)
                if ((L[i + 1] > y) != (L[j + 1] > y)
                    && x < L[j] + (L[i] - L[j]) * (y - L[j + 1]) / (L[i + 1] - L[j + 1])) in = !in;
            return in;
        };
        // A lasso round bare sculpt (no built vertex facing out of it) fills it with a
        // grid, and with something copied marks where the paste goes too (a paste there
        // takes the grid's place); anything else is a cleanup, as ever.
        bool bare = retopo_on;
        if (bare && retopo.built) {
            const RetopoMesh& rm = retopo.result;
            const Vec3 to_eye = camera.get_view_direction() * -1.0f;
            for (size_t i = 0; i < rm.v.size() && bare; i++) {
                float sx, sy;
                const Vec3 te = camera.perspective ? camera.get_position() - rm.v[i] : to_eye;
                if (rm.n[i].dot(te) > 0.0f && camera.world_to_screen(rm.v[i], win_w, win_h, sx, sy)
                    && sx >= x0 && sx <= x1 && sy >= y0 && sy <= y1 && inside(sx, sy))
                    bare = false;
            }
        }
        if (retopo_on && L.size() >= 6 && std::max(x1 - x0, y1 - y0) > 8.0f && bare) {
            if (retopo.wand_open) retopo_wand_close(retopo, retopo.wand_keep_shown ? retopo.wand_shown : -1);
            scene.materialize_active_cpu();   // the grid snaps onto mesh.pos
            // The outline on the sculpt, off the plane cache: the lasso's points that land
            // on the model. Its first count of sides: one per ~kGridPx of lasso on screen.
            constexpr float kGridPx = 28.0f;
            // Only the sculpt piece most of the lasso lands on counts: a mirrored insert is
            // two pieces in one mesh, and a lasso slipping off one onto its twin peeking out
            // behind made one outline across both, mirrored through the middle (2026-10-29).
            // Pieces by union-find over the triangles; user-paced, once per lasso.
            std::vector<uint32_t> piece(mesh.vertex_count());
            for (uint32_t i = 0; i < (uint32_t)piece.size(); i++) piece[i] = i;
            auto root = [&](uint32_t x) { while (piece[x] != x) x = piece[x] = piece[piece[x]]; return x; };
            for (uint32_t t = 0; t < mesh.tri_count(); t++) {
                const uint32_t a = root(mesh.indices[t * 3]);
                piece[root(mesh.indices[t * 3 + 1])] = a;
                piece[root(mesh.indices[t * 3 + 2])] = root(a);
            }
            std::vector<uint32_t> hit_piece(L.size() / 2, ~0u);
            std::map<uint32_t, size_t> per_piece;
            for (size_t i = 0; i + 1 < L.size(); i += 2) {
                uint32_t tid;
                if (renderer.sample_triid((int)L[i], (int)L[i + 1], &tid) && tid < mesh.tri_count())
                    per_piece[hit_piece[i / 2] = root(mesh.indices[tid * 3])]++;
            }
            uint32_t main_piece = ~0u;
            size_t main_hits = 0;
            for (const auto& [pc, hits] : per_piece)
                if (hits > main_hits) { main_hits = hits; main_piece = pc; }
            std::vector<Vec3> gp, gn;
            size_t missed = 0;
            float perim_px = 0.0f;
            for (size_t i = 0; i + 1 < L.size(); i += 2) {
                Vec3 p, n;
                float wpp;
                if (!screen_buffers_dirty && hit_piece[i / 2] == main_piece
                    && retopo_surface_at(L[i], L[i + 1], p, n, wpp)) {
                    gp.push_back(p);
                    gn.push_back(n);
                } else {
                    missed++;
                }
                const size_t j = (i + 2) % L.size();
                perim_px += std::hypot(L[j] - L[i], L[j + 1] - L[i + 1]);
            }
            const char* grid_why = nullptr;
            if (gp.size() < 6 || missed * 8 > L.size()) {   // over a quarter of it off the model
                grid_why = "Keep the lasso on the model to fill it with a grid";
            } else {
                const int sides = 2 * std::clamp((int)std::lround(perim_px / (2.0f * kGridPx)), 4, 128);
                grid_why = retopo_grid(retopo, mesh, gp, gn, sides, input.mirror_x);
            }
            if (grid_why) {
                std::snprintf(input.notification, sizeof(input.notification), "%s", grid_why);
            } else {
                std::snprintf(input.notification, sizeof(input.notification),
                              "Grid: %u quads - scroll for more or fewer, click on to keep",
                              retopo.result.face_count() - retopo.grid_base.result.face_count());
            }
            input.notification_timer = 3.0f;
        }
        if (retopo_on && L.size() >= 6 && std::max(x1 - x0, y1 - y0) > 8.0f && bare && retopo.has_clip()) {
            // The sculpt inside it, seen and facing: triangle centres and their
            // area-weighted normals, measured the way the copy was.
            std::vector<Vec3> P, N;
            const Vec3 eye = camera.get_position(), fwd = camera.get_view_direction();
            for (uint32_t t = 0; t < mesh.tri_count(); t++) {
                const Vec3 a = mesh.get_pos(mesh.indices[t * 3]), b = mesh.get_pos(mesh.indices[t * 3 + 1]),
                           c = mesh.get_pos(mesh.indices[t * 3 + 2]);
                const Vec3 n = (b - a).cross(c - a), mid = (a + b + c) * (1.0f / 3.0f);
                if (n.dot(camera.perspective ? eye - mid : fwd * -1.0f) <= 0.0f) continue;
                float sx, sy;
                if (!camera.world_to_screen(mid, win_w, win_h, sx, sy)
                    || sx < x0 || sx > x1 || sy < y0 || sy > y1 || !inside(sx, sy)) continue;
                // Hidden behind other sculpt (the head under a horn seen from above):
                // deeper than the depth at its pixel by more than a few pixels' worth.
                float d = 0.0f;
                if (!screen_buffers_dirty && renderer.sample_depth_bilinear(sx, sy, &d, 0.0f) && d < 500.0f) {
                    const float wpp = 2.0f * camera.half_height_at(d) / (float)win_h;
                    if (camera.view_depth(mid) - d > 8.0f * wpp) continue;
                }
                P.push_back(mid);
                N.push_back(n);
            }
            if (retopo_measure(P, N, retopo.paste_c, retopo.paste_a, retopo.paste_size)) {
                retopo.paste_ready = true;
                retopo.paste_lasso = L;
                retopo.paste_eye = eye;
                std::printf("[retopo] paste target: %zu tris, axis (%.2f,%.2f,%.2f), size %.3f\n", P.size(),
                            retopo.paste_a.x, retopo.paste_a.y, retopo.paste_a.z, retopo.paste_size);
                if (retopo.grid_open)
                    std::snprintf(input.notification, sizeof(input.notification),
                                  "Grid: scroll for more or fewer - right-click: Paste %s instead",
                                  retopo.clip.name.c_str());
                else
                    std::snprintf(input.notification, sizeof(input.notification),
                                  "Right-click: Paste %s here", retopo.clip.name.c_str());
            } else if (!retopo.grid_open) {
                std::snprintf(input.notification, sizeof(input.notification), "No sculpt in that lasso to paste on");
            }
            input.notification_timer = 3.0f;
        } else if (retopo_on && L.size() >= 6 && std::max(x1 - x0, y1 - y0) > 8.0f && !bare) {
            if (retopo.wand_open) retopo_wand_close(retopo, retopo.wand_keep_shown ? retopo.wand_shown : -1);
            std::snprintf(input.notification, sizeof(input.notification), "%s",
                          retopo_lasso_cleanup(retopo, camera, win_w, win_h, retopo.lasso, input.mirror_x));
            input.notification_timer = 2.5f;
        }
        retopo.lasso.clear();
    }
    // Contour line let go: its points on the sculpt (off the plane cache) and the
    // triangle under each, which the rings are sliced from. A few pixels is a click.
    if (!retopo_press && !retopo.contour.empty()) {
        const std::vector<float>& L = retopo.contour;
        float px_len = 0.0f;
        for (size_t i = 2; i + 1 < L.size(); i += 2) px_len += std::hypot(L[i] - L[i - 2], L[i + 1] - L[i - 1]);
        if (retopo_on && px_len > 8.0f && !screen_buffers_dirty) {
            if (retopo.wand_open) retopo_wand_close(retopo, retopo.wand_keep_shown ? retopo.wand_shown : -1);
            scene.materialize_active_cpu();   // the rings are sliced off mesh.pos
            // A quad about kGridPx wide on screen where the line is: the lasso grid's size.
            constexpr float kGridPx = 28.0f;
            std::vector<Vec3> cp;
            std::vector<uint32_t> ct;
            std::vector<float> cw;
            for (size_t i = 0; i + 1 < L.size(); i += 2) {
                Vec3 p, n;
                float wpp;
                uint32_t tid;
                if (renderer.sample_triid((int)L[i], (int)L[i + 1], &tid) && tid < mesh.tri_count()
                    && retopo_surface_at(L[i], L[i + 1], p, n, wpp)) {
                    cp.push_back(p);
                    ct.push_back(tid);
                    cw.push_back(wpp);
                }
            }
            const char* why = cp.size() < 2 ? "Draw the line along the limb, on the model"
                            : retopo_contour(retopo, mesh, cp, ct, kGridPx * cw[cw.size() / 2], input.mirror_x);
            if (why) {
                std::snprintf(input.notification, sizeof(input.notification), "%s", why);
                input.notification_timer = 3.0f;
            } else {
                input.retopo_contour_panel = true;   // its counts float by the pointer
            }
        }
        retopo.contour.clear();
    }
    // A line's pen-up that opened a wand menu (spine, notch, edge to vertex): the
    // menu goes up, or the toast says why not; the line is done either way.
    auto line_menu = [&](const char* why) {
        if (why) {
            std::snprintf(input.notification, sizeof(input.notification), "%s", why);
            input.notification_timer = 2.5f;
        } else {
            input.retopo_wand_request = true;
        }
        retopo.end_line();
    };
    // Pen-up of a line off a picked loop, on another island: a bridge to it, not an extrude.
    // It starts on the loop, whichever side of it the press fell.
    uint32_t line_to = 0;   // the island a line was let go on, or beside (its lit vertex or edge)
    if (!retopo_press && retopo.drawing && retopo.live.pts.size() >= 3
        && (retopo.extruding || retopo.bridge_from)) {
        const float ex = (float)input.mouse_x, ey = (float)input.mouse_y;
        line_to = retopo_pick(retopo, camera, win_w, win_h, ex, ey, input.mirror_x);
        Vec3 lp, ln;
        const uint32_t from = retopo.extruding
                            ? retopo_loop_point(retopo, camera, win_w, win_h, retopo_press_x, retopo_press_y, lp, ln)
                            : retopo.bridge_from;
        if (!line_to) {
            retopo_draw_snap(retopo, camera, win_w, win_h, ex, ey, true);
            const uint32_t v = retopo.draw_v != ~0u ? retopo.draw_v : retopo.draw_ea;
            if (v != ~0u && retopo.result.v_owner[v] != from) line_to = retopo.result.v_owner[v];
        }
        if (retopo.extruding && from && line_to && line_to != from) {
            retopo.extruding = false;
            retopo.bridge_from = from;
            retopo.live.pts[0] = lp;
            retopo.live.nrm[0] = ln;
            std::printf("[retopo] off the picked loop onto another island: a bridge\n");
        }
    }
    // Pen-up of a line (bridge, spine) on a lit vertex or edge: it ends exactly
    // there. The last sample, if it's that close anyway, moves onto it.
    if (!retopo_press && retopo.drawing && !retopo.extruding
        && (retopo.bridge_from || retopo.spine_from != ~0u) && !retopo.live.pts.empty()) {
        retopo_draw_snap(retopo, camera, win_w, win_h, (float)input.mouse_x, (float)input.mouse_y, true);
        Vec3 sp, sn;
        if (retopo_draw_snap_point(retopo, sp, sn)) {
            float lx, ly, qx, qy;
            const bool close = retopo.live.pts.size() >= 2
                && camera.world_to_screen(retopo.live.pts.back(), win_w, win_h, lx, ly)
                && camera.world_to_screen(sp, win_w, win_h, qx, qy)
                && std::hypot(lx - qx, ly - qy) < 4.0f;
            if (close) {
                retopo.live.pts.back() = sp;
                retopo.live.nrm.back() = sn;
            } else {
                retopo.live.pts.push_back(sp);
                retopo.live.nrm.push_back(sn);
                retopo.live.half_w.push_back(retopo.live.half_w.back());
            }
        }
    }
    if (retopo_press && !retopo.drawing
        && (retopo_masking || (input.retopo_tool == InputState::RetopoTool::MASK && !retopo_smoothing))) {
        // Mask: the sculpt Mask brush's own strength and hardness, Ctrl unmasks,
        // Shift (at the press) blends the mask toward its neighbours instead.
        if (!retopo_masking) {
            if (!retopo.built) {
                std::snprintf(input.notification, sizeof(input.notification),
                              "Nothing to mask: Build first (Space)");
                input.notification_timer = 2.0f;
                input.drag_mode = InputState::DragMode::NONE;
            } else {
                retopo.begin_edit();
                retopo_masking = true;
                retopo_mask_smooth = input.is_smooth_active();
            }
        }
        if (retopo_masking) {
            const BrushSettings& mb = input.per_brush[(int)BrushType::MASK];
            if (retopo_mask_smooth)
                retopo_mask_smooth_dab(retopo, camera, win_w, win_h, (float)input.mouse_x, (float)input.mouse_y,
                                       input.brush_size, 0.5f, mb.hardness, input.mirror_x);
            else
                retopo_mask_dab(retopo, camera, win_w, win_h, (float)input.mouse_x, (float)input.mouse_y,
                                input.brush_size, mb.strength, mb.hardness, input.is_subtract_active(),
                                input.mirror_x);
        }
    } else if (retopo_press && !retopo.drawing
        && (retopo_smoothing || input.is_smooth_active())) {
        if (!retopo_smoothing) {
            if (!retopo.built) {
                std::snprintf(input.notification, sizeof(input.notification),
                              "Nothing to smooth: Build first (Space)");
                input.notification_timer = 2.0f;
                input.drag_mode = InputState::DragMode::NONE;
            } else {
                scene.materialize_active_cpu();   // the snap re-reads mesh.pos
                retopo.begin_edit();
                retopo_edit_begin(retopo, mesh);
                retopo_smoothing = true;
            }
        }
        if (retopo_smoothing
            && (!retopo.only_ids.empty()
                || retopo_hold_piece(retopo, camera, win_w, win_h, (float)input.mouse_x, (float)input.mouse_y,
                                     input.brush_size, input.mirror_x)))
            retopo_smooth_dab(retopo, camera, win_w, win_h, (float)input.mouse_x,
                              // Fixed for now: Size is the only knob (user).
                              (float)input.mouse_y, input.brush_size,
                              0.5f, input.mirror_x);
    } else if (retopo_press && !retopo.drawing
               && (retopo_grabbing || input.retopo_tool == InputState::RetopoTool::GRAB)) {
        // Grab: the press takes what's under the ring, the drag carries it.
        static float grab_x = 0.0f, grab_y = 0.0f;
        if (!retopo_grabbing) {
            if (!retopo.built) {
                std::snprintf(input.notification, sizeof(input.notification),
                              "Nothing to grab: Build first (Space)");
                input.notification_timer = 2.0f;
                input.drag_mode = InputState::DragMode::NONE;
            } else {
                scene.materialize_active_cpu();
                retopo.begin_edit();
                retopo_edit_begin(retopo, mesh);
                grab_x = (float)input.mouse_x;
                grab_y = (float)input.mouse_y;
                retopo_hold_piece(retopo, camera, win_w, win_h, grab_x, grab_y, input.brush_size, input.mirror_x);
                retopo_grab_begin(retopo, camera, win_w, win_h, grab_x, grab_y,
                                  input.brush_size, input.mirror_x);
                retopo_grabbing = true;
            }
        }
        if (retopo_grabbing)
            retopo_grab_drag(retopo, camera, win_w, win_h,
                             (float)input.mouse_x - grab_x, (float)input.mouse_y - grab_y,
                             // the sculpt under a screen spot, off the pen-down plane cache (none while stale)
                             [&](float x, float y, Vec3& p, Vec3& n) {
                                 float wpp;
                                 return !screen_buffers_dirty && retopo_surface_at(x, y, p, n, wpp);
                             });
    } else if (retopo_press && !retopo.drawing
               && (retopo_erasing || input.retopo_tool == InputState::RetopoTool::ERASE)) {
        // Erase: a dab at the press and each time the pointer moves on. Holding
        // still takes nothing more, so it only eats where it's led.
        static float er_x = 0.0f, er_y = 0.0f;
        const float mx = (float)input.mouse_x, my = (float)input.mouse_y;
        if (!retopo_erasing) {
            if (!retopo.built) {
                std::snprintf(input.notification, sizeof(input.notification),
                              "Nothing to erase: Build first (Space)");
                input.notification_timer = 2.0f;
                input.drag_mode = InputState::DragMode::NONE;
            } else {
                retopo.begin_edit();
                retopo_erasing = true;
                retopo_erasing_faces = input.ctrl_held;
                er_x = mx - 1e3f;   // the press always dabs
            }
        }
        if (retopo_erasing && std::hypot(mx - er_x, my - er_y) >= 2.0f) {
            if (retopo_erasing_faces)
                retopo_erase_face_dab(retopo, camera, win_w, win_h, mx, my, input.brush_size, input.mirror_x);
            else
                retopo_erase_dab(retopo, camera, win_w, win_h, mx, my, input.brush_size, input.mirror_x);
            er_x = mx;
            er_y = my;
        }
    } else if (retopo_press && !retopo.drawing && !screen_buffers_dirty
               && (retopo.cutting || input.retopo_tool == InputState::RetopoTool::CUT)) {
        // Cut: a bare line on the surface, sampled like a stroke, no band.
        const float mx = (float)input.mouse_x, my = (float)input.mouse_y;
        if (!retopo.cutting && !retopo.built) {
            std::snprintf(input.notification, sizeof(input.notification),
                          "Nothing to cut: Build first (Space)");
            input.notification_timer = 2.0f;
            input.drag_mode = InputState::DragMode::NONE;
        } else if (!retopo.cutting) {
            retopo.cutting = true;
            retopo.cut_from_v = retopo.snap_v;
            retopo.cut_pts.clear();
            retopo.cut_nrm.clear();
            retopo.last_sx = mx - 1e3f;   // the press point always lands
        }
        Vec3 p, n;
        float world_per_px;
        if (retopo.cutting && std::hypot(mx - retopo.last_sx, my - retopo.last_sy) >= 3.0f
            && retopo_surface_at(mx, my, p, n, world_per_px)) {
            retopo.cut_pts.push_back(p);
            retopo.cut_nrm.push_back(n);
            retopo.last_sx = mx;
            retopo.last_sy = my;
        }
    } else if (retopo_press && !retopo.drawing
               && input.retopo_tool == InputState::RetopoTool::WAND) {
        // A wand click opens a hole's menu (on release, below); a drag draws a
        // lasso whose inside gets cleaned up when it's let go.
        const float mx = (float)input.mouse_x, my = (float)input.mouse_y;
        const size_t k = retopo.lasso.size();
        if (k == 0) {
            retopo.lasso = {retopo_press_x, retopo_press_y};
        } else if (std::hypot(mx - retopo.lasso[k - 2], my - retopo.lasso[k - 1]) >= 3.0f) {
            retopo.lasso.push_back(mx);
            retopo.lasso.push_back(my);
        }
    } else if (retopo_press && !retopo.drawing
               && input.retopo_tool == InputState::RetopoTool::CONTOUR) {
        // Contours: a line along a limb, on screen as dragged; the tube goes on at release.
        const float mx = (float)input.mouse_x, my = (float)input.mouse_y;
        const size_t k = retopo.contour.size();
        if (k == 0) {
            retopo.contour = {retopo_press_x, retopo_press_y};
        } else if (std::hypot(mx - retopo.contour[k - 2], my - retopo.contour[k - 1]) >= 3.0f) {
            retopo.contour.push_back(mx);
            retopo.contour.push_back(my);
        }
    } else if (retopo_press && !retopo.drawing
               && input.retopo_tool == InputState::RetopoTool::POINTS) {
        // Points: each click puts one down where it pressed (a built vertex there is
        // taken instead), a click on one already down takes it back; the fourth makes
        // the quad. One point per press, judged once the plane cache is fresh.
        if (!retopo_pointing && !screen_buffers_dirty) {
            retopo_pointing = true;
            const float px = retopo_press_x, py = retopo_press_y;
            int hit = -1;
            for (size_t i = 0; i < retopo.points.size() && hit < 0; i++) {
                const RetopoState::PointPick& k = retopo.points[i];
                const Vec3 at = k.v != ~0u ? retopo.result.v[k.v] : k.p;
                float sx, sy;
                if (camera.world_to_screen(at, win_w, win_h, sx, sy) && std::hypot(sx - px, sy - py) < 8.0f)
                    hit = (int)i;
            }
            RetopoState::PointPick pk;
            const uint32_t sv = retopo_snap_vertex(retopo, camera, win_w, win_h, px, py, 0.0f, ~0u);
            Vec3 p, n;
            float wpp;
            bool ok = true;
            // Three down and the first clicked again: close them as a triangle (the
            // way a loop closes) instead of taking that point back.
            const bool close_tri = hit == 0 && retopo.points.size() == 3;
            if (close_tri) {
                const char* why = retopo_point_quad(retopo, input.mirror_x);
                if (why) {
                    std::snprintf(input.notification, sizeof(input.notification), "%s", why);
                    input.notification_timer = 2.5f;
                } else {
                    retopo.points.clear();
                }
                retopo.points_rev = retopo.rev;
            } else if (hit >= 0) {
                retopo.points.erase(retopo.points.begin() + hit);
            } else if (sv != ~0u) {
                pk.v = sv;
            } else if (retopo_surface_at(px, py, p, n, wpp)) {
                // Mirror on and a few pixels off the middle: onto it, so the twin quad
                // shares the corner instead of leaving a sliver between the halves.
                if (input.mirror_x && std::fabs(p.x) < 6.0f * wpp) {
                    p.x = 0.0f;
                    n.x = 0.0f;
                    n = n.length() > 1e-6f ? n.normalized() : Vec3(0, 0, 1);
                }
                pk.p = p;
                pk.n = n;
            } else {
                ok = false;
            }
            if (hit < 0 && ok) {
                if (retopo.wand_open) retopo_wand_close(retopo, retopo.wand_keep_shown ? retopo.wand_shown : -1);
                retopo.points.push_back(pk);
                retopo.points_rev = retopo.rev;
            }
            if (retopo.points.size() == 4) {
                const char* why = retopo_point_quad(retopo, input.mirror_x);
                if (why) {
                    retopo.points.pop_back();   // the fourth goes: click it somewhere else
                    std::snprintf(input.notification, sizeof(input.notification), "%s", why);
                    input.notification_timer = 2.5f;
                } else {
                    retopo.points.clear();
                }
                retopo.points_rev = retopo.rev;
            }
        }
    } else if (retopo_press && !screen_buffers_dirty && !retopo_path_press) {
        const float mx = (float)input.mouse_x, my = (float)input.mouse_y;
        if (!retopo.drawing) {
            retopo.drawing = true;
            retopo.live = RetopoStroke{};
            retopo.last_sx = mx - 1e3f;   // the press point always lands
            // Starting on a picked loop: this stroke extrudes it. Else, starting on
            // an edited island: a bridge out of it.
            const float px = retopo_press_x, py = retopo_press_y;
            retopo.extruding = retopo.built && retopo_on_loop(retopo, camera, win_w, win_h, px, py);
            const uint32_t id = retopo.built && !retopo.extruding
                              ? retopo_pick(retopo, camera, win_w, win_h, px, py, input.mirror_x) : 0;
            const RetopoStroke* on = id ? retopo.find(id) : nullptr;
            retopo.bridge_from = on && on->frozen ? id : 0;
            // On a hole's rim vertex: maybe a spine across it (judged at pen-up).
            retopo.spine_from = retopo.extruding ? ~0u
                              : retopo_hole_vertex(retopo, camera, win_w, win_h, px, py);
            // On a lit vertex or edge (orange dot / bold blue): the line starts
            // exactly there. An edited island's lit outline corner is a bridge
            // even where the press itself falls just off its faces.
            retopo_snap_first = false;
            retopo.line_from_v = retopo.line_from_ea = retopo.line_from_eb = ~0u;
            if (retopo.built && !retopo.extruding) {
                retopo_draw_snap(retopo, camera, win_w, win_h, px, py, false);
                Vec3 sp, sn;
                if (retopo_draw_snap_point(retopo, sp, sn)) {
                    const uint32_t sv = retopo.draw_v != ~0u ? retopo.draw_v : retopo.draw_ea;
                    const RetopoStroke* so = retopo.find(retopo.result.v_owner[sv]);
                    if (!retopo.bridge_from && retopo.spine_from == ~0u && so && so->frozen)
                        retopo.bridge_from = so->id;
                    retopo_snap_first = retopo.bridge_from || retopo.spine_from != ~0u;
                    if (retopo_snap_first) {
                        retopo.line_from_v = retopo.draw_v;
                        if (retopo.draw_v == ~0u) {
                            retopo.line_from_ea = retopo.draw_ea;
                            retopo.line_from_eb = retopo.draw_eb;
                        }
                    }
                    retopo_snap_p = sp;
                    retopo_snap_n = sn;
                }
            }
        }
        Vec3 p, n;
        float world_per_px;
        if (std::hypot(mx - retopo.last_sx, my - retopo.last_sy) >= 3.0f
            && retopo_surface_at(mx, my, p, n, world_per_px)) {
            // Band width = the brush ring, in world units where the pen is.
            // Pen pressure thins it, so a stroke can taper.
            // Same pen test as the brush: plugged in isn't enough, the pen has
            // to be what's driving (a resting pen reads ~0 forever).
            const bool pen = tablet.available()
                          && input.active_device == InputDevice::TABLET;
            const float pr = pen ? std::max(0.2f, tablet.pressure()) : 1.0f;
            retopo.live.pts.push_back(p);
            retopo.live.nrm.push_back(n);
            retopo.live.half_w.push_back(input.brush_size * world_per_px * pr);
            retopo.last_sx = mx;
            retopo.last_sy = my;
            if (retopo_snap_first && retopo.live.pts.size() == 1) {
                retopo.live.pts[0] = retopo_snap_p;
                retopo.live.nrm[0] = retopo_snap_n;
            }
        }
    } else if (retopo.drawing && retopo.spine_from != ~0u
               && retopo_spine_gesture(retopo, camera, win_w, win_h,
                                       (float)input.mouse_x, (float)input.mouse_y)) {
        // Pen up on a spine: from a rim vertex through the hole to another. Its fill
        // goes up at once with the wand's menu beside it for the other ways.
        scene.materialize_active_cpu();   // the menu's grid snaps onto mesh.pos
        const char* why = retopo_wand_open_spine(retopo, mesh, camera, win_w, win_h,
                                                 (float)input.mouse_x, (float)input.mouse_y,
                                                 input.mirror_x);
        line_menu(why);
    } else if (retopo.drawing && retopo.line_from_v != ~0u && retopo.draw_v != ~0u
               && retopo_notch_gesture(retopo, camera, win_w, win_h, input.mirror_x)) {
        // Pen up on a line from an outline vertex to another of the same outline,
        // across open space: the notch between them closes, its menu beside it.
        scene.materialize_active_cpu();   // the mouth snaps onto mesh.pos
        const char* why = retopo_wand_open_notch(retopo, mesh, camera, win_w, win_h, input.mirror_x);
        line_menu(why);
    } else if (retopo.drawing && retopo_edge_vertex_gesture(retopo, camera, win_w, win_h)) {
        // Pen up on a line from an outline edge to an outline vertex (or back):
        // one quad joins them, its menu beside it (the wedge closed or not).
        const char* why = retopo_wand_open_edge_vertex(retopo, camera, win_w, win_h, input.mirror_x);
        line_menu(why);
    } else if (retopo.drawing && retopo.extruding) {
        // Pen up on an extrude. A few pixels is a click (or half a double-click):
        // the pick stays, no toast.
        if (retopo.live.pts.size() >= 3) {
            scene.materialize_active_cpu();   // new loops snap onto mesh.pos
            const char* why = retopo_extrude(retopo, mesh, camera, win_w, win_h, input.mirror_x);
            std::snprintf(input.notification, sizeof(input.notification), "%s",
                          why ? why : "Extruded - draw from the new loop to carry on");
            input.notification_timer = why ? 2.5f : 1.5f;
        }
        retopo.end_line();
    } else if (retopo.drawing && retopo.bridge_from) {
        // Pen up on a bridge: built now, it joins geometry, not sketches. A few
        // pixels is a click (it selects the island), not a bridge: no toast.
        // A line that ran along the island's edge instead is a strip beside it:
        // slid off the island and kept like any stroke, Build zips it on.
        if (retopo.live.pts.size() >= 3 && retopo_alongside(retopo, input.mirror_x)) {
            if (retopo.finish_live(input.retopo_rings, input.retopo_density)) {
                input.retopo_rings = 1;   // more rings are a one-off (user)
                input.retopo_build_requested = true;
                input.retopo_build_quiet = true;
                input.retopo_menu_auto = true;
            }
        } else if (retopo.live.pts.size() >= 3) {
            uint32_t to = line_to;
            scene.materialize_active_cpu();   // its spokes snap onto mesh.pos
            const char* why = retopo_bridge(retopo, mesh, camera, win_w, win_h, to, input.mirror_x);
            std::snprintf(input.notification, sizeof(input.notification), "%s",
                          why ? why : to ? "Bridged" : "Strip grown out of the edge");
            input.notification_timer = why ? 2.5f : 1.5f;
        }
        retopo.end_line();
    } else if (retopo.drawing) {
        // Pen up (or the mode changed under it).
        const bool kept = retopo.finish_live(input.retopo_rings, input.retopo_density);
        if (kept) {
            input.retopo_rings = 1;   // more rings are a one-off (user)
            // Built on release, no Space needed. Quiet: finish_live took the undo
            // step (one Ctrl+Z takes the stroke and its quads), and no toast.
            input.retopo_build_requested = true;
            input.retopo_build_quiet = true;
            input.retopo_menu_auto = true;   // its sliders, right where the pen let go
        }
    } else if (retopo.cutting) {
        // Pen up: the knife goes through the built quads along the line.
        retopo.cut_to_v = retopo.snap_v;
        if (retopo.cut_pts.size() >= 2) {
            scene.materialize_active_cpu();   // new vertices snap onto mesh.pos
            const int split = retopo_cut(retopo, mesh, camera, win_w, win_h, input.mirror_x);
            if (split)
                std::snprintf(input.notification, sizeof(input.notification),
                              "Cut through %d faces - Ctrl+Z takes it back", split);
            else
                std::snprintf(input.notification, sizeof(input.notification),
                              "The cut crossed no edges");
            input.notification_timer = 2.0f;
        }
        retopo.cutting = false;
        retopo.cut_from_v = retopo.cut_to_v = ~0u;
        retopo.cut_pts.clear();
        retopo.cut_nrm.clear();
    }
    if (!retopo_press) {
        if (retopo_smoothing || retopo_grabbing || retopo_erasing || retopo_masking) retopo.end_edit();
        retopo_release_piece(retopo);
        retopo_smoothing = retopo_grabbing = retopo_erasing = retopo_erasing_faces = false;
        retopo_masking = retopo_mask_smooth = false;
        retopo_pointing = false;
    }
    // A slider drag is one undo step; letting go ends it.
    if (!input.mouse1_down) retopo.last_tag = 0;
    // The wand's menu is a preview: anything else that edits puts the hole back
    // as it was first, so it never acts on (or saves) a fill nobody kept.
    // A spine's menu keeps what it shows (the line was drawn on purpose), so Ctrl+Z
    // then takes the spine itself back.
    // A paste's panel ends (the paste stays) when anything else edits or the mode goes.
    if (retopo.paste_open
        && (!retopo_on || retopo_press || input.undo_requested || input.redo_requested
            || input.retopo_build_requested || input.retopo_fill_requested
            || input.retopo_dissolve_requested || input.retopo_symmetrize_request))
        retopo_paste_close(retopo);
    // A lasso grid stays as it is (the wheel no longer re-makes it) on the same, and once
    // the dock or a mask key changed anything.
    if (retopo.grid_open
        && (!retopo_grid_live(retopo) || !retopo_on || retopo_press || input.undo_requested || input.redo_requested
            || input.retopo_build_requested || input.retopo_fill_requested
            || input.retopo_dissolve_requested || input.retopo_symmetrize_request))
        retopo_grid_close(retopo);
    // The wheel over an open grid (main.cpp passes it here instead of zooming): each
    // notch about 15% more or fewer sides round the outline, at least one quad's worth.
    if (retopo.grid_open && !retopo.grid_contour && std::fabs(retopo.grid_wheel) >= 0.99f) {
        const int notches = std::clamp((int)std::lround(retopo.grid_wheel), -4, 4);
        retopo.grid_wheel = 0.0f;
        int s = retopo.grid_sides;
        for (int k = 0; k < std::abs(notches); k++)
            s = notches > 0 ? std::max(s + 2, 2 * (int)std::lround(s * 1.15f / 2.0f))
                            : std::min(s - 2, 2 * (int)std::lround(s / 1.15f / 2.0f));
        s = std::clamp(s, 8, 512);
        if (s != retopo.grid_sides) {
            scene.materialize_active_cpu();   // the grid snaps onto mesh.pos
            retopo_grid_redo(retopo, mesh, s);
            std::snprintf(input.notification, sizeof(input.notification), "Grid: %u quads",
                          retopo.result.face_count() - retopo.grid_base.result.face_count());
            input.notification_timer = 2.0f;
        }
    }
    // Contours: the wheel steps the rings (about 10% a notch, at least one, down to two),
    // Ctrl+wheel the count round (as the grid's sides, down to four). The panel by the
    // pointer shows both, so no toast.
    if (retopo.grid_open && retopo.grid_contour
        && (std::fabs(retopo.grid_wheel) >= 0.99f || std::fabs(retopo.grid_wheel_ctrl) >= 0.99f)) {
        const int along = std::clamp((int)std::lround(retopo.grid_wheel), -4, 4);
        const int round = std::clamp((int)std::lround(retopo.grid_wheel_ctrl), -4, 4);
        retopo.grid_wheel = retopo.grid_wheel_ctrl = 0.0f;
        int r = retopo.grid_rings, s = retopo.grid_sides;
        for (int k = 0; k < std::abs(along); k++)
            r += (along > 0 ? 1 : -1) * std::max(1, (int)std::lround(r * 0.1f));
        for (int k = 0; k < std::abs(round); k++)
            s = round > 0 ? std::max(s + 2, 2 * (int)std::lround(s * 1.15f / 2.0f))
                          : std::min(s - 2, 2 * (int)std::lround(s / 1.15f / 2.0f));
        r = std::clamp(r, 2, 256);
        s = std::clamp(s, 4, 128);
        if (r != retopo.grid_rings || s != retopo.grid_sides) {
            scene.materialize_active_cpu();   // the rings are sliced off mesh.pos
            retopo.grid_rings = r;
            retopo_grid_redo(retopo, mesh, s);
        }
    }
    if (retopo.wand_open
        && (!retopo_on || input.is_smooth_active()
            || (!retopo.wand_keep_shown && input.retopo_tool != InputState::RetopoTool::WAND)
            || input.undo_requested || input.redo_requested || input.retopo_build_requested
            || input.retopo_fill_requested || input.retopo_dissolve_requested
            || input.retopo_symmetrize_request || input.retopo_export_requested))
        retopo_wand_close(retopo, retopo.wand_keep_shown ? retopo.wand_shown : -1);

    // A click (pressed and let go within a few pixels) picks an island: plain
    // selects only it, Ctrl adds or takes out, on nothing clears. Shift is Smooth's,
    // except Shift+Ctrl in Draw: the shortest edge path from the last edge picked.
    // A press on the bar never gets here: ImGui ate mouse1_just_pressed.
    static bool click_armed = false, click_path = false;
    static float click_x = 0.0f, click_y = 0.0f;
    // Ctrl+click with the eraser deletes a face; it doesn't pick.
    const bool path_mods = input.shift_held && input.ctrl_held
                        && input.retopo_tool == InputState::RetopoTool::DRAW;
    if (retopo_on && input.mouse1_just_pressed && (!input.shift_held || path_mods) && !input.alt_held
        && !(input.ctrl_held && input.retopo_tool == InputState::RetopoTool::ERASE)) {
        click_armed = true;
        click_path = path_mods;
        click_x = (float)input.mouse_x;
        click_y = (float)input.mouse_y;
    }
    if (click_armed && std::hypot((float)input.mouse_x - click_x, (float)input.mouse_y - click_y) > 4.0f)
        click_armed = false;
    // A second click soon after, on the same spot, with the pencil out: the edge
    // loop there instead (the first click already picked its island).
    static double last_click_t = -1.0;
    static float last_click_x = 0.0f, last_click_y = 0.0f;
    if (click_armed && input.mouse1_just_released) {
        click_armed = false;
        if (retopo_on && click_path) {
            last_click_t = -1.0;   // never half of a double-click
            if (retopo_select_path(retopo, camera, win_w, win_h, click_x, click_y, input.mirror_x) < 0) {
                std::snprintf(input.notification, sizeof(input.notification),
                              "No edges join those two: separate islands");
                input.notification_timer = 2.0f;
            }
        } else if (retopo_on) {
            const double now = glfwGetTime();   // the recorder's clock: a replay pairs clicks as the session did
            const bool dbl = input.retopo_tool == InputState::RetopoTool::DRAW
                          && now - last_click_t < 0.4
                          && std::hypot(click_x - last_click_x, click_y - last_click_y) <= 6.0f;
            last_click_t = dbl ? -1.0 : now;   // a third click starts over
            last_click_x = click_x;
            last_click_y = click_y;
            if (input.retopo_tool == InputState::RetopoTool::WAND) {
                scene.materialize_active_cpu();   // the grid option snaps onto mesh.pos
                if (const char* why = retopo_wand_open(retopo, mesh, camera, win_w, win_h,
                                                       click_x, click_y, input.mirror_x)) {
                    std::snprintf(input.notification, sizeof(input.notification), "%s", why);
                    input.notification_timer = 2.5f;
                } else {
                    input.retopo_wand_request = true;
                }
            } else if (dbl) {
                if (!retopo_select_loop(retopo, camera, win_w, win_h, click_x, click_y,
                                        input.ctrl_held, input.mirror_x) && retopo.built) {
                    std::snprintf(input.notification, sizeof(input.notification),
                                  "No edge there: double-click on or beside one");
                    input.notification_timer = 2.0f;
                }
            } else {
                if (!input.ctrl_held) retopo.loop_edges.clear();
                const uint32_t id = retopo_pick(retopo, camera, win_w, win_h, click_x, click_y,
                                                input.mirror_x);
                if (const char* msg = retopo.click_select(id, input.ctrl_held)) {
                    std::snprintf(input.notification, sizeof(input.notification), "%s", msg);
                    input.notification_timer = 2.0f;
                }
            }
        }
    }
    // Right-click on an island: its menu (sliders while it has them, Delete), for the
    // selection if the island is in it, else for the island alone.
    if (retopo_on && input.mouse2_just_released && !imgui_wants_mouse
        && !input.zoom_modifier_held()
        && std::hypot((float)input.mouse_x - input.mouse2_press_x,
                      (float)input.mouse_y - input.mouse2_press_y) <= 4.0f) {
        const uint32_t id = retopo_pick(retopo, camera, win_w, win_h, input.mouse2_press_x,
                                        input.mouse2_press_y, input.mirror_x);
        RetopoStroke* s = id ? retopo.find(id) : nullptr;
        if (input.retopo_tool == InputState::RetopoTool::WAND) {
            // The wand's own menu: Copy the piece under the pointer, Paste onto the lasso.
            retopo.clip_face = retopo_face_at(retopo, camera, win_w, win_h, input.mouse2_press_x,
                                              input.mouse2_press_y, kRetopoDrawSnapPx);
            const RetopoStroke* c = retopo.clip_face < retopo.result.face_count()
                                  ? retopo.find(retopo.result.face_owner[retopo.clip_face]) : nullptr;
            if (c && !c->selected) retopo.click_select(c->id, false);   // Delete takes the selection
            input.retopo_clip_menu_request = true;
        } else if (s) {
            if (!s->selected) retopo.click_select(id, false);
            input.retopo_menu_request = true;
        }
    }
    // Ctrl+Z / Ctrl+Shift+Z walk the stroke list here, never the sculpt's
    // history: retopo doesn't touch the sculpt.
    // UV mode too: it shows the retopo, so its Ctrl+Z is retopo's (an undo can bring the
    // mesh an older layout was made for back, and the layout with it: see UvLayout::key).
    // With Points picks down, Ctrl+Z takes the last one back first (they aren't history).
    if (retopo_on && input.undo_requested && !retopo.points.empty()) {
        retopo.points.pop_back();
        input.undo_requested = false;
    }
    if (input.interaction_mode == InputState::InteractionMode::RETOPO
        && (input.undo_requested || input.redo_requested)) {
        const bool ok = input.undo_requested ? retopo.undo() : retopo.redo();
        if (!ok) {
            std::snprintf(input.notification, sizeof(input.notification),
                          input.undo_requested ? "Nothing to undo" : "Nothing to redo");
            input.notification_timer = 1.2f;
        }
        input.undo_requested = input.redo_requested = false;
    }
    // Unwrap and Re-pack act on every mesh the UV panel shows: the active one and the
    // rest of the selection, each with a built retopo. Two or more share one square (an
    // atlas: one texture for all of them), each island at its size on its mesh.
    if (input.uv_unwrap_requested || input.uv_repack_requested) {
        const bool repack = !input.uv_unwrap_requested;
        input.uv_unwrap_requested = input.uv_repack_requested = false;
        std::vector<MeshEntity*> on;
        auto take = [&](uint32_t id) {
            MeshEntity* e = scene.find_entity(id);
            if (e && e->alive && !e->preview && e->retopo.built && std::find(on.begin(), on.end(), e) == on.end())
                on.push_back(e);
        };
        take(scene.active_mesh_id());
        for (uint32_t id : scene.selected_ids()) take(id);
        char who[64];
        const char* why = on.empty() ? "Build a retopo mesh in Retopo mode first" : nullptr;
        uint32_t skipped = 0, islands = 0, folded = 0;
        double ms = 0.0;
        std::vector<UvPackPart> parts;
        // The Padding, in pixels of the active mesh's bake size (an atlas is one texture).
        UvSettings us;
        us.padding = input.uv_padding;
        us.resolution = on.empty() ? 1024 : on[0]->retopo.bake.settings.resolution;
        if (!why && repack) {
            // Re-pack: the layouts as they are (hand-moved islands included), packed again.
            for (MeshEntity* e : on) {
                const UvLayout& L = e->retopo.uv;
                if (L.empty() || !L.fits(e->retopo.result) || L.key != uv_topology_key(e->retopo.result)) { skipped++; continue; }
                e->retopo.checkpoint();
                parts.push_back(UvPackPart{&e->retopo.result, &e->retopo.uv});
            }
            if (parts.empty()) why = "Unwrap first: nothing to re-pack";
            else why = uv_pack(parts, us, ms);
        } else if (!why) {
            us.pack = on.size() == 1;   // several: each flattened, then all packed as one
            for (MeshEntity* e : on) {
                RetopoState& rt = e->retopo;
                rt.checkpoint();   // Ctrl+Z brings the old layout back
                double one = 0.0;
                UvLayout old = std::move(rt.uv);
                const char* w = uv_unwrap(rt.result, us, rt.uv, one);
                ms += one;
                if (w) {
                    Scene::display_name(*e, who, sizeof who);
                    std::snprintf(input.notification, sizeof(input.notification), "%s: %s", who, w);
                    why = input.notification;
                    break;
                }
                // Names carry over to the new island that took most of a named one's
                // faces (biggest overlaps first, one name each). Only over the same faces:
                // once the mesh changed, face numbers mean other faces.
                if (!old.names.empty() && old.fits(rt.result) && old.key == rt.uv.key) {
                    UvLayout& L = rt.uv;
                    std::map<std::pair<uint32_t, uint32_t>, uint32_t> both;   // (old, new) -> faces in both
                    for (size_t f = 0; f < L.face_chart.size(); f++) {
                        const uint32_t x = old.face_chart[f], y = L.face_chart[f];
                        if (x < old.names.size() && !old.names[x].empty() && y < L.charts) both[{x, y}]++;
                    }
                    std::vector<std::pair<uint32_t, std::pair<uint32_t, uint32_t>>> order;
                    for (const auto& kv : both) order.push_back({kv.second, kv.first});
                    std::sort(order.begin(), order.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
                    L.names.assign(L.charts, std::string());
                    std::vector<uint8_t> used(old.names.size(), 0);
                    for (const auto& o : order) {
                        const uint32_t x = o.second.first, y = o.second.second;
                        if (used[x] || !L.names[y].empty()) continue;
                        L.names[y] = old.names[x];
                        used[x] = 1;
                    }
                }
                for (uint8_t c : rt.uv.needs_cut) folded += c;
                parts.push_back(UvPackPart{&rt.result, &rt.uv});
            }
            if (!why && parts.size() > 1) {
                double pm = 0.0;
                why = uv_pack(parts, us, pm);
                ms += pm;
            }
            // A failed atlas leaves flat, unpacked islands behind: no layout beats that.
            if (why) for (const UvPackPart& p : parts) p.L->clear();
        }
        float used = 0.0f;
        for (const UvPackPart& p : parts) { islands += p.L->charts; used += p.L->used; }
        for (MeshEntity* e : on) { e->retopo.uv_sel = e->retopo.uv_hover = ~0u; e->retopo.rev++; }   // unsaved work
        if (why) {
            if (why != input.notification) std::snprintf(input.notification, sizeof(input.notification), "%s", why);
        } else {
            char what[48];
            if (parts.size() == 1) std::snprintf(what, sizeof what, "%u islands", islands);
            else std::snprintf(what, sizeof what, "%zu meshes, %u islands", parts.size(), islands);
            char tail[64] = "";
            if (skipped) std::snprintf(tail, sizeof tail, " - %u not unwrapped, left out", skipped);
            else if (folded) std::snprintf(tail, sizeof tail, " - %u fold%s over: paint a seam across", folded, folded == 1 ? "s" : "");
            std::snprintf(input.notification, sizeof(input.notification), "%s: %s, %.0f%% of the square%s",
                          repack ? "Re-packed" : "Unwrapped", what, used * 100.0f, tail);
        }
        input.notification_timer = 2.5f;
    }
    // Bake (bake.h): started from the UV panel, run a slice a frame while UV mode is up.
    // Leaving UV mode stops it: mode 0 or sculpting could change the low or the sculpt
    // under a job that read them at the start.
    // An atlas's maps are shared by its meshes, and any of them can go out of date while
    // another is active: each checks its own part (a cheap rev compare, mostly).
    const uint32_t active_id = scene.active_mesh_id();
    for (const auto& up : scene.entities())
        if (up && up->alive && up->retopo.bake.result)
            bake_refresh(up->retopo.bake, up->id, up->retopo.result, up->retopo.uv, up->retopo.rev);
    // A member's sculpt by id, as it is now: the active one is `mesh`.
    auto sculpt_of = [&](uint32_t id) -> const Mesh* {
        if (id == active_id) return &mesh;
        const MeshEntity* e = scene.find_entity(id);
        return e && e->alive ? &e->mesh : nullptr;
    };
    if (input.uv_bake_requested) {
        input.uv_bake_requested = false;
        scene.materialize_active_cpu();   // the rays read mesh.pos
        // Every mesh the UV panel shows (the active one and the rest of the selection,
        // each with an up-to-date layout) into one texture: an atlas when it's several.
        std::vector<BakeInput> in;
        auto take = [&](uint32_t id) {
            MeshEntity* e = scene.find_entity(id);
            if (!e || !e->alive || e->preview || !e->retopo.built) return;
            for (const BakeInput& x : in) if (x.id == id) return;
            const RetopoState& t = id == active_id ? retopo : e->retopo;
            if (id != active_id && (t.uv.empty() || !t.uv.fits(t.result) || t.uv.key != uv_topology_key(t.result))) return;
            in.push_back({id, &t.result, &t.uv, sculpt_of(id)});
        };
        take(active_id);
        for (uint32_t id : scene.selected_ids()) take(id);
        const char* why = bake_start(retopo.bake, in);
        if (why) {
            std::snprintf(input.notification, sizeof(input.notification), "%s", why);
            input.notification_timer = 2.5f;
        }
    }
    if (retopo.bake.running() && (input.uv_bake_cancel_requested || !input.uv_on())) {
        bake_cancel(retopo.bake);
        std::snprintf(input.notification, sizeof(input.notification), "Bake stopped");
        input.notification_timer = 2.0f;
    }
    input.uv_bake_cancel_requested = false;
    if (retopo.bake.running()) {
        // ~12 ms a frame: the window keeps answering (orbit to look round mid-bake).
        const char* why = nullptr;
        const int r = bake_step(retopo.bake, sculpt_of, 12.0, &why);
        if (r == 1) {
            // Every member shares the maps; each one's preview and Save reach them.
            const BakeResult& b = *retopo.bake.result;
            for (const BakeResult::Part& p : b.parts) {
                MeshEntity* e = scene.find_entity(p.id);
                if (!e || p.id == active_id) continue;
                e->retopo.bake.result = retopo.bake.result;
                e->retopo.bake.checked_rev = ~0ull;
            }
            if (b.overlap > 0.005f)
                std::snprintf(input.notification, sizeof(input.notification),
                              "Baked %zu meshes - their islands overlap: Re-pack them together and bake again", b.parts.size());
            else if (b.missed > 0.02f)
                std::snprintf(input.notification, sizeof(input.notification),
                              "Baked %dpx in %.1f s - %.0f%% of it found no sculpt: raise Reach",
                              b.res, b.ms / 1000.0, b.missed * 100.0f);
            else if (b.parts.size() > 1)
                std::snprintf(input.notification, sizeof(input.notification), "Baked %zu meshes into one %dpx atlas in %.1f s",
                              b.parts.size(), b.res, b.ms / 1000.0);
            else
                std::snprintf(input.notification, sizeof(input.notification), "Baked %dpx in %.1f s", b.res, b.ms / 1000.0);
            input.notification_timer = 3.0f;
        } else if (r < 0 && why) {
            std::snprintf(input.notification, sizeof(input.notification), "%s", why);
            input.notification_timer = 2.5f;
        }
        input.wake_requested = true;   // next slice next frame, even with the pen still
    }
    if (input.uv_seams_cut_requested) {
        input.uv_seams_cut_requested = false;
        const int n = retopo.built ? retopo_seams_cut(retopo) : -1;
        if (n > 0) {
            input.uv_unwrap_requested = true;   // the point of cutting: the new islands
            input.wake_requested = true;
            std::snprintf(input.notification, sizeof(input.notification), "Cut %d seam edge%s - unwrapping", n, n == 1 ? "" : "s");
        } else {
            std::snprintf(input.notification, sizeof(input.notification), n == 0 ? "Those were all seams already"
                                                                                 : "Nothing marked: mark seams first, then C cuts");
        }
        input.notification_timer = 2.0f;
    }
    if (input.uv_seams_weld_requested) {
        input.uv_seams_weld_requested = false;
        const int n = retopo.built ? retopo_seams_weld(retopo) : -1;
        if (n > 0) {
            input.uv_unwrap_requested = true;   // islands joined back: lay them out again
            input.wake_requested = true;
            std::snprintf(input.notification, sizeof(input.notification), "Welded %d seam edge%s - unwrapping", n, n == 1 ? "" : "s");
        } else {
            std::snprintf(input.notification, sizeof(input.notification), n == 0 ? "No seams among the marked edges"
                                                                                 : "Nothing marked: mark the seams to weld, then W");
        }
        input.notification_timer = 2.0f;
    }
    if (input.uv_seams_clear_requested) {
        input.uv_seams_clear_requested = false;
        if (retopo_seams_clear(retopo)) {
            std::snprintf(input.notification, sizeof(input.notification), "Seams cleared - Ctrl+Z takes it back");
            input.notification_timer = 2.5f;
        }
    }
    if (input.retopo_build_requested) {
        input.retopo_build_requested = false;
        scene.materialize_active_cpu();   // Build snaps onto mesh.pos
        const bool quiet = input.retopo_build_quiet;
        if (!quiet) retopo.checkpoint();   // a slider took its step at the drag's start
        const double ms = retopo_build(retopo, mesh, input.mirror_x);
        input.retopo_build_quiet = false;
        if (quiet) {
            // Slider drags rebuild every step: the bar's readout says enough.
        } else if (retopo.built)
            std::snprintf(input.notification, sizeof(input.notification),
                          "Built %u faces (%.0f ms)", retopo.result.face_count(), ms);
        else
            std::snprintf(input.notification, sizeof(input.notification),
                          "Nothing to build: sketch a stroke first");
        if (!quiet) input.notification_timer = 2.5f;
    }
    if (input.retopo_fill_requested) {
        input.retopo_fill_requested = false;
        if (retopo.built) scene.materialize_active_cpu();   // the fill snaps onto mesh.pos
        int rims = 0, odd = 0;
        const int made = retopo_fill(retopo, mesh, input.mirror_x, rims, odd);
        if (made && odd)
            std::snprintf(input.notification, sizeof(input.notification),
                          "Filled %d hole%s with %d quads; %d with an odd count of sides left open",
                          rims, rims == 1 ? "" : "s", made, odd);
        else if (made)
            std::snprintf(input.notification, sizeof(input.notification),
                          "Filled %d hole%s with %d quads - Ctrl+Z takes it back",
                          rims, rims == 1 ? "" : "s", made);
        else if (odd)
            std::snprintf(input.notification, sizeof(input.notification),
                          "Odd count of sides: all-quad fill needs an even one (cut a loop into the rim)");
        else
            std::snprintf(input.notification, sizeof(input.notification),
                          "No holes to fill (double-click an outline to fill it anyway)");
        input.notification_timer = 2.5f;
    }
    if (input.retopo_symmetrize_request) {
        const int keep = input.retopo_symmetrize_request;
        input.retopo_symmetrize_request = 0;
        if (retopo.built) scene.materialize_active_cpu();   // seam cuts snap onto mesh.pos
        int faces = 0;
        const char* why = retopo_symmetrize(retopo, mesh, keep, faces);
        if (why) std::snprintf(input.notification, sizeof(input.notification), "%s", why);
        else     std::snprintf(input.notification, sizeof(input.notification),
                               "Symmetrized from %s: %d faces - Ctrl+Z takes it back",
                               keep > 0 ? "+X" : "-X", faces);
        input.notification_timer = 2.5f;
    }
    if (input.retopo_copy_request) {
        input.retopo_copy_request = false;
        scene.materialize_active_cpu();   // the copy measures the sculpt under the piece
        const char* why = retopo_copy(retopo, mesh, retopo.clip_face);
        if (why) std::snprintf(input.notification, sizeof(input.notification), "%s", why);
        else     std::snprintf(input.notification, sizeof(input.notification),
                               "Copied %s - lasso bare sculpt with the wand, then right-click to paste",
                               retopo.clip.name.c_str());
        input.notification_timer = 3.0f;
    }
    if (input.retopo_paste_request) {
        input.retopo_paste_request = false;
        if (retopo.wand_open) retopo_wand_close(retopo, retopo.wand_keep_shown ? retopo.wand_shown : -1);
        // A grid on the same lasso goes first: the paste takes its place, not its top.
        if (retopo.grid_open && !retopo.grid_contour && retopo.paste_ready) retopo_grid_cancel(retopo);
        scene.materialize_active_cpu();   // the paste snaps onto mesh.pos
        if (const char* why = retopo_paste(retopo, mesh, input.mirror_x)) {
            std::snprintf(input.notification, sizeof(input.notification), "%s", why);
            input.notification_timer = 2.5f;
        } else {
            input.retopo_paste_panel = true;
        }
    }
    if (input.retopo_paste_redo) {
        input.retopo_paste_redo = false;
        scene.materialize_active_cpu();
        retopo_paste_redo(retopo, mesh);
    }
    if (input.retopo_dissolve_requested) {
        input.retopo_dissolve_requested = false;
        int n = 0;
        const char* why = retopo_dissolve(retopo, input.mirror_x, n);
        if (why) std::snprintf(input.notification, sizeof(input.notification), "%s", why);
        else     std::snprintf(input.notification, sizeof(input.notification),
                               "Dissolved %d edge%s - Ctrl+Z takes it back", n, n == 1 ? "" : "s");
        input.notification_timer = 2.5f;
    }

    // Welded islands are one, once nothing is half done that holds an island's number.
    if (input.interaction_mode == InputState::InteractionMode::RETOPO && !retopo_press && !retopo.drawing
        && !retopo.has_pending && retopo.only_ids.empty() && !retopo.wand_open && !retopo.grid_open
        && !retopo.paste_open && retopo.points.empty())
        retopo_join_welded(retopo);

    // What the pointer is on, for the overlay and the next press: worked out last,
    // after this frame's edits. A delete or an undo renumbers faces, and an index
    // taken before it pointed at whatever face slid into that slot (the red outline
    // jumped across the model for a frame after every delete).
    // Cut's vertex snap, every frame the knife is out: the overlay lights it, the
    // press and the pen-up read it.
    const bool knife = retopo_on && retopo.built && !input.is_smooth_active()
                    && input.retopo_tool == InputState::RetopoTool::CUT;
    retopo.snap_v = knife ? retopo_snap_vertex(retopo, camera, win_w, win_h,
                                               (float)input.mouse_x, (float)input.mouse_y,
                                               0.0f, retopo.snap_v)
                          : ~0u;
    // Points' snap: the built vertex a click would take.
    retopo.point_v = retopo_on && retopo.built && !input.is_smooth_active()
                     && input.retopo_tool == InputState::RetopoTool::POINTS
                   ? retopo_snap_vertex(retopo, camera, win_w, win_h, (float)input.mouse_x,
                                        (float)input.mouse_y, 0.0f, retopo.point_v)
                   : ~0u;
    // Draw's snap: before a press, what a line would start on; during a bridge or a
    // spine, what it would end on. Nothing while a band is drawing (it doesn't snap).
    const bool line_live = retopo.drawing && !retopo.extruding
                        && (retopo.bridge_from || retopo.spine_from != ~0u);
    if (retopo_on && retopo.built && !input.is_smooth_active() && !retopo.wand_open
        && input.retopo_tool == InputState::RetopoTool::DRAW && (!retopo.drawing || line_live))
        retopo_draw_snap(retopo, camera, win_w, win_h, (float)input.mouse_x, (float)input.mouse_y,
                         line_live);
    else
        retopo.draw_v = retopo.draw_ea = retopo.draw_eb = ~0u;
    // Ctrl with the eraser takes whole faces: show which one before it goes.
    const bool face_eraser = retopo_on && retopo.built && !input.is_smooth_active()
                          && input.retopo_tool == InputState::RetopoTool::ERASE
                          && (input.ctrl_held || retopo_erasing_faces);
    retopo.face_hover = face_eraser ? retopo_face_at(retopo, camera, win_w, win_h, (float)input.mouse_x,
                                                     (float)input.mouse_y, input.brush_size)
                                    : ~0u;

    // UV mode's seam brush marks edges (chalk, a selection); Cut (C) makes them seams,
    // Weld (W) plain edges again. The pen hops vertex to vertex (the nearest one in
    // reach), and each hop marks the edges between, seams or not; Ctrl unmarks. A
    // double-click marks the edge loop there (Ctrl: unmarks it), Shift+Ctrl+click the
    // shortest way from where the last stroke ended, a click off the model drops the
    // marks. One stroke (or click) is one undo step.
    {
        // A click off the model (a press that orbits, let go without moving): the marks go.
        static bool off_press = false;
        static float off_x = 0.0f, off_y = 0.0f;
        if (input.mouse1_just_pressed && input.uv_on() && !input.alt_held
            && input.drag_mode == InputState::DragMode::ORBIT) {
            off_press = true;
            off_x = (float)input.mouse_x;
            off_y = (float)input.mouse_y;
        }
        if (off_press && std::hypot((float)input.mouse_x - off_x, (float)input.mouse_y - off_y) > 4.0f) off_press = false;
        if (off_press && input.mouse1_just_released) {
            off_press = false;
            if (input.uv_on() && retopo_marks_clear(retopo)) {
                std::snprintf(input.notification, sizeof(input.notification), "Marks dropped - Ctrl+Z brings them back");
                input.notification_timer = 1.5f;
            }
        }
        static bool seam_stroke = false;
        static uint32_t seam_last = ~0u;
        // A double-click is two CLICKS (pressed and let go in place), not two quick strokes
        // started near each other: those picked whole loops across the one being painted.
        static double last_click_t = -1.0, press_t = 0.0;
        static float last_click_x = 0.0f, last_click_y = 0.0f, press_x = 0.0f, press_y = 0.0f;
        static bool press_moved = false, press_was_dbl = false;
        const bool uv = input.uv_on() && retopo.built;
        const bool press = uv && input.drag_mode == InputState::DragMode::RETOPO;
        const bool path_keys = input.ctrl_held && input.shift_held;
        const float mx = (float)input.mouse_x, my = (float)input.mouse_y;
        retopo.seam_path_ready = uv && path_keys && retopo.seam_anchor < retopo.result.v.size();
        retopo.seam_v = uv && !input.alt_held ? retopo_snap_vertex(retopo, camera, win_w, win_h, mx, my) : ~0u;
        if (press && !seam_stroke) {
            retopo.begin_edit();
            retopo.seam_erase = input.ctrl_held && !path_keys;   // decided at the press, like the eraser
            seam_last = ~0u;
            const double now = glfwGetTime();   // the recorder's clock: a replay pairs clicks as the session did
            const bool dbl = !path_keys && now - last_click_t < 0.4
                          && std::hypot(mx - last_click_x, my - last_click_y) <= 6.0f;
            press_t = now; press_x = mx; press_y = my;
            press_moved = false;
            press_was_dbl = dbl;
            if (dbl) {
                // The loop picker writes the retopo pick list: borrow it, then put it back.
                std::vector<uint32_t> keep = retopo.loop_edges;
                const uint32_t pa = retopo.path_a, pb = retopo.path_b;
                int n = retopo_select_loop(retopo, camera, win_w, win_h, mx, my, false, input.mirror_x);
                const std::vector<uint32_t> loop = retopo.loop_edges;
                retopo.loop_edges.swap(keep);
                retopo.path_a = pa; retopo.path_b = pb;
                n = n > 0 ? retopo_seam_mark_edges(retopo, loop, retopo.seam_erase) : 0;
                std::snprintf(input.notification, sizeof(input.notification),
                              n ? (retopo.seam_erase ? "Loop unmarked: %d edges" : "Loop marked: %d edges - C cuts, W welds")
                                : "No loop there%.0d", n);
                input.notification_timer = 1.5f;
                seam_last = retopo.seam_v;   // so holding on doesn't hop off it
            } else if (path_keys && retopo.seam_v != ~0u && retopo.seam_anchor < retopo.result.v.size()) {
                const int n = retopo_seam_path(retopo, retopo.seam_anchor, retopo.seam_v, false, input.mirror_x);
                std::snprintf(input.notification, sizeof(input.notification),
                              n ? "Path marked: %d edges - C cuts, W welds" : "No edges join those two%.0d", n);
                input.notification_timer = 1.5f;
                seam_last = retopo.seam_v;
            }
        }
        if (press && std::hypot(mx - press_x, my - press_y) > 4.0f) press_moved = true;
        // The brush: an edge is marked, or unmarked with Ctrl, once the ring (brush size, in
        // pixels) has passed over 60% of it. A ring smaller than the edge never holds that
        // much at once, so what each frame covers adds up over the stroke in `covered`: one
        // bit per point along the edge. Past the window's edge doesn't count against it, or
        // zooming in would put long edges out of reach.
        // Only what can be seen is in reach: the edge needs a face looking at us, as the
        // bright wire does, and a point with the sculpt well in front of it (the overlay's
        // own slack) doesn't count.
        // Each frame tests the whole sweep from where the last one left off, so a fast drag
        // doesn't skip edges, and a frame with no fresh depth just leaves it to the next. It
        // starts once the pointer moves, so a click (half a double-click, a path's end)
        // marks nothing by itself.
        constexpr int kEdgePoints = 20;
        constexpr uint32_t kEdgeDone = 1u << 31;
        static float dab_x = 0.0f, dab_y = 0.0f;
        static std::vector<float> vsx, vsy;
        static std::vector<uint8_t> vok;
        static std::vector<uint32_t> hit, covered;
        static std::vector<uint64_t> front_keys;
        if (press && !press_moved) {
            dab_x = press_x; dab_y = press_y;
            covered.assign(retopo.result.edges.size() / 2, 0u);
        }
        if (press && press_moved && !press_was_dbl && !(path_keys && seam_last != ~0u) && !screen_buffers_dirty) {
            const RetopoMesh& rm = retopo.result;
            const uint32_t nv = (uint32_t)rm.v.size();
            vsx.resize(nv); vsy.resize(nv); vok.assign(nv, 0);
            covered.resize(rm.edges.size() / 2, 0u);
            for (uint32_t i = 0; i < nv; i++) {
                if (retopo.hidden(rm.v_owner[i])) continue;
                // Off the window still projects; only behind the eye has no screen position.
                vok[i] = camera.world_to_screen(rm.v[i], win_w, win_h, vsx[i], vsy[i])
                      || !camera.perspective || camera.view_depth(rm.v[i]) > 1e-4f;
            }
            // Edges with a face looking at us, judged as the wire is (draw_retopo_overlay).
            front_keys.clear();
            for (uint32_t f = 0; f < rm.face_count(); f++) {
                const uint32_t o = rm.face_off[f], m = rm.face_size(f);
                if (m < 3) continue;
                Vec3 nr, c, cn;
                for (uint32_t j = 0; j < m; j++) {
                    nr += rm.v[rm.faces[o + j]].cross(rm.v[rm.faces[o + (j + 1) % m]]);
                    c += rm.v[rm.faces[o + j]];
                    cn += rm.n[rm.faces[o + j]];
                }
                if (nr.dot(cn) < 0.0f) nr = nr * -1.0f;   // wound the other way: its corners' normals say which side is out
                c = c * (1.0f / (float)m);
                const Vec3 to_eye = camera.perspective ? camera.get_position() - c : camera.get_view_direction() * -1.0f;
                if (nr.dot(to_eye) <= 0.0f) continue;
                for (uint32_t j = 0; j < m; j++) {
                    const uint32_t a = rm.faces[o + j], b = rm.faces[o + (j + 1) % m];
                    if (a != b) front_keys.push_back(((uint64_t)std::min(a, b) << 32) | std::max(a, b));
                }
            }
            std::sort(front_keys.begin(), front_keys.end());
            float edge_mean = 0.0f;
            for (size_t e = 0; e + 1 < rm.edges.size(); e += 2)
                edge_mean += (rm.v[rm.edges[e]] - rm.v[rm.edges[e + 1]]).length();
            edge_mean /= (float)std::max<size_t>(1, rm.edges.size() / 2);
            const float r = std::max(2.0f, input.brush_size);
            const float dx = mx - dab_x, dy = my - dab_y, l2 = dx * dx + dy * dy;
            const float lox = std::min(dab_x, mx) - r, hix = std::max(dab_x, mx) + r;
            const float loy = std::min(dab_y, my) - r, hiy = std::max(dab_y, my) + r;
            hit.clear();
            for (size_t e = 0; e + 1 < rm.edges.size(); e += 2) {
                const uint32_t ea = rm.edges[e], eb = rm.edges[e + 1];
                if (ea >= nv || eb >= nv || !vok[ea] || !vok[eb]) continue;
                uint32_t& bits = covered[e / 2];
                if (bits & kEdgeDone) continue;
                if (std::max(vsx[ea], vsx[eb]) < lox || std::min(vsx[ea], vsx[eb]) > hix
                    || std::max(vsy[ea], vsy[eb]) < loy || std::min(vsy[ea], vsy[eb]) > hiy) continue;
                if (!std::binary_search(front_keys.begin(), front_keys.end(),
                                        ((uint64_t)std::min(ea, eb) << 32) | std::max(ea, eb))) continue;
                int in_window = 0, under = 0;
                for (int i = 0; i < kEdgePoints; i++) {
                    const float u = ((float)i + 0.5f) / (float)kEdgePoints;
                    const Vec3 p = rm.v[ea] * (1.0f - u) + rm.v[eb] * u;
                    float x, y;
                    if (!camera.world_to_screen(p, win_w, win_h, x, y)) continue;
                    in_window++;
                    if (bits & (1u << i)) { under++; continue; }
                    // The sweep's nearest point to this one.
                    const float t = l2 > 0.0f ? std::max(0.0f, std::min(1.0f, ((x - dab_x) * dx + (y - dab_y) * dy) / l2)) : 0.0f;
                    if (std::hypot(x - (dab_x + dx * t), y - (dab_y + dy * t)) > r) continue;
                    float front = 0.0f;
                    if (renderer.sample_depth((int)x, (int)y, &front) && front < 500.0f) {
                        const float depth = camera.view_depth(p);
                        const Vec3 n = rm.n[ea] * (1.0f - u) + rm.n[eb] * u;
                        const Vec3 to_eye = camera.perspective ? camera.get_position() - p : camera.get_view_direction() * -1.0f;
                        const float te = to_eye.length(), nl = n.length();
                        const float cosv = te > 1e-6f && nl > 1e-6f ? n.dot(to_eye) / (te * nl) : 1.0f;
                        const float tol = std::max(edge_mean, 2.0f * camera.half_height_at(depth) / (float)win_h
                                                              * 6.0f / std::max(std::fabs(cosv), 0.15f));
                        if (depth > front + tol) continue;
                    }
                    bits |= 1u << i;
                    under++;
                }
                if (in_window == 0 || under * 5 < in_window * 3) continue;
                bits |= kEdgeDone;
                hit.push_back(ea); hit.push_back(eb);
                if (input.mirror_x && ea < rm.mirror.size() && eb < rm.mirror.size()) {
                    const uint32_t ta = rm.mirror[ea], tb = rm.mirror[eb];
                    if (ta < nv && tb < nv && ta != tb && (ta != ea || tb != eb)) { hit.push_back(ta); hit.push_back(tb); }
                }
            }
            if (!hit.empty()) retopo_seam_mark_edges(retopo, hit, retopo.seam_erase);
            dab_x = mx; dab_y = my;
            seam_last = retopo.seam_v;
        }
        if (!press && seam_stroke) {
            retopo.end_edit();
            // Where a Shift+Ctrl+click path starts next: the vertex nearest where this ended.
            if (retopo.seam_v != ~0u) retopo.seam_anchor = retopo.seam_v;
            else if (seam_last != ~0u) retopo.seam_anchor = seam_last;
            // A click (let go in place) can be the first half of a double-click; a stroke,
            // or the click that just made one, can't.
            if (!press_moved && !press_was_dbl) { last_click_t = press_t; last_click_x = press_x; last_click_y = press_y; }
            else last_click_t = -1.0;
        }
        if (!press) retopo.seam_erase = input.ctrl_held && !path_keys;
        seam_stroke = press;
        retopo.seam_painting = press;
    }
}

// ---- Quad cursor (Draw) -------------------------------------------------------------

namespace {
// The surface under screen point (x, y), as retopo_frame's own: point, normal, world per pixel.
bool cursor_surface(Renderer& renderer, const Camera& cam, int win_w, int win_h, float x, float y,
                    Vec3& p, Vec3& n, float& wpp) {
    float d = 0.0f, nt[3];
    if (x < 0.0f || y < 0.0f || x >= (float)win_w || y >= (float)win_h
        || !renderer.sample_depth_bilinear(x, y, &d, 0.0f) || d >= 500.0f) return false;
    const Vec3 eye = cam.get_position(), fwd = (cam.target - eye).normalized();
    const Vec3 right = fwd.cross(Vec3(0, 1, 0)).normalized(), up = right.cross(fwd).normalized();
    const float hh = cam.half_height_at(d), hw = hh * (float)win_w / (float)win_h;
    p = eye + fwd * d + right * ((2.0f * x / (float)win_w - 1.0f) * hw) + up * ((1.0f - 2.0f * y / (float)win_h) * hh);
    n = renderer.sample_normal((int)x, (int)y, nt) ? Vec3(nt[0], nt[1], nt[2]).normalized() : fwd * -1.0f;
    wpp = 2.0f * hh / (float)win_h;
    return true;
}

// What a line out of an edited island lays: the width of the edge nearest p (its outline's,
// owner's) and the length of its quads, as retopo_bridge works them out.
bool cursor_join(const RetopoMesh& rm, uint32_t owner, Vec3 p, float& width, float& step) {
    if (rm.border_nb.size() != rm.v.size() * 2) return false;
    float best = 1e30f;
    uint32_t ea = ~0u, eb = ~0u;
    for (size_t e = 0; e + 1 < rm.edges.size(); e += 2) {
        const uint32_t a = rm.edges[e], b = rm.edges[e + 1];
        if (rm.edge_owner[e / 2] != owner || (rm.border_nb[a * 2] != b && rm.border_nb[a * 2 + 1] != b)) continue;
        const Vec3 ab = rm.v[b] - rm.v[a];
        const float t = std::max(0.0f, std::min(1.0f, (p - rm.v[a]).dot(ab) / std::max(1e-12f, ab.dot(ab))));
        const float d = (p - (rm.v[a] + ab * t)).length();
        if (d < best) { best = d; ea = a; eb = b; }
    }
    if (ea == ~0u) return false;
    width = step = (rm.v[ea] - rm.v[eb]).length();
    for (uint32_t f = 0; f < rm.face_count(); f++) {
        const uint32_t* q = rm.face(f);
        const uint32_t k = rm.face_size(f);
        bool on = false;
        float sum = 0.0f;
        for (uint32_t i = 0; i < k; i++) {
            const uint32_t a = q[i], b = q[(i + 1) % k];
            on |= (a == ea && b == eb) || (a == eb && b == ea);
            sum += (rm.v[a] - rm.v[b]).length();
        }
        if (on) { step = sum / (float)k; break; }
    }
    return width > 1e-9f && step > 1e-9f;
}

// The outline within `reach` of p on this side of the surface: the nearest point on it and the
// way out of its island there, into open space. The way is averaged at each corner and turns
// evenly along the edge, so the quad doesn't jump as it slides round a loop. The lit edge (or
// corner) is the one, when there is one; else edges seen side-on are left alone: a quad out of
// one would be a sliver.
bool cursor_dock(const RetopoState& st, const Camera& cam, Vec3 p, Vec3 n, float reach, Vec3& at, Vec3& out) {
    const RetopoMesh& rm = st.result;
    if (!st.built || rm.border_nb.size() != rm.v.size() * 2) return false;
    static std::vector<Vec3> way;
    way.assign(rm.v.size(), Vec3(0, 0, 0));
    auto outer = [&](uint32_t a, uint32_t b) { return rm.border_nb[a * 2] == b || rm.border_nb[a * 2 + 1] == b; };
    auto each = [&](auto&& fn) {
        for (uint32_t f = 0; f < rm.face_count(); f++) {
            if (st.hidden(rm.face_owner[f])) continue;
            const uint32_t* q = rm.face(f);
            const uint32_t k = rm.face_size(f);
            for (uint32_t i = 0; i < k; i++)
                if (q[i] != q[(i + 1) % k] && outer(q[i], q[(i + 1) % k])) fn(f, q[i], q[(i + 1) % k]);
        }
    };
    each([&](uint32_t f, uint32_t a, uint32_t b) {
        Vec3 c(0, 0, 0);
        for (uint32_t i = 0; i < rm.face_size(f); i++) c = c + rm.v[rm.face(f)[i]];
        const Vec3 ab = (rm.v[b] - rm.v[a]).normalized();
        Vec3 o = (rm.v[a] + rm.v[b]) * 0.5f - c * (1.0f / (float)rm.face_size(f));
        o = (o - ab * o.dot(ab)).normalized();
        way[a] = way[a] + o;
        way[b] = way[b] + o;
    });
    constexpr float kFacing = 0.4f;
    const bool lit = st.draw_v < rm.v.size() || st.draw_ea < rm.v.size();
    float best = lit ? 1e30f : reach;
    each([&](uint32_t, uint32_t a, uint32_t b) {
        if (lit && (st.draw_v < rm.v.size() ? a != st.draw_v && b != st.draw_v
                    : !(a == st.draw_ea && b == st.draw_eb) && !(a == st.draw_eb && b == st.draw_ea))) return;
        const Vec3 ab = rm.v[b] - rm.v[a];
        const float t = std::max(0.0f, std::min(1.0f, (p - rm.v[a]).dot(ab) / std::max(1e-12f, ab.dot(ab))));
        const Vec3 q = rm.v[a] + ab * t;
        const float d = (p - q).length();
        const Vec3 to_eye = cam.perspective ? (cam.get_position() - q).normalized() : cam.get_view_direction() * -1.0f;
        const Vec3 en = (rm.n[a] + rm.n[b]).normalized();
        if (d >= best || (!lit && (en.dot(n) <= 0.0f || en.dot(to_eye) < kFacing))) return;
        Vec3 o = way[a].normalized() * (1.0f - t) + way[b].normalized() * t;
        o = o - n * o.dot(n);
        if (o.length() < 1e-4f) return;
        best = d;
        at = q;
        out = o.normalized();
    });
    return best < (lit ? 1e30f : reach);
}

// Draw's cursor: the quad a stroke would lay here, lying on the surface at its real size and
// turned the way the hand moves, and the last few it passed over fading behind it. It follows
// lazily: the quad is towed at arm's length, so a jitter doesn't spin it. While a strip
// draws, the trail is the whole strip as it will be cut. Against a loop it sits on the loop's
// edge and points out of it. Always the brush's size while it hovers; blue where a line would
// leave an edited island, and that line, once drawing, takes the width of the edge it leaves.
// False off the model: the caller draws the ring.
bool draw_quad_cursor(Renderer& renderer, const Camera& cam, const InputState& input, const RetopoState& st,
                      float cx, float cy, int win_w, int win_h) {
    static Vec3 tow(0, 0, 0), way(0, 0, 0);    // the towed end, the heading
    static std::vector<Vec3> path;             // hovered, oldest first
    static float shown = 1.0f;                 // the trail's strength: it goes when the hand rests
    static bool have = false, was_drawing = false, blue = false;
    static float join_w = 0.0f, join_q = 0.0f;
    Vec3 p, n;
    float wpp;
    if (!cursor_surface(renderer, cam, win_w, win_h, cx, cy, p, n, wpp)) {
        have = false;
        path.clear();
        return false;
    }
    // The size it would come out at.
    const RetopoMesh& rm = st.result;
    if (!st.drawing || !was_drawing) {
        const uint32_t v = st.draw_v < rm.v.size() ? st.draw_v : st.draw_ea;
        const uint32_t from = st.drawing ? st.bridge_from : st.built && v < rm.v.size() ? rm.v_owner[v] : 0;
        blue = from && cursor_join(rm, from, p, join_w, join_q);
    }
    was_drawing = st.drawing;
    float width = 2.0f * input.brush_size * wpp;
    if (st.drawing && !blue && !st.live.half_w.empty()) {
        float sum = 0.0f;
        for (float w : st.live.half_w) sum += w;
        width = 2.0f * sum / (float)st.live.half_w.size();   // Build takes the stroke's mean
    }
    const bool joined = blue && st.drawing;
    const int across = joined ? 1 : std::max(1, input.retopo_rings);
    float len = joined ? join_q : width / (float)across / std::max(0.1f, input.retopo_density);
    if (joined) width = join_w;
    if (width < 1e-9f || len < 1e-9f) return false;

    // Towed: the heading is where the hand is from the end it drags.
    const float arm = std::max(0.5f * len, 12.0f * wpp);
    if (!have || (p - (path.empty() ? p : path.back())).length() > std::max(2.0f * width, 60.0f * wpp)) {
        path.clear();   // onto the model, or onto something behind: start over, same heading
        const Vec3 fwd = cam.get_view_direction();
        if (way.length() < 0.5f) way = fwd.cross(Vec3(0, 1, 0));
        tow = p - way.normalized() * arm;
        have = true;
    }
    // Against a loop the hand's way says nothing (it comes up to it from outside): the quad
    // sits on the edge and points out. Towed from there, it leaves the way it points.
    Vec3 dock, out;
    const bool docked = (!st.drawing || st.live.pts.size() < 2)
                     && cursor_dock(st, cam, p, n, std::max(0.5f * len, 10.0f * wpp), dock, out);
    Vec3 h = p - tow;
    h = h - n * h.dot(n);
    if (docked) way = out;
    else if (h.length() > 1e-9f) way = h.normalized();
    tow = p - way * arm;
    if (path.empty() || (p - path.back()).length() > 2.0f * wpp) {
        path.push_back(p);
        shown = 1.0f;
    } else {
        shown = std::max(0.0f, shown - ImGui::GetIO().DeltaTime * 2.5f);
    }
    if (path.size() > 512) path.erase(path.begin(), path.begin() + 256);

    // A corner: out from the middle, then onto the surface seen there if that's near.
    auto corner = [&](Vec3 at, ImVec2& s) {
        float x, y, w2;
        if (!cam.world_to_screen(at, win_w, win_h, x, y)) return false;
        Vec3 q, qn;
        if (cursor_surface(renderer, cam, win_w, win_h, x, y, q, qn, w2) && (q - at).length() < 0.35f * width) {
            q = at + n * (q - at).dot(n);
            if (!cam.world_to_screen(q, win_w, win_h, x, y)) return false;
        }
        s = ImVec2(x, y);
        return true;
    };
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const int cr = blue ? 120 : 0, cg = blue ? 210 : 255, cb = blue ? 255 : 65;
    // One row of quads, between two spokes.
    auto row = [&](Vec3 a, Vec3 as, Vec3 b, Vec3 bs, float k, bool front) {
        for (int j = 0; j < across; j++) {
            const float u0 = width * ((float)j / (float)across - 0.5f), u1 = width * ((float)(j + 1) / (float)across - 0.5f);
            ImVec2 c[4];
            if (!corner(a + as * u0, c[0]) || !corner(b + bs * u0, c[1])
                || !corner(b + bs * u1, c[2]) || !corner(a + as * u1, c[3])) continue;
            dl->AddQuadFilled(c[0], c[1], c[2], c[3], IM_COL32(cr, cg, cb, (int)((front ? 46.0f : 30.0f) * k)));
            dl->AddPolyline(c, 4, IM_COL32(5, 20, 12, (int)(170.0f * k)), ImDrawFlags_Closed, front ? 4.0f : 3.0f);
            dl->AddPolyline(c, 4, IM_COL32(cr, cg, cb, (int)((front ? 255.0f : 190.0f) * k)), ImDrawFlags_Closed, front ? 2.0f : 1.25f);
        }
    };
    const Vec3 side = n.cross(way).normalized();
    const bool strip = st.drawing && !st.extruding && st.live.pts.size() >= 2;
    if (strip) {
        // The stroke so far, cut as Build cuts it: even pieces of about a quad.
        const std::vector<Vec3>& L = st.live.pts;
        std::vector<float> arc(L.size(), 0.0f);
        for (size_t i = 1; i < L.size(); i++) arc[i] = arc[i - 1] + (L[i] - L[i - 1]).length();
        const float total = arc.back();
        const int rows = std::max(1, std::min(200, (int)std::lround(total / len)));
        auto at = [&](float d, Vec3& nn) {
            d = std::max(0.0f, std::min(total, d));
            size_t i = 1;
            while (i + 1 < L.size() && arc[i] < d) i++;
            const float t = (d - arc[i - 1]) / std::max(1e-9f, arc[i] - arc[i - 1]);
            nn = i < st.live.nrm.size() ? st.live.nrm[i] : n;
            return L[i - 1] + (L[i] - L[i - 1]) * t;
        };
        Vec3 pa, sa;
        for (int i = 0; i <= rows; i++) {
            const float d = total * (float)i / (float)rows;
            Vec3 nn, no;
            const Vec3 c = at(d, nn), t = at(d + 0.5f * len, no) - at(d - 0.5f * len, no);
            const Vec3 s = nn.cross(t).normalized();
            if (i) row(pa, sa, c, s, 1.0f, i == rows);
            pa = c;
            sa = s;
        }
        return true;
    }
    if (docked) { p = dock + way * (0.5f * len); path.clear(); }
    // Hovering: the trail, a few quads back along the way it came, then the quad itself.
    if (shown > 0.0f && !st.extruding && !docked) {
        constexpr int kTrail = 4;
        Vec3 pb = p - way * (0.5f * len), sb = side;
        float need = 0.5f * len + len, run = 0.0f;
        int made = 0;
        Vec3 last = p;
        for (size_t i = path.size(); i-- > 0 && made < kTrail;) {
            float seg = (path[i] - last).length();
            while (seg > 1e-9f && run + seg >= need && made < kTrail) {
                const Vec3 c = last + (path[i] - last) * ((need - run) / seg);
                Vec3 s = n.cross(pb - c).normalized();
                if (s.dot(sb) < 0.0f) break;   // doubled back on itself: the trail ends there
                row(c, s, pb, sb, shown * (0.62f - 0.14f * (float)made), false);
                pb = c;
                sb = s;
                made++;
                need += len;
            }
            run += seg;
            last = path[i];
        }
    }
    row(p - way * (0.5f * len), side, p + way * (0.5f * len), side, 1.0f, true);
    // An arrowhead's worth of heading: which way is along.
    ImVec2 a, b, c;
    if (corner(p + way * (0.32f * len), a) && corner(p + way * (0.14f * len) + side * (0.10f * width), b)
        && corner(p + way * (0.14f * len) - side * (0.10f * width), c)) {
        const ImVec2 t[3] = {b, a, c};
        dl->AddPolyline(t, 3, IM_COL32(cr, cg, cb, 230), 0, 2.0f);
    }
    return true;
}
}  // namespace

void draw_retopo_cursor(Renderer& renderer, const Camera& camera, const InputState& input,
                        const RetopoState& retopo, float cursor_x, float cursor_y, int win_w, int win_h) {
    // Matrix green (#00FF41): a ring no sculpt brush wears, so the hand
    // knows it's in retopo before the eye finds the dock.
    static const float kRetopoGreen[3] = {0.0f, 1.0f, 0.255f};
    // Cut and Contours draw a bare line and the wand only clicks: a small ring marks the tip.
    const bool cut = (input.retopo_tool == InputState::RetopoTool::CUT
                      || input.retopo_tool == InputState::RetopoTool::WAND
                      || input.retopo_tool == InputState::RetopoTool::CONTOUR
                      || input.retopo_tool == InputState::RetopoTool::POINTS)
                  && !input.is_smooth_active();
    // The eraser's ring is red: it takes things away.
    static const float kEraseRed[3] = {1.0f, 0.25f, 0.2f};
    const bool erase = input.retopo_tool == InputState::RetopoTool::ERASE
                    && !input.is_smooth_active();
    // UV mode's seam brush: the ring every brush wears, at brush size, red as the seams,
    // white while it unmarks (whatever tool mode 0 was left on). seam_erase, not Ctrl: Ctrl
    // pressed mid-stroke doesn't turn a stroke into an erase, so the ring mustn't say so.
    // A small circle stands where the crosshair would.
    if (input.uv_on()) {
        static const float kSeamRed[3] = {1.0f, 0.196f, 0.157f}, kWhite[3] = {1.0f, 1.0f, 1.0f};
        const bool unmark = retopo.seam_erase;
        renderer.draw_cursor(camera, cursor_x, cursor_y, input.brush_size, input.cursor_nx, input.cursor_ny,
                             input.cursor_nz, 1.0f, 0.5f, win_w, win_h, false, unmark ? kWhite : kSeamRed);
        if (input.on_model) {
            ImDrawList* dl = ImGui::GetForegroundDrawList();
            dl->AddCircle(ImVec2(cursor_x, cursor_y), 7.0f, IM_COL32(30, 0, 0, 200), 16, 4.0f);
            dl->AddCircle(ImVec2(cursor_x, cursor_y), 7.0f, unmark ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 50, 40, 255), 16, 2.0f);
        }
        return;
    }
    if (input.retopo_tool == InputState::RetopoTool::DRAW && !input.is_smooth_active() && input.on_model
        && draw_quad_cursor(renderer, camera, input, retopo, cursor_x, cursor_y, win_w, win_h)) return;
    // Their dot faces the screen, even all round: tipped with the surface, a 6 px ring's
    // thick front swung about with every pixel's normal (and a pen's hover jitter), so
    // it flickered between a dot, a sliver and a blob. It says nothing about the surface.
    const Vec3 flat = camera.get_view_direction() * -1.0f;
    renderer.draw_cursor(camera, cursor_x, cursor_y, cut ? 6.0f : input.brush_size,
                         cut ? flat.x : input.cursor_nx, cut ? flat.y : input.cursor_ny,
                         cut ? flat.z : input.cursor_nz,
                         1.0f, 0.5f, win_w, win_h, input.on_model,
                         erase ? kEraseRed : kRetopoGreen);
}

void draw_retopo_ui(InputState& input, RetopoState& retopo, UvMeshRow* uv_rows, int uv_n, Renderer& renderer,
                    const Camera& camera, int win_w, int win_h, bool screen_buffers_dirty) {
    static uint64_t audited_rev = 0;   // retopo.rev last checked for faces laid over faces
    const bool cam_moving = input.drag_mode == InputState::DragMode::ORBIT
                         || input.drag_mode == InputState::DragMode::PAN
                         || input.drag_mode == InputState::DragMode::ZOOM
                         || input.mouse2_down || input.mouse3_down;
    // Dock first: it sets which stroke the cursor is over, and the overlay lights it
    // the same frame (background list, so it still draws under the dock).
    if (input.uv_mode) draw_uv_dock(input, retopo, uv_rows, uv_n, win_w, win_h);
    else               draw_retopo_dock(input, retopo, uv_rows, uv_n, win_w, win_h);
    if (retopo.rev != audited_rev) { audited_rev = retopo.rev; retopo_audit(retopo); }
    uint32_t act_id = 0;
    for (int i = 0; i < uv_n; i++) if (uv_rows[i].active) act_id = uv_rows[i].id;
    draw_retopo_overlay(retopo, renderer, camera, win_w, win_h,
                        !cam_moving && !screen_buffers_dirty, input.mirror_x, input.uv_on(), act_id);
    // Viewfinder brackets: UV mode marks every mesh the square shows (outline too); retopo
    // mode only the active one, the mesh it works on (its wire is already drawn).
    if (input.ui_viewfinder) {
        if (input.uv_mode) draw_uv_mesh_marks(uv_rows, uv_n, renderer, camera, win_w, win_h, input.ui_viewfinder_px, true);
        else for (int i = 0; i < uv_n; i++)
            if (uv_rows[i].active) draw_uv_mesh_marks(&uv_rows[i], 1, renderer, camera, win_w, win_h, input.ui_viewfinder_px, false);
    }
}
