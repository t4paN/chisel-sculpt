#pragma once
#include <cctype>
#include <cstring>
#include <cmath>
#include <GLFW/glfw3.h>
#include <cstdint>
#include <string>
#include <vector>

enum class BrushType {
    DRAW,
    CLAY,
    INFLATE,
    CREASE,
    PINCH,
    MOVE,
    LIMB,
    // A hinge drawn along a limb: anchor where the line starts, lever where it ends;
    // dragging the lever swings what lies past the anchor (pose.h). Not a stroke you
    // paint: a press either draws a new line or grabs a handle.
    POSE,
    SMOOTH,
    MASK,
    PAINT,
    // Not a brush you hold: the fill bucket's own settings slot (per_brush[] and
    // brush_size_of[]), so its Size (pattern repeat), Strength (how strongly the fill
    // lands) and Hardness (edge between the two colours) don't move the paint brush's.
    // live_brush_slot() aims here while the bucket is armed; current_brush stays PAINT.
    BUCKET,
    // Stipple: Draw's dab as a stamp for fine detail (pores, speckle, scratches).
    // Lands on pen-down, every dab gets a random spin and size, and with Scatter on
    // one dab becomes several smaller copies of the alpha spread over the brush disc
    // — the plain Round dot makes a pore field without a many-dot alpha. Settings in
    // InputState::stipple. Appended after BUCKET so no existing index moves.
    STIPPLE,
    // Paint mode's Stipple: colour (or density) stamps with the same jitter and Scatter.
    // A settings slot only, like BUCKET: current_brush stays PAINT and
    // paint_stipple_active arms it; live_brush_slot() aims here while it is armed, so
    // its size, opacity and spacing don't move the paint brush's.
    PAINT_STIPPLE,
    // Paint mode's Blend: directional blur, colour dragged along the stroke. A settings
    // slot only, armed by paint_blend_active, same pattern as PAINT_STIPPLE.
    PAINT_BLEND,
    // Clip curve (L): drag a straight line, the shaded side is pushed flat onto it,
    // through the whole model (clip.h). Like Pose, not a stroke you paint: the press
    // draws the line and the release cuts once.
    CLIP,
    COUNT
};

// The brushes that sample the shared alpha (stamp) selection. Clay is not in here:
// it ignores the picker and always stamps Square.
inline bool brush_uses_alpha(BrushType b) {
    return b == BrushType::DRAW || b == BrushType::MASK || b == BrushType::PAINT
        || b == BrushType::STIPPLE;
}

// Stipple's knobs (right-click on the canvas, or the tool options dock). Global like
// clay_melt / crease_dot, not per input profile: none of them depends on the device.
struct StippleSettings {
    float rot_jitter   = 1.0f;   // 0..1: random spin per stamp, up to +-180 deg at 1
    float size_jitter  = 0.35f;  // 0..1: each stamp shrinks by up to this fraction
    float depth_jitter = 0.25f;  // 0..1: each stamp's strength drops by up to this fraction
    bool  scatter      = false;  // one dab -> `copies` stamps spread over the brush disc
    int   copies       = 12;     // 1..64 stamps per dab while scatter is on
    float copy_size    = 0.18f;  // 0.05..1: a copy's size as a fraction of the brush
    bool  two_colours  = false;  // paint + scatter only: copies alternate main / second colour, 50-50
};

struct BrushSettings {
    float strength;
    float hardness;
    float spacing;
};

// Clay's stamp is a raking SQUARE, not a radial falloff, so it needs its dabs to
// overlap heavily: consecutive stamps have to blend into a continuous band and the
// frame has to turn a little at a time. Past ~0.15 the individual square footprints
// stop overlapping enough to merge and the stroke prints a lattice of separate
// stamps — diagonal, because a low-hardness clay_square is a max-norm pyramid whose
// creases run corner to corner. Clay's own default is 0.10 (see seed_brush_sizes).
//
// This is a CEILING, not a default, and it is enforced at the point of use as well
// as on the slider: the lattice shipped once already because a persistence path
// handed clay a spacing from another brush, and a value that only the UI clamps is
// one refactor away from coming back.
inline float max_spacing_for(BrushType b) {
    return b == BrushType::CLAY ? 0.15f : 1.0f;
}

// Pose lays no dabs, so its spacing slot is something else: how strongly its weight
// colours cover the mesh, down to none. Every slider names the slot through this.
inline float min_spacing_for(BrushType b) { return b == BrushType::POSE ? 0.0f : 0.05f; }
inline const char* spacing_name(BrushType b) { return b == BrushType::POSE ? "Show weights" : "Spacing"; }

// Which device is driving input right now (main.cpp's arbiter: pen packets or the pen
// entering proximity -> TABLET, cursor motion with the pen out of range -> MOUSE).
// It decides ONLY where a stroke's pressure comes from (and the few pen-vs-pointer
// details like cursor warps); it carries no settings. Until 2026-11-12 each device had
// its own brush-feel profile (strength/hardness/spacing/max effect) swapped on every
// change with a toast, which made a mouse<->pen hand-off feel like the app changing
// under you. Brush size left the profiles on 2026-08-07 for the same reason.
enum class InputDevice {
    MOUSE,
    TABLET,
};

// A mouse dab is always at full input, a pen only when pressed to the stop, so the
// mouse lands at this fraction of the max-effect ceiling (the old mouse profile's 0.6
// default, the old MOUSE_STRENGTH_SCALE before that). With max effect at 100% both
// devices feel as they did with the separate profiles' defaults.
constexpr float MOUSE_EFFECT_HOLDBACK = 0.6f;
// Speed falloff (InputState::speed_gain): 1 / (1 + gain * speed / REF), speed in screen px/s
// smoothed over TAU. Brush strength follows it (main.cpp), and the quad size of a line drawn
// in Retopo (retopo_input.cpp), which never goes under QUAD_FLOOR of the ring.
constexpr float SPEED_REF        = 400.0f;
constexpr float SPEED_TAU        = 0.08f;
constexpr float SPEED_QUAD_FLOOR = 0.35f;

// Rebindable keyboard shortcuts (burger menu -> Key bindings). One entry per thing a
// key can do outside a dialog; key_callback looks the pressed key up here instead of
// switching on fixed GLFW codes, and every on-screen key hint reads its label from the
// same table, so a rebind can never leave a tooltip or the shortcut card lying.
//
// NOT in here, on purpose: the dialog answers (Y/N, Esc, the merge dialog's M S D - [ ])
// and the modifier gestures (hold/double-tap Shift and Ctrl). Those are fixed — a
// dialog key you could unbind is a dialog you could no longer answer.
//
// The id strings are what settings.cpp writes to disk — never rename one, or every
// saved rebind of it is silently dropped. Append new actions anywhere; order is only
// the order the Key bindings window lists them in.
enum class KeyAction : int {
    MODE_SCULPT, MODE_OBJECT, MODE_PAINT, MODE_RETOPO, MODE_UV,
    OBJ_SELECT, OBJ_MOVE, OBJ_INSERT, OBJ_SCALE, OBJ_ROTATE, OBJ_SELECT_ALL, OBJ_INVERT_SELECTION,
    BRUSH_DRAW, BRUSH_CLAY, BRUSH_INFLATE, BRUSH_CREASE, BRUSH_PINCH,
    BRUSH_MOVE, BRUSH_LIMB, BRUSH_POSE, BRUSH_STIPPLE, BRUSH_CLIP, BRUSH_MASK, BRUSH_PREV, BRUSH_NEXT,
    PAINT_BUCKET, PAINT_PICKER, PAINT_BRUSH, PAINT_STIPPLE, PAINT_BLEND, PAINT_SWAP,
    RETOPO_BUILD, RETOPO_DRAW, RETOPO_GRAB, RETOPO_CUT, RETOPO_ERASE, RETOPO_FILL, RETOPO_WAND, RETOPO_MASK,
    RETOPO_CONTOUR, RETOPO_POINTS, UV_SEAM_CUT, UV_SEAM_WELD, UV_PIN,
    HOLD_SIZE, HOLD_STRENGTH, HOLD_HARDNESS, HOLD_SPACING, SIZE_DOWN, SIZE_UP, AUTOSMOOTH,
    LEVEL_UP, LEVEL_DOWN, PROJECT, REMESH, MERGE, DELETE_MESH,   // Mirror: the top bar's button only, no key
    MASK_INVERT, MASK_CLEAR,
    FOCUS, FOCUS_OUT, FOCUS_ALL, VIEW_FRONT, VIEW_SIDE, VIEW_TOP, MESH_NEXT, MESH_PREV, FULLSCREEN, WIREFRAME, FAST_NORMALS,
    UNDO, REDO, SAVE, SAVE_AS, OPEN, EXPORT,
    COUNT
};

