#ifdef CHISEL_BACKEND_WEBGPU
#if defined(__EMSCRIPTEN__)
// Web target: the browser IS the WebGPU implementation (emdawnwebgpu). No X11
// native handles, no wgpu-native extension header — the surface comes from a
// canvas CSS selector, and the event loop is the browser's.
#include <GLFW/glfw3.h>
#include <webgpu/webgpu.h>
#include <emscripten.h>
#include <emscripten/html5.h>
#else
// A Linux desktop session is either X11 or Wayland and GLFW picks at runtime,
// so expose BOTH native handle sets and choose the matching surface source
// below. Exposing only X11 builds fine on a Wayland box and fails at runtime.
// Windows has the one platform: an HWND surface.
#if defined(_WIN32)
  #ifndef NOMINMAX
  #define NOMINMAX
  #endif
  #define GLFW_EXPOSE_NATIVE_WIN32
#else
  #define GLFW_EXPOSE_NATIVE_X11
  #define GLFW_EXPOSE_NATIVE_WAYLAND
#endif
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#include <webgpu/webgpu.h>
#include <webgpu/wgpu.h>   // wgpu-native extensions (wgpuDevicePoll / ProcessEvents)
#endif
#include "gpu/gpu.h"       // device_from_webgpu + surface-format/depth setters
#else
#if defined(_WIN32)
  #ifndef NOMINMAX
  #define NOMINMAX
  #endif
  #define GLFW_EXPOSE_NATIVE_WIN32
#endif
#include <glad/glad.h>
#include <GLFW/glfw3.h>
#if defined(_WIN32)
#include <GLFW/glfw3native.h>   // glfwGetWin32Window, for MouseHistory
#endif
#endif
#include <csignal>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <climits>
#include <cctype>
#include <algorithm>
#include <string>

#include "mesh.h"
#include "camera.h"
#include "renderer.h"
#include "input.h"
#include "settings.h"
#include "session_files.h"
#include "text_overlay.h"
#include "brush.h"
#include "tablet.h"
#include "undo.h"
#include "multires_stack.h"
#include "remesh.h"
#include "compute.h"
#include "chisel_debug.h"
#include "scene.h"
#include "sdf.h"
#include "insert_controller.h"
#include "ui_overlay.h"
#include "ui_skin.h"
#include "retopo.h"
#include "web_bridge.h"
#include "gpu/wgpu_surface.h"
#include "app.h"
#include "recorder.h"
#include "ui_backdrop.h"
#include "debug_console.h"
#include "bench.h"
#include "imgui.h"
#include "imgui_internal.h"   // InputEventsQueue: the idle frame skip reads it
#include "imgui_impl_glfw.h"
#ifdef CHISEL_BACKEND_WEBGPU
#include "imgui_impl_wgpu.h"
#else
#include "imgui_impl_opengl3.h"
#endif
#include "ImGuiFileDialog.h"
#include "brush_alpha.h"
#include "project_file.h"
#include "scene_snapshot.h"
#include "object_xform.h"
#include <string>
#include <filesystem>

// Pen-pressure response curve. Pressure (0..1) maps to independent multipliers for
// brush strength and size. Floors differ on purpose: a feather-light touch should
// fade strength to near-nothing while keeping a usable footprint, so a light pass
// smooths/shades broadly and a hard press digs in. GAMMA shapes the ramp (1.0 =
// linear; the xf86-input-wacom pressure curve is already applied driver-side).
static constexpr float PRESSURE_STR_FLOOR  = 0.05f;
static constexpr float PRESSURE_SIZE_FLOOR = 0.40f;
static constexpr float PRESSURE_GAMMA      = 1.0f;

// Speed falloff (InputState::speed_gain): strength x 1 / (1 + gain * speed / REF), so at
// full gain a stroke at SPEED_REF px/s lands at half strength. Speed is screen px/s,
// smoothed over SPEED_TAU so one jerky frame doesn't pulse the stroke; the floor keeps a
// flick from vanishing outright. SPEED_REF and SPEED_TAU are in input.h: Retopo draws by them too.
static constexpr float SPEED_FLOOR = 0.10f;
static constexpr float SPEED_SIZE_FLOOR = 0.80f;   // a fast stroke thins, never by more than a fifth
struct StrokeSpeed { float px_s = 0.0f; float x = 0.0f; float y = 0.0f; double t = 0.0; };
static StrokeSpeed g_stroke_speed;
// The same smoothing run while hovering, so a stroke pressed mid-motion starts at the speed
// the hand already had instead of 0 (full strength). A pause before pressing decays it to
// ~0 on its own. A sample faster than SPEED_TELEPORT is a warp (slider return, window
// re-entry), not a hand; anything near that speed already sits at the floor.
static constexpr float SPEED_TELEPORT = 15000.0f;
static StrokeSpeed g_hover_speed;
// Speed falloff's soft landing, the mirror of a stroke's end: the hand is slowest right at
// the press, so the speed term alone let every mouse stroke open at full strength and
// width. Instead a stroke starts as if the hand were already moving at START_RAMP_SPEED,
// an imagined speed that fades to 0 over START_RAMP_S (easing off, (1-u)^2); the speed term
// takes the faster of it and the real one. So the start lands lighter, a little feathered
// and thinner (never under SPEED_SIZE_FLOOR) by the very rules that taper a fast end.
// Same gate as the speed term: no real pressure, not Move/Limb, not Stipple.
static constexpr float START_RAMP_S     = 0.7f;
static constexpr float START_RAMP_SPEED = 1200.0f;   // px/s: at full gain the first dab is ~1/4 strength
static constexpr float CLAY_LANDING_SIZE_FLOOR = 0.5f; // Clay's landing narrows further (see the dab loop)
static double g_stroke_t0 = 0.0;   // when the stroke went down (glfwGetTime)

// The old MOUSE_STRENGTH_SCALE (0.6) lived here. It is now MOUSE_EFFECT_HOLDBACK
// (input.h) under the one "max brush effect" slider (InputState::max_effect).
// Dab spacing is stepped in SCREEN pixels but every dab deposits into a WORLD-space
// sphere, so the step has to be foreshortening-corrected — see the block in the dab
// loop. MIN_COS floors the correction (at most 1/0.30 ≈ 3.3x the dab count near a
// silhouette); DAB_COUNT_MAX is a hard budget on top of that, since each dab is a
// full-vertex-array dispatch.
static constexpr float DAB_SPACING_MIN_COS = 0.30f;
static constexpr int   DAB_COUNT_MAX       = 64;
// Frame time the dab budget steers toward once a stroke starts to drag (see the time
// budget in the stroke loop). Well under any GPU job timeout, and still interactive.
static constexpr double DAB_FRAME_TARGET_MS = 100.0;
// Stipple Scatter: most stamps one frame may lay (dabs x copies). See the dab loop.
static constexpr int   STIPPLE_STAMPS_MAX  = 256;

// The spacing the strength defaults were tuned at, and the fixed reference the dab-
// density compensation normalises against. Must track BrushSettings::spacing's
// constructor default: at s == SPACING_REF the compensation is exactly 1.0, so the
// shipped feel is the thing being preserved.
static constexpr float SPACING_REF = 0.25f;

// From input.cpp
extern float input_consume_scroll();
extern void input_slider_probe_tick();   // TEMPORARY Windows slider-return probe
extern void input_slider_capture_tick(GLFWwindow* w);   // Win32 deferred slider capture
extern void input_slider_pen_lock_tick();   // Linux X11 window: the pen cursor lock's socket
extern void input_relpen_frame(GLFWwindow* w);          // native relative pen (input.cpp)
#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
extern bool input_relpen_on();
#endif
void setup_char_callback(GLFWwindow* window);

// From window_icon.cpp — sets the GLFW window icon from the embedded PNG.
void set_window_icon(GLFWwindow* window);



// Pointer samples per stroke frame, printed once per stroke. Says whether the path the
// dab loop walks is dense: a mouse at 125-1000 Hz gives several samples per frame at
// 20-60 fps, while a device (or browser) that reports once per frame gives 1, and then
// fast curves facet again. One line per stroke; remove once the numbers are known.
struct PathStats {
    uint32_t frames = 0, samples = 0, max_per_frame = 0;
    void frame(int n) {
        frames++;
        samples += (uint32_t)n;
        if ((uint32_t)n > max_per_frame) max_per_frame = (uint32_t)n;
    }
    void report() {
        if (frames)
            std::printf("[path] %u stroke frames, %.1f pointer samples/frame (max %u)\n",
                        frames, (double)samples / frames, max_per_frame);
        *this = PathStats();
    }
};
static PathStats g_path_stats;

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
// Windows does not queue mouse motion: WM_MOUSEMOVE is synthesized once per message
// pump from the latest position, so glfwPollEvents hands the cursor callback ~1
// position per frame however fast the mouse reports (a 500 Hz mouse at 75 fps: 1 of
// ~6.6 positions), and InputState::path_x is as sparse as no path at all — fast
// small-brush strokes facet into corners. The system still records every reported
// position; GetMouseMovePointsEx returns that history (newest first, 64 deep), so after
// each poll the frame's path is rebuilt from it. Linux/X11/Wayland deliver every event
// and need none of this.
struct MouseHistory {
    MOUSEMOVEPOINT last = {};
    bool have_last = false;

    // Forget the history position (after a cursor teleport), so the next frame only
    // takes points reported after it.
    void forget() { have_last = false; }

    void pull(GLFWwindow* window, InputState& input) {
        if (input.slider_mode != InputState::SliderMode::NONE ||
            glfwGetInputMode(window, GLFW_CURSOR) == GLFW_CURSOR_DISABLED) {
            have_last = false;
            return;
        }
        POINT cur;
        if (!GetCursorPos(&cur)) return;
        MOUSEMOVEPOINT in = {};
        in.x = cur.x & 0xFFFF;
        in.y = cur.y & 0xFFFF;
        MOUSEMOVEPOINT buf[64];
        const int n = GetMouseMovePointsEx(sizeof(MOUSEMOVEPOINT), &in, buf, 64,
                                           GMMP_USE_DISPLAY_POINTS);
        if (n <= 0) return;   // cursor not in the history (e.g. a SetCursorPos): keep GLFW's
        int fresh = 1;
        if (have_last) {
            fresh = 0;
            while (fresh < n && !(buf[fresh].x == last.x && buf[fresh].y == last.y &&
                                  buf[fresh].time == last.time))
                fresh++;
        }
        last = buf[0];
        have_last = true;
        if (fresh <= 1) return;   // nothing GLFW didn't already deliver
        // A relative pen: the history is where the OS pointer (the tip) went, not where
        // Chisel's cursor went. Its path comes from PenPath below.
        if (input_relpen_on()) return;

        HWND hwnd = glfwGetWin32Window(window);
        input.path_n = 0;
        for (int i = fresh - 1; i >= 0; --i) {
            // display points are 16-bit; sign-extend for monitors left of / above primary
            POINT p = { buf[i].x > 32767 ? buf[i].x - 65536 : buf[i].x,
                        buf[i].y > 32767 ? buf[i].y - 65536 : buf[i].y };
            ScreenToClient(hwnd, &p);
            input.push_path(p.x, p.y);
        }
    }
};
static MouseHistory g_mouse_history;

// The pen's path, from the tablet's own reports.
//
// With the driver in Pen mode the pointer history above holds next to nothing for the
// pen: 1.7 positions a frame against 13 for the mouse (2026-11-13), so a fast pen stroke
// was laid through one point per frame and came out in chunks. With the driver in Mouse
// mode the history does fill, but its lookup sometimes misses and hands over the whole
// hover path between two strokes, drawn as a dotted line (2026-11-16, with PenPath cut).
// WinTab queues every report the pen makes (tablet_packets), and the frame's path is
// rebuilt from those.
//
// The scale is the one the WinTab context states (px per report unit). Only which way
// each axis runs is learned, from the sign of report step x pointer step over a few
// frames of motion. No fitting. Without a stated scale the pointer history stays.
//
// Only steps are used, never positions: the path is hung back from the cursor, its last
// point ON the cursor, each earlier point one report's step behind. For a relative pen
// the cursor is Chisel's own and the steps take its sensitivity.
struct PenPath {
    bool have_prev = false;
    long prev_px = 0, prev_py = 0;     // the last report of the previous frame
    POINT prev_cur = {};               // the OS pointer then
    unsigned long prox_seen = 0;
    double vote[2] = {0, 0};           // decayed sum of report step x pointer step
    int votes[2] = {0, 0};             // frames with motion on the axis
    int sign[2] = {0, 0};              // learned direction, 0 = not yet

    void apply(InputState& input, Tablet& tablet) {
        const long* xs = nullptr;
        const long* ys = nullptr;
        const int n = tablet_packets(&xs, &ys);
        const unsigned long prox = tablet.proximity_changes();
        const bool prox_changed = prox != prox_seen;
        prox_seen = prox;
        if (n <= 0) return;
        POINT cur;
        if (!GetCursorPos(&cur)) return;

        // Learn the direction from this frame's step of both. Not across a lift.
        if (have_prev && !prox_changed) {
            const double dp[2] = { (double)(xs[n - 1] - prev_px), (double)(ys[n - 1] - prev_py) };
            const double dc[2] = { (double)(cur.x - prev_cur.x), (double)(cur.y - prev_cur.y) };
            for (int a = 0; a < 2; a++) {
                if (dp[a] == 0.0 || dc[a] == 0.0) continue;
                vote[a] = vote[a] * 0.95 + (dp[a] * dc[a] > 0.0 ? 1.0 : -1.0);
                if (votes[a] < 4) votes[a]++;
                const int s = votes[a] < 4 ? 0 : vote[a] > 2.0 ? 1 : vote[a] < -2.0 ? -1 : sign[a];
                if (s != sign[a]) {
                    // TEMPORARY diagnostics.
                    std::printf("[penpath] t=%.3f %c runs %s\n", glfwGetTime(), a ? 'y' : 'x',
                                s > 0 ? "with the pointer" : s < 0 ? "against the pointer" : "?");
                    std::fflush(stdout);
                    sign[a] = s;
                }
            }
        }
        have_prev = true;
        prev_px = xs[n - 1];
        prev_py = ys[n - 1];
        prev_cur = cur;

        double unit[2] = {0, 0};
        if (!tablet_unit_px(&unit[0], &unit[1]) || unit[0] <= 0.0 || unit[1] <= 0.0) return;
        if (!sign[0] || !sign[1] || prox_changed) return;
        if (input.active_device != InputDevice::TABLET) return;
        if (input.slider_mode != InputState::SliderMode::NONE || input.release_tail) return;

        // Even a single report replaces the pointer history's path: that is where the
        // stray hover batches came from.
        const double gain = input_relpen_on() ? (double)input.pen_sensitivity : 1.0;
        const double kx = sign[0] * unit[0] * gain, ky = sign[1] * unit[1] * gain;
        const double ex = input.mouse_x, ey = input.mouse_y;
        input.path_n = 0;
        for (int i = 0; i < n; i++)
            input.push_path(ex + (double)(xs[i] - xs[n - 1]) * kx,
                            ey + (double)(ys[i] - ys[n - 1]) * ky);
    }
};
static PenPath g_pen_path;
#endif

// Sample depth at a pixel to decide if the cursor is on the model. Returns false
// when no fresh sample is available this frame — the caller keeps the previous
// on_model value (matters on webgpu, where the plane cache lands a frame or two
// after the screen-buffer render; forcing false there would drop the sculpt latch
// between rapid consecutive strokes).
static bool sample_on_model(Renderer& renderer, int x, int y, int screen_h, bool* on_model) {
    // The on-model latch samples the screen-target's linear-depth attachment
    // (0, `-viewPos.z`, cleared to 1000) via the renderer's CPU plane cache — no
    // in-frame readback on either backend. (GL used to glReadPixels the swapchain
    // depth here: one more per-frame sync, gone with the shared plane cache.)
    (void)screen_h;
    float d = 1000.0f;
    if (!renderer.sample_depth(x, y, &d)) return false;
    *on_model = d < 500.0f;  // clear = 1000; geometry linear-depth is « far plane (~100)
    return true;
}

#if !defined(__EMSCRIPTEN__) && !defined(_WIN32)
// Set by SIGTERM / SIGHUP, consumed by the frame loop (a handler may only touch a
// sig_atomic_t; the dialog is raised from the loop).
static volatile std::sig_atomic_t g_quit_signal = 0;
#endif


int main(int argc, char* argv[]) {
    recorder::init(argc, argv);   // first: a replay swaps in the recorded command line and CHISEL_* switches
    debug_console::init();
    bench::init();
    bool cli_use_topology = true;
    int max_level = MULTIRES_MAX_LEVEL;
    std::string cli_open_path;
    bool cli_force_x11 = false;
#ifdef CHISEL_DEBUG_MULTIRES
    // Debug builds default to a tiny GPU undo ring so the wrap/evict path gets
    // exercised in a few big strokes (no flags needed). --toaster/--ring-mb still override.
    UndoStack::ring_max_bytes = 4ull * 1024ull * 1024ull;
#endif
    (void)cli_force_x11;   // only read on Linux with GLFW 3.4+
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--mirror=spatial") == 0)
            cli_use_topology = false;
        else if (std::strcmp(argv[i], "--toaster") == 0) {
            UndoStack::max_bytes      = 256ull * 1024ull * 1024ull;  // CPU history cap
            UndoStack::ring_max_bytes =  64ull * 1024ull * 1024ull;  // GPU ring cap
        }
        else if (std::strncmp(argv[i], "--ring-mb=", 10) == 0) {
            // debug/test: shrink the GPU undo ring to force a wrap+evict quickly
            unsigned long mb = std::strtoul(argv[i] + 10, nullptr, 10);
            if (mb > 0) UndoStack::ring_max_bytes = (size_t)mb * 1024ull * 1024ull;
        }
        else if (std::strncmp(argv[i], "--max-level=", 12) == 0) {
            // Lower (or keep) the subdivision-level cap; the default is already
            // the 12 maximum. The tri-count guards refuse what memory can't hold.
            long lv = std::strtol(argv[i] + 12, nullptr, 10);
            if (lv >= 1 && lv <= 12) max_level = (int)lv;
            else std::printf("[cli] ignoring --max-level=%s (want 1..12)\n", argv[i] + 12);
        }
        else if (std::strcmp(argv[i], "--x11") == 0)
            cli_force_x11 = true;  // Linux: run on X11 even in a Wayland session
        else if (argv[i][0] != '-')
            cli_open_path = argv[i];  // project/model to open once the scene is up
    }
    if (max_level != MULTIRES_MAX_LEVEL)
        std::printf("[multires] subdivision cap: L%d (--max-level)\n", max_level);
    if (!cli_use_topology)
        std::printf("[mirror] using spatial-hash fallback (--mirror=spatial)\n");
    std::printf("[undo] history budget: %zu MB CPU / %zu MB GPU ring%s\n",
                UndoStack::max_bytes / (1024 * 1024),
                UndoStack::ring_max_bytes / (1024 * 1024),
                UndoStack::max_bytes < 1024ull * 1024ull * 1024ull ? " (--toaster)" : "");

    // Init GLFW
    // GLFW errors went nowhere before this. That matters more than it sounds: several
    // GLFW calls fail by emitting an error and doing nothing, rather than returning a
    // status — glfwSetCursorPos under Wayland is exactly one of those. A silent no-op is
    // indistinguishable from a working call until the symptom shows up somewhere else.
    glfwSetErrorCallback([](int code, const char* desc) {
        std::printf("[glfw] error %d: %s\n", code, desc ? desc : "(none)");
        std::fflush(stdout);
    });

#if defined(__linux__) && !defined(__EMSCRIPTEN__) && (GLFW_VERSION_MAJOR > 3 || GLFW_VERSION_MINOR >= 4)
    // One binary for X11 and Wayland (the AppImage). In a Wayland session GLFW asks for
    // Wayland ONLY and does not fall back by itself, so a host without libxkbcommon or
    // with an old libwayland would not start at all: retry on X11 (XWayland).
    // --x11 forces X11 from the start, the way out if Wayland misbehaves.
    if (cli_force_x11)
        glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
    bool glfw_ok = glfwInit();
    if (!glfw_ok) {
        std::printf("[glfw] init failed, retrying on X11\n");
        glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
        glfw_ok = glfwInit();
    }
    if (!glfw_ok) {
#else
    if (!glfwInit()) {
#endif
        std::fprintf(stderr, "Failed to init GLFW\n");
        return 1;
    }

// glfwGetPlatform is GLFW 3.4+; distro 3.3 packages (Ubuntu/Mint 24.04) still exist.
#if !defined(__EMSCRIPTEN__) && (GLFW_VERSION_MAJOR > 3 || GLFW_VERSION_MINOR >= 4)
    // Which platform GLFW actually picked decides what the window system will let the
    // app do — cursor warping above all. This was only ever printed on the wgpu path,
    // so the GL build gave no way to tell native Wayland from XWayland.
    {
        const int plat = glfwGetPlatform();
        const char* name = plat == GLFW_PLATFORM_WAYLAND ? "Wayland"
                         : plat == GLFW_PLATFORM_X11     ? "X11"
                         : plat == GLFW_PLATFORM_COCOA   ? "Cocoa"
                         : plat == GLFW_PLATFORM_WIN32   ? "Win32" : "unknown";
        std::printf("[win] GLFW platform: %s\n", name);
    }
#endif

#ifdef CHISEL_BACKEND_WEBGPU
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);  // WebGPU owns the surface; no GL context
#else
    // GL 4.3 is where compute shaders and SSBOs became core, and the kernels are
    // all #version 430. On a 3.3 context they ran through extensions, outside the
    // spec. 4.3 also makes KHR_debug core, which init below relies on. A driver
    // without 4.3 falls back to 3.3 at window creation (compute then gates off).
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
  #ifdef CHISEL_DEBUG
    const bool gl_debug_verbose = true;
  #else
    const char* gl_debug_env = std::getenv("CHISEL_GL_DEBUG");
    const bool gl_debug_verbose = gl_debug_env && gl_debug_env[0] == '1';
  #endif
    // A debug context makes some drivers (NVIDIA above all) report more, at a
    // speed cost, so only the verbose mode asks for one.
    if (gl_debug_verbose) glfwWindowHint(GLFW_OPENGL_DEBUG_CONTEXT, GLFW_TRUE);
