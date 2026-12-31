// Session recorder: see recorder.h. CHISEL_RECORDER (CMakeLists.txt: native Linux) builds the real one, with the
// GLFW / fopen calls routed through here by the linker (-Wl,--wrap=...); anywhere else it's the inert stubs at
// the end.
#include "recorder.h"

#ifndef GLFW_INCLUDE_NONE
#define GLFW_INCLUDE_NONE
#endif
#include <GLFW/glfw3.h>

#if defined(CHISEL_RECORDER)

#include "input.h"   // kSpecialProjects

#include <spawn.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <csignal>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <thread>

extern char** environ;

extern "C" {
void   __real_glfwPollEvents(void);
void   __real_glfwWaitEvents(void);
void   __real_glfwWaitEventsTimeout(double timeout);
double __real_glfwGetTime(void);
int    __real_glfwGetKey(GLFWwindow* w, int key);
int    __real_glfwGetMouseButton(GLFWwindow* w, int button);
void   __real_glfwGetCursorPos(GLFWwindow* w, double* x, double* y);
void   __real_glfwSetCursorPos(GLFWwindow* w, double x, double y);
int    __real_glfwGetWindowAttrib(GLFWwindow* w, int attrib);
GLFWcursorposfun   __real_glfwSetCursorPosCallback(GLFWwindow* w, GLFWcursorposfun cb);
GLFWmousebuttonfun __real_glfwSetMouseButtonCallback(GLFWwindow* w, GLFWmousebuttonfun cb);
GLFWscrollfun      __real_glfwSetScrollCallback(GLFWwindow* w, GLFWscrollfun cb);
GLFWkeyfun         __real_glfwSetKeyCallback(GLFWwindow* w, GLFWkeyfun cb);
GLFWcharfun        __real_glfwSetCharCallback(GLFWwindow* w, GLFWcharfun cb);
GLFWcursorenterfun __real_glfwSetCursorEnterCallback(GLFWwindow* w, GLFWcursorenterfun cb);
GLFWwindowfocusfun __real_glfwSetWindowFocusCallback(GLFWwindow* w, GLFWwindowfocusfun cb);
GLFWdropfun        __real_glfwSetDropCallback(GLFWwindow* w, GLFWdropfun cb);
FILE* __real_fopen(const char* path, const char* mode);
int   __real_rename(const char* from, const char* to);
int   __real_remove(const char* path);
}

namespace fs = std::filesystem;

namespace recorder {
namespace {

// ---- state -----------------------------------------------------------------------------------------------
bool g_avail = false;        // File menu items shown (special projects on)
bool g_capture = false;      // input kept since launch
bool g_recording = false;    // between Record and Stop
bool g_replay = false;       // feeding recorded input
bool g_replay_proc = false;  // this process is a replay (writes stay blocked after it ends)
bool g_just_finished = false;
std::thread::id g_main;
GLFWwindow* g_win = nullptr;
long g_iv = 0;               // poll intervals so far: interval i runs from the i-th poll to the next

// capture
std::string g_log;                                   // everything since launch, the body of replay.txt
std::vector<std::string> g_argv;
std::vector<std::string> g_env;                      // NAME=VALUE, CHISEL_* only
std::string g_ini; bool g_have_ini = false;
std::string g_cache;                                 // copies of opened files, until Stop
std::vector<std::pair<std::string, std::string>> g_files;   // (path opened, copy's name)
std::vector<std::string> g_results;                  // result() copies, by name in g_cache
std::string g_folder;                                // the recording being made (set at Record)
long g_mark_iv = -1;
bool g_win_logged = false;
long g_zv = -1, g_zt = -1, g_zm = -1; int g_zl = -1;

// program-visible callbacks (what GLFW would call); the real ones are always the trampolines below
GLFWcursorposfun   top_pos = nullptr;
GLFWmousebuttonfun top_btn = nullptr;
GLFWscrollfun      top_scroll = nullptr;
GLFWkeyfun         top_key = nullptr;
GLFWcharfun        top_char = nullptr;
GLFWcursorenterfun top_enter = nullptr;
GLFWwindowfocusfun top_focus = nullptr;
GLFWdropfun        top_drop = nullptr;

bool on_main() { return std::this_thread::get_id() == g_main; }

std::string esc(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '\\') o += "\\\\";
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else o += c;
    }
    return o;
}
std::string unesc(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char n = s[++i];
            o += n == 'n' ? '\n' : n == 'r' ? '\r' : n;
        } else o += s[i];
    }
    return o;
}

void L(const char* fmt, ...) {
    char buf[512];
    va_list ap; va_start(ap, fmt);
    const int n = std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0) g_log.append(buf, size_t(std::min(n, int(sizeof buf) - 1)));
    g_log += '\n';
}
bool cap() { return g_capture && on_main(); }

std::string home_dir(const char* xdg, const char* fallback) {
    const char* x = std::getenv(xdg);
    if (x && *x) return x;
    const char* h = std::getenv("HOME");
    return h && *h ? std::string(h) + fallback : std::string();
}
std::string recordings_dir() {
    const std::string d = home_dir("XDG_DATA_HOME", "/.local/share");
    return d.empty() ? d : d + "/chisel/recordings";
}

