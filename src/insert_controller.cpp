#include "insert_controller.h"
#include "scene.h"
#include "mesh_entity.h"
#include "part_source.h"
#include "renderer.h"
#include "input.h"
#include "camera.h"
#include "multires_stack.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

InsertController::InsertController(Scene& scene, Renderer& renderer)
    : scene_(scene), renderer_(renderer) {}

std::shared_ptr<PartSource> InsertController::shape_source_(const InputState& input) {
    using S = InputState::InsertShape;
    const bool uv = input.sphere_kind == InputState::SphereKind::UV;
    const int slot = input.insert_shape == S::BOX ? 1 : input.insert_shape == S::CYLINDER ? 2 : input.insert_shape == S::TORUS ? 3
                   : input.insert_shape == S::PYRAMID ? 4 : uv ? 5 : 0;
    if (shape_[slot]) return shape_[slot];
    // Canonical space: unit bounding radius, centred on the origin, normals baked. Densities are tuned so each shape
    // ships as a workable base cage.
    Mesh prim;
    const char* name = "Sphere";
    switch (slot) {
        case 1: prim = box_primitive(12);          name = "Box"; break;
        case 2: prim = cylinder_primitive(32, 8);  name = "Cylinder"; break;
        case 3: prim = torus_primitive(32, 16);    name = "Torus"; break;
        case 4: prim = pyramid_primitive(12);      name = "Pyramid"; break;
        // One setting decides what "sphere" means everywhere, the startup ball included. 32x16 is the common stock
        // UV sphere; it ships as a base cage, so it does not take a level the way the icosphere does.
        case 5: prim = uv_sphere(32, 16); break;
        default: prim = icosphere(4); prim.recompute_normals(); break;
    }
    auto s = std::make_shared<PartSource>();
    s->rec.name = name;
    s->rec.subdiv_level = 0;
    prim.build_adjacency();
    multires_stack_init_from_lock(s->rec.multires, prim, 0);
    s->rec.mesh = std::move(prim);
    return shape_[slot] = s;
}

// The scene's depth and ids, drawn and read back once per view: hovering then costs nothing on the GPU.
void InsertController::look_(const Camera& cam, int w, int h, bool& screen_buffers_dirty) {
    std::vector<float> key(36);
    cam.get_view_matrix(&key[0]);
    cam.get_projection_matrix(&key[16], (float)w / (float)h);
    key[32] = (float)w; key[33] = (float)h;
    const uint64_t mark = scene_.edit_mark();
    key[34] = (float)(mark & 0xFFFFFF); key[35] = (float)((mark >> 24) & 0xFFFFFF);
    for (const auto& up : scene_.entities())
        if (up && up->alive && !up->preview) key.push_back(up->visible ? (float)up->id : -(float)up->id);
    if (key == view_key_) return;
    view_key_ = std::move(key);
    scene_.render_pick(cam, w, h);
    screen_buffers_dirty = true;   // the pick overwrote the shared screen FBO
    view_.w = w; view_.h = h;
    view_.depth.resize((size_t)w * h);
    view_.id.resize((size_t)w * h);
    renderer_.read_depth_region(0, 0, w, h, view_.depth.data());
    renderer_.read_id_region(0, 0, w, h, view_.id.data());
}

InsertController::Placed InsertController::place_(const PartSource& s, const InputState& input) const {
    Placed out;
    Seat seat = seat_;
    float twist = twist_;
    if (input.mirror_x) {
        if (std::fabs(seat.p.x) < 0.6f * size_) {
            // It would run into its own twin: one on the middle instead, square to it so it's its own mirror image.
            seat.p.x = 0.0f;
            const Vec3 flat(0.0f, seat.n.y, seat.n.z);
            if (flat.length() > 0.1f) seat.n = flat.normalized();
            constexpr float q = 1.5707963f;
            twist = std::round(twist / q) * q;
        } else {
            out.pair = true;
        }
    }
    // Stood on its underside; a ball, and anything that cuts, sits halfway in.
    const bool half = input.ctrl_held || input.insert_shape == InputState::InsertShape::SPHERE;
    seat_matrix(seat, twist, size_, half ? s.centre.y : s.lo.y, sink_ * size_, out.m);
    // On a part that sits on something itself, it belongs to the same host.
    if (const MeshEntity* h = scene_.find_entity(seat.host)) out.host = h->host && scene_.find_entity(h->host) ? h->host : h->id;
    return out;
}