// key = a GLFW_KEY_* code, or GLFW_KEY_UNKNOWN for "unbound" (shown as ???).
// mods = the GLFW_MOD_CONTROL / SHIFT / ALT bits that must be held with it.
struct KeyBind {
    int key;
    int mods;
    bool bound() const { return key != GLFW_KEY_UNKNOWN; }
    bool operator==(const KeyBind& o) const { return key == o.key && mods == o.mods; }
};
constexpr int kKeyModMask = GLFW_MOD_CONTROL | GLFW_MOD_SHIFT | GLFW_MOD_ALT;

// Where a shortcut is live. Sculpt and Paint each have their own dock, so each has its
// own keys: a Sculpt key does nothing in paint mode and the other way round, which is
// what lets one letter mean a sculpt brush in one and a paint tool in the other.
// Global keys (view, files, mask, brush feel) work everywhere, but in the mode that
// owns a scoped key, that key wins over a Global one bound to the same letter.
enum class KeyScope : uint8_t { Global, Sculpt, Paint, Retopo, Uv, Object };

// Special projects: built, parked for later (Flow / Quad flow patterns). false = hidden
// from the merge dialog; the code stays and is still reachable from the dev env hooks
// (CHISEL_MERGE_PATTERN=4/5, CHISEL_FLOW_LINES).
inline constexpr bool kSpecialProjects = false;

struct KeyActionInfo {
    const char* id;      // on-disk name, stable forever
    const char* group;   // section heading in the Key bindings window
    const char* label;   // what it does, short
    const char* note;    // what it does in other modes, or nullptr
    KeyBind     def;     // factory binding
    KeyScope    scope = KeyScope::Global;
};
// Two scopes share a key only where both are live: Global overlaps everything.
inline bool key_scopes_overlap(KeyScope a, KeyScope b) {
    return a == KeyScope::Global || b == KeyScope::Global || a == b;
}
const KeyActionInfo& key_action_info(KeyAction a);
// "Ctrl+Shift+S", "F1", "Tab", "???" for unbound. Writes into buf and returns it.
const char* format_keybind(const KeyBind& b, char* buf, int n);
// Keys a binding may not use: they belong to the fixed set above (Esc closes every
// dialog, ` is the console, F9/F10/F12 and PgUp/PgDn are the debug keys). Returns a
// short reason, or nullptr when the key is free to bind.
const char* keybind_reserved(int key);
// The live label for an action, for code that has no InputState at hand (the bitmap
// dialogs). Same as InputState::key_label on the state input.cpp is wired to.
const char* live_key_label(KeyAction a);
// Exactly what pressing that key does while a dialog is up (Y, N, Esc, and the merge
// dialog's M S D - [ ]). The skinned dialogs' buttons call this, so a click and the
// keypress can never drift apart.
void press_dialog_key(int glfw_key);

struct InputState {
    // Mouse
    double mouse_x, mouse_y;
    double prev_mouse_x, prev_mouse_y;
    // Every pointer position reported since the last frame, oldest first; mouse_x/y
    // is only the newest of them. The OS reports motion at hundreds of Hz, but a heavy
    // mesh can hold the frame rate at 15-20, and a stroke laid through one position
    // per frame turns a fast circle into a polygon. The dab loop walks this path
    // instead. Fixed size, no allocation; cleared in end_frame.
    static constexpr int kPathMax = 512;
    float path_x[kPathMax], path_y[kPathMax];
    int   path_n = 0;
    void push_path(double x, double y);
    // A stroke's release, as it happened: how much of this frame's path had arrived
    // and where the cursor was. The release frame lays that last stretch before
    // pen-up (main.cpp), and stops here so motion after the release isn't drawn.
    // Cleared in end_frame.
    bool  release_tail = false;
    int   release_path_n = 0;
    float release_x = 0.0f, release_y = 0.0f;
    bool mouse1_down;
    bool mouse2_down;
    bool mouse3_down;  // middle
    bool mouse1_just_pressed;
    bool mouse1_just_released;

    // Modifiers
    bool shift_held;
    bool ctrl_held;
    bool alt_held;

    // Brush state
    BrushType current_brush;
    bool smooth_locked;
    bool subtract_locked;
    // Pixels. Shared across both profiles, and — unless per_brush_sizes is on — across
    // every brush. NOT persisted (dropped 2026-08-17): where the size wants to be is a
    // property of what you are sculpting right now, so restoring last session's number
    // hands you a brush scaled for a model you are no longer looking at.
    float brush_size;
    // TEMPORARY (Windows 1b size-jump hunt): every brush_size writer tags itself here;
    // main.cpp's [size] trace prints the tag on the frame the value changes. A change
    // with no tag is a writer nobody knew about, which is the point of the trace.
    const char* size_writer = nullptr;
    // These three are a READ-ONLY MIRROR of per_brush[live_brush_slot()], re-pointed
    // once a frame by sync_live_settings(). per_brush[] is the truth; the mirror exists
    // so the HUD and the sliders have a single scalar to read and drag. Anything that
    // edits a brush's feel writes per_brush[] and then re-syncs — never the mirror
    // alone, and never per_brush[] from the mirror. See sync_live_settings.
    float brush_strength;   // 0..1  (mirror of per_brush[live_brush_slot()].strength)
    float brush_hardness;   // 0..1  (mirror of ....hardness)
    float brush_spacing;    // fraction of brush radius between dabs, 0.05..1.0 (mirror)
    BrushSettings per_brush[(int)BrushType::COUNT];

    // "Individual brush sizes" (burger menu). On: brush_size saves/restores per brush
    // exactly the way brush_strength does, so Move can sit at 200px while Paint sits at
    // 40 and neither disturbs the other. Off (default again since 2026-10-21, after a
    // stretch defaulting on): one shared size.
    //
    // The TOGGLE persists but the sizes it stashes do not, for the same reason
    // brush_size itself does not, which is why it is not folded into BrushSettings
    // (those are saved).
    bool  per_brush_sizes = false;
    float brush_size_of[(int)BrushType::COUNT];
    // Point every slot at the live brush_size. Called when the toggle flips and on
    // settings reset, so neither can make the brush under the cursor jump.
    void seed_brush_sizes();

    // The device driving input (see InputDevice). Not saved: it is whatever you touch.
    InputDevice      active_device;
    // Set by the burger menu while its popup is up.
    bool             settings_menu_open;

    // Set by the (i) shortcut card while it is up. The card is a plain ImGui popup,
    // so the click that dismisses it lands on the canvas too — this makes main.cpp
    // swallow that click instead of laying down a stray dab or starting an orbit.
    bool             help_popup_open;

