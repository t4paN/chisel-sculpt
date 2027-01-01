#include "input.h"
#include "pose.h"           // kPoseAnchor / kPoseLever
#include "brush_alpha.h"   // kFillGradient
#include "debug_console.h"
#include "sdf.h"
#include "tablet.h"
#include "imgui.h"           // key_callback yields to a focused text field
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
#include <cerrno>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif
#include <cctype>
#include <algorithm>
#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#include <emscripten/html5.h>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#endif

// ---- Rebindable shortcuts ----------------------------------------------------------

namespace {
constexpr int C = GLFW_MOD_CONTROL, S = GLFW_MOD_SHIFT;
const KeyActionInfo kKeyActions[(int)KeyAction::COUNT] = {
    {"mode_sculpt",   "Modes",   "Sculpt mode",         nullptr, {GLFW_KEY_1, 0}},
    // "mode_insert" is Object mode's id: it was the Insert key, and a saved rebind of it
    // carries over. The old "mode_select" is gone (Object mode's arrow).
    {"mode_insert",   "Modes",   "Object mode",
        "Pick, move and turn objects; its dock also places spheres, boxes and cylinders", {GLFW_KEY_2, 0}},
    {"mode_paint",    "Modes",   "Paint mode",          nullptr, {GLFW_KEY_3, 0}},
    {"mode_retopo",   "Modes",   "Retopo mode",
        "Sketch strokes on the model, then Build turns them into quads", {GLFW_KEY_4, 0}},
    {"mode_uv",       "Modes",   "UV mode",
        "Lay the retopo mesh flat for texturing (Unwrap in its panel)", {GLFW_KEY_5, 0}},
    {"obj_select",    "Object mode", "Select",
        "Click picks, drag moves, right-drag scales evenly, Q / E turn", {GLFW_KEY_A, 0}, KeyScope::Object},
    {"obj_move",      "Object mode", "Move",
        "Gizmo: drag an arm along its axis, a corner across those two, the centre ring in the view", {GLFW_KEY_W, 0}, KeyScope::Object},
    {"obj_insert",    "Object mode", "Insert",
        "Click the model to place the shape; Q / E change the shape", {GLFW_KEY_I, 0}, KeyScope::Object},
    {"obj_scale",     "Object mode", "Scale",
        "Gizmo: drag an axis, the corner between two, or the centre ring for all three", {GLFW_KEY_S, 0}, KeyScope::Object},
    {"obj_rotate",    "Object mode", "Rotate",
        "Gizmo: drag a ring to turn about its axis; Shift turns in 5 degree steps", {GLFW_KEY_R, 0}, KeyScope::Object},
    {"obj_select_all", "Object mode", "Select all", "Every mesh in the scene; with all selected, none", {GLFW_KEY_A, C}, KeyScope::Object},
    {"obj_invert_selection", "Object mode", "Invert selection", "The unselected meshes instead", {GLFW_KEY_I, C}, KeyScope::Object},
    {"brush_draw",    "Sculpt brushes", "Draw",      nullptr, {GLFW_KEY_D, 0}, KeyScope::Sculpt},
    {"brush_clay",    "Sculpt brushes", "Clay",      nullptr, {GLFW_KEY_T, 0}, KeyScope::Sculpt},
    {"brush_inflate", "Sculpt brushes", "Inflate",   nullptr, {GLFW_KEY_I, 0}, KeyScope::Sculpt},
    {"brush_crease",  "Sculpt brushes", "Crease",    nullptr, {GLFW_KEY_C, 0}, KeyScope::Sculpt},
    {"brush_pinch",   "Sculpt brushes", "Pinch",     nullptr, {GLFW_KEY_V, 0}, KeyScope::Sculpt},
    {"brush_move",    "Sculpt brushes", "Move",      nullptr, {GLFW_KEY_G, 0}, KeyScope::Sculpt},
    {"brush_limb",    "Sculpt brushes", "Limb",      nullptr, {GLFW_KEY_H, 0}, KeyScope::Sculpt},
    {"brush_pose",    "Sculpt brushes", "Pose",
        "Draw along a limb, joint to tip: anchor + lever. Drag the lever: swing. Drag the anchor: move it. Hardness: how soft the bend. Delete: clear", {GLFW_KEY_K, 0}, KeyScope::Sculpt},
    {"brush_stipple", "Sculpt brushes", "Stipple",
        "Fine detail stamps: lands on press, random spin and size. Right-click: jitter and Scatter (one dot becomes many)", {GLFW_KEY_R, 0}, KeyScope::Sculpt},
    {"brush_clip",    "Sculpt brushes", "Clip",
        "Drag a curve: the shaded side is pushed onto it, through the whole model. Alt: a straight line. Ctrl: cut the other side. Masked parts stay", {GLFW_KEY_L, 0}, KeyScope::Sculpt},
    {"brush_mask",    "Brushes", "Mask",                nullptr, {GLFW_KEY_M, 0}},
    {"brush_prev",    "Brushes", "Previous alpha",
        "Draw, Mask and Paint; Shift+ turns a decal 5 degrees. In Object mode: hold to spin the selection; Shift+ turns it 5 degrees per press. Insert: change the shape.", {GLFW_KEY_Q, 0}},
    {"brush_next",    "Brushes", "Next alpha",
        "Draw, Mask and Paint; Shift+ turns a decal 5 degrees. In Object mode: hold to spin the selection; Shift+ turns it 5 degrees per press. Insert: change the shape.", {GLFW_KEY_E, 0}},
    {"paint_bucket",  "Paint mode", "Fill bucket",      "Click an unmasked area to fill it. Ctrl: erase it", {GLFW_KEY_B, 0}, KeyScope::Paint},
    {"paint_picker",  "Paint mode", "Colour picker",    "Click the model to pick its colour", {GLFW_KEY_C, 0}, KeyScope::Paint},
    {"paint_brush",   "Paint mode", "Paint brush",
        "Back to the plain brush from the bucket, picker or Stipple", {GLFW_KEY_D, 0}, KeyScope::Paint},
    {"paint_stipple", "Paint mode", "Stipple",
        "Colour stamps: random spin, size and opacity. Right-click: colour, jitter and Scatter", {GLFW_KEY_R, 0}, KeyScope::Paint},
    {"paint_blend",   "Paint mode", "Blend",
        "Drags colour along the stroke, like a directional blur", {GLFW_KEY_G, 0}, KeyScope::Paint},
    {"paint_swap",    "Paint mode", "Swap colours",
        "The brush colour and the second colour trade places", {GLFW_KEY_X, 0}, KeyScope::Paint},
    {"retopo_build",  "Retopo mode", "Build",            "Turn the strokes into quads (the bar's Build)", {GLFW_KEY_SPACE, 0}, KeyScope::Retopo},
    {"retopo_draw",   "Retopo mode", "Draw polygon strips", nullptr, {GLFW_KEY_D, 0}, KeyScope::Retopo},
    {"retopo_grab",   "Retopo mode", "Grab polygon strips", "Drag the built quads around", {GLFW_KEY_G, 0}, KeyScope::Retopo},
    {"retopo_cut",    "Retopo mode", "Cut",              "Drag a line across the quads", {GLFW_KEY_C, 0}, KeyScope::Retopo},
    {"retopo_erase",  "Retopo mode", "Erase",            "Brush over the built quads: the edge nearest the ring's centre goes", {GLFW_KEY_E, 0}, KeyScope::Retopo},
    {"retopo_fill",   "Retopo mode", "Fill holes",       "Quads over every even hole, or over the outline loops double-clicked", {GLFW_KEY_H, 0}, KeyScope::Retopo},
    {"retopo_wand",   "Retopo mode", "Wand",             "Click a hole: hover the ways to fill it, click one to keep it", {GLFW_KEY_Q, 0}, KeyScope::Retopo},
    {"retopo_mask",   "Retopo mode", "Mask",             "Freeze vertices against Grab, Smooth and Erase. Ctrl unmasks, Shift softens the edge", {GLFW_KEY_M, 0}, KeyScope::Retopo},
    {"retopo_contour", "Retopo mode", "Contours",        "Drag along a limb: rings round it, bridged into a tube. Wheel: more or fewer rings, Ctrl+wheel: more or fewer round", {GLFW_KEY_T, 0}, KeyScope::Retopo},
    {"retopo_points", "Retopo mode", "Points",           "Click four points on the model: they make a quad. A built vertex under the pointer is taken instead of a new one. Click a point again to drop it", {GLFW_KEY_V, 0}, KeyScope::Retopo},
    {"uv_seam_cut",   "UV mode", "Cut seams",        "The marked edges become seams, and the mesh unwraps along them", {GLFW_KEY_C, 0}, KeyScope::Uv},
    {"uv_seam_weld",  "UV mode", "Weld seams",       "The marked seams join back into plain edges, and the mesh unwraps again", {GLFW_KEY_W, 0}, KeyScope::Uv},
    {"uv_pin",        "UV mode", "Pin island",       "The islands picked or pointed at keep their place: Re-pack and Unwrap work round them. Again unpins", {GLFW_KEY_P, 0}, KeyScope::Uv},
    {"hold_size",     "Brush feel", "Size",             "Hold and drag", {GLFW_KEY_S, 0}},
    {"hold_strength", "Brush feel", "Strength",         "Hold and drag. In Retopo mode: the next stroke's Density", {GLFW_KEY_W, 0}},
    {"hold_hardness", "Brush feel", "Hardness",         "Hold and drag. In Retopo mode: the next stroke's Rings", {GLFW_KEY_A, 0}},
    {"hold_spacing",  "Brush feel", "Spacing",          "Hold and drag", {GLFW_KEY_O, 0}},
    {"size_down",     "Brush feel", "Size down",        "Repeats while held", {GLFW_KEY_LEFT_BRACKET, 0}},
    {"size_up",       "Brush feel", "Size up",          "Repeats while held", {GLFW_KEY_RIGHT_BRACKET, 0}},
    {"autosmooth",    "Brush feel", "Autosmooth",       nullptr, {GLFW_KEY_B, 0}, KeyScope::Sculpt},
    {"level_up",      "Shape",   "Subdivision up",      nullptr, {GLFW_KEY_D, C}},
    {"level_down",    "Shape",   "Subdivision down",    nullptr, {GLFW_KEY_D, S}},
    {"project",       "Shape",   "Project detail down", nullptr, {GLFW_KEY_P, 0}},
    {"remesh",        "Shape",   "Remesh",              nullptr, {GLFW_KEY_SLASH, 0}},
    {"merge",         "Shape",   "SDF merge",           nullptr, {GLFW_KEY_J, 0}},
    {"delete_mesh",   "Shape",   "Delete object",       "In Retopo mode: dissolve the picked edges", {GLFW_KEY_DELETE, 0}},
    {"mask_invert",   "Mask",    "Invert mask",         nullptr, {GLFW_KEY_I, C}},
    {"mask_clear",    "Mask",    "Clear mask",          nullptr, {GLFW_KEY_A, C}},
    {"focus",         "View",    "Focus",               nullptr, {GLFW_KEY_F, 0}},
    {"focus_out",     "View",    "Focus, zoom out",     nullptr, {GLFW_KEY_F, C}},
    {"focus_all",     "View",    "View everything",     "Every visible mesh, from this angle", {GLFW_KEY_F, S}},
    {"view_front",    "View",    "Front view",          nullptr, {GLFW_KEY_F1, 0}},
    {"view_side",     "View",    "Side view",           nullptr, {GLFW_KEY_F2, 0}},
    {"view_top",      "View",    "Top view",            nullptr, {GLFW_KEY_F3, 0}},
    {"mesh_next",     "View",    "Next mesh",           "Down the Meshes list, hidden ones skipped", {GLFW_KEY_TAB, C}},
    {"mesh_prev",     "View",    "Previous mesh",       "Up the Meshes list, hidden ones skipped", {GLFW_KEY_TAB, C | S}},
    {"fullscreen",    "View",    "Fullscreen",          nullptr, {GLFW_KEY_TAB, 0}},
    {"wireframe",     "View",    "Wireframe overlay",   nullptr, {GLFW_KEY_Y, 0}},
    {"fast_normals",  "View",    "Fast normals",        nullptr, {GLFW_KEY_N, 0}},
    {"undo",          "Files",   "Undo",                nullptr, {GLFW_KEY_Z, C}},
    {"redo",          "Files",   "Redo",                nullptr, {GLFW_KEY_Z, C | S}},
    {"save",          "Files",   "Save",                nullptr, {GLFW_KEY_S, C}},
    {"save_as",       "Files",   "Save as",             nullptr, {GLFW_KEY_S, C | S}},
    {"open",          "Files",   "Open",                nullptr, {GLFW_KEY_O, C}},
    {"export",        "Files",   "Export",              nullptr, {GLFW_KEY_E, C}},
};
}  // namespace

static_assert(sizeof(kKeyActions) / sizeof(kKeyActions[0]) == (size_t)KeyAction::COUNT,
              "kKeyActions must list every KeyAction, in enum order");
const KeyActionInfo& key_action_info(KeyAction a) { return kKeyActions[(int)a]; }

// US names, matching the key's place on the keyboard: GLFW codes are layout-independent
// for letters and digits, and glfwGetKeyName would hand back 'δ' under a Greek layout
// or nothing at all for Tab.
static const char* key_name(int key) {
    static char one[2];
    if ((key >= GLFW_KEY_A && key <= GLFW_KEY_Z) || (key >= GLFW_KEY_0 && key <= GLFW_KEY_9)) {
        one[0] = (char)key; one[1] = '\0';
        return one;
    }
    if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F25) {
        static char f[4];
        std::snprintf(f, sizeof(f), "F%d", key - GLFW_KEY_F1 + 1);
        return f;
    }
    if (key >= GLFW_KEY_KP_0 && key <= GLFW_KEY_KP_9) {
        static char kp[8];
        std::snprintf(kp, sizeof(kp), "Num%d", key - GLFW_KEY_KP_0);
        return kp;
    }
    switch (key) {
        case GLFW_KEY_SPACE:         return "Space";
        case GLFW_KEY_APOSTROPHE:    return "'";
        case GLFW_KEY_COMMA:         return ",";
        case GLFW_KEY_MINUS:         return "-";
        case GLFW_KEY_PERIOD:        return ".";
        case GLFW_KEY_SLASH:         return "/";
        case GLFW_KEY_SEMICOLON:     return ";";
        case GLFW_KEY_EQUAL:         return "=";
        case GLFW_KEY_LEFT_BRACKET:  return "[";
        case GLFW_KEY_BACKSLASH:     return "\\";
        case GLFW_KEY_RIGHT_BRACKET: return "]";
        case GLFW_KEY_GRAVE_ACCENT:  return "`";
        case GLFW_KEY_ESCAPE:        return "Esc";
        case GLFW_KEY_ENTER:         return "Enter";
        case GLFW_KEY_TAB:           return "Tab";
        case GLFW_KEY_BACKSPACE:     return "Backspace";
        case GLFW_KEY_INSERT:        return "Insert";
        case GLFW_KEY_DELETE:        return "Del";
        case GLFW_KEY_RIGHT:         return "Right";
        case GLFW_KEY_LEFT:          return "Left";
        case GLFW_KEY_DOWN:          return "Down";
        case GLFW_KEY_UP:            return "Up";
        case GLFW_KEY_PAGE_UP:       return "PgUp";
        case GLFW_KEY_PAGE_DOWN:     return "PgDn";
        case GLFW_KEY_HOME:          return "Home";
        case GLFW_KEY_END:           return "End";
        case GLFW_KEY_CAPS_LOCK:     return "CapsLock";
        case GLFW_KEY_PAUSE:         return "Pause";
        case GLFW_KEY_KP_DECIMAL:    return "Num.";
        case GLFW_KEY_KP_DIVIDE:     return "Num/";
        case GLFW_KEY_KP_MULTIPLY:   return "Num*";
        case GLFW_KEY_KP_SUBTRACT:   return "Num-";
        case GLFW_KEY_KP_ADD:        return "Num+";
        case GLFW_KEY_KP_ENTER:      return "NumEnter";
        case GLFW_KEY_MENU:          return "Menu";
        default:                     return "?";
    }
}

const char* format_keybind(const KeyBind& b, char* buf, int n) {
    if (!b.bound()) { std::snprintf(buf, n, "???"); return buf; }
    std::snprintf(buf, n, "%s%s%s%s",
                  (b.mods & GLFW_MOD_CONTROL) ? "Ctrl+"  : "",
                  (b.mods & GLFW_MOD_ALT)     ? "Alt+"   : "",
                  (b.mods & GLFW_MOD_SHIFT)   ? "Shift+" : "",
                  key_name(b.key));
    return buf;
}

const char* keybind_reserved(int key) {
    switch (key) {
        case GLFW_KEY_ESCAPE:       return "Esc closes dialogs";
        case GLFW_KEY_GRAVE_ACCENT: return "` is the console";
        case GLFW_KEY_F9: case GLFW_KEY_F10: case GLFW_KEY_F12:
        case GLFW_KEY_PAGE_UP: case GLFW_KEY_PAGE_DOWN:
                                    return "that's a debug key";
        default:                    return nullptr;
    }
}

const char* InputState::key_label(KeyAction a) const {
    static char bufs[(int)KeyAction::COUNT][32];
    return format_keybind(keybinds[(int)a], bufs[(int)a], (int)sizeof(bufs[0]));
}