#endif

    // WM_CLASS must match StartupWMClass=Chisel in chisel.desktop so the running
    // window groups under the launcher entry in the taskbar/dock (X11). No window
    // manager in a browser — these hints don't exist in Emscripten's GLFW.
#if !defined(__EMSCRIPTEN__)
    glfwWindowHintString(GLFW_X11_CLASS_NAME, "Chisel");
    glfwWindowHintString(GLFW_X11_INSTANCE_NAME, "Chisel");
  #ifdef GLFW_WAYLAND_APP_ID
    // Wayland ignores glfwSetWindowIcon; the compositor finds the titlebar/taskbar
    // icon by matching app_id to a .desktop file name. "chisel" = chisel.desktop
    // (the one AppRun installs). Without it KWin shows its generic "W" icon.
    glfwWindowHintString(GLFW_WAYLAND_APP_ID, "chisel");
  #endif
#endif

    // Initial window size.
#if defined(__EMSCRIPTEN__)
    // Emscripten's GLFW shim has no real monitor and returns a NULL video mode
    // (libglfw.js: glfwGetVideoMode => 0), so mode->width/height read 0 and
    // glfwCreateWindow(0,0) fails ("width <= 0 ... return 0"). Size from the browser
    // viewport instead; the in-loop resize handler tracks the canvas thereafter.
    int init_w = EM_ASM_INT({ return window.innerWidth  | 0; });
    int init_h = EM_ASM_INT({ return window.innerHeight | 0; });
    if (init_w <= 0) init_w = 1280;
    if (init_h <= 0) init_h = 720;
#else
    // Get primary monitor for fullscreen
    GLFWmonitor* monitor = glfwGetPrimaryMonitor();
    const GLFWvidmode* mode = glfwGetVideoMode(monitor);
    int init_w = mode->width, init_h = mode->height;
#endif

    // Start windowed but maximized (easier for development)
#if !defined(__EMSCRIPTEN__)
    // Actually maximized: a window sized to the full video mode is taller than the work
    // area once the title bar and borders are added, so it hangs under the taskbar —
    // and in that state the Intel Vulkan driver on Windows reports the swapchain
    // suboptimal and shows black triangles while orbiting/sculpting (gone after a
    // maximize). GNOME auto-maximizes a screen-sized window and hid this on Linux;
    // KWin doesn't, so Plasma showed the overhang.
    glfwWindowHint(GLFW_MAXIMIZED, GLFW_TRUE);
#endif
    GLFWwindow* window = glfwCreateWindow(init_w, init_h, "Chisel Weasel", nullptr, nullptr);
#ifdef CHISEL_BACKEND_GL
    if (!window) {
        std::printf("[gl] no GL 4.3 context, retrying with 3.3 (GPU brushes will be off)\n");
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        window = glfwCreateWindow(init_w, init_h, "Chisel Weasel", nullptr, nullptr);
    }
#endif
    if (!window) {
        std::fprintf(stderr, "Failed to create window\n");
        glfwTerminate();
        return 1;
    }
#ifndef __EMSCRIPTEN__
    // Closes the window when main returns, after everything declared below: the renderer and
    // the text overlay free their GL objects as they go, and with the window (its context)
    // already gone that crashed on every quit.
    struct WindowCloser {
        GLFWwindow* w;
        ~WindowCloser() { glfwDestroyWindow(w); glfwTerminate(); }
    } window_closer{window};
#endif
    set_window_icon(window);
    recorder::window_created(window);

#ifdef CHISEL_BACKEND_WEBGPU
    // ---- WebGPU: instance -> surface(X11) -> adapter -> device -> seam ----
    // (mirrors src/gpu/wgpu_window.cpp; the seam owns resources, the window owns
    // surface/device creation + per-frame acquire/present.)
    int fbw = init_w, fbh = init_h;
    glfwGetFramebufferSize(window, &fbw, &fbh);
    if (!wgpu_init(window, fbw, fbh)) return 1;   // gpu/wgpu_surface.cpp
    // CHISEL_VERSION is baked at CONFIGURE time from git describe, so a build tree
    // configured before a tag keeps reporting the old one — reconfigure, do not just rebuild.
    std::printf("Chisel Weasel %s (WebGPU)\n", CHISEL_VERSION);
#else
    glfwMakeContextCurrent(window);
    // vsync (off for a CHISEL_PERF_VSYNC=0 run, and for a replay: it plays as fast as frames go)
    glfwSwapInterval(bench::vsync() && !recorder::replaying() ? 1 : 0);

    // Load OpenGL
    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        std::fprintf(stderr, "Failed to load OpenGL\n");
        return 1;
    }

    std::printf("Chisel Weasel %s\n", CHISEL_VERSION);
    std::printf("OpenGL %s\n", glGetString(GL_VERSION));
    std::printf("Renderer: %s\n", glGetString(GL_RENDERER));

    chisel_init_gl_debug(gl_debug_verbose);   // driver error reports, see chisel_debug.h
    gpu::set_app_device(gpu::gl_device());
    // Capture SSBO size limits for the subdivision guard. GL 4.3 enum: on a plain
    // 3.3 context the query fails silently (GL_INVALID_ENUM) and the value keeps
    // its conservative fallback — matching compute being unavailable there anyway.
    {
        GLint64 ssbo_max = (GLint64)(128ll << 20);
        glGetInteger64v(GL_MAX_SHADER_STORAGE_BLOCK_SIZE, &ssbo_max);
        gpu::DeviceLimits dl;
        dl.max_buffer_size          = (uint64_t)ssbo_max;
        dl.max_storage_binding_size = (uint64_t)ssbo_max;
        // Intel's GL driver gives 65535 here, the spec minimum; others give far more.
        // x and y both matter: dispatch_1d folds a long row into y.
        GLint gx = 65535, gy = 65535;
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 0, &gx);
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 1, &gy);
        if (gx > 0 && gy > 0) dl.max_workgroups_per_dim = (uint32_t)std::min(gx, gy);
        gpu::set_device_limits(dl);
        dl = gpu::device_limits();  // re-read: the dev-hook clamp may have applied
        std::printf("[gpu] device limits: maxStorageBlock %llu MB, %u workgroups per dimension\n",
                    (unsigned long long)(dl.max_storage_binding_size >> 20),
                    dl.max_workgroups_per_dim);
    }
#endif

    ComputeState compute;
    compute.init();
    if (compute.supported) {
        compute.init_draw_accum();
        compute.init_draw_apply();
        compute.init_draw_mirror_apply();
        compute.init_draw_accum_symmetrize();
        compute.init_smooth();
        compute.init_stroke_smooth();
        compute.init_fold_guard();
        compute.init_mirror_project();
        compute.init_dirty_args();
        compute.init_normals_expand();   // after dirty_args: it dispatches indirect
        compute.init_touched_fold();     // after dirty_args: it dispatches indirect
        compute.init_lists();
        compute.init_block_cull();
        compute.init_crease();
        compute.init_pinch();
        compute.init_move();
        compute.init_limb();
        compute.init_pose();
        compute.init_mask();
        compute.init_density();
        compute.init_color();
        compute.init_compute_normals();
        compute.init_multires_diff();
        compute.init_multires_apply();
        compute.init_cascade();
        compute.init_alpha();   // shared brush-alpha stamp buffers (all dab kernels)
        compute.undo_ring_set_budget(UndoStack::ring_max_bytes);  // blood-moon 3b-iv (decoupled)
        compute.undo_ring_selftest();                        // no-op in release
        compute.init_remesh_select();
        compute.init_remesh_grow_selection();
        compute.init_remesh_mirror_selection();
        compute.init_remesh_find_pinned();
        compute.init_remesh_smooth_weights();
        compute.init_remesh_smooth();
        compute.init_remesh_seam_snap_weld();
    }

    // Init systems
    InputState input;
    // Before anything reads the brush fields. Missing/corrupt storage is a no-op that
    // leaves the constructor defaults standing, so there is nothing to check here.
    settings_load(input);
#ifdef CHISEL_DEBUG
    input.debug_instance = true;
#else
    const char* debug_env = std::getenv("CHISEL_DEBUG");
    input.debug_instance = debug_env && debug_env[0] == '1';
#endif
    // Dev: the phone layout on desktop, for layout work (touch mode is otherwise web-only).
    if (std::getenv("CHISEL_TOUCH_UI")) input.touch_mode = true;
#ifdef __EMSCRIPTEN__
    g_settings_input = &input;   // arms the pagehide flush above
    // A phone starts in touch mode rather than at the first finger, so its saved UI
    // scale (touch-only) is in force from the first frame instead of only after a tap.
    // Same media query the shell uses to show the modifier buttons up front.
    if (EM_ASM_INT({ return (window.matchMedia && matchMedia('(pointer: coarse)').matches) ? 1 : 0; }))
        input.touch_mode = true;
#endif
    setup_input_callbacks(window, &input);
    setup_char_callback(window);
#if !defined(__EMSCRIPTEN__) && !defined(_WIN32)
    // Logout / shutdown / `kill` ask first, like the title-bar X. SIGINT (Ctrl+C in a
    // terminal) is left alone: that is the developer's hard stop.
    std::signal(SIGTERM, [](int) { g_quit_signal = 1; });
    std::signal(SIGHUP,  [](int) { g_quit_signal = 1; });
#endif

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    // Persist imgui.ini in the user's config dir (XDG) rather than the CWD, so the
    // window layout survives regardless of where the app is launched from and works
    // under a read-only AppImage mount. Static so the backing string outlives the
    // context — ImGui keeps the pointer and re-reads it on every settings save.
    static std::string imgui_ini;
    {
        const char* xdg  = std::getenv("XDG_CONFIG_HOME");
        const char* home = std::getenv("HOME");
        std::string base = (xdg && *xdg)   ? std::string(xdg)
                         : (home && *home) ? std::string(home) + "/.config"
                         :                   std::string();
#ifdef _WIN32
        // Windows has neither XDG_CONFIG_HOME nor HOME — use %APPDATA%.
        if (base.empty()) {
            const char* appdata = std::getenv("APPDATA");
            if (appdata && *appdata) base = appdata;
        }
#endif
        if (!base.empty()) {
            std::string dir = base + "/chisel";
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);  // harmless if it already exists
            imgui_ini = recorder::imgui_ini(dir + "/imgui.ini");   // a replay starts from the recorded layout
            ImGui::GetIO().IniFilename = imgui_ini.c_str();
        }
        // else (no config dir resolvable): leave ImGui's default ("imgui.ini" in the CWD).
    }
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    // ImGui's own Ctrl+Tab panel switcher (on even without keyboard nav): ours cycles meshes.
    ImGui::GetCurrentContext()->ConfigNavWindowingKeyNext = 0;
    ImGui::GetCurrentContext()->ConfigNavWindowingKeyPrev = 0;
    ImGui::GetStyle().HoverDelayNormal = 0.0f;
    ImGui::GetStyle().HoverDelayShort  = 0.0f;
    ui_skin_load_fonts();
#ifdef CHISEL_BACKEND_WEBGPU
    ImGui_ImplGlfw_InitForOther(window, true);
    ImGui_ImplWGPU_InitInfo imguiInit = {};
    imguiInit.Device = g_device;
    imguiInit.NumFramesInFlight = 3;
    imguiInit.RenderTargetFormat = g_surface_fmt;
    imguiInit.DepthStencilFormat = WGPUTextureFormat_Undefined;
    if (!ImGui_ImplWGPU_Init(&imguiInit)) {
        std::fprintf(stderr, "ImGui_ImplWGPU_Init failed\n"); return 1;
    }
#else
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330");
#endif
#ifdef __EMSCRIPTEN__
    // ImGui must not read GLFW's desynced pointer coords either — take the cursor
    // callback back; chisel_set_pointer feeds ImGui the DOM position instead.
    input_web_take_cursor_callback(window);
    input_web_feed_imgui_wheel();
#endif

    Renderer renderer;
    renderer.init();

    // Pen tablet: XInput2 on X11/XWayland, a Wacom's own hidraw reports where readable
    // (OpenTabletDriver setups), and on native Wayland the compositor's tablet protocol,
    // which also supplies the pen's position and clicks. No-op if absent. Detects hotplug.
    Tablet tablet;
    tablet.init(window);
    wl_pointer_warp_init(window);   // edge wrap on Wayland (tablet.cpp)
    if (tablet.available()) {
        std::snprintf(input.notification, sizeof(input.notification),
                      "Pen pressure: tablet detected");
        input.notification_timer = 2.0f;
    }
    bool prev_tablet_avail = tablet.available();
    // Device-profile arbiter state (see the switch block in the frame loop).
    unsigned long prev_pen_samples = tablet.sample_count();
    double last_pen_input_time = -1e9;   // "no pen ever" without special-casing

    // GPU sculpt shaders read the mask buffer to gate locked vertices; the paint
    // shader writes the color VBO directly. compute.mask_ssbo / color_ssbo alias the
    // renderer's owned vbo_mask / vbo_color and are (re)pointed by Scene::bind_active_
    // after every upload_mesh — a realloc makes a new handle (Step 3a), so a set-once
    // alias here would go stale on the first topology change.

    TextOverlay text;
    text.init(renderer.gpu_dev);

    Camera camera;

    // The opening ball. settings_load ran back at startup, so sphere_kind is the
    // user's persisted choice by now. A UV sphere is a base cage, not a subdivided
    // icosahedron: it locks at level 0 and subdiv_level has to say so, because this is
    // what Scene() hands multires_stack_init_from_lock as the stack's base_level.
    const bool uv_start = (input.sphere_kind == InputState::SphereKind::UV);
    if (uv_start) input.subdiv_level = 0;
    Scene scene(uv_start ? uv_sphere(32, 16) : icosphere(input.subdiv_level),
                renderer, compute, input.subdiv_level);
    scene.set_mirror_topology(cli_use_topology);
    // -1, not the level: that argument is a key into the icosphere mirror-map cache,
    // and handing it a UV sphere would park a 482-vert map in the level-0 slot.
    scene.refresh_mirror_map(uv_start ? -1 : input.subdiv_level);
    scene.sync();
    input.mesh_locked = true;

    // Phase 1 GPU residency: mirror the startup entity's locked level. Later
    // mutations refresh via refresh_active_gpu_residency() inside the loop.
    scene.active_entity().multires_gpu.supported = compute.supported;
    scene.active_entity().multires_gpu.dev       = &compute.gpu_dev;
    scene.active_entity().multires_gpu.lists     = &compute;
    scene.active_entity().multires_gpu.upload_level(scene.active_multires(),
                                                    scene.active_multires().current_level);

    Mesh* mesh = &scene.active_mesh();
    MultiresStack* multires = &scene.active_multires();
    int perf_prev_level = multires->current_level;   // CHISEL_PERF: level-switch frames

    // Tick-driven voxel merge: non-null while a merge job is in flight (advanced one
    // budgeted step per frame so the window stays responsive). See sdf.h / CHANGES.
    VoxelMergeJob* vmerge_job = nullptr;

    // scene.edit_mark() as of the last save or load (or startup): when the two
    // match there is nothing to save, and a close from outside needn't ask.
    uint64_t clean_edit_mark = scene.edit_mark();

    // Pre-remesh rescue copy (scene_snapshot.h). Held only for the two ops you
    // cannot judge until the old model is gone: '/' and 'J'. rescue_shown is the
    // last countdown figure put on screen, -1 meaning "not announced yet".
    SceneSnapshot rescue;
    int rescue_shown = -1;
    // The same countdown for a deleted mesh held for undo (Scene::age_deleted).
    int deleted_shown = -1;
    // Q/E object spin (SELECT mode). Each entity's pivot is latched in its own
    // ObjectXformTarget on the gesture's first frame — a bounding centre is
    // rotation-invariant in exact arithmetic but not in floating point, and
    // recomputing it every frame lets the piece wander while it turns. rot_dirty is
    // reused rather than rebuilt per frame — the sync wants a full dirty list and
    // this runs every frame a key is down.
    // The view axis is latched for the same reason: nudging the
    // camera mid-turn would otherwise bend the axis under the spin, and the undo
    // record could no longer be one angle about one line.
    Vec3  rot_axis  = {0, 0, 1};
    bool  rot_active = false;
    double rot_last_time = 0.0;
    std::vector<uint32_t> rot_dirty;
    // Same latch, same reason, for the first frame of an RMB scale drag.
    Vec3  scale_pivot = {0, 0, 0};
    // Undo for the Select-mode object transforms (move / scale / Q-E spin). A
    // separate stack because UndoStack is per-entity and one gesture can turn
    // several selected meshes. Object mode's Ctrl+Z walks this one, Sculpt's the
    // strokes; strokes from before a transform are carried into the current pose
    // through each mesh's pose log (UndoStack::note_pose). See object_xform.h.
    ObjectXformStack xforms;
    // Set when a merge chains its adaptive remesh: that remesh must not take its
    // own snapshot, or it would overwrite the merge's with the post-merge state,
    // and the merge is the step the user wants back.
    bool remesh_chained_from_merge = false;

    Vec3 mesh_center;
    float mesh_radius;
    mesh->compute_bounding_sphere(mesh_center, mesh_radius);
    camera.set_target(mesh_center);
    camera.distance = mesh_radius * 2.5f;

    Vec3 last_sculpt_point = mesh_center;
    BrushStroke brush_stroke;
    brush_stroke.compute = &compute;

    // Brush-alpha (stamp) library — built-in pool + user-loaded images. The selected
    // entry's bitmap is uploaded to the compute state whenever input.active_alpha
    // changes; every falloff-computing dab kernel then modulates by it.
    AlphaLibrary alpha_lib;
    alpha_lib.init_builtins();
    int last_uploaded_alpha = -1;
    // Set after a level switch that froze the frame; the next frame's queued
    // level-switch input (D mashed during the freeze) is swallowed once, so a
    // slow build can't queue a pile of further builds.
    bool swallow_level_switch = false;
    // True while the viewport shows colormap(density) instead of albedo (paint
    // brush with the density target). Tracks the enter/exit edge for the restore.
    bool density_view_active = false;
    // The pose brush's weights as shown on the mesh, and what they were made from.
    struct PosePreview {
        bool valid = false;
        uint32_t id = 0, vcount = 0;
        uint64_t mark = 0;
        Vec3 anchor, lever;
        float radius = 0, grip = 0, hardness = 0, strength = 0;
        bool mirror = false;
        PoseBinding bind;
        float ms = 0.0f;              // what the last bind took
        uint32_t color_writes = 0;    // Renderer::color_writes when the colours went up
        bool paint = true, logged = true;   // paint / shown: what the colours were laid over, how strongly
        float shown = 0.0f;
        PosePreview() = default;
        PosePreview(bool ok, uint32_t i, uint32_t vc, uint64_t m, Vec3 a, Vec3 l, float r, float g, float h, float st, bool mir)
            : valid(ok), id(i), vcount(vc), mark(m), anchor(a), lever(l), radius(r), grip(g), hardness(h), strength(st), mirror(mir) {}
        bool same(const PosePreview& o) const {
            auto eq = [](Vec3 p, Vec3 q) { return p.x == q.x && p.y == q.y && p.z == q.z; };
            return valid && o.valid && id == o.id && vcount == o.vcount && mark == o.mark && eq(anchor, o.anchor)
                && eq(lever, o.lever) && radius == o.radius && grip == o.grip && hardness == o.hardness
                && strength == o.strength && mirror == o.mirror;
        }
        void take(const PosePreview& o) {
            valid = true; id = o.id; vcount = o.vcount; mark = o.mark; anchor = o.anchor; lever = o.lever;
            radius = o.radius; grip = o.grip; hardness = o.hardness; strength = o.strength; mirror = o.mirror;
        }
    };
    PosePreview pose_preview;
    // Undo history is per-model: each MeshEntity owns its UndoStack. Undo/redo
    // always act on the active entity via scene.active_undo(), resolved fresh at
    // each use so a mid-frame selection change targets the right stack.
    AppState app_state = AppState::IDLE;
    InsertController insert_ctrl(scene, renderer);
    retopo_flow_fn = retopo_flow_lay;   // the Wand's Flow fill (retopo_flow.cpp)
    // Retopo lives on each mesh (MeshEntity::retopo); this is scene.retopo_rev() as of
    // the last save or load.
    uint64_t clean_retopo_rev = 0;
    // Two-finger take-back (see InputState::touch_revert_requested).
    Camera   camera_at_press;
    bool     touch_undo_on_commit   = false;
    uint64_t pushes_at_stroke_start = 0;
    bool stroke_was_smooth = false;   // quad dyntopo skips Smooth strokes (Shift held at pen-down, or the Smooth brush)
    bool     pen_up_pending = false;   // the release frame laid its tail; finalize next
    // A click on another selected mesh made while the last stroke is still being finished
    // (its pen-up, or the dyntopo lay after it): held here, the hop runs once that is written back.
    struct HopWait {
        enum { NONE, PICK, SWITCH } step = NONE;   // PICK: which mesh is still to be read; SWITCH: known, waiting
        uint32_t from = 0, to = 0;                 // the active mesh at the press; the one clicked
        float    x = 0.0f, y = 0.0f;               // where the press was
    } hop_wait;

    std::string default_browse_path = ".";
    {
        namespace fs = std::filesystem;
        const char* home = nullptr;
#ifdef _WIN32
        home = std::getenv("USERPROFILE");
#else
        home = std::getenv("HOME");
#endif
        if (home) {
            fs::path p = fs::path(home) / "Desktop" / "chisel-sculpts";
            std::error_code ec;
            fs::create_directories(p, ec);
            default_browse_path = p.string();
        }
    }
    std::string current_project_path;