    // Two-finger touch (web on phones/tablets): pinch zooms, the fingers' midpoint
    // pans. Emscripten's GLFW turns the FIRST finger into a left click, so by the time
    // the second one lands the first has already started a stroke or an orbit. While
    // touch_gesture is set the left button is ignored entirely, from the moment the
    // second finger lands until every finger is up — the leftover finger must not
    // start a stroke of its own. Fed by chisel_touch_count / chisel_touch_pinch.
    bool  touch_gesture = false;
    int   touch_count   = 0;
    // Set when a gesture begins soon enough after the first finger that whatever it
    // started was a stub, not intent: main.cpp undoes the stroke (if it committed
    // anything) or puts the camera back (orbit). The drag mode it cancelled rides
    // along, since the callback has already cleared drag_mode by the time main runs.
    bool  touch_revert_requested = false;
    int   touch_cancelled_drag   = 0;   // (int)DragMode
    float touch_zoom  = 1.0f;           // accumulated finger-distance ratio, >1 = spread
    float touch_pan_x = 0.0f, touch_pan_y = 0.0f;   // CSS px, midpoint motion
    // A finger has no hover, so the press arrives before any frame has looked at what
    // is under it: the SCULPT-vs-ORBIT latch would read on_model from wherever the LAST
    // finger lifted. Set when a single finger lands; main.cpp re-reads the plane cache
    // at the press point on the next frame and re-latches before anything moves.
    bool  touch_relatch = false;
    // Touch mode: the last pointer was a finger (web only, fed by shell.html). Gates
    // the phone-only layout tweaks; desktop never touches the screen, never sees them.
    bool  touch_mode  = false;
    // On-screen modifier buttons (shell.html), OR'd into ctrl_held / shift_held.
    bool  touch_ctrl  = false;
    bool  touch_shift = false;

    // Live shortcut table (see KeyAction). Seeded with the factory bindings by the
    // constructor; settings.cpp persists only the ones that differ from those.
    KeyBind keybinds[(int)KeyAction::COUNT];
    // Label of the live binding, e.g. "Ctrl+D", or "???" when unbound. Each action has
    // its own buffer, so several can sit in one printf.
    const char* key_label(KeyAction a) const;

    // Key bindings window. While it is open key_callback runs no shortcuts at all: it
    // only reports keys to the window. keybind_capture is the action waiting for a new
    // key (-1 = none); the callback drops the next key press into keybind_captured
    // (key, with mods), or sets keybind_esc for Esc, and the window consumes both.
    bool    keybind_menu_open    = false;
    bool    keybind_menu_request = false;   // burger menu asks the window to open
    int     keybind_capture      = -1;
    bool    keybind_has_capture  = false;
    KeyBind keybind_captured     = { GLFW_KEY_UNKNOWN, 0 };
    bool    keybind_esc          = false;

    // Brush properties window (burger menu): per-brush knobs that don't earn a place in
    // the docks. While it is open key_callback runs no shortcuts; Esc closes it.
    bool    brush_props_open     = false;
    bool    brush_props_request  = false;
    bool    brush_props_esc      = false;

    // Pose brush. main.cpp writes the handle under the cursor each frame (kPoseAnchor,
    // kPoseLever, -1 none); the press latch reads it to pick between swinging, moving
    // the anchor and drawing a new line. Delete in the pose brush clears the hinge
    // instead of deleting the mesh.
    int     pose_hover           = -1;
    bool    pose_delete_key      = false;
    bool    pose_menu_request    = false;   // right-click with a hinge up: its menu (ui_skin)
    bool pose_brush_on() const {
        return current_brush == BrushType::POSE && interaction_mode == InteractionMode::EDIT;
    }
    // Clip curve. While a CLIP_EDIT drag runs, main.cpp keeps the drawn points here
    // (screen pixels, x, y pairs, one every 3 px like the wand's lasso) for the
    // overlay. clip_flip = Ctrl is held, so the other side is shaded and the release
    // cuts that one; clip_straight = Alt is held, so only the first point and the
    // cursor count (a straight line).
    bool  clip_drawing = false;
    std::vector<float> clip_pts;
    bool  clip_flip = false;
    bool  clip_straight = false;
    bool clip_brush_on() const {
        return current_brush == BrushType::CLIP && interaction_mode == InteractionMode::EDIT;
    }
    // The same window shows one page at a time: the brush knobs, or the unselected-mesh
    // colour picker (its own burger entry). One window, so one set of open/Esc plumbing.
    enum class PropsPage { BRUSH, UNSELECTED_COLOUR };
    PropsPage props_page         = PropsPage::BRUSH;

    // False until the shortcut card has been shown once, then persisted. A first-time
    // user — especially on the itch build, where there is no install step to read a
    // readme during — has no way to guess that 1-4 are the modes, and no reason to
    // press a 28 px (i) disc. So the card opens itself exactly once, ever.
    bool             help_seen;
    // A debug instance (CHISEL_DEBUG build, or CHISEL_DEBUG=1 in the environment, which
    // chisel-debug.sh sets): no first-run card, no quit dialog. It leaves help_seen
    // alone, because debug runs share settings.cfg with normal ones.
    bool             debug_instance = false;

    // Brush-alpha (stamp) selection. Index into the AlphaLibrary pool; 0 = Round
    // (no stamp). One shared selection, but it only affects Draw, Mask and Paint —
    // every other brush forces the stamp off per dab (set_alpha_dab), except Clay,
    // which ignores the picker and always stamps the Square builtin. The main loop
    // uploads the effective bitmap to ComputeState when it changes; each alpha-
    // capable dab modulates its falloff by the sampled alpha. load_alpha_dialog_active
    // pops the custom-image file picker (mirrors import_dialog_active).
    int  active_alpha = 0;
    int  alpha_step = 0;   // pending Q/E steps through the alphas; main applies + wraps
    int  spin_step  = 0;   // pending Shift+Q/E 5-degree turns in Select mode; app_idle applies
    // Decal (a colour image in the alpha pool, see AlphaEntry): decal_brush is set by
    // the main loop each frame when the paint brush is stamping one; decal_angle is its
    // turn on screen (Shift+Q/E, 5 degrees a press), radians, clockwise.
    // decal_shape_pick: a one-frame request from the toast's picker, the plain alpha
    // that cuts the decal's shape (0 = the full rectangle), -1 = none.
    bool  decal_brush = false;
    float decal_angle = 0.0f;
    int   decal_shape_pick = -1;
    bool load_alpha_dialog_active = false;
    // Clay melt (0..1): how strongly clay pulls verts on the WRONG side of its plane
    // (proud on a build, sunk on a carve) back toward it. 0 (default) = ride over:
    // raised areas get nothing added and nothing cut, so a stroke crosses them
    // smoothly instead of terracing them down to the plane. 1 = fully two-sided
    // two-sided clay (flattens as it builds — steps raised areas to the stroke
    // plane). Set in the Brush properties window (burger menu).
    float clay_melt = 0.0f;

    // Crease Dot (0..1): 0 cuts a groove along the stroke, 1 makes each dab a round pit,
    // between is an oval (default 0.6). Crease Build (0..1): 0 = off; above it, holding
    // the brush still keeps adding dabs where it rests, up to 20 a second at 1, so a
    // click-and-hold sinks a pit (default 0.1). Both global, like clay_melt; set in the
    // Brush properties window (burger menu), not the options dock.
    float crease_dot   = 0.6f;
    float crease_build = 0.1f;

    // Stipple brush options (see StippleSettings). Saved with the settings.
    StippleSettings stipple;
    // Paint mode's Stipple has its own: freckles and pores want different knobs.
    StippleSettings paint_stipple;

    // Colour deselected objects are multiplied by (default: a neutral light grey, #A5A5A5;
    // was a dark bordeaux until 2026-10-21). Set in the Unselected colour window (burger
    // menu), saved with the settings.
    float unselected_tint[3] = { 0.647f, 0.647f, 0.647f };   // #A5A5A5

    // Matcap lighting dial (0..1): blends the viewport shading between the old flat
    // ramp (0, keyed off n.y alone) and the keyed/contrasty one (1, directional key
    // + deeper silhouette + sheen). A look preference, not a sculpting parameter —
    // the sun slider in the burger menu drives it. Purely display, nothing reads
    // it back.
    float matcap_contrast = 0.5f;

    // Faceted viewport shading (burger menu toggle, shown inverted as "Smooth
    // shading"). Off = the interpolated vertex normals; on = the true facet normal,
    // so the polygons read individually. Display only — nothing about the mesh or
    // the brush changes, it is a way to *see* the topology the smooth normals hide.
    // Defaults ON (i.e. "Smooth shading" ships unticked) — seeing the actual cage
    // while you work beats a prettier surface that hides where the density is.
    bool flat_shading = true;

    // FPS readout visibility (burger menu toggle). Display only.
    bool show_fps = true;