InputState::InputState()
    : mouse_x(0), mouse_y(0)
    , prev_mouse_x(0), prev_mouse_y(0)
    , mouse1_down(false), mouse2_down(false), mouse3_down(false)
    , mouse1_just_pressed(false), mouse1_just_released(false)
    , shift_held(false), ctrl_held(false), alt_held(false)
    , current_brush(BrushType::DRAW)
    , smooth_locked(false), subtract_locked(false)
    // 70, not the historical 50: since 2026-08-17 the size is no longer restored from
    // the last session, so this number is what every session actually opens on rather
    // than a one-time first-run value — worth it being a comfortable working size.
    , brush_size(70.0f), brush_strength(0.5f), brush_hardness(0.5f), brush_spacing(0.25f)
    , per_brush{}
    , active_device(InputDevice::MOUSE)
    , settings_menu_open(false)
    , help_popup_open(false)
    , help_seen(false)
    , slider_mode(SliderMode::NONE)
    , slider_start_x(0), slider_start_y(0), slider_start_value(0), slider_accum(0)
    , slider_slot(BrushType::DRAW)
    , toolbar_visible(true)
    , sculpting(false), on_model(false)
    , drag_mode(DragMode::NONE)
    , quit_requested(false)
    , export_dialog_active(false)
    , import_dialog_active(false)
    , import_append(false)
    , save_requested(false)
    , save_as_requested(false)
    , save_incremental_requested(false)
    , save_dialog_active(false)
    , drop_confirm_pending(false)
    , drop_open_requested(false)
    , notification()
    , notification_timer(0.0f)
    , focus_requested(false)
    , snap_view_requested(SnapView::NONE)
    , undo_requested(false)
    , redo_requested(false)
    , fullscreen_toggle_requested(false)
    , is_fullscreen(false)
    , cursor_nx(0), cursor_ny(0), cursor_nz(1.0f)
    , mesh_locked(false)
    , mirror_x(true)
    , mirror_topological(false)
    , autosmooth(false)
    , speed_gain(0.0f)
    , max_effect(1.0f)          // the mouse lands at MOUSE_EFFECT_HOLDBACK of it
    , fast_normals(false)
    , current_lod(0)
    , subdiv_level(4)
    , level_switch_delta(0)
    , debug_multires_requested(false)
    , debug_stride_cycle_requested(false)
    , debug_pick_vertex_requested(false)
    , show_debug_mesh(false)
    , project_requested(false)
    , remesh_requested(false)
    , remesh_in_progress(false)
    , remesh_confirm_pending(false)
    , voxel_merge_requested(false)
    , voxel_merge_in_progress(false)
    , voxel_merge_confirm_pending(false)
    , voxel_merge_mirror(false)
    , voxel_merge_surface_nets(false)
    , voxel_merge_subtract(false)
    , voxel_merge_adaptive(true)
    , voxel_merge_resolution(128)
    , mask_invert_requested(false)
    , mask_clear_requested(false)
    , interaction_mode(InteractionMode::EDIT)
    , insert_shape(InsertShape::SPHERE)
    , sphere_kind(SphereKind::ICO)
    , delete_mesh_requested(false)
    , enter_pressed(false)
    , key_y_pressed(false)
    , key_n_pressed(false)
{
    for (int i = 0; i < (int)BrushType::COUNT; i++) {
        per_brush[i].strength = brush_strength;
        per_brush[i].hardness = brush_hardness;
        per_brush[i].spacing  = brush_spacing;
    }
    seed_brush_sizes();
    per_brush[(int)BrushType::MASK].strength = 1.0f;      // 100% strength
    per_brush[(int)BrushType::MASK].hardness = 0.64f;     // 64% hardness
    per_brush[(int)BrushType::PAINT].strength = 0.5f;     // soft build-up by default
    per_brush[(int)BrushType::PAINT].hardness = 0.5f;
    per_brush[(int)BrushType::BUCKET].strength = 1.0f;    // a fill replaces what's there
    per_brush[(int)BrushType::BUCKET].hardness = 0.75f;   // hardness = edge on the mask: a short fade
    // Clay's hardness is the square stamp's edge feather (clay_square in
    // draw_accum): 1 = crisp chisel rim, lower melts the rim toward the centre.
    // 0.3 = generous feather by default (user-tuned; crisper felt jittery).
    per_brush[(int)BrushType::CLAY].strength = 0.6f;
    per_brush[(int)BrushType::CLAY].hardness = 0.3f;
    // Tight spacing so the raking square turns smoothly through curves: at the
    // default 0.25 the between-dab angle steps are big enough that dabs read as
    // separate stamps; 0.10 stamps the in-between angles.
    per_brush[(int)BrushType::CLAY].spacing = 0.10f;
    per_brush[(int)BrushType::POSE].spacing = 1.0f;   // its weight colours, shown in full
    // Stipple lays separate stamps, not a bead: spaced a radius apart so a drag
    // speckles instead of ploughing a trench. Strength is per stamp (the dab loop
    // doesn't density-compensate it), so a little under Draw's default.
    per_brush[(int)BrushType::STIPPLE].spacing  = 1.0f;
    per_brush[(int)BrushType::STIPPLE].strength = 0.4f;
    per_brush[(int)BrushType::STIPPLE].hardness = 0.5f;
    // Paint Stipple: same spacing reasoning; full opacity so a freckle reads at a tap.
    per_brush[(int)BrushType::PAINT_STIPPLE].spacing  = 1.0f;
    per_brush[(int)BrushType::PAINT_STIPPLE].strength = 1.0f;
    per_brush[(int)BrushType::PAINT_STIPPLE].hardness = 0.5f;
    // Blend: tight spacing so the smear is one continuous drag, not a row of blots.
    per_brush[(int)BrushType::PAINT_BLEND].spacing  = 0.10f;
    per_brush[(int)BrushType::PAINT_BLEND].strength = 0.6f;
    per_brush[(int)BrushType::PAINT_BLEND].hardness = 0.3f;

    drop_path[0] = '\0';
    paint_color[0] = 0.85f; paint_color[1] = 0.25f; paint_color[2] = 0.30f;      // warm red
    paint_color_alt[0] = 0.25f; paint_color_alt[1] = 0.45f; paint_color_alt[2] = 0.85f; // cool blue
    paint_visible = true;
    color_pick_active = false;
    color_pick_click = false;
    color_pick_dragging = false;
    color_pick_have = false;
    paint_mode = false;
    bucket_active = false;
    paint_stipple_active = false;
    paint_blend_active = false;
    bucket_click = false;
    bucket_erase = false;
    fill_pattern = kFillSolid;
    fill_angle = 0.0f;
    bucket_paint_walls = true;
    bucket_dragging = false;
    bucket_ax = bucket_ay = bucket_bx = bucket_by = 0.0f;

    for (int i = 0; i < (int)KeyAction::COUNT; i++) keybinds[i] = kKeyActions[i].def;
}

void InputState::seed_brush_sizes() {
    for (int i = 0; i < (int)BrushType::COUNT; i++) brush_size_of[i] = brush_size;
}

void InputState::switch_brush(BrushType to) {
    if (to != BrushType::PAINT) { color_pick_active = false; bucket_active = false; paint_stipple_active = false; paint_blend_active = false; }
    if (to == BrushType::PAINT) paint_mode = true;
    else if (to != BrushType::MASK) paint_mode = false;
    if (to == current_brush) return;
    // Nothing to save on the way out: per_brush[] and brush_size_of[] are written at
    // the point of edit, so they are already current. This used to copy the live
    // fields into the OUTGOING brush's slot, which is fine only while the mirror is
    // guaranteed to be aimed at that slot — and it is not, because a held Shift aims
    // it at Smooth. Switching brushes mid-Shift therefore stamped Smooth's feel onto
    // whatever you were leaving. See CHANGES 2026-08-23.
    current_brush = to;
    sync_live_settings();
}

// Which per_brush slot the mirror reflects — and the single definition of "the brush
// under your hand". The HUD reads the mirror, the sliders drag it, and the dab loop
// reads per_brush[] directly, so all three have to name the same slot or you end up
// tuning one brush while sculpting with another.
//
// Transient shift-smooth COUNTS, and that is the fix. The dab loop has always treated a
// merely-held Shift as Smooth (see is_smooth in main.cpp); this used to key off
// smooth_locked alone, so with Shift down the mirror kept showing the underlying brush
// while the stroke used Smooth's numbers. Dragging a slider in that state wrote the
// value you were watching into the underlying brush's slot, silently — which is how
// Clay ended up holding a spacing nobody set on it.
BrushType InputState::live_brush_slot() const {
    if (is_smooth_active() || current_brush == BrushType::SMOOTH) return BrushType::SMOOTH;
    if (current_brush == BrushType::PAINT && bucket_active) return BrushType::BUCKET;
    if (current_brush == BrushType::PAINT && paint_stipple_active) return BrushType::PAINT_STIPPLE;
    if (current_brush == BrushType::PAINT && paint_blend_active) return BrushType::PAINT_BLEND;
    return current_brush;
}

BrushType InputState::size_slot() const {
    BrushType b = live_brush_slot();
    return (b == BrushType::SMOOTH) ? BrushType::DRAW : b;
}

// Re-aim the mirror. Idempotent and cheap (three floats), so it can be called from the
// top of every frame — which is what makes the invariant hold across Shift going down
// or up between frames, an edge no key handler observes.
void InputState::sync_live_settings() {
    const BrushSettings& b = per_brush[(int)live_brush_slot()];
    brush_strength = b.strength;
    brush_hardness = b.hardness;
    brush_spacing  = b.spacing;
    // Size is only mirrored when the per-brush toggle is on; off, one shared size is
    // the whole point. The stash is still kept current at the point of edit either way,
    // so flipping the toggle mid-session starts from the sizes you were actually using.
    if (per_brush_sizes && brush_size != brush_size_of[(int)size_slot()]) {
        brush_size = brush_size_of[(int)size_slot()];
        size_writer = "per-brush mirror";
    }
}

void InputState::enter_paint_mode() {
    interaction_mode = InteractionMode::EDIT;
    clear_smooth_lock();
    switch_brush(BrushType::PAINT);
    paint_mode = true;
    bucket_active = false;
    paint_stipple_active = false;
    paint_blend_active = false;
    color_pick_active = false;
    subtract_locked = false;
}

void InputState::enter_retopo_mode() {
    interaction_mode = InteractionMode::RETOPO;
    uv_mode = false;
    clear_smooth_lock();
    bucket_active = false;
    paint_stipple_active = false;
    paint_blend_active = false;
    color_pick_active = false;
}

void InputState::enter_uv_mode() {
    enter_retopo_mode();
    uv_mode = true;
}

void InputState::enter_sculpt_mode() {
    interaction_mode = InteractionMode::EDIT;
    paint_mode = false;
    if (current_brush == BrushType::PAINT) {
        clear_smooth_lock();
        switch_brush(BrushType::DRAW);
    }
}

void InputState::enter_object_mode() {
    interaction_mode = InteractionMode::SELECT;
    object_tool = ObjectTool::SELECT;
    color_pick_active = false;
}

void InputState::clear_smooth_lock() {
    if (!smooth_locked) return;
    smooth_locked = false;
    sync_live_settings();
}

void InputState::begin_frame() {
    // Re-aim the settings mirror before anything reads it. Shift going down or up is
    // what makes live_brush_slot() move, and no handler runs on that transition, so
    // this is the only place the invariant can be restored. Skipped mid-drag: a slider
    // owns the live value while it is being dragged and writes through to its latched
    // slot itself.
    if (slider_mode == SliderMode::NONE) sync_live_settings();

    // One-shot event flags are cleared in end_frame, NOT here. On the web,
    // GLFW callbacks fire from DOM handlers *between* rAF frames (glfwPollEvents
    // is a no-op), so a top-of-frame clear would eat every press/keydown before
    // any consumer ran — this is what killed insert-mesh placement and its Y/N
    // prompt in the browser build. Clearing at end-of-frame is correct on both
    // targets: native events land mid-frame via glfwPollEvents, web events land
    // between frames; either way they're set after the previous clear and read
    // before the next one.
}

void InputState::push_path(double x, double y) {
    const float fx = (float)x, fy = (float)y;
    if (path_n > 0 && path_x[path_n - 1] == fx && path_y[path_n - 1] == fy) return;
    // Full (a very long frame): keep the newest endpoint current rather than drop it.
    // Losing samples mid-path only straightens that stretch of the stroke.
    if (path_n == kPathMax) path_n--;
    path_x[path_n] = fx;
    path_y[path_n] = fy;
    path_n++;
}

void InputState::end_frame() {
    prev_mouse_x = mouse_x;
    prev_mouse_y = mouse_y;
    path_n = 0;
    mouse1_just_pressed = false;
    mouse1_just_released = false;
    mouse2_just_released = false;
    release_tail = false;
    enter_pressed = false;
    key_y_pressed = false;
    key_n_pressed = false;
    debug_stride_cycle_requested = false;
    debug_pick_vertex_requested  = false;
    color_pick_click = false;
    bucket_click = false;
}

bool InputState::is_smooth_active() const {
    return smooth_locked || (shift_held && !ctrl_held);
}

bool InputState::is_subtract_active() const {
    return subtract_locked || (ctrl_held && !shift_held);
}

const char* InputState::brush_name() const {
    if (is_smooth_active()) return "Smooth";
    switch (current_brush) {
        case BrushType::DRAW:   return is_subtract_active() ? "Draw (-)"   : "Draw";
        case BrushType::CLAY:   return is_subtract_active() ? "Clay (-)"   : "Clay";
        case BrushType::INFLATE:return is_subtract_active() ? "Inflate (-)": "Inflate";
        case BrushType::CREASE: return is_subtract_active() ? "Crease (-)" : "Crease";
        case BrushType::PINCH:  return is_subtract_active() ? "Pinch (-)"  : "Pinch";
        case BrushType::MOVE:   return "Move";
        case BrushType::LIMB:   return "Limb";
        case BrushType::POSE:   return "Pose";
        case BrushType::CLIP:   return "Clip";
        case BrushType::STIPPLE:return is_subtract_active() ? "Stipple (-)": "Stipple";
        case BrushType::SMOOTH: return "Smooth";
        case BrushType::MASK:   return "Mask";
        case BrushType::PAINT:  return bucket_active ? (is_subtract_active() ? "Fill (erase)" : "Fill")
                                     : paint_stipple_active ? (is_subtract_active() ? "Stipple (erase)" : "Stipple")
                                     : paint_blend_active ? "Blend"
                                                     : "Paint";
        default: return "Unknown";
    }
}

// ---- GLFW Callbacks ----

static InputState* g_input = nullptr;

const char* live_key_label(KeyAction a) { return g_input ? g_input->key_label(a) : "?"; }
static double g_last_shift_time = 0;
static double g_last_ctrl_time = 0;
static int g_shift_tap_count = 0;
static int g_ctrl_tap_count = 0;

static double g_slider_last_raw_x = 0;
static unsigned long g_slider_prox_seen = 0;   // Win32: WinTab proximity edges seen by the drag
// GLFW's virtual position when the drag began. A pen drives a slider through a replay
// (tablet.cpp) without ever moving it, so an unchanged value at release means the pen,
// not the mouse, did the drag.
static double g_slider_begin_vx = 0, g_slider_begin_vy = 0;
#if defined(_WIN32)
// A slider key went down this poll; the capture waits for input_slider_capture_tick.
static bool g_slider_capture_pending = false;
#endif
#if !defined(__EMSCRIPTEN__)
// Set at a slider release: the next pointer report is checked against the drag start.
static bool g_slider_check_return = false;
#if defined(_WIN32)
// TEMPORARY slider-return probe (see end_slider_drag). Just GetCursorPos, declared by
// hand: <windows.h> here would drag its macros (DELETE, near, ...) over the key tables.
struct tagPOINT { long x; long y; };
typedef tagPOINT POINT;
extern "C" __declspec(dllimport) int __stdcall GetCursorPos(POINT*);
// TEMPORARY (pen side buttons): the extra info of the mouse message being handled. Pen
// and touch emulated clicks carry a signature in the top 24 bits (0xFF515700).
extern "C" __declspec(dllimport) long long __stdcall GetMessageExtraInfo(void);
static double g_slider_probe_t0 = 0.0;
static bool   g_slider_probe_watch = false;   // release .. first report after rest
static long   g_slider_probe_osx = 0, g_slider_probe_osy = 0;
#endif
#endif

// ---- Relative pen, native Windows ----
//
// The web build's relative pen (web_bridge.cpp) in the desktop exe. The driver stays in
// Pen (absolute) mode, the OS pointer sits under the tip, hidden, and each of its moves
// becomes a step of Chisel's own cursor (g_rel_vx/vy), which is what mouse_x/y, the path
// and ImGui then see. The cursor stays put and only the baseline moves (a re-anchor) on
// the first report after WinTab says the pen entered or left range. Leaving counts too,
// so the return re-anchors even if its own proximity message lands after the move.
//
// Nothing here goes by the clock. The first version re-anchored after 100 ms of silence
// plus a 40 px hop, and for 40 ms after every re-anchor, both timed when the report was
// handled. On a heavy mesh a frame is longer than that, so every fast frame of a stroke
// read as a lift: the cursor dropped that motion (a spiral came out in straight chords)
// and the path rebuilt from the pointer history threw dabs off the line (2026-11-13).
// On while the setting is on and the pen is driving or in range. When that ends (the
// mouse takes over with the pen away) the OS pointer is put on Chisel's cursor, so the
// mouse carries on from where the user was looking.
#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
static double g_rel_vx = 0.0, g_rel_vy = 0.0;   // Chisel's cursor
static double g_rel_px = 0.0, g_rel_py = 0.0;   // the last OS pointer report
static bool   g_rel_fresh = true;
static bool   g_rel_on = false;                 // the relative pen owns the cursor
static unsigned long g_rel_prox_seen = 0;

static bool relpen_wanted() {
    if (!g_input || !g_input->relative_pen) return false;
    return g_input->active_device == InputDevice::TABLET || tablet_live_proximity() == 1;
}

// One OS pointer report. Returns false when the relative pen isn't driving (x, y are
// used as they are); otherwise x, y come back as Chisel's cursor.
static bool relpen_step(GLFWwindow* w, double& x, double& y, bool hold) {
    if (!relpen_wanted()) return false;
    if (!g_rel_on) { g_rel_on = true; g_rel_fresh = true; }
    const unsigned long prox = tablet_live_proximity_changes();
    if (prox != g_rel_prox_seen) { g_rel_prox_seen = prox; g_rel_fresh = true; }
    if (g_rel_fresh) {
        // Carry on from wherever the cursor is (the mouse's spot, if it was last).
        g_rel_fresh = false;
        g_rel_vx = g_input->mouse_x;
        g_rel_vy = g_input->mouse_y;
        // TEMPORARY relative-pen diagnostics.
        std::printf("[relpen] t=%.3f re-anchor: tip %.0f,%.0f (was %.0f,%.0f) cursor stays "
                    "%.0f,%.0f, proximity %d\n", glfwGetTime(), x, y, g_rel_px, g_rel_py,
                    g_rel_vx, g_rel_vy, tablet_live_proximity());
        std::fflush(stdout);
    } else if (!hold) {
        int ww = 0, wh = 0;
        if (w) glfwGetWindowSize(w, &ww, &wh);
        const double gain = (double)g_input->pen_sensitivity;
        g_rel_vx += (x - g_rel_px) * gain;
        g_rel_vy += (y - g_rel_py) * gain;
        if (ww > 0) g_rel_vx = std::max(0.0, std::min((double)ww - 1.0, g_rel_vx));
        if (wh > 0) g_rel_vy = std::max(0.0, std::min((double)wh - 1.0, g_rel_vy));
    }
    g_rel_px = x;
    g_rel_py = y;
    x = g_rel_vx;
    y = g_rel_vy;
    return true;
}

