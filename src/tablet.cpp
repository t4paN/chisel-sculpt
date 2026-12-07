#include "tablet.h"
#include "recorder.h"

#if defined(__EMSCRIPTEN__)

// ---- Web: pen pressure via PointerEvent ----
//
// Must come before the __linux__ branch: the Emscripten target has no X11 to dlopen.
//
// There is no device to open and nothing to drain — the browser delivers pressure on the
// same pointermove/pointerdown events the app already listens to for cursor position, so
// the DOM pushes into chisel_set_pen and poll() is a no-op.
//
// pointerType is the discriminator, NOT pressure: a mouse reports a constant 0.5 while
// held (0 while up), which is indistinguishable from a pen at half force. Availability
// therefore latches on the first 'pen' event and stays true — a stylus that has touched
// the tablet once is still present while the user's hand is back on the mouse.
//
// init() returns false because at startup nothing has touched the tablet yet. That is
// not a failure: the main loop already polls available() every frame to catch native
// hotplug, so the first pen contact lights up the same "tablet connected" path for free.

#include <emscripten.h>

namespace {
bool          g_web_pen_seen  = false;
float         g_web_pressure  = 1.0f;
unsigned long g_web_pen_count = 0;
}

extern "C" EMSCRIPTEN_KEEPALIVE void chisel_set_pen(int is_pen, double pressure) {
    if (!is_pen) return;               // mouse/touch events carry no usable force
    g_web_pen_seen = true;
    g_web_pen_count++;
    float p = (float)pressure;
    g_web_pressure = p < 0.0f ? 0.0f : (p > 1.0f ? 1.0f : p);
}

struct Tablet::Impl { int unused; };

Tablet::Tablet() {}
Tablet::~Tablet() {}
bool  Tablet::init(GLFWwindow*)  { return false; }
void  Tablet::poll(bool)        {}
float Tablet::pressure() const  { return g_web_pen_seen ? g_web_pressure : 1.0f; }
bool  Tablet::available() const { return g_web_pen_seen; }
void  Tablet::shutdown()        {}
unsigned long Tablet::sample_count() const { return g_web_pen_count; }
int Tablet::proximity() const { return -1; }
unsigned long Tablet::proximity_changes() const { return 0; }

#elif defined(__linux__) && !defined(CHISEL_NO_TABLET)

#include <X11/Xlib.h>
#include <X11/extensions/XInput2.h>
#include <dlfcn.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#if defined(CHISEL_WAYLAND_TABLET)
#include <GLFW/glfw3.h>
#if GLFW_VERSION_MAJOR > 3 || GLFW_VERSION_MINOR >= 4     // glfwGetPlatform
#define GLFW_EXPOSE_NATIVE_WAYLAND
#include <GLFW/glfw3native.h>
#include <wayland-cursor.h>
#include <linux/input-event-codes.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <cstdlib>
#include "tablet-unstable-v2-client-protocol.h"
#include "pointer-warp-v1-client-protocol.h"
#define CHISEL_WL_TABLET 1
#endif
#endif

// Independent pressure sources, any of which may be absent (the third, the native-
// Wayland tablet protocol, is described below; it also supplies position):
//
//  - XInput2 (X11, and XWayland): the stylus "Abs Pressure" valuator, as below.
//  - hidraw (any Linux session, native Wayland included): the tablet's own USB reports,
//    read directly. This exists for OpenTabletDriver users. OTD's relative ("mouse") mode
//    hands the desktop a plain virtual MOUSE, so no window system ever sees pressure —
//    but Linux lets several readers share a hidraw node, so we read the same reports
//    OTD is reading. It also covers native-Wayland GLFW, which has no tablet support.
//
// The hidraw source only switches on when a node is actually readable by the user. With
// the stock kernel wacom driver the nodes are root-only, so on a normal X11 or Wayland
// desktop it opens nothing and the XInput2 path behaves exactly as before. OTD's udev
// rules are what grant access, so in practice "readable" means "OTD owns this tablet".
//
// Report format = Wacom's "Intuos/Bamboo" protocol (OTD's IntuosReportParser, the
// kernel's wacom_bpt_pen), verified byte-for-byte on a One by Wacom CTL-672:
//   [0] 0x02 report id   [1] 0x80 valid | 0x20 in range | 0x01 tip
//   [2..5] x, y          [6..7] pressure, little-endian   [8] hover distance
// Out of range the tablet sends 02 80 00...; anything else (other report ids, other
// lengths, other vendors' formats) is ignored, so an unknown device is a silent no-op.
namespace {
const int kHidMaxFds      = 4;     // a Wacom exposes 2 hidraw interfaces; slack for two
const int kHidReportLen   = 10;    // id + 9 payload bytes, per the report descriptor
const int kHidDefaultMax  = 2047;  // One by Wacom / Intuos S-M; grows if exceeded
const double kHidRescanSec = 2.0;  // hotplug: look again this often while none is open

// The handful of libXi entry points we need, dlsym'd at runtime so the build
// links nothing from libxi-dev. Signatures match <X11/extensions/XInput2.h>.
typedef Status        (*PFN_XIQueryVersion)(Display*, int*, int*);
typedef XIDeviceInfo* (*PFN_XIQueryDevice)(Display*, int, int*);
typedef void          (*PFN_XIFreeDeviceInfo)(XIDeviceInfo*);
typedef int           (*PFN_XISelectEvents)(Display*, Window, XIEventMask*, int);

double now_sec() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}
}

// ---- Native Wayland: the compositor's tablet protocol ----
//
// GLFW binds no tablet protocol, and KWin 6.7 no longer converts pen input into pointer
// input for clients that don't (tablet emulation is gated behind the deprecated
// KWIN_WAYLAND_EMULATE_TABLET env var). So under a real pen device — OTD Artist mode, or
// the "Relative Pen Mode" plugin — a native-Wayland Chisel got no motion and no clicks at
// all. This source binds zwp_tablet_manager_v2 on GLFW's own wl_display and replays the
// pen into the window's GLFW callbacks, so the app and ImGui can't tell it from a mouse.
//
// Everything lives on a PRIVATE event queue. GLFW's glfwPollEvents still reads the socket
// (that distributes our events into our queue), and Tablet::poll — called right after
// it — dispatches them. So the listeners never run inside GLFW's own dispatch, and pen
// events land at the same point in the frame as mouse events.
//
// Compiled only against GLFW 3.4+ with wayland-client found at configure time. The Linux
// CI image ships GLFW 3.3 (X11 only), where the AppImage runs through XWayland — which
// already turns the pen into core pointer events itself.
#if defined(CHISEL_WL_TABLET)
namespace {
struct WlPen {
    GLFWwindow*            win     = nullptr;
    wl_surface*            surface = nullptr;   // the window's; pen events elsewhere are ignored
    wl_display*            dpy     = nullptr;   // GLFW's; not ours to close
    wl_event_queue*        queue   = nullptr;
    wl_registry*           reg     = nullptr;
    wl_compositor*         comp    = nullptr;
    wl_shm*                shm     = nullptr;
    wl_seat*               seat    = nullptr;
    zwp_tablet_manager_v2* mgr     = nullptr;
    zwp_tablet_seat_v2*    tseat   = nullptr;
    std::vector<zwp_tablet_tool_v2*> tools;
    std::vector<zwp_tablet_v2*>      tablets;

    // A tablet tool has its own cursor, separate from the pointer's, and it is blank
    // until the client sets one. Hidden while GLFW's cursor is (Chisel draws its ring),
    // the theme arrow over UI. Unlike the pointer there is no GLFW cursor to reuse.
    wl_cursor_theme* theme = nullptr;
    wl_surface*      arrow = nullptr;
    int arrow_hx = 0, arrow_hy = 0;
    int cursor_applied = -1;             // 1 arrow, 0 hidden, -1 unknown

    // The tool currently in proximity over our surface. Only one pen at a time.
    zwp_tablet_tool_v2* active = nullptr;
    uint32_t prox_serial = 0;
    double   x = 0.0, y = 0.0;
    bool     held_right = false, held_middle = false;

    // Tool events arrive as a batch closed by `frame`; they're collected here and
    // replayed in a fixed order (enter, move, press, release, leave) at the frame.
    bool     f_in = false, f_out = false, f_motion = false, f_down = false, f_up = false;
    zwp_tablet_tool_v2* f_tool = nullptr;
    struct Btn { int button; bool pressed; };
    Btn      f_btn[4];
    int      f_nbtn = 0;

    // Slider drags capture the POINTER (GLFW_CURSOR_DISABLED), which a pen isn't bound
    // by. The drag code measures deltas from GLFW's virtual position, so while it runs
    // the pen is replayed as that position plus the pen's travel since the drag began —
    // otherwise its first event would be a jump of the gap between the two.
    bool     drag = false;
    double   drag_vx = 0, drag_vy = 0;       // GLFW's virtual position at drag start
    double   drag_lx = 0, drag_ly = 0;       // last pen position folded into the sum
    double   drag_sx = 0, drag_sy = 0;       // pen travel since drag start, all sources
    double   ex = 0, ey = 0;                 // last position handed to the app

    // Pen cursor lock, from the OTD "Relative Pen Mode" plugin — the pen's answer to the
    // mouse's pointer lock, which the tablet protocol lacks: while held, the plugin
    // freezes the pen's cursor and sends its motion here instead, so a slider drag
    // neither moves the cursor nor stops at the screen edge. Contract in
    // ~/Projects/CHISEL/otd-relative-pen-plugin.md ("Contract for apps"). No plugin =
    // no socket = the drag works as before, the cursor just travels.
    enum class Lock { NONE, REQUESTED, HELD, RELEASING };
    int      lock_fd = -1;
    Lock     lock    = Lock::NONE;

    bool          seen     = false;      // a pen has been over our window
    float         pressure = 0.0f;
    unsigned long samples  = 0;

    // Relative pen, Chisel's own (the native twin of web_bridge.cpp's feed): the driver
    // stays in absolute mode, so the tip's position arrives here, and each motion steps
    // Chisel's cursor by the tip's travel x gain instead. Lifts need no clock: the
    // compositor says when the tool leaves and re-enters proximity, and the first motion
    // after that only anchors. Set every frame by tablet_set_relative (main loop).
    float  rel_gain   = 0.0f;            // 0 = off
    bool   rel_mouse  = false;           // the mouse drove the cursor last (arbiter)
    double rel_ax = 0, rel_ay = 0;       // the app's cursor as of last frame
    // Motions left that only anchor. A returning pen's FIRST motion still carries the spot
    // where it left (the proximity-in frame; Chrome on this desktop shows the same stale
    // sample), so after proximity-in two motions anchor: one report (~7 ms) of hover lost.
    int    rel_fresh  = 1;
    // Reports left, after the anchoring, in which a big step still only anchors. The
    // stock kernel driver's pen keeps travelling for a few reports after a return or a
    // landing (runs of equal 60-160 px steps, every one straight after an anchor, none
    // mid-hover; the hand is still crossing, or the position is still catching up), and
    // that travel belongs to the lift, not to the cursor. Counted in reports, not by the
    // clock. Ends with the report that brings the tip down. Only while lift height is
    // switched on: a driver that handles lifts itself returns clean, and there the guard
    // would only cost a fast flick its first reports.
    int    rel_settle = 0;
    int    drag_fresh = 0, drag_settle = 0;   // the same two, owed inside a slider drag
    bool   rel_seen   = false;           // a relative step has happened (else: start at tip)
    double rel_px = 0, rel_py = 0;       // last tip position folded in
    double rel_vx = 0, rel_vy = 0;       // Chisel's cursor