// ---- replay data -----------------------------------------------------------------------------------------
struct Ev {
    long iv; bool pen;     // pen: fed at Tablet::poll (tablet.cpp's own events), else at glfwPollEvents
    char kind;             // c b s k u e f d
    double a = 0, b = 0;
    int i0 = 0, i1 = 0, i2 = 0, i3 = 0;
    std::vector<std::string> paths;
};
struct Queue { std::vector<long> iv; std::vector<double> v; size_t pos = 0; long miss = 0; };
struct SQueue { std::vector<long> iv; std::vector<std::vector<std::string>> v; size_t pos = 0; long miss = 0; };
std::string g_rdir, g_rout;
std::set<std::string> g_written;   // a replay: paths it skipped writing (the session wrote them then)
std::vector<Ev> g_evs; size_t g_ev_pos = 0, g_pen_pos = 0;
std::map<std::string, Queue> g_vq;
std::map<std::string, SQueue> g_sq;
std::vector<std::pair<std::string, std::string>> g_rfiles;   // (path opened, copy)
size_t g_rfile_k = 0;
struct RQueue { std::vector<std::string> v; size_t pos = 0; };
std::map<std::string, RQueue> g_rres;               // result(): the recorded copies, in order, per name
struct Z { long iv; long v, t; int l; long m; };
std::vector<Z> g_z; size_t g_zi = 0; bool g_diverged = false; long g_rzv = -1, g_rzt = -1, g_rzm = -1; int g_rzl = -1;
long g_end_iv = 0;
int g_rw = 0, g_rh = 0, g_rmax = 0;
std::vector<std::string> g_rargv; std::vector<char*> g_rargv_p;
std::vector<double> g_iv_time;                       // the clock at each interval's first reading
bool g_pace = false, g_pace_all = false; double g_pace_real0 = -1, g_pace_rec0 = 0;   // PACE=1 from Record on, PACE=2 from launch
std::string g_save_path; bool g_quit = false;
// CHISEL_REPLAY_VIDEO=<file.mp4>: the replay's frames from Record on, at 30 fps of recorded time, piped to ffmpeg
std::string g_vid_path; FILE* g_vid = nullptr; double g_vid_next = -1; int g_vid_w = 0, g_vid_h = 0;
long g_vid_frames = 0; bool g_vid_failed = false;
bool g_vid_all = false;   // CHISEL_REPLAY_VIDEO_ALL=1: from launch, not from the Record mark (Record pressed only to save)
// CHISEL_REPLAY_VIDEO_PRESSES=<s>: only the time around a held mouse button or pen, this much either side
double g_vid_pad = -1;
std::vector<std::pair<double, double>> g_vid_spans; size_t g_vid_span = 0;
// CHISEL_REPLAY_VIDEO_SPEED=<n>: a finished n-times-speed video at 60 fps, black bars up to 1920x1080. Only the
// frames it shows are read back.
double g_vid_step = 1.0 / 30; int g_vid_fps = 30;   // recorded seconds per video frame
// fallback state when a read runs past what was recorded
double g_last_t = 0;
double g_cx = 0, g_cy = 0;
int g_keys[GLFW_KEY_LAST + 1] = {};
int g_btns[GLFW_MOUSE_BUTTON_LAST + 1] = {};

bool take(Queue& q, double& out) {
    while (q.pos < q.v.size() && q.iv[q.pos] < g_iv) ++q.pos;
    if (q.pos < q.v.size() && q.iv[q.pos] == g_iv) { out = q.v[q.pos++]; return true; }
    ++q.miss;
    return false;
}