// Once a frame from main, after the device arbiter. Hands the cursor back to the mouse
// when the relative pen stops driving, and says whether it is driving (relpen_live).
void input_relpen_frame(GLFWwindow* w) {
    if (!g_input) return;
    const bool want = relpen_wanted();
    if (g_rel_on && !want) {
        g_rel_on = false;
        if (w && g_input->slider_mode == InputState::SliderMode::NONE)
            glfwSetCursorPos(w, g_input->mouse_x, g_input->mouse_y);
    }
    g_input->relpen_live = want && g_rel_on;
}

// The relative pen owns the cursor: mouse_x/y is Chisel's cursor, not the OS pointer.
// main.cpp's path builders ask (MouseHistory must stay out, PenPath applies the gain).
bool input_relpen_on() { return g_rel_on; }
#else
void input_relpen_frame(GLFWwindow*) {}
#endif

// TEMPORARY, once a frame from main: while the pointer is quiet after a slider release,
// log the OS cursor if it moves WITHOUT a GLFW report (the 8 px "let go, wait, move" jump).
void input_slider_probe_tick() {
#if defined(_WIN32)
    if (!g_slider_probe_watch) return;
    POINT os = {};
    GetCursorPos(&os);
    if (os.x != g_slider_probe_osx || os.y != g_slider_probe_osy) {
        std::printf("[slider-probe] frame +%.0f ms: os(screen) %ld,%ld (was %ld,%ld)\n",
                    (glfwGetTime() - g_slider_probe_t0) * 1000.0, os.x, os.y,
                    g_slider_probe_osx, g_slider_probe_osy);
        std::fflush(stdout);
        g_slider_probe_osx = os.x;
        g_slider_probe_osy = os.y;
    }
#endif
}
static GLFWwindow* g_window = nullptr;

// Slider drag: accumulate a horizontal delta into the active slider, clamped so
// the accumulator doesn't overshoot the value range. Fed from the GLFW cursor
// callback natively, from the DOM pointermove listener (movementX) on web.
static float slider_speed_now();   // the mouse's or the absolute pen's (see below)
static void apply_slider_delta(float dx) {
    g_input->slider_accum += dx * slider_speed_now();

    switch (g_input->slider_mode) {
            case InputState::SliderMode::SIZE: {
                float scaled = g_input->slider_accum * 0.4f;
                float min_val = 5.0f - g_input->slider_start_value;
                float max_val = 500.0f - g_input->slider_start_value;
                scaled = std::max(min_val, std::min(max_val, scaled));
                g_input->slider_accum = scaled / 0.4f;
                g_input->brush_size = g_input->slider_start_value + scaled;
                g_input->size_writer = "S drag";
                break;
            }
            case InputState::SliderMode::STRENGTH: {
                float delta = g_input->slider_accum * 0.001f;
                float min_delta = 0.01f - g_input->slider_start_value;
                float max_delta = 1.0f - g_input->slider_start_value;
                delta = std::max(min_delta, std::min(max_delta, delta));
                g_input->slider_accum = delta / 0.001f;
                g_input->brush_strength = g_input->slider_start_value + delta;
                break;
            }
            case InputState::SliderMode::HARDNESS: {
                float delta = g_input->slider_accum * 0.001f;
                float min_delta = 0.01f - g_input->slider_start_value;
                float max_delta = 1.0f - g_input->slider_start_value;
                delta = std::max(min_delta, std::min(max_delta, delta));
                g_input->slider_accum = delta / 0.001f;
                g_input->brush_hardness = g_input->slider_start_value + delta;
                break;
            }
            case InputState::SliderMode::SPACING: {
                float delta = g_input->slider_accum * 0.001f;
                // Ceiling is per-brush: clay's raking square needs overlapping dabs
                // and breaks up into a stamp lattice above 0.15 (see max_spacing_for).
                float min_delta = min_spacing_for(g_input->slider_slot) - g_input->slider_start_value;
                float max_delta = max_spacing_for(g_input->slider_slot)
                                - g_input->slider_start_value;
                delta = std::max(min_delta, std::min(max_delta, delta));
                g_input->slider_accum = delta / 0.001f;
                g_input->brush_spacing = g_input->slider_start_value + delta;
                break;
            }
            // Stepped: a ring per 40 px, a tenth of density per 50 px.
            case InputState::SliderMode::RINGS: {
                const float lo = (1.0f - g_input->slider_start_value) * 40.0f;
                const float hi = (8.0f - g_input->slider_start_value) * 40.0f;
                g_input->slider_accum = std::max(lo, std::min(hi, g_input->slider_accum));
                g_input->retopo_rings = (int)std::lround(g_input->slider_start_value + g_input->slider_accum / 40.0f);
                break;
            }
            case InputState::SliderMode::DENSITY: {
                const float lo = (0.1f - g_input->slider_start_value) * 500.0f;
                const float hi = (2.0f - g_input->slider_start_value) * 500.0f;
                g_input->slider_accum = std::max(lo, std::min(hi, g_input->slider_accum));
                g_input->retopo_density =
                    std::round((g_input->slider_start_value + g_input->slider_accum / 500.0f) * 10.0f) / 10.0f;
                break;
            }
            default: break;
    }
    // Write through to the latched slot — per_brush[] is the truth, the live fields are
    // only the thing being dragged. slider_slot, not a fresh live_brush_slot(): see the
    // field's comment for why letting go of Shift mid-drag must not change the target.
    // Only the field being dragged. A brush key pressed mid-drag re-aims the live
    // mirror at the new brush, so writing all three would stamp its strength,
    // hardness and spacing onto the brush the drag started on.
    const int save_brush = (int)g_input->slider_slot;
    switch (g_input->slider_mode) {
        case InputState::SliderMode::STRENGTH: g_input->per_brush[save_brush].strength = g_input->brush_strength; break;
        case InputState::SliderMode::HARDNESS: g_input->per_brush[save_brush].hardness = g_input->brush_hardness; break;
        case InputState::SliderMode::SPACING:  g_input->per_brush[save_brush].spacing  = g_input->brush_spacing;  break;
        default: break;
    }
    if (g_input->slider_mode != InputState::SliderMode::SIZE) return;
    // Size lives outside BrushSettings but stashes the same way, and the SIZE drag used
    // to update only the live value — so with per-brush sizes on, every resize was
    // reverted by the next brush switch. Smooth folds onto Draw here for the same
    // reason it does in size_slot(): writing Smooth's own slot would be read back from
    // Draw's, and a size drag with Shift held would vanish on release.
    const int size_brush = (save_brush == (int)BrushType::SMOOTH)
                         ? (int)BrushType::DRAW : save_brush;
    g_input->brush_size_of[size_brush] = g_input->brush_size;
    // Don't update mouse_x/y — keep cursor visually locked
}

// [ and ]: the size step, a share of the current size (see KeyAction::SIZE_DOWN).
static float size_key_step(float size) { return std::max(1.0f, size * 0.08f) * (5.0f / 3.0f); }

// Q / E while a slider key (S, W, A, ...) is held: step that slider's value the way [ and ]
// step the size, 60% further. A share of the current value, as there: strength and
// hardness span two decades like size does (hardness defaults to 0.023). It goes through
// apply_slider_delta, so the clamps and the per-brush write-through are the drag's own,
// and the drag carries on from the new value.
static void slider_key_step(int dir) {
    float cur = 0.0f, rate = 0.0f, lo = 0.0f;   // value, value per accum unit, smallest step
    switch (g_input->slider_mode) {
        case InputState::SliderMode::SIZE:     cur = g_input->brush_size;     rate = 0.4f;   lo = 1.0f;  break;
        case InputState::SliderMode::STRENGTH: cur = g_input->brush_strength; rate = 0.001f; lo = 0.01f; break;
        case InputState::SliderMode::HARDNESS: cur = g_input->brush_hardness; rate = 0.001f; lo = 0.01f; break;
        case InputState::SliderMode::SPACING:  cur = g_input->brush_spacing;  rate = 0.001f; lo = 0.01f; break;
        case InputState::SliderMode::RINGS:    // stepped: one ring, one tenth of density
            apply_slider_delta(dir * 40.0f / slider_speed_now());  return;
        case InputState::SliderMode::DENSITY:
            apply_slider_delta(dir * 50.0f / slider_speed_now());  return;
        default: return;
    }
    const float step = g_input->slider_mode == InputState::SliderMode::SIZE
                     ? size_key_step(cur) * 1.6f
                     : std::max(lo, cur * 0.08f * (5.0f / 3.0f)) * 1.6f;
    apply_slider_delta(dir * step / rate / slider_speed_now());
}

// Grab/release the browser pointer lock for the slider drag: the OS cursor stays
// frozen at the grab point (and Chrome restores it there on release) while
// pointermove keeps delivering movementX. No-op if the browser refuses the lock —
// the DOM movementX feed still works, only the visible cursor wanders.
#if defined(__EMSCRIPTEN__)
static void web_pointer_lock(bool grab) {
    // A relative pen needs no lock: the shell owns its cursor, which simply stays put for
    // the drag. A pen under a browser lock sends jumpy deltas anyway.
    if (grab && g_input && g_input->relpen_live && g_input->relative_pen) return;
    // Not in Firefox on desktop Linux. Its lock doesn't hold the pointer there (it is
    // somewhere else on release), and its movementX under the lock alternates the real
    // step with the pointer's distance from the grab point (-1, +153, -1, +152, ...),
    // which slammed every slider to its ends. Unlocked, the shell feeds the clientX
    // step instead, which is exact. Chromium on the same desktop locks properly.
    // Newer browsers answer with a promise; a refusal is otherwise silent.
    // Nor does a plain (absolute) pen: the same jumpy deltas made the S/W/A/E drags
    // unusable with a pen in the browser (user report 2026-11-15, Windows). Unlocked, the
    // shell feeds the pen's clientX steps. The pen's own pointer wanders during the drag.
    if (grab) EM_ASM({
        if (Module.chiselPenDrives) return;
        var ua = navigator.userAgent;
        if (ua.indexOf('Firefox') >= 0 && ua.indexOf('Linux') >= 0 && ua.indexOf('Android') < 0) return;
        if (!Module.canvas.requestPointerLock) return;
        var p = Module.canvas.requestPointerLock();
        if (p && p.catch) p.catch(function(err) {
            console.log('[slider] pointer lock refused: ' + err.name + ': ' + err.message);
        });
    });
    else      EM_ASM({ if (document.exitPointerLock) document.exitPointerLock(); });
}
#else
static void web_pointer_lock(bool) {}
#endif

// ---- Slider drag pointer capture ----
//
// A pen in absolute mode (the tablet driver's normal mode, Chisel's Relative pen off) is
// the exception to all of this: its cursor sits under the tip and can't be held, so
// holding the ring on the grab point only made it jump to the tip on release (50-240 px,
// 2026-11-16). Its drag moves the ring with the tip instead (mouse_x/y follow it, so the
// ring also tilts with the surface it is over) while the value changes, and on release
// the ring is already where the next stroke lands. The readout stays on the grab point.
// A relative pen (Chisel's own, or the tablet plugin's cursor lock) still holds still.
static bool g_slider_pen_abs = false;
static bool slider_pen_follows();   // g_slider_pen_abs, unless the plugin's lock holds it
// For app_render.cpp: draw the ring at mouse_x/y, not the grab point.
bool input_slider_ring_follows() {
    return g_input && g_input->slider_mode != InputState::SliderMode::NONE && slider_pen_follows();
}
//
// A slider is a RELATIVE drag: only horizontal motion matters, and the pointer belongs
// back where it started when you let go.
//
// Wayland refuses glfwSetCursorPos outright unless the cursor is disabled — GLFW 3.5's
// own header says it "will only work when the cursor mode is GLFW_CURSOR_DISABLED,
// otherwise it will emit GLFW_FEATURE_UNAVAILABLE". So the warp-back on release
// silently did nothing there, while the bookkeeping underneath it ran anyway: the real
// pointer stayed where the drag ended and Chisel believed it was back at the start, so
// the ring and the cursor disagreed until the next mouse move. X11 has no such rule,
// which is why this went unnoticed.
//
// Capturing is the right mode regardless: the pointer is locked, so a drag is no longer
// bounded by the screen edge, and it is exactly what the web build already does with
// requestPointerLock. Raw motion is deliberately NOT enabled — it bypasses the OS
// pointer acceleration curve and would change the feel of every slider.
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
// An X11 window on a Wayland desktop (XWayland: the AppImage with --x11, or GLFW 3.3)
// with a pen driving. The compositor can lock a mouse for XWayland but not a tablet
// tool, so the capture below fails the same way as on Windows: GLFW parks its cursor at
// the window centre, the pen puts it straight back under the tip, and every move reads
// as the whole offset from the centre (size 70 -> 499.6 in one drag, 2026-11-15). Real
// X11 can warp a pen and keeps the capture.
static bool g_slider_pen_hidden = false;   // this drag only hid the cursor

// The pen's cursor lock, from the OTD "Relative Pen Mode" plugin: while held, the plugin
// freezes the pen's cursor and sends its motion here, so the cursor stays on the grab
// point and the drag isn't stopped by the screen edge. The native-Wayland pen has its
// own client for the same socket (tablet.cpp, where the contract is described); this one
// serves the X11 window. No plugin = no socket = the hidden-cursor drag alone.
enum class XLock { NONE, REQUESTED, HELD, RELEASING };
static int   g_xlock_fd = -1;
static XLock g_xlock    = XLock::NONE;

static void xlock_close() {
    if (g_xlock_fd >= 0) close(g_xlock_fd);
    g_xlock_fd = -1;
    g_xlock = XLock::NONE;
}
static bool xlock_send(const char* msg) {
    if (g_xlock_fd < 0) return false;
    if (send(g_xlock_fd, msg, std::strlen(msg), MSG_NOSIGNAL) < 0) { xlock_close(); return false; }
    return true;
}
// Connected at the first pen drag and kept open, as the contract asks.
static bool xlock_connect() {
    if (g_xlock_fd >= 0) return true;
    const char* dir = std::getenv("XDG_RUNTIME_DIR");
    if (!dir) return false;
    sockaddr_un addr = {};
    addr.sun_family = AF_UNIX;
    if (std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/otd-relative-pen.sock", dir)
        >= (int)sizeof(addr.sun_path)) return false;
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return false;
    if (connect(fd, (sockaddr*)&addr, sizeof(addr)) != 0) { close(fd); return false; }
    g_xlock_fd = fd;
    return true;
}
static void xlock_begin() {
    if (g_xlock == XLock::NONE && xlock_connect() && xlock_send("lock"))
        g_xlock = XLock::REQUESTED;
}
static void xlock_end() {
    if (g_xlock == XLock::REQUESTED || g_xlock == XLock::HELD) {
        if (xlock_send("unlock")) g_xlock = XLock::RELEASING;
    }
}
static bool xwayland_pen_driving() {
#if GLFW_VERSION_MAJOR > 3 || GLFW_VERSION_MINOR >= 4
    if (glfwGetPlatform() != GLFW_PLATFORM_X11) return false;
#endif
    if (!g_input || g_input->active_device != InputDevice::TABLET) return false;
    const char* wd = std::getenv("WAYLAND_DISPLAY");
    const char* st = std::getenv("XDG_SESSION_TYPE");
    return (wd && *wd) || (st && std::strcmp(st, "wayland") == 0);
}
#endif

// While the tablet plugin's lock is asked for or held, the drag is a relative one: the
// cursor stays on the grab point, and so does the ring.
static bool slider_pen_follows() {
    if (!g_slider_pen_abs) return false;
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
    if (g_xlock == XLock::REQUESTED || g_xlock == XLock::HELD) return false;
    if (tablet_pen_cursor_locked()) return false;
#endif
    return true;
}
static float slider_speed_now() {
    return slider_pen_follows() ? g_input->slider_speed_pen : g_input->slider_speed;
}

static void slider_capture(GLFWwindow* w, bool grab) {
#if defined(__EMSCRIPTEN__)
    (void)w;
    web_pointer_lock(grab);
#else
    if (!w) return;
#if defined(_WIN32)
    // A pen in the driver's Pen (absolute) mode can't be captured: GLFW parks the cursor
    // at the window centre and reads each move as an offset from there, but the pen puts
    // it straight back under the tip, so every move read as a leap and the size went to
    // 0 or 100 with nothing between (2026-11-12). With the pen driving, the cursor is only
    // hidden and the drag reads plain position changes, as the web build does. It is
    // bounded by the screen edge, and Mouse mode reads the same way. The mouse keeps the
    // capture.
    if (grab && g_input && g_input->active_device == InputDevice::TABLET) {
        glfwSetInputMode(w, GLFW_CURSOR, GLFW_CURSOR_HIDDEN);
        return;
    }
#elif defined(__linux__)
    // Hidden only: the drag reads plain position changes and stops at the screen edge.
    if (grab && xwayland_pen_driving()) {
        g_slider_pen_hidden = true;
        glfwSetInputMode(w, GLFW_CURSOR, GLFW_CURSOR_HIDDEN);
        xlock_begin();
        return;
    }
#endif
    // Released to HIDDEN, not NORMAL: over the canvas the arrow is hidden anyway, and
    // NORMAL showed it for the frame until app_render hid it again (a flash after every
    // slider drag). Over the UI app_render shows it on the next frame.
    glfwSetInputMode(w, GLFW_CURSOR, grab ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_HIDDEN);
#endif
}

#if !defined(__EMSCRIPTEN__)
static void slider_hint_start();   // see Edge wrap
#endif