    // Lift height: the hover height above which Chisel treats the pen as gone, like
    // the driver setting stock KDE lacks. Height is the protocol's distance, 0 (touching)
    // to 1 (edge of hover range), sent only by tools with the distance capability. Above
    // it the pen's motion is ignored (the cursor holds; a relative pen re-anchors on the
    // way back down). 1 = off. A small band below the line stops flicker at it.
    bool   has_distance = false;
    float  distance     = 0.0f;
    float  lift         = 1.0f;          // set by tablet_set_relative
    bool   lifted       = false;
    bool   tip          = false;         // tip down: never lifted mid-stroke
    float  hover_max    = 0.0f;          // TEMPORARY calibration log: highest this hover
};
WlPen* g_wl = nullptr;                   // for tablet_set_relative / _supported

// GLFW has no getter for a callback. Setting one returns the previous, so swap and
// restore. Whatever is installed is called: ImGui chains in front of the app's own, so
// both get the pen.
// With the session recorder built in, it hands them over instead (and keeps a copy).
void wl_emit_pos(GLFWwindow* w, double x, double y) {
#if defined(CHISEL_RECORDER)
    recorder::emit_cursor_pos(w, x, y); return;
#endif
    GLFWcursorposfun cb = glfwSetCursorPosCallback(w, nullptr);
    glfwSetCursorPosCallback(w, cb);
    if (cb) cb(w, x, y);
}
void wl_emit_enter(GLFWwindow* w, int entered) {
#if defined(CHISEL_RECORDER)
    recorder::emit_cursor_enter(w, entered); return;
#endif
    GLFWcursorenterfun cb = glfwSetCursorEnterCallback(w, nullptr);
    glfwSetCursorEnterCallback(w, cb);
    if (cb) cb(w, entered);
}
void wl_emit_button(GLFWwindow* w, int button, int action) {
    // The pen carries no modifier state; the keyboard's is what a mouse click would get.
    int mods = 0;
    auto down = [w](int k) { return recorder::real_key(w, k) == GLFW_PRESS; };
    if (down(GLFW_KEY_LEFT_SHIFT)   || down(GLFW_KEY_RIGHT_SHIFT))   mods |= GLFW_MOD_SHIFT;
    if (down(GLFW_KEY_LEFT_CONTROL) || down(GLFW_KEY_RIGHT_CONTROL)) mods |= GLFW_MOD_CONTROL;
    if (down(GLFW_KEY_LEFT_ALT)     || down(GLFW_KEY_RIGHT_ALT))     mods |= GLFW_MOD_ALT;
    if (down(GLFW_KEY_LEFT_SUPER)   || down(GLFW_KEY_RIGHT_SUPER))   mods |= GLFW_MOD_SUPER;
#if defined(CHISEL_RECORDER)
    recorder::emit_mouse_button(w, button, action, mods); return;
#endif
    GLFWmousebuttonfun cb = glfwSetMouseButtonCallback(w, nullptr);
    glfwSetMouseButtonCallback(w, cb);
    if (cb) cb(w, button, action, mods);
}

// ---- pen cursor lock (plugin socket) ----
void lock_close(WlPen* p) {
    if (p->lock_fd >= 0) close(p->lock_fd);
    p->lock_fd = -1;
    p->lock = WlPen::Lock::NONE;
}

bool lock_send(WlPen* p, const char* msg) {
    if (p->lock_fd < 0) return false;
    // MSG_NOSIGNAL: a daemon that restarted must not SIGPIPE the app.
    if (send(p->lock_fd, msg, std::strlen(msg), MSG_NOSIGNAL) < 0) { lock_close(p); return false; }
    return true;
}

// Connected lazily at the first pen drag and kept open, as the contract asks. A failed
// connect (plugin not loaded) is retried at the next drag — one syscall per drag.
bool lock_connect(WlPen* p) {
    if (p->lock_fd >= 0) return true;
    const char* dir = getenv("XDG_RUNTIME_DIR");
    if (!dir) return false;
    sockaddr_un addr = {};
    addr.sun_family = AF_UNIX;
    if (std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/otd-relative-pen.sock", dir)
        >= (int)sizeof(addr.sun_path)) return false;
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return false;
    if (connect(fd, (sockaddr*)&addr, sizeof(addr)) != 0) { close(fd); return false; }
    p->lock_fd = fd;
    return true;
}

void drag_emit(WlPen* p) {
    wl_emit_pos(p->win, p->drag_vx + p->drag_sx, p->drag_vy + p->drag_sy);
}

// Drain the socket. Called every frame from Tablet::poll; replies arrive a few ms after
// a request, so a drag waits a frame or two for `locked` and moves by Wayland motion
// in between, which the contract allows.
void lock_poll(WlPen* p) {
    char buf[128];
    while (p->lock_fd >= 0) {
        ssize_t n = recv(p->lock_fd, buf, sizeof(buf) - 1, MSG_DONTWAIT);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
            // Daemon gone. Closing is also how a lock is released, so nothing is stuck.
            lock_close(p);
            return;
        }
        if (n < 0) return;
        buf[n] = 0;
        while (n > 0 && (buf[n - 1] == ' ' || buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;

        if (!std::strncmp(buf, "motion ", 7)) {
            // Only the held lock's motion counts: after `unlock` the contract says to
            // ignore motion until `unlocked`, and it can't belong to a drag that's over.
            if (p->lock != WlPen::Lock::HELD || !p->drag) continue;
            char* end = nullptr;
            double dx = std::strtod(buf + 7, &end);     // C locale: Chisel never sets one
            double dy = std::strtod(end, nullptr);
            p->drag_sx += dx;
            p->drag_sy += dy;
            drag_emit(p);
        } else if (!std::strcmp(buf, "locked")) {
            if (p->lock == WlPen::Lock::REQUESTED) p->lock = WlPen::Lock::HELD;
            std::printf("[tablet] pen cursor lock: locked\n");
            std::fflush(stdout);
        } else if (!std::strncmp(buf, "denied", 6) || !std::strncmp(buf, "unlocked", 8)) {
            // Denied, or ended by the plugin (pen lifted, timeout, turned off): the drag, if
            // still running, carries on from Wayland motion. The cursor thaws where it froze,
            // which is where drag_lx/ly were last left, so no jump.
            p->lock = WlPen::Lock::NONE;
            std::printf("[tablet] pen cursor lock: %s\n", buf);
            std::fflush(stdout);
        }
        // `hello 1` and anything unknown: nothing to do.
    }
}

// Settling after a return or a landing (see WlPen::rel_settle).
constexpr int    kRelSettleReports = 8;      // ~60 ms at the pen's ~130 reports a second
constexpr double kRelSettleStep    = 40.0;   // px in one report: faster than a hover aims

// A slider drag began (GLFW's cursor went DISABLED) with the pen over the window. Mouse
// drags never get here: the pen has to be in proximity, and nobody holds both.
void wl_begin_drag(WlPen* p) {
    p->drag = true;
    recorder::real_cursor_pos(p->win, &p->drag_vx, &p->drag_vy);   // live, not a recorded read
    // Anchor on the last position the app saw, not this event's: that's where the drag
    // began, and this event's own motion then counts instead of being eaten.
    p->drag_lx = p->ex;
    p->drag_ly = p->ey;
    p->drag_sx = p->drag_sy = 0.0;
    // A relative pen that is still owed its anchoring (it has just returned or landed)
    // owes it here too: that travel went into the slider instead, and a size tripled
    // between two strokes (35.7 -> 107.8, straight after a return). Same rule as
    // wl_rel_step: the owed motions only anchor, then big steps for a few reports.
    p->drag_fresh  = p->rel_gain > 0.0f ? p->rel_fresh : 0;
    p->drag_settle = p->rel_gain > 0.0f && p->lift < 1.0f
                   ? (p->drag_fresh > 0 ? kRelSettleReports : p->rel_settle) : 0;
    if (p->lock == WlPen::Lock::NONE && lock_connect(p) && lock_send(p, "lock"))
        p->lock = WlPen::Lock::REQUESTED;
}

void wl_end_drag(WlPen* p) {
    p->drag = false;
    if (p->lock == WlPen::Lock::REQUESTED || p->lock == WlPen::Lock::HELD) {
        if (lock_send(p, "unlock")) p->lock = WlPen::Lock::RELEASING;
    }
}

// One relative step: fold the tip's travel since the last motion into Chisel's cursor.
// After a lift (or a slider drag, or the mouse) the first motion only anchors, and the
// cursor carries on from where it is: the mouse's spot if the mouse drove last, else
// where the pen left it. The very first pen motion starts under the tip.
void wl_rel_step(WlPen* p) {
    if (p->rel_fresh > 0) {
        p->rel_fresh--;
        p->rel_px = p->x;
        p->rel_py = p->y;
        if (!p->rel_seen)      { p->rel_vx = p->x;      p->rel_vy = p->y;      p->rel_seen = true; }
        else if (p->rel_mouse) { p->rel_vx = p->rel_ax; p->rel_vy = p->rel_ay; }
        std::printf("[relpen] re-anchor: tip %.0f,%.0f cursor stays %.0f,%.0f%s\n",
                    p->x, p->y, p->rel_vx, p->rel_vy, p->rel_mouse ? " (from mouse)" : "");
        std::fflush(stdout);
        p->rel_settle = p->lift < 1.0f ? kRelSettleReports : 0;   // only with lift height on
        return;
    }
    if (p->rel_settle > 0) {
        p->rel_settle--;
        // The touch itself can carry the last of that travel (a quick tap straight out of
        // a lift: the dab landed 100-250 px off the cursor), so the report that brings
        // the tip down is still judged. After it the stroke owns every step.
        const bool judge = !p->tip || p->f_down;
        if (p->tip) p->rel_settle = 0;
        if (judge && (std::fabs(p->x - p->rel_px) > kRelSettleStep || std::fabs(p->y - p->rel_py) > kRelSettleStep)) {
            // TEMPORARY log.
            std::printf("[relpen] settling: step %.0f,%.0f dropped (tip %.0f,%.0f)\n",
                        p->x - p->rel_px, p->y - p->rel_py, p->x, p->y);
            std::fflush(stdout);
            p->rel_px = p->x;
            p->rel_py = p->y;
            return;
        }
    }
    int w = 0, h = 0;
    glfwGetWindowSize(p->win, &w, &h);   // surface-local units, same as p->x/y
    // TEMPORARY: a big step with no lift seen is the jump this anchoring exists to stop.
    if (std::fabs(p->x - p->rel_px) > 60.0 || std::fabs(p->y - p->rel_py) > 60.0) {
        std::printf("[relpen] hop %.0f,%.0f with no lift seen (tip %.0f,%.0f)\n",
                    p->x - p->rel_px, p->y - p->rel_py, p->x, p->y);
        std::fflush(stdout);
    }
    p->rel_vx = std::clamp(p->rel_vx + (p->x - p->rel_px) * p->rel_gain, 0.0, (double)std::max(w - 1, 0));
    p->rel_vy = std::clamp(p->rel_vy + (p->y - p->rel_py) * p->rel_gain, 0.0, (double)std::max(h - 1, 0));
    p->rel_px = p->x;
    p->rel_py = p->y;
}

// Above the lift height the pen counts as gone. Returns true while it is.
bool wl_lifted(WlPen* p) {
    if (!p->has_distance || p->lift >= 1.0f || p->tip) {
        if (p->lifted && p->rel_fresh < 1) p->rel_fresh = 1;   // touched down from "lifted"
        p->lifted = false;
        return false;
    }
    const float band = 0.03f;            // land this far below the line: no flicker on it
    if (!p->lifted && p->distance > p->lift) {
        p->lifted = true;
        std::printf("[lift] lifted at height %.2f (line %.2f)\n", p->distance, p->lift);
        std::fflush(stdout);
    } else if (p->lifted && p->distance < p->lift - band) {
        p->lifted = false;
        if (p->rel_fresh < 1) p->rel_fresh = 1;   // a relative pen re-anchors here
        std::printf("[lift] landed at height %.2f (highest %.2f)\n", p->distance, p->hover_max);
        std::fflush(stdout);
    }
    return p->lifted;
}

void wl_move(WlPen* p) {
    const bool rel = p->rel_gain > 0.0f;
    if (glfwGetInputMode(p->win, GLFW_CURSOR) == GLFW_CURSOR_DISABLED) {
        if (!p->drag) wl_begin_drag(p);
        // Wayland motion still counts until the lock lands (and after it lapses); while
        // it's held the cursor is frozen, so this adds nothing. A relative pen drags at
        // its own speed, and its cursor holds on the grab point: the pen re-anchors after
        // the drag and carries on from there.
        const double g = rel ? p->rel_gain : 1.0;
        bool anchor_only = false;
        // The pen left range and came back mid-drag (lifted to reach further): proximity
        // set rel_fresh to 2, but the drag only read what was owed when it began, so the
        // hop to the new spot went into the slider. Owe the anchoring to the drag here.
        // (Each drag motion below leaves rel_fresh at 1, so 2 means a lift since.)
        if (p->rel_fresh > 1) { p->drag_fresh = p->rel_fresh; p->rel_fresh = 1; }
        if (p->drag_fresh > 0) { p->drag_fresh--; anchor_only = true; }
        else if (p->drag_settle > 0) {
            p->drag_settle--;
            anchor_only = std::fabs(p->x - p->drag_lx) > kRelSettleStep || std::fabs(p->y - p->drag_ly) > kRelSettleStep;
        }
        if (anchor_only) {
            // TEMPORARY log.
            std::printf("[relpen] slider drag: step %.0f,%.0f dropped (pen just back)\n",
                        p->x - p->drag_lx, p->y - p->drag_ly);
            std::fflush(stdout);
        } else {
            p->drag_sx += (p->x - p->drag_lx) * g;
            p->drag_sy += (p->y - p->drag_ly) * g;
        }
        p->drag_lx = p->x;
        p->drag_ly = p->y;
        if (rel) p->rel_fresh = 1;
        drag_emit(p);
        return;
    }
    if (p->drag) wl_end_drag(p);
    p->ex = p->x;
    p->ey = p->y;
    if (rel) {
        wl_rel_step(p);
        wl_emit_pos(p->win, p->rel_vx, p->rel_vy);
        return;
    }
    wl_emit_pos(p->win, p->x, p->y);
}

// KWin never resets a tablet tool's cursor when the pen crosses onto a server-side
// decoration (title bar, invisible resize borders) — it does for the mouse — so our
// "hidden" would stay in force out there and the pen goes invisible. A set_cursor sent
// after the crossing is ignored, so the arrow has to be up before it: near any edge,
// show it even over the canvas. The margin covers one event's travel of a fast
// relative-pen flick. Not during a slider drag (the plugin's lock freezes the cursor
// anyway), and not fullscreen, where there's no decoration to cross onto.
constexpr double kPenEdgeMargin = 40.0;

void wl_apply_cursor(WlPen* p) {
    if (!p->active) return;
    int mode = glfwGetInputMode(p->win, GLFW_CURSOR);
    bool near_edge = false;
    if (mode != GLFW_CURSOR_DISABLED && !glfwGetWindowMonitor(p->win)) {
        int w = 0, h = 0;
        glfwGetWindowSize(p->win, &w, &h);     // surface-local units, same as p->x/y
        near_edge = p->x < kPenEdgeMargin || p->y < kPenEdgeMargin ||
                    p->x > w - kPenEdgeMargin || p->y > h - kPenEdgeMargin;
    }
    // A relative pen's tip is not where Chisel's cursor is, so its arrow stays hidden
    // (ImGui draws one at the cursor over UI) — except near the edge, for the reason above.
    const bool rel = p->rel_gain > 0.0f;
    int want = ((mode == GLFW_CURSOR_NORMAL && !rel) || near_edge) && p->arrow ? 1 : 0;
    if (want == p->cursor_applied) return;
    p->cursor_applied = want;
    zwp_tablet_tool_v2_set_cursor(p->active, p->prox_serial, want ? p->arrow : nullptr,
                                  p->arrow_hx, p->arrow_hy);
    wl_display_flush(p->dpy);
}

// ---- tool ----
void tool_type(void*, zwp_tablet_tool_v2*, uint32_t) {}
void tool_hw_serial(void*, zwp_tablet_tool_v2*, uint32_t, uint32_t) {}
void tool_hw_id(void*, zwp_tablet_tool_v2*, uint32_t, uint32_t) {}
void tool_capability(void* d, zwp_tablet_tool_v2*, uint32_t cap) {
    if (cap == ZWP_TABLET_TOOL_V2_CAPABILITY_DISTANCE) ((WlPen*)d)->has_distance = true;
}
void tool_done(void*, zwp_tablet_tool_v2*) {}
void tool_removed(void* d, zwp_tablet_tool_v2* t) {
    WlPen* p = (WlPen*)d;
    if (p->active == t) p->active = nullptr;
    if (p->f_tool == t) p->f_tool = nullptr;
    for (size_t i = 0; i < p->tools.size(); i++)
        if (p->tools[i] == t) { p->tools.erase(p->tools.begin() + i); break; }
    zwp_tablet_tool_v2_destroy(t);
}
void tool_prox_in(void* d, zwp_tablet_tool_v2* t, uint32_t serial, zwp_tablet_v2*, wl_surface* s) {
    WlPen* p = (WlPen*)d;
    if (s != p->surface) return;         // a popup or someone else's surface
    p->f_in = true;
    p->f_tool = t;
    p->prox_serial = serial;
    p->rel_fresh = 2;                    // relative pen: a lift ends here (see rel_fresh)
    p->hover_max = p->distance;
    if (p->rel_gain > 0.0f) { std::printf("[relpen] proximity in\n"); std::fflush(stdout); }
}
void tool_prox_out(void* d, zwp_tablet_tool_v2* t) {
    WlPen* p = (WlPen*)d;
    p->f_out = true;
    p->f_tool = t;
    p->rel_fresh = 2;
    if (p->rel_gain > 0.0f || p->lift < 1.0f) {
        std::printf("[relpen] proximity out at tip %.0f,%.0f (height %.2f, highest this hover %.2f)\n",
                    p->x, p->y, p->distance, p->hover_max);
        std::fflush(stdout);
    }
    p->lifted = false;
}
void tool_down(void* d, zwp_tablet_tool_v2*, uint32_t) { ((WlPen*)d)->f_down = true; }
void tool_up(void* d, zwp_tablet_tool_v2*)             { ((WlPen*)d)->f_up = true; }
void tool_motion(void* d, zwp_tablet_tool_v2*, wl_fixed_t x, wl_fixed_t y) {
    WlPen* p = (WlPen*)d;
    p->x = wl_fixed_to_double(x);
    p->y = wl_fixed_to_double(y);
    p->f_motion = true;
}
void tool_pressure(void* d, zwp_tablet_tool_v2*, uint32_t v) {
    ((WlPen*)d)->pressure = (float)v / 65535.0f;   // protocol range is 0..65535
}
void tool_distance(void* d, zwp_tablet_tool_v2*, uint32_t v) {
    WlPen* p = (WlPen*)d;
    p->distance = (float)v / 65535.0f;   // protocol range is 0..65535
    if (p->distance > p->hover_max) p->hover_max = p->distance;
}
void tool_tilt(void*, zwp_tablet_tool_v2*, wl_fixed_t, wl_fixed_t) {}
void tool_rotation(void*, zwp_tablet_tool_v2*, wl_fixed_t) {}
void tool_slider(void*, zwp_tablet_tool_v2*, int32_t) {}
void tool_wheel(void*, zwp_tablet_tool_v2*, wl_fixed_t, int32_t) {}
void tool_button(void* d, zwp_tablet_tool_v2*, uint32_t, uint32_t button, uint32_t state) {
    WlPen* p = (WlPen*)d;
    // Same mapping as OTD's Artist mode and the Relative Pen plugin: barrel button 1
    // (BTN_STYLUS2) is a right click, button 2 (BTN_STYLUS) a middle click.
    int b = button == BTN_STYLUS2 ? GLFW_MOUSE_BUTTON_RIGHT
          : button == BTN_STYLUS  ? GLFW_MOUSE_BUTTON_MIDDLE : -1;
    if (b < 0 || p->f_nbtn >= 4) return;
    p->f_btn[p->f_nbtn++] = { b, state == ZWP_TABLET_TOOL_V2_BUTTON_STATE_PRESSED };
}
void tool_frame(void* d, zwp_tablet_tool_v2* t, uint32_t) {
    WlPen* p = (WlPen*)d;
    if (p->f_in) {
        p->active = t;
        p->seen = true;
        p->cursor_applied = -1;
        wl_emit_enter(p->win, 1);
        wl_apply_cursor(p);
    }
    if (p->active == t) {
        // Re-check the cursor on every motion, not just per app frame: a fast exit would
        // otherwise cross the edge before the arrow is up (see wl_apply_cursor).
        if (p->f_down) p->tip = true;
        // A lifted pen moves nothing and counts as no pen activity, so the mouse can take
        // over as it would after the pen left range. Slider drags are never cut short.
        const bool lift_gate = glfwGetInputMode(p->win, GLFW_CURSOR) != GLFW_CURSOR_DISABLED
                            && wl_lifted(p);
        // Still counted as pen activity: it keeps the frame (and the height readout) live.
        if (p->f_motion) { if (!lift_gate) { wl_move(p); wl_apply_cursor(p); } p->samples++; }
        if (p->f_down) wl_emit_button(p->win, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS);
        for (int i = 0; i < p->f_nbtn; i++) {
            const WlPen::Btn& bt = p->f_btn[i];
            bool& held = bt.button == GLFW_MOUSE_BUTTON_RIGHT ? p->held_right : p->held_middle;
            if (held == bt.pressed) continue;
            held = bt.pressed;
            wl_emit_button(p->win, bt.button, bt.pressed ? GLFW_PRESS : GLFW_RELEASE);
        }
        if (p->f_up) { p->tip = false; wl_emit_button(p->win, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE); }
        if (p->f_out) {
            // Leaving proximity with a button held (pen whisked off mid-drag) never sends
            // the matching up, so release whatever is still down.
            if (p->held_right)  { p->held_right = false;  wl_emit_button(p->win, GLFW_MOUSE_BUTTON_RIGHT,  GLFW_RELEASE); }
            if (p->held_middle) { p->held_middle = false; wl_emit_button(p->win, GLFW_MOUSE_BUTTON_MIDDLE, GLFW_RELEASE); }
            wl_emit_enter(p->win, 0);
            p->active = nullptr;
            p->drag = false;
        }
    }
    p->f_in = p->f_out = p->f_motion = p->f_down = p->f_up = false;
    p->f_tool = nullptr;
    p->f_nbtn = 0;
}
const zwp_tablet_tool_v2_listener kToolListener = {
    tool_type, tool_hw_serial, tool_hw_id, tool_capability, tool_done, tool_removed,
    tool_prox_in, tool_prox_out, tool_down, tool_up, tool_motion, tool_pressure,
    tool_distance, tool_tilt, tool_rotation, tool_slider, tool_wheel, tool_button, tool_frame,
};

// ---- tablet (only tracked so it can be destroyed when unplugged) ----
void tab_name(void*, zwp_tablet_v2*, const char*) {}
void tab_id(void*, zwp_tablet_v2*, uint32_t, uint32_t) {}
void tab_path(void*, zwp_tablet_v2*, const char*) {}
void tab_done(void*, zwp_tablet_v2*) {}
void tab_removed(void* d, zwp_tablet_v2* t) {
    WlPen* p = (WlPen*)d;
    for (size_t i = 0; i < p->tablets.size(); i++)
        if (p->tablets[i] == t) { p->tablets.erase(p->tablets.begin() + i); break; }
    zwp_tablet_v2_destroy(t);
}
const zwp_tablet_v2_listener kTabletListener = {
    tab_name, tab_id, tab_path, tab_done, tab_removed,
};

// ---- seat ----
void seat_tablet_added(void* d, zwp_tablet_seat_v2*, zwp_tablet_v2* t) {
    WlPen* p = (WlPen*)d;
    p->tablets.push_back(t);
    zwp_tablet_v2_add_listener(t, &kTabletListener, p);
}
void seat_tool_added(void* d, zwp_tablet_seat_v2*, zwp_tablet_tool_v2* t) {
    WlPen* p = (WlPen*)d;
    p->tools.push_back(t);
    zwp_tablet_tool_v2_add_listener(t, &kToolListener, p);
}
void seat_pad_added(void*, zwp_tablet_seat_v2*, zwp_tablet_pad_v2* pad) {
    zwp_tablet_pad_v2_destroy(pad);      // express keys / rings: not used
}
const zwp_tablet_seat_v2_listener kSeatListener = {
    seat_tablet_added, seat_tool_added, seat_pad_added,
};

// ---- registry ----
void reg_global(void* d, wl_registry* r, uint32_t name, const char* iface, uint32_t ver) {
    WlPen* p = (WlPen*)d;
    if (!std::strcmp(iface, zwp_tablet_manager_v2_interface.name))
        p->mgr = (zwp_tablet_manager_v2*)wl_registry_bind(r, name, &zwp_tablet_manager_v2_interface, 1);
    else if (!std::strcmp(iface, wl_seat_interface.name) && !p->seat)
        p->seat = (wl_seat*)wl_registry_bind(r, name, &wl_seat_interface, 1);
    else if (!std::strcmp(iface, wl_compositor_interface.name))
        p->comp = (wl_compositor*)wl_registry_bind(r, name, &wl_compositor_interface, 1);
    else if (!std::strcmp(iface, wl_shm_interface.name))
        p->shm = (wl_shm*)wl_registry_bind(r, name, &wl_shm_interface, 1);
    (void)ver;
}
void reg_global_remove(void*, wl_registry*, uint32_t) {}
const wl_registry_listener kRegListener = { reg_global, reg_global_remove };

void wl_destroy(WlPen* p) {
    if (g_wl == p) g_wl = nullptr;
    lock_close(p);                       // closing releases a held lock at once
    for (zwp_tablet_tool_v2* t : p->tools)   zwp_tablet_tool_v2_destroy(t);
    for (zwp_tablet_v2* t : p->tablets)      zwp_tablet_v2_destroy(t);
    if (p->tseat) zwp_tablet_seat_v2_destroy(p->tseat);
    if (p->mgr)   zwp_tablet_manager_v2_destroy(p->mgr);
    if (p->arrow) wl_surface_destroy(p->arrow);
    if (p->theme) wl_cursor_theme_destroy(p->theme);
    if (p->seat)  wl_seat_destroy(p->seat);
    if (p->shm)   wl_shm_destroy(p->shm);
    if (p->comp)  wl_compositor_destroy(p->comp);
    if (p->reg)   wl_registry_destroy(p->reg);
    if (p->queue) wl_event_queue_destroy(p->queue);
    if (p->dpy)   wl_display_flush(p->dpy);
    delete p;
}

WlPen* wl_create(GLFWwindow* win) {
    if (!win || glfwGetPlatform() != GLFW_PLATFORM_WAYLAND) return nullptr;
    WlPen* p = new WlPen();
    p->win     = win;
    p->dpy     = glfwGetWaylandDisplay();
    p->surface = glfwGetWaylandWindow(win);
    if (!p->dpy || !p->surface) { delete p; return nullptr; }

    p->queue = wl_display_create_queue(p->dpy);
    // Proxies inherit their factory's queue, so a wrapper registry puts every object
    // bound through it (and everything those create) on our queue.
    wl_display* wrapped = (wl_display*)wl_proxy_create_wrapper(p->dpy);
    wl_proxy_set_queue((wl_proxy*)wrapped, p->queue);
    p->reg = wl_display_get_registry(wrapped);
    wl_proxy_wrapper_destroy(wrapped);
    wl_registry_add_listener(p->reg, &kRegListener, p);
    wl_display_roundtrip_queue(p->dpy, p->queue);

    if (!p->mgr || !p->seat) {
        std::printf("[tablet] Wayland: compositor has no tablet protocol — pen via pointer only\n");
        std::fflush(stdout);
        wl_destroy(p);
        return nullptr;
    }
    p->tseat = zwp_tablet_manager_v2_get_tablet_seat(p->mgr, p->seat);
    zwp_tablet_seat_v2_add_listener(p->tseat, &kSeatListener, p);

    if (p->comp && p->shm) {
        const char* size_env = getenv("XCURSOR_SIZE");
        int size = size_env ? atoi(size_env) : 0;
        if (size <= 0) size = 24;
        p->theme = wl_cursor_theme_load(getenv("XCURSOR_THEME"), size, p->shm);
        wl_cursor* c = p->theme ? wl_cursor_theme_get_cursor(p->theme, "default") : nullptr;
        if (!c && p->theme) c = wl_cursor_theme_get_cursor(p->theme, "left_ptr");
        wl_buffer* buf = (c && c->image_count > 0) ? wl_cursor_image_get_buffer(c->images[0]) : nullptr;
        if (buf) {
            p->arrow    = wl_compositor_create_surface(p->comp);
            p->arrow_hx = (int)c->images[0]->hotspot_x;
            p->arrow_hy = (int)c->images[0]->hotspot_y;
            wl_surface_attach(p->arrow, buf, 0, 0);
            wl_surface_damage(p->arrow, 0, 0, (int)c->images[0]->width, (int)c->images[0]->height);
            wl_surface_commit(p->arrow);
        }
    }
    // Second roundtrip: the tablet seat announces the tablets and tools already present.
    wl_display_roundtrip_queue(p->dpy, p->queue);
    std::printf("[tablet] Wayland tablet protocol bound (%zu tablet(s), %zu tool(s))\n",
                p->tablets.size(), p->tools.size());
    std::fflush(stdout);
    g_wl = p;
    return p;
}
}  // namespace

bool tablet_relative_supported() { return g_wl != nullptr; }
// Wherever the tablet protocol is bound, not only once a pen has shown a height: the
// compositor announces a pen only after it has been near the tablet, and the setting has
// to be there for the mouse before that. A pen that reports no height (some drivers pass
// none) leaves it without effect; the user keeps the switch off there.
bool tablet_lift_supported() { return g_wl != nullptr; }
float tablet_pen_height() {
    return (float)recorder::value("ph", g_wl && g_wl->active && g_wl->has_distance ? g_wl->distance : -1.0f);
}
bool tablet_pen_cursor_locked() {
    return recorder::value("pl", g_wl && (g_wl->lock == WlPen::Lock::REQUESTED || g_wl->lock == WlPen::Lock::HELD)) != 0.0;
}
void tablet_set_relative(float gain, float lift, bool mouse_drove, double cx, double cy) {
    if (!g_wl) return;
    g_wl->lift = lift;
    if (gain > 0.0f && g_wl->rel_gain <= 0.0f) g_wl->rel_fresh = 1;      // switched on
    g_wl->rel_gain  = gain;
    g_wl->rel_mouse = mouse_drove;
    g_wl->rel_ax = cx;
    g_wl->rel_ay = cy;
}

// ---- Native Wayland: pointer warp, for edge-wrapped drags ----
//
// Wayland doesn't let a client move the pointer (GLFW 3.5's glfwSetCursorPos is a stub
// there), except through wp_pointer_warp_v1: a client may move it within its own surface
// while that surface has pointer focus — which a held drag keeps even once the pointer is
// past the window edge. So an edge wrap is the same jump X11 makes, nothing captured.
// It replaced a lock (pointer-constraints + relative-pointer) whose hand-back on release
// lost part of every return trip: quick side-by-side strokes crept down the screen.
//
// The request needs the serial of a wl_pointer.enter, so Chisel keeps its own wl_pointer
// beside GLFW's, on a private queue: glfwPollEvents reads the socket and
// wl_pointer_warp_dispatch runs our listener. Set up at startup, so the pointer's first
// enter is heard. A compositor without the protocol gets no wrap at all.
namespace {
struct WlWarp {
    GLFWwindow*         win     = nullptr;
    wl_display*         dpy     = nullptr;
    wl_surface*         surface = nullptr;
    wl_event_queue*     queue   = nullptr;
    wl_registry*        reg     = nullptr;
    wl_seat*            seat    = nullptr;
    wl_pointer*         pointer = nullptr;   // our own, beside GLFW's
    wp_pointer_warp_v1* warp    = nullptr;
    uint32_t enter_serial = 0;
    bool     entered      = false;           // an enter has been heard (serial valid)
};
WlWarp* g_wl_warp = nullptr;

void wlw_global(void* d, wl_registry* r, uint32_t name, const char* iface, uint32_t) {
    WlWarp* w = (WlWarp*)d;
    if (!std::strcmp(iface, wp_pointer_warp_v1_interface.name))
        w->warp = (wp_pointer_warp_v1*)wl_registry_bind(r, name, &wp_pointer_warp_v1_interface, 1);
    else if (!std::strcmp(iface, wl_seat_interface.name) && !w->seat)
        w->seat = (wl_seat*)wl_registry_bind(r, name, &wl_seat_interface, 1);
}
void wlw_global_remove(void*, wl_registry*, uint32_t) {}
const wl_registry_listener kWlwRegListener = { wlw_global, wlw_global_remove };

void wlwp_enter(void* d, wl_pointer*, uint32_t serial, wl_surface*, wl_fixed_t, wl_fixed_t) {
    WlWarp* w = (WlWarp*)d;
    w->enter_serial = serial;
    w->entered = true;
}
void wlwp_leave(void*, wl_pointer*, uint32_t, wl_surface*) {}
void wlwp_motion(void*, wl_pointer*, uint32_t, wl_fixed_t, wl_fixed_t) {}
void wlwp_button(void*, wl_pointer*, uint32_t, uint32_t, uint32_t, uint32_t) {}
void wlwp_axis(void*, wl_pointer*, uint32_t, uint32_t, wl_fixed_t) {}
// The seat is bound at version 1, so only these events can arrive.
const wl_pointer_listener kWlwPtrListener = { wlwp_enter, wlwp_leave, wlwp_motion,
                                              wlwp_button, wlwp_axis };
}  // namespace

void wl_pointer_warp_init(GLFWwindow* win) {
    if (g_wl_warp || !win || glfwGetPlatform() != GLFW_PLATFORM_WAYLAND) return;
    WlWarp* w = new WlWarp();
    w->win     = win;
    w->dpy     = glfwGetWaylandDisplay();
    w->surface = glfwGetWaylandWindow(win);
    if (!w->dpy || !w->surface) { delete w; return; }
    w->queue = wl_display_create_queue(w->dpy);
    wl_display* wrapped = (wl_display*)wl_proxy_create_wrapper(w->dpy);
    wl_proxy_set_queue((wl_proxy*)wrapped, w->queue);
    w->reg = wl_display_get_registry(wrapped);
    wl_proxy_wrapper_destroy(wrapped);
    wl_registry_add_listener(w->reg, &kWlwRegListener, w);
    wl_display_roundtrip_queue(w->dpy, w->queue);
    if (!w->warp || !w->seat) {
        std::printf("[wrap] Wayland: compositor has no pointer-warp, drags stop at the window edge\n");
        std::fflush(stdout);
        if (w->warp) wp_pointer_warp_v1_destroy(w->warp);
        if (w->seat) wl_seat_destroy(w->seat);
        wl_registry_destroy(w->reg);
        wl_event_queue_destroy(w->queue);
        delete w;
        return;
    }
    w->pointer = wl_seat_get_pointer(w->seat);   // only its enter serial is used
    wl_pointer_add_listener(w->pointer, &kWlwPtrListener, w);
    wl_display_roundtrip_queue(w->dpy, w->queue);   // an enter, if the pointer is already over us
    g_wl_warp = w;
}

bool wl_pointer_warp_available() { return g_wl_warp != nullptr; }

bool wl_pointer_warp(double x, double y) {
    // A replay leaves the real pointer alone, and answers as the recorded run's warp did.
    if (recorder::replaying()) return recorder::value("ww", 1.0) != 0.0;
    WlWarp* w = g_wl_warp;
    if (!w || !w->entered) return recorder::value("ww", 0.0) != 0.0;
    // Outside the surface the request is refused; keep it a pixel inside.
    int ww = 0, wh = 0;
    glfwGetWindowSize(w->win, &ww, &wh);
    x = std::max(1.0, std::min((double)ww - 2, x));
    y = std::max(1.0, std::min((double)wh - 2, y));
    wp_pointer_warp_v1_warp_pointer(w->warp, w->surface, w->pointer, wl_fixed_from_double(x),
                                    wl_fixed_from_double(y), w->enter_serial);
    wl_display_flush(w->dpy);
    return recorder::value("ww", 1.0) != 0.0;
}

void wl_pointer_warp_dispatch() {
    if (g_wl_warp) wl_display_dispatch_queue_pending(g_wl_warp->dpy, g_wl_warp->queue);
}
#endif

struct Tablet::Impl {
    void*    xi_lib    = nullptr;
    Display* dpy       = nullptr;   // our own connection (isolated from GLFW's); may be null
    int      xi_opcode = -1;