bool load(const std::string& dir) {
    std::ifstream f(dir + "/replay.txt");
    if (!f) { std::printf("[replay] no %s/replay.txt\n", dir.c_str()); return false; }
    std::string line;
    if (!std::getline(f, line) || line.rfind("CHISEL-REPLAY 1", 0) != 0) { std::printf("[replay] %s: not a recording\n", dir.c_str()); return false; }
    long iv = 0;
    std::string sname; int s_left = 0; std::vector<std::string> sacc;
    Ev* pending_drop = nullptr; int drop_left = 0;
    double first_t = -1;
    g_iv_time.assign(1, 0.0);
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        if (s_left > 0) {   // a strings block's lines
            if (line.size() >= 2 && line[0] == 's' && line[1] == ' ') sacc.push_back(unesc(line.substr(2)));
            if (--s_left == 0) { auto& q = g_sq[sname]; q.iv.push_back(iv); q.v.push_back(sacc); sacc.clear(); }
            continue;
        }
        if (drop_left > 0) {
            if (line.rfind("dp ", 0) == 0) pending_drop->paths.push_back(unesc(line.substr(3)));
            --drop_left;
            continue;
        }
        bool pen = false;
        std::string l = line;
        if (l[0] == '@') { pen = true; l = l.substr(1); }
        std::istringstream s(l);
        std::string k; s >> k;
        if (k == "p") { ++iv; g_iv_time.push_back(g_iv_time.back()); first_t = -1; }
        else if (k == "t") {
            double v; s >> v;
            auto& q = g_vq["t"]; q.iv.push_back(iv); q.v.push_back(v);
            if (first_t < 0) { first_t = v; g_iv_time[size_t(iv)] = v; }
        }
        else if (k == "v") { std::string n; double v; s >> n >> v; auto& q = g_vq[n]; q.iv.push_back(iv); q.v.push_back(v); }
        else if (k == "S") { s >> sname >> s_left; if (s_left == 0) { auto& q = g_sq[sname]; q.iv.push_back(iv); q.v.push_back({}); } }
        else if (k == "c" || k == "s") { Ev e{ iv, pen, k[0] }; s >> e.a >> e.b; g_evs.push_back(e); }
        else if (k == "b") { Ev e{ iv, pen, 'b' }; s >> e.i0 >> e.i1 >> e.i2; g_evs.push_back(e); }
        else if (k == "k") { Ev e{ iv, pen, 'k' }; s >> e.i0 >> e.i1 >> e.i2 >> e.i3; g_evs.push_back(e); }
        else if (k == "u" || k == "e" || k == "f") { Ev e{ iv, pen, k[0] }; s >> e.i0; g_evs.push_back(e); }
        else if (k == "d") { Ev e{ iv, pen, 'd' }; s >> drop_left; g_evs.push_back(e); pending_drop = &g_evs.back(); }
        else if (k == "o") {
            int n; s >> n; std::string rest; std::getline(s, rest);
            if (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
            const size_t tab = rest.find('\t');
            const std::string orig = unesc(rest.substr(0, tab)), copy = tab == std::string::npos ? "" : unesc(rest.substr(tab + 1));
            g_rfiles.push_back({ orig, copy.empty() || copy == "-" ? orig : dir + "/files/" + copy });
        }
        else if (k == "r") {   // r <name> <copy>: a result() kept by the session
            std::string n, rest; s >> n; std::getline(s, rest);
            if (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
            g_rres[n].v.push_back(dir + "/files/" + unesc(rest));
        }
        else if (k == "z") { Z z{ iv, 0, 0, 0, 0 }; s >> z.v >> z.t >> z.l >> z.m; g_z.push_back(z); }
        else if (k == "W") { int fw, fh; s >> g_rw >> g_rh >> fw >> fh >> g_rmax; }
        else if (k == "M") g_mark_iv = iv;
        else if (k == "E") g_end_iv = iv;
        else if (k == "A") { std::string rest; std::getline(s, rest); g_rargv.push_back(unesc(rest.size() ? rest.substr(1) : rest)); }
        else if (k == "N") {
            std::string rest; std::getline(s, rest); rest = unesc(rest.size() ? rest.substr(1) : rest);
            const size_t eq = rest.find('=');
            if (eq != std::string::npos) g_env.push_back(rest);
        }
        else if (k == "I") { std::string rest; std::getline(s, rest); g_ini = unesc(rest.size() ? rest.substr(1) : rest); g_have_ini = true; }
    }
    if (!g_end_iv) g_end_iv = iv;
    if (g_vid_pad >= 0) {
        std::map<int, double> held;
        for (const Ev& e : g_evs) {
            if (e.kind != 'b' || size_t(e.iv) >= g_iv_time.size()) continue;
            const double t = g_iv_time[size_t(e.iv)];
            if (e.i1 != GLFW_RELEASE) held.emplace(e.i0, t);
            else if (auto h = held.find(e.i0); h != held.end()) { g_vid_spans.push_back({ h->second - g_vid_pad, t + g_vid_pad }); held.erase(h); }
        }
        std::sort(g_vid_spans.begin(), g_vid_spans.end());
        for (size_t i = 1; i < g_vid_spans.size(); ++i)   // one that lasts past the next: that one ends no sooner
            g_vid_spans[i].second = std::max(g_vid_spans[i].second, g_vid_spans[i - 1].second);
    }
    std::printf("[replay] %s: %ld frames (Record pressed at %ld), %zu events, %zu files opened, %zu scene changes to check\n",
                dir.c_str(), g_end_iv, g_mark_iv, g_evs.size(), g_rfiles.size(), g_z.size());
    return true;
}

void dispatch(bool pen) {
    size_t& pos = pen ? g_pen_pos : g_ev_pos;
    while (pos < g_evs.size() && g_evs[pos].iv < g_iv) ++pos;
    size_t i = pos;
    for (; i < g_evs.size() && g_evs[i].iv == g_iv; ++i) {
        const Ev& e = g_evs[i];
        if (e.pen != pen) continue;
        GLFWwindow* w = g_win;
        switch (e.kind) {
            case 'c': g_cx = e.a; g_cy = e.b; if (top_pos) top_pos(w, e.a, e.b); break;
            case 'b': if (e.i0 >= 0 && e.i0 <= GLFW_MOUSE_BUTTON_LAST) g_btns[e.i0] = e.i1 != GLFW_RELEASE;
                      if (top_btn) top_btn(w, e.i0, e.i1, e.i2); break;
            case 's': if (top_scroll) top_scroll(w, e.a, e.b); break;
            case 'k': if (e.i0 >= 0 && e.i0 <= GLFW_KEY_LAST) g_keys[e.i0] = e.i2 != GLFW_RELEASE;
                      if (top_key) top_key(w, e.i0, e.i1, e.i2, e.i3); break;
            case 'u': if (top_char) top_char(w, (unsigned)e.i0); break;
            case 'e': if (top_enter) top_enter(w, e.i0); break;
            case 'f': if (top_focus) top_focus(w, e.i0); break;
            case 'd': {
                std::vector<const char*> p;
                for (const auto& s : e.paths) p.push_back(s.c_str());
                if (top_drop) top_drop(w, int(p.size()), p.data());
                break;
            }
        }
    }
    pos = i;
}

void finish() {
    g_replay = false;
    g_just_finished = true;
    if (g_vid) {
        const int rc = pclose(g_vid); g_vid = nullptr;
        std::printf("[replay] video: %ld frames (%.0f s at %d fps) -> %s%s\n", g_vid_frames, double(g_vid_frames) / g_vid_fps, g_vid_fps,
                    g_vid_path.c_str(), rc == 0 ? "" : " (ffmpeg reported an error)");
    }
    long miss = 0;
    std::string misses;
    for (auto& kv : g_vq) if (kv.second.miss) { miss += kv.second.miss; misses += " " + kv.first + "=" + std::to_string(kv.second.miss); }
    std::printf("[replay] done after %ld frames: %zu of %zu scene changes matched%s; %ld reads past the recording%s%s\n",
                g_iv, g_zi, g_z.size(), g_diverged ? " (DIVERGED, see above)" : "", miss, misses.empty() ? "" : " (", misses.empty() ? "" : (misses + " )").c_str());
    std::printf("[replay] the window takes live input from here\n");
    std::fflush(stdout);
}

// a poll: the next interval starts; a replay feeds its events
void boundary() {
    if (!on_main()) return;
    g_just_finished = false;
    ++g_iv;
    if (g_capture) {
        if (!g_win_logged && g_win) {
            int w, h, fw, fh;
            glfwGetWindowSize(g_win, &w, &h); glfwGetFramebufferSize(g_win, &fw, &fh);
            L("W %d %d %d %d %d", w, h, fw, fh, __real_glfwGetWindowAttrib(g_win, GLFW_MAXIMIZED));
            g_win_logged = true;
        }
        g_log += "p\n";
    }
    if (g_replay) {
        if (g_iv > g_end_iv) { finish(); return; }
        if (g_pace && (g_pace_all || (g_mark_iv >= 0 && g_iv >= g_mark_iv)) && size_t(g_iv) < g_iv_time.size()) {
            const double rec = g_iv_time[size_t(g_iv)];
            if (g_pace_real0 < 0) { g_pace_real0 = __real_glfwGetTime(); g_pace_rec0 = rec; }
            const double wait = (rec - g_pace_rec0) - (__real_glfwGetTime() - g_pace_real0);
            if (wait > 0.0005) std::this_thread::sleep_for(std::chrono::duration<double>(std::min(wait, 2.0)));
        }
    }
}

// ---- trampolines: what GLFW really calls --------------------------------------------------------------------
// Live input waits while a replay runs (it would land between recorded events).
void tr_pos(GLFWwindow* w, double x, double y) {
    if (g_replay) return;
    if (cap()) L("c %.17g %.17g", x, y);
    if (top_pos) top_pos(w, x, y);
}
void tr_btn(GLFWwindow* w, int b, int a, int m) {
    if (g_replay) return;
    if (cap()) L("b %d %d %d", b, a, m);
    if (top_btn) top_btn(w, b, a, m);
}
void tr_scroll(GLFWwindow* w, double x, double y) {
    if (g_replay) return;
    if (cap()) L("s %.17g %.17g", x, y);
    if (top_scroll) top_scroll(w, x, y);
}
void tr_key(GLFWwindow* w, int k, int sc, int a, int m) {
    if (g_replay) return;
    if (cap()) L("k %d %d %d %d", k, sc, a, m);
    if (top_key) top_key(w, k, sc, a, m);
}
void tr_char(GLFWwindow* w, unsigned c) {
    if (g_replay) return;
    if (cap()) L("u %u", c);
    if (top_char) top_char(w, c);
}
void tr_enter(GLFWwindow* w, int e) {
    if (g_replay) return;
    if (cap()) L("e %d", e);
    if (top_enter) top_enter(w, e);
}
void tr_focus(GLFWwindow* w, int f) {
    if (g_replay) return;
    if (cap()) L("f %d", f);
    if (top_focus) top_focus(w, f);
}
void tr_drop(GLFWwindow* w, int n, const char** p) {
    if (g_replay) return;
    if (cap()) { L("d %d", n); for (int i = 0; i < n; ++i) g_log += "dp " + esc(p[i]) + "\n"; }
    if (top_drop) top_drop(w, n, p);
}

void cleanup_cache() {
    if (g_cache.empty()) return;
    std::error_code ec;
    fs::remove_all(g_cache, ec);
}

}  // namespace