    // The file dialogs' default folder (burger menu > Default folder). Empty = the
    // built-in ~/Desktop/chisel-sculpts. The dialogs open where the last file went to or
    // came from (file_browser.cpp keeps that), and fall back to this when it is gone.
    std::string browse_default_dir;
    bool browse_default_request = false;   // burger menu asks for the folder picker

    // Appearance (burger menu). The modern skin is the default; Classic brings back
    // the original button islands and the bitmap-font HUD; DOS is the modern layout
    // dressed in Chisel's own 8x8 font, CGA colours and pixel icons; Y2K is the
    // early-2000s 3D-app homage (opaque docked shelves on every edge, glossy two-tone
    // tiles, an orange slider shelf). The material and
    // motion only affect the modern skin: panel material runs 0 = clear glass (thin
    // tint, strong backdrop blur) to 100 = solid (opaque, no blur pass at all); springy
    // motion is the press squash / menu pop / bar easing, and is also skipped when the
    // OS asks for reduced motion. Viewfinder corners (four thin L-marks framing the
    // work area) apply to Modern and DOS.
    enum class UiSkin { MODERN = 0, CLASSIC = 1, DOS = 2, Y2K = 3 };
    UiSkin ui_skin      = UiSkin::MODERN;
    bool  ui_classic() const { return ui_skin == UiSkin::CLASSIC; }
    float ui_material   = 45.0f;
    int   ui_accent     = 0;   // Modern skin's button colour: kAccents[] in ui_skin.cpp (0 = the violet, 9 of them)
    bool  ui_motion     = true;
    bool  ui_viewfinder = false;
    float ui_viewfinder_px = 1.5f;   // UV mode's mesh outline and brackets: line width
    // Web, touch mode only: the whole page drawn at this percent (a CSS scale on the
    // canvas stage), like Chrome's page zoom but owned by the app. 50 = half-size UI
    // with twice the room and twice the pixels. Desktop always draws at 100.
    int   ui_scale_touch = 100;
    // Remesh snaps its new points back onto the original surface and refuses
    // flips that plane off a ridge. Session-only on purpose while it is being
    // A/B'd: untick, remesh, reload, tick, remesh — same file, two results.
    bool remesh_keep_detail = true;
    // Remesh detail offset, as a TRIANGLE-COUNT multiplier on the current mesh:
    // 1 = keep today's average, 2 = twice the tris, 0.5 = half. Stored as a tri
    // multiplier rather than an edge one because that is what you see and what
    // the memory guard has to reason about; the edge target is mean / sqrt(x).
    float remesh_detail = 1.0f;

    // Dyntopo: after each sculpt stroke, what it stretched is remeshed. Off at every launch; needs a mesh
    // without subdivision levels or UVs. Triangles (tri_dyntopo.h) on any mesh, unless dyntopo_quads.
    bool  quad_dyntopo = false;
    bool  dyntopo_quads = false;       // experimental: quad meshes get quads (quad_dyntopo.h); the settings below are its own
    bool  dyntopo_untangle = true;     // triangles: a stroke over skin that passes through itself drops what is buried (untangle.cpp)
    float quad_dyntopo_grow = 1.5f;
    bool  quad_dyntopo_horns = false;  // lay a pulled-out tube again as rings instead of cutting it (off by default)
    bool  quad_dyntopo_relay = true;   // lay the stretched area again as patches of the grid (local Patch Layout); the row cuts are parked
    bool  qdt_busy = false;            // a dyntopo pen-up still laying (native: its thread; web: the layout's fiber); strokes, undo wait
    bool  quad_dyntopo_guide = true;   // the re-lay follows the old quads' directions (LocalOptions::guide_old)
    bool  masked_remesh_blend = true;  // masked remesh: the seam relaxed a few rings into the masked side (positions only)
    bool  masked_remesh_guide = false; // masked remesh likewise: off, the masked area is often what's being cleaned up
    bool  quad_dyntopo_trace = true;   // re-lay with the remesher's traced lay, any shape (native GL only; v0.5.0 test)
    float quad_dyntopo_size = 1.2f;    // re-laid quads' size against the quads round them (Params::local_size): lower = more detail
    // The brush panel's "Dynamic topology" meter, 0..1: 0 = off; on, it sets the re-laid quads' size on a log scale:
    // 50% = x1.2 (the default), 100% = x0.5 (finest: the lay's rim steps the density up with Pi joins),
    // near 0 = x2.9 (coarsest).
    // Same switch as the menu's.
    float dyntopo_feel() const {
        if (!quad_dyntopo) return 0.0f;
        const float s = quad_dyntopo_size;
        const float t = s <= 1.2f ? 0.5f + 0.5f * std::log(s / 1.2f) / std::log(0.5f / 1.2f)
                                  : 0.5f - 0.5f * std::log(s / 1.2f) / std::log(2.9f / 1.2f);
        return t < 0.01f ? 0.01f : (t > 1.0f ? 1.0f : t);
    }
    void set_dyntopo_feel(float t) {
        quad_dyntopo = t >= 0.01f;
        if (!quad_dyntopo) return;
        t = t > 1.0f ? 1.0f : t;
        quad_dyntopo_size = t >= 0.5f ? 1.2f * std::pow(0.5f / 1.2f, (t - 0.5f) / 0.5f)
                                      : 1.2f * std::pow(2.9f / 1.2f, (0.5f - t) / 0.5f);
    }
    // Brushes that change the shape, so dyntopo follows their strokes: the meter shows for these.
    bool dyntopo_brush() const {
        return interaction_mode == InteractionMode::EDIT && current_brush != BrushType::PAINT
            && current_brush != BrushType::STIPPLE && current_brush != BrushType::MASK;
    }

    // Viewport projection. Orthographic is the default and stays that way: it is what
    // every version shipped and what the brush feel was tuned against. Perspective is
    // opt-in; camera_fov is its vertical FOV in degrees and is ignored while the
    // checkbox is off (ortho framing keeps the historical 45). A view preference, so
    // it lives in settings rather than the project file — main.cpp pushes both onto
    // the camera each frame, which also stops a project load stranding a stale one.
    bool  camera_perspective = false;
    float camera_fov = 45.0f;

    // Delete the highest subdivision level (burger menu). The menu item arms the
    // confirm; Y sets the request, which the main loop consumes once. Destructive
    // and not undoable — see the handler in main.cpp.
    bool drop_level_confirm_pending = false;
    // Menu > Reset settings: Y/N confirm first, then main applies settings_reset.
    bool reset_confirm_pending = false;
    // Going up a level past a triangle count that may be more than the machine can take
    // asks first (flashing skull, Y/N). Y sets subdiv_confirmed, which lets exactly one
    // level-up through; app_ops consumes it.
    // Settings > Graphics memory: what the user says their card has (2..16 GB, one of
    // gpu::kMemoryRows). Sizes the fast level rebuild and the skull prompt.
    int      gpu_memory_gb = 4;
    // Settings > Relative pen (web for now): the driver stays in Pen (absolute) mode so the
    // browser gets pressure, and the shell turns the pen's moves into steps of Chisel's own
    // cursor, like a mouse. pen_sensitivity scales those steps (1 = what Pen mode moves).
    // relpen_live: the last pointer event came from the pen with this on, so the OS cursor
    // is hidden everywhere and ImGui draws the arrow at Chisel's cursor instead.
    bool     relative_pen = false;
    float    pen_sensitivity = 1.0f;
    // Settings > slider speed: how far a drag of the S / W / A (etc.) sliders moves their
    // value. 1 = the built-in rates. slider_speed for the mouse and a relative pen,
    // slider_speed_pen for a pen in absolute mode: its travel is the tablet mapped onto
    // the whole screen, so it wants far more (4.5x, user 2026-11-17).
    float    slider_speed = 1.0f;
    float    slider_speed_pen = 4.5f;
    // Native Wayland: hover height (0 touching .. 1 edge of range) above which the pen
    // counts as gone, absolute or relative (tablet.cpp wl_lifted). 1 = off.
    float    pen_lift_height = 1.0f;
    // The switch beside it. Off = the pen is never let go by height, whatever the slider
    // says: the line can be set (or a too-low one undone) without the pen dropping out
    // on the way to the slider.
    bool     pen_lift_on = false;
    bool     relpen_live = false;
    bool     subdiv_confirm_pending = false;
    bool     subdiv_confirmed = false;
    uint64_t subdiv_confirm_tris = 0;     // what the level would make, for the prompt
    // Quad dyntopo's first stroke on a mesh with subdivision levels: asks to collapse them at the
    // current level (Y), which then becomes the mesh dyntopo works on. The stroke itself is dropped.
    bool     qdt_collapse_confirm_pending = false;
    bool     qdt_collapse_requested = false;
    int      qdt_collapse_level = 0;      // for the prompt: the level that stays
    uint32_t qdt_collapse_quads = 0;      // ...and its quads (triangles when qdt_collapse_tris)
    bool     qdt_collapse_tris = false;   // a triangle mesh: tri dyntopo
    bool reset_settings_requested = false;
    bool drop_level_requested = false;