    PFN_XIQueryVersion   QueryVersion   = nullptr;
    PFN_XIQueryDevice    QueryDevice    = nullptr;
    PFN_XIFreeDeviceInfo FreeDeviceInfo = nullptr;
    PFN_XISelectEvents   SelectEvents   = nullptr;

    // One entry per pressure-capable tool (Wacom reports stylus + eraser).
    struct Pen { int sourceid; int axis; double min, max; };
    std::vector<Pen> pens;
    bool  has_device    = false;    // XInput2 found a pressure valuator
    float last_pressure = 0.0f;
    int   last_sourceid = -1;       // tool the raw stream last attributed motion to
    unsigned long samples = 0;      // bumped on any stylus motion, pressure axis or not

    // hidraw source. Latches "seen" on the first valid pen report rather than on open:
    // an open node only proves a Wacom is plugged in, not that it speaks this format.
    int    hid_fds[kHidMaxFds];
    int    hid_nfds       = 0;
    bool   hid_seen       = false;
    int    hid_max        = kHidDefaultMax;
    double hid_next_scan  = 0.0;

#if defined(CHISEL_WL_TABLET)
    WlPen* wl = nullptr;            // native-Wayland tablet protocol; null elsewhere
#endif
    // The Wayland source, once a pen has been over the window, is the authority: its
    // pressure is the one the compositor delivers after OTD's curve and filters, where
    // hidraw is the raw sensor. Both would otherwise write last_pressure.
    bool wl_seen() const {
#if defined(CHISEL_WL_TABLET)
        return wl && wl->seen;
#else
        return false;
#endif
    }