#ifdef __EMSCRIPTEN__
    // Filename fields for the web save/export prompts (remember the last name).
    char web_save_name[96]   = "sculpt";
    char web_export_name[96] = "sculpt";
#endif
    std::string error_popup_msg;
    bool error_popup_trigger = false;

    bool screen_buffers_dirty = true;

    // Idle frame skip (see the block before ImGui::NewFrame).
    double last_active_time = glfwGetTime();
    bool idle_last_frame = false;
    // The layer lists' active row breathes on while the app sleeps, over a picture of the scene
    // kept by one extra frame as it dozes off.
    bool   sleep_picture = false;    // that frame has been drawn
    double sleep_step_time = 0.0;    // the outline's last step
    double sleep_wait = 0.1;         // how long the idle wait may last
    int idle_prev_w = 0, idle_prev_h = 0;
    unsigned long idle_prev_pen = tablet.sample_count();

    // FPS counter
    double fps_last_time = glfwGetTime();
    int fps_frame_count = 0;
    float fps_display = 0.0f;

    // Settings autosave clock. Its own timebase because the FPS counter resets its
    // reference every second, which would hand settings_tick a bogus delta.
    double settings_last_time = glfwGetTime();

    // Store windowed position/size for fullscreen restore
    int windowed_x = 0, windowed_y = 0, windowed_w = init_w, windowed_h = init_h;
    glfwGetWindowPos(window, &windowed_x, &windowed_y);
    glfwGetWindowSize(window, &windowed_w, &windowed_h);

    // Paint/mask persistence across cascades lives in the multires stack's
    // finest-level planes: multires_sync_paint (multires_stack.cpp) folds the
    // working arrays in before a cascade, cascade_to_level reads the prefix
    // back out. Full fidelity — fine-level detail survives level round-trips
    // exactly; a coarse repaint re-interpolates only the region it touched.

    // Main loop. The body is a lambda capturing every setup local by reference so the
    // same code drives both targets: native spins it in a blocking while-loop; the web
    // hands it to emscripten_set_main_loop_arg (below), since the browser owns the event
    // loop. simulate_infinite_loop=true throws to keep main()'s stack frame — and thus
    // every captured local and the lambda itself — alive across browser-driven frames.
    // What the frame's moved-out parts reach (app.h): references to the locals above.
    App app{window, input, scene, mesh, multires, camera, compute, brush_stroke, alpha_lib,
            xforms, vmerge_job, app_state, mesh_center, mesh_radius, screen_buffers_dirty,
            clean_edit_mark, cli_open_path, default_browse_path, current_project_path,
            error_popup_msg, error_popup_trigger, renderer, rescue, rescue_shown,
            max_level, swallow_level_switch, remesh_chained_from_merge, text, fps_display,
            rot_axis, rot_active, rot_last_time, rot_dirty, scale_pivot,
            clean_retopo_rev
#ifdef __EMSCRIPTEN__
            , web_save_name, web_export_name
#endif
#ifdef CHISEL_BACKEND_WEBGPU
            , fbw, fbh
#endif
    };
    uint32_t dispatch_refusals_seen = 0;
    auto frame = [&]() {
        input.begin_frame();

        // A GPU job over the device's per-dimension workgroup limit is skipped by the
        // seam rather than sent (WebGPU would kill the app at submit). dispatch_1d
        // folds every per-element kernel, so this is the net for anything left over.
        // Last frame's refusals show here; a toast already up (the remesh failure
        // reports its own) is left alone, the console has the detail either way.
        if (gpu::dispatch_refusals() != dispatch_refusals_seen) {
            dispatch_refusals_seen = gpu::dispatch_refusals();
            if (input.notification_timer <= 0.0f) {
                std::snprintf(input.notification, sizeof(input.notification),
                              "The GPU skipped part of that - mesh too big for one pass here");
                input.notification_timer = 4.0f;
            }
        }

        // Resolve the window/drawable size and, on web, reconfigure the surface + depth
        // BEFORE polling input. glfwPollEvents scales the incoming pointer by the current
        // canvas backing (canvas.width / boundingRect.width); if the surface were
        // reconfigured *after* the poll, the first mouse event of a resize frame would
        // still be scaled by the stale backing → an out-of-range cursor for a frame
        // (seen as the ring jumping off the pointer right after a resize). Doing it first
        // means the pointer is already in the freshly-resized space when events arrive.
        int win_w, win_h;
#if defined(__EMSCRIPTEN__)
        // The custom shell's canvas is 100vw x 100vh, so its CSS (client) size is the
        // authoritative window size. glfwGetFramebufferSize can't be trusted here: the
        // canvas backing may be resized outside GLFW's knowledge, and stale GLFW size
        // vs. a resized surface produces attachment-size-mismatch validation errors.
        // UI scale (touch mode only): the shell lays the canvas stage out at 1/scale of
        // the window and CSS-scales it back down, so the app sees a bigger window — more
        // room, more pixels — exactly like page zoom. Set before clientWidth is read so
        // this frame's layout already has the new size. See shell.html #stage.
        {
            static int applied = -1;
            const int pct = input.touch_mode ? input.ui_scale_touch : 100;
            if (pct != applied) {
                applied = pct;
                EM_ASM({ document.documentElement.style.setProperty('--ui', String($0 / 100)); }, pct);
            }
        }
        win_w = EM_ASM_INT({ return (Module.canvas.clientWidth  || window.innerWidth)  | 0; });
        win_h = EM_ASM_INT({ return (Module.canvas.clientHeight || window.innerHeight) | 0; });
#else
        glfwGetFramebufferSize(window, &win_w, &win_h);
        {
            // One line per size or mode change. Fullscreen on Windows flashed and then
            // "felt slower", and the log had nothing to say about it.
            static int log_w = -1, log_h = -1;
            static bool log_fs = false;
            if (win_w != log_w || win_h != log_h || input.is_fullscreen != log_fs) {
                int ww = 0, wh = 0;
                float sx = 1.0f, sy = 1.0f;
                glfwGetWindowSize(window, &ww, &wh);
                glfwGetWindowContentScale(window, &sx, &sy);
                std::printf("[window] %.1f s: framebuffer %dx%d, window %dx%d, scale %.2f, %s\n",
                            glfwGetTime(), win_w, win_h, ww, wh, sx,
                            input.is_fullscreen ? "fullscreen" : "windowed");
                std::fflush(stdout);
                log_w = win_w; log_h = win_h; log_fs = input.is_fullscreen;
            }
        }
#endif
#if !defined(__EMSCRIPTEN__) && !defined(_WIN32)
        // SIGTERM / SIGHUP (logout, shutdown, `kill`) asks like the title-bar X.
        if (g_quit_signal) {
            g_quit_signal = 0;
            if (!input.quit_after_save) input.close_requested = true;
        }
#endif
#ifndef __EMSCRIPTEN__
        // A close from outside (title-bar X, logout, a signal). Nothing unsaved and
        // nothing mid-flight: just close. Otherwise bring up the quit dialog and pull
        // the window forward, since the request may have come from the taskbar or a
        // logout while the window sat behind others or minimised. On Wayland the
        // compositor decides whether to raise it or only flash its taskbar entry.
        // Checked before the minimised-window early-out below, so a minimised window
        // gets restored. systemd still sends SIGKILL if nobody answers before its
        // stop timeout. ESC stays a plain ask: a stray key shouldn't close the app.
        if (input.close_requested) {
            input.close_requested = false;
            const bool busy = app_state != AppState::IDLE || vmerge_job
                || input.remesh_requested || input.remesh_in_progress || input.qdt_busy;
            if (input.debug_instance
                || (scene.edit_mark() == clean_edit_mark && scene.retopo_rev() == clean_retopo_rev && !busy)) {
                glfwSetWindowShouldClose(window, GLFW_TRUE);
            } else {
                input.quit_requested = true;
                input.quit_to_new = false;   // a real close, even over an open "New?" ask
                if (glfwGetWindowAttrib(window, GLFW_ICONIFIED)) glfwRestoreWindow(window);
                glfwFocusWindow(window);
                glfwRequestWindowAttention(window);
            }
        }
#endif
        if (win_w == 0 || win_h == 0) {
#ifndef __EMSCRIPTEN__
            // A minimised window is the classic coffee break: it still autosaves.
            app_autosave_tick(app, glfwGetTime() - last_active_time);
#endif
            glfwPollEvents();      // keep the browser event loop breathing on a hidden frame
            input.end_frame();
            return;   // skip this frame (lambda body; == `continue` in the native loop)
        }
#ifdef CHISEL_BACKEND_WEBGPU
        // Reconfigure the surface + depth on resize; per-pass viewport is set by the
        // seam (no global glViewport). On web, configureSurface also sets the canvas
        // backing (dpr=1), keeping color (surface) and depth attachments the same size.
        if (win_w != fbw || win_h != fbh || g_surface_reconfigure) {
            g_surface_reconfigure = false;
            fbw = win_w; fbh = win_h;
            configureSurface(fbw, fbh);
            makeDepth(fbw, fbh);
            // The pick planes (depth/normal/triid) only re-render on this flag. Without
            // it they stay at the old size + framing after a resize while the visible
            // model re-renders at the new size, so the cursor latch / normal / brush
            // anchor sample a stale-aspect plane → cursor offset until the camera moves.
            screen_buffers_dirty = true;
        }
#else
        glViewport(0, 0, win_w, win_h);
#endif

        debug_console::pump();
#ifndef __EMSCRIPTEN__
        // After an idle (skipped) frame, sleep until an event instead of spinning; the
        // timeout keeps the signal/close checks and settings autosave ticking. The web
        // can't block — the browser's rAF paces it and a skipped frame costs ~nothing.
        // A replay's input doesn't come through GLFW, so it would sleep the whole timeout on every idle frame.
        if (idle_last_frame && !recorder::replaying()) glfwWaitEventsTimeout(sleep_wait);
        else
#endif
        glfwPollEvents();
        gpu::set_tickets_wait(recorder::replaying());
        // Toasts go to the log too: a refused tool otherwise leaves no trace there (a test report's
        // "it did nothing" can't be told from a missed press).
        {
            static char last_toast[sizeof(input.notification)] = "";
            if (input.notification_timer > 0.0f && std::strcmp(last_toast, input.notification) != 0) {
                std::snprintf(last_toast, sizeof(last_toast), "%s", input.notification);
                std::printf("[toast] %s\n", last_toast);
            } else if (input.notification_timer <= 0.0f) {
                last_toast[0] = 0;
            }
        }
        bench::auto_stroke_tick(input, window);   // CHISEL_AUTO_STROKE; inert unless set
        input_slider_capture_tick(window);
        input_slider_pen_lock_tick();
#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
        g_mouse_history.pull(window, input);
#endif
        input_slider_probe_tick();
        wl_pointer_warp_dispatch();   // the pointer-enter serial a Wayland edge wrap needs
#if !defined(__EMSCRIPTEN__)
        tablet_set_relative(input.relative_pen ? input.pen_sensitivity : 0.0f,
                            input.pen_lift_on ? input.pen_lift_height : 1.0f,
                            input.active_device == InputDevice::MOUSE,
                            input.mouse_x, input.mouse_y);
#endif
        tablet.poll(brush_stroke.is_active());
#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
        g_pen_path.apply(input, tablet);   // the pen's path from the tablet's own reports
#endif
        if (tablet.available() && !prev_tablet_avail) {
            std::snprintf(input.notification, sizeof(input.notification),
                          "Pen pressure: tablet connected");
            input.notification_timer = 2.0f;
        }
        prev_tablet_avail = tablet.available();

        // Burger-menu projection settings → camera. Pushed every frame rather than on
        // edit, so a project load (which overwrites the whole camera, fov included)
        // cannot strand the view on a projection the menu no longer shows.
        {
            // Ortho keeps the historical 45: it is only a framing scale there, and
            // holding it fixed means toggling perspective at 45 changes nothing but
            // the convergence, which is what makes the two comparable at a glance.
            static float prev_eff_fov = 45.0f;
            float eff_fov = input.camera_perspective ? input.camera_fov : 45.0f;
            if (eff_fov != prev_eff_fov) {
                // Dolly-compensate. Framing is distance*tan(fov/2) in BOTH projections,
                // so holding that product fixed keeps the model the same size on screen
                // while the lens angle changes — a lens change, not a zoom. Without it
                // the slider just scales the view and reads as a duplicate of scroll.
                const float kDeg2Half = 3.14159265358979323846f / 360.0f;
                float ta = std::tan(prev_eff_fov * kDeg2Half);
                float tb = std::tan(eff_fov * kDeg2Half);
                camera.distance = std::max(0.05f, std::min(200.0f, camera.distance * ta / tb));
                prev_eff_fov = eff_fov;
            }
            // The projection changed, so the cached screen buffers (depth/normal/triid)
            // describe a view that no longer exists — same invalidation orbit/pan/zoom
            // do. Without this the next pen-down unprojects against a stale plane cache
            // and lands its first dab in the wrong place; it self-heals on any camera
            // move, which is exactly what makes it easy to miss in testing.
            if (camera.fov != eff_fov || camera.perspective != input.camera_perspective)
                screen_buffers_dirty = true;
            camera.perspective = input.camera_perspective;
            camera.fov = eff_fov;
        }

        // TEMPORARY (Windows 1b: size jumps on Crease -> Draw with individual sizes off).
        // Catches every brush_size change, tagged or not, with enough context to tell a
        // stray dock-bar click from a writer nobody knew about. S drags would print a line
        // per motion event, so a drag is folded into one line on release.
        {
            static float s_size_seen = input.brush_size;
            static float s_drag_from = -1.0f;
            const bool in_size_drag = input.slider_mode == InputState::SliderMode::SIZE;
            if (in_size_drag && s_drag_from < 0.0f) s_drag_from = s_size_seen;
            if (!in_size_drag && s_drag_from >= 0.0f) {
                std::printf("[size] %.1f -> %.1f by S drag (brush %s)\n", s_drag_from,
                            input.brush_size, input.brush_name());
                std::fflush(stdout);
                s_drag_from = -1.0f;
                s_size_seen = input.brush_size;
                input.size_writer = nullptr;
            }
            if (!in_size_drag && input.brush_size != s_size_seen) {
                const ImVec2 imp = ImGui::GetIO().MousePos;
                std::printf("[size] %.1f -> %.1f by %s (brush %s, mode %d, profile %s, "
                            "mouse %.0f,%.0f imgui %.0f,%.0f, imgui-wants-mouse %d, LMB %d)\n",
                            s_size_seen, input.brush_size,
                            input.size_writer ? input.size_writer : "UNKNOWN WRITER",
                            input.brush_name(), (int)input.interaction_mode,
                            input.active_device == InputDevice::TABLET ? "tablet" : "mouse",
                            input.mouse_x, input.mouse_y, imp.x, imp.y,
                            (int)ImGui::GetIO().WantCaptureMouse,
                            (int)ImGui::IsMouseDown(ImGuiMouseButton_Left));
                std::fflush(stdout);
                s_size_seen = input.brush_size;
                input.size_writer = nullptr;
            }
        }

        // Which device is driving (InputDevice). It only picks the pressure source and
        // a few pen-vs-pointer details; no settings change with it, so a switch is
        // silent and can never cost a click.
        //
        // The pen wins on evidence (its sample counter moved), the mouse only on evidence
        // PLUS a quiet window, because on X11 the stylus also drives the core pointer —
        // every pen motion is indistinguishable from a mouse motion at the GLFW layer, so
        // without the quiet window a pen stroke would flip to Mouse on its own cursor
        // movement. The web pen path has the same shape (chisel_set_pointer fires for pen
        // events too), so one rule covers both.
        //
        // Never mid-stroke (the stroke's pressure source holds to the end). The switch to
        // the pen is allowed on the press frame itself, before the stroke starts below,
        // so a pen that taps down from out of range still gets real pressure on its first
        // stroke. The switch back to the mouse waits for no drag and no slider.
        if (!input.sculpting) {
            const double kPenHoldSec = 0.25;
            double now = glfwGetTime();
            unsigned long samples = tablet.sample_count();
            bool pen_reported = (samples != prev_pen_samples);
            if (pen_reported) { prev_pen_samples = samples; last_pen_input_time = now; }

            bool cursor_moved = (input.mouse_x != input.prev_mouse_x ||
                                 input.mouse_y != input.prev_mouse_y);
            // Where the platform reports pen proximity (WinTab's WT_PROXIMITY), use it:
            // the pen entering range switches while it is still hovering, so the profile
            // is already right when the tip or a barrel button goes down, and the pen
            // leaving range hands over to the mouse on the next motion with no guessed
            // quiet window. -1 = no proximity source, the packet + timeout rule alone.
            static unsigned long prev_prox_changes = tablet.proximity_changes();
            const int prox = tablet.proximity();
            const bool prox_edge = tablet.proximity_changes() != prev_prox_changes;
            prev_prox_changes = tablet.proximity_changes();
            const bool idle = input.drag_mode == InputState::DragMode::NONE &&
                              input.slider_mode == InputState::SliderMode::NONE;
            InputDevice want = input.active_device;
            const char* why = "";
            if (pen_reported) {
                want = InputDevice::TABLET; why = "pen packets";
            } else if (prox_edge && prox == 1) {
                want = InputDevice::TABLET; why = "pen entered proximity";
            } else if (idle && cursor_moved && prox == 0) {
                want = InputDevice::MOUSE; why = "cursor moved, pen out of proximity";
            } else if (idle && cursor_moved && now - last_pen_input_time > kPenHoldSec) {
                want = InputDevice::MOUSE; why = "cursor moved, no pen packets for 0.25 s";
            }

            if (want != input.active_device) {
                std::printf("[device] %s -> %s (%s; %.3f s since pen packet, proximity %d)\n",
                            input.active_device == InputDevice::TABLET ? "tablet" : "mouse",
                            want == InputDevice::TABLET ? "tablet" : "mouse", why,
                            now - last_pen_input_time, prox);
                std::fflush(stdout);
                input.active_device = want;
            }
        }
#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
        // Windows: input.cpp steps the cursor off the OS pointer and owns relpen_live.
        input_relpen_frame(window);
#elif !defined(__EMSCRIPTEN__)
        // Wayland: the relative pen is live while the pen is the device (the web shell
        // reports its own through chisel_relpen_live).
        input.relpen_live = input.relative_pen && tablet_relative_supported()
                         && input.active_device == InputDevice::TABLET;
#endif

        // ---- Idle frame skip ----
        // Nothing on screen changes unless something happened, so a model you're only
        // looking at shouldn't cost a full scene + UI repaint every vsync (an idle web
        // tab held the GPU at ~100%). A frame is active when there's new input (ImGui's
        // queue sees every key/button/wheel/pointer event on both targets), the window
        // resized, the pen reported, or multi-frame work is in flight. Drawing then
        // continues for kIdleTail after the last active frame: that covers everything
        // that keeps moving on its own once input stops (button springs, tooltip
        // delays, the cursor ring's LERP, a request flag a finishing job chains into)
        // without a trigger per animation. A skipped frame presents nothing: the
        // browser keeps showing the last canvas, native sleeps in glfwWaitEvents.
        bool woke_from_idle = false;
        {
            const double kIdleTail = 1.0;
            const double now = glfwGetTime();
            bool active = !ImGui::GetCurrentContext()->InputEventsQueue.empty()
                || input.wake_requested
                || input.path_n > 0
                || input.mouse_x != input.prev_mouse_x || input.mouse_y != input.prev_mouse_y
                || tablet.sample_count() != idle_prev_pen
                || win_w != idle_prev_w || win_h != idle_prev_h;
#ifdef __EMSCRIPTEN__
            active = active || !g_web_import_path.empty() || !g_web_alpha_path.empty();
#endif
            // A merge waiting on the patch layout's thread moves nothing on screen (its bar
            // sits at 97%), so it doesn't keep frames coming: a scene redraw every vsync took
            // the GPU from the layout's own work. Input still draws as usual, and the idle
            // wait (0.1 s) notices the thread ending; that frame finishes the merge.
            const bool merge_wait = vmerge_job && voxel_merge_waiting(*vmerge_job);
            const bool busy = bench::active()
                || app_state != AppState::IDLE
                || brush_stroke.is_active() || brush_stroke.reconciling()
                || brush_stroke.dab_readbacks_pending()
                || (vmerge_job && !merge_wait)
                || app_background_job_ready()   // partial retopo / dyntopo pen-up done while idle
                || (hop_wait.step != HopWait::NONE && !input.qdt_busy)   // a held click's mesh switch
                || input.remesh_requested || input.remesh_in_progress
                || input.voxel_merge_requested || (input.voxel_merge_in_progress && !merge_wait)
                || input.drag_mode != InputState::DragMode::NONE
                || input.touch_gesture
                || input.slider_mode != InputState::SliderMode::NONE
                || input.notification_timer > 0.0f || input.mirror_unavailable_timer > 0.0f
                || input.subdiv_confirm_pending   // its skull flashes
                // Same condition the refresh below runs under, so it can't keep us awake
                // while the menu defers it.
                || (screen_buffers_dirty && !input.settings_menu_open)
                || ImGui::GetIO().WantTextInput;   // keep a text field's caret alive
            // A held key or button sends no events (ImGui drops key repeats), yet a held
            // rotate key turns the model every frame. ImGuiKey's named range includes
            // the mouse buttons.
            bool held = false;
            for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END && !held; ++k)
                held = ImGui::IsKeyDown((ImGuiKey)k);
            {
                // Not behind another window: nobody's looking, and it would cost power.
#ifdef __EMSCRIPTEN__
                const bool focused = true;   // a hidden tab gets no frames at all
#else
                const bool focused = glfwGetWindowAttrib(window, GLFW_FOCUSED) != 0;
#endif
                const bool breathes = focused && ui_backdrop::can_hold() && !recorder::replaying();
                if (breathes != input.row_breathes) active = true;   // to settle, or to start again
                input.row_breathes = breathes;
            }
            input.wake_requested = false;
            idle_prev_w = win_w; idle_prev_h = win_h;
            idle_prev_pen = tablet.sample_count();

            if (active || busy || held) { last_active_time = now; sleep_picture = false; }
            input.idle_for = (float)(now - last_active_time);
            sleep_wait = 0.1;
            const bool asleep = now - last_active_time > kIdleTail;
            if (asleep && !sleep_picture && input.row_breathes && ui_skin_breath_shown()) {
                sleep_picture = true;
                input.hold_picture = true;   // drawn as usual, and kept
                sleep_step_time = now;
            } else if (asleep) {
                // Lit, it costs nothing. Fading, it's 30 redraws of the UI a second.
                if (sleep_picture && now - sleep_step_time >= 1.0 / 32.0) {
                    bool changed = false;
                    float wait = 0.0f;
                    if (ui_skin_breath_step((float)(now - sleep_step_time), &changed, &wait)) {
                        if (changed) app_sleep_frame(app, win_w, win_h);
                        sleep_wait = std::max(1.0 / 30.0, std::min(0.1, (double)wait));
                    }
                    sleep_step_time = now;
                } else if (sleep_picture) {
                    sleep_wait = 1.0 / 30.0;
                }
                // Settings still save on their debounce while nothing is drawn.
                settings_tick(input, (float)(now - settings_last_time));
                settings_last_time = now;
#ifndef __EMSCRIPTEN__
                app_autosave_tick(app, now - last_active_time);
#endif
                idle_last_frame = true;
                input.end_frame();
                return;   // == `continue` in the native loop, like the hidden-frame skip
            }
            if (idle_last_frame) {
                woke_from_idle = true;
                idle_last_frame = false;
                // The FPS readout holds its last real value until a full drawn second.
                fps_last_time = now;
                fps_frame_count = 0;
            }
        }

        mesh = &scene.active_mesh();
        multires = &scene.active_multires();