    // Paint brush albedo (RGB, [0,1]). paint_color is the active colour used by
    // the brush; paint_color_alt is a stashed second colour. X swaps them while
    // the paint brush is active. RMB swatch / toolbar boxes edit both.
    float paint_color[3];
    float paint_color_alt[3];
    // Recently USED paint colours, newest first, shown as swatches under the RMB colour
    // square (click one = make it the paint colour). A colour joins when a paint stroke
    // or a fill starts with it, not while the square is being dragged through, so the
    // row holds what went on the model. Fixed slots: no allocation. Saved in settings.
    static constexpr int kRecentColours = 7;
    float recent_colours[kRecentColours][3] = {};
    int   recent_n = 0;
    void  note_recent_colour();   // paint_color moves to the front (input.cpp)
    // Colour picker (C while the paint brush is active). While armed, pressing LMB
    // on the model starts a pick drag: every frame samples the stored albedo under
    // the cursor (pure colour mix, no shading) into color_pick_preview, shown in a
    // swatch by the cursor; the release takes the last sample into paint_color and
    // disarms, leaving the paint brush active. Ctrl, held at any point of the drag,
    // samples the paint alone (no texture). C again / ESC / leaving paint mode cancel.
    // color_pick_click is the one-shot "release: take it" event the main loop consumes.
    bool  color_pick_active;
    bool  color_pick_dragging;
    bool  color_pick_click;
    bool  color_pick_have;        // the drag has sampled the model at least once
    float color_pick_preview[3];
    // Paint mode as a mode of its own, not just "the paint brush is current": its
    // dock (Paint, Bucket, Picker | Smooth, Mask) has to stay up while the Mask brush
    // is in hand, since masking is how you fence off the bucket's islands. Set by
    // MODE_PAINT; cleared by MODE_SCULPT and by picking any brush but Paint or Mask.
    bool paint_mode;
    // Fill bucket (paint mode). While armed, LMB on the model floods the clicked
    // unmasked island of the active layer with paint_color (Ctrl: erases it) instead
    // of starting a stroke. Unlike the picker it stays armed after a fill.
    // bucket_click is the one-shot event the main loop consumes; bucket_erase
    // latches Ctrl at the click, since it may be up again by the time that runs.
    bool bucket_active;
    // Paint mode's Stipple is armed (R): the paint brush lays jittered stamps. Exclusive
    // with the bucket and the picker; cleared on any brush switch off PAINT.
    bool paint_stipple_active;
    // Paint mode's Blend is armed (G): strokes drag colour along their direction.
    // Exclusive with the bucket, picker and Stipple; cleared like them.
    bool paint_blend_active;
    bool bucket_click;
    bool bucket_erase;
    // What the bucket lays down: a fill_patterns() index (brush_alpha.h). Solid and the
    // tiling patterns fill on press; Gradient is a drag, press = A (main colour, and the
    // island it fills), release = B (secondary). bucket_a/b are those screen points, set
    // with bucket_click; bucket_dragging is "pressed, waiting for the release".
    int   fill_pattern;
    float fill_angle;    // pattern rotation, degrees (its repeat is the bucket's Size)
    bool  bucket_paint_walls;   // Stop at paint: paint unlike the clicked colour walls the fill like the mask
    bool  bucket_dragging;
    float bucket_ax, bucket_ay, bucket_bx, bucket_by;
    // Show vertex paint in the viewport. Toggle (next to the Paint icon) lets you
    // hide albedo while sculpting; the paint brush always forces it visible.
    bool paint_visible;
    // Paint-brush target: false = albedo (colour), true = the remesh-density field.
    // While true the viewport shows colormap(density) instead of albedo (green =
    // coarse, red = dense); main.cpp owns the enter/exit colour-VBO swap.
    bool paint_target_density = false;
    // What the painted extremes mean to the adaptive remesher, as multipliers
    // on the auto target edge length: green (0) → coarse ×, red (1) → fine ×.
    // Defaults multiply to 1 so neutral 0.5 lands exactly on the uniform target.
    float density_coarse_mult = 2.0f;
    float density_fine_mult   = 0.5f;

    // Slider drag mode (S/W/A/O key held + dragging)
    // RINGS / DENSITY: in retopo mode A and W drive the next stroke's settings instead.
    enum class SliderMode { NONE, SIZE, STRENGTH, HARDNESS, SPACING, RINGS, DENSITY };
    SliderMode slider_mode;
    double slider_start_x;
    double slider_start_y;
    float slider_start_value;
    float slider_accum;          // accumulated horizontal delta
    // Which brush slot this drag edits, latched at key-down. Latched rather than
    // re-derived per motion event because live_brush_slot() moves when Shift goes
    // down or up: without the latch, letting go of Shift mid-drag would carry a
    // start value belonging to Smooth into whatever brush is underneath.
    BrushType slider_slot;

    // UI
    bool toolbar_visible;
    bool sculpting;         // currently in a brush stroke
    bool on_model;          // cursor is over geometry

    // Interaction latch: locks mode on mouse-down until release
    // POSE_EDIT: the pose brush is drawing a new hinge line (main.cpp pose block), not
    // stroking. POSE_MOVE: dragging the anchor alone (the mesh stays put).
    // GIZMO: Object mode's Scale or Rotate tool, dragging the handle in gizmo_handle.
    // CLIP_EDIT: the clip curve's line is being drawn (main.cpp clip block); the cut
    // runs on release.
    enum class DragMode { NONE, ORBIT, SCULPT, PAN, ZOOM, MOVE_OBJECT, SCALE_OBJECT,
                          POSE_EDIT, POSE_MOVE, RETOPO, GIZMO, CLIP_EDIT };
    DragMode drag_mode;
    // Object mode's SELECT tools: Select is the plain arrow (click picks, drag moves, RMB
    // drag scales evenly); Move, Scale and Rotate add their gizmo on the selection.
    enum class ObjectTool : uint8_t { SELECT, MOVE, SCALE, ROTATE };
    ObjectTool object_tool = ObjectTool::SELECT;
    // The gizmo handle being dragged (object_xform.h's GizmoHandle), -1 for none.
    int gizmo_handle = -1;
    bool select_all_requested = false;   // Ctrl+A in Object mode (app_idle): all, or none if all already
    bool select_invert_requested = false;   // Ctrl+I in Object mode (app_idle)
    // The half of a symmetrized pair last clicked in Object mode (Mirror off): a move
    // takes only that half, and the Move gizmo sits on it. Side 0 = no half chosen.
    uint32_t lobe_entity = 0;
    int      lobe_side   = 0;

    // Quit confirmation
    bool quit_requested;    // ESC pressed, waiting for Y/N
    // Quit dialog's Save & Quit: the app closes once a save succeeds. If the project
    // has no file yet that save goes through the Save window, and cancelling it
    // drops this (main.cpp) — you are back in the app, nothing lost.
    bool quit_after_save = false;
    // The same dialog, asking to start a new project instead of closing: File > New
    // with unsaved work, and Esc in the browser (where closing does nothing). Y then
    // means discard + new, S means save first (quit_after_save, then new), N cancels.
    // Riding on quit_requested keeps every modal gate working without a new flag.
    bool quit_to_new = false;
    bool new_project_requested = false;   // File > New, answered: start the fresh sphere
    bool rec_stop_requested = false;      // File > Stop recording: save the end scene, write the recording
    // File > About. Modal.
    bool about_open = false;
    // A close asked from outside the app's own keys (title-bar X, the desktop's
    // "close window", which KDE sends at logout). main.cpp closes at once when
    // nothing is unsaved, else raises the window and asks.
    bool close_requested = false;

