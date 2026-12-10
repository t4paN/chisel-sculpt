#include "debug_console.h"
#include "text_overlay.h"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <utility>
#include <exception>
#include <string>
#include <vector>
#if !defined(__EMSCRIPTEN__)
#include <mutex>
#include <thread>
#endif

#if defined(__EMSCRIPTEN__)
    // Web keeps the shell.html overlay; capture here would fight it for the same text.
#elif defined(_WIN32)
    #include <io.h>
    #include <fcntl.h>
    #include <windows.h>
#else
    #include <unistd.h>
    #include <fcntl.h>
    #include <poll.h>
#endif

namespace debug_console {
namespace {

// Matches the web overlay's cap. Long enough to hold a big-brush stroke's whole
// [stage]/[dirty] block plus the strokes either side of it; short enough that the
// ring never becomes a memory question.
constexpr size_t kMaxLines = 400;

// A pipe large enough that a frame-long stall cannot fill it. The alternative — a
// non-blocking write end — silently drops output, and a debug console that lies by
// omission is worse than no console.
constexpr int kPipeBytes = 1 << 20;

std::vector<std::string> g_lines;
#if !defined(__EMSCRIPTEN__)
// The pipe is read by its own thread, never by the frame: a pen-up that printed more than the pipe holds without
// a frame in between (a traced quad-dyntopo lay on a big grab, 2026-12-14) blocked in printf on a pipe only that
// same thread would ever empty, and the app hung for good. The thread writes straight on to chisel-debug.log and
// leaves the bytes here for the overlay's next pump.
std::mutex  g_pend_mu;
std::string g_pending;
#endif
std::string g_partial;          // bytes arrived since the last newline
bool   g_visible   = false;
int    g_scroll    = 0;         // lines back from the newest; 0 = pinned to the tail
bool   g_capturing = false;

// Lines the ring has dropped off its front. Selection ends are kept as absolute line
// numbers (index + g_dropped), so a selection stays on the same text while output
// keeps arriving and old lines fall away.
long long g_dropped = 0;

struct SelPos { long long line; int col; };
SelPos g_sel_a{0, 0}, g_sel_b{0, 0};
bool   g_sel_drag = false;   // left button held since a click on the panel
bool   g_sel_shown = false;  // a non-empty selection is on screen (copied on release)
double g_wheel_acc = 0.0;    // touchpads send fractions of a notch

// The last draw()'s layout, which the mouse reads to know what is under it.
float g_panel_h = 0.0f, g_pad = 8.0f, g_glyph_w = 16.0f, g_line_h = 18.0f;
int   g_first = 0, g_rows = 1, g_max_chars = 1;

int g_orig_out = -1;
int g_orig_err = -1;
int g_pipe_r   = -1;
int g_pipe_w   = -1;

void push_line(std::string s) {
    // CR would render as a glyph in a bitmap font that has no notion of one.
    if (!s.empty() && s.back() == '\r') s.pop_back();
    g_lines.push_back(std::move(s));
    if (g_lines.size() > kMaxLines) {
        const size_t drop = g_lines.size() - kMaxLines;
        g_lines.erase(g_lines.begin(), g_lines.begin() + drop);
        g_dropped += (long long)drop;
    }
    // Keep a scrolled-back reader anchored to the same text as new lines arrive.
    if (g_scroll > 0 && g_scroll < (int)g_lines.size()) g_scroll++;
}

void absorb(const char* buf, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (buf[i] == '\n') { push_line(g_partial); g_partial.clear(); }
        else                { g_partial.push_back(buf[i]); }
    }
}

#if !defined(__EMSCRIPTEN__)
// Last-gasp drain: copy whatever is still in the pipe to the real stdout, with no
// allocation and no ring-buffer work, so it is safe while the process is dying. A
// crash's own explanation (a wgpu panic message, an assert, an exception's what())
// is printed in the frame that crashes — exactly the text the per-frame pump never
// gets to, and the one a crash log needs most.
void drain_to_log() {
    if (!g_capturing || g_orig_out < 0) return;
    static char buf[16384];
    for (;;) {
  #if defined(_WIN32)
        DWORD avail = 0;
        HANDLE h = (HANDLE)_get_osfhandle(g_pipe_r);
        if (h == INVALID_HANDLE_VALUE) return;
        if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) return;
        int n = _read(g_pipe_r, buf, (int)(avail < sizeof(buf) ? avail : sizeof(buf)));
        if (n <= 0) return;
        int w = _write(g_orig_out, buf, n); (void)w;
  #else
        // The read end is blocking; peek with poll() so an empty pipe can't hang us.
        struct pollfd pfd = { g_pipe_r, POLLIN, 0 };
        if (poll(&pfd, 1, 0) <= 0 || !(pfd.revents & POLLIN)) return;
        ssize_t n = read(g_pipe_r, buf, sizeof(buf));
        if (n <= 0) return;
        ssize_t w = write(g_orig_out, buf, (size_t)n); (void)w;
  #endif
    }
}