    bool init_xinput();
    bool scan_devices();
    void query_pressure();          // read live valuator state (grab-independent)
    void hid_scan();
    void hid_poll();
    void hid_close_all();
};

// Read the current pressure straight off the device's valuator state via
// XIQueryDevice. Unlike raw events, this is unaffected by the button-down pointer
// grab, so it keeps pressure live for the whole stroke. We only query the tool the
// raw stream last saw move, so a stylus+eraser pair doesn't read the idle one.
void Tablet::Impl::query_pressure() {
    if (!has_device) return;
    int target = last_sourceid;
    if (target < 0 && !pens.empty()) target = pens[0].sourceid;
    for (const auto& p : pens) {
        if (p.sourceid != target) continue;
        int ndev = 0;
        XIDeviceInfo* d = QueryDevice(dpy, p.sourceid, &ndev);
        if (!d) return;
        if (ndev >= 1) {
            for (int c = 0; c < d[0].num_classes; c++) {
                if (d[0].classes[c]->type != XIValuatorClass) continue;
                XIValuatorClassInfo* v = (XIValuatorClassInfo*)d[0].classes[c];
                if (v->number != p.axis) continue;
                double norm = (v->value - p.min) / (p.max - p.min);
                norm = norm < 0.0 ? 0.0 : (norm > 1.0 ? 1.0 : norm);
                last_pressure = (float)norm;
                break;
            }
        }
        FreeDeviceInfo(d);
        break;
    }
}

// (Re)discover which slave pointers expose an "Abs Pressure" valuator, and at
// what axis number / range. Called at init and on every XI_HierarchyChanged, so
// plugging the tablet in after launch just works.
bool Tablet::Impl::scan_devices() {
    pens.clear();
    int ndev = 0;
    XIDeviceInfo* devs = QueryDevice(dpy, XIAllDevices, &ndev);
    if (!devs) { has_device = false; return false; }

    Atom press_atom = XInternAtom(dpy, "Abs Pressure", True);
    for (int i = 0; i < ndev; i++) {
        XIDeviceInfo& d = devs[i];
        if (d.use != XISlavePointer && d.use != XIFloatingSlave) continue;
        for (int c = 0; c < d.num_classes; c++) {
            if (d.classes[c]->type != XIValuatorClass) continue;
            XIValuatorClassInfo* v = (XIValuatorClassInfo*)d.classes[c];

            bool is_pressure = (press_atom != None && v->label == press_atom);
            if (!is_pressure && v->label != None) {
                char* nm = XGetAtomName(dpy, v->label);
                if (nm) { is_pressure = (std::strcmp(nm, "Abs Pressure") == 0); XFree(nm); }
            }
            if (is_pressure) {
                double mn = v->min, mx = v->max;
                if (mx <= mn) mx = mn + 1.0;   // guard degenerate range
                pens.push_back({ d.deviceid, v->number, mn, mx });
                break;                          // one pressure axis per device
            }
        }
    }
    FreeDeviceInfo(devs);
    has_device = !pens.empty();
    return has_device;
}

// Open every readable hidraw node whose device is a Wacom (USB vendor 0x056A). A node
// we can't open (EACCES — the normal case without OTD) is skipped without a word.
void Tablet::Impl::hid_scan() {
    DIR* dir = opendir("/sys/class/hidraw");
    if (!dir) return;
    while (dirent* e = readdir(dir)) {
        if (hid_nfds >= kHidMaxFds) break;
        if (std::strncmp(e->d_name, "hidraw", 6) != 0) continue;
        char path[160];
        std::snprintf(path, sizeof(path), "/sys/class/hidraw/%s/device/uevent", e->d_name);
        FILE* f = std::fopen(path, "r");
        if (!f) continue;
        bool wacom = false;
        char line[256];
        while (std::fgets(line, sizeof(line), f)) {
            // HID_ID=<bus>:<vendor>:<product>, e.g. 0003:0000056A:0000037B
            if (std::strncmp(line, "HID_ID=", 7) == 0) {
                unsigned bus = 0, vendor = 0, product = 0;
                if (std::sscanf(line + 7, "%x:%x:%x", &bus, &vendor, &product) == 3)
                    wacom = (vendor == 0x056A);
                break;
            }
        }
        std::fclose(f);
        if (!wacom) continue;
        std::snprintf(path, sizeof(path), "/dev/%s", e->d_name);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) hid_fds[hid_nfds++] = fd;
    }
    closedir(dir);
}