#ifdef CHISEL_BACKEND_WEBGPU
        ImGui_ImplWGPU_NewFrame();
#else
        ImGui_ImplOpenGL3_NewFrame();
#endif
        ImGui_ImplGlfw_NewFrame();
#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
        // A relative pen: ImGui's backend falls back to the OS pointer (the tip) whenever
        // the pointer is outside the window or has just come back in, so menus hovered
        // somewhere other than Chisel's cursor. The last word each frame is Chisel's.
        if (input_relpen_on())
            ImGui::GetIO().AddMousePosEvent((float)input.mouse_x, (float)input.mouse_y);
#endif
        // ImGui measures DeltaTime from the last drawn frame, so the wake frame after an
        // idle stretch would see the whole gap: a toast raised by the waking keypress
        // would be counted down by minutes and vanish before it was ever drawn.
        if (woke_from_idle) ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
#ifdef __EMSCRIPTEN__
        // Re-take DisplaySize from the canvas, for the same reason win_w is read from
        // clientWidth up top: ImGui_ImplGlfw_NewFrame sources it from glfwGetWindowSize,
        // which tracks the backing GLFW *believes* it has, and the shell resizes the
        // canvas outside GLFW's knowledge. The stale value is what loses the burger menu
        // after a window resize — it is the only right-anchored island, positioned at
        // win_w - margin, and SetNextWindowPos(ImGuiCond_Always) counts as API-set, which
        // makes ImGui skip its clamp-into-viewport rescue. So once win_w outruns a stale
        // DisplaySize the island is placed past the edge with nothing to pull it back.
        // Scale is 1:1 because configureSurface sets the canvas backing at dpr=1.
        ImGui::GetIO().DisplaySize = ImVec2((float)win_w, (float)win_h);
        ImGui::GetIO().DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
#elif defined(CHISEL_BACKEND_WEBGPU)
        // The swapchain was configured from the size read at the top of the frame,
        // before glfwPollEvents; ImGui_ImplGlfw_NewFrame reads the size again *after*
        // it. On the frame a resize lands (un-maximize is the reliable trigger) the two
        // differ, ImGui's renderer sets a scissor taller than the swapchain texture
        // ("Scissor Rect 1920x1061 is not contained in the render target 1920x1017"),
        // and wgpu-native treats a submit-time validation error as fatal. Clamp ImGui
        // to the configured size; the next frame reconfigures and catches up.
        {
            ImGuiIO& io = ImGui::GetIO();
            const float sx = io.DisplayFramebufferScale.x > 0.0f ? io.DisplayFramebufferScale.x : 1.0f;
            const float sy = io.DisplayFramebufferScale.y > 0.0f ? io.DisplayFramebufferScale.y : 1.0f;
            io.DisplaySize.x = std::min(io.DisplaySize.x, (float)fbw / sx);
            io.DisplaySize.y = std::min(io.DisplaySize.y, (float)fbh / sy);
        }
#endif
        ui_skin_begin_frame(input);      // font + style follow the Appearance setting
        ImGui::NewFrame();

        // A drop on an untouched scene — the default sphere with an empty
        // undo record, never saved, nothing inserted — has nothing worth a
        // prompt: open it straight away. (mesh_locked is useless here: it is
        // set at startup. Converted before the overlay pass so no dialog
        // flashes.)
        if (input.drop_confirm_pending && current_project_path.empty() &&
            scene.alive_count() == 1 &&
            !scene.active_entity().undo.can_undo() &&
            !scene.active_entity().undo.can_redo()) {
            input.drop_confirm_pending = false;
            input.drop_open_requested = true;
        }

        // ImGui hovers by the OS pointer, not the scripted one: don't let it eat the stroke.
        bool imgui_wants_mouse = ImGui::GetIO().WantCaptureMouse && !bench::auto_stroke_running();
        bool dialog_open = input.export_dialog_active || input.import_dialog_active || input.save_dialog_active || input.voxel_merge_confirm_pending || input.drop_confirm_pending || input.remesh_in_progress || input.help_popup_open || input.keybind_menu_open || input.brush_props_open;
        if ((imgui_wants_mouse || dialog_open) && app_state != AppState::SCULPTING) {
            // TEMPORARY (first-click hunt): a press the UI swallowed, and why.
            if (input.mouse1_just_pressed || input.drag_mode != InputState::DragMode::NONE) {
                // Where ImGui thinks the pointer is and what it thinks is under it: the
                // eaten presses so far (log16/17) were mid-canvas with no panel there.
                const ImGuiIO& gio = ImGui::GetIO();
                const ImGuiContext& gctx = *ImGui::GetCurrentContext();
                std::printf("[click] t=%.3f press/drag eaten by the UI gate (imgui-wants-mouse %d, "
                            "dialog %d, drag_mode was %d) app %.0f,%.0f imgui %.0f,%.0f "
                            "hovered '%s' active '%s' popup %d owned %d\n", glfwGetTime(),
                            (int)imgui_wants_mouse, (int)dialog_open, (int)input.drag_mode,
                            input.mouse_x, input.mouse_y, gio.MousePos.x, gio.MousePos.y,
                            gctx.HoveredWindow ? gctx.HoveredWindow->Name : "-",
                            gctx.ActiveIdWindow ? gctx.ActiveIdWindow->Name : "-",
                            gctx.OpenPopupStack.Size, (int)gio.MouseDownOwned[0]);
                std::fflush(stdout);
            }
            // A press on a panel over the model is the panel's, not a pick or a fill
            // (the bucket's Scale slider sits right over it). Only this frame's press:
            // a gradient dragged from the model may still be released over a panel.
            if (input.mouse1_just_pressed) {
                input.color_pick_click = false;
                input.color_pick_dragging = false;
                input.bucket_click = false;
                input.bucket_dragging = false;
            }
            input.drag_mode = InputState::DragMode::NONE;
            input.mouse1_just_pressed = false;
            input_consume_scroll();
        }

        // Age the rescue snapshot. Purely a message — the countdown changes nothing
        // but when the copy is freed. Messages wait for a clear notification line
        // so they never stomp the remesh's own result line, which carries the
        // vertex/triangle counts the user is judging by.
        if (rescue.valid()) {
            int left = rescue.edits_left();
            if (left <= 0) {
                std::printf("[snapshot] %s rescue expired after %d edits\n",
                            rescue.op, SceneSnapshot::GRACE_EDITS);
                if (input.notification_timer <= 0.0f) {
                    std::snprintf(input.notification, sizeof(input.notification),
                                  "Undo can no longer reach the %s", rescue.op);
                    input.notification_timer = 2.0f;
                }
                rescue.clear();
                rescue_shown = -1;
            } else if (left != rescue_shown && input.notification_timer <= 0.0f) {
                rescue_shown = left;
                std::snprintf(input.notification, sizeof(input.notification),
                              "%s reverts the %s - %d stroke%s left",
                              input.key_label(KeyAction::UNDO),
                              rescue.op, left, left == 1 ? "" : "s");
                input.notification_timer = 2.5f;
            }
        }

        // Age a deleted mesh held for undo: freed after Scene::DELETE_GRACE edits, the
        // countdown shown like the rescue's whenever the line is free.
        {
            std::string held;
            bool freed = false;
            const int left = scene.age_deleted(held, freed);
            if (freed) {
                std::snprintf(input.notification, sizeof(input.notification),
                              "Undo can no longer bring back the deleted mesh");
                input.notification_timer = 2.0f;
            }
            if (left == 0) deleted_shown = -1;
            else if (left != deleted_shown && left < Scene::DELETE_GRACE && input.notification_timer <= 0.0f) {
                deleted_shown = left;
                std::snprintf(input.notification, sizeof(input.notification),
                              "%s brings back %s - %d stroke%s left",
                              input.key_label(KeyAction::UNDO), held.c_str(),
                              left, left == 1 ? "" : "s");
                input.notification_timer = 2.5f;
            }
        }

        // FPS counter
        fps_frame_count++;
        double fps_now = glfwGetTime();
        if (fps_now - fps_last_time >= 1.0) {
            fps_display = (float)fps_frame_count / (float)(fps_now - fps_last_time);
            fps_frame_count = 0;
            fps_last_time = fps_now;
        }

        // Persisted settings: notice edits, write them out once they settle. Self-gated
        // to skip strokes entirely, so this never lands in the hot path.
        {
            double now = glfwGetTime();
            settings_tick(input, (float)(now - settings_last_time));
            settings_last_time = now;
        }

        // Fullscreen toggle (Space)
        if (input.fullscreen_toggle_requested) {
            input.fullscreen_toggle_requested = false;
#ifndef __EMSCRIPTEN__
            // Real fullscreen on the monitor, over the taskbar too. The old toggle only
            // dropped the titlebar (borderless), and the desktop's panel stayed on top.
            // Wayland can't report a window position (GLFW errors if asked), so only the
            // size is remembered there; the compositor places the restored window.
            bool wayland = false;
#if GLFW_VERSION_MAJOR > 3 || GLFW_VERSION_MINOR >= 4
            wayland = glfwGetPlatform() == GLFW_PLATFORM_WAYLAND;
#endif
#if defined(_WIN32)
            // Windows: borderless, not exclusive. glfwSetWindowMonitor with a monitor takes
            // exclusive fullscreen, which on this box flashed the screen on every toggle
            // and on every focus change (2026-11-12, Entry 5c). An undecorated window that
            // covers the monitor exactly is what Windows itself treats as fullscreen (the
            // taskbar steps aside while it is foreground), with no mode change at all.
            static bool windowed_was_max = false;
            (void)wayland;
            if (!input.is_fullscreen) {
                windowed_was_max = glfwGetWindowAttrib(window, GLFW_MAXIMIZED) != 0;
                if (windowed_was_max) glfwRestoreWindow(window);
                glfwGetWindowPos(window, &windowed_x, &windowed_y);
                glfwGetWindowSize(window, &windowed_w, &windowed_h);
                // The monitor the window is mostly on, not always the primary.
                GLFWmonitor* mon = glfwGetPrimaryMonitor();
                int mcount = 0;
                GLFWmonitor** mons = glfwGetMonitors(&mcount);
                int best = -1;
                for (int i = 0; i < mcount; i++) {
                    int mx, my;
                    glfwGetMonitorPos(mons[i], &mx, &my);
                    const GLFWvidmode* m = glfwGetVideoMode(mons[i]);
                    if (!m) continue;
                    int ox = std::max(0, std::min(windowed_x + windowed_w, mx + m->width) - std::max(windowed_x, mx));
                    int oy = std::max(0, std::min(windowed_y + windowed_h, my + m->height) - std::max(windowed_y, my));
                    if (ox * oy > best) { best = ox * oy; mon = mons[i]; }
                }
                const GLFWvidmode* vm = mon ? glfwGetVideoMode(mon) : nullptr;
                if (vm) {
                    int mx = 0, my = 0;
                    glfwGetMonitorPos(mon, &mx, &my);
                    glfwSetWindowAttrib(window, GLFW_DECORATED, GLFW_FALSE);
                    glfwSetWindowPos(window, mx, my);
                    glfwSetWindowSize(window, vm->width, vm->height);
                    input.is_fullscreen = true;
                }
            } else {
                glfwSetWindowAttrib(window, GLFW_DECORATED, GLFW_TRUE);
                glfwSetWindowPos(window, windowed_x, windowed_y);
                glfwSetWindowSize(window, windowed_w, windowed_h);
                if (windowed_was_max) glfwMaximizeWindow(window);
                input.is_fullscreen = false;
            }
#else
            if (!input.is_fullscreen) {
                if (!wayland) glfwGetWindowPos(window, &windowed_x, &windowed_y);
                glfwGetWindowSize(window, &windowed_w, &windowed_h);
                GLFWmonitor* mon = glfwGetPrimaryMonitor();
                const GLFWvidmode* vm = mon ? glfwGetVideoMode(mon) : nullptr;
                if (vm) {
                    glfwSetWindowMonitor(window, mon, 0, 0, vm->width, vm->height,
                                         vm->refreshRate);
                    input.is_fullscreen = true;
                }
            } else {
                glfwSetWindowMonitor(window, nullptr, windowed_x, windowed_y,
                                     windowed_w, windowed_h, GLFW_DONT_CARE);
                input.is_fullscreen = false;
            }
#endif  // _WIN32
#else
            // Browser fullscreen of the whole page (the canvas is position:fixed at
            // 100vw/100vh, so it follows; win_w/h re-read the size next frame).
            // navigationUI 'hide' also drops Android's nav bar. Must run with the
            // tap's user activation still live — it is: Chrome keeps it ~5 s, and
            // this runs on the frame after the click or keypress.
            EM_ASM({
                if (document.fullscreenElement) {
                    document.exitFullscreen();
                } else if (document.documentElement.requestFullscreen) {
                    document.documentElement.requestFullscreen({ navigationUI: 'hide' })
                        .catch(function(e) { console.warn('[fullscreen] ' + e.message); });
                }
            });
#endif
        }
#ifdef __EMSCRIPTEN__
        // The browser owns this state: Esc, Android's back gesture or a refused
        // request all change it without us. Read it back every frame for the icon.
        input.is_fullscreen = EM_ASM_INT({ return document.fullscreenElement ? 1 : 0; }) != 0;