    // File dialogs (Ctrl+E export, Ctrl+O import, Ctrl+S save, Ctrl+Shift+S save-as)
    bool export_dialog_active;
    // Which export that dialog is for. One "up" flag for all of them keeps every modal
    // gate (keys, cursor, sculpt input) working; the kind picks the window (app_files.cpp)
    // and goes back to MESH when it closes.
    //   MESH:      the meshes (toolbar, E)
    //   UV_MAP:    UV mode's layout picture (the dock's export button)
    //   UV_ASSETS: model + textures (the export button on retopo's and UV mode's docks)
    enum class ExportKind { MESH, UV_MAP, UV_ASSETS };
    ExportKind export_kind = ExportKind::MESH;
    // The UV map picture: size a side, wire width in pixels, islands filled (or just the
    // wire), and the Color ID map written next to it when the bake has one.
    int   uvmap_size = 1024;
    float uvmap_wire = 2.0f;
    bool  uvmap_fill = true;
    bool  uvmap_color_id = true;
    // Model + textures: the lows as OBJ / STL / GLB (0 / 1 / 2), and which maps go along.
    bool uvx_model = true;
    int  uvx_format = 2;
    bool uvx_textures = true;
    bool uvx_tex_color = true, uvx_tex_normal = true, uvx_tex_id = true, uvx_tex_uvmap = false;
    bool import_dialog_active;
    bool import_append;           // import dialog checkbox: add as new entity vs replace scene
    // Object mode's "+" beside the shapes: the Open dialog for meshes only, Append forced
    // on. Set with import_dialog_active; the dialog clears it when it closes.
    bool import_force_append = false;
    bool save_requested;
    bool save_as_requested;
    bool save_incremental_requested;   // "+" button: save the next numbered copy
    bool save_dialog_active;

    // Drag-and-drop open (native only): a file dropped on the window parks
    // here while the "open / cancel" prompt is up.
    bool drop_confirm_pending;
    bool drop_open_requested;       // Y: open, discarding current changes
    char drop_path[1024];
    // File > Recents and File > Recover reuse this prompt. drop_recover: the path is
    // an autosave, so it opens as Unsaved Project and never becomes the save target.
    bool drop_recover = false;
    // A: add the file to the scene instead of replacing it (what Open's "Append to
    // scene" does). Not for a .chisel project or an autosave, which are whole scenes.
    bool drop_append = false;
    bool drop_appendable() const {
        if (drop_recover) return false;
        const char* dot = std::strrchr(drop_path, '.');
        if (!dot) return true;
        char ext[8] = {};
        for (int i = 0; i < 7 && dot[1 + i]; i++) ext[i] = (char)std::tolower((unsigned char)dot[1 + i]);
        return std::strcmp(ext, "chisel") != 0;
    }

    // Notification (brief on-screen message)
    char notification[512];
    float notification_timer;  // seconds remaining
    // Set by event sources ImGui never hears about (a file drop), so the idle frame
    // skip in main.cpp still draws the frame that reacts to them. Cleared there.
    bool wake_requested = false;

    // Focus request
    bool focus_requested;   // F pressed, main loop handles reframe
    bool focus_out = false; // with it: Ctrl+F, the same focus one step further out
    bool focus_all = false; // with it: Shift+F, every visible mesh framed

    // Snap view requests (F1/F2/F3)
    enum class SnapView { NONE, FRONT, SIDE, TOP };
    SnapView snap_view_requested;

    // Undo/redo requests (Ctrl+Z / Ctrl+Shift+Z)
    bool undo_requested;
    bool redo_requested;

    // Fullscreen toggle request
    bool fullscreen_toggle_requested;
    bool is_fullscreen;

    // Cursor normal (updated per frame when on model, flat when off)
    float cursor_nx, cursor_ny, cursor_nz;

    bool mesh_locked;       // true after first brush contact

    // Mirror
    // X-axis symmetry. Session state, never persisted: every run starts with it ON
    // regardless of how the last one ended (settings.cpp neither writes nor reads it).
    // Reset still restores it, since that reads this default.
    bool mirror_x;

    // HOW the mirror works, not whether. Off (default) = GEOMETRIC: the dab is
    // reflected in the world x=0 plane and applied a second time against whatever
    // geometry is actually there, so symmetry needs nothing from the topology —
    // it works on an imported mesh, an asymmetrically remeshed one, or one whose
    // pair map never resolved. On = TOPOLOGICAL: the geometric dab still lands,
    // and the pair map (mirror_x_map) additionally forces the two sides to stay
    // byte-identical. Exact, but only meaningful on a mesh whose tessellation IS
    // mirror-symmetric, and it TEARS one that is not — hence the guard in
    // Mesh::mirror_world_symmetric(), which only gates this mode.
    // Persisted: unlike mirror_x, this is a preference, not session state.
    bool mirror_topological;

    // Counts down while the "Topological mirror not available" flash is on screen.
    // Set only by the enforcement in main.cpp, which reverts mirror_topological at the
    // same moment — the message and the state change are one event, never two.
    float mirror_unavailable_timer = 0.0f;

    // Autosmooth: light Laplacian pass on draw-brush strokes at pen-up.
    // Defaults OFF (was ON until 2026-10-08), toggled with B. Persisted since
    // 2026-08-06, global since 2026-08-07 — it is a sculpting preference, not a
    // device trait, so a mouse-side toggle must not flip back when you pick up the pen.
    bool autosmooth;

    // Speed falloff: how much a fast stroke lightens itself, 0..1 (0 = off, the default).
    // Applies only where there is no real pressure (mouse, finger), as a stand-in for the
    // lighter touch a fast pen stroke has. Retopo's quad size takes it from the pen too. Global: it describes the hand, not the brush.
    float speed_gain;

    // Max brush effect: the strength multiplier at FULL input — a mouse dab, or a pen
    // pressed to the stop. It is the ceiling of the pressure ramp, not a separate scale.
    // One value for both devices; the mouse lands at MOUSE_EFFECT_HOLDBACK of it.
    //
    // Applies to the additive-displacement brushes only (Draw/Inflate/Crease/Pinch) —
    // those accumulate without bound, so a ceiling is what stops full-strength dabs from
    // overshooting. Move/Limb read strength as a cursor-tracking ratio and
    // Smooth/Mask/Paint converge on a target, so capping those would just make them take
    // longer to reach the same place.
    //
    // Default 1.0: with the hold-back that is the old profiles' 0.6 mouse / 1.0 tablet.
    float max_effect;

    // Fast draw mode: skip per-pixel normal interpolation, use vertex normals directly
    bool fast_normals;      // N key toggle, off by default

    // LOD
    int current_lod;

    // Icosphere subdivision level (pre-lock selector, frozen after first stroke)
    int subdiv_level;

    // Multires level switch: +1 = up (Shift+D post-lock), -1 = down (D post-lock), 0 = none
    int level_switch_delta;

    // Debug: print multires stack state to stdout (F12)
    bool debug_multires_requested;

    // Debug: F9 cycles stride override, F10 picks test vertex under cursor
    bool debug_stride_cycle_requested;
    bool debug_pick_vertex_requested;

    // Debug: Y key toggles mesh verts+edges overlay
    bool show_debug_mesh;

    // Manual projection trigger (P post-lock): projects current truth down onto current level
    bool project_requested;