std::terminate_handler g_prev_terminate = nullptr;

void install_crash_drain() {
    // Unhandled C++ exceptions — including a Rust panic unwinding out of
    // wgpu_native.dll, which is how a fatal wgpu validation error arrives.
    g_prev_terminate = std::set_terminate([] {
        if (auto e = std::current_exception()) {
            try { std::rethrow_exception(e); }
            catch (const std::exception& ex) {
                std::fprintf(stderr, "[crash] unhandled exception: %s\n", ex.what());
            }
            catch (...) {
                std::fprintf(stderr, "[crash] unhandled non-C++ exception (a Rust panic "
                                     "from wgpu-native, if the line above says so)\n");
            }
        }
        drain_to_log();
        if (g_prev_terminate) g_prev_terminate();
        std::abort();
    });
    std::signal(SIGABRT, [](int) {
        std::fprintf(stderr, "[crash] abort()\n");
        drain_to_log();
    });
}
#endif

// Colour by prefix, so an alarm is findable without reading. The [arena]/[cull]
// tags are exactly what chisel-debug.sh greps for when it decides whether a run
// was clean, so they get the loud colour.
void line_color(const std::string& s, float& r, float& g, float& b) {
    if (s.find("[arena]") != std::string::npos || s.find("[cull]") != std::string::npos
        || s.find("CRASH-GUARD") != std::string::npos
        || s.find("FAILED") != std::string::npos) {
        r = 1.000f; g = 0.333f; b = 0.333f;          // CGA light red
    } else if (s.compare(0, 7, "[stage]") == 0 || s.compare(0, 7, "[dirty]") == 0) {
        r = 0.333f; g = 1.000f; b = 1.000f;          // CGA light cyan
    } else if (!s.empty() && s[0] == '[') {
        r = 1.000f; g = 1.000f; b = 0.333f;          // CGA yellow
    } else {
        r = 0.800f; g = 0.800f; b = 0.800f;
    }
}

}  // namespace

void init() {
#if defined(__EMSCRIPTEN__)
    return;
#else
    if (g_capturing) return;

    // WAYLAND_DEBUG=1 turns stderr into a protocol firehose meant for a terminal and a
    // grep, not for a 400-line in-app ring. Capturing it would bury every app message
    // and push a lot of bytes through the per-frame drain for nothing, so stand aside
    // and let it go straight to the terminal.
    {
        const char* wdbg = getenv("WAYLAND_DEBUG");
        if (wdbg && *wdbg && *wdbg != '0') {
            std::printf("[console] WAYLAND_DEBUG set — stdout capture disabled, "
                        "read the terminal instead\n");
            return;
        }
    }

    int fds[2];
  #if defined(_WIN32)
    if (_pipe(fds, kPipeBytes, _O_BINARY) != 0) return;
  #else
    if (pipe(fds) != 0) return;   // the read end blocks: its own thread waits on it
    #if defined(F_SETPIPE_SZ)
    fcntl(fds[1], F_SETPIPE_SZ, kPipeBytes);   // Linux only; the default 64K is thin
    #endif
  #endif
    g_pipe_r = fds[0];
    g_pipe_w = fds[1];

  #if defined(_WIN32)
    g_orig_out = _dup(_fileno(stdout));
    g_orig_err = _dup(_fileno(stderr));
    _dup2(g_pipe_w, _fileno(stdout));
    _dup2(g_pipe_w, _fileno(stderr));
  #else
    g_orig_out = dup(STDOUT_FILENO);
    g_orig_err = dup(STDERR_FILENO);
    dup2(g_pipe_w, STDOUT_FILENO);
    dup2(g_pipe_w, STDERR_FILENO);
  #endif

    // stdout to a pipe is block-buffered by default, which would hold whole strokes
    // of output back until 4K accumulated. Line buffering is what makes the console
    // live, and it shrinks the crash-loss window to the current line.
  #if defined(_WIN32)
    // The MS CRT has no line buffering (_IOLBF means full) and rejects size 0 with
    // _IOLBF/_IOFBF through the invalid-parameter handler — a fail-fast at startup.
    // Unbuffered is the closest thing; the 1 MB pipe absorbs it.
    setvbuf(stdout, nullptr, _IONBF, 0);
  #else
    setvbuf(stdout, nullptr, _IOLBF, 0);
  #endif
    setvbuf(stderr, nullptr, _IONBF, 0);

    g_capturing = true;
    install_crash_drain();
    std::thread([] {
        static char rbuf[16384];
        for (;;) {
  #if defined(_WIN32)
            const int n = _read(g_pipe_r, rbuf, (unsigned)sizeof(rbuf));
            if (n <= 0) return;
            if (g_orig_out >= 0) { int w = _write(g_orig_out, rbuf, n); (void)w; }
  #else
            const ssize_t n = read(g_pipe_r, rbuf, sizeof(rbuf));
            if (n <= 0) return;   // every write end closed (shutdown)
            if (g_orig_out >= 0) { ssize_t w = write(g_orig_out, rbuf, (size_t)n); (void)w; }
  #endif
            std::lock_guard<std::mutex> lk(g_pend_mu);
            g_pending.append(rbuf, (size_t)n);
            if (g_pending.size() > (4u << 20)) g_pending.erase(0, g_pending.size() - (1u << 20));   // the overlay keeps 400 lines
        }
    }).detach();
    g_lines.reserve(kMaxLines);
    std::printf("[console] ~ toggles this overlay; PgUp/PgDn scroll\n");
#endif
}