#endif

        // (win_w / win_h resolved and the surface reconfigured at the top of the frame,
        //  before glfwPollEvents — see the note there.)

        // Pump async GPU→CPU readbacks once per frame: deliver map callbacks (no-op
        // on GL) and land any finished screen-buffer plane reads. Everything that
        // samples the screen buffers inside the frame goes through these caches.
        gpu::process_events(renderer.gpu_dev);
        renderer.poll_plane_reads();

        // Update cursor normal: average surface normal under the brush circle.
        // Sampling contributes for any brush pixel that hits geometry — so as the
        // cursor slides past the silhouette, the remaining on-model pixels bias
        // the averaged normal and the cursor "slides along" the form. When the
        // full circle is off the mesh we target face-camera. A per-frame LERP
        // smooths the transition for a magnetic feel.
        // Touch press: correct the SCULPT/ORBIT latch from what is actually under the
        // finger (see InputState::touch_relatch). Runs before camera_moving and the
        // IDLE→SCULPTING transition, so the wrong latch never moves anything. Waits
        // while the emulated press hasn't arrived yet; a gesture or lift clears it.
        if (input.touch_relatch && (input.mouse1_down || input.touch_gesture)) {
            input.touch_relatch = false;
            int px = (int)input.mouse_x;
            int py = (int)input.mouse_y;
            bool om;
            if (!input.touch_gesture && !input.alt_held
                && input.interaction_mode == InputState::InteractionMode::EDIT
                && (input.drag_mode == InputState::DragMode::SCULPT
                    || input.drag_mode == InputState::DragMode::ORBIT)
                && px >= 0 && px < win_w && py >= 0 && py < win_h
                && sample_on_model(renderer, px, py, win_h, &om)) {
                input.on_model = om;
                input.drag_mode = om ? InputState::DragMode::SCULPT
                                     : InputState::DragMode::ORBIT;
            }
        }

        // Group hop: the selection is a group. In Sculpt/Paint and Retopo/UV a press on
        // another selected mesh makes it the active one. In Sculpt/Paint that is all the press
        // does: it used to go on as a stroke or fill, so every switch left a dab behind. The
        // colour picker (changes nothing) and Retopo/UV latch it again and go on. Each mesh
        // keeps its own levels, paint layers, retopo and undo; only which one is bound
        // changes. Before camera_moving and every press consumer (fill, retopo, the
        // IDLE→SCULPTING transition), so a wrong latch never reaches anything.
        // Pose handles and the clip line belong to the active mesh: they don't hop.
        // A press while the last stroke is still being finished waits (hop_wait): the mesh is
        // picked as soon as the screen buffers are free, the switch follows the write-back. A drag
        // meanwhile orbits and drops the wait, as does anything else that changes the mesh or mode.
        // Copies (part_source.h): the modes that work on a mesh need a real one. Coming in with only copies selected
        // (a shape just placed, a copy clicked), or clicking one's row in the dock, makes that one real first.
        scene.mirror_pairs = input.mirror_x;
        if (app_state == AppState::IDLE && !input.qdt_busy && !brush_stroke.dab_readbacks_pending()
            && (input.interaction_mode == InputState::InteractionMode::EDIT
                || input.interaction_mode == InputState::InteractionMode::RETOPO)
            && scene.take_up_copies(input.interaction_mode == InputState::InteractionMode::RETOPO)) {
            mesh = &scene.active_mesh();
            multires = &scene.active_multires();
            scene.refresh_mirror_map();
            app_refresh_active_gpu_residency(app);
            mesh->compute_bounding_sphere(mesh_center, mesh_radius);
            brush_stroke.vertex_count = 0;
            brush_stroke.phase = StrokePhase::NONE;
            screen_buffers_dirty = true;
        }
        const bool hop_press = input.mouse1_just_pressed && !input.alt_held
            && !input.touch_gesture
            && input.slider_mode == InputState::SliderMode::NONE
            && (input.interaction_mode == InputState::InteractionMode::EDIT
                || input.interaction_mode == InputState::InteractionMode::RETOPO)
            && input.drag_mode != InputState::DragMode::POSE_MOVE
            && input.drag_mode != InputState::DragMode::CLIP_EDIT
            && !(input.drag_mode == InputState::DragMode::SCULPT && input.pose_brush_on())
            && scene.selected_ids().size() >= 2;
        const bool hop_can_pick = app_state == AppState::IDLE && !brush_stroke.dab_readbacks_pending();
        if (input.mouse1_just_pressed) {
            if (hop_wait.step != HopWait::NONE)
                std::printf("[group] held click on mesh %u dropped: another press\n", hop_wait.to);
            hop_wait = {};
            // Sculpt/Paint only, and not the colour picker: elsewhere the press also does something
            // where it lands, which can't be replayed later.
            if (hop_press && (!hop_can_pick || input.qdt_busy)
                && input.interaction_mode == InputState::InteractionMode::EDIT
                && !(input.color_pick_active && input.current_brush == BrushType::PAINT)) {
                hop_wait.step = HopWait::PICK;
                hop_wait.from = scene.active_mesh_id();
                hop_wait.x = (float)input.mouse_x;
                hop_wait.y = (float)input.mouse_y;
            }
        } else if (hop_wait.step != HopWait::NONE) {
            const auto& sel = scene.selected_ids();
            const bool dragged = (input.mouse1_down || input.mouse1_just_released)
                && std::hypot((float)input.mouse_x - hop_wait.x, (float)input.mouse_y - hop_wait.y) > 4.0f;
            if (dragged || input.touch_gesture || scene.active_mesh_id() != hop_wait.from
                || input.interaction_mode != InputState::InteractionMode::EDIT
                || (hop_wait.to && std::find(sel.begin(), sel.end(), hop_wait.to) == sel.end())) {
                std::printf("[group] held click on mesh %u dropped: %s (moved %.0f px)\n", hop_wait.to,
                            dragged ? "dragged" : "the mesh, mode or selection changed",
                            std::hypot((float)input.mouse_x - hop_wait.x, (float)input.mouse_y - hop_wait.y));
                hop_wait = {};
            }
        }
        const bool hop_held = hop_wait.step != HopWait::NONE;
        if (hop_held && hop_wait.step == HopWait::PICK && hop_can_pick) {
            bool picked = false;
            hop_wait.to = scene.group_hop_target(camera, hop_wait.x, hop_wait.y, win_w, win_h, picked);
            hop_wait.to = (uint32_t)recorder::value("hop", (double)hop_wait.to);   // see below
            if (picked) screen_buffers_dirty = true;
            if (hop_wait.to) {
                hop_wait.step = HopWait::SWITCH;
                // The press may have latched a stroke or fill on the old mesh behind the clicked
                // one. Still held, it can only orbit.
                input.bucket_click = input.bucket_dragging = false;
                if (input.mouse1_down) input.drag_mode = InputState::DragMode::ORBIT;
                if (input.qdt_busy) {   // a wait worth telling about
                    char nb[24];
                    const MeshEntity* te = scene.find_entity(hop_wait.to);
                    std::snprintf(input.notification, sizeof(input.notification), "Dyntopo is finishing, then: %.40s",
                                  te ? Scene::display_name(*te, nb, sizeof nb) : "the other mesh");
                    input.notification_timer = 1.5f;
                }
                std::printf("[group] click on mesh %u held (dyntopo laying %d)\n", hop_wait.to, (int)input.qdt_busy);
            } else {
                std::printf("[group] press while busy: no other selected mesh under it\n");
                hop_wait = {};
            }
        }
        const bool hop_due = hop_wait.step == HopWait::SWITCH && hop_can_pick && !input.qdt_busy;
        if (hop_due || (hop_press && !hop_held && hop_can_pick && !input.qdt_busy)) {
            bool picked = false;
            uint32_t hop = hop_wait.to;
            // The pick reads pixels back, and a press near the edge between two members can land
            // on either one from run to run: a replay takes the mesh the session hopped to (0 = it
            // didn't), so it never paints into the wrong mesh. Recordings without it pick again.
            if (!hop_due) {
                hop = scene.group_hop_target(camera, (float)input.mouse_x, (float)input.mouse_y,
                                             win_w, win_h, picked);
                hop = (uint32_t)recorder::value("hop", (double)hop);
            }
            hop_wait = {};
            if (picked) screen_buffers_dirty = true;   // the pick overwrote the shared screen FBO
            if (hop && scene.focus(hop)) {
                mesh = &scene.active_mesh();
                multires = &scene.active_multires();
                scene.refresh_mirror_map();
                mesh->compute_bounding_sphere(mesh_center, mesh_radius);
                brush_stroke.vertex_count = 0;
                brush_stroke.phase = StrokePhase::NONE;
                input.on_model = true;          // the pick found it under the cursor
                if (input.interaction_mode == InputState::InteractionMode::EDIT
                    && !(input.color_pick_active && input.current_brush == BrushType::PAINT)) {
                    // Drop what the mouse callback latched off the old mesh (orbit, or a
                    // stroke / fill when that one was behind). Dead until the button is up.
                    input.drag_mode = InputState::DragMode::NONE;
                    input.bucket_click = input.bucket_dragging = false;
                    input.mouse1_just_pressed = false;
                } else {
                    input_latch_press(input);
                }
                char nb[24];
                std::printf("[group] %shop to mesh %u (%s), %u verts, L%d\n", hop_due ? "held " : "", hop,
                            Scene::display_name(scene.active_entity(), nb, sizeof nb),
                            mesh->vertex_count(), multires->current_level);
                std::fflush(stdout);
            }
        }

        bool camera_moving = input.drag_mode == InputState::DragMode::ORBIT
                          || input.drag_mode == InputState::DragMode::PAN
                          || input.drag_mode == InputState::DragMode::ZOOM
                          || input.mouse2_down || input.mouse3_down
                          // Pinch/pan moves the camera with drag_mode NONE; without
                          // this, every gesture frame paid a full extra MRT pass.
                          || input.touch_gesture;

        // Refresh screen buffers whenever idle and dirty. The menu counts as not-idle:
        // the FOV slider dirties these every frame it moves, and unlike an orbit drag
        // (which camera_moving already defers) nothing else would hold the refresh off,
        // so a heavy mesh would eat a full extra MRT pass per slider frame. Nothing can
        // sculpt while the menu is up, so deferring to the frame after it closes is free.
        if (!camera_moving && !brush_stroke.is_active() && !input.settings_menu_open) {
            if (screen_buffers_dirty) {
                renderer.render_screen_buffers(camera, win_w, win_h);
                screen_buffers_dirty = false;
            }
        }

        // Compute target normal: sample 1 pixel from the screen FBO normal attachment.
        float target_nx, target_ny, target_nz;
        bool have_sample = false;

        if (!camera_moving && !screen_buffers_dirty) {
            int cx = (int)input.mouse_x;
            int cy = (int)input.mouse_y;
            if (cx >= 0 && cx < win_w && cy >= 0 && cy < win_h) {
                // On-model latch (SCULPT vs ORBIT on left-press) reads the same fresh
                // screen buffer as the cursor normal. Gated with it so it only fires
                // when stationary over fresh buffers, which is exactly when the press
                // latch fires. Orbiting/mid-stroke — or while the webgpu plane cache
                // hasn't landed yet — on_model keeps its last value.
                bool om;
                if (sample_on_model(renderer, cx, cy, win_h, &om))
                    input.on_model = om;

                float norm_pixel[3];
                if (renderer.sample_normal(cx, cy, norm_pixel)) {
                    float len = std::sqrt(norm_pixel[0]*norm_pixel[0] + norm_pixel[1]*norm_pixel[1] + norm_pixel[2]*norm_pixel[2]);
                    if (len > 1e-6f) {
                        target_nx = norm_pixel[0] / len;
                        target_ny = norm_pixel[1] / len;
                        target_nz = norm_pixel[2] / len;
                        have_sample = true;
                    }
                }
            }
        }

        // Between a stroke's end and the refreshed screen buffers landing there is no
        // sample under a cursor that hasn't moved. Falling back to the view direction
        // there flipped the ring flat for a frame and back to the surface tilt once the
        // planes landed: a visible swing after every stroke, ~3 frames on Windows where
        // the plane read is asynchronous (2026-11-12, screen capture of frames 302-307).
        // So a still cursor over the model keeps the last real normal until the fresh
        // one arrives. Orbiting and the cursor leaving the model still face the camera.
        static bool  s_have_last_n = false;
        static float s_last_n[3] = {0, 0, 1};
        static double s_last_n_mx = -1, s_last_n_my = -1;
        if (have_sample) {
            s_have_last_n = true;
            s_last_n[0] = target_nx; s_last_n[1] = target_ny; s_last_n[2] = target_nz;
            s_last_n_mx = input.mouse_x; s_last_n_my = input.mouse_y;
        } else if (s_have_last_n && !camera_moving && input.on_model
                   && std::fabs(input.mouse_x - s_last_n_mx) < 24.0
                   && std::fabs(input.mouse_y - s_last_n_my) < 24.0) {
            target_nx = s_last_n[0]; target_ny = s_last_n[1]; target_nz = s_last_n[2];
            have_sample = true;
        }
        if (!have_sample) {
            Vec3 vd = camera.get_view_direction();
            target_nx = -vd.x; target_ny = -vd.y; target_nz = -vd.z;
        }

        input.cursor_nx = target_nx;
        input.cursor_ny = target_ny;
        input.cursor_nz = target_nz;

        // Consume scroll for camera zoom
        {
            float scroll = input_consume_scroll();
            if (std::fabs(scroll) > 0.01f && retopo_grid_live(scene.active_entity().retopo)) {
                // A lasso grid just made: the wheel sets its density (retopo_frame).
                // Contours: the wheel sets the rings, Ctrl+wheel the count round.
                RetopoState& rs = scene.active_entity().retopo;
                (rs.grid_contour && input.ctrl_held ? rs.grid_wheel_ctrl : rs.grid_wheel) += scroll;
            } else if (std::fabs(scroll) > 0.01f && input.insert_held) {
                input.insert_wheel += scroll;   // a part in hand: in and out of the surface (insert_controller)
            } else if (std::fabs(scroll) > 0.01f) {
                camera.zoom(scroll);
                screen_buffers_dirty = true;
            }
        }

        // Pinch + two-finger pan. Distance divides by the finger ratio directly (not
        // through zoom()'s 10%-per-notch step) so the model stays stuck to the fingers.
        // Same clamp as zoom(). Pan is 1:1 too: the view spans 2*half_height() world
        // units over win_h pixels, so that is one pixel of finger travel. Camera::pan
        // runs at a fixed mouse rate of half_height()*0.0048284 per pixel instead —
        // fine for a middle-drag, but about twice the finger on a phone-sized view,
        // so the model slid away from under the fingers. Rescale into its units.
        if (input.touch_zoom != 1.0f || input.touch_pan_x != 0.0f || input.touch_pan_y != 0.0f) {
            if (input.touch_zoom > 0.0f)
                camera.distance = std::max(0.05f, std::min(200.0f, camera.distance / input.touch_zoom));
            float to_pan_units = (2.0f / (float)std::max(1, win_h)) / 0.0048284f;
            camera.pan(input.touch_pan_x * to_pan_units, input.touch_pan_y * to_pan_units,
                       win_w, win_h);
            input.touch_zoom = 1.0f;
            input.touch_pan_x = input.touch_pan_y = 0.0f;
            screen_buffers_dirty = true;
        }

        // Debug: print multires stack state (F12)
        if (input.debug_multires_requested) {
            input.debug_multires_requested = false;
            multires_stack_debug_print(*multires);
        }

        // Debug: F9 cycles stride override 0(adaptive)->1->2->3->0
        if (input.debug_stride_cycle_requested) {
            input.debug_stride_cycle_requested = false;
            BrushStroke::debug_stride_override = (BrushStroke::debug_stride_override + 1) % 4;
            printf("[debug] stride_override = %d (%s)\n",
                   BrushStroke::debug_stride_override,
                   BrushStroke::debug_stride_override == 0 ? "adaptive" : "forced");
        }

        // Debug: F10 picks the test vertex under the cursor (highest bary weight in cursor triangle)
        if (input.debug_pick_vertex_requested) {
            input.debug_pick_vertex_requested = false;
            int cx = (int)input.mouse_x;
            int cy = (int)input.mouse_y;
            if (cx >= 0 && cx < win_w && cy >= 0 && cy < win_h) {
                uint32_t tid;
                renderer.read_triid_region(cx, cy, 1, 1, &tid);
                const Mesh& rm_pick = scene.active_mesh();  // screen FBO holds the active entity
                if (tid != 0xFFFFFFFF && tid < rm_pick.tri_count()) {
                    float bary[2];
                    renderer.read_bary_region(cx, cy, 1, 1, bary);
                    float bu = bary[0], bv = bary[1], bw = 1.0f - bu - bv;
                    uint32_t i0 = rm_pick.indices[tid*3+0];
                    uint32_t i1 = rm_pick.indices[tid*3+1];
                    uint32_t i2 = rm_pick.indices[tid*3+2];
                    uint32_t best = (bu >= bv && bu >= bw) ? i0 : (bv >= bw ? i1 : i2);
                    BrushStroke::debug_test_vertex = (int)best;
                    printf("[debug] test vertex = %u (tri %u, bary %.2f/%.2f/%.2f)\n",
                           best, tid, bu, bv, bw);
                } else {
                    printf("[debug] F10: no mesh under cursor\n");
                }
            }
        }

        app_ops_paint_clicks(app, win_w, win_h);   // app_ops.cpp: C colour picker, fill bucket

        auto print_undo_top = [&](const char* tag) { app_print_undo_top(app, tag); };

        // Phase 1 GPU residency: full re-upload of the active entity's mirrored
        // level after any wholesale CPU mutation (lock, level switch, projection,
        // cascade). Cheap no-op until the stack is locked / compute supported.
        // GEOMETRIC symmetry for a dab: the reflected-anchor second lobe every brush
        // kernel already carries. It consults no topology, so there is nothing to
        // check and nothing that can tear — the toggle is the whole answer.
        auto mirror_effective = [&]() -> bool {
            return input.mirror_x;
        };

        // TOPOLOGICAL symmetry for a dab: the pair-map passes layered on top
        // (draw_accum_symmetrize, mirror_project, smooth_mirror_apply, the undo-snap
        // twin push). Opt-in, and additionally gated on the mesh still being world-X
        // symmetric: two of those passes write absolute positions derived from the
        // x=0 plane, so on a mesh a Select-mode spin — or an asymmetric SDF merge —
        // has turned off that plane they do not mirror wrong, they TEAR.
        //
        // Failing the guard now costs only exactness: mirror_effective() above keeps
        // mirroring the stroke geometrically, so the message says what was lost, not
        // that symmetry stopped. Mesh::mirror_world_symmetric() caches against
        // topo_version, so this is a stamp compare on all but the first call after a
        // change.
        // ONE check, and it ENFORCES rather than reports: a mesh that cannot supply
        // pairs switches the setting back to World Space and flashes the notice, so the
        // button, the HUD and the dab loop can never disagree about what is happening.
        // Reverting the setting is also what makes this self-limiting — the early-out on
        // the next frame sees mirror_topological already false, so it fires exactly once
        // per transition into an unusable mesh rather than every frame.
        //
        // Run from the top of the frame rather than off the button, so it also catches
        // the ways a mesh becomes unpairable without anyone touching the control:
        // loading a project with the preference persisted on, importing, or spinning a
        // piece off the plane in Select mode.
        auto enforce_mirror_mode = [&]() {
            // Gated on mirror_x as well: with symmetry off there is nothing to override
            // and nothing to warn about, and the message would arrive detached from any
            // action. Held back this way it fires on the X keypress instead, which is
            // the moment it means something.
            if (!input.mirror_x || !input.mirror_topological) return;
            if (input.quad_dyntopo) {   // every refine renumbers one side alone: no pairs
                input.mirror_topological = false;
                std::snprintf(input.notification, sizeof(input.notification),
                              "Dyntopo: mirror is World Space");
                input.notification_timer = 2.5f;
                return;
            }
            if (mesh->mirror_world_symmetric()) return;
            input.mirror_topological = false;
            input.mirror_unavailable_timer = 2.5f;
        };

        auto mirror_pairs_effective = [&]() -> bool {
            return input.mirror_x && input.mirror_topological;
        };
        enforce_mirror_mode();

        auto refresh_active_gpu_residency = [&]() { app_refresh_active_gpu_residency(app); };

        app_ops_levels_and_views(app, win_w, win_h);   // app_ops.cpp: D / Shift-D, delete top level, F, F1-F3

        // ---- Density-view colour swap ----
        // While the paint brush targets the density field, the colour VBO shows
        // colormap(density). Re-dispatched every frame while active: one fixed
        // micro-dispatch (no readback, no alloc) that self-heals every path that
        // rewrites the colour VBO under us — level switches, undo, entity rebinds.
        // On exit, albedo restores from mesh.color (authoritative outside strokes).
        {
            const bool want = input.current_brush == BrushType::PAINT
                           && input.paint_target_density
                           && compute.supported && compute.has_density_kernels();
            if (want) {
                compute.dispatch_density_colormap(mesh->vertex_count());
            } else if (density_view_active) {
                renderer.update_color(*mesh);
            }
            density_view_active = want;
        }

        // ---- Brush-alpha upload-on-change ----
        // Push the selected stamp to the compute state when it changes (cheap: only
        // on selection, not per frame). Index 0 (Round) uploads a null → alpha off.
        // Clay overrides the selection with the Square builtin (its stamp is fixed),
        // so switching Clay ↔ other brushes swaps the upload back and forth.
        if (input.active_alpha < 0 || input.active_alpha >= alpha_lib.count())
            input.active_alpha = 0;
        if (input.alpha_step && alpha_lib.count() > 0) {
            int n = alpha_lib.count();
            input.active_alpha = ((input.active_alpha + input.alpha_step) % n + n) % n;
            input.alpha_step = 0;
            std::snprintf(input.notification, sizeof(input.notification), "Alpha: %s",
                          alpha_lib.get(input.active_alpha).name.c_str());
            input.notification_timer = 1.0f;
        }
        int want_alpha = (input.current_brush == BrushType::CLAY)
                             ? AlphaLibrary::kSquareIndex : input.active_alpha;
        // The toast's shape picker: a plain alpha cuts a decal with no transparency.
        if (input.decal_shape_pick >= 0) {
            AlphaEntry& de = alpha_lib.entries[input.active_alpha];
            const int s = input.decal_shape_pick;
            input.decal_shape_pick = -1;
            if (de.is_decal() && !de.own_alpha && s < alpha_lib.count() && !alpha_lib.get(s).is_decal()) {
                de.shape = s;
                last_uploaded_alpha = -1;   // re-upload with the new cut
            }
        }
        if (want_alpha != last_uploaded_alpha) {
            const AlphaEntry& ae = alpha_lib.get(want_alpha);
            if (ae.is_round || ae.data.empty()) {
                compute.upload_alpha(nullptr, 0, 0);
            } else if (ae.is_decal() && !ae.own_alpha && ae.shape > 0) {
                // The picked alpha stretched over the decal's rectangle (bilinear), as
                // its shape. Only on a pick or a switch, so the copy is no stroke cost.
                const AlphaEntry& sh = alpha_lib.get(ae.shape);
                std::vector<float> cut((size_t)ae.w * ae.h, 1.0f);
                if (!sh.is_round && !sh.data.empty())
                    for (uint32_t y = 0; y < ae.h; y++)
                        for (uint32_t x = 0; x < ae.w; x++) {
                            const float fx = (x + 0.5f) / ae.w * sh.w - 0.5f, fy = (y + 0.5f) / ae.h * sh.h - 0.5f;
                            const int x0 = std::max(0, std::min((int)sh.w - 1, (int)std::floor(fx)));
                            const int y0 = std::max(0, std::min((int)sh.h - 1, (int)std::floor(fy)));
                            const int x1 = std::min((int)sh.w - 1, x0 + 1), y1 = std::min((int)sh.h - 1, y0 + 1);
                            const float tx = std::max(0.0f, std::min(1.0f, fx - x0)), ty = std::max(0.0f, std::min(1.0f, fy - y0));
                            auto at = [&](int xx, int yy) { return sh.data[(size_t)yy * sh.w + xx]; };
                            cut[(size_t)y * ae.w + x] = (at(x0, y0) * (1 - tx) + at(x1, y0) * tx) * (1 - ty)
                                                      + (at(x0, y1) * (1 - tx) + at(x1, y1) * tx) * ty;
                        }
                compute.upload_alpha(cut.data(), ae.w, ae.h);
            } else {
                compute.upload_alpha(ae.data.data(), ae.w, ae.h);
            }
            // A decal's colours ride beside its alpha; any other stamp clears them.
            if (ae.is_decal()) compute.upload_decal(ae.rgba.data(), ae.w, ae.h);
            else if (compute.decal_loaded) compute.upload_decal(nullptr, 0, 0);
            last_uploaded_alpha = want_alpha;
        }
        // The paint brush is stamping a decal: its colours, the cursor billboard, the
        // toast and Shift+Q/E's turn all key off this.
        input.decal_brush = alpha_lib.get(input.active_alpha).is_decal()
                         && input.interaction_mode == InputState::InteractionMode::EDIT
                         && input.current_brush == BrushType::PAINT
                         && !input.bucket_active && !input.color_pick_active && !input.paint_blend_active;

        // ---- File dialogs (ImGuiFileDialog) ----
        // Handled in the ImGui widget section below (after rendering).

        app_ops_remesh_and_merge(app);   // app_ops.cpp: remesh, SDF merge start + step

        // Mouse delta (shared by camera and sculpt)
        float dx = (float)(input.mouse_x - input.prev_mouse_x);
        float dy = (float)(input.mouse_y - input.prev_mouse_y);

        // Two-finger touch landed right after the first finger: what that finger
        // started was a stub of the pinch, not a stroke. An orbit is put back here; a
        // stroke still has to finish committing (drag_mode is already NONE, so the
        // pen-up path below runs), and is undone from the commit.
        if (input.mouse1_just_pressed) camera_at_press = camera;
        if (input.touch_revert_requested) {
            input.touch_revert_requested = false;
            auto was = (InputState::DragMode)input.touch_cancelled_drag;
            if (was == InputState::DragMode::ORBIT) {
                camera.yaw   = camera_at_press.yaw;
                camera.pitch = camera_at_press.pitch;
                screen_buffers_dirty = true;
            } else if (was == InputState::DragMode::SCULPT && app_state == AppState::SCULPTING) {
                touch_undo_on_commit = true;
            }
        }

        // ---- State transitions ----

        // Move / Scale / Rotate tool: a press on a gizmo handle grabs it, ahead of the pick.
        if (app_state == AppState::IDLE
            && input.drag_mode == InputState::DragMode::SCULPT
            && input.interaction_mode == InputState::InteractionMode::SELECT
            && input.object_tool != InputState::ObjectTool::SELECT) {
            const int kind = gizmo_kind_of((int)input.object_tool);
            Vec3 pivot;
            GizmoView g;
            const bool lobe_gz = kind == GK_MOVE && !input.mirror_x;
            if (selection_centre(scene, kind == GK_SCALE && input.mirror_x, pivot,
                                 lobe_gz ? input.lobe_entity : 0, lobe_gz ? input.lobe_side : 0)
                && gizmo_view(camera, pivot, win_w, win_h, kind, g)) {
                const int h = gizmo_hit(g, kind, (float)input.mouse_x, (float)input.mouse_y);
                if (h >= 0) {
                    input.drag_mode = InputState::DragMode::GIZMO;
                    input.gizmo_handle = h;
                    static const char* hn[7] = {"X", "Y", "Z", "YZ", "ZX", "XY", "all"};
                    static const char* kn[3] = {"move", "scale", "rotate"};
                    std::printf("[gizmo] %s grabbed %s at %.0f,%.0f\n", kn[kind], hn[h],
                                input.mouse_x, input.mouse_y);
                    std::fflush(stdout);
                }
            }
        }

        // SELECT mode: intercept sculpt drag for mesh picking or object move
        if (app_state == AppState::IDLE
            && input.drag_mode == InputState::DragMode::SCULPT
            && input.interaction_mode == InputState::InteractionMode::SELECT) {

            // Entity-id pick pass: draw all entities into the FBO id buffer, then
            // read the id directly under the cursor (nearest non-zero in a small
            // window for robustness). No tri-walk, no vertex→owner lookup.
            scene.render_pick(camera, win_w, win_h);
            screen_buffers_dirty = true;  // pick overwrote the shared screen FBO

            uint32_t clicked_mesh = 0;
            int cx = (int)input.mouse_x;
            int cy = (int)input.mouse_y;
            if (cx >= 0 && cx < win_w && cy >= 0 && cy < win_h) {
                constexpr int PICK_R = 5;
                constexpr int PICK_D = PICK_R * 2 + 1;
                int rx = std::max(cx - PICK_R, 0);
                int ry = std::max(cy - PICK_R, 0);
                int rw = std::min(PICK_D, win_w  - rx);
                int rh = std::min(PICK_D, win_h - ry);
                uint32_t pick_buf[PICK_D * PICK_D];
                renderer.read_id_region(rx, ry, rw, rh, pick_buf);
                int best_dist2 = INT_MAX;
                int ocx = cx - rx, ocy = cy - ry;
                for (int py = 0; py < rh; py++)
                    for (int px = 0; px < rw; px++) {
                        uint32_t id = pick_buf[py * rw + px];
                        if (id != 0) {
                            int ddx = px - ocx, ddy = py - ocy;
                            int d2 = ddx*ddx + ddy*ddy;
                            if (d2 < best_dist2) { best_dist2 = d2; clicked_mesh = id; }
                        }
                    }
            }

            // Mirror off: which half of a pair was clicked, so a move takes only that
            // half (and the Move gizmo goes to it). Click-paced, two passes at most.
            if (clicked_mesh != 0) {
                input.lobe_entity = clicked_mesh;
                input.lobe_side = 0;
                if (!input.mirror_x) {
                    scene.materialize_active_cpu();
                    if (MeshEntity* pe = scene.find_entity(clicked_mesh); pe && !pe->is_copy()) {   // a copy moves whole
                        Vec3 pc; float pr;
                        pe->mesh.compute_bounding_sphere(pc, pr);
                        if (mesh_is_pair(pe->mesh, 1e-3f * (pr > 0.0f ? pr : 1.0f)))
                            input.lobe_side = lobe_under_pointer(pe->mesh, camera, win_w, win_h,
                                                                 (float)input.mouse_x, (float)input.mouse_y);
                    }
                }
            }

            bool already_selected = false;
            if (clicked_mesh != 0) {
                for (uint32_t sel_id : scene.selected_ids())
                    if (sel_id == clicked_mesh) { already_selected = true; break; }
            }

            if (already_selected && input.ctrl_held) {
                // Ctrl+click an already-selected mesh: remove it from the selection
                // instead of starting a move-drag. This works for the active entity
                // too now — it just drops out of the visible selection (active stays
                // bound), so peeling out the last one deselects the whole scene.
                input.drag_mode = InputState::DragMode::NONE;
                if (scene.toggle_selected(clicked_mesh)) {
                    screen_buffers_dirty = true;
                    uint32_t nsel = (uint32_t)scene.selected_ids().size();
                    if (nsel == 0)
                        std::snprintf(input.notification, sizeof(input.notification),
                                      "Deselected all");
                    else
                        std::snprintf(input.notification, sizeof(input.notification),
                                      "Selection: %u meshes", nsel);
                    input.notification_timer = 1.5f;
                }
            } else if (already_selected) {
                input.drag_mode = InputState::DragMode::MOVE_OBJECT;
            } else if (clicked_mesh == 0) {
                // Missed every entity — same as a normal empty-space click: orbit.
                // (The callback latches SCULPT unconditionally in SELECT mode so this
                // pick pass always gets to run; a miss has to fall back to ORBIT here
                // instead of going dead, or plain-drag orbiting breaks in SELECT mode.)
                input.drag_mode = InputState::DragMode::ORBIT;
            } else {
                input.drag_mode = InputState::DragMode::NONE;
                if (input.ctrl_held) {
                    if (scene.toggle_selected(clicked_mesh)) {
                        screen_buffers_dirty = true;
                        std::snprintf(input.notification, sizeof(input.notification),
                                      "Selection: %u meshes",
                                      (uint32_t)scene.selected_ids().size());
                        input.notification_timer = 1.5f;
                    }
                } else {
                    if (scene.select(clicked_mesh)) {
                        // With Mirror on, a part brings its twin: the two move, scale and go as one.
                        if (input.mirror_x)
                            if (const MeshEntity* t = scene.twin_of(*scene.find_entity(clicked_mesh))) scene.toggle_selected(t->id);
                        mesh = &scene.active_mesh();
                        multires = &scene.active_multires();
                        scene.refresh_mirror_map();
                        // Undo entries are per-entity (each carries entity_id and
                        // local indices), so history survives selection switches.
                        screen_buffers_dirty = true;
                        char nb[24];
                        std::snprintf(input.notification, sizeof(input.notification), "Selected %s",
                                      Scene::display_name(*scene.find_entity(clicked_mesh), nb, sizeof nb));
                        input.notification_timer = 1.5f;
                    }
                }
            }
        }

        // Set up object mask when entering EDIT mode: keep selected mesh
        // unmasked so only it is visually active and editable.
        static auto prev_interaction_mode = InputState::InteractionMode::EDIT;
        if (input.interaction_mode == InputState::InteractionMode::EDIT
            && prev_interaction_mode != InputState::InteractionMode::EDIT) {
            scene.refresh_for_edit_mode();
        }
        prev_interaction_mode = input.interaction_mode;

        // ---- INSERT mode state machine ----
        insert_ctrl.tick(input, camera, mesh_radius, app_state == AppState::IDLE, win_w, win_h, screen_buffers_dirty);