void Tablet::Impl::hid_close_all() {
    for (int i = 0; i < hid_nfds; i++) close(hid_fds[i]);
    hid_nfds = 0;
    hid_seen = false;
}

void Tablet::Impl::hid_poll() {
    if (hid_nfds == 0) {
        double t = now_sec();
        if (t < hid_next_scan) return;
        hid_next_scan = t + kHidRescanSec;
        hid_scan();
        if (hid_nfds == 0) return;
    }
    unsigned char buf[64];
    for (int i = 0; i < hid_nfds; ) {
        ssize_t n;
        while ((n = read(hid_fds[i], buf, sizeof(buf))) > 0) {
            if (n != kHidReportLen || buf[0] != 0x02) continue;
            if (!(buf[1] & 0x80) || !(buf[1] & 0x20)) continue;  // pen out of range
            int raw = buf[6] | (buf[7] << 8);
            // Pressure resolution differs by model and is not in the descriptor (the pen
            // report sits on a vendor usage page). Start at 2047 and widen to the next
            // all-ones value if the pen ever exceeds it, so a 4095-level pen is only too
            // sensitive until its first hard press, never clipped.
            while (raw > hid_max && hid_max < 0xFFFF) hid_max = (hid_max << 1) | 1;
            hid_seen = true;
            if (wl_seen()) continue;    // still drained, but the Wayland pen speaks
            last_pressure = (float)raw / (float)hid_max;
            samples++;
        }
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            // Unplugged (ENODEV) or otherwise dead: drop this node, keep the rest.
            close(hid_fds[i]);
            hid_fds[i] = hid_fds[--hid_nfds];
            if (hid_nfds == 0) hid_seen = false;
            continue;
        }
        i++;
    }
}