    // Remesh (/ key)
    bool remesh_requested;
    bool remesh_in_progress;
    float remesh_progress = 0.0f;   // 0..1 while a remesh job runs
    bool remesh_confirm_pending;    // only when the key has something to ask first (remesh_ask says what)
    bool remesh_confirmed = false;  // the prompt's Yes, riding on remesh_requested
    char remesh_ask[2][160] = {{0}, {0}};
    bool voxel_merge_from_key = false;   // the running merge is the Remesh key's, not the dialog's
    // Rebuild levels (Settings menu): a dense mesh with no levels gets a stack under it.
    // Remesh down to a coarse base, subdivide back up, shrinkwrap each level onto the
    // original. Rides remesh_in_progress for its guards and progress panel.
    bool rebuild_levels_requested = false;
    bool rebuild_levels_running   = false;
    int  rebuild_levels_count     = 3;   // levels above the new base
    bool rebuild_levels_chained   = false;  // fired by an SDF merge: keep the merge's rescue copy

    // Voxel merge (SDF join-for-print) — Merge button / J key
    bool voxel_merge_requested;
    bool voxel_merge_in_progress;
    bool voxel_merge_confirm_pending;
    bool voxel_merge_mirror;       // M (vs Y): symmetrise the result about x=0
    bool voxel_merge_surface_nets; // S toggles: Surface Nets vs Marching Cubes extractor (the Mode row)
    int  voxel_merge_pattern  = 0;     // G cycles the Pattern row (SdfPattern, sdf.h)
    int  voxel_merge_poles    = 0;     // P cycles the Poles row (SdfPoles)
    int  voxel_merge_quad_rings = 0;   // Q cycles Patch Layout's Rings row: 0 fewest poles, 1 balanced, 2 even
    bool voxel_merge_quad_fast = true;   // F flips Patch Layout's Quality row (High / Fast); Fast is the shipped pick (user, 2026-12-22): Fast skips the second size-fit pass
    bool voxel_merge_poles_on = true;  // O: the Poles toggle (off = no pole walk)
    int  voxel_merge_resolution;   // target cells along longest axis (see voxel_merge_step_resolution)
    int  voxel_merge_close_holes = 0;   // H in merge dialog: 0 Normal, 1 More, 2 Most (film models only)
    bool voxel_merge_subtract;     // '-' in merge dialog: carve unselected (red) meshes from the selected union
    bool voxel_merge_adaptive;     // D in merge dialog: chain the adaptive remesh after the merge (density field only)
    int  voxel_merge_rebuild_levels = 0;   // L in merge dialog: then rebuild this many subdiv levels (0 = off)

    // Mask operations
    bool mask_invert_requested;   // Ctrl+I
    bool mask_clear_requested;    // Ctrl+A (when mask brush active)

    // Interaction modes. Object mode (key 2) is two of them: SELECT is its arrow (pick,
    // move, turn) and INSERT is its shape tools (Sphere / Box / Cylinder); its dock
    // switches between them, and Esc from a shape goes back to the arrow.
    // RETOPO (key 4): sketch strokes on the sculpt, Build turns them into quads
    // (retopo.h).
    enum class InteractionMode { EDIT, INSERT, SELECT, RETOPO };
    InteractionMode interaction_mode;
    bool object_mode() const { return interaction_mode == InteractionMode::INSERT
                                   || interaction_mode == InteractionMode::SELECT; }
    // UV (key 5): RETOPO with this set, the way Paint is EDIT with paint_mode. It shows
    // the retopo mesh and its overlay but none of its tools: the pen orbits, retopo's
    // keys are dead, and its dock gives way to the UV panel. Only means anything in
    // RETOPO; enter_retopo_mode clears it.
    bool uv_mode = false;
    bool uv_on() const { return interaction_mode == InteractionMode::RETOPO && uv_mode; }
    bool retopo_tools_on() const { return interaction_mode == InteractionMode::RETOPO && !uv_mode; }

    // Insert-mode primitive selected in the shape picker (INSERT mode UI).
    enum class InsertShape { SPHERE, BOX, CYLINDER, TORUS, PYRAMID };   // the first kit's parts, in order
    static constexpr int kInsertShapes = 5;
    int insert_part = 0;      // which part Insert places: an index into kit_library().parts

    // Which sphere "sphere" means — persisted, and deliberately ONE setting for both
    // consumers: the ball the app opens with and the one the INSERT shape picker
    // spawns. Two knobs would let the two disagree, which is exactly the confusion
    // the user asked to avoid. Changing it re-aims insert immediately; the startup
    // mesh follows on the next launch (the current scene is not thrown away).
    // ICO is default: the icosphere has no pole pinch and is what brush feel was
    // tuned against. UV is the common stock 32x16 sphere, for edge-loop workflows.
    enum class SphereKind { ICO, UV };
    SphereKind sphere_kind;
    bool delete_mesh_requested;   // Delete key
    bool enter_pressed;           // Enter key (consumed per-frame)
    bool key_y_pressed;           // Y key (consumed per-frame, for prompts)
    bool key_n_pressed;           // N key (consumed per-frame, for prompts)

    InputState();

    void begin_frame();
    void end_frame();