// ---- public ------------------------------------------------------------------------------------------------
// A replay shows the menu items too (a recording always had them): same rows, so a recorded click lands on the
// same one. There they do nothing: start() has nothing captured, play_last() refuses.
bool available() { return g_avail || g_replay_proc; }
bool recording() { return g_recording; }
bool replaying() { return g_replay; }

void init(int& argc, char**& argv) {
    g_main = std::this_thread::get_id();
    const char* rp = std::getenv("CHISEL_REPLAY");
    if (rp && *rp) {
        g_rdir = rp;
        while (g_rdir.size() > 1 && g_rdir.back() == '/') g_rdir.pop_back();
        if (const char* pr = std::getenv("CHISEL_REPLAY_VIDEO_PRESSES")) g_vid_pad = std::max(0.0, std::atof(pr));   // load() uses it
        if (load(g_rdir)) {
            g_replay = g_replay_proc = true;
            g_rout = g_rdir + "/replay-out";
            std::error_code ec; fs::create_directories(g_rout, ec);
            g_pace_all = std::getenv("CHISEL_REPLAY_PACE") && std::getenv("CHISEL_REPLAY_PACE")[0] == '2';
            g_pace = g_pace_all || (std::getenv("CHISEL_REPLAY_PACE") && std::getenv("CHISEL_REPLAY_PACE")[0] == '1');
            if (const char* sp = std::getenv("CHISEL_REPLAY_SAVE")) g_save_path = sp;
            g_quit = std::getenv("CHISEL_REPLAY_QUIT") && std::getenv("CHISEL_REPLAY_QUIT")[0] == '1';
            if (const char* vp = std::getenv("CHISEL_REPLAY_VIDEO")) g_vid_path = vp;
            if (const char* va = std::getenv("CHISEL_REPLAY_VIDEO_ALL")) g_vid_all = std::atoi(va) != 0;
            if (const char* vs = std::getenv("CHISEL_REPLAY_VIDEO_SPEED"); vs && std::atof(vs) > 0) { g_vid_fps = 60; g_vid_step = std::atof(vs) / 60; }
            // the recorded environment: CHISEL_* as it was (the replay's own switches stay)
            std::vector<std::string> drop;
            for (char** e = environ; *e; ++e) {
                const std::string kv = *e;
                if (kv.rfind("CHISEL_", 0) != 0 || kv.rfind("CHISEL_REPLAY", 0) == 0) continue;
                drop.push_back(kv.substr(0, kv.find('=')));
            }
            for (const auto& n : drop) unsetenv(n.c_str());
            for (const auto& kv : g_env) {
                const size_t eq = kv.find('=');
                if (kv.rfind("CHISEL_REPLAY", 0) != 0) setenv(kv.substr(0, eq).c_str(), kv.substr(eq + 1).c_str(), 1);
            }
            // CHISEL_REPLAY_SET="NAME=value,NAME=value": the same session with a dev switch flipped (an A/B on the
            // user's own strokes). The scene goes elsewhere from there on, so a DIVERGED line is expected.
            if (const char* set = std::getenv("CHISEL_REPLAY_SET")) {
                std::stringstream ss(set);
                std::string kv;
                while (std::getline(ss, kv, ',')) {
                    const size_t eq = kv.find('=');
                    if (eq == std::string::npos || eq == 0) continue;
                    setenv(kv.substr(0, eq).c_str(), kv.substr(eq + 1).c_str(), 1);
                    std::printf("[replay] switch set: %s\n", kv.c_str());
                }
            }
            if (!g_rargv.empty()) {
                for (auto& a : g_rargv) g_rargv_p.push_back(a.data());
                g_rargv_p.push_back(nullptr);
                argc = int(g_rargv.size()); argv = g_rargv_p.data();
            }
            return;
        }
        std::printf("[replay] could not load %s: running normally\n", rp);
    }
    g_avail = kSpecialProjects || (std::getenv("CHISEL_SPECIAL") && std::getenv("CHISEL_SPECIAL")[0] == '1');
    g_capture = g_avail;
    if (!g_capture) return;
    for (int i = 0; i < argc; ++i) g_argv.push_back(argv[i]);
    for (char** e = environ; *e; ++e) if (std::strncmp(*e, "CHISEL_", 7) == 0) g_env.push_back(*e);
    const std::string c = home_dir("XDG_CACHE_HOME", "/.cache");
    if (!c.empty()) {
        // copies of opened files wait here until Stop; a crashed session's leftovers go at the next launch
        std::error_code ec;
        const std::string base = c + "/chisel";
        if (fs::is_directory(base, ec))
            for (const auto& e : fs::directory_iterator(base, ec)) {
                const std::string n = e.path().filename().string();
                if (n.rfind("rec-", 0) != 0) continue;
                const long pid = std::atol(n.c_str() + 4);
                if (pid > 0 && kill(pid_t(pid), 0) != 0) fs::remove_all(e.path(), ec);
            }
        g_cache = base + "/rec-" + std::to_string(getpid());
        fs::create_directories(g_cache, ec);
        std::atexit(cleanup_cache);
    }
}