Tablet::Tablet() {}
Tablet::~Tablet() { shutdown(); }

// The two sources are set up independently: no X display (pure Wayland), no libXi, or
// no XInput2 just means the hidraw source runs alone, and vice versa.

bool Tablet::init(GLFWwindow* window) {
    shutdown();
    Impl* m = new Impl();
    if (!m->init_xinput()) {
        if (m->dpy)    { XCloseDisplay(m->dpy); m->dpy = nullptr; }
        if (m->xi_lib) { dlclose(m->xi_lib);   m->xi_lib = nullptr; }
    }
    m->hid_scan();
    m->hid_next_scan = now_sec() + kHidRescanSec;
#if defined(CHISEL_WL_TABLET)
    m->wl = wl_create(window);
#else
    (void)window;
#endif
    impl = m;                 // kept even with no device yet (hotplug on both sources)
    return available();
}

bool Tablet::Impl::init_xinput() {
    Impl* m = this;
    m->xi_lib = dlopen("libXi.so.6", RTLD_NOW | RTLD_LOCAL);
    if (!m->xi_lib) m->xi_lib = dlopen("libXi.so", RTLD_NOW | RTLD_LOCAL);
    if (!m->xi_lib) return false;

    m->QueryVersion   = (PFN_XIQueryVersion)  dlsym(m->xi_lib, "XIQueryVersion");
    m->QueryDevice    = (PFN_XIQueryDevice)   dlsym(m->xi_lib, "XIQueryDevice");
    m->FreeDeviceInfo = (PFN_XIFreeDeviceInfo)dlsym(m->xi_lib, "XIFreeDeviceInfo");
    m->SelectEvents   = (PFN_XISelectEvents)  dlsym(m->xi_lib, "XISelectEvents");
    if (!m->QueryVersion || !m->QueryDevice || !m->FreeDeviceInfo || !m->SelectEvents)
        return false;

    m->dpy = XOpenDisplay(nullptr);
    if (!m->dpy) return false;

    int ev = 0, err = 0;
    if (!XQueryExtension(m->dpy, "XInputExtension", &m->xi_opcode, &ev, &err))
        return false;
    int major = 2, minor = 0;
    if (m->QueryVersion(m->dpy, &major, &minor) != Success) return false;

    m->scan_devices();

    // Two selections on the root window, each with the deviceid the protocol
    // requires (mixing them in one mask is a BadValue):
    //   - raw motion must use XIAllMasterDevices; sourceid identifies the tool.
    //     Focus-independent, so we see pen motion while sculpting regardless of grab.
    //   - hierarchy changes must use XIAllDevices, so plugging a tablet in later works.
    Window root = DefaultRootWindow(m->dpy);
    unsigned char raw_mask[(XI_LASTEVENT + 7) / 8]  = {0};
    unsigned char hier_mask[(XI_LASTEVENT + 7) / 8] = {0};
    XISetMask(raw_mask,  XI_RawMotion);
    XISetMask(hier_mask, XI_HierarchyChanged);
    XIEventMask ems[2];
    ems[0].deviceid = XIAllMasterDevices;
    ems[0].mask_len = sizeof(raw_mask);
    ems[0].mask     = raw_mask;
    ems[1].deviceid = XIAllDevices;
    ems[1].mask_len = sizeof(hier_mask);
    ems[1].mask     = hier_mask;
    m->SelectEvents(m->dpy, root, ems, 2);
    XFlush(m->dpy);
    return true;
}

void Tablet::poll(bool stroke_active) {
    recorder::tablet_poll_point();   // a replay's pen events (the live pen is dropped while it runs)
    if (!impl) return;
    Impl* m = impl;
    // hidraw first: once it has delivered a pen report it is the authority on pressure,
    // and the XInput2 writes below stand down. Otherwise, with OTD in its absolute
    // "Artist" mode, XWayland also exposes the virtual pen, and the grab fallback's
    // valuator query (stale while our window is a native Wayland one) would overwrite a
    // live hidraw value every stroke frame.
#if defined(CHISEL_WL_TABLET)
    // Runs right after glfwPollEvents, which already read the socket into our queue.
    if (m->wl) {
        wl_display_dispatch_queue_pending(m->wl->dpy, m->wl->queue);
        // Drags start and end on a key, so with the pen held still there's no motion
        // event to notice either edge — check the cursor mode every frame too.
        bool disabled = glfwGetInputMode(m->wl->win, GLFW_CURSOR) == GLFW_CURSOR_DISABLED;
        if (disabled && !m->wl->drag && m->wl->active) wl_begin_drag(m->wl);
        if (!disabled && m->wl->drag) wl_end_drag(m->wl);
        lock_poll(m->wl);
        wl_apply_cursor(m->wl);         // follow GLFW's cursor mode (ring vs. UI arrow)
    }
#endif
    m->hid_poll();
    const bool xi_writes_pressure = !m->hid_seen && !m->wl_seen();

    while (m->dpy && XPending(m->dpy)) {
        XEvent ev;
        XNextEvent(m->dpy, &ev);
        if (ev.xcookie.type != GenericEvent || ev.xcookie.extension != m->xi_opcode)
            continue;
        if (!XGetEventData(m->dpy, &ev.xcookie)) continue;

        int evtype = ev.xcookie.evtype;
        if (evtype == XI_HierarchyChanged) {
            m->scan_devices();
        } else if (evtype == XI_RawMotion) {
            XIRawEvent* re = (XIRawEvent*)ev.xcookie.data;
            for (const auto& p : m->pens) {
                if (p.sourceid != re->sourceid) continue;
                m->last_sourceid = re->sourceid;
                // Before the pressure-axis checks below: a hover with no pressure
                // change is still the pen driving, and that is what this counts.
                m->samples++;
                if (!xi_writes_pressure) break;
                const unsigned char* vmask = re->valuators.mask;
                int mask_len = re->valuators.mask_len;
                // Pressure only present in events where that axis actually moved.
                if (p.axis < 0 || (p.axis >> 3) >= mask_len) break;
                if (!XIMaskIsSet(vmask, p.axis)) break;
                // raw_values is packed over the set mask bits, in axis order.
                int idx = 0;
                for (int b = 0; b < p.axis; b++)
                    if (XIMaskIsSet(vmask, b)) idx++;
                double norm = (re->raw_values[idx] - p.min) / (p.max - p.min);
                norm = norm < 0.0 ? 0.0 : (norm > 1.0 ? 1.0 : norm);
                m->last_pressure = (float)norm;
                break;
            }
        }
        XFreeEventData(m->dpy, &ev.xcookie);
    }

    // While the tip is down the pointer grab silences our raw selection, so fall
    // back to polling the live valuator state for the duration of the stroke.
    // hidraw has no grab to dodge; its reports keep coming mid-stroke.
    if (stroke_active && xi_writes_pressure) m->query_pressure();
}

// The recorder keeps what these return; a replay gets the recorded pen back.
float Tablet::pressure() const {
    float p = 1.0f;
    if (impl && (impl->has_device || impl->hid_seen || impl->wl_seen())) {
        p = impl->last_pressure;
#if defined(CHISEL_WL_TABLET)
        if (impl->wl_seen()) p = impl->wl->pressure;
#endif
    }
    return (float)recorder::value("pp", p);
}

bool Tablet::available() const {
    return recorder::value("pa", impl && (impl->has_device || impl->hid_seen || impl->wl_seen())) != 0.0;
}

unsigned long Tablet::sample_count() const {
    unsigned long n = 0;
    if (impl) {
        n = impl->samples;
#if defined(CHISEL_WL_TABLET)
        if (impl->wl) n += impl->wl->samples;
#endif
    }
    return (unsigned long)recorder::value("ps", (double)n);
}

// No proximity source wired on Linux yet (XI2 proximity events would be it).
int Tablet::proximity() const { return -1; }
unsigned long Tablet::proximity_changes() const { return 0; }

void Tablet::shutdown() {
    if (!impl) return;
#if defined(CHISEL_WL_TABLET)
    if (impl->wl) wl_destroy(impl->wl);
#endif
    impl->hid_close_all();
    if (impl->dpy)    XCloseDisplay(impl->dpy);
    if (impl->xi_lib) dlclose(impl->xi_lib);
    delete impl;
    impl = nullptr;
}

#elif defined(_WIN32) && !defined(CHISEL_NO_TABLET)

// ---- Windows: pen pressure via WinTab (Wintab32.dll) ----
//
// Mirrors the Linux design: the entry points are GetProcAddress'd from the
// runtime DLL (no link against wintab32.lib, no build dependency — the DLL ships
// with every tablet driver), and a self-contained HWND_MESSAGE window owns the
// context, the Windows analogue of the Linux branch's private Display connection.
// Missing DLL / driver / device ⇒ clean no-op, identical to the stub below.
//
// Unlike X11, WinTab packets keep flowing while the mouse button is down, so the
// Linux stroke-grab workaround has no equivalent: poll() ignores stroke_active.