static void begin_slider_drag(GLFWwindow* w, InputState::SliderMode mode, float start_value) {
    g_input->slider_mode        = mode;
    g_input->slider_start_x     = g_input->mouse_x;
    g_input->slider_start_y     = g_input->mouse_y;
#if defined(_WIN32)
    // Win32 GLFW remembers the OS cursor position at the moment of capture and puts the
    // cursor back there on release; a glfwSetCursorPos while disabled only moves its
    // virtual cursor. mouse_x can trail the OS cursor by a few px (coalesced moves still
    // queued), so a start taken from it was a spot the pointer never returned to: the
    // ring jumped 2-9 px on the first move after release (2026-11-11, Entry 1a). Start
    // from the position GLFW will restore instead. (Not for a relative pen: its cursor is
    // Chisel's own, the OS pointer is somewhere else, under the tip.)
    if (w && !g_rel_on) {
        double cx = 0.0, cy = 0.0;
        glfwGetCursorPos(w, &cx, &cy);
        g_input->slider_start_x = cx;
        g_input->slider_start_y = cy;
        g_input->mouse_x = g_input->prev_mouse_x = cx;
        g_input->mouse_y = g_input->prev_mouse_y = cy;
    }
#endif
    g_input->slider_start_value = start_value;
    g_input->slider_slot        = g_input->live_brush_slot();
    g_input->slider_accum       = 0;
#if defined(__EMSCRIPTEN__)
    // The shell knows: the last pointer event came from a pen (the browser's pen is absolute).
    g_slider_pen_abs = EM_ASM_INT({ return Module.chiselPenDrives ? 1 : 0; }) != 0
                    && !(g_input->relpen_live && g_input->relative_pen);
#else
    g_slider_pen_abs = g_input->active_device == InputDevice::TABLET
                    && !(g_input->relpen_live && g_input->relative_pen);
#endif
#if defined(__EMSCRIPTEN__)
    EM_ASM({ if (Module.chiselSliderBegin) Module.chiselSliderBegin($0, $1); },
           g_input->mouse_x, g_input->mouse_y);
#endif
#if defined(_WIN32)
    // Not from inside the key callback: see input_slider_capture_tick. Until it runs the
    // cursor is still free and reports window coordinates, which the baseline seeded
    // below (also window coordinates) turns into honest deltas.
    if (w) g_slider_capture_pending = true;
#else
    slider_capture(w, true);
#endif
    // Seed the delta baseline AFTER capturing. Disabling the cursor switches GLFW to an
    // unbounded virtual position that need not start at the window coordinate, so
    // seeding from mouse_x would make the first motion event a jump of whatever the two
    // spaces happen to differ by — a visible lurch on the first pixel of the drag.
    g_slider_last_raw_x = g_input->mouse_x;
#if !defined(__EMSCRIPTEN__)
    if (w) {
        double cx = 0.0, cy = 0.0;
        glfwGetCursorPos(w, &cx, &cy);
        g_slider_last_raw_x = cx;
        g_slider_begin_vx = cx;
        g_slider_begin_vy = cy;
    }
    g_slider_prox_seen = tablet_live_proximity_changes();
    slider_hint_start();
#endif
}

// Win32: the capture a slider key asked for, taken once glfwPollEvents has returned.
//
// GLFW's disabled cursor on Windows parks the pointer at the window centre and reads
// every later WM_MOUSEMOVE as an offset from there. The slider key arrives in the middle
// of a message drain, and if the hand is moving, moves from BEFORE the capture are still
// queued behind it. They carry the old position, so the first one read as "the pointer
// jumped from the centre to where the drag began": the slider leapt by that distance on
// its first event, 100 px for a drag begun 100 px off centre, and never gave it back
// (2026-11-12; scripted, 12 drags of 12 with the mouse moving at key-down, none with it
// still). With the queue drained first there is nothing stale left to misread.
void input_slider_capture_tick(GLFWwindow* w) {
#if defined(_WIN32)
    if (!g_slider_capture_pending) return;
    g_slider_capture_pending = false;
    if (!w || !g_input || g_input->slider_mode == InputState::SliderMode::NONE) return;
    // The hand moved on a little since the key: this is where GLFW will put the pointer
    // back on release, so this is where the drag (and the ring) sits.
    double cx = 0.0, cy = 0.0;
    if (!g_rel_on) {   // a relative pen's drag sits on Chisel's cursor, where it began
        glfwGetCursorPos(w, &cx, &cy);
        g_input->slider_start_x = cx;
        g_input->slider_start_y = cy;
        g_input->mouse_x = g_input->prev_mouse_x = cx;
        g_input->mouse_y = g_input->prev_mouse_y = cy;
    }
    slider_capture(w, true);
    glfwGetCursorPos(w, &cx, &cy);   // now the virtual position
    g_slider_last_raw_x = cx;
    g_slider_begin_vx = cx;
    g_slider_begin_vy = cy;
#else
    (void)w;
#endif
}