void window_created(GLFWwindow* w) {
    g_win = w;
    if (!g_replay) return;
    glfwSetWindowTitle(w, "Chisel Weasel - REPLAY");
    // The size first, then maximized if it was: with no window manager (a hidden X display) maximize does nothing.
    if (g_rw > 0 && g_rh > 0) glfwSetWindowSize(w, g_rw, g_rh);
    if (g_rmax) glfwMaximizeWindow(w);
    // the compositor answers in its own time: give it a moment, then say whether it matches
    int cw = 0, ch = 0;
    for (int i = 0; i < 50; ++i) {
        __real_glfwPollEvents();
        glfwGetWindowSize(w, &cw, &ch);
        if (cw == g_rw && ch == g_rh) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if (cw != g_rw || ch != g_rh)
        std::printf("[replay] WARNING: window is %dx%d, the recording's was %dx%d: clicks on the UI may land elsewhere\n",
                    cw, ch, g_rw, g_rh);
    else std::printf("[replay] window %dx%d, as recorded\n", cw, ch);
}

std::string imgui_ini(const std::string& path) {
    if (g_replay_proc) {
        const std::string p = g_rout + "/imgui.ini";
        if (FILE* f = __real_fopen(p.c_str(), "wb")) { if (g_have_ini) std::fwrite(g_ini.data(), 1, g_ini.size(), f); std::fclose(f); }
        return p;
    }
    if (g_capture) {
        std::ifstream f(path, std::ios::binary);
        if (f) { std::stringstream ss; ss << f.rdbuf(); g_ini = ss.str(); g_have_ini = true; }
    }
    return path;
}

namespace {
// replay.txt and the opened files' copies into the recording's folder. Also run from a crash, best effort.
bool write_recording(const char* why) {
    std::error_code ec;
    fs::create_directories(g_folder + "/files", ec);
    std::string head = "CHISEL-REPLAY 1\n";
#ifdef CHISEL_VERSION
    head += std::string("# build ") + CHISEL_VERSION + "\n";
#endif
    if (why) head += std::string("# ended by ") + why + "\n";
    for (const auto& a : g_argv) head += "A " + esc(a) + "\n";
    for (const auto& e : g_env) head += "N " + esc(e) + "\n";
    if (g_have_ini) head += "I " + esc(g_ini) + "\n";
    FILE* f = __real_fopen((g_folder + "/replay.txt").c_str(), "wb");
    if (!f) return false;
    std::fwrite(head.data(), 1, head.size(), f);
    std::fwrite(g_log.data(), 1, g_log.size(), f);
    std::fputs("E\n", f);
    std::fclose(f);
    for (const auto& pf : g_files) {
        if (pf.second == "-") continue;
        const fs::path to = g_folder + "/files/" + pf.second;
        fs::create_directories(to.parent_path(), ec);
        fs::copy_file(g_cache + "/" + pf.second, to, fs::copy_options::overwrite_existing, ec);
    }
    for (const auto& r : g_results) {   // a result the caller chose not to write is simply missing: the replay recomputes it
        const fs::path to = g_folder + "/files/" + r;
        fs::create_directories(to.parent_path(), ec);
        fs::copy_file(g_cache + "/" + r, to, fs::copy_options::overwrite_existing, ec);
    }
    return true;
}

// A crash mid-recording is exactly what the recording is for: write it out before dying.
using SigFn = void (*)(int);
SigFn g_prev_sig[32] = {};
void on_fatal(int sig) {
    std::signal(sig, SIG_DFL);
    if (g_recording) {
        g_recording = false;
        const bool ok = write_recording(sig == SIGSEGV ? "a crash (SIGSEGV)" : sig == SIGABRT ? "a crash (abort)" : "a crash");
        std::fprintf(stderr, "[recorder] crashed while recording: %s %s\n", ok ? "saved to" : "could not save", g_folder.c_str());
    }
    if (sig < 32 && g_prev_sig[sig] && g_prev_sig[sig] != SIG_DFL && g_prev_sig[sig] != SIG_IGN && g_prev_sig[sig] != SIG_ERR)
        g_prev_sig[sig](sig);
    std::raise(sig);
}
}  // namespace

void start() {
    if (!g_capture || g_recording) return;
    const std::string root = recordings_dir();
    if (root.empty()) return;
    char stamp[64];
    const std::time_t t = std::time(nullptr);
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d_%H%M%S", std::localtime(&t));
    g_folder = root + "/" + stamp;
    std::error_code ec;
    fs::create_directories(g_folder, ec);
    g_mark_iv = g_iv;
    g_log += "M\n";
    g_recording = true;
    for (int sig : { SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL }) {
        const SigFn prev = std::signal(sig, on_fatal);
        if (prev != on_fatal) g_prev_sig[sig] = prev;
    }
    if (g_win) glfwSetWindowTitle(g_win, "Chisel Weasel - RECORDING");
    std::printf("[recorder] recording (frame %ld) -> %s\n", g_iv, g_folder.c_str());
}

std::string end_scene_path() { return g_recording ? g_folder + "/end.chisel" : std::string(); }

bool stop(std::string& msg) {
    if (!g_recording) { msg = "Not recording"; return false; }
    g_recording = false;
    if (g_win) glfwSetWindowTitle(g_win, "Chisel Weasel");
    if (!write_recording(nullptr)) { msg = "Could not write " + g_folder + "/replay.txt"; return false; }
    std::printf("[recorder] stopped at frame %ld: %s (%zu KB of input, %zu files)\n", g_iv, g_folder.c_str(), g_log.size() / 1024, g_files.size());
    msg = g_folder;
    return true;
}

bool have_recordings() {
    std::error_code ec;
    const std::string root = recordings_dir();
    if (root.empty() || !fs::is_directory(root, ec)) return false;
    for (const auto& e : fs::directory_iterator(root, ec)) if (fs::exists(e.path() / "replay.txt", ec)) return true;
    return false;
}

bool play_last(std::string& msg) {
    if (g_replay_proc) { msg = "Not from inside a replay"; return false; }
    std::error_code ec;
    const std::string root = recordings_dir();
    std::string best;
    if (!root.empty() && fs::is_directory(root, ec))
        for (const auto& e : fs::directory_iterator(root, ec))
            if (fs::exists(e.path() / "replay.txt", ec) && e.path().string() > best) best = e.path().string();
    if (best.empty()) { msg = "No recordings yet"; return false; }
    std::vector<std::string> env;
    for (char** e = environ; *e; ++e) env.push_back(*e);
    env.push_back("CHISEL_REPLAY=" + best);
    env.push_back("CHISEL_REPLAY_PACE=1");
    std::vector<char*> envp; for (auto& s : env) envp.push_back(s.data()); envp.push_back(nullptr);
    std::string exe = "/proc/self/exe";
    char* args[] = { exe.data(), nullptr };
    fs::create_directories(best + "/replay-out", ec);
    const std::string log = best + "/replay-out/replay.log";
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    posix_spawn_file_actions_adddup2(&fa, 1, 2);
    pid_t pid;
    const int r = posix_spawn(&pid, exe.c_str(), &fa, nullptr, args, envp.data());
    posix_spawn_file_actions_destroy(&fa);
    if (r != 0) { msg = "Could not start the replay"; return false; }
    msg = best;
    return true;
}

std::string file_in(const std::string& path) {
    if (!on_main()) return path;
    if (g_replay_proc) {
        if (g_rfile_k < g_rfiles.size()) {
            const std::string p = g_rfiles[g_rfile_k++].second;
            std::printf("[replay] open %s (recorded: %s)\n", p.c_str(), g_rfiles[g_rfile_k - 1].first.c_str());
            return p;
        }
        return path;
    }
    if (!g_capture) return path;
    std::string name = "-";
    if (!g_cache.empty()) {
        const size_t s = path.find_last_of('/');
        name = std::to_string(g_files.size()) + "/" + (s == std::string::npos ? path : path.substr(s + 1));
        std::error_code ec;
        fs::create_directories(g_cache + "/" + std::to_string(g_files.size()), ec);
        if (!fs::copy_file(path, g_cache + "/" + name, fs::copy_options::overwrite_existing, ec)) name = "-";
    }
    g_files.push_back({ path, name });
    L("o %zu %s\t%s", g_files.size() - 1, esc(path).c_str(), esc(name).c_str());
    return path;
}

bool may_write(const char* path) {
    if (!g_replay_proc || !path) return true;
    const std::string p = path;
    if (p.rfind(g_rout + "/", 0) == 0 || (!g_save_path.empty() && p == g_save_path) || p == "/dev/null") return true;
    std::printf("[replay] write skipped: %s\n", path);
    g_written.insert(fs::path(p).lexically_normal().string());   // from here on, file_seen() counts it as there
    return false;
}

// The session's start on the wall clock: the folder is named for the moment Record was pressed, less the
// recorded clock at that frame. 0 = can't tell (a renamed folder): the replay then sees the disk as it is.
static double launch_wall() {
    static double w = -1;
    if (w >= 0) return w;
    w = 0;
    const std::string name = fs::path(g_rdir).filename().string();
    int Y, Mo, D, h, mi, s;
    if (g_mark_iv >= 0 && size_t(g_mark_iv) < g_iv_time.size()
        && std::sscanf(name.c_str(), "%4d-%2d-%2d_%2d%2d%2d", &Y, &Mo, &D, &h, &mi, &s) == 6) {
        std::tm tm{};
        tm.tm_year = Y - 1900; tm.tm_mon = Mo - 1; tm.tm_mday = D; tm.tm_hour = h; tm.tm_min = mi; tm.tm_sec = s;
        tm.tm_isdst = -1;
        w = double(std::mktime(&tm)) - g_iv_time[size_t(g_mark_iv)];
    }
    return w;
}

bool file_seen(const std::string& path) {
    if (!g_replay_proc || path.empty()) return true;
    const std::string p = fs::path(path).lexically_normal().string();
    if (p.rfind(g_rdir + "/", 0) == 0 || g_written.count(p)) return true;   // the recording's own copies; saved by now
    const double lw = launch_wall();
    struct statx sx;
    if (lw <= 0 || statx(AT_FDCWD, p.c_str(), 0, STATX_BTIME | STATX_MTIME, &sx) != 0) return true;
    // Made after the session started (born, not modified: a save writes over a file in place, so an old file
    // overwritten since keeps its birth time; without one, the last change stands in).
    const statx_timestamp& t = (sx.stx_mask & STATX_BTIME) ? sx.stx_btime : sx.stx_mtime;
    return double(t.tv_sec) + t.tv_nsec * 1e-9 < lw;
}

double value(const char* name, double v) {
    if (!on_main()) return v;
    if (g_replay) { double r; return take(g_vq[name], r) ? r : v; }
    if (g_capture) L("v %s %.17g", name, v);
    return v;
}

void strings(const char* name, std::vector<std::string>& v) {
    if (!on_main()) return;
    if (g_replay) {
        auto& q = g_sq[name];
        while (q.pos < q.v.size() && q.iv[q.pos] < g_iv) ++q.pos;
        if (q.pos < q.v.size() && q.iv[q.pos] == g_iv) v = q.v[q.pos++];
        else ++q.miss;
        return;
    }
    if (!g_capture) return;
    L("S %s %zu", name, v.size());
    for (const auto& s : v) g_log += "s " + esc(s) + "\n";
}

bool job_done(const char* name, const std::atomic<bool>& done) {
    if (!on_main()) return done.load();
    if (g_replay) {
        double r;
        Queue& q = g_vq[name];
        // A frame the session slept through: not yet, if the recording still has it finishing later.
        if (!take(q, r)) return q.pos >= q.v.size() && done.load();
        if (r == 0.0) return false;
        const double t0 = __real_glfwGetTime();
        double said = t0;
        while (!done.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            const double now = __real_glfwGetTime();
            if (now - said > 10.0) { said = now; std::printf("[replay] waiting for %s (%.0f s)\n", name, now - t0); std::fflush(stdout); }
        }
        return true;
    }
    const bool d = done.load();
    if (cap()) L("v %s %d", name, d ? 1 : 0);
    return d;
}

bool job_ready(const char* name, const std::atomic<bool>& done) {
    if (!g_replay || !on_main()) return done.load();
    Queue& q = g_vq[name];
    while (q.pos < q.v.size() && q.iv[q.pos] < g_iv) ++q.pos;
    if (q.pos >= q.v.size()) return done.load();
    return q.iv[q.pos] == g_iv && q.v[q.pos] != 0.0;
}

std::string result(const char* name, bool& replayed) {
    replayed = false;
    if (!on_main()) return std::string();
    if (g_replay) {
        auto& q = g_rres[name];
        if (q.pos >= q.v.size()) return std::string();
        replayed = true;
        std::printf("[replay] %s: the recorded result %s\n", name, q.v[q.pos].c_str());
        return q.v[q.pos++];
    }
    if (!g_capture || g_cache.empty() || g_replay_proc) return std::string();
    const std::string copy = "r/" + std::to_string(g_results.size()) + "-" + name + ".chisel";
    std::error_code ec;
    fs::create_directories(g_cache + "/r", ec);
    g_results.push_back(copy);
    L("r %s %s", name, esc(copy).c_str());
    return g_cache + "/" + copy;
}

void frame_state(long verts, long tris, int level, long edits) {
    if (!on_main()) return;
    if (g_replay) {
        if (verts == g_rzv && tris == g_rzt && level == g_rzl && edits == g_rzm) return;
        g_rzv = verts; g_rzt = tris; g_rzl = level; g_rzm = edits;
        if (g_diverged) return;
        if (g_zi >= g_z.size()) {
            g_diverged = true;
            std::printf("[replay] DIVERGED at frame %ld: the scene changed to %ld verts %ld tris L%d edit %ld; "
                        "the recording had no more changes\n", g_iv, verts, tris, level, edits);
            return;
        }
        const Z& z = g_z[g_zi];
        if (z.v == verts && z.t == tris && z.l == level && z.m == edits) {
            if (z.iv != g_iv && std::labs(z.iv - g_iv) > 2)
                std::printf("[replay] note: change %zu came at frame %ld, recorded at %ld\n", g_zi, g_iv, z.iv);
            ++g_zi;
            return;
        }
        g_diverged = true;
        std::printf("[replay] DIVERGED at frame %ld (change %zu, recorded at frame %ld): %ld verts %ld tris L%d edit %ld, "
                    "recorded %ld verts %ld tris L%d edit %ld\n",
                    g_iv, g_zi, z.iv, verts, tris, level, edits, z.v, z.t, z.l, z.m);
        std::fflush(stdout);
        return;
    }
    if (!cap()) return;
    if (verts == g_zv && tris == g_zt && level == g_zl && edits == g_zm) return;
    g_zv = verts; g_zt = tris; g_zl = level; g_zm = edits;
    L("z %ld %ld %d %ld", verts, tris, level, edits);
}

// How many copies of this frame the video wants: it runs on the recorded clock, so a slow replayed frame is one
// frame and a recorded pause repeats the last one (pauses held to 2 s: an idle minute isn't worth watching).
int video_frames_due() {
    if (g_vid_pad >= 0 && g_replay && size_t(g_iv) < g_iv_time.size()) {   // between presses: no frames, the clock starts over
        const double t = g_iv_time[size_t(g_iv)];
        while (g_vid_span < g_vid_spans.size() && g_vid_spans[g_vid_span].second < t) ++g_vid_span;
        if (g_vid_span >= g_vid_spans.size() || t < g_vid_spans[g_vid_span].first) { g_vid_next = -1; return 0; }
    }
    if (!g_replay || g_vid_path.empty() || g_vid_failed || !on_main()) return 0;
    if (g_mark_iv >= 0 && g_iv < g_mark_iv && !g_vid_all) return 0;   // before Record: not part of the recording
    if (g_iv < 0 || size_t(g_iv) >= g_iv_time.size()) return 0;
    const double t = g_iv_time[size_t(g_iv)];
    if (g_vid_next < 0) g_vid_next = t;
    int n = 0;
    const int most = std::max(1, int(2.0 / g_vid_step + 0.5));
    while (g_vid_next <= t && n < most) { g_vid_next += g_vid_step; ++n; }
    if (g_vid_next <= t) g_vid_next = t + g_vid_step;
    return n;
}

bool show_frame() {
    if (!g_replay || g_pace) return true;
    static double last = -1;
    const double now = __real_glfwGetTime();
    if (last >= 0 && now - last < 0.1) return false;
    last = now;
    return true;
}

void video_write(const unsigned char* rgba, int w, int h, int copies) {
    if (copies <= 0 || g_vid_failed) return;
    if (!g_vid) {
        g_vid_w = w; g_vid_h = h;
        std::string q;   // the path, single-quoted for the shell
        for (char c : g_vid_path) { if (c == '\'') q += "'\\''"; else q += c; }
        char cmd[1024];
        std::snprintf(cmd, sizeof cmd, "ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r %d -i - "
                      "-vf 'vflip,scale=trunc(iw/2)*2:trunc(ih/2)*2%s' -c:v libx264 -preset veryfast -crf %d -pix_fmt yuv420p '%s'",
                      w, h, g_vid_fps, g_vid_fps == 60 ? ",pad=max(iw\\,1920):max(ih\\,1080):(ow-iw)/2:(oh-ih)/2:black" : "",
                      g_vid_fps == 60 ? 18 : 20, q.c_str());
        g_vid = popen(cmd, "w");
        if (!g_vid) { g_vid_failed = true; std::printf("[replay] video: can't start ffmpeg\n"); return; }
        std::printf("[replay] video: %dx%d at %d fps, %.3gx speed -> %s\n", w, h, g_vid_fps, g_vid_step * g_vid_fps, g_vid_path.c_str());
    }
    if (w != g_vid_w || h != g_vid_h) return;   // the window was resized: those frames are left out
    const size_t bytes = size_t(w) * h * 4;
    for (int i = 0; i < copies; ++i) {
        if (std::fwrite(rgba, 1, bytes, g_vid) != bytes) { g_vid_failed = true; std::printf("[replay] video: ffmpeg stopped taking frames\n"); return; }
        ++g_vid_frames;
    }
}

bool replay_just_finished(std::string& save_path, bool& quit) {
    if (!g_just_finished) return false;
    g_just_finished = false;
    save_path = g_save_path;
    quit = g_quit;
    return true;
}

// The live pen while a replay runs: dropped, like the live mouse.
void emit_cursor_pos(GLFWwindow* w, double x, double y) {
    if (g_replay) return;
    if (cap()) L("@c %.17g %.17g", x, y);
    if (top_pos) top_pos(w, x, y);
}
void emit_cursor_enter(GLFWwindow* w, int entered) {
    if (g_replay) return;
    if (cap()) L("@e %d", entered);
    if (top_enter) top_enter(w, entered);
}
void emit_mouse_button(GLFWwindow* w, int button, int action, int mods) {
    if (g_replay) return;
    if (cap()) L("@b %d %d %d", button, action, mods);
    if (top_btn) top_btn(w, button, action, mods);
}
void tablet_poll_point() { if (g_replay && on_main()) dispatch(true); }
int  real_key(GLFWwindow* w, int key) { return __real_glfwGetKey(w, key); }
void real_cursor_pos(GLFWwindow* w, double* x, double* y) { __real_glfwGetCursorPos(w, x, y); }

}  // namespace recorder