void pump() {
#if defined(__EMSCRIPTEN__)
    return;
#else
    if (!g_capturing) return;
    std::string got;
    {
        std::lock_guard<std::mutex> lk(g_pend_mu);
        got.swap(g_pending);
    }
    if (!got.empty()) absorb(got.data(), got.size());
#endif
}

void toggle() {
    g_visible = !g_visible;
    if (g_visible) g_scroll = 0;
    g_sel_drag = false;   // a drag cannot outlive the panel it started on   // opening always shows the newest text
}

bool visible() { return g_visible; }

void scroll_lines(int delta) {
    if (!g_visible) return;
    g_scroll += delta;
    if (g_scroll < 0) g_scroll = 0;
    int max_back = (int)g_lines.size() - 1;
    if (max_back < 0) max_back = 0;
    if (g_scroll > max_back) g_scroll = max_back;
}

namespace {

bool sel_before(const SelPos& a, const SelPos& b) {
    return a.line < b.line || (a.line == b.line && a.col < b.col);
}

// The text position under a point, from the last draw's layout. Past the right edge
// of the text area means the end of the line, so a drag off the side takes it whole.
SelPos hit(float x, float y) {
    int row = (int)std::floor((y - g_pad) / g_line_h);
    if (row < 0) row = 0;
    if (row > g_rows - 1) row = g_rows - 1;
    int idx = g_first + row;
    const int last = (int)g_lines.size() - 1;
    if (idx > last) idx = last;
    if (idx < 0) idx = 0;
    const int len = g_lines.empty() ? 0 : (int)g_lines[(size_t)idx].size();
    int col = (int)std::lround((x - g_pad) / g_glyph_w);
    if (col < 0) col = 0;
    if (col >= g_max_chars || col > len) col = len;
    return {idx + g_dropped, col};
}

// The [c0, c1) columns of line `abs` that the selection covers; false if none.
bool sel_cols(long long abs, int len, int& c0, int& c1) {
    if (!g_sel_shown && !g_sel_drag) return false;
    SelPos lo = g_sel_a, hi = g_sel_b;
    if (sel_before(hi, lo)) std::swap(lo, hi);
    if (abs < lo.line || abs > hi.line) return false;
    c0 = (abs == lo.line) ? lo.col : 0;
    c1 = (abs == hi.line) ? hi.col : len;
    if (c0 > len) c0 = len;
    if (c1 > len) c1 = len;
    return c1 > c0 || (abs != hi.line);   // a middle line still shows its line break
}

std::string sel_text() {
    SelPos lo = g_sel_a, hi = g_sel_b;
    if (sel_before(hi, lo)) std::swap(lo, hi);
    std::string out;
    for (long long l = lo.line; l <= hi.line; l++) {
        const long long idx = l - g_dropped;
        if (idx < 0 || idx >= (long long)g_lines.size()) continue;
        const std::string& s = g_lines[(size_t)idx];
        int c0 = (l == lo.line) ? lo.col : 0;
        int c1 = (l == hi.line) ? hi.col : (int)s.size();
        if (c0 > (int)s.size()) c0 = (int)s.size();
        if (c1 > (int)s.size()) c1 = (int)s.size();
        if (c1 > c0) out.append(s, (size_t)c0, (size_t)(c1 - c0));
        if (l != hi.line) out += '\n';
    }
    return out;
}

}  // namespace

bool over(float x, float y) {
    (void)x;
    return g_visible && y >= 0.0f && y < g_panel_h;
}

void wheel(double yoff) {
    g_wheel_acc += yoff * 3.0;
    const int n = (int)g_wheel_acc;   // whole lines; the rest waits for the next event
    g_wheel_acc -= n;
    if (n) scroll_lines(n);
}

