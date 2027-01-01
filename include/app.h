#pragma once
// The main loop's state, for the parts of the frame that live outside main.cpp
// (app_files.cpp, app_ops.cpp). Every member is a REFERENCE to a local of main():
// main() still owns them, in the order it always built them, and on web
// emscripten_set_main_loop_arg's simulate_infinite_loop keeps that stack alive, so
// the references stay good for the life of the app.
//
// A moved block opens with aliases for only what it uses, so its text stays as it was
// in main.cpp. Always `auto& x = a.x;`: a plain `auto x = a.x;` copies (a Mesh, every
// frame) and its edits go nowhere. Check: grep -nE 'auto [a-z_]+ = a\.' src/app_*.cpp
#include <cstdint>
#include <string>
#include <vector>

enum class AppState { IDLE, SCULPTING };

struct GLFWwindow;
struct InputState;
class  Scene;
struct Mesh;
struct MultiresStack;
struct Camera;
struct ComputeState;
struct BrushStroke;
struct AlphaLibrary;
class  ObjectXformStack;
struct VoxelMergeJob;
struct Vec3;
struct Renderer;
struct SceneSnapshot;
struct ProjectionStats;
struct TextOverlay;
struct RetopoState;

struct App {
    GLFWwindow*&      window;
    InputState&       input;
    Scene&            scene;
    Mesh*&            mesh;       // the active entity's; re-pointed after anything that rebuilds the scene
    MultiresStack*&   multires;   // likewise
    Camera&           camera;
    ComputeState&     compute;
    BrushStroke&      brush_stroke;
    AlphaLibrary&     alpha_lib;
    ObjectXformStack& xforms;
    VoxelMergeJob*&   vmerge_job;
    AppState&         app_state;
    Vec3&             mesh_center;
    float&            mesh_radius;
    bool&             screen_buffers_dirty;
    uint64_t&         clean_edit_mark;
    std::string&      cli_open_path;
    std::string&      default_browse_path;
    std::string&      current_project_path;
    std::string&      error_popup_msg;
    bool&             error_popup_trigger;
    Renderer&         renderer;
    SceneSnapshot&    rescue;
    int&              rescue_shown;
    int&              max_level;            // --max-level
    bool&             swallow_level_switch;
    bool&             remesh_chained_from_merge;
    TextOverlay&      text;
    float&            fps_display;
    Vec3&             rot_axis;     // Select-mode Q/E spin: view axis latched at spin start
    bool&             rot_active;
    double&           rot_last_time;
    std::vector<uint32_t>& rot_dirty;
    Vec3&             scale_pivot;  // latched on the first frame of an RMB scale drag
    uint64_t&         clean_retopo_rev; // scene.retopo_rev() as of the last save or load
#ifdef __EMSCRIPTEN__
    char            (&web_save_name)[96];
    char            (&web_export_name)[96];
#endif
#ifdef CHISEL_BACKEND_WEBGPU
    int&              fbw;        // the size the surface was last configured at
    int&              fbh;
#endif
};

// app_ops.cpp: the frame's shared helpers, once lambdas inside main()'s frame (or, for
// report_projection_check, a static of main.cpp).
void report_projection_check(const ProjectionStats& ps);
void app_refresh_active_gpu_residency(App& a);
void app_print_undo_top(App& a, const char* tag);
void app_take_rescue(App& a, const char* op);
void app_arm_geometry_handoff(App& a, const Mesh& m);
// Quad dyntopo (quad_dyntopo.h). Pen-down: check the mesh can take it and keep the quad
// view current. After a committed sculpt stroke: refine what it touched, push the undo
// entry that rides with the stroke's own.
// Pen-down with quad dyntopo on a quad mesh that has subdivision levels: opens the "collapse them?" prompt
// (once per mesh while quad dyntopo stays on) and returns true; the caller drops that stroke.
bool app_quad_dyntopo_ask_collapse(App& a);
void app_quad_dyntopo_pen_down(App& a);
void app_quad_dyntopo_after_stroke(App& a);
void app_quad_dyntopo_poll(App& a);   // writes back a pen-up its lay thread (web: the layout fiber) finished
bool app_background_job_ready();      // a threaded job finished, waiting for a drawn frame to take it in
void app_quad_dyntopo_after_smooth(App& a);   // a Smooth stroke: no re-lay, the cache just follows the positions
// The active mesh's topology changed under an undo / redo of such an entry (or the pass
// itself): mirror map, GPU buffers, residency, pick buffers.
void app_topology_changed(App& a);
// Retopo's Symmetrize where it reaches the sculpt (twins.h): copies one half over, puts a sculpt back
// that a retopo undo or redo asks for, and goes on to the bake when that was ticked. Each frame, after retopo_frame.
void app_twins_frame(App& a);

// app_ops.cpp: the frame's one-shot user operations, each called where it ran in main.
void app_ops_paint_clicks(App& app, int win_w, int win_h);   // C colour picker, fill bucket
void app_ops_levels_and_views(App& a, int win_w, int win_h);   // D / Shift-D, delete top level, F focus, F1-F3 views
void app_ops_remesh_and_merge(App& a);   // remesh run, SDF merge kick-off + per-frame step

// app_files.cpp: open/import, the dev auto-import hooks, save, save-as, incremental
// save, export, and their dialogs (native file browser, web name prompts + picker).
void app_files_frame(App& a);
struct ProjectData;
// The scene as a .chisel holds it, copied out (Save and the autosave share it).
void app_build_project(App& a, ProjectData& proj);
// Native autosave: call while the app idles, with the seconds since the last input.
void app_autosave_tick(App& a, double idle_secs);

// app_render.cpp: cursor visibility, the scene pass, overlays and dialogs, then (after
// app_files_frame) the button islands, panels, error popup, ImGui render and present.
void app_render_frame(App& a, int win_w, int win_h, bool imgui_wants_mouse);
// A frame while the app sleeps: the kept picture of the scene with the last UI over it. No
// mesh is drawn and no UI built. False if there is no picture to show.
bool app_sleep_frame(App& a, int win_w, int win_h);

// app_idle.cpp: the IDLE state's update (camera drags, Select-mode move / scale / spin,
// mask ops, undo/redo, IDLE-only one-shots). dx, dy = this frame's mouse delta.
void app_idle_update(App& a, int win_w, int win_h, float dx, float dy);