// ---- the wrapped calls (-Wl,--wrap=NAME sends every call to NAME here; __real_NAME is GLFW's / libc's) ----
using namespace recorder;
extern "C" {

void __wrap_glfwPollEvents(void) {
    boundary();
    __real_glfwPollEvents();
    if (g_replay && on_main()) dispatch(false);
}
void __wrap_glfwWaitEvents(void) {
    boundary();
    if (g_replay) __real_glfwPollEvents(); else __real_glfwWaitEvents();
    if (g_replay && on_main()) dispatch(false);
}
void __wrap_glfwWaitEventsTimeout(double t) {
    boundary();
    if (g_replay) __real_glfwPollEvents(); else __real_glfwWaitEventsTimeout(t);
    if (g_replay && on_main()) dispatch(false);
}
double __wrap_glfwGetTime(void) {
    const double real = __real_glfwGetTime();
    if (!on_main()) return real;
    if (g_replay) {
        double r;
        if (take(g_vq["t"], r)) { g_last_t = r; return r; }
        return g_last_t;
    }
    if (g_capture) L("t %.17g", real);
    return real;
}
int __wrap_glfwGetKey(GLFWwindow* w, int key) {
    if (g_replay && on_main()) { double r; return take(g_vq["gk"], r) ? int(r) : (key >= 0 && key <= GLFW_KEY_LAST ? g_keys[key] : 0); }
    const int v = __real_glfwGetKey(w, key);
    if (cap()) L("v gk %d", v);
    return v;
}
int __wrap_glfwGetMouseButton(GLFWwindow* w, int b) {
    if (g_replay && on_main()) { double r; return take(g_vq["gm"], r) ? int(r) : (b >= 0 && b <= GLFW_MOUSE_BUTTON_LAST ? g_btns[b] : 0); }
    const int v = __real_glfwGetMouseButton(w, b);
    if (cap()) L("v gm %d", v);
    return v;
}
void __wrap_glfwGetCursorPos(GLFWwindow* w, double* x, double* y) {
    if (g_replay && on_main()) {
        double a, b;
        if (take(g_vq["gx"], a) && take(g_vq["gy"], b)) { g_cx = a; g_cy = b; }
        if (x) *x = g_cx;
        if (y) *y = g_cy;
        return;
    }
    double a = 0, b = 0;
    __real_glfwGetCursorPos(w, &a, &b);
    if (cap()) { L("v gx %.17g", a); L("v gy %.17g", b); }
    if (x) *x = a;
    if (y) *y = b;
}
void __wrap_glfwSetCursorPos(GLFWwindow* w, double x, double y) {
    if (g_replay) { g_cx = x; g_cy = y; return; }   // the pointer stays where the person watching left it
    __real_glfwSetCursorPos(w, x, y);
}
int __wrap_glfwGetWindowAttrib(GLFWwindow* w, int attrib) {
    if (g_replay && on_main()) { double r; if (take(g_vq["ga"], r)) return int(r); }
    const int v = __real_glfwGetWindowAttrib(w, attrib);
    if (cap()) L("v ga %d", v);
    return v;
}

// Setting a callback: the program's chain sees its own (returned as "previous" the next time), GLFW keeps calling
// the trampoline, which records and forwards. A program setting nullptr just empties its slot.
#define CHISEL_REC_SETTER(Type, Name, Top, Tramp)                                    \
    Type __wrap_##Name(GLFWwindow* w, Type cb) {                                     \
        Type prev = Top;                                                             \
        Top = cb;                                                                    \
        __real_##Name(w, &Tramp);                                                    \
        return prev;                                                                 \
    }