#include <windows.h>
#include "wintab.h"

// PACKET = pen cursor id + button state + position + normalized pressure, in ascending
// PK-bit order. PACKETMODE 0 (absolute) makes pkButtons the bitmask of buttons held now.
// The position is every report the pen made, where the OS pointer hands the window about
// one per frame: main.cpp's PenPath lays the stroke through them.
#define PACKETDATA (PK_CURSOR | PK_BUTTONS | PK_X | PK_Y | PK_NORMAL_PRESSURE)
#define PACKETMODE 0
#include "pktdef.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <GLFW/glfw3.h>   // glfwGetTime, for traces that line up with input.cpp's

namespace {
typedef UINT (*PFN_WTInfoA)(UINT, UINT, LPVOID);
typedef HCTX (*PFN_WTOpenA)(HWND, LPLOGCONTEXTA, BOOL);
typedef BOOL (*PFN_WTClose)(HCTX);
typedef int  (*PFN_WTPacketsGet)(HCTX, int, LPVOID);
typedef BOOL (*PFN_WTEnable)(HCTX, BOOL);
typedef BOOL (*PFN_WTQueueSizeSet)(HCTX, int);

const wchar_t* kMsgWinClass = L"ChiselTabletMsgWin";
}

struct Tablet::Impl {
    HMODULE wintab  = nullptr;
    HWND    msg_win = nullptr;   // own HWND_MESSAGE window (isolated from GLFW's)
    HCTX    ctx     = nullptr;

    PFN_WTInfoA       WTInfo       = nullptr;
    PFN_WTOpenA       WTOpen       = nullptr;
    PFN_WTClose       WTCloseFn    = nullptr;
    PFN_WTPacketsGet  WTPacketsGet = nullptr;
    PFN_WTEnable      WTEnableFn   = nullptr;

    double press_min = 0.0, press_max = 1.0;   // pressure axis range, from the driver
    bool   has_device    = false;
    float  last_pressure = 0.0f;
    unsigned long samples = 0;   // WinTab only queues packets for the pen, so any
                                 // packet at all means the stylus is what is moving
    UINT   msg_proximity = WT_DEFBASE + WT_PROXIMITY_OFS;
    int    proximity     = -1;   // -1 never reported, 0 out, 1 in (hardware proximity)
    unsigned long proximity_changes = 0;
    DWORD  buttons       = 0;    // pkButtons of the last packet (bit 0 tip, 1/2 the side buttons)

    // The positions of the packets drained by the last poll(), oldest first, in the
    // context's own units (see tablet_packets).
    static constexpr int kPosMax = 256;
    long   pos_x[kPosMax], pos_y[kPosMax];
    int    pos_n = 0;
    // Pixels per context unit, per axis, from the context's own extents (0 = not known).
    double unit_px[2] = { 0.0, 0.0 };

    // The cursor (tool) of the last packet. WinTab numbers them in threes per tablet:
    // puck, pen tip, eraser. A side button set to "Erase" in the driver's panel swaps
    // the pen for the eraser while held (proximity out, then in as cursor 2) and sends
    // no button at all, so the eraser in range is what Chisel pans on: the middle
    // button is held for as long as it is there (the web build does the same).
    UINT   cursor = 0xFFFFFFFFu;
    bool   erase_pan = false;

    // Side buttons (see tablet_drop_driver_button). Bits 1 and 2 of pkButtons.
    GLFWwindow* win = nullptr;
    int    side_glfw[2]  = { -1, -1 };   // learned GLFW button per side bit, -1 unknown
    bool   side_held[2]  = { false, false };   // a press WinTab delivered, not yet released
    // The last driver click and the last unmatched WinTab edge, for lining the two up
    // (either can land first: the click in glfwPollEvents, the packet in poll()).
    int    drv_button = -1, drv_action = -1;  double drv_t = -1.0;
    int    edge_bit   = -1; bool edge_down = false; double edge_t = -1.0;
};