// Once a frame from main: drain the pen cursor lock's socket (X11 window, see xlock_*).
// Replies come a few ms after a request; until `locked` the drag moves by the pointer's
// own motion, which the contract allows, and once held the cursor is frozen so that
// motion is zero and the plugin's is the only one counted.
void input_slider_pen_lock_tick() {
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
    char buf[128];
    while (g_xlock_fd >= 0) {
        ssize_t n = recv(g_xlock_fd, buf, sizeof(buf) - 1, MSG_DONTWAIT);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
            xlock_close();   // daemon gone; closing also releases a lock
            return;
        }
        if (n < 0) return;
        buf[n] = 0;
        while (n > 0 && (buf[n - 1] == ' ' || buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
        if (!std::strncmp(buf, "motion ", 7)) {
            // After `unlock` motion is ignored until `unlocked`: it can't belong to a
            // drag that is over.
            if (g_xlock != XLock::HELD || !g_slider_pen_hidden || !g_input ||
                g_input->slider_mode == InputState::SliderMode::NONE) continue;
            apply_slider_delta((float)std::strtod(buf + 7, nullptr));   // x only
        } else if (!std::strcmp(buf, "locked")) {
            if (g_xlock == XLock::REQUESTED) g_xlock = XLock::HELD;
            std::printf("[slider] pen cursor lock (X11 window): locked\n");
            std::fflush(stdout);
        } else if (!std::strncmp(buf, "denied", 6) || !std::strncmp(buf, "unlocked", 8)) {
            g_xlock = XLock::NONE;
            std::printf("[slider] pen cursor lock (X11 window): %s\n", buf);
            std::fflush(stdout);
        }
    }
#endif
}

#if !defined(__EMSCRIPTEN__)
static void slider_return_warp(double x, double y, bool mouse_dragged);   // see Edge wrap
#endif

// warp_back = false is the abandon path (focus loss): hand the cursor back where it
// actually is rather than teleporting it into a window the user has already left.
static void end_slider_drag(GLFWwindow* w, bool warp_back) {
    if (!g_input || g_input->slider_mode == InputState::SliderMode::NONE) return;
#if defined(_WIN32)
    g_slider_capture_pending = false;   // a tap: released before the capture was taken
#endif
    bool mouse_dragged = true;
    const bool follows = slider_pen_follows();   // the ring is under the tip already
#if !defined(__EMSCRIPTEN__)
    if (w) {
        double vx = 0.0, vy = 0.0;
        glfwGetCursorPos(w, &vx, &vy);
        mouse_dragged = (vx != g_slider_begin_vx || vy != g_slider_begin_vy);
    }
#else
    (void)mouse_dragged;
#endif
    if (warp_back) {
        // Order matters. The position has to be set while the cursor is STILL disabled,
        // because that is the only mode Wayland accepts it in — there it records a
        // cursor-position hint on the locked pointer. Releasing the capture below is
        // what actually moves the pointer there. (On web the pointer-lock exit restores
        // the OS cursor to where it was grabbed, which is the same place.)
#if defined(_WIN32)
        // A relative pen's OS pointer stays under the tip; moving it would read as a step.
        // An absolute pen's would only jump straight back under the tip.
        const bool move_os = !g_rel_on && !g_slider_pen_abs;
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
        // A pen under XWayland can't be sent back: it stays under the tip.
        const bool move_os = !g_slider_pen_hidden;
#else
        const bool move_os = true;
#endif
        if (w && move_os) glfwSetCursorPos(w, g_input->slider_start_x, g_input->slider_start_y);
        if (!follows) {
            g_input->mouse_x      = g_input->slider_start_x;
            g_input->mouse_y      = g_input->slider_start_y;
            g_input->prev_mouse_x = g_input->slider_start_x;
            g_input->prev_mouse_y = g_input->slider_start_y;
        }
    }
    g_input->slider_mode = InputState::SliderMode::NONE;
#if defined(__EMSCRIPTEN__)
    // The shell keeps the ring on the grab point from here (see its pointer feed).
    // The abandon path hands over the real position instead.
    EM_ASM({ if (Module.chiselSliderEnd) Module.chiselSliderEnd($0); }, warp_back ? 1 : 0);
#endif
    slider_capture(w, false);
#if defined(_WIN32)
    // Adopt where the pointer really is now that the capture is released (see
    // begin_slider_drag), so the ring and the cursor can't disagree on the next move.
    // A relative pen keeps Chisel's cursor, which is still on the drag start.
    if (w && !g_rel_on) {
        double rx = 0.0, ry = 0.0;
        glfwGetCursorPos(w, &rx, &ry);
        const double off = std::hypot(rx - g_input->slider_start_x, ry - g_input->slider_start_y);
        // TEMPORARY probe: the first move after release lands 4-14 px off the start,
        // mostly left/up, though the pointer IS at the start right here. Log every report
        // for 300 ms after release with the OS cursor beside GLFW's.
        g_slider_probe_t0 = glfwGetTime();
        {
            POINT os = {};
            GetCursorPos(&os);
            g_slider_probe_watch = true;
            g_slider_probe_osx = os.x;
            g_slider_probe_osy = os.y;
            std::printf("[slider-probe] release t=%.3f glfw %.1f,%.1f os(screen) %ld,%ld start %.1f,%.1f\n",
                        g_slider_probe_t0, rx, ry, os.x, os.y,
                        g_input->slider_start_x, g_input->slider_start_y);
            std::fflush(stdout);
        }
        if (warp_back && off > 1.0 && !g_slider_pen_abs) {   // a pen's is under its tip
            std::printf("[slider] release: pointer at (%.0f, %.0f), %.1f px from the drag "
                        "start; adopted\n", rx, ry, off);
            std::fflush(stdout);
        }
        g_input->mouse_x = g_input->prev_mouse_x = rx;
        g_input->mouse_y = g_input->prev_mouse_y = ry;
    }
#endif
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
    if (g_slider_pen_hidden) {
        // The cursor is where the pen took it: adopt that, so the ring and the cursor
        // agree, and skip the return trip and its check below.
        g_slider_pen_hidden = false;
        xlock_end();
        if (w) {
            double rx = 0.0, ry = 0.0;
            glfwGetCursorPos(w, &rx, &ry);
            g_input->mouse_x = g_input->prev_mouse_x = rx;
            g_input->mouse_y = g_input->prev_mouse_y = ry;
        }
        return;
    }
#endif
#if !defined(__EMSCRIPTEN__)
    // An absolute pen's cursor was never held: it is under the tip, and so is the ring.
    // Nothing goes back to the drag start.
    if (g_slider_pen_abs) mouse_dragged = false;
    if (w && warp_back && !g_slider_pen_abs) {
        slider_return_warp(g_input->slider_start_x, g_input->slider_start_y, mouse_dragged);
        g_slider_check_return = true;
    }
    // TEMPORARY, pairs with the trace in begin_slider_drag. If GLFW reports the asked-for
    // position here but the pointer still visibly jumps on the next move, then GLFW's
    // idea of the cursor and the compositor's have diverged — a different bug from the
    // warp being refused outright.
    // A pen can't be warped on Wayland, and it isn't the pointer this checks anyway —
    // after a pen-driven drag the "got" position is just the idle mouse.
#if defined(_WIN32)
    if (g_rel_on) mouse_dragged = false;   // a relative pen's OS pointer is never sent back
#endif
    if (w && warp_back && mouse_dragged) {
        double ax = 0.0, ay = 0.0;
        glfwGetCursorPos(w, &ax, &ay);
        if (std::fabs(ax - g_input->slider_start_x) > 1.0) {
            std::printf("[slider] POINTER DID NOT RETURN: asked (%.1f, %.1f), got "
                        "(%.1f, %.1f). The capture was revoked before release — check "
                        "nothing else is setting GLFW_CURSOR behind the drag's back.\n",
                        g_input->slider_start_x, g_input->slider_start_y, ax, ay);
            std::fflush(stdout);
        }
    }
#endif
}

// ---- Edge wrap ----
//
// A held mouse drag (strokes, Move/Limb, orbit, pan, zoom, object move/scale) that reaches
// the window edge carries on from the opposite edge. The callers skip the frame of the
// jump, so per-frame deltas never see it.
//
// It needs the pointer moved: glfwSetCursorPos on X11 and Windows, the compositor's
// pointer-warp on Wayland (tablet.cpp). Where neither exists — a Wayland compositor
// without the protocol, and every browser — the drag stops at the edge. Capturing the
// pointer to fake it was tried on both: on Wayland the release lost part of every return
// trip, so quick side-by-side strokes crept down the screen; in the browser the pointer
// came back wherever the capture began.
//
// A Wayland warp is asynchronous: motion the compositor sent before it still arrives
// after, at the old edge, and taken at face value it drags the cursor back across the
// window — a stroke drawn edge to edge. So reports are dropped until one lands nearer the
// warp's target than the spot it left. A warp the compositor ignores never lands: after
// kWarpTimeout the reports count again, and two misses in a row turn wrapping off.
static bool   g_warp_pending = false;
static double g_warp_from_x = 0.0, g_warp_from_y = 0.0;
static double g_warp_to_x = 0.0, g_warp_to_y = 0.0;
static double g_warp_time = 0.0;
static int    g_warp_misses = 0;
static bool   g_warp_off = false;
static constexpr double kWarpTimeout = 0.25;
// CHISEL_STROKE_LOG=1: one [stroke] line per left press/release with the cursor
// position, read by tools/stroke-drift-test.py. `g_drag_wraps` = wraps in this drag.
static const bool g_stroke_log = std::getenv("CHISEL_STROKE_LOG") != nullptr;
static int    g_drag_wraps = 0;

#if !defined(__EMSCRIPTEN__)
static bool on_wayland() {
#if GLFW_VERSION_MAJOR > 3 || GLFW_VERSION_MINOR >= 4
    return glfwGetPlatform() == GLFW_PLATFORM_WAYLAND;
#else
    return false;
#endif
}
#endif

bool wrap_cursor(GLFWwindow* window, InputState& input, int win_w, int win_h) {
#if defined(__EMSCRIPTEN__)
    (void)window; (void)input; (void)win_w; (void)win_h;
    return false;
#else
    // A pen maps the tablet onto the screen: it can't travel past the edge and nothing
    // can warp it, so the next sample would just put it back.
    if (input.active_device == InputDevice::TABLET) return false;
    if (g_warp_off || g_warp_pending) return false;
    const bool wayland = on_wayland();
    if (wayland && !wl_pointer_warp_available()) return false;
    double mx = input.mouse_x;
    double my = input.mouse_y;
    bool wrapped = false;
    if (mx <= 0) { mx = win_w - 2; wrapped = true; }
    else if (mx >= win_w - 1) { mx = 1; wrapped = true; }
    if (my <= 0) { my = win_h - 2; wrapped = true; }
    else if (my >= win_h - 1) { my = 1; wrapped = true; }
    if (!wrapped) return false;

    if (wayland) {
        if (!wl_pointer_warp(mx, my)) return false;
        g_warp_pending = true;
        g_warp_from_x = input.mouse_x;
        g_warp_from_y = input.mouse_y;
        g_warp_to_x = mx;
        g_warp_to_y = my;
        g_warp_time = glfwGetTime();
    } else {
        glfwSetCursorPos(window, mx, my);
    }
    g_drag_wraps++;
    input.mouse_x = mx;
    input.prev_mouse_x = mx;
    input.mouse_y = my;
    input.prev_mouse_y = my;
    return true;
#endif
}

// A slider release leaves the pointer where the drag began, which is where the ring
// already is. Releasing the capture alone should do that, but after an orbit wrap a
// slider release sometimes put the pointer back at the edge the wrap left from
// (2026-10-27). So on Wayland it is also warped to the drag start. A wrap still in
// flight is re-aimed at that spot, so its stale reports keep being dropped.
// mouse_dragged is false when a pen drove the slider: the mouse wasn't touched then,
// and a wrap still in flight is the only reason to move it.
#if !defined(__EMSCRIPTEN__)
// The return warp races a stale report too: after the release the compositor sometimes
// sends an old position (the PREVIOUS slider's drag start, to the pixel, 2026-10-27), and
// it can arrive after the warp's own report. So reports far from the drag start are
// dropped until one lands near it, for at most kWarpTimeout.
static bool   g_return_pending = false;
static double g_return_x = 0.0, g_return_y = 0.0;
static double g_return_time = 0.0;
static constexpr double kReturnRadius = 24.0;

// Where the pointer goes when a slider's capture ends is the compositor's call, and
// KWin's answer is "the last spot this window asked a warp to": it keeps every warp's
// target as the surface's lock hint, applied on the next unlock, and never clears it. A
// warp sent after the release is too late on the WebGPU build: its frames queue in the
// compositor (FIFO present), the unlock queues behind them, and a warp that arrives
// while the pointer is still locked moves nothing. So each release jumped to the
// PREVIOUS drag's start, or to the far edge an orbit wrap had left (2026-10-27). GL
// frames don't queue, which is why only one build showed it (2026-11-11, traced).
// So the drag start is asked for up front, right after the capture: the pointer is
// already there, and the frames drawn during the drag carry it in as the hint.
static void slider_hint_start() {
    if (!on_wayland() || !wl_pointer_warp_available()) return;
    // A pen isn't the pointer: warping to the pen's spot would move the idle mouse.
    if (g_input->active_device == InputDevice::TABLET) return;
    wl_pointer_warp(g_input->slider_start_x, g_input->slider_start_y);
}

static void slider_return_warp(double x, double y, bool mouse_dragged) {
    if (!on_wayland() || !wl_pointer_warp_available()) return;
    if (!mouse_dragged && !g_warp_pending) return;
    if (!wl_pointer_warp(x, y)) return;
    g_return_pending = true;
    g_return_x = x;
    g_return_y = y;
    g_return_time = glfwGetTime();
    if (g_warp_pending) {
        g_warp_to_x = x;
        g_warp_to_y = y;
        g_warp_time = glfwGetTime();
    }
}
#endif

#ifndef __EMSCRIPTEN__
// A slider drag holds the pointer captured and hidden. If focus leaves while the key is
// still down the release never arrives, so without this the cursor would stay trapped
// in a window the user has already alt-tabbed away from.
static void window_focus_callback(GLFWwindow* w, int focused) {
    if (focused) return;
    end_slider_drag(w, false);
}
#endif

#ifndef __EMSCRIPTEN__
// The ~ console draws in framebuffer pixels; GLFW reports the cursor in window
// coordinates. They differ on a scaled display, so convert before asking it.
static void console_cursor(GLFWwindow* w, double x, double y, float& fx, float& fy) {
    int ww = 0, wh = 0, fw = 0, fh = 0;
    glfwGetWindowSize(w, &ww, &wh);
    glfwGetFramebufferSize(w, &fw, &fh);
    fx = (float)(ww > 0 ? x * fw / ww : x);
    fy = (float)(wh > 0 ? y * fh / wh : y);
}
#endif

static void cursor_pos_callback(GLFWwindow* w, double x, double y) {
    if (!g_input) return;
    (void)w;

#if defined(__EMSCRIPTEN__)
    // On web we ignore GLFW's pointer coords entirely: it reports them in canvas
    // backing-store space (scaled by canvas.width / boundingRect.width, and it
    // caches a bounding rect that goes stale across a resize), which desyncs from
    // the CSS-pixel space that rendering + picking use → the post-resize cursor
    // offset. Position AND slider deltas are fed instead by chisel_set_pointer(),
    // driven by a DOM pointermove listener that reads a *fresh*
    // getBoundingClientRect (and movementX) every event.
    (void)x; (void)y;
#else
    if (debug_console::selecting()) {
        float fx, fy;
        console_cursor(w, x, y, fx, fy);
        debug_console::mouse_move(fx, fy);
    }
    // Slider drag: accumulate delta, don't update mouse position.
    if (g_input->slider_mode != InputState::SliderMode::NONE) {
#if defined(_WIN32)
        // A relative pen: its cursor holds still, only the baseline follows the tip, so
        // the cursor carries on from the grab point after the drag.
        bool rel = false;
        { double hx = x, hy = y; rel = relpen_step(w, hx, hy, true); }
#endif
        float dx = (float)(x - g_slider_last_raw_x);
        g_slider_last_raw_x = x;
#if defined(_WIN32)
        // A pen lifted and put down elsewhere mid-drag (to reach further): the first
        // report after WinTab says it left or came back carries that whole hop, which
        // is not a drag. It only moves the baseline, relative pen or not. Leaving
        // counts as well as returning, as for the relative pen's re-anchor.
        const unsigned long prox = tablet_live_proximity_changes();
        if (prox != g_slider_prox_seen) {
            g_slider_prox_seen = prox;
            // TEMPORARY log.
            std::printf("[slider] pen lift mid-drag: step %.0f dropped\n", dx);
            std::fflush(stdout);
            dx = 0.0f;
        }
        if (rel) dx *= g_input->pen_sensitivity;   // as on the web and on Linux
#endif
        apply_slider_delta(dx);
        // An absolute pen: the ring goes with the tip (see g_slider_pen_abs). Measured from
        // the drag's start, since a captured cursor reports a virtual position.
        if (slider_pen_follows()) {
            g_input->mouse_x = g_input->prev_mouse_x = g_input->slider_start_x + (x - g_slider_begin_vx);
            g_input->mouse_y = g_input->prev_mouse_y = g_input->slider_start_y + (y - g_slider_begin_vy);
        }
        static const bool s_trace = std::getenv("CHISEL_SLIDER_TRACE") != nullptr;
        if (s_trace) {
            std::printf("[slider-trace] t=%.4f x=%.1f y=%.1f dx=%.1f size=%.2f\n",
                        glfwGetTime(), x, y, dx, g_input->brush_size);
        }
        return;
    }
#if defined(_WIN32)
    if (g_slider_probe_t0 > 0.0) {
        const double dt = glfwGetTime() - g_slider_probe_t0;
        if (dt > 0.3) {
            // Past the window, but this is the first report since the pointer went
            // quiet: the "let go, wait, then move" case (log6, 8 px after 20 s).
            POINT os = {};
            GetCursorPos(&os);
            std::printf("[slider-probe] first report after rest, +%.0f ms: cb %.1f,%.1f "
                        "os(screen) %ld,%ld start %.1f,%.1f\n", dt * 1000.0, x, y, os.x, os.y,
                        g_input->slider_start_x, g_input->slider_start_y);
            std::fflush(stdout);
            g_slider_probe_t0 = 0.0;
            g_slider_probe_watch = false;
        } else {
            POINT os = {};
            GetCursorPos(&os);
            std::printf("[slider-probe] +%.1f ms cb %.1f,%.1f os(screen) %ld,%ld\n",
                        dt * 1000.0, x, y, os.x, os.y);
            std::fflush(stdout);
        }
    }
#endif
    // TEMPORARY (2026-10-27, slider-after-wrap jump): where the pointer first shows up
    // after a slider release. Logged before the wrap filter below, so a stale report it
    // drops is still seen.
    if (g_slider_check_return) {
        g_slider_check_return = false;
        const double off = std::hypot(x - g_input->slider_start_x, y - g_input->slider_start_y);
        if (off > 4.0) {
            std::printf("[slider] after release the pointer reported (%.0f, %.0f), %.0f px "
                        "from the drag start (%.0f, %.0f); wrap in flight %d, from (%.0f, %.0f)\n",
                        x, y, off, g_input->slider_start_x, g_input->slider_start_y,
                        g_warp_pending ? 1 : 0, g_warp_from_x, g_warp_from_y);
            std::fflush(stdout);
        }
    }
    // A slider return warp in flight: drop stale reports (see slider_return_warp).
    if (g_return_pending) {
        const double off = std::hypot(x - g_return_x, y - g_return_y);
        const double age = glfwGetTime() - g_return_time;
        if (off <= kReturnRadius) {
            g_return_pending = false;
        } else if (age > kWarpTimeout) {
            g_return_pending = false;
            std::printf("[slider] return warp to (%.0f, %.0f) never landed, pointer at "
                        "(%.0f, %.0f)\n", g_return_x, g_return_y, x, y);
            std::fflush(stdout);
        } else {
            return;
        }
    }
    // A Wayland edge wrap still in flight: drop the reports from before it (see Edge wrap).
    if (g_warp_pending) {
        const double to   = std::hypot(x - g_warp_to_x, y - g_warp_to_y);
        const double from = std::hypot(x - g_warp_from_x, y - g_warp_from_y);
        if (to < from) {
            g_warp_pending = false;
            g_warp_misses = 0;
        } else if (glfwGetTime() - g_warp_time > kWarpTimeout) {
            g_warp_pending = false;
            std::printf("[wrap] warp to (%.0f, %.0f) never landed, pointer at (%.0f, %.0f)\n",
                        g_warp_to_x, g_warp_to_y, x, y);
            std::fflush(stdout);
            if (++g_warp_misses >= 2) {
                g_warp_off = true;
                std::printf("[wrap] the compositor ignores pointer warps, edge wrap off\n");
                std::fflush(stdout);
            }
        } else {
            return;
        }
    }
#if defined(_WIN32)
    // Relative pen: from here on the position is Chisel's own cursor. ImGui's callback
    // ran before this one with the OS position; the event queued here supersedes it.
    if (relpen_step(w, x, y, false) && ImGui::GetCurrentContext())
        ImGui::GetIO().AddMousePosEvent((float)x, (float)y);
#endif
    g_input->mouse_x = x;
    g_input->mouse_y = y;
    g_input->push_path(x, y);
#endif
}

#if defined(__EMSCRIPTEN__)
// Called from the shell's DOM pointermove/pointerdown listener (see main.cpp) with
// the pointer position already in CSS-pixel space relative to the canvas top-left —
// i.e. the exact space the render surface, pick planes and cursor ring live in —
// plus the event's movementX. Bypasses GLFW's coordinate mangling entirely, so it's
// correct through any resize/DPR.
extern "C" EMSCRIPTEN_KEEPALIVE void chisel_set_pointer(double x, double y, double dx) {
    if (!g_input) return;
    // While a slider drag is active the pointer is locked (or at least visually
    // frozen) — consume only the relative motion, don't move the cached position.
    if (g_input->slider_mode != InputState::SliderMode::NONE) {
        apply_slider_delta((float)dx);
        // An absolute pen: the shell sends the tip's position, and the ring goes with it.
        if (slider_pen_follows()) {
            g_input->mouse_x = g_input->prev_mouse_x = x;
            g_input->mouse_y = g_input->prev_mouse_y = y;
        }
        return;
    }
    g_input->mouse_x = x;
    g_input->mouse_y = y;
    g_input->push_path(x, y);
    // Feed ImGui the same CSS-pixel position through its own backend entry point.
    // Its GLFW cursor callback was taken back (input_web_take_cursor_callback), so
    // this is the only position source it sees — toolbar/dialog hit-testing stays
    // aligned with the real pointer instead of GLFW's desynced coords.
    if (g_window && ImGui::GetCurrentContext())
        ImGui_ImplGlfw_CursorPosCallback(g_window, x, y);
}

// The browser batches pointer moves to one event per frame; getCoalescedEvents()
// hands back the positions it merged. The shell feeds all but the last through here —
// path only, no ImGui, no slider delta — and the last through chisel_set_pointer.
// Relative pen, asked by the shell on every pen event: the step gain, 0 when it's off.
extern "C" EMSCRIPTEN_KEEPALIVE double chisel_relpen_gain() {
    return (g_input && g_input->relative_pen) ? (double)g_input->pen_sensitivity : 0.0;
}
// The shell, when the device behind the pointer changes (relative pen vs anything else).
extern "C" EMSCRIPTEN_KEEPALIVE void chisel_relpen_live(int on) {
    if (!g_input) return;
    g_input->relpen_live = on != 0;
    g_input->wake_requested = true;
}

extern "C" EMSCRIPTEN_KEEPALIVE void chisel_path_sample(double x, double y) {
    if (!g_input || g_input->slider_mode != InputState::SliderMode::NONE) return;
    g_input->push_path(x, y);
}

// The four chisel_touch_* entry points below arrive from shell.html, outside GLFW and
// ImGui's event queue, so each raises wake_requested or the idle frame skip in main.cpp
// would sleep through a pinch, a modifier tap or a mode switch.

// Fingers on the canvas, from the shell's touch tracker (main.cpp). `revert` is set
// on the call where a second finger lands soon after the first — see
// InputState::touch_revert_requested. The gesture ends once no finger is down AND
// GLFW has delivered the first finger's emulated release; whichever arrives last
// clears it (pointer events reach the shell before GLFW sees the touchend).
extern "C" EMSCRIPTEN_KEEPALIVE void chisel_touch_count(int n, int revert) {
    if (!g_input) return;
    g_input->wake_requested = true;
    g_input->touch_count = n;
    if (n == 1 && !g_input->touch_gesture) g_input->touch_relatch = true;
    if (n == 0) g_input->touch_relatch = false;
    if (n >= 2 && !g_input->touch_gesture) {
        g_input->touch_gesture = true;
        g_input->touch_revert_requested = revert != 0;
        g_input->touch_cancelled_drag = (int)g_input->drag_mode;
        g_input->drag_mode = InputState::DragMode::NONE;   // ends the stroke / orbit
        g_input->mouse1_just_pressed = false;
        g_input->touch_zoom = 1.0f;
        g_input->touch_pan_x = g_input->touch_pan_y = 0.0f;
    }
    if (n == 0 && !g_input->mouse1_down)
        g_input->touch_gesture = false;
}

// On-screen Ctrl / Shift buttons (shell.html): held or latched. They live outside the
// canvas, so neither GLFW nor the finger tracker ever sees a thumb on them.
extern "C" EMSCRIPTEN_KEEPALIVE void chisel_touch_mods(int ctrl, int shift) {
    if (!g_input) return;
    g_input->wake_requested = true;
    g_input->touch_ctrl  = ctrl != 0;
    g_input->touch_shift = shift != 0;
    g_input->ctrl_held   = g_input->touch_ctrl;
    g_input->shift_held  = g_input->touch_shift;
}

// Ctrl / Shift / Alt as the browser stamps them on every pointer event. GLFW's own `mods`
// come from the keydowns it heard, and it can miss them: while the page around itch's
// iframe has the keyboard, or in a browser that keeps modifier keys from pages. Alt+drag
// then sculpted instead of orbiting. A pointer event always comes ahead of the mouse or
// touch event GLFW clicks with, so this is fresh at a press.
static int g_web_mods = 0;
extern "C" EMSCRIPTEN_KEEPALIVE void chisel_pointer_mods(int ctrl, int shift, int alt) {
    const int mods = (ctrl ? GLFW_MOD_CONTROL : 0) | (shift ? GLFW_MOD_SHIFT : 0)
                   | (alt ? GLFW_MOD_ALT : 0);
    g_web_mods = mods;
    if (!g_input) return;
    const bool c = ctrl != 0 || g_input->touch_ctrl;
    const bool s = shift != 0 || g_input->touch_shift;
    const bool a = alt != 0;
    if (c != g_input->ctrl_held || s != g_input->shift_held || a != g_input->alt_held)
        g_input->wake_requested = true;
    g_input->ctrl_held  = c;
    g_input->shift_held = s;
    g_input->alt_held   = a;
}

// The same for a key press, from shell.html: its listener runs ahead of GLFW's, so
// key_callback finds the modifiers of the very key it is handed (Ctrl+D came in as D).
static int g_web_key_mods = 0;
extern "C" EMSCRIPTEN_KEEPALIVE void chisel_key_mods(int ctrl, int shift, int alt) {
    g_web_key_mods = (ctrl ? GLFW_MOD_CONTROL : 0) | (shift ? GLFW_MOD_SHIFT : 0)
                   | (alt ? GLFW_MOD_ALT : 0);
}

// Touch mode: on at the first finger, off at the first real mouse move (shell.html).
extern "C" EMSCRIPTEN_KEEPALIVE void chisel_touch_mode(int on) {
    if (!g_input) return;
    g_input->wake_requested = true;
    g_input->touch_mode = on != 0;
}

// Per two-finger move: distance ratio since the last call, and midpoint motion.
// Accumulated here, applied once per frame by main.cpp.
extern "C" EMSCRIPTEN_KEEPALIVE void chisel_touch_pinch(double scale, double dx, double dy) {
    if (!g_input || !g_input->touch_gesture) return;
    g_input->wake_requested = true;
    g_input->touch_zoom  *= (float)scale;
    g_input->touch_pan_x += (float)dx;
    g_input->touch_pan_y += (float)dy;
}

// ImGui_ImplGlfw installs its own cursor-pos callback (chaining to ours) and would
// keep feeding ImGui the desynced GLFW coords the app already ignores. Take the
// callback back after ImGui init so GLFW motion reaches neither consumer;
// chisel_set_pointer above feeds both from the DOM.
//
// Its enter/leave tracking has to go too. While the backend thinks the cursor is
// outside the window it falls back to polling glfwGetCursorPos EVERY frame — and a
// finger never sends mouseenter, so on a phone that was always, overwriting the DOM
// position with GLFW's. Those drift off the real ones in fullscreen (~20 px on a
// phone), enough that a still tap on the brush button read as a drag. Mark the
// cursor inside once and keep it there; leaving the canvas just leaves a stale hover.
void input_web_take_cursor_callback(GLFWwindow* window) {
    glfwSetCursorPosCallback(window, cursor_pos_callback);
    glfwSetCursorEnterCallback(window, nullptr);
    ImGui_ImplGlfw_CursorEnterCallback(window, 1);
}

// On web, ImGui_ImplGlfw drops GLFW scroll events on purpose (Emscripten's GLFW
// quantizes them) and reads the wheel from a canvas hook that only
// ImGui_ImplGlfw_InstallEmscriptenCallbacks registers. We can't call that one: it
// also takes over canvas resizing, which the shell and main loop own. So ImGui
// windows never scrolled in the browser. This is its wheel handler, alone. GLFW's
// own listener is separate and still drives camera zoom.
static EM_BOOL web_imgui_wheel(int, const EmscriptenWheelEvent* ev, void*) {
    if (!ImGui::GetCurrentContext()) return EM_FALSE;
    float k = ev->deltaMode == DOM_DELTA_PIXEL ? 1.0f / 100.0f    // same steps as ImGui's
            : ev->deltaMode == DOM_DELTA_LINE  ? 1.0f / 3.0f : 80.0f;
    ImGui::GetIO().AddMouseWheelEvent((float)ev->deltaX * -k, (float)ev->deltaY * -k);
    return EM_TRUE;
}
void input_web_feed_imgui_wheel() {
    emscripten_set_wheel_callback("#canvas", nullptr, false, web_imgui_wheel);
}
#endif

void InputState::note_recent_colour() {
    // Same colour within a 255th per channel = the same swatch: it just moves up front.
    int at = recent_n < kRecentColours ? recent_n : kRecentColours - 1;
    for (int i = 0; i < recent_n; i++) {
        float d = 0.0f;
        for (int c = 0; c < 3; c++) d = std::max(d, std::fabs(recent_colours[i][c] - paint_color[c]));
        if (d < 0.5f / 255.0f) { at = i; break; }
    }
    if (at == recent_n) recent_n++;
    for (int i = at; i > 0; i--)
        for (int c = 0; c < 3; c++) recent_colours[i][c] = recent_colours[i - 1][c];
    for (int c = 0; c < 3; c++) recent_colours[0][c] = paint_color[c];
}

// The press latch: what a left press starts, from what's under the cursor (on_model) and
// the tool in hand. Pulled out of the mouse callback so main.cpp can latch again after a
// press on another mesh of the selection made that mesh the active one.
void input_latch_press(InputState& in) {
    if (in.slider_mode != InputState::SliderMode::NONE) {
        // Slider active, no drag mode
    } else if (in.alt_held) {
        in.drag_mode = InputState::DragMode::ORBIT;
    } else if (in.interaction_mode == InputState::InteractionMode::SELECT) {
        // on_model only reflects the active entity's screen buffer (see
        // read_depth_at), so it can't tell us whether the cursor is over some
        // OTHER mesh. SELECT mode does its own scene-wide pick (main.cpp,
        // scene.render_pick over every entity) once drag_mode is SCULPT, so
        // latch unconditionally here and let that pick sort out hit vs. miss.
        in.drag_mode = InputState::DragMode::SCULPT;
    } else if (in.interaction_mode == InputState::InteractionMode::RETOPO) {
        // Retopo: a press on the model starts a stroke (main.cpp captures it),
        // anywhere else orbits, as in Edit. In UV mode the stroke marks seam edges.
        in.drag_mode = in.on_model ? InputState::DragMode::RETOPO
                                               : InputState::DragMode::ORBIT;
    } else if (in.on_model && in.color_pick_active
               && in.current_brush == BrushType::PAINT
               && in.interaction_mode == InputState::InteractionMode::EDIT) {
        // Colour picker consumes this press: sample instead of sculpt
        // (main loop previews the albedo under the cursor until release).
        in.color_pick_dragging = true;
        in.color_pick_have = false;
    } else if (in.on_model && in.bucket_active
               && in.current_brush == BrushType::PAINT
               && !in.is_smooth_active()
               && in.interaction_mode == InputState::InteractionMode::EDIT) {
        // Fill bucket consumes this click too: the main loop floods the
        // island under the cursor. Shift (smooth) still strokes. A gradient
        // waits for the release, which sets its far end.
        in.bucket_ax = (float)in.mouse_x;
        in.bucket_ay = (float)in.mouse_y;
        in.bucket_erase = in.is_subtract_active();
        if (in.fill_pattern == kFillGradient) in.bucket_dragging = true;
        else                                         in.bucket_click = true;
    } else if (in.pose_brush_on() && !in.is_smooth_active()) {
        // Pose: the lever under the cursor swings (the stroke bends the mesh),
        // the anchor moves alone; on the model anywhere else the press draws a
        // new hinge line. Handles show through the mesh, so one hanging past
        // the silhouette still grabs.
        if (in.pose_hover == kPoseLever)
            in.drag_mode = InputState::DragMode::SCULPT;
        else if (in.pose_hover == kPoseAnchor)
            in.drag_mode = InputState::DragMode::POSE_MOVE;
        else if (in.on_model)
            in.drag_mode = InputState::DragMode::POSE_EDIT;
        else
            in.drag_mode = InputState::DragMode::ORBIT;
    } else if (in.clip_brush_on() && !in.is_smooth_active()) {
        // Clip: the line usually starts off the model, so a press anywhere
        // draws it (Alt+drag, middle and right buttons still move the view).
        in.drag_mode = InputState::DragMode::CLIP_EDIT;
    } else if (in.on_model) {
        in.drag_mode = InputState::DragMode::SCULPT;
    } else {
        in.drag_mode = InputState::DragMode::ORBIT;
    }
}

static void mouse_button_callback(GLFWwindow* w, int button, int action, int mods) {
    if (!g_input) return;
#if defined(_WIN32)
    // The pen's side buttons come from WinTab once their mapping is known; the driver's
    // emulated copies (which drop some presses) are dropped here. See tablet.h.
    if (button == GLFW_MOUSE_BUTTON_MIDDLE || button == GLFW_MOUSE_BUTTON_RIGHT) {
        const long long extra = GetMessageExtraInfo();
        if (tablet_drop_driver_button(button, action, extra)) {
            std::printf("[click] t=%.3f %s %s from the driver dropped (WinTab has it)\n",
                        glfwGetTime(), button == GLFW_MOUSE_BUTTON_RIGHT ? "RMB" : "MMB",
                        action == GLFW_PRESS ? "down" : "up");
            std::fflush(stdout);
            return;
        }
    }
#endif

#ifndef __EMSCRIPTEN__
    // A click on the ~ console selects text there and goes no further: no stroke
    // under the panel. Letting go copies the selection.
    if (button == GLFW_MOUSE_BUTTON_LEFT) {
        if (action == GLFW_PRESS) {
            double cx = 0, cy = 0;
            glfwGetCursorPos(w, &cx, &cy);
            float fx, fy;
            console_cursor(w, cx, cy, fx, fy);
            if (debug_console::mouse_down(fx, fy)) return;
        } else if (action == GLFW_RELEASE) {
            std::string sel;
            if (debug_console::mouse_up(sel)) {
                if (!sel.empty()) glfwSetClipboardString(w, sel.c_str());
                return;
            }
        }
    }
#endif

#ifdef __EMSCRIPTEN__
    mods = g_web_mods;   // not GLFW's: see chisel_pointer_mods
#endif
    // Update modifiers from mouse event too
    // The on-screen buttons hold their modifier regardless: the emulated touch click
    // always arrives with mods = 0.
    g_input->shift_held = (mods & GLFW_MOD_SHIFT) != 0 || g_input->touch_shift;
    g_input->ctrl_held = (mods & GLFW_MOD_CONTROL) != 0 || g_input->touch_ctrl;
    g_input->alt_held = (mods & GLFW_MOD_ALT) != 0;

    // A two-finger gesture owns the touch until every finger is up: track the
    // emulated button so the state stays truthful, but latch nothing from it.
    if (button == GLFW_MOUSE_BUTTON_LEFT && g_input->touch_gesture) {
        g_input->mouse1_down = (action == GLFW_PRESS);
        g_input->bucket_dragging = false;   // a pinch mid-gradient cancels it
        g_input->color_pick_dragging = false;
        if (action == GLFW_RELEASE && g_input->touch_count == 0)
            g_input->touch_gesture = false;
    } else if (button == GLFW_MOUSE_BUTTON_LEFT) {
        bool was_down = g_input->mouse1_down;
        g_input->mouse1_down = (action == GLFW_PRESS);
        if (g_stroke_log) {
            int ww = 0, wh = 0;
            glfwGetWindowSize(w, &ww, &wh);
            std::printf("[stroke] %s %.1f %.1f win %d %d wraps %d\n",
                        action == GLFW_PRESS ? "down" : "up", g_input->mouse_x,
                        g_input->mouse_y, ww, wh, g_drag_wraps);
            std::fflush(stdout);
            if (action == GLFW_PRESS) g_drag_wraps = 0;
        }
        if (action == GLFW_PRESS && !was_down) {
            g_input->mouse1_just_pressed = true;
            // Zero delta so the first sculpt/drag frame doesn't inherit pre-click cursor motion.
            g_input->prev_mouse_x = g_input->mouse_x;
            g_input->prev_mouse_y = g_input->mouse_y;
            // Latch drag mode on press (input_latch_press: main.cpp re-runs it when a
            // press lands on another mesh of the selection and that mesh becomes active).
            input_latch_press(*g_input);
        }
        if (action == GLFW_RELEASE && was_down) {
            g_input->mouse1_just_released = true;
            if (g_input->drag_mode == InputState::DragMode::SCULPT) {
                g_input->release_tail   = true;
                g_input->release_path_n = g_input->path_n;
                g_input->release_x      = (float)g_input->mouse_x;
                g_input->release_y      = (float)g_input->mouse_y;
            }
            g_input->drag_mode = InputState::DragMode::NONE;
            if (g_input->color_pick_dragging) {
                g_input->color_pick_dragging = false;
                g_input->color_pick_click = true;
            }
            if (g_input->bucket_dragging) {
                g_input->bucket_dragging = false;
                g_input->bucket_bx = (float)g_input->mouse_x;
                g_input->bucket_by = (float)g_input->mouse_y;
                g_input->bucket_click = true;
            }
        }
    }
    if (button == GLFW_MOUSE_BUTTON_RIGHT) {
        bool was_down = g_input->mouse2_down;
        g_input->mouse2_down = (action == GLFW_PRESS);
        if (action == GLFW_PRESS && !was_down) {
            g_input->mouse2_press_x = (float)g_input->mouse_x;
            g_input->mouse2_press_y = (float)g_input->mouse_y;
        }
        if (action == GLFW_RELEASE && was_down) g_input->mouse2_just_released = true;
        // SELECT mode: plain RMB drag scales the selected mesh (a modified RMB is zoom).
        if (action == GLFW_PRESS && !was_down
            && g_input->interaction_mode == InputState::InteractionMode::SELECT
            && !g_input->zoom_modifier_held()
            && g_input->slider_mode == InputState::SliderMode::NONE) {
            g_input->prev_mouse_x = g_input->mouse_x;
            g_input->prev_mouse_y = g_input->mouse_y;
            g_input->drag_mode = InputState::DragMode::SCALE_OBJECT;
        }
        if (action == GLFW_RELEASE && was_down
            && g_input->drag_mode == InputState::DragMode::SCALE_OBJECT) {
            g_input->drag_mode = InputState::DragMode::NONE;
        }
    }
    if (button == GLFW_MOUSE_BUTTON_MIDDLE) {
        g_input->mouse3_down = (action == GLFW_PRESS);
        if (action == GLFW_PRESS) {
            g_input->drag_mode = InputState::DragMode::PAN;
        }
        if (action == GLFW_RELEASE) {
            if (!g_input->mouse1_down)
                g_input->drag_mode = InputState::DragMode::NONE;
        }
    }
    // TEMPORARY (Windows first-click-after-pen<->mouse hunt): every button edge, with the
    // profile it landed in and what it latched. Pair with the [profile] lines by time.
    std::printf("[click] t=%.3f %s %s at %.0f,%.0f profile %s -> drag_mode %d slider %d "
                "on_model %d\n", glfwGetTime(),
                button == GLFW_MOUSE_BUTTON_LEFT ? "LMB" : button == GLFW_MOUSE_BUTTON_RIGHT ? "RMB"
                    : button == GLFW_MOUSE_BUTTON_MIDDLE ? "MMB" : "other",
                action == GLFW_PRESS ? "down" : "up", g_input->mouse_x, g_input->mouse_y,
                g_input->active_device == InputDevice::TABLET ? "tablet" : "mouse",
                (int)g_input->drag_mode, (int)g_input->slider_mode, (int)g_input->on_model);
#if defined(_WIN32)
    // TEMPORARY (pen side buttons): who sent it. GLFW calls this from its WndProc, so
    // the message being handled is still the current one.
    std::printf("[click]   extra 0x%llX\n", (unsigned long long)GetMessageExtraInfo());
#endif
    std::fflush(stdout);
}

// Scripted pointer (bench::auto_stroke_tick, CHISEL_AUTO_STROKE). Goes through the same
// callbacks the OS pointer does, so a scripted stroke takes the real input path: the
// on-model gate at press, the per-frame pointer path, the release tail.
void input_inject_cursor(GLFWwindow* w, double x, double y) { cursor_pos_callback(w, x, y); }
void input_inject_left(GLFWwindow* w, bool down) {
    mouse_button_callback(w, GLFW_MOUSE_BUTTON_LEFT, down ? GLFW_PRESS : GLFW_RELEASE, 0);
}

static void scroll_callback(GLFWwindow* w, double xoff, double yoff) {
    if (!g_input) return;
    // Scroll = zoom (stored externally, main loop reads it)
    // We'll use a simple approach: store scroll delta
    // Main loop handles camera zoom
    // For now, using a global to pass scroll delta
}

// Global scroll accumulator (read and cleared each frame in main loop)
static float g_scroll_accum = 0;

float input_consume_scroll() {
    float s = g_scroll_accum;
    g_scroll_accum = 0;
    return s;
}

static void scroll_cb_internal(GLFWwindow* w, double xoff, double yoff) {
#ifndef __EMSCRIPTEN__
    // The wheel over the ~ console scrolls its text, not the camera.
    if (debug_console::visible()) {
        double cx = 0, cy = 0;
        glfwGetCursorPos(w, &cx, &cy);
        float fx, fy;
        console_cursor(w, cx, cy, fx, fy);
        if (debug_console::over(fx, fy)) { debug_console::wheel(yoff); return; }
    }
#endif
    g_scroll_accum += (float)yoff;
}

// The held modifiers as GLFW_MOD_* bits, from the per-event-corrected *_held flags
// (see the X11 note in key_callback) rather than the raw `mods` argument.
static int held_mods() {
    return (g_input->ctrl_held  ? GLFW_MOD_CONTROL : 0)
         | (g_input->shift_held ? GLFW_MOD_SHIFT   : 0)
         | (g_input->alt_held   ? GLFW_MOD_ALT     : 0);
}

static int mod_count(int mods) {
    return ((mods & GLFW_MOD_CONTROL) ? 1 : 0) + ((mods & GLFW_MOD_SHIFT) ? 1 : 0)
         + ((mods & GLFW_MOD_ALT) ? 1 : 0);
}

// Which shortcut a key press means. A binding matches when its key is the one pressed
// and every modifier it asks for is held; of those, the one asking for the MOST
// modifiers wins. That is how Shift+D reaches "Subdivision down" while plain D stays
// Draw — and why holding Shift for smooth doesn't stop T from picking Clay, which is
// how the hard-coded switch behaved before the keys became rebindable.
// Only actions live in the current mode's scope compete (see KeyScope); on a tie in
// modifiers, the mode's own key beats a Global one (a Global key and a mode key on
// one letter is allowed, the mode key just shadows it there).
static int find_key_action(int key, int mods) {
    const KeyScope live = g_input->key_scope();
    int best = -1, best_n = -1;
    for (int i = 0; i < (int)KeyAction::COUNT; i++) {
        const KeyBind& b = g_input->keybinds[i];
        if (!b.bound() || b.key != key || (b.mods & ~mods & kKeyModMask)) continue;
        const KeyScope sc = kKeyActions[i].scope;
        if (sc != KeyScope::Global && sc != live) continue;
        const int n = mod_count(b.mods) * 2 + (sc != KeyScope::Global ? 1 : 0);
        if (n > best_n) { best = i; best_n = n; }
    }
    return best;
}

static void pick_brush(BrushType b) {
    g_input->clear_smooth_lock();
    g_input->switch_brush(b);
    g_input->subtract_locked = false;
}

static void notify(const char* text, float secs) {
    snprintf(g_input->notification, sizeof(g_input->notification), "%s", text);
    g_input->notification_timer = secs;
}

// What each shortcut does. `repeat` is a held key's auto-repeat: only the size nudge
// acts on those, everything else fires once per press.
static void run_key_action(GLFWwindow* w, KeyAction a, bool repeat) {
    InputState& in = *g_input;
    // Shift+Q/E in Select mode is a 5-degree step turn: held, it repeats like the size nudge.
    const bool step_spin = (a == KeyAction::BRUSH_PREV || a == KeyAction::BRUSH_NEXT) && in.shift_held
                        && in.interaction_mode == InputState::InteractionMode::SELECT;
    // Shift+Q/E with a decal on the paint brush turns it 5 degrees, repeating when held.
    const bool decal_turn = (a == KeyAction::BRUSH_PREV || a == KeyAction::BRUSH_NEXT) && in.shift_held
                         && in.decal_brush;
    if (repeat && a != KeyAction::SIZE_DOWN && a != KeyAction::SIZE_UP && !step_spin && !decal_turn) return;
    const bool select_mode = in.interaction_mode == InputState::InteractionMode::SELECT;
    const bool insert_mode = in.interaction_mode == InputState::InteractionMode::INSERT;

    switch (a) {
        case KeyAction::MODE_SCULPT:
            // Leaving paint: drop back to the draw brush so this sculpts, not paints.
            in.enter_sculpt_mode();
            notify("Edit", 1.0f);
            break;
        case KeyAction::MODE_OBJECT:
            in.enter_object_mode();
            notify("Object", 1.0f);
            break;
        case KeyAction::OBJ_SELECT:
            in.interaction_mode = InputState::InteractionMode::SELECT;
            in.object_tool = InputState::ObjectTool::SELECT;
            notify("Select", 1.0f);
            break;
        case KeyAction::OBJ_MOVE:
            in.interaction_mode = InputState::InteractionMode::SELECT;
            in.object_tool = InputState::ObjectTool::MOVE;
            notify("Move", 1.0f);
            break;
        case KeyAction::OBJ_SELECT_ALL:
            in.select_all_requested = true;
            break;
        case KeyAction::OBJ_INVERT_SELECTION:
            in.select_invert_requested = true;
            break;
        case KeyAction::OBJ_INSERT:
            in.interaction_mode = InputState::InteractionMode::INSERT;
            notify("Insert", 1.0f);
            break;
        case KeyAction::OBJ_SCALE:
            in.interaction_mode = InputState::InteractionMode::SELECT;
            in.object_tool = InputState::ObjectTool::SCALE;
            notify("Scale", 1.0f);
            break;
        case KeyAction::OBJ_ROTATE:
            in.interaction_mode = InputState::InteractionMode::SELECT;
            in.object_tool = InputState::ObjectTool::ROTATE;
            notify("Rotate", 1.0f);
            break;
        case KeyAction::MODE_PAINT:
            // Paint mode: sculpt-style interaction (EDIT) with the paint brush.
            in.enter_paint_mode();
            notify("Paint", 1.0f);
            break;
        case KeyAction::MODE_RETOPO:
            in.enter_retopo_mode();
            notify("Retopo: sketch on the model", 2.0f);
            break;
        case KeyAction::MODE_UV:
            in.enter_uv_mode();
            notify("UV: brush edges to mark them, C cuts them into seams", 2.0f);
            break;
        case KeyAction::RETOPO_BUILD:
            if (!repeat) in.retopo_build_requested = true;
            break;
        case KeyAction::RETOPO_FILL:
            if (!repeat) in.retopo_fill_requested = true;
            break;
        case KeyAction::UV_SEAM_CUT:
            if (!repeat) in.uv_seams_cut_requested = true;
            break;
        case KeyAction::UV_SEAM_WELD:
            if (!repeat) in.uv_seams_weld_requested = true;
            break;
        case KeyAction::UV_PIN:
            if (!repeat) in.uv_pin_requested = true;
            break;
        case KeyAction::RETOPO_DRAW:
        case KeyAction::RETOPO_GRAB:
        case KeyAction::RETOPO_CUT:
        case KeyAction::RETOPO_ERASE:
        case KeyAction::RETOPO_WAND:
        case KeyAction::RETOPO_MASK:
        case KeyAction::RETOPO_CONTOUR:
        case KeyAction::RETOPO_POINTS:
            if (repeat) break;
            // Q with the Wand already out puts the mouth's flat view away.
            if (a == KeyAction::RETOPO_WAND && in.retopo_tool == InputState::RetopoTool::WAND
                && ImGui::GetFrameCount() - in.mouth_view_frame <= 1) { in.mouth_view_esc = true; break; }
            in.clear_smooth_lock();
            in.retopo_tool = a == KeyAction::RETOPO_GRAB  ? InputState::RetopoTool::GRAB
                           : a == KeyAction::RETOPO_CUT   ? InputState::RetopoTool::CUT
                           : a == KeyAction::RETOPO_ERASE ? InputState::RetopoTool::ERASE
                           : a == KeyAction::RETOPO_WAND  ? InputState::RetopoTool::WAND
                           : a == KeyAction::RETOPO_MASK  ? InputState::RetopoTool::MASK
                           : a == KeyAction::RETOPO_CONTOUR ? InputState::RetopoTool::CONTOUR
                           : a == KeyAction::RETOPO_POINTS ? InputState::RetopoTool::POINTS
                                                          : InputState::RetopoTool::DRAW;
            notify(a == KeyAction::RETOPO_GRAB ? "Grab polygon strips"
                   : a == KeyAction::RETOPO_CUT ? "Cut"
                   : a == KeyAction::RETOPO_ERASE ? "Erase"
                   : a == KeyAction::RETOPO_WAND ? "Wand: click a hole"
                   : a == KeyAction::RETOPO_CONTOUR ? "Contours: drag along a limb"
                   : a == KeyAction::RETOPO_POINTS ? "Points: click four, get a quad"
                   : a == KeyAction::RETOPO_MASK ? "Mask: Ctrl unmasks, Shift softens the edge" : "Draw polygon strips", 1.0f);
            break;
        case KeyAction::PAINT_BUCKET:
            // Paint mode's key (KeyScope::Paint): arm the bucket. Again: back to the brush.
            in.interaction_mode = InputState::InteractionMode::EDIT;
            if (in.paint_mode && in.current_brush == BrushType::PAINT && in.bucket_active
                && !in.is_smooth_active()) {
                in.bucket_active = false;
                notify("Paint brush", 1.0f);
                break;
            }
            pick_brush(BrushType::PAINT);
            in.paint_target_density = false;   // the bucket fills colour only
            in.color_pick_active = false;
            in.paint_stipple_active = false;
            in.paint_blend_active = false;
            in.bucket_active = true;
            notify("Fill bucket: click an unmasked area (Ctrl erases)", 1.5f);
            break;

        case KeyAction::PAINT_BRUSH:
            // Paint mode's D: the plain brush, whatever was armed. (Pressing 4 again
            // still does the same, through enter_paint_mode.)
            in.enter_paint_mode();
            notify("Paint brush", 1.0f);
            break;
        case KeyAction::PAINT_STIPPLE:
            // Paint mode's R: arm Stipple. Again: back to the brush, like the bucket.
            in.interaction_mode = InputState::InteractionMode::EDIT;
            if (in.paint_mode && in.current_brush == BrushType::PAINT && in.paint_stipple_active
                && !in.is_smooth_active()) {
                in.paint_stipple_active = false;
                notify("Paint brush", 1.0f);
                break;
            }
            pick_brush(BrushType::PAINT);
            in.bucket_active = false;
            in.color_pick_active = false;
            in.paint_blend_active = false;
            in.paint_stipple_active = true;
            notify("Stipple: right-click for colour, jitter and Scatter", 1.5f);
            break;

        case KeyAction::PAINT_SWAP:
            // Paint mode's X: the brush colour and the second one trade places.
            for (int c = 0; c < 3; c++) std::swap(in.paint_color[c], in.paint_color_alt[c]);
            break;
        case KeyAction::PAINT_BLEND:
            // Paint mode's G: arm Blend. Again: back to the brush.
            in.interaction_mode = InputState::InteractionMode::EDIT;
            if (in.paint_mode && in.current_brush == BrushType::PAINT && in.paint_blend_active
                && !in.is_smooth_active()) {
                in.paint_blend_active = false;
                notify("Paint brush", 1.0f);
                break;
            }
            pick_brush(BrushType::PAINT);
            in.bucket_active = false;
            in.color_pick_active = false;
            in.paint_stipple_active = false;
            in.paint_blend_active = true;
            notify("Blend: drag colour along the stroke", 1.5f);
            break;

        case KeyAction::BRUSH_DRAW:    pick_brush(BrushType::DRAW);    break;
        case KeyAction::BRUSH_CLAY:    pick_brush(BrushType::CLAY);    break;
        case KeyAction::BRUSH_INFLATE: pick_brush(BrushType::INFLATE); break;
        case KeyAction::BRUSH_PINCH:   pick_brush(BrushType::PINCH);   break;
        case KeyAction::BRUSH_MOVE:    pick_brush(BrushType::MOVE);    break;
        // Limb (snakehook): pull + tangential redistribute
        case KeyAction::BRUSH_LIMB:    pick_brush(BrushType::LIMB);    break;
        case KeyAction::BRUSH_POSE:    pick_brush(BrushType::POSE);    break;
        case KeyAction::BRUSH_CLIP:    pick_brush(BrushType::CLIP);    break;
        case KeyAction::BRUSH_STIPPLE: pick_brush(BrushType::STIPPLE); break;
        case KeyAction::BRUSH_MASK:    pick_brush(BrushType::MASK);    break;
        case KeyAction::BRUSH_CREASE:  pick_brush(BrushType::CREASE);  break;
        case KeyAction::PAINT_PICKER:
            // Density target has no colour to pick — a no-op there.
            if (in.paint_target_density) break;
            if (in.current_brush != BrushType::PAINT) pick_brush(BrushType::PAINT);
            in.color_pick_active = !in.color_pick_active;
            in.bucket_active = false;
            in.paint_stipple_active = false;
            in.paint_blend_active = false;
            notify(in.color_pick_active ? "Colour picker: click the model (Ctrl: paint only, C/ESC cancels)"
                                        : "Colour picker off", 1.5f);
            break;
        case KeyAction::BRUSH_PREV:
        case KeyAction::BRUSH_NEXT: {
            // In SELECT mode these keys spin the selection instead. The main loop polls
            // the bound keys directly for that (continuous, frame-rate independent), so
            // there is nothing to latch here — just don't step the alpha too. With Shift
            // they step 5 degrees per press instead (app_idle), to land a clean 90.
            if (select_mode) {
                if (step_spin) in.spin_step += (a == KeyAction::BRUSH_NEXT ? 1 : -1);
                break;
            }
            // Insert: step through the shapes, the way they step the alphas.
            if (insert_mode) {
                const int n = InputState::kInsertShapes, d = a == KeyAction::BRUSH_NEXT ? 1 : -1;
                in.insert_shape = (InputState::InsertShape)(((int)in.insert_shape + d + n) % n);
                static const char* names[InputState::kInsertShapes] = {"Sphere", "Box", "Cylinder", "Torus", "Pyramid"};
                notify(names[(int)in.insert_shape], 1.0f);
                break;
            }
            // Before the Smooth test: Shift is Smooth's hold, and this is Shift+Q/E.
            if (decal_turn) {
                const float step = 5.0f * 3.14159265f / 180.0f;
                in.decal_angle += a == KeyAction::BRUSH_NEXT ? step : -step;
                in.decal_angle -= 6.2831853f * std::floor(in.decal_angle / 6.2831853f + 0.5f);   // keep it in [-180, 180)
                char buf[48];
                std::snprintf(buf, sizeof(buf), "Decal turned %d\xC2\xB0", (int)std::lround(in.decal_angle * 180.0f / 3.14159265f));
                notify(buf, 1.0f);
                break;
            }
            if (in.interaction_mode != InputState::InteractionMode::EDIT || in.is_smooth_active()) break;
            // Draw, Mask, Stipple and the paint brush (and Paint's Stipple) step through the
            // alphas; the main loop owns the library, so it applies the step and wraps it.
            // Paint's bucket, picker and Blend have no stamp, and colour swapping is X now.
            if (in.current_brush == BrushType::PAINT
                && (in.bucket_active || in.color_pick_active || in.paint_blend_active)) break;
            if (in.current_brush == BrushType::DRAW || in.current_brush == BrushType::MASK
                || in.current_brush == BrushType::STIPPLE || in.current_brush == BrushType::PAINT)
                in.alpha_step += (a == KeyAction::BRUSH_NEXT ? 1 : -1);
            break;
        }

        case KeyAction::HOLD_SIZE:
            begin_slider_drag(w, InputState::SliderMode::SIZE, in.brush_size); break;
        // Retopo has no strength or hardness: there W and A plan the next stroke.
        case KeyAction::HOLD_STRENGTH:
            if (in.interaction_mode == InputState::InteractionMode::RETOPO)
                begin_slider_drag(w, InputState::SliderMode::DENSITY, in.retopo_density);
            else
                begin_slider_drag(w, InputState::SliderMode::STRENGTH, in.brush_strength);
            break;
        case KeyAction::HOLD_HARDNESS:
            if (in.interaction_mode == InputState::InteractionMode::RETOPO)
                begin_slider_drag(w, InputState::SliderMode::RINGS, (float)in.retopo_rings);
            else
                begin_slider_drag(w, InputState::SliderMode::HARDNESS, in.brush_hardness);
            break;
        case KeyAction::HOLD_SPACING:
            begin_slider_drag(w, InputState::SliderMode::SPACING, in.brush_spacing); break;

        // Brush size by keyboard, repeating. The S-drag is still the fast way to cross
        // the whole 5..500 range; this is the path for machines without a comfortable
        // drag (trackpads) and for nudging a size you already like.
        //
        // The step is proportional, not fixed: a share of the current size keeps the felt
        // increment constant across two decades, where a flat step would be a jump at
        // 5 px and imperceptible at 500. The floor keeps it moving at the bottom, where
        // the share would round away under the "%.0f" readout. (8%, 1 px floor, then 2/3
        // faster on the user's ask, 2026-11-17: size_key_step.)
        case KeyAction::SIZE_DOWN:
        case KeyAction::SIZE_UP: {
            float step = size_key_step(in.brush_size);
            in.brush_size = std::max(5.0f, std::min(500.0f,
                in.brush_size + (a == KeyAction::SIZE_UP ? step : -step)));
            in.size_writer = a == KeyAction::SIZE_UP ? "size key up" : "size key down";
            // Stash it too, or with per-brush sizes on the next switch_brush undoes this.
            in.brush_size_of[(int)in.size_slot()] = in.brush_size;
            snprintf(in.notification, sizeof(in.notification), "Size: %.0f", in.brush_size);
            in.notification_timer = 1.0f;
            break;
        }
        case KeyAction::AUTOSMOOTH:
            in.autosmooth = !in.autosmooth;
            notify(in.autosmooth ? "Autosmooth ON" : "Autosmooth OFF", 1.5f);
            break;

        case KeyAction::LEVEL_UP:   if (in.mesh_locked) in.level_switch_delta = +1; break;
        case KeyAction::LEVEL_DOWN: if (in.mesh_locked) in.level_switch_delta = -1; break;
        case KeyAction::PROJECT:    if (in.mesh_locked) in.project_requested = true; break;
        case KeyAction::REMESH:
            // Runs at once; app_ops.cpp raises the prompt when there's something to lose (app_remesh_whole)
            if (!repeat && in.mesh_locked && !in.remesh_in_progress && !in.voxel_merge_in_progress) in.remesh_requested = true;
            break;
        case KeyAction::MERGE:
            // Voxel merge (join selection for print). Same gating as remesh.
            if (in.mesh_locked && !in.voxel_merge_in_progress) in.voxel_merge_confirm_pending = true;
            break;
        // In the pose brush Delete clears the hinge, never the mesh.
        case KeyAction::DELETE_MESH:
            // Retopo shows the sculpt but doesn't edit it: Delete must not cost a mesh.
            // There it dissolves the picked edges instead.
            if (in.interaction_mode == InputState::InteractionMode::RETOPO) {
                if (!repeat && !in.uv_mode) in.retopo_dissolve_requested = true;
                break;
            }
            if (in.pose_brush_on()) in.pose_delete_key = true;
            else                    in.delete_mesh_requested = true;
            break;

        case KeyAction::MASK_INVERT: in.mask_invert_requested = true; break;
        case KeyAction::MASK_CLEAR:
            // Same keys as Object mode's Select all: over the Meshes dock they mean that.
            if (in.mesh_dock_hovered) in.select_all_requested = true;
            else                      in.mask_clear_requested = true;
            break;

        case KeyAction::FOCUS:      in.focus_requested = true; in.focus_out = in.focus_all = false; break;
        case KeyAction::FOCUS_OUT:  in.focus_requested = true; in.focus_out = true; in.focus_all = false; break;
        case KeyAction::FOCUS_ALL:  in.focus_requested = true; in.focus_out = false; in.focus_all = true; break;
        case KeyAction::VIEW_FRONT: in.snap_view_requested = InputState::SnapView::FRONT; break;
        case KeyAction::VIEW_SIDE:  in.snap_view_requested = InputState::SnapView::SIDE; break;
        case KeyAction::VIEW_TOP:   in.snap_view_requested = InputState::SnapView::TOP; break;
        case KeyAction::MESH_NEXT:
        case KeyAction::MESH_PREV:
            // Never under a held button or slider: that gesture belongs to the active mesh.
            if (insert_mode || in.mouse1_down || in.mouse2_down || in.mouse3_down
                || in.slider_mode != InputState::SliderMode::NONE
                || in.remesh_in_progress || in.voxel_merge_in_progress) break;
            in.mesh_cycle += a == KeyAction::MESH_NEXT ? 1 : -1;
            break;
        case KeyAction::FULLSCREEN: in.fullscreen_toggle_requested = true; break;
        // Insert mode keeps Y and N for its symmetrize prompt (key_y/n_pressed, set in
        // key_callback), so these two toggles stand down there.
        case KeyAction::WIREFRAME:
            if (!insert_mode) in.show_debug_mesh = !in.show_debug_mesh;
            break;
        case KeyAction::FAST_NORMALS:
            if (!insert_mode) in.fast_normals = !in.fast_normals;
            break;

        case KeyAction::UNDO:    in.undo_requested = true; std::printf("[key] undo\n"); break;
        case KeyAction::REDO:    in.redo_requested = true; std::printf("[key] redo\n"); break;
        case KeyAction::SAVE:    in.save_requested = true; break;
        case KeyAction::SAVE_AS: in.save_as_requested = true; break;
        case KeyAction::OPEN:
            in.import_dialog_active = true;
            in.quit_requested = false;
            in.export_dialog_active = false;
            break;
        case KeyAction::EXPORT:
            in.export_dialog_active = true;
            in.quit_requested = false;
            break;
        case KeyAction::COUNT: break;
    }
}

// Keys while a dialog is up. These are fixed — they are how a dialog gets answered,
// so they live outside the rebindable table on purpose.
static void handle_modal_key(GLFWwindow* w, int key) {
    InputState& in = *g_input;
    const bool merge = in.voxel_merge_confirm_pending;
    switch (key) {
        case GLFW_KEY_ESCAPE:
            if      (in.drop_confirm_pending)       { in.drop_confirm_pending = false; in.drop_recover = false; }
            else if (in.voxel_merge_confirm_pending) in.voxel_merge_confirm_pending = false;
            else if (in.drop_level_confirm_pending) in.drop_level_confirm_pending = false;
            else if (in.subdiv_confirm_pending)     in.subdiv_confirm_pending = false;
            else if (in.qdt_collapse_confirm_pending) in.qdt_collapse_confirm_pending = false;
            else if (in.reset_confirm_pending)      in.reset_confirm_pending = false;
            else if (in.remesh_confirm_pending)     in.remesh_confirm_pending = false;
            // A file dialog's text field (address bar, search, file name) is being typed
            // in: Esc belongs to the field, so the dialog stays (the dialog closes on Esc
            // by itself otherwise).
            else if ((in.export_dialog_active || in.import_dialog_active || in.save_dialog_active) &&
                     ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput) {}
            else if (in.export_dialog_active)       in.export_dialog_active = false;
            else if (in.import_dialog_active)       in.import_dialog_active = false;
            else if (in.save_dialog_active)         in.save_dialog_active = false;
            else if (in.quit_requested)             { in.quit_requested = false; in.quit_to_new = false; }
            else if (in.about_open)                 in.about_open = false;
            break;
        // `~` debug console. Native only — on web the shell.html overlay owns this key
        // and already mirrors console.log.
#ifndef __EMSCRIPTEN__
        case GLFW_KEY_GRAVE_ACCENT: debug_console::toggle(); break;
#endif
        case GLFW_KEY_Y:
            if (in.drop_confirm_pending) {
                // In the drop dialog, Y = open without saving.
                in.drop_confirm_pending = false;
                in.drop_append = false;
                in.drop_open_requested = true;
            } else if (merge) {
                in.voxel_merge_confirm_pending = false;
                in.voxel_merge_mirror = false;   // faithful (asymmetric) merge
                in.voxel_merge_subtract = false;
                in.voxel_merge_requested = true;
            } else if (in.drop_level_confirm_pending) {
                in.drop_level_confirm_pending = false;
                in.drop_level_requested = true;
            } else if (in.subdiv_confirm_pending) {
                // Yolo: the same level-up again, this time waved through.
                in.subdiv_confirm_pending = false;
                in.subdiv_confirmed = true;
                in.level_switch_delta = +1;
            } else if (in.qdt_collapse_confirm_pending) {
                in.qdt_collapse_confirm_pending = false;
                in.qdt_collapse_requested = true;
            } else if (in.reset_confirm_pending) {
                in.reset_confirm_pending = false;
                in.reset_settings_requested = true;
            } else if (in.remesh_confirm_pending) {
                in.remesh_confirm_pending = false;
                in.remesh_confirmed = true;
                in.remesh_requested = true;
            } else if (in.quit_requested && in.quit_to_new) {   // Discard, start new
                in.quit_requested = false;
                in.quit_to_new = false;
                in.new_project_requested = true;
            } else if (in.quit_requested) {
                glfwSetWindowShouldClose(w, GLFW_TRUE);
            }
            break;
        case GLFW_KEY_A:
            // Drop dialog only: add the file to the scene, keep what's there.
            if (in.drop_confirm_pending && in.drop_appendable()) {
                in.drop_confirm_pending = false;
                in.drop_append = true;
                in.drop_open_requested = true;
            }
            break;
        case GLFW_KEY_N:
            if      (in.drop_confirm_pending)       { in.drop_confirm_pending = false; in.drop_recover = false; }
            else if (merge)                         in.voxel_merge_confirm_pending = false;
            else if (in.drop_level_confirm_pending) in.drop_level_confirm_pending = false;
            else if (in.subdiv_confirm_pending)     in.subdiv_confirm_pending = false;
            else if (in.qdt_collapse_confirm_pending) in.qdt_collapse_confirm_pending = false;
            else if (in.reset_confirm_pending)      in.reset_confirm_pending = false;
            else if (in.remesh_confirm_pending)     in.remesh_confirm_pending = false;
            else if (in.quit_requested)             { in.quit_requested = false; in.quit_to_new = false; }
            else if (in.about_open)                 in.about_open = false;
            break;
        // The merge dialog's own keys: M = mirror-symmetric merge, '-' = subtract (union
        // the selection, then carve away every unselected red mesh), S flips the
        // extractor (Surface Nets / Marching Cubes), G / P / O the Pattern and Poles rows,
        // D flips the chained adaptive remesh,
        // H steps Close holes, K flips Keep detail, L steps the levels rebuilt after,
        // Q / F Patch Layout's Rings and Quality rows,
        // [ / ] nudge the resolution.
        case GLFW_KEY_M:
            if (!merge) break;
            in.voxel_merge_confirm_pending = false;
            in.voxel_merge_mirror = true;
            in.voxel_merge_subtract = false;
            in.voxel_merge_requested = true;
            break;
        case GLFW_KEY_MINUS:
            if (!merge) break;
            in.voxel_merge_confirm_pending = false;
            in.voxel_merge_mirror = false;
            in.voxel_merge_subtract = true;
            in.voxel_merge_requested = true;
            break;
        case GLFW_KEY_S:
            if (in.quit_requested && !merge) {   // Save & Quit (or Save & New: quit_to_new stays)
                in.quit_requested = false;
                in.quit_after_save = true;
                in.save_requested = true;
            }
            break;
        case GLFW_KEY_D: if (merge) in.voxel_merge_adaptive = !in.voxel_merge_adaptive; break;
        // G cycles Pattern (sdf.h). Mode (S) and Poles (P, O) are gone: always Marching Cubes,
        // pole clean-up always on.
        case GLFW_KEY_G:
            if (merge) {
                const SdfRow& r = sdf_pattern_row();
                int k = in.voxel_merge_pattern;
                for (int n = 0; n < r.count; ++n) { k = (k + 1) % r.count; if (sdf_row_shown(r, k)) break; }
                in.voxel_merge_pattern = k;
            }
            break;
        case GLFW_KEY_H: if (merge) in.voxel_merge_close_holes = (in.voxel_merge_close_holes + 1) % 3; break;
        case GLFW_KEY_K: if (merge) in.remesh_keep_detail = !in.remesh_keep_detail; break;
        case GLFW_KEY_Q: if (merge && in.voxel_merge_pattern == (int)SdfPattern::PatchLayout) in.voxel_merge_quad_rings = (in.voxel_merge_quad_rings + 1) % 3; break;
        case GLFW_KEY_F: if (merge && in.voxel_merge_pattern == (int)SdfPattern::PatchLayout) in.voxel_merge_quad_fast = !in.voxel_merge_quad_fast; break;
        case GLFW_KEY_L: if (merge && in.voxel_merge_pattern != (int)SdfPattern::PatchLayout) in.voxel_merge_rebuild_levels = (in.voxel_merge_rebuild_levels + 1) % 6; break;
        case GLFW_KEY_LEFT_BRACKET:
            if (merge) in.voxel_merge_resolution = voxel_merge_step_resolution(in.voxel_merge_resolution, -1);
            break;
        case GLFW_KEY_RIGHT_BRACKET:
            if (merge) in.voxel_merge_resolution = voxel_merge_step_resolution(in.voxel_merge_resolution, +1);
            break;
        default: break;
    }
}

void press_dialog_key(int glfw_key) {
    if (g_input) handle_modal_key(g_window, glfw_key);
}

static void key_callback(GLFWwindow* w, int key, int scancode, int action, int mods) {
    (void)scancode;
    if (!g_input) return;
    double now = glfwGetTime();
#ifdef __EMSCRIPTEN__
    mods = g_web_key_mods;   // not GLFW's: see chisel_key_mods
#endif

    // Track modifiers (the on-screen touch buttons count as held, see touch_ctrl)
    g_input->shift_held = (mods & GLFW_MOD_SHIFT) != 0 || g_input->touch_shift;
    g_input->ctrl_held = (mods & GLFW_MOD_CONTROL) != 0 || g_input->touch_ctrl;
    g_input->alt_held = (mods & GLFW_MOD_ALT) != 0;

    // ...except for a modifier key's OWN event, where `mods` is not just stale but
    // inverted. X11 hands GLFW the modifier state from BEFORE the event, so pressing
    // Shift reports mods&SHIFT = 0 and releasing it reports 1 (measured on GLFW
    // 3.3.10 X11). Taken at face value, merely holding Shift left shift_held false —
    // so the brush stayed visibly on the base brush until some *other* event arrived
    // to correct it, and the first one usually was the click. That is why the cursor
    // only flipped to Smooth once you pressed, instead of previewing it on the hold.
    // Ctrl (subtract) had the identical tell. The action is unambiguous where the
    // bitfield is not, so derive these three from it. REPEAT counts as held.
    bool modifier_key = true;
    switch (key) {
        case GLFW_KEY_LEFT_SHIFT:
        case GLFW_KEY_RIGHT_SHIFT:
            g_input->shift_held = (action != GLFW_RELEASE) || g_input->touch_shift; break;
        case GLFW_KEY_LEFT_CONTROL:
        case GLFW_KEY_RIGHT_CONTROL:
            g_input->ctrl_held = (action != GLFW_RELEASE) || g_input->touch_ctrl; break;
        case GLFW_KEY_LEFT_ALT:
        case GLFW_KEY_RIGHT_ALT:
            g_input->alt_held = (action != GLFW_RELEASE); break;
        case GLFW_KEY_LEFT_SUPER:
        case GLFW_KEY_RIGHT_SUPER:
            break;
        default: modifier_key = false; break;
    }

    // Key bindings window: report keys to it, run nothing. A modifier on its own is
    // never a binding — it is held while the real key is pressed, and that press
    // carries it in held_mods().
    if (g_input->keybind_menu_open) {
        // GLFW_KEY_UNKNOWN is a key GLFW has no code for (some media keys) — it can't
        // be a binding, since that same value means "unbound".
        if (action != GLFW_PRESS || modifier_key || key == GLFW_KEY_UNKNOWN) return;
        if (key == GLFW_KEY_ESCAPE) {
            g_input->keybind_esc = true;
        } else if (g_input->keybind_capture >= 0) {
            g_input->keybind_captured = { key, held_mods() };
            g_input->keybind_has_capture = true;
        }
        return;
    }

    // Modal UI steals keypresses from sculpting. ImGui file dialogs handle
    // their own keyboard input via ImGui IO — only ESC passes through here
    // to close the dialog flag. Y/N dialogs (quit, remesh) still route keys.
    bool modal_active = g_input->quit_requested
                     || g_input->export_dialog_active
                     || g_input->import_dialog_active
                     || g_input->save_dialog_active
                     || g_input->remesh_confirm_pending
                     || g_input->voxel_merge_confirm_pending
                     || g_input->drop_level_confirm_pending
                     || g_input->reset_confirm_pending
                     || g_input->subdiv_confirm_pending
                     || g_input->qdt_collapse_confirm_pending
                     || g_input->drop_confirm_pending
                     || g_input->about_open;
    if (modal_active) {
        if (action == GLFW_PRESS) handle_modal_key(w, key);
        return;
    }

    // A text field (the layer rename) owns the keyboard. ImGui already got this key
    // through its chained callback, so no shortcut may fire on it too. Releases still
    // pass, so a key held before the field opened can't stay stuck down.
    if (ImGui::GetIO().WantTextInput && action != GLFW_RELEASE) return;
    if (g_input->brush_props_open) {
        if (action == GLFW_PRESS && key == GLFW_KEY_ESCAPE) g_input->brush_props_esc = true;
        return;
    }
    if (action == GLFW_PRESS && key == GLFW_KEY_ESCAPE
        && ImGui::GetFrameCount() - g_input->mouth_view_frame <= 1) {
        g_input->mouth_view_esc = true;
        return;
    }
    if (ImGui::GetFrameCount() - g_input->uv_preview_frame <= 1) {
        if (action == GLFW_PRESS && key == GLFW_KEY_ESCAPE) g_input->uv_preview_esc = true;
        // Undo / redo reach the layout from in here too, but not mid-gesture: a move, turn
        // or scale holds the corners it started from, and an undo could swap the layout
        // (even its corner count) out from under it.
        const bool busy = glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS
                       || glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS
                       || glfwGetKey(w, GLFW_KEY_Q) == GLFW_PRESS || glfwGetKey(w, GLFW_KEY_E) == GLFW_PRESS;
        if (action != GLFW_RELEASE && !busy) {
            const int a = find_key_action(key, mods);
            if (a == (int)KeyAction::UNDO) { g_input->undo_requested = true; std::printf("[key] undo\n"); }
            if (a == (int)KeyAction::UV_PIN && action == GLFW_PRESS) g_input->uv_pin_requested = true;
            if (a == (int)KeyAction::REDO) { g_input->redo_requested = true; std::printf("[key] redo\n"); }
        }
        return;
    }

    // Fixed keys: the modifier gestures, Esc, the prompt answers and the debug keys.
    if (action == GLFW_PRESS) {
        // A modifier used for a shortcut isn't half a double tap: two quick Shift+F locked
        // Smooth, two quick Ctrl+Tab would lock Subtract.
        if (!modifier_key) g_last_shift_time = g_last_ctrl_time = -1.0;
        switch (key) {
            case GLFW_KEY_LEFT_SHIFT:
            case GLFW_KEY_RIGHT_SHIFT:
                // Double-tap shift detection
                if (now - g_last_shift_time < 0.3) {
                    if (!g_input->smooth_locked) {
                        // Nothing to save: per_brush[] is written at the point of edit.
                        g_input->smooth_locked = true;
                        g_input->sync_live_settings();
                    } else {
                        g_input->clear_smooth_lock();
                    }
                    g_shift_tap_count = 0;
                }
                g_last_shift_time = now;
                break;

            case GLFW_KEY_LEFT_CONTROL:
            case GLFW_KEY_RIGHT_CONTROL:
                // Double-tap ctrl detection
                if (now - g_last_ctrl_time < 0.3) {
                    g_input->subtract_locked = !g_input->subtract_locked;
                    g_ctrl_tap_count = 0;
                }
                g_last_ctrl_time = now;
                break;

            case GLFW_KEY_ESCAPE:
                if (g_input->color_pick_active) g_input->color_pick_active = false;
                else {
                    g_input->quit_requested = true;
#ifdef __EMSCRIPTEN__
                    // A browser tab can't be closed from inside, so Esc there offers
                    // a fresh start instead. The classic skin keeps its bitmap Quit
                    // prompt, which can't say this (owedstuff: skins catch-up).
                    g_input->quit_to_new = !g_input->ui_classic();
#endif
                }
                break;

            case GLFW_KEY_ENTER:
                g_input->enter_pressed = true;
                break;

            // Insert mode's symmetrize prompt (insert_controller.cpp) reads these.
            case GLFW_KEY_Y: g_input->key_y_pressed = true; break;
            case GLFW_KEY_N: g_input->key_n_pressed = true; break;

#ifndef __EMSCRIPTEN__
            case GLFW_KEY_GRAVE_ACCENT: debug_console::toggle(); break;
            case GLFW_KEY_PAGE_UP:      debug_console::scroll_lines(8); break;
            case GLFW_KEY_PAGE_DOWN:    debug_console::scroll_lines(-8); break;
#endif
            case GLFW_KEY_F9:  g_input->debug_stride_cycle_requested = true; break;
            case GLFW_KEY_F10: g_input->debug_pick_vertex_requested = true; break;
            case GLFW_KEY_F12: g_input->debug_multires_requested = true; break;
            default: break;
        }
    }

    // Everything else goes through the rebindable table.
    if ((action == GLFW_PRESS || action == GLFW_REPEAT) && !modifier_key &&
        !keybind_reserved(key)) {
        int a = find_key_action(key, held_mods());
        // With a slider key held, the alpha keys (Q / E) step its value instead. Matched
        // by key, not action: retopo puts its wand and erase on the same two keys.
        if (g_input->slider_mode != InputState::SliderMode::NONE) {
            const KeyBind& kp = g_input->keybinds[(int)KeyAction::BRUSH_PREV];
            const KeyBind& kn = g_input->keybinds[(int)KeyAction::BRUSH_NEXT];
            const int dir = (kn.bound() && kn.key == key) ? +1
                          : (kp.bound() && kp.key == key) ? -1 : 0;
            if (dir != 0) { slider_key_step(dir); return; }
        }
        // Contours just made: the same two keys turn the tube, as they turn things in Object mode; held, they go on.
        // By key too, or they'd pick the wand and erase. With Ctrl or Alt it's some other shortcut.
        if (g_input->retopo_contour_open && !g_input->ctrl_held && !g_input->alt_held) {
            const KeyBind& kp = g_input->keybinds[(int)KeyAction::BRUSH_PREV];
            const KeyBind& kn = g_input->keybinds[(int)KeyAction::BRUSH_NEXT];
            const int dir = (kn.bound() && kn.key == key) ? +1
                          : (kp.bound() && kp.key == key) ? -1 : 0;
            if (dir != 0) { g_input->retopo_contour_turn += dir; return; }
        }
        if (a >= 0) run_key_action(w, (KeyAction)a, action == GLFW_REPEAT);
    }

    // Letting go of a hold-and-drag key ends its drag, whatever modifiers are up now.
    if (action == GLFW_RELEASE) {
        const KeyAction holds[4] = { KeyAction::HOLD_SIZE, KeyAction::HOLD_STRENGTH,
                                     KeyAction::HOLD_HARDNESS, KeyAction::HOLD_SPACING };
        for (KeyAction h : holds) {
            const KeyBind& b = g_input->keybinds[(int)h];
            if (b.bound() && b.key == key) { end_slider_drag(w, true); break; }
        }
    }
}

#ifndef __EMSCRIPTEN__
static void drop_callback(GLFWwindow* w, int count, const char** paths) {
    (void)w;
    if (!g_input || count < 1) return;
    // One prompt at a time — ignore drops while any modal is already up.
    if (g_input->quit_requested || g_input->export_dialog_active ||
        g_input->import_dialog_active || g_input->save_dialog_active ||
        g_input->remesh_confirm_pending || g_input->voxel_merge_confirm_pending ||
        g_input->drop_level_confirm_pending || g_input->drop_confirm_pending ||
        g_input->reset_confirm_pending || g_input->subdiv_confirm_pending ||
        g_input->qdt_collapse_confirm_pending)
        return;
    // Only project/model files; anything else gets a notification, not a prompt.
    const char* path = paths[0];
    const char* dot = std::strrchr(path, '.');
    char ext[16] = {0};
    if (dot) {
        for (int i = 0; dot[i] && i < (int)sizeof(ext) - 1; i++)
            ext[i] = (char)std::tolower((unsigned char)dot[i]);
    }
    bool known = std::strcmp(ext, ".chisel") == 0 ||
                 std::strcmp(ext, ".obj") == 0 ||
                 std::strcmp(ext, ".ply") == 0 ||
                 std::strcmp(ext, ".stl") == 0 ||
                 std::strcmp(ext, ".glb") == 0 ||
                 std::strcmp(ext, ".gltf") == 0;
    if (!known) {
        snprintf(g_input->notification, sizeof(g_input->notification),
                 "Can't open dropped file (want .chisel / .obj / .ply / .stl / .glb)");
        g_input->notification_timer = 3.0f;
        return;
    }
    snprintf(g_input->drop_path, sizeof(g_input->drop_path), "%s", path);
    g_input->drop_recover = false;   // a dropped file is a real file, never an autosave
    g_input->drop_confirm_pending = true;
    g_input->wake_requested = true;
}
#endif

void setup_input_callbacks(GLFWwindow* window, InputState* state) {
    g_input = state;
    g_window = window;
    glfwSetCursorPosCallback(window, cursor_pos_callback);
    glfwSetMouseButtonCallback(window, mouse_button_callback);
    glfwSetScrollCallback(window, scroll_cb_internal);
    glfwSetKeyCallback(window, key_callback);
#ifndef __EMSCRIPTEN__
    glfwSetWindowFocusCallback(window, window_focus_callback);
    glfwSetDropCallback(window, drop_callback);
    // The title-bar X (and a desktop's "close window", which KDE also sends its
    // windows at logout) never closes here: main.cpp decides, closing at once when
    // nothing is unsaved and otherwise raising the quit dialog. GLFW doesn't call
    // this back for the app's own glfwSetWindowShouldClose. A second X while the
    // dialog is up just keeps it up, and one during Save & Quit's Save window is
    // ignored.
    glfwSetWindowCloseCallback(window, [](GLFWwindow* w) {
        glfwSetWindowShouldClose(w, GLFW_FALSE);
        if (!g_input->quit_after_save) g_input->close_requested = true;
    });
#endif
}

void char_callback(GLFWwindow* w, unsigned int codepoint) {
    (void)w;
    (void)codepoint;
}

void setup_char_callback(GLFWwindow* window) {
    glfwSetCharCallback(window, char_callback);
}