CHISEL_REC_SETTER(GLFWcursorposfun,   glfwSetCursorPosCallback,   recorder::top_pos,    recorder::tr_pos)
CHISEL_REC_SETTER(GLFWmousebuttonfun, glfwSetMouseButtonCallback, recorder::top_btn,    recorder::tr_btn)
CHISEL_REC_SETTER(GLFWscrollfun,      glfwSetScrollCallback,      recorder::top_scroll, recorder::tr_scroll)
CHISEL_REC_SETTER(GLFWkeyfun,         glfwSetKeyCallback,         recorder::top_key,    recorder::tr_key)
CHISEL_REC_SETTER(GLFWcharfun,        glfwSetCharCallback,        recorder::top_char,   recorder::tr_char)
CHISEL_REC_SETTER(GLFWcursorenterfun, glfwSetCursorEnterCallback, recorder::top_enter,  recorder::tr_enter)
CHISEL_REC_SETTER(GLFWwindowfocusfun, glfwSetWindowFocusCallback, recorder::top_focus,  recorder::tr_focus)
CHISEL_REC_SETTER(GLFWdropfun,        glfwSetDropCallback,        recorder::top_drop,   recorder::tr_drop)
#undef CHISEL_REC_SETTER

// A replay writes nowhere but its own folder: a write elsewhere goes to /dev/null, a rename or delete there is
// skipped, and the caller is told it worked (so no "save failed" box the recording never had).
FILE* __wrap_fopen(const char* path, const char* mode) {
    if (g_replay_proc && mode && (std::strchr(mode, 'w') || std::strchr(mode, 'a') || std::strchr(mode, '+')) && !may_write(path))
        return __real_fopen("/dev/null", "wb");
    return __real_fopen(path, mode);
}
int __wrap_rename(const char* from, const char* to) {
    if (g_replay_proc && !may_write(to)) return 0;
    return __real_rename(from, to);
}
int __wrap_remove(const char* path) {
    if (g_replay_proc && !may_write(path)) return 0;
    return __real_remove(path);
}

}  // extern "C"

