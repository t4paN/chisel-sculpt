// The frame's drawing, moved out of main.cpp as is: cursor visibility, the scene pass
// (background, entities, debug mesh, pose rig, brush cursor), overlays and dialogs, then
// the UI tail (button islands, panels, error popup) and the ImGui pass + present.
#include "scene.h"
#include <set>
#include "part_source.h"          // first: pulls in glad, which must precede any GL header
#include <GLFW/glfw3.h>
#include "bench.h"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#include "app.h"
#include "recorder.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>
#include <string>

#include "mesh.h"
#include "camera.h"
#include "renderer.h"
#include "input.h"
#include "settings.h"
#include "brush.h"
#include "undo.h"
#include "multires_stack.h"
#include "compute.h"
#include "sdf.h"
#include "insert_controller.h"
#include "ui_overlay.h"
#include "ui_skin.h"
#include "retopo.h"
#include "gpu/wgpu_surface.h"
#include "ui_backdrop.h"
#include "debug_console.h"
#include "imgui.h"
#ifdef CHISEL_BACKEND_WEBGPU
#include "imgui_impl_wgpu.h"
#else
#include "imgui_impl_opengl3.h"
#endif
#include "brush_alpha.h"
#include "scene_snapshot.h"
#include "object_xform.h"

#ifdef CHISEL_BACKEND_WEBGPU
// ImGui's last draw data over whatever `view` already holds.
static void ui_pass(WGPUTextureView view) {
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g_device, nullptr);
    WGPURenderPassColorAttachment uiColor = {};
    uiColor.view       = view;
    uiColor.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    uiColor.loadOp     = WGPULoadOp_Load;
    uiColor.storeOp    = WGPUStoreOp_Store;
    WGPURenderPassDescriptor uiRp = {};
    uiRp.colorAttachmentCount = 1;
    uiRp.colorAttachments = &uiColor;
    WGPURenderPassEncoder uiPass = wgpuCommandEncoderBeginRenderPass(enc, &uiRp);
    ImGui_ImplWGPU_RenderDrawData(ImGui::GetDrawData(), uiPass);
    wgpuRenderPassEncoderEnd(uiPass);
    wgpuRenderPassEncoderRelease(uiPass);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, nullptr);
    wgpuQueueSubmit(wgpuDeviceGetQueue(g_device), 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);
}
#endif

bool app_sleep_frame(App& a, int win_w, int win_h) {
    ImDrawData* ui = ImGui::GetDrawData();
    if (!ui || !ui->Valid) return false;
#ifdef CHISEL_BACKEND_WEBGPU
    WGPUSurfaceTexture st = {};
    wgpuSurfaceGetCurrentTexture(g_surface, &st);
    if (!st.texture) return false;   // the next real frame sorts the surface out
    const bool ok = ui_backdrop::restore(win_w, win_h, st.texture);
    if (ok) {
        WGPUTextureView view = wgpuTextureCreateView(st.texture, nullptr);
        ui_pass(view);
        wgpuTextureViewRelease(view);
#ifndef __EMSCRIPTEN__
        wgpuSurfacePresent(g_surface);
#endif
    }
    wgpuTextureRelease(st.texture);
    return ok;
#else
    if (!ui_backdrop::restore(win_w, win_h, nullptr)) return false;
    ImGui_ImplOpenGL3_RenderDrawData(ui);
    glfwSwapBuffers(a.window);
    return true;
#endif
}

