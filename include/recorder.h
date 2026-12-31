#pragma once
// Session recorder (File > Record / Stop / Play back; special projects only, native Linux only).
//
// A replay has to start from exactly the state the recording did, and most of that state (the brush, menu
// switches, the settings file, the camera) is never saved anywhere. So the app keeps its input in memory from
// launch, and Record only marks where the interesting part starts; Stop writes everything since launch:
// replay.txt (the input, one line per event), copies of the files opened, and end.chisel (the scene at Stop).
// Nothing reaches the disk until Stop.
//
// It works under the app, not in it: the linker routes GLFW's input calls through recorder.cpp
// (-Wl,--wrap, see CMakeLists.txt), so every event, every key/button/cursor poll and every clock reading is
// taken there, and a replay hands back the same values in the same order, frame by frame. What the app
// reads from elsewhere (the pen, the settings file, the recents list) goes through value() / strings().
//
// Replay: CHISEL_REPLAY=<recording folder> chisel. Plays as fast as frames go (CHISEL_REPLAY_PACE=1: at the
// recorded speed from the Record mark on; =2: from launch), then hands the window back to live input. Every write outside
// <folder>/replay-out/ is skipped (the writer is told it worked). CHISEL_REPLAY_SAVE=<path.chisel>: save the
// scene when it ends; CHISEL_REPLAY_QUIT=1: then quit. The scene's vertex / triangle count after every change
// is checked against the recording: the first difference is printed as "[replay] DIVERGED".
// CHISEL_REPLAY_VIDEO=<file.mp4> (GL build, needs ffmpeg): the frames from Record on, as a video
// CHISEL_REPLAY_VIDEO_PRESSES=<s>: of those, only the ones around a held mouse button or pen, <s> seconds either side
// CHISEL_REPLAY_VIDEO_SPEED=<n>: a finished n-times-speed video at 60 fps, in one pass (without it: 1x, 30 fps)
// (CHISEL_REPLAY_VIDEO_ALL=1: from launch, for a session saved by pressing Record and Stop at its end).
#include <atomic>
#include <string>
#include <vector>

struct GLFWwindow;

namespace recorder {

bool available();   // this build can record and special projects are on: the File menu shows the items
bool recording();   // between Record and Stop
bool replaying();   // a replay is feeding the input (false again once it has fed the last event)

void init(int& argc, char**& argv);          // first thing in main(): a replay swaps in the recorded argv / env
void window_created(GLFWwindow* w);          // a replay gives the window the recorded size
std::string imgui_ini(const std::string& path);   // ImGui's layout file: recorded; a replay reads its own copy

void start();                                // File > Record
std::string end_scene_path();                // where Stop's caller saves the scene (end.chisel), "" = don't
bool stop(std::string& msg);                 // File > Stop: writes the recording; msg = where, or why not
bool play_last(std::string& msg);            // File > Play back: a second window replaying the newest one
bool have_recordings();

// A file the user opens: a copy goes into the recording; a replay opens that copy instead.
std::string file_in(const std::string& path);
// False in a replay for a path outside its own folder: the caller skips the write and carries on as if it worked.
bool may_write(const char* path);
// For a file that exists now: false in a replay if it didn't exist when the session ran (made after it started,
// and not yet saved by the replay itself). The save dialog's list and its "overwrite?" check ask this, so a replay
// meets the same dialogs the session did.
bool file_seen(const std::string& path);
// Things the app reads from outside its input: recorded in order; a replay returns the recorded ones.
double value(const char* name, double v);
void   strings(const char* name, std::vector<std::string>& v);

// A background job's "finished?" check, as the main thread polls it. Recorded each poll; a replay answers as the
// recording did, and on the poll that saw it finish waits for the job (replays run faster than real time, so the
// job would otherwise land on a later frame, under different input).
bool job_done(const char* name, const std::atomic<bool>& done);
// The idle skip's look at the same job (it wakes a sleeping window for a finished one). A replay wakes on the frame
// the recording did, finished or not: a slower machine slept through that frame, and the job landed much later.
bool job_ready(const char* name, const std::atomic<bool>& done);
// A result the app can't compute twice the same (an SDF remesh: its GPU passes and the layout thread race, so a
// replay's vertex count came out different and every stroke after it landed elsewhere). Call it once per result,
// recording and replaying alike, whatever the caller then does. Recording: a path to write the result to (it goes
// into the recording at Stop; not writing it is fine). Replay: the recorded copy, replayed = true; load it in place
// of your own, and keep your own if it won't load. "" = neither (or an old recording without one).
std::string result(const char* name, bool& replayed);

// Once a frame, after the frame's work: the active mesh's counts, its level and the scene's edit count.
// Recorded when they change; a replay checks it goes through the same changes in the same order.
void frame_state(long verts, long tris, int level, long edits);
// True on the one frame a replay runs out of recording; save_path = CHISEL_REPLAY_SAVE ("" = none),
// quit = CHISEL_REPLAY_QUIT. The caller saves, then quits.
bool replay_just_finished(std::string& save_path, bool& quit);
// CHISEL_REPLAY_VIDEO=<file.mp4> (GL build): the finished frame, before the swap, goes to ffmpeg. video_frames_due()
// says how many copies the video wants of this one (0 = don't read it back); video_write() takes the RGBA pixels.
int  video_frames_due();
// A replay as fast as it goes: false = this frame needn't be drawn (ten a second are, to watch it go by). True
// whenever nothing replays, or at recorded speed.
bool show_frame();
void video_write(const unsigned char* rgba, int w, int h, int copies);

// The native-Wayland pen's events, which tablet.cpp hands straight to the window callbacks: through here.
void emit_cursor_pos(GLFWwindow* w, double x, double y);
void emit_cursor_enter(GLFWwindow* w, int entered);
void emit_mouse_button(GLFWwindow* w, int button, int action, int mods);
// Tablet::poll: a replay feeds the pen events recorded at this point of the frame.
void tablet_poll_point();
// The live answers, neither recorded nor replayed: for tablet.cpp's own bookkeeping, which runs whether or not
// a replay is feeding the app (its reads would otherwise shift the recorded ones).
int  real_key(GLFWwindow* w, int key);
void real_cursor_pos(GLFWwindow* w, double* x, double* y);

}  // namespace recorder