#else  // ---- no recorder in this build ----------------------------------------------------------------------------

namespace recorder {
bool available() { return false; }
bool recording() { return false; }
bool replaying() { return false; }
void init(int&, char**&) {}
void window_created(GLFWwindow*) {}
std::string imgui_ini(const std::string& path) { return path; }
void start() {}
std::string end_scene_path() { return std::string(); }
bool stop(std::string& msg) { msg = "Not available in this build"; return false; }
bool play_last(std::string& msg) { msg = "Not available in this build"; return false; }
bool have_recordings() { return false; }
std::string file_in(const std::string& path) { return path; }
bool may_write(const char*) { return true; }
bool file_seen(const std::string&) { return true; }
double value(const char*, double v) { return v; }
void strings(const char*, std::vector<std::string>&) {}
bool job_done(const char*, const std::atomic<bool>& done) { return done.load(); }
bool job_ready(const char*, const std::atomic<bool>& done) { return done.load(); }
std::string result(const char*, bool& replayed) { replayed = false; return std::string(); }
void frame_state(long, long, int, long) {}
bool replay_just_finished(std::string&, bool&) { return false; }
int  video_frames_due() { return 0; }
bool show_frame() { return true; }
void video_write(const unsigned char*, int, int, int) {}
void emit_cursor_pos(GLFWwindow*, double, double) {}
void emit_cursor_enter(GLFWwindow*, int) {}
void emit_mouse_button(GLFWwindow*, int, int, int) {}
void tablet_poll_point() {}
int  real_key(GLFWwindow* w, int key) { return glfwGetKey(w, key); }
void real_cursor_pos(GLFWwindow* w, double* x, double* y) { glfwGetCursorPos(w, x, y); }
}  // namespace recorder

#endif
