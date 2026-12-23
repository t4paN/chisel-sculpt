#pragma once
#include <cstdint>

// Passive frame-time recorder for manual performance runs (CHISEL_PERF=1). Books
// every frame's wall time to a phase — "L<level> idle|sculpt|penup|switch" — prints
// per-phase percentiles at exit and, with CHISEL_PERF_CSV=<path>, writes one row per
// frame. It only watches: input, settings and the scene are untouched. Inert unless
// the env var is set.
//
//   CHISEL_PERF=1            enable
//   CHISEL_PERF_CSV=<path>   per-frame CSV (frame, t_s, ms, level, phase)
//   CHISEL_PERF_VSYNC=0      vsync off, to measure throughput instead of the 60 Hz cap

namespace gpu { struct Device; struct Buffer; }
struct InputState;
struct GLFWwindow;

namespace bench {

void init();          // read the env once; call before the swap interval / surface is set
bool active();
bool vsync();         // true unless recording with CHISEL_PERF_VSYNC=0

enum class Phase { IDLE, SCULPT, PENUP, SWITCH };

// Once per frame, after present. `level` is the active multires level.
void frame_end(int level, Phase phase);

// Frame split (CHISEL_FRAME_SPLIT=1, with CHISEL_PERF=1): wall time of each part of
// every sculpt frame, so a slow stroke frame can be pinned on CPU recording, a GPU
// wait or present instead of guessed at. split_to(s) means "from now on, time counts
// toward s"; frame_end closes the frame. Printed at exit: the mean of each part over
// all sculpt frames, and over the slowest 5% of them. Off, each call is one bool test.
enum class Split { PRE, APPLY, POSTDAB, POST, RENDER, ACQUIRE, PRESENT, COUNT };
void split_to(Split s);

// Scripted stroke, native only: CHISEL_AUTO_STROKE=brush[:size_px[:px_per_frame[:frames[:wait]]]]
// e.g. "crease:20:40:300". After `wait` frames (default 120) it presses at the window
// centre and walks a wobbling circle for `frames` frames at a FIXED step per frame, so
// every frame asks for the same number of dabs whatever the frame rate: frame times
// from two builds or two settings compare like for like. Then it releases, lets the
// stroke settle and closes the window (pair with CHISEL_PERF=1 for the report). The
// pointer goes through the real input callbacks. Brushes: draw clay inflate crease
// pinch smooth move mask paint density. Keep the real mouse off the window while it runs.
// Several steps, separated by ';', run one after another in one session, each stroke
// starting where the last one ended; "undo", "redo", "mirror" (on/off), "up" and "down"
// (subdivision level) and "remesh" are steps too:
//   "draw:40:20:60;mask:40:20:60;undo;redo". CHISEL_AUTO_STROKE_HASH=1 prints what the
// mesh is after every step (positions, triangles, colour, mask, density), so undo and
// redo can be checked over a mixed session, and two builds against each other.
void auto_stroke_tick(InputState& in, GLFWwindow* w);   // after glfwPollEvents
bool auto_stroke_running();
int  auto_stroke_steps_done(); // steps finished and settled so far
bool auto_stroke_done();      // the stroke ran and settled; the window closes after this frame
void shutdown();      // print the summary, close the CSV

// Pen-down probe (CHISEL_PENDOWN=1). The stroke-stage timers open at the first dab,
// so they cannot see work done at pen-down, and a CPU clock alone cannot either: the
// GPU runs it later and the wait surfaces at present. Each mark therefore blocks until
// the queue has drained (a 16-byte read) and prints the CPU time since the previous
// mark and the GPU wait after it. That serialises the frame, so the parts are honest
// but their sum overstates the frame; never leave it on for a feel test.
void pd_arm(gpu::Device& dev);     // at pen-down; marks are no-ops until then
void pd_arm_level(gpu::Device& dev);   // CHISEL_LEVELTRACE=1: at a level switch, six frames
void pd_mark(const char* label);
void pd_frame();                   // after present; disarms three frames into the stroke

// CHISEL_COPY_TEST=<level>: once that level has been up for two seconds, time buffer
// copies out of `src` at a range of sizes and chunkings, print the table and exit.
// Pair with CHISEL_AUTO_SUBD. Exists to find why a whole-mesh copy costs CPU time.
void copy_test(gpu::Device& dev, const gpu::Buffer& src, uint64_t bytes, int level);

}  // namespace bench