bool mouse_down(float x, float y) {
    if (!over(x, y)) { g_sel_shown = false; return false; }
    g_sel_shown = false;
    if (g_lines.empty()) return true;   // still ours: the click is on the panel
    g_sel_a = g_sel_b = hit(x, y);
    g_sel_drag = true;
    return true;
}

bool selecting() { return g_sel_drag; }

void mouse_move(float x, float y) {
    if (!g_sel_drag) return;
    // Dragging past the top or bottom edge walks the view, so a selection can be
    // longer than the panel.
    if (y < g_pad) scroll_lines(1);
    else if (y > g_panel_h - g_pad) scroll_lines(-1);
    g_sel_b = hit(x, y);
}

bool mouse_up(std::string& copied) {
    copied.clear();
    if (!g_sel_drag) return false;
    g_sel_drag = false;
    copied = sel_text();
    g_sel_shown = !copied.empty();
    return true;
}

void draw(TextOverlay& text, int win_w, int win_h) {
    if (!g_visible) return;

    const float scale   = 2.0f;
    const float glyph_w = 8.0f * scale;
    const float line_h  = 8.0f * scale + 2.0f;
    const float pad     = 8.0f;

    float panel_h = (float)win_h * 0.45f;
    if (panel_h < line_h * 4.0f) panel_h = line_h * 4.0f;

    text.draw_panel(0.0f, 0.0f, (float)win_w, panel_h, win_w, win_h,
                    0.0f, 0.0f, 0.0f, 0.82f);

    int rows = (int)((panel_h - pad * 2.0f) / line_h);
    if (rows < 1) rows = 1;
    int max_chars = (int)(((float)win_w - pad * 2.0f) / glyph_w);
    if (max_chars < 1) max_chars = 1;

    // Newest line sits at the bottom, so the eye lands on it without hunting.
    int last  = (int)g_lines.size() - 1 - g_scroll;
    int first = last - rows + 1;
    if (first < 0) first = 0;

    g_panel_h = panel_h; g_pad = pad; g_glyph_w = glyph_w; g_line_h = line_h;
    g_first = first; g_rows = rows; g_max_chars = max_chars;

    float y = pad;
    for (int i = first; i <= last; i++) {
        const std::string& src = g_lines[(size_t)i];
        int c0, c1;
        if (sel_cols(i + g_dropped, (int)src.size(), c0, c1)) {
            if (c0 > max_chars) c0 = max_chars;
            if (c1 > max_chars) c1 = max_chars;
            float w = (float)(c1 - c0) * glyph_w;
            if (w < glyph_w * 0.5f) w = glyph_w * 0.5f;
            text.draw_panel(pad + (float)c0 * glyph_w, y - 1.0f, w, line_h, win_w, win_h,
                            0.22f, 0.42f, 0.78f, 0.75f);
        }
        float r, g, b;
        line_color(src, r, g, b);
        if ((int)src.size() <= max_chars) {
            text.draw_text(src.c_str(), pad, y, scale, win_w, win_h, r, g, b, 1.0f);
        } else {
            std::string cut = src.substr(0, (size_t)max_chars);
            text.draw_text(cut.c_str(), pad, y, scale, win_w, win_h, r, g, b, 1.0f);
        }
        y += line_h;
    }

    // Only worth a status line when the view is not where the reader expects it.
    if (g_sel_shown && !g_sel_drag) {
        text.draw_text("-- copied to clipboard --", pad, panel_h - line_h, scale, win_w, win_h,
                       0.55f, 0.8f, 1.0f, 1.0f);
    } else if (g_scroll > 0) {
        char tag[64];
        std::snprintf(tag, sizeof(tag), "-- %d line(s) back --", g_scroll);
        text.draw_text(tag, pad, panel_h - line_h, scale, win_w, win_h,
                       1.0f, 1.0f, 0.333f, 1.0f);
    }
}

void shutdown() {
#if defined(__EMSCRIPTEN__)
    return;
#else
    if (!g_capturing) return;
    pump();
    if (!g_partial.empty()) { push_line(g_partial); g_partial.clear(); }
  #if defined(_WIN32)
    if (g_orig_out >= 0) _dup2(g_orig_out, _fileno(stdout));
    if (g_orig_err >= 0) _dup2(g_orig_err, _fileno(stderr));
    if (g_pipe_w >= 0) _close(g_pipe_w);
  #else
    if (g_orig_out >= 0) dup2(g_orig_out, STDOUT_FILENO);
    if (g_orig_err >= 0) dup2(g_orig_err, STDERR_FILENO);
    if (g_pipe_w >= 0) close(g_pipe_w);   // the reader thread sees end-of-file; the read end stays its
  #endif
    g_capturing = false;
    g_pipe_r = g_pipe_w = -1;
#endif
}

}  // namespace debug_console