#ifndef __EMSCRIPTEN__
        // Debug instance: Esc closes without the dialog. Checked after the tick above,
        // which claims Esc first to back out of insert mode.
        if (input.debug_instance && input.quit_requested && !input.quit_to_new) {
            input.quit_requested = false;
            glfwSetWindowShouldClose(window, GLFW_TRUE);
        }
#endif

        // Block sculpt drag in INSERT/SELECT modes (prevent falling through to SCULPTING)
        if (app_state == AppState::IDLE
            && input.drag_mode == InputState::DragMode::SCULPT
            && input.interaction_mode != InputState::InteractionMode::EDIT) {
            input.drag_mode = InputState::DragMode::NONE;
        }

        // ---- Retopo mode (retopo_input.cpp): pen, clicks, its own undo, Build ----
        // The active mesh's own retopo: its low-poly was made on this sculpt.
        RetopoState& retopo = scene.active_entity().retopo;
        retopo_frame(retopo, input, scene, *mesh, renderer, camera, tablet, win_w, win_h,
                     screen_buffers_dirty, imgui_wants_mouse);
        app_twins_frame(app);
        if (input.retopo_export_requested) {
            input.retopo_export_requested = false;
            input.export_kind = InputState::ExportKind::UV_ASSETS;
            input.export_dialog_active = true;
        }

        // Hover speed, for the stroke's running start (g_hover_speed). Orbit, pan and
        // slider drags aren't the hand heading into a stroke: re-anchor at zero there.
        if (app_state == AppState::IDLE) {
            const double now = glfwGetTime();
            const float hx = (float)input.mouse_x, hy = (float)input.mouse_y;
            const float dt = (float)(now - g_hover_speed.t);
            const bool hovering = input.drag_mode == InputState::DragMode::NONE
                               || input.drag_mode == InputState::DragMode::SCULPT;
            if (!hovering) {
                g_hover_speed = StrokeSpeed{0.0f, hx, hy, now};
            } else if (dt > 0.0f) {
                const float v = std::hypot(hx - g_hover_speed.x, hy - g_hover_speed.y) / dt;
                if (v < SPEED_TELEPORT)
                    g_hover_speed.px_s += (v - g_hover_speed.px_s) * (1.0f - std::exp(-dt / SPEED_TAU));
                g_hover_speed.x = hx;
                g_hover_speed.y = hy;
                g_hover_speed.t = now;
            }
        }

        // ---- Pose brush: hover, drawing the hinge, moving its anchor ----
        // A sculpt stroke only starts when the press grabbed the lever (input.cpp); this
        // block owns everything else the brush does. All of it is user-paced, so the
        // CPU ray casts here are fine (they never run inside a stroke).
        {
            PoseHinge& hinge = scene.active_entity().pose;
            // Drawing a line: the hinge it replaces, back if the press never dragged.
            // c/r = the anchor as deep as the volume goes, before the line's length caps it.
            struct PoseLine { bool on = false; float px = 0, py = 0, lx = -1, ly = -1; Vec3 c; float r = 0; PoseHinge prev; };
            static PoseLine line;
            // Dragging the anchor: where the cursor sat on it, so the handle keeps its
            // offset under the hand instead of jumping to it.
            struct PoseAnchorDrag { bool on = false; float ox = 0, oy = 0, lx = 0, ly = 0; };
            static PoseAnchorDrag adrag;
            const float mx = (float)input.mouse_x, my = (float)input.mouse_y;
            const bool pose_on = input.pose_brush_on();
            const bool editing = input.drag_mode == InputState::DragMode::POSE_EDIT
                              || input.drag_mode == InputState::DragMode::POSE_MOVE;

            if (!pose_on) {
                input.pose_hover = -1;
            } else if (app_state == AppState::IDLE && !line.on && !adrag.on && !editing
                       && input.drag_mode != InputState::DragMode::SCULPT) {
                // Held through a swing: the stroke drives the lever the press landed on.
                input.pose_hover = pose_pick(hinge, camera, mx, my, win_w, win_h);
            }

            // Press on the model: a new line. The anchor sits in the volume under the
            // press, sized to it; an open mesh has no far wall, so the ring stands in.
            if (pose_on && app_state == AppState::IDLE && !line.on
                && input.drag_mode == InputState::DragMode::POSE_EDIT) {
                scene.materialize_active_cpu();   // the ray cast reads mesh.pos
                Vec3 c;
                float r;
                if (pose_volume_center(*mesh, camera, mx, my, win_w, win_h, c, r)) {
                    if (r <= 0.0f) r = input.brush_size / pose_px_per_world(camera, c, win_h);
                    line.prev = hinge;
                    hinge.clear();
                    hinge.set = true;
                    hinge.anchor = hinge.lever = c;
                    hinge.radius = r;
                    hinge.grip = input.brush_size / pose_px_per_world(camera, c, win_h);
                    line.c = c; line.r = r;
                    line.on = true;
                    line.px = mx; line.py = my;
                    line.lx = line.ly = -1.0f;
                } else {
                    input.drag_mode = InputState::DragMode::NONE;
                }
            }

            // Dragging the lever out: it sits in the middle of whatever volume is under
            // the cursor; off the model it rides the plane through the anchor.
            if (line.on && input.drag_mode == InputState::DragMode::POSE_EDIT
                && (mx != line.lx || my != line.ly)) {
                line.lx = mx; line.ly = my;
                // A joint isn't fatter than the limb is long: past half the line's length,
                // what the ray measured is the body behind (an ear seen from the side has
                // the whole head there), so neither handle goes deeper than that.
                const float cap = 0.5f * std::hypot(mx - line.px, my - line.py)
                                / pose_px_per_world(camera, line.c, win_h);
                hinge.anchor = line.c;
                hinge.radius = line.r;
                pose_cap_depth(camera, line.px, line.py, win_w, win_h, cap, hinge.anchor, hinge.radius);
                Vec3 c;
                float r;
                if (pose_volume_center(*mesh, camera, mx, my, win_w, win_h, c, r)) {
                    pose_cap_depth(camera, mx, my, win_w, win_h, cap, c, r);
                    hinge.lever = c;
                } else {
                    Vec3 o, d;
                    pose_screen_ray(camera, mx, my, win_w, win_h, o, d);
                    hinge.lever = o + d * camera.view_depth(hinge.anchor);
                }
            }

            // Release: a click that never dragged keeps the hinge that was there.
            if (line.on && input.drag_mode != InputState::DragMode::POSE_EDIT) {
                if (std::hypot(mx - line.px, my - line.py) < 4.0f) hinge = line.prev;
                line.on = false;
                line.prev.clear();
                input.pose_hover = -1;
            }

            // Dragging the anchor: re-centred in the volume under the cursor (its girth
            // re-measured there); off the model it rides its own depth. The lever stays.
            if (pose_on && app_state == AppState::IDLE && !adrag.on
                && input.drag_mode == InputState::DragMode::POSE_MOVE) {
                if (hinge.set) {
                    scene.materialize_active_cpu();   // the ray cast reads mesh.pos
                    float sx = mx, sy = my;
                    camera.world_to_screen(hinge.anchor, win_w, win_h, sx, sy);
                    adrag = PoseAnchorDrag{true, mx - sx, my - sy, mx, my};
                } else {
                    input.drag_mode = InputState::DragMode::NONE;
                }
            }
            if (adrag.on && input.drag_mode == InputState::DragMode::POSE_MOVE
                && (mx != adrag.lx || my != adrag.ly)) {
                adrag.lx = mx; adrag.ly = my;
                const float tx = mx - adrag.ox, ty = my - adrag.oy;
                Vec3 c;
                float r;
                if (pose_volume_center(*mesh, camera, tx, ty, win_w, win_h, c, r)) {
                    float lx, ly;
                    camera.world_to_screen(hinge.lever, win_w, win_h, lx, ly);
                    pose_cap_depth(camera, tx, ty, win_w, win_h,
                                   0.5f * std::hypot(lx - tx, ly - ty) / pose_px_per_world(camera, c, win_h),
                                   c, r);
                    hinge.anchor = c;
                    if (r > 0.0f) hinge.radius = r;
                } else {
                    Vec3 o, d;
                    pose_screen_ray(camera, tx, ty, win_w, win_h, o, d);
                    hinge.anchor = o + d * camera.view_depth(hinge.anchor);
                }
            }
            if (adrag.on && input.drag_mode != InputState::DragMode::POSE_MOVE)
                adrag.on = false;

            // Right-click anywhere on the canvas (not a drag, not the zoom): the hinge's menu.
            // There is only ever one hinge, so nothing to aim at.
            if (pose_on && hinge.set && app_state == AppState::IDLE && !line.on && !adrag.on
                && input.drag_mode == InputState::DragMode::NONE
                && input.mouse2_just_released && !imgui_wants_mouse && !dialog_open
                && !input.zoom_modifier_held()
                && std::hypot(mx - input.mouse2_press_x, my - input.mouse2_press_y) <= 4.0f)
                input.pose_menu_request = true;

            // Delete in the pose brush (the key, or the menu's) clears the hinge, never the mesh.
            if (app_state == AppState::IDLE && !line.on && input.pose_delete_key) {
                input.pose_delete_key = false;
                std::snprintf(input.notification, sizeof(input.notification),
                              hinge.set ? "Pose hinge cleared" : "No pose hinge to clear");
                input.notification_timer = 1.5f;
                hinge.clear();
                input.pose_hover = -1;
            }

            // Size is the grip. By ratio, not re-measured: the hold is on the model, so a
            // zoom since the line was drawn must not make the next nudge of Size jump.
            static float grip_px = 0.0f;
            if (hinge.set && !line.on && grip_px > 0.0f && input.brush_size != grip_px)
                hinge.grip *= input.brush_size / grip_px;
            grip_px = input.brush_size;

            // The weights, shown on the skin while the hinge is up: red rides the lever, blue
            // barely moves, bare skin stays. The swing takes these very weights. Held Shift
            // or Show weights at zero shows the plain model. Bound when something they
            // depend on changes, never in a stroke; a mesh too big to keep up with the hand
            // waits for the release.
            // (Show weights is Pose's use of the spacing slot: a hinge lays no dabs.)
            const BrushSettings& feel = input.per_brush[(int)BrushType::POSE];
            const float weights = std::max(0.0f, std::min(1.0f, feel.spacing));
            const bool show = pose_on && hinge.set && !input.is_smooth_active() && weights > 0.0f;
            if (app_state == AppState::IDLE) {
                PosePreview& pv = pose_preview;
                const float hard = feel.hardness;
                const PosePreview now_{true, scene.active_mesh_id(), mesh->vertex_count(), scene.edit_mark(),
                                       hinge.anchor, hinge.lever, hinge.radius, hinge.grip, hard, feel.strength,
                                       mirror_effective()};
                const bool dragging = line.on || adrag.on || input.slider_mode != InputState::SliderMode::NONE;
                const bool stale = show && !pv.same(now_);
                if (stale && !(dragging && pv.ms > 30.0f)) {
                    const double t0 = glfwGetTime();
                    scene.materialize_active_cpu();   // pose_bind reads mesh.pos
                    pv.take(now_);
                    pose_bind(*mesh, hinge, hard, pv.strength, pv.mirror, pv.bind);
                    pv.color_writes = renderer.color_writes - 1;   // new weights: repaint
                    pv.ms = (float)((glfwGetTime() - t0) * 1000.0);
                    pv.logged = false;
                }
                if (show && pv.valid && !dragging && !pv.logged) {
                    pv.logged = true;
                    std::printf("[pose] hold: %zu of %u verts (%s), mirror %d | girth %.4f, grip %.4f, line %.4f, "
                                "hardness %.2f, strength %.2f | %.0f ms\n", pv.bind.ids.size(), pv.vcount,
                                pv.bind.walked ? "walked out to the grip" : "whole limb past the cut",
                                (int)pv.mirror, hinge.radius, hinge.grip,
                                (hinge.lever - hinge.anchor).length(), hard, pv.strength, pv.ms);
                }
                const bool paint = input.paint_visible;
                if (show && pv.valid && pv.id == scene.active_mesh_id() && pv.vcount == mesh->vertex_count()) {
                    if (pv.color_writes != renderer.color_writes || pv.paint != paint || pv.shown != weights
                        || renderer.pose_colors <= 0.0f) {
                        renderer.update_color_pose(*mesh, pv.bind, paint, weights);
                        renderer.pose_colors = pv.shown = weights;
                        pv.color_writes = renderer.color_writes;
                        pv.paint = paint;
                    }
                } else if (renderer.pose_colors > 0.0f) {
                    renderer.pose_colors = 0.0f;
                    renderer.update_color(*mesh);
                }
            }
        }

        // Tripwire: a locked stack whose current level doesn't match the working mesh.
        // Pen-up writes the stroke back into base/disp indexed by working-mesh vertex,
        // so a shorter level array means a write past its end — on 2026-11-21 that
        // smashed the GL driver's heap and crashed in the next ImGui draw. Refuse the
        // stroke loudly instead; a level switch (re-cascade) brings them back in line.
        if (app_state == AppState::IDLE && input.drag_mode == InputState::DragMode::SCULPT
            && multires->locked) {
            const int k = multires->current_level - multires->base_level;
            const size_t want = k <= 0 ? multires->base.vertex_count()
                              : (size_t)k <= multires->disp.size() ? multires->disp[k - 1].size() : 0;
            if (want != mesh->vertex_count()) {
                std::printf("[stroke] REFUSED: mesh %u has %u verts but its L%d stack holds %zu "
                            "— stack and surface disagree; switch level to re-sync\n",
                            scene.active_mesh_id(), mesh->vertex_count(),
                            multires->current_level, want);
                std::snprintf(input.notification, sizeof(input.notification),
                              "Mesh out of sync with its levels - switch subdiv level to fix");
                input.notification_timer = 3.0f;
                input.drag_mode = InputState::DragMode::NONE;
            }
        }

        // The active mesh's level must be on the GPU for a stroke to keep its touched list there
        // (BrushStroke::gpu_touched). Picking another mesh, from the list, the view or by a
        // group hop, didn't see to that: its strokes took the per-dab readback path, with its
        // whole-mesh fallback, until a remesh or a level switch came along.
        if (app_state == AppState::IDLE && compute.supported && multires->locked) {
            MultiresGPU& mg = scene.active_entity().multires_gpu;
            const int level = multires->current_level, k = level - multires->base_level;
            const size_t held = k <= 0 ? multires->base.vertex_count()
                              : (size_t)k <= multires->disp.size() ? multires->disp[k - 1].size() : 0;
            static uint32_t tried_id = 0xFFFFFFFFu;   // once per mesh and level, if it won't take
            static int tried_level = -1;
            if ((!mg.supported || mg.level != level) && !mg.cpu_dirty && !mg.stale_pending
                && held == mesh->vertex_count()
                && (tried_id != scene.active_mesh_id() || tried_level != level)) {
                tried_id = scene.active_mesh_id();
                tried_level = level;
                compute.cascade_out_valid = false;   // nobody's hand-off by now, least of all this mesh's
                refresh_active_gpu_residency();
                std::printf("[residency] mesh %u L%d loaded for sculpting\n", tried_id, level);
            } else if (mg.supported && mg.level == level) {
                tried_id = 0xFFFFFFFFu;
            }
        }

        // Quad dyntopo's first stroke on a mesh with levels asks to collapse them; that stroke is dropped.
        if (app_state == AppState::IDLE && input.drag_mode == InputState::DragMode::SCULPT
            && app_quad_dyntopo_ask_collapse(app))
            input.drag_mode = InputState::DragMode::NONE;

        // IDLE → SCULPTING. A dyntopo pen-up still laying (its thread, or the web's fiber) holds a new press: the stroke starts
        // where the pen is once the lay is written back (released before that: no stroke).
        if (app_state == AppState::IDLE && input.drag_mode == InputState::DragMode::SCULPT && !input.qdt_busy) {
            input.sculpting = true;
            // A colour stroke puts its colour in the recents row (the RMB square's swatches).
            if (input.current_brush == BrushType::PAINT && !input.is_smooth_active()
                && !input.is_subtract_active() && !input.paint_target_density)
                input.note_recent_colour();
            // A pose grab binds on the CPU at its first dab (pose_bind reads mesh.pos).
            if (input.current_brush == BrushType::POSE && !input.is_smooth_active())
                scene.materialize_active_cpu();

            // Active entity lives in the working buffers at offset 0; the brush
            // dispatches over its full [0, vertex_count) range.
            bench::pd_arm(renderer.gpu_dev);
            if (input.quad_dyntopo) app_quad_dyntopo_pen_down(app);
            brush_stroke.begin(renderer, camera,
                               (float)input.mouse_x, (float)input.mouse_y,
                               input.brush_size,
                               win_w, win_h, mesh->vertex_count(), *multires,
                               input.current_brush, scene.active_mesh_id(),
                               scene.active_entity().multires_gpu,
                               !screen_buffers_dirty);
            bench::pd_mark("begin: rest");
            brush_stroke.walk_x = (float)input.mouse_x;
            brush_stroke.walk_y = (float)input.mouse_y;
            brush_stroke.walk_carry = 0.0f;
            g_stroke_speed = g_hover_speed;   // updated just above, this frame: a running start
            g_stroke_t0 = glfwGetTime();
            pushes_at_stroke_start = UndoStack::global_pushes;
            stroke_was_smooth = input.is_smooth_active() || input.current_brush == BrushType::SMOOTH;
            app_state = AppState::SCULPTING;
        }

        // SCULPTING → IDLE (pen-up). finalize is a small per-frame state machine:
        // it drains in-flight dab readbacks, kicks the pen-up buffer reads, and
        // commits when they land — one call on GL, a few frames on webgpu/web.
        // app_state stays SCULPTING while it runs, which blocks new strokes and the
        // IDLE-only ops (undo, delete, merge, …) exactly like an active stroke; a
        // re-press during the reconcile starts its stroke from the IDLE transition
        // a frame or two later.
        // The release frame first lays the path that arrived before the button came up
        // (the dab loop below), and pen-up runs the frame after. Finalizing straight
        // away ended the stroke wherever the PREVIOUS frame had left it, dropping the
        // last frame of motion: ~15 px a release, up to 80 on a quick flick, so short
        // strokes stopped short of where the button came up (2026-10-20).
        bool pen_up = brush_stroke.reconciling() || pen_up_pending
                   || input.drag_mode != InputState::DragMode::SCULPT;
        if (app_state == AppState::SCULPTING && pen_up && !pen_up_pending
            && !brush_stroke.reconciling()
            && input.release_tail && brush_stroke.is_active()) {
            pen_up_pending = true;
        } else if (app_state == AppState::SCULPTING && pen_up) {
            pen_up_pending = false;
            input.sculpting = false;
            DabContext fctx { renderer, camera, compute, *mesh, *multires, input,
                              win_w, win_h, brush_stroke.vertex_count, input.brush_size,
                              mirror_effective(), mirror_pairs_effective() };
            bool had_update = false;
            if (brush_stroke.finalize(fctx, *mesh, scene.active_undo(), *multires,
                                      scene.active_entity().multires_gpu,
                                      renderer, input.current_brush,
                                      input.autosmooth && input.current_brush != BrushType::CLIP,
                                      had_update)) {
                print_undo_top("stroke-commit");
                g_path_stats.report();
                // Only if this stroke pushed an entry: a stub that never laid a dab
                // commits nothing, and a blind undo would eat the stroke BEFORE it.
                // A swing ties the lever's move to the entry it just pushed, so Ctrl+Z
                // takes the lever back with the mesh (PoseHinge::on_undo).
                if (brush_stroke.pose.on) {
                    brush_stroke.pose.on = false;
                    PoseHinge& hinge = scene.active_entity().pose;
                    const UndoEntry* top = scene.active_undo().peek_undo();
                    if (top && hinge.set && UndoStack::global_pushes > pushes_at_stroke_start)
                        hinge.moves.push_back({top->seq, brush_stroke.pose.start, hinge.lever});
                }
                // Quad dyntopo: refine what the stroke stretched. After the pose block
                // (which ties the lever to the stroke's own entry), before a tap-undo.
                // Not after Smooth (2026-12-07): smoothing evens the quads out, and the re-lay read
                // that as stretch and laid it again, finer each time.
                if (input.quad_dyntopo && UndoStack::global_pushes > pushes_at_stroke_start) {
                    if (stroke_was_smooth) app_quad_dyntopo_after_smooth(app);
                    else app_quad_dyntopo_after_stroke(app);
                }
                if (touch_undo_on_commit) {
                    touch_undo_on_commit = false;
                    if (UndoStack::global_pushes > pushes_at_stroke_start)
                        input.undo_requested = true;
                }
                screen_buffers_dirty = true;
                renderer.keep_planes_next_kick = true;   // only the mesh changed
                app_state = AppState::IDLE;
            }
        }

        // ---- Clip curve: the curve while it is drawn, the cut on release ----
        // The press latched CLIP_EDIT (input.cpp). The release runs the whole stroke
        // in one go: pen-down, the one dab (apply_clip_gpu), and app_state SCULPTING,
        // so the next frame's pen-up (above) finalizes it like any other stroke (undo, levels,
        // normals). Nothing happens while the line is drawn; the overlay shows it.
        {
            const bool drawing = input.drag_mode == InputState::DragMode::CLIP_EDIT;
            const float mx = (float)input.mouse_x, my = (float)input.mouse_y;
            if (drawing && !input.clip_drawing && app_state == AppState::IDLE) {
                input.clip_drawing = true;
                input.clip_pts.assign({mx, my});
            }
            if (input.clip_drawing && drawing) {
                const size_t k = input.clip_pts.size();
                if (std::hypot(mx - input.clip_pts[k - 2], my - input.clip_pts[k - 1]) >= 3.0f) {
                    input.clip_pts.push_back(mx);
                    input.clip_pts.push_back(my);
                }
                input.clip_flip = input.is_subtract_active();   // Ctrl, as Ctrl inverts the other brushes
                input.clip_straight = input.alt_held;
            }
            if (input.clip_drawing && !drawing) {
                input.clip_drawing = false;
                // The release point too, or a quick flick stops short of where the button came up.
                const size_t k = input.clip_pts.size();
                if (mx != input.clip_pts[k - 2] || my != input.clip_pts[k - 1]) {
                    input.clip_pts.push_back(mx);
                    input.clip_pts.push_back(my);
                }
                ClipPath path;
                clip_prepare(input.clip_pts, input.clip_straight, win_w, win_h, path);
                const bool flip = input.clip_flip;
                // The same guard as a stroke's tripwire below: a stack out of step
                // with the surface would take the write-back past its end.
                bool in_sync = true;
                if (multires->locked) {
                    const int k = multires->current_level - multires->base_level;
                    const size_t want = k <= 0 ? multires->base.vertex_count()
                                      : (size_t)k <= multires->disp.size() ? multires->disp[k - 1].size() : 0;
                    in_sync = want == mesh->vertex_count();
                }
                const char* note = nullptr;
                if (app_state != AppState::IDLE || !path.ok) {
                    // a click, or something else is running: nothing to cut
                } else if (!in_sync) {
                    note = "Mesh out of sync with its levels - switch subdiv level to fix";
                } else if (!compute.supported || !compute.has_pose()) {
                    note = "Clip needs GPU compute";
                } else {
                    scene.materialize_active_cpu();
                    bench::pd_arm(renderer.gpu_dev);
                    brush_stroke.begin(renderer, camera, mx, my, input.brush_size,
                                       win_w, win_h, mesh->vertex_count(), *multires,
                                       BrushType::CLIP, scene.active_mesh_id(),
                                       scene.active_entity().multires_gpu,
                                       !screen_buffers_dirty);
                    DabContext ctx { renderer, camera, compute, *mesh, *multires, input,
                                     win_w, win_h, brush_stroke.vertex_count, input.brush_size,
                                     mirror_effective(), mirror_pairs_effective() };
                    const uint32_t moved = brush_stroke.apply_clip_gpu(ctx, path, flip);
                    std::printf("[clip] %s, %zu points drawn%s, mirror %d: %u of %u verts moved\n",
                                input.clip_straight ? "straight" : "curve", input.clip_pts.size() / 2,
                                flip ? ", flipped" : "", (int)ctx.mirror_x, moved,
                                mesh->vertex_count());
                    if (moved == 0) note = "Clip: nothing on the shaded side";
                    brush_stroke.post_dab(ctx);
                    brush_stroke.post_frame(ctx);
                    brush_stroke.needs_mesh_update = true;
                    pushes_at_stroke_start = UndoStack::global_pushes;
                    input.sculpting = true;
                    app_state = AppState::SCULPTING;
                }
                if (note) {
                    std::snprintf(input.notification, sizeof(input.notification), "%s", note);
                    input.notification_timer = 2.0f;
                }
            }
        }

        // ---- State-specific update ----

        if (app_state == AppState::IDLE) {
            app_idle_update(app, win_w, win_h, dx, dy);   // app_idle.cpp: camera, object move/scale/spin, undo/redo, one-shots
        }

        // A clip's one dab ran at the release; its stroke only waits here for pen-up.
        if (app_state == AppState::SCULPTING && input.current_brush != BrushType::CLIP) {
            bool wrapped = wrap_cursor(window, input, win_w, win_h);
            // A wrap teleports the cursor to the far edge. Restart the path there, or
            // the next frame would lay a line of dabs straight across the screen.
            if (wrapped) {
                brush_stroke.walk_x = (float)input.mouse_x;
                brush_stroke.walk_y = (float)input.mouse_y;
                g_stroke_speed.x = (float)input.mouse_x;   // the jump isn't hand speed
                g_stroke_speed.y = (float)input.mouse_y;
                brush_stroke.walk_carry = 0.0f;
                input.path_n = 0;
#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
                g_mouse_history.forget();
#endif
            }

            if (brush_stroke.is_active() && !wrapped) {
                bool is_smooth = input.is_smooth_active() ||
                                 input.current_brush == BrushType::SMOOTH;
                bool is_move = input.current_brush == BrushType::MOVE;
                bool is_limb = input.current_brush == BrushType::LIMB;
                bool is_pose = input.current_brush == BrushType::POSE && !is_smooth;
                // The grab brushes capture once and drive per-frame: one dab at the
                // live cursor, no spline interpolation, no dab-spacing advance.
                bool is_grab = is_move || is_limb || is_pose;

                // live_brush_slot() rather than a second copy of the same rule: it is
                // now defined as exactly `is_smooth ? SMOOTH : current_brush`, and the
                // HUD and the sliders address that same slot. Two hand-kept copies of
                // this rule is what let the slider edit one brush while the dab loop
                // read another (CHANGES 2026-08-23).
                const BrushSettings& eff = input.per_brush[(int)input.live_brush_slot()];
                float eff_strength = eff.strength;
                float eff_hardness = eff.hardness;

                // Pen pressure → strength & size (independent floors). Synthetic 1.0
                // unless the PEN is the device currently driving input.
                //
                // tablet.available() alone is the wrong question, and asking it was a
                // real regression: it only says a tablet is plugged in. Tablet::pressure()
                // is sticky — it holds the last stylus sample — so with the pen resting on
                // the desk it reads ~0, and every mouse stroke came out at the ramp floor
                // (0.05x strength, all brushes). The K toggle used to be the escape hatch
                // for exactly that; removing K on 2026-08-07 exposed it.
                //
                // active_device is the signal that was already correct: the arbiter
                // switches to TABLET on stylus samples or proximity and back to MOUSE on
                // cursor motion with the pen out of range, and it is frozen mid-stroke,
                // so this cannot flip under a stroke in progress.
                bool pressure_is_synthetic = !(tablet.available() &&
                                               input.active_device == InputDevice::TABLET);
                float pressure = pressure_is_synthetic ? 1.0f : tablet.pressure();
                float p_shaped = std::pow(pressure, PRESSURE_GAMMA);

                // Max brush effect (burger menu slider) is the CEILING of this ramp, not
                // a scale applied after it: at full input the dab lands on exactly
                // max_effect × nominal strength, and the floor stays where it is so a
                // feather-light pen touch still fades to near-nothing.
                //
                // Only the additive-displacement brushes are capped. They accumulate
                // without bound, so an uncapped full-strength dab overshoots — that is
                // the whole reason the mouse path was held back to 0.6 in the first
                // place. Move/Limb read strength as a cursor-tracking ratio, and
                // Smooth/Mask/Paint converge on a target (neighbour average, mask=1, a
                // colour); capping those would only make them take longer to arrive at
                // the same result, so they keep the full 1.0 ceiling.
                BrushType bt = input.live_brush_slot();
                bool additive_brush = (bt == BrushType::DRAW  || bt == BrushType::INFLATE ||
                                       bt == BrushType::CREASE || bt == BrushType::PINCH ||
                                       bt == BrushType::STIPPLE);
                // Stipple lays discrete stamps, not a bead: a stamp's depth is its
                // strength, whatever the spacing or the hand speed, so it opts out of
                // the density compensation and the speed falloff below (it still takes
                // the max-effect ceiling and pen pressure like the other additives).
                const bool is_stipple = bt == BrushType::STIPPLE || bt == BrushType::PAINT_STIPPLE;
                const StippleSettings& stipple_st =
                    bt == BrushType::PAINT_STIPPLE ? input.paint_stipple : input.stipple;
                // One max effect for both devices; a mouse dab (always full input) lands
                // at MOUSE_EFFECT_HOLDBACK of it, where a pen has to press to the stop.
                float ceiling = additive_brush
                    ? input.max_effect * (pressure_is_synthetic ? MOUSE_EFFECT_HOLDBACK : 1.0f)
                    : 1.0f;
                eff_strength *= PRESSURE_STR_FLOOR +
                                (ceiling - PRESSURE_STR_FLOOR) * p_shaped;

                float eff_brush_size = input.brush_size *
                    (PRESSURE_SIZE_FLOOR + (1.0f - PRESSURE_SIZE_FLOOR) * p_shaped);

                // Speed falloff: tracked every stroke frame so the speed is warm if the
                // slider moves mid-session; applied only without real pressure, and not
                // to Move/Limb, which read strength as how closely to track the cursor.
                {
                    const double now = glfwGetTime();
                    const float dt = (float)(now - g_stroke_speed.t);
                    if (dt > 0.0f) {
                        const float d = std::hypot((float)input.mouse_x - g_stroke_speed.x,
                                                   (float)input.mouse_y - g_stroke_speed.y);
                        const float a = 1.0f - std::exp(-dt / SPEED_TAU);
                        g_stroke_speed.px_s += (d / dt - g_stroke_speed.px_s) * a;
                        g_stroke_speed.x = (float)input.mouse_x;
                        g_stroke_speed.y = (float)input.mouse_y;
                        g_stroke_speed.t = now;
                    }
                    // Hardness softens at half the rate and the size shrinks at a tenth: a
                    // fast stroke lands lighter, a little more feathered and slightly
                    // thinner, the way a quick pen stroke does. Size never drops below 80%
                    // (SPEED_SIZE_FLOOR), and spacing and the density compensation below
                    // already follow eff_brush_size, as for a pen.
                    if (pressure_is_synthetic && !is_grab && !is_stipple && input.speed_gain > 0.0f) {
                        // The soft landing (START_RAMP_*): an imagined speed, fading.
                        float u = (float)(now - g_stroke_t0) / START_RAMP_S;
                        u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
                        const float landing = START_RAMP_SPEED * (1.0f - u) * (1.0f - u);
                        const float k = input.speed_gain * std::max(g_stroke_speed.px_s, landing) / SPEED_REF;
                        eff_strength   *= std::max(SPEED_FLOOR, 1.0f / (1.0f + k));
                        const float hf  = std::max(SPEED_FLOOR, 1.0f / (1.0f + 0.5f * k));
                        // Paint feathers the softness instead: scaling hardness itself
                        // meant full hardness never arrived mid-stroke, and the hard,
                        // vertex-stepped edge at the top of the slider is the point there.
                        if (input.current_brush == BrushType::PAINT)
                            eff_hardness = std::max(0.0f, 1.0f - (1.0f - eff_hardness) / hf);
                        else
                            eff_hardness *= hf;
                        float size_k = std::max(SPEED_SIZE_FLOOR, 1.0f / (1.0f + 0.1f * k));
                        // Clay's dab is a flat-topped slab, so a lighter one is thinner but
                        // just as wide: the landing's 20% narrowing barely shows. Its landing
                        // (not a fast end) narrows harder, to ~57% at full gain.
                        if (bt == BrushType::CLAY) {
                            const float kl = input.speed_gain * landing / SPEED_REF;
                            size_k = std::min(size_k, std::max(CLAY_LANDING_SIZE_FLOOR, 1.0f / (1.0f + 0.25f * kl)));
                        }
                        eff_brush_size *= size_k;
                    }
                }

                // This frame's pointer path: from where the last frame's path ended,
                // through every position reported since (InputState::path_x), to the
                // cursor. Dabs are laid along its arc length, carrying the distance left
                // over since the last dab into the next frame, so a fast circle at a low
                // frame rate still follows the hand instead of cutting corners between
                // one sample per frame. (A Catmull-Rom spline through those per-frame
                // samples used to stand in for the missing points; with the real points
                // there is nothing left to guess.)
                float cur_x = (float)input.mouse_x;
                float cur_y = (float)input.mouse_y;
                if (input.release_tail) {   // the release frame: stop where the button came up
                    input.path_n = input.release_path_n;
                    cur_x = input.release_x;
                    cur_y = input.release_y;
                }
                static float pts_x[InputState::kPathMax + 2], pts_y[InputState::kPathMax + 2];
                int np = 0;
                pts_x[np] = brush_stroke.walk_x;
                pts_y[np] = brush_stroke.walk_y;
                np++;
                for (int i = 0; i < input.path_n; i++) {
                    pts_x[np] = input.path_x[i];
                    pts_y[np] = input.path_y[i];
                    np++;
                }
                if (pts_x[np - 1] != cur_x || pts_y[np - 1] != cur_y) {
                    pts_x[np] = cur_x;
                    pts_y[np] = cur_y;
                    np++;
                }
                g_path_stats.frame(input.path_n);

                float dab_dist = brush_stroke.walk_carry;
                for (int i = 0; i + 1 < np; i++) {
                    float sx = pts_x[i + 1] - pts_x[i], sy = pts_y[i + 1] - pts_y[i];
                    dab_dist += std::sqrt(sx * sx + sy * sy);
                }
                // eff.spacing (not the live global): transient shift-smooth doesn't
                // swap the live globals, so this is what makes it use Smooth's spacing.
                //
                // Scale off eff_brush_size, NOT input.brush_size: the dab that gets
                // dispatched has the pressure-scaled radius, so pairing the step with
                // the raw slider left a light-pressure stroke stepping up to 1/0.40 =
                // 2.5x its own footprint — gaps at nothing but a soft touch.
                // Ceiling enforced HERE, not just on the slider: eff comes straight out
                // of per_brush[], which load, profile-switch and brush-switch all write.
                // Clay shipped a visible stamp lattice once because one of those paths
                // handed it another brush's spacing, so the invariant lives at the point
                // of use where nothing can route around it. See max_spacing_for.
                float eff_spacing = std::min(eff.spacing,
                                             max_spacing_for(input.live_brush_slot()));
                float spacing = eff_brush_size * eff_spacing;

                // Foreshortening. This step is in screen pixels, but the dab deposits
                // into a world-space SPHERE of a radius fixed by the orbit distance
                // (BrushStroke::anchor_world_radius). On a surface tilted t away from
                // the view plane, a d-pixel screen step lands d/cos(t) apart in 3D, so
                // a fixed screen step spreads the spheres until they stop overlapping
                // (past ~1.0 R) and a continuous stroke breaks into discrete beads —
                // the long-standing "choppy at oblique angles" bug. Multiply the step
                // by cos(t) so the WORLD spacing stays put.
                //
                // The point normal is enough here: it only scales the step, so texel
                // noise perturbs spacing slightly rather than placing anything. This
                // is the same cosine set_anchor already inverts for screen_slack — the
                // scan box was foreshortening-corrected all along, the step never was.
                // Falls back to 1.0 (old behaviour) whenever the plane cache can't
                // answer, so a not-yet-landed webgpu readback can't stall the stroke.
                {
                    float n[3];
                    if (renderer.sample_normal((int)cur_x, (int)cur_y, n)) {
                        float nl = std::sqrt(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
                        if (nl > 1e-6f) {
                            Vec3 vd = camera.get_view_direction();
                            float c = std::fabs((vd.x*n[0] + vd.y*n[1] + vd.z*n[2]) / nl);
                            spacing *= std::max(c, DAB_SPACING_MIN_COS);
                        }
                    }
                }
                spacing = std::max(spacing, 1.0f);   // never sub-pixel

                // Captured before the dab block flips BEGIN to ACTIVE.
                const bool first_dab = brush_stroke.phase == StrokePhase::BEGIN;
                int dab_count = 0;
                if (is_grab || first_dab) {
                    dab_count = 1;
                } else if (dab_dist >= spacing) {
                    dab_count = (int)(dab_dist / spacing);
                }

                // Budget. Every dab dispatches over the WHOLE vertex array, so the
                // count is linear GPU cost and the correction above can multiply it by
                // 3.3x. Stretch the step to fit rather than dropping dabs: dropping
                // them would leave last_dab behind the cursor and the stroke would
                // rubber-band for frames afterwards. Only bites on a fast flick, where
                // the spacing was already coarser than the tuning anyway.
                if (dab_count > DAB_COUNT_MAX) {
                    dab_count = DAB_COUNT_MAX;
                    spacing = dab_dist / (float)DAB_COUNT_MAX;
                }
                // Time budget on top of the count budget. DAB_COUNT_MAX counts dabs, not
                // work, and a dab's GPU cost grows with the area it covers: a 300 px
                // Smooth dab at 5.2M is ~100 ms on a Vega 8 iGPU, so a frame that queues
                // 20 of them is 2 s of GPU work, and that frame lets the cursor run further
                // so the next one wants even more. Steer the next frame's allowance by
                // measured frame time, and stretch the step to fit as above so the stroke
                // keeps up with the cursor (wifetop, 2026-11-29).
                // GL doesn't wait on the GPU, so a frame's cost shows up a frame or two
                // later: blame the last TWO frames' dabs. And a stroke starts from what
                // the previous one learned, scaled by brush area, so the first frames of a
                // big brush don't queue a full 64 before anything has been measured.
                {
                    static double budget_prev_t = 0.0;
                    static int    budget_prev_dabs = 0, budget_prev2_dabs = 0;
                    static float  dab_allow = (float)DAB_COUNT_MAX;
                    static float  learned_allow = 0.0f, learned_size = 0.0f;
                    const double now = glfwGetTime();
                    if (first_dab) {
                        if (learned_size > 0.0f && eff_brush_size > 0.0f) {
                            const float r = learned_size / eff_brush_size;
                            dab_allow = learned_allow * r * r;
                        } else {
                            dab_allow = 8.0f;   // nothing learned yet this session
                        }
                        dab_allow = std::max(2.0f, std::min((float)DAB_COUNT_MAX, dab_allow));
                        budget_prev_dabs = budget_prev2_dabs = 0;
                    } else {
                        const int recent = budget_prev_dabs + budget_prev2_dabs;
                        const double frame_ms = (now - budget_prev_t) * 1000.0;
                        if (frame_ms > DAB_FRAME_TARGET_MS && recent > 0) {
                            const float fit = (float)recent * (float)(DAB_FRAME_TARGET_MS / frame_ms);
                            dab_allow = std::max(1.0f, std::min(dab_allow, fit));
                        } else if (frame_ms <= DAB_FRAME_TARGET_MS) {
                            dab_allow = std::min((float)DAB_COUNT_MAX, dab_allow * 1.25f + 1.0f);
                        }
                    }
                    const int allow = std::max(1, (int)dab_allow);
                    if (dab_count > allow) {
                        dab_count = allow;
                        spacing = dab_dist / (float)allow;
                    }
                    budget_prev_t = now;
                    budget_prev2_dabs = budget_prev_dabs;
                    budget_prev_dabs = dab_count;
                    learned_allow = dab_allow;
                    learned_size = eff_brush_size;
                    static const bool dab_trace = std::getenv("CHISEL_DAB_TRACE") != nullptr;
                    if (dab_trace) {
                        std::printf("[dabtrace] t=%.3f dabs=%d allow=%d dist=%.0f spacing=%.1f size=%.0f\n",
                                    now, dab_count, allow, dab_dist, spacing, eff_brush_size);
                        std::fflush(stdout);
                    }
                }
                // Stipple's Scatter makes every dab `copies` stamps, each a full Draw
                // dab, so the budget is in stamps: stretch the step the same way rather
                // than let a flick with 64 copies queue 4096 dabs in one frame.
                if (is_stipple && stipple_st.scatter && !first_dab) {
                    const int per = std::max(1, stipple_st.copies);
                    const int cap = std::max(1, STIPPLE_STAMPS_MAX / per);
                    if (dab_count > cap) {
                        dab_count = cap;
                        spacing = dab_dist / (float)cap;
                    }
                }

                // Crease Build: while the brush rests (no dab due from movement), keep
                // dabbing where the last one landed, up to 20 a second at 100%. A pause
                // longer than a frame doesn't bank dabs: at most one per frame, no backlog.
                bool hold_dab = false;
                {
                    static double hold_prev = 0.0;
                    static float hold_acc = 0.0f;
                    const double now = glfwGetTime();
                    const bool building = input.current_brush == BrushType::CREASE && !is_smooth
                                       && !is_grab && input.crease_build > 0.0f;
                    if (first_dab || !building || dab_count > 0) {
                        hold_acc = 0.0f;
                    } else {
                        hold_acc += (float)std::min(now - hold_prev, 0.1);
                        const float interval = 1.0f / (20.0f * input.crease_build);
                        if (hold_acc >= interval) {
                            hold_acc = std::min(hold_acc - interval, interval);
                            dab_count = 1;
                            hold_dab = true;
                        }
                    }
                    hold_prev = now;
                }

                // Decouple stroke strength from dab DENSITY.
                //
                // The additive brushes deposit per dab, so material laid per unit of
                // stroke length is (per-dab amount)/spacing — which means every change
                // to spacing silently rescaled strength. That coupling predates all of
                // this, but the foreshortening fix made it bite: taking spacing off
                // eff_brush_size packs dabs 1/(0.40+0.60*pressure) tighter, up to 2.5x
                // at the pressure floor, so mid-pressure pen strokes started depositing
                // ~1.4-2.5x more per unit length than the defaults were tuned against.
                // It read as "the brush strength reduction got reverted".
                //
                // Normalise against a FIXED reference — face-on, full pressure, at the
                // default spacing — so material per unit length is what strength says it
                // is, independent of pressure-size, viewing angle AND the spacing slider.
                // A grazing stroke lays the same bead as a face-on one instead of the old
                // thin, gappy one.
                //
                // The reference used to be `input.brush_size * eff.spacing`, i.e. it
                // tracked the live spacing setting — so eff.spacing appeared in both the
                // actual step and the reference and cancelled itself out of the ratio.
                // The correction covered pressure and tilt but not the user's own slider,
                // leaving deposit per unit length scaling as 1/spacing: tighten the
                // spacing and the same nominal strength dug in visibly harder. Referencing
                // SPACING_REF instead leaves the ratio proportional to eff.spacing, which
                // is exactly what cancels the 1/spacing in dabs-per-unit-length.
                //
                // Same brush set as the max-effect ceiling above (additive_brush), for
                // the same reason: these accumulate without bound. Move/Limb track the
                // cursor, and Smooth/Mask/Paint/Clay converge on a target, so denser dabs
                // make those settle sooner rather than pile up.
                //
                // The clamp scales with the spacing setting rather than sitting at a flat
                // [0.20, 1.0]. Its job is unchanged — the ceiling stops the budget branch
                // above turning a fast flick into a gouge, the floor keeps a
                // near-silhouette dab registering — but a flat 1.0 ceiling would clip the
                // very boost that decouples wide spacing, undoing the fix above 0.25. At
                // s == SPACING_REF the window is [0.20, 1.0], i.e. exactly what it was.
                {
                    float ref_spacing = input.brush_size * SPACING_REF;
                    if (additive_brush && !is_stipple && ref_spacing > 1e-6f) {
                        float window = eff.spacing / SPACING_REF;
                        float comp   = spacing / ref_spacing;
                        float lo = 0.20f * window, hi = window;
                        comp = comp < lo ? lo : (comp > hi ? hi : comp);
                        eff_strength *= comp;
                    }
                }

                if (dab_count > 0) {
                if (brush_stroke.phase == StrokePhase::BEGIN)
                    brush_stroke.phase = StrokePhase::ACTIVE;

                // Place this frame's dabs along the path: the first one `spacing` of arc
                // past the last dab (the carry has already covered part of that), then
                // every `spacing` after it. Grab brushes and a stroke's first dab sit on
                // the cursor itself.
                static float dab_px[DAB_COUNT_MAX], dab_py[DAB_COUNT_MAX];
                if (is_grab || first_dab) {
                    dab_px[0] = cur_x;
                    dab_py[0] = cur_y;
                } else if (hold_dab) {
                    dab_px[0] = brush_stroke.last_dab_x;
                    dab_py[0] = brush_stroke.last_dab_y;
                } else {
                    int k = 0;
                    float to_next = std::max(spacing - brush_stroke.walk_carry, 0.0f);
                    for (int i = 0; i + 1 < np && k < dab_count; i++) {
                        float ax = pts_x[i], ay = pts_y[i];
                        float sx = pts_x[i + 1] - ax, sy = pts_y[i + 1] - ay;
                        float len = std::sqrt(sx * sx + sy * sy);
                        float at = 0.0f;   // arc position within this segment
                        while (k < dab_count && len - at >= to_next) {
                            at += to_next;
                            float t = len > 1e-6f ? at / len : 1.0f;
                            dab_px[k] = ax + sx * t;
                            dab_py[k] = ay + sy * t;
                            k++;
                            to_next = spacing;
                        }
                        to_next -= len - at;
                    }
                    for (; k < dab_count; k++) {   // float rounding at the very end
                        dab_px[k] = cur_x;
                        dab_py[k] = cur_y;
                    }
                }

                brush_stroke.gpu_dirty.clear();

                for (int dab_i = 0; dab_i < dab_count; dab_i++) {
                    bench::split_to(bench::Split::APPLY);
                    // Each dab records into one encoder and submits once, instead of
                    // one submit per kernel step (WebGPU; no-op on GL). See gpu.h.
                    gpu::batch_begin(compute.gpu_dev);
                    const float dab_x = dab_px[dab_i];
                    const float dab_y = dab_py[dab_i];

                    DabContext ctx { renderer, camera, compute, *mesh, *multires, input, win_w, win_h,
                                     brush_stroke.vertex_count, eff_brush_size,
                                     mirror_effective(), mirror_pairs_effective() };

                    if (is_smooth) {
                        // Smooth gesture while painting blends colours, not geometry.
                        // Same idea while masking: blend mask values, not geometry —
                        // otherwise the stroke moves verts but finalize (keyed on
                        // current_brush == MASK) records only mask deltas, leaving an
                        // un-undoable geometry edit on the mesh.
                        if (input.current_brush == BrushType::PAINT &&
                            input.paint_target_density &&
                            compute.supported && compute.has_density_smooth()) {
                            brush_stroke.apply_density_smooth_gpu(ctx, dab_x, dab_y, eff_strength, eff_hardness);
                        } else if (input.current_brush == BrushType::PAINT &&
                            compute.supported && compute.has_color_smooth()) {
                            brush_stroke.apply_color_smooth_gpu(ctx, dab_x, dab_y, eff_strength, eff_hardness);
                        } else if (input.current_brush == BrushType::MASK &&
                                   compute.supported && compute.has_mask_smooth()) {
                            brush_stroke.apply_mask_smooth_gpu(ctx, dab_x, dab_y, eff_strength, eff_hardness);
                        } else {
                            brush_stroke.apply_smooth(ctx, dab_x, dab_y, eff_strength, eff_hardness);
                        }
                    } else if (is_move) {
                        brush_stroke.apply_move_gpu(ctx, dx, dy, eff_strength, eff_hardness);
                    } else if (is_limb) {
                        brush_stroke.apply_limb_gpu(ctx, dx, dy, eff_strength, eff_hardness);
                    } else if (is_pose) {
                        // The weights on show, when they are this hinge's. Its own hardness,
                        // not the speed-scaled one: a hinge has no landing to soften.
                        const PoseHinge& ph = scene.active_entity().pose;
                        const PosePreview want{true, scene.active_mesh_id(), mesh->vertex_count(), scene.edit_mark(),
                                               ph.anchor, ph.lever, ph.radius, ph.grip, eff.hardness, eff.strength,
                                               ctx.mirror_x};
                        brush_stroke.apply_pose_gpu(ctx, dx, dy, eff.hardness, eff.strength, scene.active_entity().pose,
                                                    pose_preview.same(want) ? &pose_preview.bind : nullptr);
                    } else if (input.current_brush == BrushType::CREASE) {
                        brush_stroke.apply_crease(ctx, dab_x, dab_y, eff_strength, eff_hardness,
                                                  input.is_subtract_active());
                    } else if (input.current_brush == BrushType::PINCH) {
                        brush_stroke.apply_pinch(ctx, dab_x, dab_y, eff_strength, eff_hardness,
                                                  input.is_subtract_active());
                    } else if (input.current_brush == BrushType::MASK) {
                        if (compute.supported && compute.has_mask()) {
                            brush_stroke.apply_mask_gpu(ctx, dab_x, dab_y,
                                                        eff_strength, eff_hardness,
                                                        input.is_subtract_active());
                        } else {
                            brush_stroke.apply_mask(renderer, camera, *mesh,
                                                    dab_x, dab_y,
                                                    eff_brush_size, eff_strength,
                                                    eff_hardness,
                                                    input.is_subtract_active(),
                                                    ctx.mirror_pairs,  // no B lobe here — this fallback walks mirror_x_map
                                                    win_w, win_h);

                            std::vector<uint32_t> mask_dirty;
                            brush_stroke.apply_mask_changes(*mesh, mask_dirty);
                            if (!mask_dirty.empty()) {
                                renderer.update_mask_partial(*mesh, mask_dirty);
                            }
                        }
                    } else if (input.current_brush == BrushType::PAINT && input.paint_blend_active) {
                        // Blend: drag colour along the stroke. Needs a direction, so the
                        // stroke's first dab and a resting brush lay nothing.
                        const float px = dab_i > 0 ? dab_px[dab_i - 1] : brush_stroke.last_dab_x;
                        const float py = dab_i > 0 ? dab_py[dab_i - 1] : brush_stroke.last_dab_y;
                        const float sx = dab_x - px, sy = dab_y - py;
                        const bool moved = !(first_dab && dab_i == 0) && sx * sx + sy * sy > 1e-4f;
                        if (!moved) {
                            // nothing to drag yet
                        } else if (input.paint_target_density) {
                            // Density has no directional pass: a plain smooth there.
                            if (compute.supported && compute.has_density_smooth())
                                brush_stroke.apply_density_smooth_gpu(ctx, dab_x, dab_y, eff_strength, eff_hardness);
                        } else if (compute.supported && compute.has_color_smooth()) {
                            brush_stroke.apply_color_smooth_gpu(ctx, dab_x, dab_y, eff_strength,
                                                                eff_hardness, sx, sy);
                        }
                    } else if (input.current_brush == BrushType::PAINT && is_stipple) {
                        // Paint mode's Stipple: same stamps, colour or density ink.
                        const bool dens = input.paint_target_density;
                        if (dens ? (compute.supported && compute.has_density_kernels())
                                 : (compute.supported && compute.has_color())) {
                            brush_stroke.apply_stipple(ctx, dab_x, dab_y, eff_strength, eff_hardness,
                                                       input.is_subtract_active(), stipple_st,
                                                       dens ? BrushStroke::StippleInk::Density
                                                            : BrushStroke::StippleInk::Colour);
                        }
                    } else if (input.current_brush == BrushType::PAINT) {
                        if (input.paint_target_density) {
                            if (compute.supported && compute.has_density_kernels()) {
                                brush_stroke.apply_density_gpu(ctx, dab_x, dab_y,
                                                               eff_strength, eff_hardness,
                                                               input.is_subtract_active());
                            }
                        } else if (compute.supported && compute.has_color()) {
                            brush_stroke.apply_color_gpu(ctx, dab_x, dab_y,
                                                         eff_strength, eff_hardness,
                                                         input.is_subtract_active());
                        }
                    } else if (input.current_brush == BrushType::DRAW) {
                        brush_stroke.apply_draw(ctx, dab_x, dab_y, eff_strength, eff_hardness,
                                                input.is_subtract_active());
                    } else if (input.current_brush == BrushType::CLAY) {
                        brush_stroke.apply_draw(ctx, dab_x, dab_y, eff_strength, eff_hardness,
                                                input.is_subtract_active(), false, true);
                    } else if (input.current_brush == BrushType::INFLATE) {
                        brush_stroke.apply_draw(ctx, dab_x, dab_y, eff_strength, eff_hardness,
                                                input.is_subtract_active(), true);
                    } else if (input.current_brush == BrushType::STIPPLE) {
                        brush_stroke.apply_stipple(ctx, dab_x, dab_y, eff_strength, eff_hardness,
                                                   input.is_subtract_active(), stipple_st);
                    }

                    // Mask and paint write straight to their own VBO and never move
                    // geometry, so they skip the position/normal post-dab sync.
                    // Stipple post_dabs each of its stamps itself.
                    bool is_nongeo = input.current_brush == BrushType::MASK
                                  || input.current_brush == BrushType::PAINT;
                    if (!is_nongeo && !is_stipple) {
                        bench::split_to(bench::Split::POSTDAB);
                        brush_stroke.post_dab(ctx);
                    }
                    // One GPU job per dab. The frame-time budget above only learns
                    // after the fact, so a single frame can still queue many heavy
                    // dabs; flushing keeps each job to one dab's work, well inside the
                    // kernel watchdog, however many dabs the frame holds.
                    gpu::flush(compute.gpu_dev);
                    gpu::batch_end(compute.gpu_dev);
                }
                bench::split_to(bench::Split::POST);

                brush_stroke.last_dab_x = dab_px[dab_count - 1];
                brush_stroke.last_dab_y = dab_py[dab_count - 1];
                brush_stroke.needs_mesh_update = true;
                } // dab_count > 0

                // The next frame's path starts here. Whatever arc is left past the last
                // dab carries over; with no dab this frame, all of it does.
                if (is_grab || first_dab)
                    brush_stroke.walk_carry = 0.0f;
                else if (hold_dab)
                    brush_stroke.walk_carry = dab_dist;   // a rest dab spends none of the path
                else
                    brush_stroke.walk_carry = std::max(dab_dist - spacing * (float)dab_count, 0.0f);
                brush_stroke.walk_x = cur_x;
                brush_stroke.walk_y = cur_y;

                // Runs every stroke frame (not just dab frames): drains landed async
                // dab readbacks — snap/normals bookkeeping for dabs kicked 1–2 frames
                // ago — then dispatches partial normals for whatever landed.
                {
                    DabContext ctx { renderer, camera, compute, *mesh, *multires, input, win_w, win_h,
                                     brush_stroke.vertex_count, eff_brush_size,
                                     mirror_effective(), mirror_pairs_effective() };
                    brush_stroke.post_frame(ctx);
                }
            }
        }

        bench::pd_mark("dabs + everything before render");
        bench::copy_test(renderer.gpu_dev, renderer.vbo_pos,
                         (uint64_t)mesh->vertex_count() * 3 * sizeof(float), multires->current_level);
        recorder::frame_state((long)mesh->vertex_count(), (long)mesh->tri_count(), multires->current_level,
                              (long)scene.edit_mark());
        app_render_frame(app, win_w, win_h, imgui_wants_mouse);   // app_render.cpp: draw, UI, present
        bench::pd_mark("render + present");
        bench::pd_frame();
        if (bench::active()) {
            const int lvl = multires->current_level;
            bench::Phase ph = bench::Phase::IDLE;
            if (lvl != perf_prev_level)                          ph = bench::Phase::SWITCH;
            else if (brush_stroke.is_active())                   ph = bench::Phase::SCULPT;
            else if (app_state == AppState::SCULPTING
                     || brush_stroke.reconciling()
                     || brush_stroke.dab_readbacks_pending())    ph = bench::Phase::PENUP;
            bench::frame_end(lvl, ph);
            perf_prev_level = lvl;
        }
        input.end_frame();
    };