void InsertController::tick(InputState& input, Camera& camera, float mesh_radius, bool app_idle, int win_w, int win_h,
                            bool& screen_buffers_dirty) {
    auto away = [&] { scene_.show_ghost(nullptr, nullptr, false, false, false); };
    if (input.interaction_mode != InputState::InteractionMode::INSERT) {
        if (input.insert_held || held_) { held_ = false; input.insert_held = false; }
        away();
        view_key_.clear();
        return;
    }
    if (!app_idle) { away(); return; }

    // Esc: let go of the part in hand, or put the tool down.
    if (input.quit_requested) {
        input.quit_requested = false;
        input.quit_to_new = false;
        if (held_) {
            held_ = input.insert_held = false;
            dead_ = true;
            size_ = was_size_; twist_ = was_twist_; sink_ = was_sink_;
            std::snprintf(input.notification, sizeof(input.notification), "Insert cancelled");
        } else {
            input.interaction_mode = InputState::InteractionMode::SELECT;
            input.object_tool = InputState::ObjectTool::SELECT;
            std::snprintf(input.notification, sizeof(input.notification), "Select");
            away();
        }
        input.notification_timer = 1.0f;
    }
    if (input.interaction_mode != InputState::InteractionMode::INSERT) return;
    if (!input.mouse1_down) dead_ = false;

    const float mx = (float)input.mouse_x, my = (float)input.mouse_y;
    const std::shared_ptr<PartSource> src = shape_source_(input);
    if (size_ <= 0.0f) size_ = std::max(0.01f, mesh_radius) * 0.15f;

    const bool press = !held_ && !dead_
        && (input.drag_mode == InputState::DragMode::SCULPT
            || (input.drag_mode == InputState::DragMode::ORBIT && !input.alt_held && input.mouse1_just_pressed));
    if (press) {
        input.drag_mode = InputState::DragMode::NONE;
        look_(camera, win_w, win_h, screen_buffers_dirty);
        seat_ = seat_fit(view_, camera, mx, my, size_);
        held_ = input.insert_held = true;
        sizing_ = false;
        press_x_ = mx; press_y_ = my;
        was_size_ = size_; was_twist_ = twist_; was_sink_ = sink_;
        input.insert_wheel = 0.0f;
    }

    if (held_) {
        if (input.insert_wheel != 0.0f) {   // up = out of the surface
            sink_ = std::max(-1.0f, std::min(1.5f, sink_ - 0.05f * input.insert_wheel));
            input.insert_wheel = 0.0f;
        }
        const float dx = mx - press_x_, dy = my - press_y_;
        if (dx * dx + dy * dy > 8.0f * 8.0f) sizing_ = true;
        if (sizing_) {
            // The pointer on the seat's plane is the part's rim: how far it is gives the size, which way the turn.
            // A plane seen nearly edge-on would throw it to the horizon, so that one is read off the screen's.
            const Vec3 view = camera.get_view_direction();
            const bool edge_on = std::fabs(seat_.n.dot(view)) < 0.35f;
            Vec3 at;
            if (seat_ray_plane(camera, mx, my, win_w, win_h, seat_.p, edge_on ? view * -1.0f : seat_.n, at)) {
                const Vec3 v = at - seat_.p, t = seat_tangent(seat_.n), b = seat_.n.cross(t);
                size_ = std::max(1e-4f * std::max(mesh_radius, 0.01f), v.length());
                const float a = v.dot(t), c = v.dot(b);
                if (a * a + c * c > 1e-12f) twist_ = std::atan2(c, a);
                if (input.shift_held) {
                    constexpr float step = 5.0f * 3.14159265f / 180.0f;
                    twist_ = std::round(twist_ / step) * step;
                }
            }
        }
        const Placed p = place_(*src, input);
        if (input.mouse1_down) {
            scene_.show_ghost(src, p.m, input.ctrl_held, true, p.pair);
        } else {
            held_ = input.insert_held = false;
            away();
            const std::string name = src->rec.name + " " + std::to_string(scene_.next_id());
            const bool cut = input.ctrl_held;
            const uint32_t id = p.pair ? scene_.add_copy_pair(src, p.m, name, cut, p.host)
                                       : scene_.add_copy(src, p.m, name, cut, p.host);
            std::printf("[insert] mesh %u: %s%s%s on mesh %u, size %.4f, turned %.0f deg\n", id, src->rec.name.c_str(),
                        cut ? ", cut" : "", p.pair ? ", with its twin" : "", p.host, size_, twist_ * 57.29578f);
            std::fflush(stdout);
            std::snprintf(input.notification, sizeof(input.notification), "%s%s%s", name.c_str(), cut ? " cuts" : "",
                          p.pair ? ", mirrored" : "");
            input.notification_timer = 1.0f;
        }
        input.wake_requested = true;
        return;
    }

    // Hover: the last size, where it would land. Not while the view moves, nor over a panel.
    const bool over = mx >= 0 && my >= 0 && mx < (float)win_w && my < (float)win_h && !ImGui::GetIO().WantCaptureMouse;
    if (!over || dead_ || input.mouse1_down || input.mouse2_down || input.mouse3_down
        || input.drag_mode != InputState::DragMode::NONE) {
        away();
        return;
    }
    look_(camera, win_w, win_h, screen_buffers_dirty);
    seat_ = seat_fit(view_, camera, mx, my, size_);
    const Placed p = place_(*src, input);
    scene_.show_ghost(src, p.m, input.ctrl_held, false, p.pair);
}