void app_render_frame(App& a, int win_w, int win_h, bool imgui_wants_mouse) {
    bench::split_to(bench::Split::RENDER);
    auto& window = a.window;
    auto& input = a.input;
    auto& scene = a.scene;
    auto& mesh = a.mesh;
    auto& multires = a.multires;
    auto& camera = a.camera;
    auto& renderer = a.renderer;
    auto& text = a.text;
    auto& alpha_lib = a.alpha_lib;
    auto& vmerge_job = a.vmerge_job;
    auto& app_state = a.app_state;
    auto& screen_buffers_dirty = a.screen_buffers_dirty;
    auto& current_project_path = a.current_project_path;
    auto& error_popup_msg = a.error_popup_msg;
    auto& error_popup_trigger = a.error_popup_trigger;
    auto& fps_display = a.fps_display;
#ifdef CHISEL_BACKEND_WEBGPU
    auto& fbw = a.fbw;
    auto& fbh = a.fbh;
#endif
    // ---- Cursor visibility ----
    // Retopo counts as an edit mode here: it shows the brush ring (the band width).
    // So does UV once there's a retopo to mark (the seam brush); before that it has no
    // tools and keeps the OS pointer.
    const bool retopo_mode = input.retopo_tools_on()
                          || (input.uv_on() && scene.active_entity().retopo.built);
    bool non_edit_mode = input.interaction_mode != InputState::InteractionMode::EDIT
                      && !retopo_mode;
    // Hide the OS cursor while sculpting (we draw our own brush cursor).
    bool show_os_cursor = input.quit_requested || input.export_dialog_active || input.import_dialog_active || input.save_dialog_active || input.remesh_confirm_pending || input.voxel_merge_confirm_pending || input.drop_confirm_pending || input.reset_confirm_pending || input.subdiv_confirm_pending || input.qdt_collapse_confirm_pending || input.help_popup_open || input.keybind_menu_open || input.brush_props_open || imgui_wants_mouse || non_edit_mode;
#ifndef __EMSCRIPTEN__
    // A slider drag owns the cursor mode while it runs: it holds GLFW_CURSOR_DISABLED
    // to capture the pointer. This line ran unconditionally every frame and put the
    // mode straight back to NORMAL/HIDDEN, which destroys the compositor's pointer
    // lock ~50us after the drag created it. Two owners of one piece of state, and
    // this one won sixty times a second — so the capture never actually held, the
    // pointer really did travel, and glfwSetCursorPos was refused for want of a lock.
    // Relative pen: the pen's tip is not at Chisel's cursor (on Windows the OS pointer
    // sits under the tip; on Wayland the mouse pointer is wherever the mouse was left), so
    // the pointer stays hidden and ImGui draws the arrow at the cursor over UI (Wayland's
    // own tool cursor: tablet.cpp wl_apply_cursor).
    const bool relpen = input.relpen_live && input.relative_pen;
    ImGui::GetIO().MouseDrawCursor = relpen && show_os_cursor;
    if (input.slider_mode == InputState::SliderMode::NONE)
        glfwSetInputMode(window, GLFW_CURSOR, show_os_cursor && !relpen ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_HIDDEN);
#else
    // Emscripten's GLFW has no GLFW_CURSOR_HIDDEN (warns every frame) —
    // drive the canvas CSS cursor instead, only on state change.
    // Relative pen: the OS pointer sits under the pen tip, not at Chisel's cursor, so it
    // stays hidden everywhere and ImGui draws the arrow where the UI wants one.
    const bool relpen = input.relpen_live && input.relative_pen;
    ImGui::GetIO().MouseDrawCursor = relpen && show_os_cursor;
    static bool css_cursor_hidden = false;
    const bool want_hidden = !show_os_cursor || relpen;
    if (css_cursor_hidden != want_hidden) {
        css_cursor_hidden = want_hidden;
        EM_ASM({ Module['canvas'].style.cursor = $0 ? 'none' : 'auto'; }, css_cursor_hidden);
    }
#endif

    // ---- Render ----
#ifdef CHISEL_BACKEND_WEBGPU
    // Acquire this frame's swapchain colour view and inject it as the default
    // render target; default-screen passes render into it (see webgpu_backend).
    // The colour/depth CLEAR happens via the first pass's loadOp=Clear, owned by
    // renderer.draw_background (the GL build instead clears explicitly below).
    WGPUSurfaceTexture surfTex = {};
    bench::split_to(bench::Split::ACQUIRE);
    wgpuSurfaceGetCurrentTexture(g_surface, &surfTex);
    bench::split_to(bench::Split::RENDER);
#ifndef __EMSCRIPTEN__
    // An outdated/lost surface (the window changed under the swapchain) hands back
    // no texture and must be reconfigured before it can present again; those are
    // logged.
    //
    // "Suboptimal" gets ONE reconfigure per window size, on the next frame. Intel's
    // Windows Vulkan driver reports it on nearly every frame after any resize, so it
    // isn't logged and isn't chased beyond that one retry — but the retry matters:
    // without it, a window restored (or created) hanging under the taskbar shows
    // black triangles while orbiting/sculpting; with it, it doesn't (user-tested
    // both ways). Presumably the reconfigure made at the resize lands while the
    // window is still mid-transition, and the second one sees it settled.
    {
        static int subopt_w = -1, subopt_h = -1;
        if (surfTex.status == WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal &&
            (subopt_w != win_w || subopt_h != win_h)) {
            subopt_w = win_w; subopt_h = win_h;
            g_surface_reconfigure = true;
        }
        const bool lost = surfTex.status == WGPUSurfaceGetCurrentTextureStatus_Outdated ||
                          surfTex.status == WGPUSurfaceGetCurrentTextureStatus_Lost;
        if (lost || surfTex.status == WGPUSurfaceGetCurrentTextureStatus_Timeout ||
            surfTex.status == WGPUSurfaceGetCurrentTextureStatus_Error)
            std::printf("[win] surface status %d (window %dx%d, configured %dx%d)\n",
                        (int)surfTex.status, win_w, win_h, fbw, fbh);
        if (!surfTex.texture && lost) {
            fbw = win_w; fbh = win_h;
            configureSurface(fbw, fbh);
            makeDepth(fbw, fbh);
            screen_buffers_dirty = true;
            wgpuSurfaceGetCurrentTexture(g_surface, &surfTex);
        }
    }
#endif
    WGPUTextureView frameView = surfTex.texture
        ? wgpuTextureCreateView(surfTex.texture, nullptr) : nullptr;
    bool spare_frame = false;
#ifndef __EMSCRIPTEN__
    // No texture this frame: draw into the stand-in and don't present (see
    // spareColorView). Said once per run of missed frames, not every frame.
    {
        static bool missing = false;
        if (!frameView) {
            if (!missing)
                std::printf("[win] no swapchain frame (status %d): drawing offscreen "
                            "until it comes back\n", (int)surfTex.status);
            frameView   = spareColorView(fbw, fbh);
            spare_frame = true;
        }
        missing = spare_frame;
    }
#endif
    gpu::webgpu_set_default_color(frameView);
#else
    // glClear(DEPTH) is gated by the depth write-mask; force it TRUE so the clear
    // can never be silently no-op'd by whatever pipeline drew last (e.g. a HUD
    // pipeline leaving depthMask FALSE). Don't rely on every pipeline upholding it.
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
#endif

#ifndef CHISEL_BACKEND_WEBGPU
    const int  video_copies = recorder::video_frames_due();   // a replay making a video wants this frame
    const bool undrawn = !recorder::show_frame() && !video_copies;
#else
    const bool undrawn = false;
#endif

    // Background gradient
    renderer.draw_background(win_w, win_h);

    // Paint stays visible while painting regardless of the toggle, so you can always
    // see what you're laying down. Retopo, UV and Object keep the brush: there the
    // toggle decides.
    const bool painting = input.interaction_mode == InputState::InteractionMode::EDIT
                       && input.current_brush == BrushType::PAINT;
    renderer.paint_visible = (input.paint_visible || painting) ? 1.0f : 0.0f;
    renderer.matcap_contrast = input.matcap_contrast;
    renderer.flat_shading = input.flat_shading ? 1.0f : 0.0f;
    for (int i = 0; i < 3; i++) renderer.unselected_tint[i] = input.unselected_tint[i];

    // Mesh: N draws. The active entity is drawn from the working VAO; every
    // other alive entity from its static display VAO. Depth test composes them.
    // UV mode with a bake to preview: the retopo mesh wearing it stands in for the
    // sculpt it was baked from (the active one, the one retopo works on). An atlas: every
    // member's low stands in for its sculpt, as long as none of them has gone stale.
    const BakeState& bake = scene.active_entity().retopo.bake;
    bool baked = input.uv_on() && bake.showing();
    if (baked)
        for (const BakeResult::Part& p : bake.result->parts) {
            const MeshEntity* e = scene.find_entity(p.id);
            if (e && e->alive && !e->retopo.bake.fresh) baked = false;
        }
    auto in_bake = [&](uint32_t id) { return baked && bake.result->part(id) != nullptr; };
    if (baked) {
        const BakeResult& r = *bake.result;
        renderer.upload_baked(r.serial, r.pos.data(), r.nrm.data(), r.tan.data(), r.uv.data(), r.corners(),
                              r.res, r.has_color ? r.color_rgba.data() : nullptr,
                              r.has_normal ? r.normal_rgba.data() : nullptr);
        renderer.draw_baked(camera, win_w, win_h, r.has_normal, r.has_color && renderer.paint_visible > 0.5f,
                            r.flip_green);
    }
    // A merge over a big scene: don't redraw it every frame. The merge only advances
    // between frames, and a 62.9M-tri redraw (~650 ms on the B570) stretched one from
    // ~1 min to 22 (2026-11-25). Small scenes stay on screen; the progress bar shows.
    bool hide_for_merge = undrawn;
    if (input.voxel_merge_in_progress) {
        uint64_t tris = 0;
        for (auto& up : scene.entities())
            if (up && up->alive) tris += entity_tris(*up);
        hide_for_merge |= tris >= 8000000ull;
    }
    if (!hide_for_merge) {
        const std::vector<uint32_t>& sel = scene.selected_ids();
        uint32_t active_id = scene.active_mesh_id();
        // Cut meshes go last, see-through over the rest; the one being worked on in the other modes is drawn plain.
        scene.no_dim = input.interaction_mode == InputState::InteractionMode::INSERT;
        for (int ghosts = 0; ghosts < 2; ghosts++) {
        for (auto& up : scene.entities()) {
            if (!up || !up->alive || up->is_copy()) continue;   // copies: all at once, below
            renderer.cut_look = up->cut && (input.object_mode() || up->id != active_id);
            if (renderer.cut_look != (ghosts == 1)) continue;
            // Its eye is off (mesh layers). The active one always shows, but in Retopo: there
            // it can go too, to see the low-poly by itself.
            if (!up->visible && (up->id != active_id || retopo_mode)) continue;
            // An entity is tinted (deselected) unless it's in the selection set.
            // An empty set is a real, reachable state (the user deselected
            // everything) → every entity tinted: a fully-deselected scene.
            bool selected = scene.no_dim;
            for (uint32_t id : sel) if (id == up->id) { selected = true; break; }
            if (in_bake(up->id)) continue;
            const float tex_mix = up->mesh.paint_layers.texture_mix();
            if (up->id == active_id) {
                // The pose brush's weights are drawn as colours: shown even with paint
                // hidden (this mesh only), and over any texture.
                const float paint_was = renderer.paint_visible;
                if (renderer.pose_colors > 0.0f) renderer.paint_visible = 1.0f;
                renderer.draw_mesh(camera, win_w, win_h,
                                   (uint32_t)scene.active_mesh().indices.size(),
                                   selected, tex_mix * (1.0f - renderer.pose_colors));
                renderer.paint_visible = paint_was;
            } else
                renderer.draw_display(camera, up->gpu, win_w, win_h, selected, tex_mix);
        }
        renderer.cut_look = false;
        scene.draw_copies(camera, win_w, win_h, ghosts == 1);
        }
    }
    bench::pd_mark("render: meshes");

    // Debug mesh overlay (Y key toggle). Invalidate cached edge buffer on
    // every transition so the next "on" rebuilds against current topology.
    static bool prev_show_debug_mesh = false;
    if (input.show_debug_mesh != prev_show_debug_mesh) {
        renderer.invalidate_debug_mesh();
        prev_show_debug_mesh = input.show_debug_mesh;
    }
    if (input.show_debug_mesh && !hide_for_merge) {
        renderer.draw_debug_mesh(camera, *mesh, win_w, win_h);
    }

    // Pose hinge: shown only while the pose brush is in hand, with its mirrored twin
    // when Mirror will move one.
    if (input.pose_brush_on() && !non_edit_mode) {
        draw_pose_hinge(scene.active_entity().pose, camera, win_w, win_h,
                        input.pose_hover, input.mirror_x);
    }

    // Clip curve: the curve while it is being drawn.
    if (input.clip_drawing && !non_edit_mode) {
        draw_clip_curve(input.clip_pts, input.clip_flip, input.clip_straight, win_w, win_h);
    }

    // Brush cursor — draw at locked position during slider, normal position otherwise
    if (!input.quit_requested && !input.export_dialog_active && !input.import_dialog_active && !input.save_dialog_active && !input.remesh_confirm_pending && !input.voxel_merge_confirm_pending && !input.drop_confirm_pending && !input.reset_confirm_pending && !input.subdiv_confirm_pending && !input.qdt_collapse_confirm_pending && !input.help_popup_open && !input.keybind_menu_open && !input.brush_props_open && !imgui_wants_mouse && !non_edit_mode) {
        float cursor_x, cursor_y;
        // An absolute pen's slider drag moves the ring with the tip (input.cpp
        // g_slider_pen_abs); everything else holds it on the grab point.
        extern bool input_slider_ring_follows();
        if (input.slider_mode != InputState::SliderMode::NONE && !input_slider_ring_follows()) {
            cursor_x = (float)input.slider_start_x;
            cursor_y = (float)input.slider_start_y;
        } else {
            cursor_x = (float)input.mouse_x;
            cursor_y = (float)input.mouse_y;
        }
        if (retopo_mode) {
            draw_retopo_cursor(renderer, camera, input, scene.active_entity().retopo, cursor_x, cursor_y, win_w, win_h);
        } else if (input.color_pick_active) {
            // Armed colour picker: eyedropper glyph instead of the brush
            // ring — the ring's size/hardness reading is meaningless here.
            draw_pick_cursor(cursor_x, cursor_y, input.on_model,
                             input.color_pick_dragging && input.color_pick_have
                                 ? input.color_pick_preview : nullptr);
        } else if (input.pose_brush_on() && !input.is_smooth_active()) {
            draw_pose_cursor(cursor_x, cursor_y,
                             input.on_model || input.pose_hover >= 0);
        } else if (input.clip_brush_on() && !input.is_smooth_active()) {
            // A dot, like Pose: the clip has no radius to show.
            draw_pose_cursor(cursor_x, cursor_y, true);
        } else if (input.bucket_active && input.current_brush == BrushType::PAINT
                   && !input.is_smooth_active()) {
            if (input.bucket_dragging) {
                draw_gradient_drag(input.bucket_ax, input.bucket_ay, cursor_x, cursor_y);
            } else {
                // A tiling pattern repeats once across the brush circle, and the
                // mask feather (Hardness below 1) is up to a radius wide: show it.
                if ((input.fill_pattern != kFillSolid && input.fill_pattern != kFillGradient)
                    || input.brush_hardness < 0.99f)
                    renderer.draw_cursor(camera, cursor_x, cursor_y, input.brush_size,
                                         input.cursor_nx, input.cursor_ny, input.cursor_nz,
                                         input.brush_hardness, input.brush_strength,
                                         win_w, win_h, input.on_model);
                draw_bucket_cursor(cursor_x, cursor_y, input.on_model);
            }
        } else {
            renderer.draw_cursor(
                camera,
                cursor_x, cursor_y,
                input.brush_size,
                input.cursor_nx, input.cursor_ny, input.cursor_nz,
                input.brush_hardness, input.brush_strength,
                win_w, win_h, input.on_model);

            // Symmetry lobe marker. Where the second dab lands is a WORLD
            // fact (reflect the anchor through x=0, same as every brush's
            // anchor_b), not a screen one — mirroring the cursor pixel about
            // the window centre would only be right for a centred, axis-on
            // camera. So unproject the pen through the cached depth plane,
            // flip X, project back. Off-model there is no anchor to reflect.
            if (input.mirror_x && input.on_model) {
                float hit_depth = 0.0f;
                if (renderer.sample_depth_bilinear(cursor_x, cursor_y, &hit_depth, 0.0f)) {
                    Vec3 cam_pos = camera.get_position();
                    Vec3 fwd = (camera.target - cam_pos).normalized();
                    Vec3 wup = {0, 1, 0};
                    Vec3 right = fwd.cross(wup).normalized();
                    Vec3 up = right.cross(fwd).normalized();
                    float half_h = camera.half_height_at(hit_depth);
                    float half_w = half_h * ((float)win_w / (float)win_h);
                    float ndc_x = 2.0f * cursor_x / (float)win_w - 1.0f;
                    float ndc_y = 1.0f - 2.0f * cursor_y / (float)win_h;
                    Vec3 anchor = cam_pos + fwd * hit_depth
                                + right * (ndc_x * half_w) + up * (ndc_y * half_h);
                    anchor.x = -anchor.x;
                    float mx, my;
                    if (camera.world_to_screen(anchor, win_w, win_h, mx, my)) {
                        // Occlusion: the reflected anchor sits on the mesh's far
                        // side whenever it is deeper than whatever the depth plane
                        // already holds at that pixel. Fade rather than hide — you
                        // still want to know the lobe is there, just not to mistake
                        // it for something in front. The tolerance is a few pixels'
                        // worth of world depth, so a point on its OWN near-side
                        // surface (where the two depths agree to within the plane's
                        // own quantisation) never counts as hidden.
                        float alpha = 1.0f;
                        float front_depth = 0.0f;
                        if (renderer.sample_depth((int)mx, (int)my, &front_depth)) {
                            float world_per_pixel = (2.0f * half_h) / (float)win_h;
                            float tol = world_per_pixel * 6.0f;
                            if (camera.view_depth(anchor) > front_depth + tol)
                                alpha = 0.30f;
                        }
                        renderer.draw_mirror_cursor(mx, my, input.brush_hardness,
                                                    alpha, win_w, win_h);
                    }
                }
            }
        }
    }

    // ---- Overlays ----
    // Remesh and SDF-merge prompts: what they need from the scene is gathered once
    // here. The classic skin draws them as bitmap text right below; every other
    // skin draws real dialogs (draw_skin_dialogs, after the skin's UI).
    DialogInfo dlg;
    if (input.remesh_confirm_pending || input.voxel_merge_confirm_pending || input.qdt_collapse_confirm_pending)
        dlg.levels_to_bake = snapshot_levels_to_bake(scene);
    // Walks every selected triangle, so once per opening. The selection can't change
    // behind a modal prompt.
    static bool     s_merge_was_open = false;
    static double   s_merge_area = 0.0;
    static float    s_merge_extent = 0.0f;
    static uint64_t s_merge_tris = 0;
    // The meshes a subtract would carve with: the unselected ones that reach the selection.
    static std::vector<uint32_t> s_merge_cutters;
    if (input.voxel_merge_confirm_pending && !s_merge_was_open) {
        voxel_merge_measure_selection(scene, s_merge_area, s_merge_extent, s_merge_tris);
        voxel_merge_cutters(scene, true, s_merge_cutters);
    }
    s_merge_was_open = input.voxel_merge_confirm_pending;
    if (input.voxel_merge_confirm_pending) {
        dlg.merge_area = s_merge_area; dlg.merge_extent = s_merge_extent; dlg.merge_tris = s_merge_tris;
        for (uint32_t id : scene.selected_ids())
            if (const MeshEntity* e = scene.find_entity(id)) dlg.n_selected += !e->cut;
        for (uint32_t id : s_merge_cutters)
            if (const MeshEntity* e = scene.find_entity(id)) (e->cut ? dlg.n_cut : dlg.n_unselected)++;
        // Density field on any selected mesh → the merge output will carry
        // the heatmap; offer the chained adaptive remesh line.
        for (uint32_t sid : scene.selected_ids()) {
            const MeshEntity* e = scene.find_entity(sid);
            if (e && e->alive && !(e->is_copy() ? e->part->surf : e->mesh).density.empty()) { dlg.has_density = true; break; }
        }
    }
    if (vmerge_job) dlg.merge_progress = voxel_merge_progress(*vmerge_job);
    const bool bitmap_dialogs = input.ui_classic();

    if (bitmap_dialogs && input.quit_requested)
        draw_quit_dialog(text, win_w, win_h);
    if (bitmap_dialogs && input.drop_confirm_pending)
        draw_drop_confirm(text, input.drop_path, input.drop_appendable(), win_w, win_h);
    if (bitmap_dialogs && input.remesh_confirm_pending)
        draw_remesh_confirm(text, input, dlg.levels_to_bake, win_w, win_h);
    if (input.drop_level_confirm_pending)
        draw_drop_level_confirm(text, multires->base_level + (int)multires->disp.size(),
                                win_w, win_h);
    if (bitmap_dialogs && input.reset_confirm_pending)
        draw_reset_confirm(text, win_w, win_h);
    if (bitmap_dialogs && input.subdiv_confirm_pending)
        draw_subdiv_confirm(text, input.subdiv_confirm_tris, glfwGetTime(), win_w, win_h);
    if (bitmap_dialogs && input.qdt_collapse_confirm_pending)
        draw_qdt_collapse_confirm(text, input.qdt_collapse_level, input.qdt_collapse_quads, input.qdt_collapse_tris, dlg.levels_to_bake,
                                  win_w, win_h);
    if (bitmap_dialogs && input.voxel_merge_confirm_pending)
        draw_voxel_merge_confirm(text, input.voxel_merge_resolution, input.voxel_merge_close_holes,
                                 dlg.n_selected, dlg.n_unselected,
                                 input.voxel_merge_surface_nets,
                                 input.voxel_merge_pattern, input.voxel_merge_poles, input.voxel_merge_poles_on,
                                 dlg.has_density, input.voxel_merge_adaptive,
                                 dlg.levels_to_bake, input.voxel_merge_rebuild_levels, win_w, win_h);
    if (bitmap_dialogs && input.remesh_in_progress)
        draw_remesh_progress(text, win_w, win_h, input.remesh_progress);
    if (bitmap_dialogs && input.voxel_merge_in_progress)
        draw_voxel_merge_progress(text, win_w, win_h, dlg.merge_progress);
    // The bitmap HUD belongs to the classic skin; the modern skin draws its own
    // readouts, toast and slider in draw_modern_ui below.
    if (input.ui_classic()) {
        if (input.toolbar_visible)
            draw_toolbar(text, input, mesh->tri_count(), mesh->vertex_count(), CHISEL_VERSION,
                         multires->current_level,
                         current_project_path.c_str(), win_w, win_h);
        if (input.slider_mode != InputState::SliderMode::NONE)
            draw_slider(text, input, win_w, win_h);
        if (input.interaction_mode == InputState::InteractionMode::SELECT)
            draw_mode_indicator(text, "SELECT", win_w, win_h);
        else if (input.interaction_mode == InputState::InteractionMode::INSERT)
            draw_mode_indicator(text, "INSERT", win_w, win_h);
        draw_notification(text, input, win_w, win_h);
        draw_mirror_unavailable(text, input, win_w, win_h);
        if (input.show_fps)
            draw_fps(text, fps_display, win_w, win_h);
    }
    debug_console::draw(text, win_w, win_h);

    app_files_frame(a);   // app_files.cpp: open/import, dev hooks, save, export, dialogs

    // World origin marker, Object mode only: the positive X / Y / Z axes from (0,0,0),
    // run out to the edge of the view (or, in perspective, to where they vanish), thin
    // and greyed with a hint of the classic red / green / blue, so the Scale / Rotate
    // gizmo stays the one that reads. Over the model but under the panels (ImGui's
    // background list). It shows where Mirror's plane runs and what a turn swings about.
    if (input.object_mode()) {
        const Vec3 o(0, 0, 0);
        const float depth = camera.view_depth(o);
        // Behind a perspective eye a point has no screen position: no marker then.
        // (world_to_screen's false otherwise only means "off screen", still placed.)
        if (!camera.perspective || depth > 1e-4f) {
            float ox = 0, oy = 0;
            camera.world_to_screen(o, win_w, win_h, ox, oy);
            const float len = 40.0f * 2.0f * camera.half_height_at(depth) / (float)win_h;
            const Vec3 eye = camera.get_position();
            const Vec3 fwd = camera.get_view_direction();
            const float reach = 4.0f * (float)(win_w + win_h);   // off every edge; ImGui clips
            struct Ax { Vec3 d; ImU32 c; } ax[3] = {
                {Vec3(1, 0, 0), IM_COL32(196, 160, 160, 120)},
                {Vec3(0, 1, 0), IM_COL32(168, 190, 160, 120)},
                {Vec3(0, 0, 1), IM_COL32(160, 172, 200, 120)},
            };
            ImDrawList* dl = ImGui::GetBackgroundDrawList();
            for (const Ax& x : ax) {
                // A projected 3D line is a straight 2D line, so a short step along the
                // axis gives its screen direction exactly.
                const Vec3 tip = x.d * len;
                if (camera.perspective && camera.view_depth(tip) <= 1e-4f) continue;
                float tx, ty;
                camera.world_to_screen(tip, win_w, win_h, tx, ty);
                float ux = tx - ox, uy = ty - oy;
                const float ul = std::hypot(ux, uy);
                if (ul < 1e-3f) continue;              // pointing straight at the eye
                ux /= ul; uy /= ul;
                float t = reach;
                // In perspective an axis heading away from the eye ends at its vanishing
                // point; one heading toward the eye runs off screen before it gets there.
                if (camera.perspective && fwd.dot(x.d) > 1e-4f) {
                    float vx, vy;
                    camera.world_to_screen(eye + x.d, win_w, win_h, vx, vy);
                    t = std::min(t, std::hypot(vx - ox, vy - oy));
                }
                dl->AddLine(ImVec2(ox, oy), ImVec2(ox + ux * t, oy + uy * t), x.c, 1.0f);
            }
            dl->AddCircleFilled(ImVec2(ox, oy), 2.0f, IM_COL32(200, 200, 206, 150));
        }
    }

    // Move / Scale / Rotate tool: its gizmo on the selection. The handle under the
    // pointer lights up (the one being dragged stays lit); main.cpp's press does the
    // same hit. Scale's sits on the mirror plane under Mirror, as it scales about it.
    static_assert((int)InputState::ObjectTool::MOVE == 1 && (int)InputState::ObjectTool::SCALE == 2
                  && (int)InputState::ObjectTool::ROTATE == 3, "gizmo_kind_of() maps these");
    if (input.interaction_mode == InputState::InteractionMode::SELECT
        && input.object_tool != InputState::ObjectTool::SELECT) {
        const int kind = gizmo_kind_of((int)input.object_tool);
        Vec3 pivot;
        GizmoView g;
        const bool lobe_gz = kind == GK_MOVE && !input.mirror_x;
        if (selection_centre(scene, kind == GK_SCALE && input.mirror_x, pivot,
                             lobe_gz ? input.lobe_entity : 0, lobe_gz ? input.lobe_side : 0)
            && gizmo_view(camera, pivot, win_w, win_h, kind, g)) {
            int hot = -1;
            if (input.drag_mode == InputState::DragMode::GIZMO) hot = input.gizmo_handle;
            else if (input.drag_mode == InputState::DragMode::NONE && !ImGui::GetIO().WantCaptureMouse)
                hot = gizmo_hit(g, kind, (float)input.mouse_x, (float)input.mouse_y);
            gizmo_draw(ImGui::GetBackgroundDrawList(), g, kind, hot);
        }
    }

    // ---- Button islands (brush selection + ops) ----
    MultiresInfo mres_info;
    mres_info.locked     = multires->locked;
    mres_info.base_level = multires->base_level;
    mres_info.lmax       = multires->base_level + (int)multires->disp.size();
    mres_info.tris       = mesh->tri_count();
    if (input.ui_classic()) {
        draw_button_islands(input, win_w, win_h, &alpha_lib, mres_info);
    } else {
        // Frosted glass: blur what has been drawn so far (the scene, cursor and any
        // bitmap dialog) for the panels to sit on. Only the ImGui pass is still to
        // come, so the copy is exactly what is behind them.
        float blur_px = 0.0f, saturate = 1.0f;
        ui_skin_backdrop_params(input, &blur_px, &saturate);
#ifdef CHISEL_BACKEND_WEBGPU
        ui_backdrop::capture(win_w, win_h, blur_px, saturate, surfTex.texture);
#else
        ui_backdrop::capture(win_w, win_h, blur_px, saturate, nullptr);
#endif
        SkinStats st;
        st.version = CHISEL_VERSION;
        st.tris = mesh->tri_count();
        st.verts = mesh->vertex_count();
        st.level = multires->current_level;
        st.fps = fps_display;
        st.project_path = current_project_path.c_str();
        st.dirty = scene.edit_mark() != a.clean_edit_mark || scene.retopo_rev() != a.clean_retopo_rev;
        if (input.ui_viewfinder && (input.interaction_mode == InputState::InteractionMode::EDIT
                                    || input.interaction_mode == InputState::InteractionMode::SELECT))
            draw_scene_brackets(scene, camera, win_w, win_h, input.ui_viewfinder_px,
                                input.interaction_mode == InputState::InteractionMode::SELECT);
        draw_modern_ui(input, win_w, win_h, &alpha_lib, mres_info, st);
        // Partial quad retopo: the masked part's box, for its panel to stand by. The world box is re-read from
        // the mask between strokes only (a few times a second; the mask is CPU-side then), its corners projected
        // every frame so the panel follows the camera.
        input.partial_rect_ok = false;
        if (input.partial_retopo) {
            static Vec3 lo, hi;
            static bool any = false;
            static int tick = 0;
            if (app_state == AppState::IDLE && (++tick % 8) == 1) {
                const Mesh& m = scene.active_mesh();
                any = false;
                lo = Vec3(1e30f, 1e30f, 1e30f); hi = Vec3(-1e30f, -1e30f, -1e30f);
                const uint32_t n = std::min<uint32_t>(m.vertex_count(), (uint32_t)m.mask.size());
                for (uint32_t v = 0; v < n; v++) {
                    if (m.mask[v] < 0.5f) continue;
                    any = true;
                    lo = Vec3(std::min(lo.x, m.pos_x[v]), std::min(lo.y, m.pos_y[v]), std::min(lo.z, m.pos_z[v]));
                    hi = Vec3(std::max(hi.x, m.pos_x[v]), std::max(hi.y, m.pos_y[v]), std::max(hi.z, m.pos_z[v]));
                }
            }
            if (any) {
                float r[4] = {1e30f, 1e30f, -1e30f, -1e30f};
                int seen = 0;
                for (int c = 0; c < 8; c++) {
                    const Vec3 q((c & 1) ? hi.x : lo.x, (c & 2) ? hi.y : lo.y, (c & 4) ? hi.z : lo.z);
                    float sx, sy;
                    if (!camera.world_to_screen(q, win_w, win_h, sx, sy)) continue;
                    ++seen;
                    r[0] = std::min(r[0], sx); r[1] = std::min(r[1], sy);
                    r[2] = std::max(r[2], sx); r[3] = std::max(r[3], sy);
                }
                if (seen) {
                    for (int k = 0; k < 4; k++) input.partial_rect[k] = r[k];
                    input.partial_rect_ok = true;
                    ImGui::GetBackgroundDrawList()->AddRect(ImVec2(r[0], r[1]), ImVec2(r[2], r[3]),
                                                            IM_COL32(255, 255, 255, 70), 6.0f, 0, 1.5f);
                }
            }
        }
        draw_partial_retopo_panel(input, win_w, win_h);
        draw_skin_dialogs(input, win_w, win_h, dlg);
    }

    // Key bindings window (burger menu). Top level, so every skin shares it.
    draw_keybind_window(input, win_w, win_h);
    draw_brush_props_window(input, win_w, win_h);
    draw_pose_menu(input);
    draw_paint_layers_panel(input, scene, win_w, win_h);
    // Mesh layers: Object mode, and Sculpt mode unless the paint layers hold that spot.
    {
        using IM = InputState::InteractionMode;
        const bool paint_dock = input.current_brush == BrushType::PAINT && !input.paint_target_density;
        input.mesh_dock_hovered = false;   // the dock says so while it's up
        if (input.object_mode() || (input.interaction_mode == IM::EDIT && !paint_dock)) {
            static std::vector<MeshLayerRow> rows;      // reused: no allocation once grown
            static std::vector<std::array<char, 24>> fallback;
            rows.clear();
            // Sized before any row points into it: a resize mid-loop would move them.
            if (fallback.size() < scene.entities().size()) fallback.resize(scene.entities().size());
            const std::vector<uint32_t>& sel = scene.selected_ids();
            // Parts sit under the mesh they were seated on, folded up until its row is opened. The dock draws the list
            // from the end, so they go in just before their host.
            static std::set<uint32_t> open;
            if (input.mesh_dock_fold) {
                if (!open.erase(input.mesh_dock_fold)) open.insert(input.mesh_dock_fold);
                input.mesh_dock_fold = 0;
            }
            static std::vector<std::pair<MeshEntity*, uint32_t>> order;   // the mesh, and how many parts it hides or shows
            order.clear();
            auto hosted = [&](const MeshEntity& e) {
                const MeshEntity* h = e.host ? scene.find_entity(e.host) : nullptr;
                return h && !h->preview && h != &e && !h->host;
            };
            for (auto& up : scene.entities()) {
                if (!up || !up->alive || up->preview || hosted(*up)) continue;
                uint32_t parts = 0;
                for (auto& ch : scene.entities())
                    if (ch && ch->alive && !ch->preview && ch->host == up->id && hosted(*ch)) {
                        parts++;
                        // What's being worked on shows even when the rest is folded.
                        const bool here = ch->id == scene.active_mesh_id()
                                       || (sel.size() <= 2 && std::find(sel.begin(), sel.end(), ch->id) != sel.end());
                        if (here || open.count(up->id)) order.push_back({ch.get(), 0});
                    }
                order.push_back({up.get(), parts});
            }
            for (auto& [up, parts] : order) {
                MeshLayerRow r;
                r.parts = parts;
                r.open = open.count(up->id) != 0;
                r.under = hosted(*up);
                r.cut = up->cut;
                r.id = up->id;
                r.name = &up->name;
                r.shown = Scene::display_name(*up, fallback[rows.size()].data(), 24);
                r.visible = &up->visible;
                r.active = up->id == scene.active_mesh_id();
                r.selected = std::find(sel.begin(), sel.end(), up->id) != sel.end();
                // Object mode acts on the selection: a copy selected by itself is the row that counts, not the mesh
                // waiting behind it for Sculpt.
                if (input.object_mode() && sel.size() == 1)
                    if (const MeshEntity* lone = scene.find_entity(sel[0]); lone && lone->is_copy()) r.active = r.selected;
                r.tris = entity_tris(*up);
                r.copy = up->is_copy();
                const RetopoSnapshot* lo = r.copy ? &up->part->rec.retopo : nullptr;
                r.level = r.copy ? up->part->rec.multires.current_level : up->multires.current_level;
                r.lo_faces = lo ? (lo->built ? lo->result.face_count() : 0)
                                : up->retopo.built ? up->retopo.result.face_count() : 0;
                rows.push_back(r);
            }
            draw_mesh_layers_dock(input, rows.data(), (int)rows.size(), win_w, win_h);
            if (input.mesh_layers_changed) { input.mesh_layers_changed = false; scene.mark_edited(); }
        }
    }
    if (input.interaction_mode == InputState::InteractionMode::RETOPO) {
        // UV mode's panel lists every mesh (it picks which ones the square shows); retopo
        // mode reads the active one's row for its colour (the viewfinder brackets).
        static std::vector<UvMeshRow> uv_rows;
        static std::vector<std::array<char, 24>> uv_names;
        uv_rows.clear();
        {
            const std::vector<uint32_t>& sel = scene.selected_ids();
            if (uv_names.size() < scene.entities().size()) uv_names.resize(scene.entities().size());
            for (auto& up : scene.entities()) {
                if (!up || !up->alive || up->preview || up->is_copy()) continue;
                UvMeshRow r;
                r.id = up->id;
                r.shown = Scene::display_name(*up, uv_names[uv_rows.size()].data(), 24);
                r.st = &up->retopo;
                r.visible = &up->visible;
                r.active = up->id == scene.active_mesh_id();
                r.selected = std::find(sel.begin(), sel.end(), up->id) != sel.end();
                r.has_color_id = bake_color_id_layer(up->mesh.paint_layers) >= 0;
                uv_rows.push_back(r);
            }
        }
        draw_retopo_ui(input, scene.active_entity().retopo, uv_rows.data(), (int)uv_rows.size(), renderer, camera,
                       win_w, win_h, screen_buffers_dirty);
        if (input.mesh_layers_changed) { input.mesh_layers_changed = false; scene.mark_edited(); }
    }

    // ---- Error popup ----
    if (error_popup_trigger) {
        ImGui::OpenPopup("Error");
        error_popup_trigger = false;
    }
    if (ImGui::BeginPopupModal("Error", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(error_popup_msg.c_str());
        if (ImGui::Button("OK", ImVec2(120, 0)))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // Overlay wire queued while the UI was built (retopo, UV marks): on the GPU, against
    // the scene's depth, under the UI.
    renderer.flush_overlay(camera, win_w, win_h);
    if (input.hold_picture) {   // the app is about to sleep: app_sleep_frame shows this
        input.hold_picture = false;
#ifdef CHISEL_BACKEND_WEBGPU
        ui_backdrop::hold(win_w, win_h, surfTex.texture);
#else
        ui_backdrop::hold(win_w, win_h, nullptr);
#endif
    }
    ImGui::Render();
#ifdef CHISEL_BACKEND_WEBGPU
    // UI pass: load the scene already drawn into the swapchain view, draw ImGui on
    // top (no depth), then present.
    if (frameView) ui_pass(frameView);
#ifndef __EMSCRIPTEN__
    // Native (wgpu-native) presents explicitly. On the web the browser composites
    // the canvas automatically when the requestAnimationFrame callback returns, and
    // emdawnwebgpu aborts if wgpuSurfacePresent is called at all — so skip it.
    bench::split_to(bench::Split::PRESENT);
    if (surfTex.texture) wgpuSurfacePresent(g_surface);   // nothing acquired, nothing to show
#endif
    gpu::webgpu_set_default_color(nullptr);
    if (frameView && !spare_frame) wgpuTextureViewRelease(frameView);
    if (surfTex.texture) wgpuTextureRelease(surfTex.texture);
#else
    if (undrawn) return;
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

    if (video_copies) {   // this frame, read back
        int fw = 0, fh = 0; glfwGetFramebufferSize(window, &fw, &fh);
        // Collected three video frames later: waiting for this one left the GPU idle most of the time, and slow
        // to clock up. The last three of a replay are never written, a tenth of a second.
        struct Slot { GLuint pbo = 0; int w = 0, h = 0, copies = 0; };
        static Slot ring[3];
        static int at = 0;
        Slot& s = ring[at];
        at = (at + 1) % 3;
        if (!s.pbo) glGenBuffers(1, &s.pbo);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, s.pbo);
        if (s.copies) {
            if (const void* px = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr)s.w * s.h * 4, GL_MAP_READ_BIT)) {
                recorder::video_write((const unsigned char*)px, s.w, s.h, s.copies);
                glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
            }
        }
        if (s.w != fw || s.h != fh) glBufferData(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)fw * fh * 4, nullptr, GL_STREAM_READ);
        s.w = fw; s.h = fh; s.copies = video_copies;
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glReadBuffer(GL_BACK);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, fw, fh, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    }
    glfwSwapBuffers(window);
#endif
}