namespace {
// One tablet per process, and the message window is ours alone, so a file-scope
// pointer is all the window procedure needs to find its Impl.
Tablet::Impl* g_wt_impl = nullptr;
void wt_release_side(Tablet::Impl* m);
void wt_erase_pan(Tablet::Impl* m, bool on);

LRESULT CALLBACK tablet_msg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Tablet::Impl* m = g_wt_impl;
    if (m && msg == m->msg_proximity) {
        // HIWORD: the cursor entering/leaving the tablet's hardware proximity. LOWORD
        // (entering the context) also fires on context overlap changes, which says
        // nothing about where the pen is, so it is only logged.
        const int in = HIWORD(lp) != 0 ? 1 : 0;
        if (in != m->proximity) { m->proximity = in; m->proximity_changes++; }
        std::printf("[tablet] proximity %s (ctx %s)\n", in ? "in" : "out",
                    LOWORD(lp) ? "enter" : "leave");
        std::fflush(stdout);
        // A pen whisked away with a side button held sends no release packet.
        if (!in) { wt_release_side(m); m->buttons &= ~(DWORD)6; wt_erase_pan(m, false); }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// A click through the window's own callback chain (ImGui's, then the app's), the way
// the Wayland pen path feeds its buttons. Modifiers come from the keyboard.
// Set while wt_emit_button runs: outside a WndProc, GetMessageExtraInfo still holds the
// last message's tag, which may be the driver's, and our own click must not be dropped.
bool g_wt_emitting = false;

void wt_emit_button(GLFWwindow* w, int button, int action) {
    if (!w) return;
    struct Flag { Flag() { g_wt_emitting = true; } ~Flag() { g_wt_emitting = false; } } flag;
    int mods = 0;
    auto down = [w](int k) { return glfwGetKey(w, k) == GLFW_PRESS; };
    if (down(GLFW_KEY_LEFT_SHIFT)   || down(GLFW_KEY_RIGHT_SHIFT))   mods |= GLFW_MOD_SHIFT;
    if (down(GLFW_KEY_LEFT_CONTROL) || down(GLFW_KEY_RIGHT_CONTROL)) mods |= GLFW_MOD_CONTROL;
    if (down(GLFW_KEY_LEFT_ALT)     || down(GLFW_KEY_RIGHT_ALT))     mods |= GLFW_MOD_ALT;
    if (down(GLFW_KEY_LEFT_SUPER)   || down(GLFW_KEY_RIGHT_SUPER))   mods |= GLFW_MOD_SUPER;
    GLFWmousebuttonfun cb = glfwSetMouseButtonCallback(w, nullptr);
    glfwSetMouseButtonCallback(w, cb);
    if (cb) cb(w, button, action, mods);
}

constexpr double kMatchSec = 0.06;   // a driver click and its WinTab edge (log19: <= 14 ms)

void wt_learn(Tablet::Impl* m, int bit, int glfw_button) {
    if (m->side_glfw[bit] == glfw_button) return;
    m->side_glfw[bit] = glfw_button;
    std::printf("[tablet] side button %d is %s (learned from the driver's click)\n", bit + 1,
                glfw_button == GLFW_MOUSE_BUTTON_MIDDLE ? "middle" : "right");
    std::fflush(stdout);
}

// A WinTab edge on side bit `bit` (0 lower, 1 upper).
void wt_side_edge(Tablet::Impl* m, int bit, bool down, double now) {
    const int act = down ? GLFW_PRESS : GLFW_RELEASE;
    // The driver's click for this edge already came (and was let through): learn from it
    // and do not send the edge again.
    if (m->drv_button >= 0 && m->drv_action == act && now - m->drv_t < kMatchSec
        && m->side_glfw[bit] < 0) {
        wt_learn(m, bit, m->drv_button);
        m->drv_button = -1;
        m->side_held[bit] = down;
        return;
    }
    const int b = m->side_glfw[bit];
    if (b < 0) {   // not learned yet: the driver's click, if it comes, is the one
        m->edge_bit = bit; m->edge_down = down; m->edge_t = now;
        return;
    }
    if (down == m->side_held[bit]) return;
    m->side_held[bit] = down;
    std::printf("[tablet] t=%.3f side button %d %s -> %s\n", now, bit + 1,
                down ? "down" : "up", b == GLFW_MOUSE_BUTTON_MIDDLE ? "MMB" : "RMB");
    std::fflush(stdout);
    wt_emit_button(m->win, b, act);
}

void wt_release_side(Tablet::Impl* m) {
    for (int bit = 0; bit < 2; bit++)
        if (m->side_held[bit] && m->side_glfw[bit] >= 0) {
            m->side_held[bit] = false;
            wt_emit_button(m->win, m->side_glfw[bit], GLFW_RELEASE);
        }
}

// The eraser came into range (on) or the pen tip came back / everything left (off).
void wt_erase_pan(Tablet::Impl* m, bool on) {
    if (on == m->erase_pan) return;
    m->erase_pan = on;
    // TEMPORARY trace.
    std::printf("[tablet] t=%.3f eraser %s -> MMB %s\n", glfwGetTime(),
                on ? "in range" : "gone", on ? "down" : "up");
    std::fflush(stdout);
    wt_emit_button(m->win, GLFW_MOUSE_BUTTON_MIDDLE, on ? GLFW_PRESS : GLFW_RELEASE);
}
}

bool tablet_drop_driver_button(int glfw_button, int action, long long extra) {
    Tablet::Impl* m = g_wt_impl;
    if (!m || !m->ctx || extra == 0 || g_wt_emitting) return false;   // a real mouse, no WinTab, or ours
    if (glfw_button != GLFW_MOUSE_BUTTON_MIDDLE && glfw_button != GLFW_MOUSE_BUTTON_RIGHT)
        return false;
    for (int bit = 0; bit < 2; bit++)
        if (m->side_glfw[bit] == glfw_button) return true;   // WinTab delivers this one
    // Not learned yet. If WinTab already reported the matching edge, learn now; either
    // way this click goes through, it is the only copy so far.
    const double now = glfwGetTime();
    if (m->edge_bit >= 0 && now - m->edge_t < kMatchSec
        && m->edge_down == (action == GLFW_PRESS)) {
        wt_learn(m, m->edge_bit, glfw_button);
        m->side_held[m->edge_bit] = m->edge_down;
        m->edge_bit = -1;
        return false;
    }
    m->drv_button = glfw_button; m->drv_action = action; m->drv_t = now;
    return false;
}

Tablet::Tablet() {}
Tablet::~Tablet() { shutdown(); }

bool Tablet::init(GLFWwindow* window) {
    shutdown();
    Impl* m = new Impl();
    m->win = window;

    m->wintab = LoadLibraryA("Wintab32.dll");
    if (!m->wintab) { delete m; return false; }

    m->WTInfo       = (PFN_WTInfoA)      GetProcAddress(m->wintab, "WTInfoA");
    m->WTOpen       = (PFN_WTOpenA)      GetProcAddress(m->wintab, "WTOpenA");
    m->WTCloseFn    = (PFN_WTClose)      GetProcAddress(m->wintab, "WTClose");
    m->WTPacketsGet = (PFN_WTPacketsGet) GetProcAddress(m->wintab, "WTPacketsGet");
    m->WTEnableFn   = (PFN_WTEnable)     GetProcAddress(m->wintab, "WTEnable");
    if (!m->WTInfo || !m->WTOpen || !m->WTCloseFn || !m->WTPacketsGet) {
        FreeLibrary(m->wintab); delete m; return false;
    }

    // Availability probe + pressure axis range (guard a degenerate range, as the
    // Linux branch guards a degenerate valuator range).
    if (m->WTInfo(0, 0, nullptr) == 0) { FreeLibrary(m->wintab); delete m; return false; }
    AXIS press = {};
    if (m->WTInfo(WTI_DEVICES, DVC_NPRESSURE, &press) == 0) {
        FreeLibrary(m->wintab); delete m; return false;   // no pressure-capable device
    }
    m->press_min = (double)press.axMin;
    m->press_max = (double)press.axMax;
    if (m->press_max <= m->press_min) m->press_max = m->press_min + 1.0;

    // Message-only window to own the context (no UI, isolated from GLFW's window).
    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = tablet_msg_proc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = kMsgWinClass;
    RegisterClassExW(&wc);   // benign if already registered
    m->msg_win = CreateWindowExW(0, kMsgWinClass, L"", 0, 0, 0, 0, 0,
                                 HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    if (!m->msg_win) { FreeLibrary(m->wintab); delete m; return false; }

    // Open a context that delivers cursor id + normal pressure.
    LOGCONTEXTA lc = {};
    if (m->WTInfo(WTI_DEFSYSCTX, 0, &lc) == 0) {
        DestroyWindow(m->msg_win); FreeLibrary(m->wintab); delete m; return false;
    }
    lc.lcOptions |= CXO_MESSAGES;
    lc.lcPktData  = PACKETDATA;
    lc.lcPktMode  = PACKETMODE;
    lc.lcMoveMask = PACKETDATA;
    lc.lcBtnUpMask = lc.lcBtnDnMask;
    m->msg_proximity = lc.lcMsgBase + WT_PROXIMITY_OFS;
    g_wt_impl = m;            // before WTOpen: the driver may report proximity right away
    m->ctx = m->WTOpen(m->msg_win, &lc, TRUE);
    // lcSysMode: non-zero = the system cursor is in relative (Mouse) mode. Logged for the
    // Krita relative-mode side project, which needs to know whether drivers set it.
    std::printf("[tablet] WinTab context %s: pressure %ld..%ld, msg base 0x%X, sysmode %d "
                "(sys org %d,%d ext %d,%d)\n", m->ctx ? "open" : "FAILED",
                (long)press.axMin, (long)press.axMax, lc.lcMsgBase, (int)lc.lcSysMode,
                lc.lcSysOrgX, lc.lcSysOrgY, lc.lcSysExtX, lc.lcSysExtY);
    std::fflush(stdout);
    // The context's units against the screen area it is mapped to. For the default
    // system context that is 1 px per unit (Y running up), but it is the driver's to say.
    if (lc.lcOutExtX != 0) m->unit_px[0] = std::fabs((double)lc.lcSysExtX / (double)lc.lcOutExtX);
    if (lc.lcOutExtY != 0) m->unit_px[1] = std::fabs((double)lc.lcSysExtY / (double)lc.lcOutExtY);
    std::printf("[tablet] WinTab units: out ext %ld,%ld -> %.4f, %.4f px per unit\n",
                (long)lc.lcOutExtX, (long)lc.lcOutExtY, m->unit_px[0], m->unit_px[1]);
    std::fflush(stdout);

    // Room for a long frame's worth of reports (the default queue is a few dozen).
    if (m->ctx) {
        PFN_WTQueueSizeSet qset =
            (PFN_WTQueueSizeSet)GetProcAddress(m->wintab, "WTQueueSizeSet");
        if (qset && !qset(m->ctx, Impl::kPosMax)) qset(m->ctx, 128);
    }

    m->has_device = (m->ctx != nullptr);
    impl = m;                 // keep the lib loaded even with no context (cheap)
    return m->has_device;
}

void Tablet::poll(bool /*stroke_active*/) {
    if (!impl) return;
    Impl* m = impl;
    if (!m->ctx) return;

    // Service our hidden window so the driver fills the context queue.
    MSG msg;
    while (PeekMessageW(&msg, m->msg_win, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // Drain queued packets; keep the most recent pressure sample and every position.
    m->pos_n = 0;
    PACKET pkts[32];
    for (;;) {
    int n = m->WTPacketsGet(m->ctx, 32, pkts);
    if (n <= 0) break;
    for (int i = 0; i < n; i++) {
        if (m->pos_n == Impl::kPosMax) {   // keep the newest: drop the oldest
            std::memmove(m->pos_x, m->pos_x + 1, sizeof(long) * (Impl::kPosMax - 1));
            std::memmove(m->pos_y, m->pos_y + 1, sizeof(long) * (Impl::kPosMax - 1));
            m->pos_n--;
        }
        m->pos_x[m->pos_n] = pkts[i].pkX;
        m->pos_y[m->pos_n] = pkts[i].pkY;
        m->pos_n++;
    }
    {
        // Button edges, in packet order. The tip (bit 0) is left to the driver's click,
        // which has never been dropped; the side buttons (bits 1, 2) come from here.
        const double now = glfwGetTime();
        for (int i = 0; i < n; i++) {
            if (pkts[i].pkCursor != m->cursor) {
                m->cursor = pkts[i].pkCursor;
                // TEMPORARY trace: which tool the driver says this is.
                char name[64] = {};
                m->WTInfo(WTI_CURSORS + m->cursor, CSR_NAME, name);
                name[sizeof(name) - 1] = 0;
                std::printf("[tablet] t=%.3f cursor %u \"%s\"\n", now, (unsigned)m->cursor, name);
                std::fflush(stdout);
            }
            const DWORD was = m->buttons, is = pkts[i].pkButtons;
            if (is == was) continue;
            // TEMPORARY trace, to line up with the [click] lines.
            std::printf("[tablet] t=%.3f buttons 0x%lX -> 0x%lX\n", now,
                        (unsigned long)was, (unsigned long)is);
            std::fflush(stdout);
            m->buttons = is;
            for (int bit = 0; bit < 2; bit++) {
                const DWORD mask = (DWORD)2 << bit;
                if ((was ^ is) & mask) wt_side_edge(m, bit, (is & mask) != 0, now);
            }
        }
        m->samples += (unsigned long)n;
        double norm = ((double)pkts[n - 1].pkNormalPressure - m->press_min)
                    / (m->press_max - m->press_min);
        norm = norm < 0.0 ? 0.0 : (norm > 1.0 ? 1.0 : norm);
        m->last_pressure = (float)norm;
    }
    if (n < 32) break;
    }
    // Once per poll, from where things stand now: the proximity messages above were
    // handled before the packets, so packets from before a lift must not press again.
    if (m->proximity == 0) wt_erase_pan(m, false);
    else if (m->pos_n > 0) wt_erase_pan(m, m->cursor % 3 == 2);
}

float Tablet::pressure() const {
    return (impl && impl->has_device) ? impl->last_pressure : 1.0f;
}

bool Tablet::available() const {
    return impl && impl->has_device;
}

unsigned long Tablet::sample_count() const {
    return impl ? impl->samples : 0;
}

int tablet_packets(const long** xs, const long** ys) {
    if (!g_wt_impl) return 0;
    *xs = g_wt_impl->pos_x;
    *ys = g_wt_impl->pos_y;
    return g_wt_impl->pos_n;
}

bool tablet_unit_px(double* kx, double* ky) {
    if (!g_wt_impl || g_wt_impl->unit_px[0] <= 0.0 || g_wt_impl->unit_px[1] <= 0.0) return false;
    *kx = g_wt_impl->unit_px[0];
    *ky = g_wt_impl->unit_px[1];
    return true;
}

int Tablet::proximity() const { return impl ? impl->proximity : -1; }
unsigned long Tablet::proximity_changes() const { return impl ? impl->proximity_changes : 0; }

// The same two, readable from inside glfwPollEvents (the relative pen in input.cpp):
// WT_PROXIMITY lands in tablet_msg_proc during the drain, so these are current there.
int tablet_live_proximity() { return g_wt_impl ? g_wt_impl->proximity : -1; }
unsigned long tablet_live_proximity_changes() {
    return g_wt_impl ? g_wt_impl->proximity_changes : 0;
}

void Tablet::shutdown() {
    if (!impl) return;
    if (g_wt_impl == impl) g_wt_impl = nullptr;
    if (impl->ctx)     impl->WTCloseFn(impl->ctx);
    if (impl->msg_win) DestroyWindow(impl->msg_win);
    if (impl->wintab)  FreeLibrary(impl->wintab);
    delete impl;
    impl = nullptr;
}

#else  // ---- other platforms / tablet disabled: no-op stub ----

Tablet::Tablet() {}
Tablet::~Tablet() {}
bool  Tablet::init(GLFWwindow*)  { return false; }
void  Tablet::poll(bool)        {}
float Tablet::pressure() const  { return 1.0f; }
bool  Tablet::available() const { return false; }
void  Tablet::shutdown()        {}
unsigned long Tablet::sample_count() const { return 0; }
int Tablet::proximity() const { return -1; }
unsigned long Tablet::proximity_changes() const { return 0; }

#endif

#if !(defined(_WIN32) && !defined(CHISEL_NO_TABLET) && !defined(__EMSCRIPTEN__))
bool tablet_drop_driver_button(int, int, long long) { return false; }
int tablet_live_proximity() { return -1; }
unsigned long tablet_live_proximity_changes() { return 0; }
int tablet_packets(const long**, const long**) { return 0; }
bool tablet_unit_px(double*, double*) { return false; }
#endif

#if !defined(CHISEL_WL_TABLET)
// Chisel's own relative pen natively: Wayland only so far (the browser has its own in
// web_bridge.cpp; X11 and Windows to come).
bool tablet_relative_supported() { return false; }
bool tablet_lift_supported() { return false; }
float tablet_pen_height() { return -1.0f; }
bool tablet_pen_cursor_locked() { return false; }
void tablet_set_relative(float, float, bool, double, double) {}
// No native Wayland here: X11 and Windows wrap with glfwSetCursorPos; the browser doesn't wrap.
void wl_pointer_warp_init(GLFWwindow*) {}
bool wl_pointer_warp_available() { return false; }
bool wl_pointer_warp(double, double) { return false; }
void wl_pointer_warp_dispatch() {}
#endif