    void switch_brush(BrushType to);
    // The mode buttons and keys 1 to 5, one place for every skin. Object: its arrow. Paint: EDIT with the
    // plain paint brush in hand (no bucket, no picker, no smooth lock). Sculpt: EDIT
    // and out of paint mode; the paint brush gives way to Draw, a Mask brush stays.
    void enter_paint_mode();
    void enter_sculpt_mode();
    void enter_object_mode();
    void enter_retopo_mode();
    void enter_uv_mode();
    int  uv_padding = 4;               // the UV panel's Padding: texture pixels kept between islands, at the bake size (saved in settings)
    bool uv_unwrap_requested = false;  // the UV panel's Unwrap (every mesh it shows, packed together)
    bool uv_repack_requested = false;  // its Re-pack: the shown layouts packed again, as they are
    bool uv_square_requested = false;  // the active mesh's Density or Floor was set, to these (UvSquare)
    float uv_density_to = 1.0f;
    int   uv_floor_to = 0;
    uint32_t uv_focus = 0;             // this mesh becomes the active one, the selection kept
    bool uv_pin_requested = false;     // P: pin / unpin the island picked in the panel or pointed at (draw_uv_dock)
    bool uv_atlas_requested = false;   // the Bake section's Atlas: every visible mesh with UVs into one square
    std::vector<uint32_t> uv_show;     // ...then those meshes are the selection, so the square shows them all (app_idle)
    bool uv_seams_clear_requested = false;  // its Clear seams
    bool uv_seams_cut_requested = false;    // C / the rail's scissors: marked edges become seams
    bool uv_seams_weld_requested = false;   // W / the rail's stitches: marked seams become plain edges
    bool uv_bake_requested = false;         // its Bake (settings in RetopoState::bake)
    bool uv_bake_cancel_requested = false;  // ...Stop, while one runs
    // The panel's big layout view: the frame it was last drawn on (it's out while that's
    // this frame or the last), and Esc for it. While it's out key_callback runs no
    // shortcuts. A frame stamp, not a flag, so a view that stops being drawn can't
    // leave the keys dead.
    int  uv_preview_frame = -10;
    bool uv_preview_esc = false;
    // The mouth's flat view (retopo mode): the same frame stamp, and Esc (or Q again) for it.
    int  mouth_view_frame = -10;
    bool mouth_view_esc = false;
    float mouth_pressure = 1.0f;   // the pen's, for painting in it (1 = a mouse)
    // What retopo mode's bar (always up in mode 0) and Space ask the main loop for.
    bool retopo_build_requested = false;
    bool retopo_fill_requested = false;    // H / the dock's Fill: quads over holes
    bool retopo_dissolve_requested = false;  // Del in mode 0: dissolve the picked edges
    int  retopo_symmetrize_request = 0;      // the panel's Symmetrize: +1 keep +X, -1 keep -X
    bool retopo_sym_open = false;            // its menu is up (set every frame it's drawn)...
    bool retopo_sym_twins = false;           // ...and the sculpt is a separate left and right (twins.h)
    bool retopo_sym_sculpt = true;           // then: copy the sculpt over too, not just the low-poly
    bool retopo_sym_bake = false;            // go on to UV mode, lay out and bake
    int  retopo_twins_request = 0;           // retopo_frame hands such a pair on to app_twins_frame: +1 / -1
    int  retopo_sym_then = 0;                // the bake after a Symmetrize: 1 = lay out, 2 = bake
    bool retopo_build_quiet = false;   // a slider asked: rebuild without the toast
    bool retopo_menu_request = false;  // a right-click on the quads: the bar opens their menu
    bool retopo_wand_request = false;  // the wand opened a hole's options: the bar shows them
    bool retopo_menu_auto = false;     // a stroke was just drawn: its sliders float by the pen
    // Wand copy / paste: a right-click opens the Copy / Paste menu; its picks and the
    // paste panel's slider moves come back to the main loop (they need the sculpt).
    bool retopo_clip_menu_request = false;
    bool retopo_copy_request = false;
    bool retopo_paste_request = false;
    bool retopo_paste_panel = false;   // a paste was just made: its sliders float by the pointer
    bool retopo_paste_redo = false;
    bool retopo_contour_panel = false; // contours just made: their counts float by the pointer
    bool retopo_contour_tip = false;   // the panel's Tip, as last set: what the next tube gets, on any mesh (saved in settings)
    bool retopo_contour_open = false;  // the wheel can still re-make them: Q / E turn them, not Wand / Erase
    int  retopo_contour_turn = 0;      // Q / E presses waiting: E +1, Q -1 (retopo_frame takes them)
    // Right button: where it went down, and a one-frame flag on release (retopo's menu
    // is a click, so main.cpp compares the two to tell it from a zoom drag).
    float mouse2_press_x = 0.0f, mouse2_press_y = 0.0f;
    bool mouse2_just_released = false;
    // Mode 0's dock tool. Smooth isn't one of these: it rides Shift, as in sculpt.
    enum class RetopoTool { DRAW, GRAB, CUT, ERASE, WAND, MASK, CONTOUR, POINTS };
    RetopoTool retopo_tool = RetopoTool::DRAW;
    // What the next stroke gets (RetopoStroke has the meaning of each), set in the tool
    // dock or by holding A / W. Its band is the brush Size as drawn, so no width here.
    // Rings go back to 1 after every stroke (user, 2026-10-25): more is a one-off.
    int   retopo_rings = 1;
    float retopo_density = 1.0f;
    // Partial quad retopo (Retopo rail): the sculpt's Mask brush picks the part, the floating button by the mask's box
    // lays it as quads into a new Retopo island (app_ops.cpp). partial_rect = that box on screen, set each frame.
    bool  partial_retopo = false;
    bool  partial_retopo_requested = false;
    bool  partial_retopo_running = false;
    float partial_retopo_size = 3.0f;      // quad size, % of the model's size
    bool  partial_retopo_sym = false;      // Symmetric: mirrored, a piece across the middle halved and twinned
    bool  partial_rect_ok = false;
    float partial_rect[4] = {0, 0, 0, 0};   // x0, y0, x1, y1
    bool retopo_export_requested = false;
    // Mesh layers dock (Sculpt / Select): a row clicked (its entity id; Ctrl = add to /
    // take out of the selection), a trash confirmed, a rename or eye changed (mark the
    // scene edited), the list folded. app_idle acts on the requests at the next IDLE frame.
    uint32_t mesh_layer_pick = 0;
    int      mesh_cycle = 0;   // Ctrl+Tab: steps down the Meshes list still to take (app_idle), negative = up
    bool     mesh_layer_pick_add = false;
    bool     mesh_layer_pick_range = false;  // Shift: every mesh from the active one to this row
    bool     mesh_dock_hovered = false;      // pointer over the dock: Ctrl+A means its meshes
    float    idle_for = 0.0f;                // seconds since anything happened (main's idle skip)
    bool     row_breathes = false;           // the layer lists' active row goes on breathing while the app sleeps (main sets it)
    bool     hold_picture = false;           // this frame keeps a copy of the scene for that (ui_backdrop::hold)
    uint32_t mesh_layer_delete = 0;
    uint32_t mesh_layer_rename = 0;          // this mesh takes mesh_layer_rename_to
    char     mesh_layer_rename_to[64] = {};
    bool     mesh_layers_changed = false;
    bool     mesh_dock_folded = false;
    uint32_t mesh_dock_fold = 0;             // this mesh's parts open or fold
    // A row's right-click menu: Copy (its id), Paste, Duplicate (= both, one frame).
    // The copy is a snapshot taken at Copy, so it survives File > Open: a mesh can go
    // from one project to another. mesh_clip_name says what's held ("" = nothing).
    uint32_t mesh_layer_copy = 0;
    bool     mesh_layer_paste = false;
    uint32_t mesh_layer_keep = 0;            // this mesh goes in the kit My parts
    uint32_t mesh_layer_swap = 0;            // this copy (and the selected ones with it) shows insert_part instead
    uint32_t mesh_layer_cut = 0;             // this mesh swaps Add and Cut (MeshEntity::cut)
    bool     insert_held = false;            // Insert has a part pressed down: the wheel is its depth
    float    insert_wheel = 0.0f;
    uint32_t mesh_layer_instance = 0;        // Linked copy: one more that shares this one's mesh
    char     mesh_clip_name[64] = {};
    // Which mode's shortcuts are live: Paint while painting (EDIT in paint mode), else
    // Sculpt (Insert and Select keep the sculpt keys, as before the split). Retopo has
    // its own, so no brush key reaches into it.
    KeyScope key_scope() const {
        if (interaction_mode == InteractionMode::RETOPO) return uv_mode ? KeyScope::Uv : KeyScope::Retopo;
        if (object_mode()) return KeyScope::Object;
        return paint_mode && interaction_mode == InteractionMode::EDIT ? KeyScope::Paint
                                                                      : KeyScope::Sculpt;
    }
    void clear_smooth_lock();  // drop the sticky smooth lock, re-aim the mirror
    // Re-point brush_strength/hardness/spacing (and the size, when per-brush sizes are
    // on) at per_brush[live_brush_slot()]. Idempotent; call it after anything that can
    // change which slot is live.
    void sync_live_settings();
    BrushType live_brush_slot() const;     // which per_brush slot the mirror reflects
    // Which brush_size_of[] slot to read and write. Same as live_brush_slot(), EXCEPT
    // that Smooth folds onto Draw so the two always share one size: you smooth what you
    // just drew, at the scale you drew it, and a held Shift must not resize the cursor
    // under your hand. Strength/hardness/spacing stay per-brush — only size is shared.
    BrushType size_slot() const;
    bool is_smooth_active() const;
    bool is_subtract_active() const;
    // Right-drag is zoom while either of these is held. A predicate rather than the
    // test written out three times, because every RMB consumer has to agree with it:
    // the zoom itself, SELECT mode's scale latch, and the paint swatch popup all have
    // to stand down, and one of them forgetting is a right-drag that zooms AND scales.
    bool zoom_modifier_held() const { return ctrl_held || alt_held; }
    const char* brush_name() const;
};

void setup_input_callbacks(GLFWwindow* window, InputState* state);
// What a left press starts (drag mode, bucket / picker flags), from on_model and the tool.
// The mouse callback runs it; main.cpp runs it again after a group hop (Scene::group_hop_target).
void input_latch_press(InputState& in);
// Edge wrap for held drags (input.cpp). Returns true on the frame the cursor jumped to
// the far edge — the caller skips that frame's motion.
bool wrap_cursor(GLFWwindow* window, InputState& input, int win_w, int win_h);
void setup_char_callback(GLFWwindow* window);
// Scripted pointer for CHISEL_AUTO_STROKE (bench.cpp): the real callbacks, fed by hand.
void input_inject_cursor(GLFWwindow* w, double x, double y);
void input_inject_left(GLFWwindow* w, bool down);
#if defined(__EMSCRIPTEN__)
// Re-take the GLFW cursor-pos callback from ImGui_ImplGlfw (call after ImGui init):
// on web both consumers are fed the DOM CSS-pixel position via chisel_set_pointer
// instead of GLFW's desynced backing-store coords.
void input_web_take_cursor_callback(GLFWwindow* window);
// Feed the mouse wheel to ImGui (call after ImGui init). Its GLFW backend ignores
// GLFW scroll on web and expects its own canvas wheel hook instead.
void input_web_feed_imgui_wheel();
#endif