#ifdef __EMSCRIPTEN__
    web_install_dom_listeners();   // web_bridge.cpp

    // Browser drives the loop via requestAnimationFrame (fps=0). simulate_infinite_loop
    // =true unwinds out of main() but preserves its stack, so &frame and every captured
    // local stay valid; the trampoline (a captureless lambda → C function pointer)
    // forwards each tick to `frame`. Code after this line never runs on the web.
    emscripten_set_main_loop_arg(
        [](void* p) { (*static_cast<decltype(frame)*>(p))(); }, &frame, 0, true);
#else
    while (!glfwWindowShouldClose(window)) frame();
    if (recorder::recording()) {   // closed mid-recording: keep what there is
        std::string msg;
        recorder::stop(msg);
    }
#endif

    // Closing with everything saved: this session's autosave has nothing left to
    // rescue. Closing unsaved keeps it for the next launch to offer.
    if (scene.edit_mark() == clean_edit_mark && scene.retopo_rev() == clean_retopo_rev)
        autosave_drop_session();
    autosave_shutdown();

    ui_backdrop::shutdown();
#ifdef CHISEL_BACKEND_WEBGPU
    ImGui_ImplWGPU_Shutdown();
#else
    ImGui_ImplOpenGL3_Shutdown();
#endif
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    // Catch anything still inside the autosave debounce window on the way out. Native
    // only — on web this line is unreachable (see the main-loop note above), which is
    // what chisel_flush_settings/pagehide exists to cover.
    settings_save(input);

    tablet.shutdown();
    bench::shutdown();
    debug_console::shutdown();
    return 0;   // window_closer closes the window, last
}
