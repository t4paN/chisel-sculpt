#include "brush.h"
#include "recorder.h"
#include "mesh_entity.h"
#include "scene.h"
#include "bench.h"
#include <cmath>
#include <cstring>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cassert>
#include <cstdint>
#include <vector>
#include <chrono>

int BrushStroke::debug_stride_override = 0;
int BrushStroke::debug_test_vertex     = -1;

// --- Per-stage stroke timers (diagnostic, CHISEL_DIRTY_HIST=1) -------------
// The L10 telemetry (perf-L10-bottleneck-handoff.md) measured the GPU STARVED, not
// busy: 87% of its clock ceiling while having work only 36% of the time. That names
// the CPU as the thing holding the stroke back, but not WHICH stage — and there are
// four candidates, all per dab and all plausibly the same order of magnitude.
//
// This arc has already produced two fixes reasoned from code that could be neither
// confirmed nor refuted until a detector existed; the detector was what settled it
// both times. So: measure first, and do it before touching any of them.
//
// Wall clock only — no GPU sync, no extra readback, nothing that perturbs what it
// measures. A stage that sits waiting on the GPU shows up as its own elapsed time,
// which is precisely the wanted signal. Off, each site costs one cached bool test.
namespace {

static bool probe_enabled() {
    static int on = -1;
    if (on < 0) {
        const char* e = getenv("CHISEL_DIRTY_HIST");
        on = (e && *e && *e != '0') ? 1 : 0;
    }
    return on != 0;
}

struct StageTimers {
    enum { S_TAKE, S_SNAP, S_EXPAND, S_NORMALS, S_COUNT };
    static const char* name(int s) {
        static const char* n[] = {"take   (readback copy)",
                                  "snap   (undo snapshot + mirror twins)",
                                  "expand (dirty -> affected adjacency)",
                                  "normals(sort/unique + dispatch)"};
        return n[s];
    }
    typedef std::chrono::steady_clock clock;

    double   ms[S_COUNT], worst[S_COUNT];
    uint64_t calls[S_COUNT];
    uint64_t expand_in, expand_out;
    clock::time_point t0;
    bool     open;

    StageTimers() : expand_in(0), expand_out(0), open(false) {
        for (int i = 0; i < S_COUNT; i++) { ms[i] = worst[i] = 0.0; calls[i] = 0; }
    }
    // Lazily opened by the stroke's first dab, closed by report(). Measuring from the
    // first dab rather than from pen-down keeps the denominator honest: it is the
    // span over which these stages could possibly have starved anything.
    void begin_stroke() {
        if (!probe_enabled() || open) return;
        t0 = clock::now();
        open = true;
    }
    void count_expand(size_t in, size_t out) { expand_in += in; expand_out += out; }
    void add(int s, double msec) {
        ms[s] += msec;
        calls[s]++;
        if (msec > worst[s]) worst[s] = msec;
    }
    void report() {
        if (!probe_enabled() || !open) return;
        uint64_t dabs = calls[S_TAKE];
        double wall = std::chrono::duration<double, std::milli>(clock::now() - t0).count();
        open = false;
        double sum = 0.0;
        for (int i = 0; i < S_COUNT; i++) sum += ms[i];
        std::printf("[stage] stroke wall %.0f ms over %llu dabs (%.1f ms/dab) | "
                    "these four stages %.0f ms = %.0f%% of it\n",
                    wall, (unsigned long long)dabs,
                    dabs ? wall / (double)dabs : 0.0, sum,
                    wall > 0.0 ? 100.0 * sum / wall : 0.0);
        for (int i = 0; i < S_COUNT; i++) {
            if (calls[i] == 0) continue;
            std::printf("[stage]   %-38s %7.1f ms  %5.0f%% wall  | %6llu calls, "
                        "avg %5.2f ms, worst %6.2f ms\n",
                        name(i), ms[i], wall > 0.0 ? 100.0 * ms[i] / wall : 0.0,
                        (unsigned long long)calls[i],
                        ms[i] / (double)calls[i], worst[i]);
        }
        // The residue is everything else on the main thread between the first dab and
        // pen-up: dab dispatch itself, the render loop, UI, and any idle waiting for
        // the next mouse position. A large residue means these four are NOT the
        // bottleneck and the next probe belongs elsewhere.
        std::printf("[stage]   unaccounted %.0f ms (%.0f%%) — dispatch, render, UI, input idle\n",
                    wall - sum, wall > 0.0 ? 100.0 * (wall - sum) / wall : 0.0);
        if (expand_in) {
            std::printf("[stage]   expand fed %llu ids -> %llu affected verts (%.2fx), "
                        "which is what the normals sort then chews\n",
                        (unsigned long long)expand_in, (unsigned long long)expand_out,
                        (double)expand_out / (double)expand_in);
        }
        std::fflush(stdout);
        expand_in = expand_out = 0;
        for (int i = 0; i < S_COUNT; i++) { ms[i] = worst[i] = 0.0; calls[i] = 0; }
    }
};
StageTimers g_stage;

// Scoped, so an early return inside a timed stage still records it.
struct ScopedStage {
    int s;
    bool on;
    StageTimers::clock::time_point t;
    explicit ScopedStage(int stage) : s(stage), on(probe_enabled()) {
        if (on) t = StageTimers::clock::now();
    }
    ~ScopedStage() {
        if (!on) return;
        g_stage.add(s, std::chrono::duration<double, std::milli>(
                           StageTimers::clock::now() - t).count());
    }
};

// Pen-up cost, per stroke, behind the same flag. The stage timers above stop at the
// last dab; everything finalize() does after the pen lifts — draining late dabs, the
// ring diff, the whole-buffer reads of mask/colour/density/normals, and committing
// the undo entry — was estimated (~126 MB of normals alone at L10) but never timed.
// finalize() spans several frames, so this reports both the main-thread time it
// actually spent and the wall time until the stroke was fully committed.
struct PenUpProbe {
    enum { P_DRAIN, P_KICK, P_POS, P_MASK, P_COLOR, P_DENSITY, P_UNDO, P_NORMALS, P_COUNT };
    static const char* name(int s) {
        static const char* n[] = {"drain  (late dabs + their normals)",
                                  "kick   (autosmooth, ring diff, read kicks)",
                                  "pos    (take + scatter, ring overflow only)",
                                  "mask   (take + scatter)",
                                  "color  (take + scatter)",
                                  "density(take + scatter)",
                                  "undo   (commit entries)",
                                  "normals(take + scatter)"};
        return n[s];
    }
    double   ms[P_COUNT];
    uint64_t bytes = 0;
    uint32_t ticks = 0;
    double   main_ms = 0.0;
    StageTimers::clock::time_point t_up, tick_t0;
    bool     open = false;

    void begin() {
        if (!probe_enabled()) return;
        for (int i = 0; i < P_COUNT; i++) ms[i] = 0.0;
        bytes = 0; ticks = 0; main_ms = 0.0;
        t_up = StageTimers::clock::now();
        open = true;
    }
    void read(uint64_t n) { if (open) bytes += n; }
    void report(uint32_t vc, size_t snapped) {
        if (!open) return;
        auto now = StageTimers::clock::now();
        main_ms += std::chrono::duration<double, std::milli>(now - tick_t0).count();
        double wall = std::chrono::duration<double, std::milli>(now - t_up).count();
        open = false;
        std::printf("[penup] %.0f ms pen-up -> committed over %u frames | main thread "
                    "%.1f ms | read back %.1f MB for %zu touched of %u verts\n",
                    wall, ticks, main_ms, (double)bytes / (1024.0 * 1024.0), snapped, vc);
        for (int i = 0; i < P_COUNT; i++) {
            if (ms[i] < 0.005) continue;
            std::printf("[penup]   %-44s %7.2f ms\n", name(i), ms[i]);
        }
        // CHISEL_GPU_MEM=1: what the stroke left allocated. A run of strokes at L8 ran
        // a 10 GB card out of VRAM (2026-11-18); this shows which buffer grew. No-op off.
        gpu::dump_live_buffers("after stroke");
        std::fflush(stdout);
    }
};
PenUpProbe g_penup;

struct ScopedPen {
    int s;
    bool on;
    StageTimers::clock::time_point t;
    explicit ScopedPen(int stage) : s(stage), on(g_penup.open) {
        if (on) t = StageTimers::clock::now();
    }
    ~ScopedPen() {
        if (!on || !g_penup.open) return;
        g_penup.ms[s] += std::chrono::duration<double, std::milli>(
                             StageTimers::clock::now() - t).count();
    }
};

// One per finalize() call: counts the frames the pen-up spans and the main-thread
// time inside them. The final call's share is closed out by report() itself.
struct PenTick {
    bool on;
    explicit PenTick() : on(g_penup.open) {
        if (on) { g_penup.tick_t0 = StageTimers::clock::now(); g_penup.ticks++; }
    }
    ~PenTick() {
        if (!on || !g_penup.open) return;
        g_penup.main_ms += std::chrono::duration<double, std::milli>(
                               StageTimers::clock::now() - g_penup.tick_t0).count();
    }
};
}  // namespace


// --- Banded pen-up readback ---
// snap_list / mask.snap_list / color.snap_list are deduped but UNSORTED and
// sparse in index space: mirror twins land in a far index cluster, and remesh
// scatters spatially-adjacent verts across wide index spans. A single
// glGetBufferSubData over [min,max] therefore drags the gaps across the bus for
// a handful of useful verts (worst case: the whole VBO for one mirrored stroke).
// Coalesce the touched indices into contiguous runs and read one run at a time.
// Verts inside a bridged gap are untouched this stroke, so VBO == mesh for them
// and re-applying their value is a no-op (base: same value; disp: delta 0;
// mask/color/normals: same value) — hence we can iterate runs, not the list.
struct ReadRun { uint32_t first, count; };

// Merge runs whose index gap is <= this. Reading ~GAP filler verts (a few KB)
// is far cheaper than an extra blocking GL round-trip, so bridge small holes.
static constexpr uint32_t READBACK_RUN_GAP = 256;

static void coalesce_snap_runs(const std::vector<uint32_t>& verts,
                               std::vector<ReadRun>& runs_out) {
    runs_out.clear();
    if (verts.empty()) return;
    static std::vector<uint32_t> sorted;
    sorted.assign(verts.begin(), verts.end());
    std::sort(sorted.begin(), sorted.end());
    uint32_t first = sorted[0], last = sorted[0];
    for (size_t i = 1; i < sorted.size(); i++) {
        uint32_t v = sorted[i];
        if (v == last) continue;                 // already deduped; cheap guard
        if (v - last > READBACK_RUN_GAP) {
            runs_out.push_back({first, last - first + 1});
            first = v;
        }
        last = v;
    }
    runs_out.push_back({first, last - first + 1});
}

// --- Shared helpers ---

BrushRegion compute_brush_region(float dab_x, float dab_y,
                                  float brush_size, float screen_slack,
                                  int win_w, int win_h) {
    float r_screen = brush_size * screen_slack;
    int r = (int)std::ceil(r_screen);
    int x = std::max(0, (int)dab_x - r);
    int y = std::max(0, (int)dab_y - r);
    int x2 = std::min(win_w, (int)dab_x + r + 1);
    int y2 = std::min(win_h, (int)dab_y + r + 1);
    return { x, y, x2 - x, y2 - y };
}

// --- Sub-struct methods ---

MoveState::MoveState()
    : total_dx(0.0f), total_dy(0.0f), total_dz(0.0f)
    , limb_path(0.0f), captured(false)
    , capture_tk(0), capture_words(0), capture_booked(false)
{}

void MoveState::reset(uint32_t vert_count) {
    affected_flag.assign(vert_count, false);
    weights.assign(vert_count, 0.0f);
    affected_list.clear();
    init_x.clear();
    init_y.clear();
    init_z.clear();
    total_dx = total_dy = total_dz = 0.0f;
    limb_path = 0.0f;
    captured = false;
    capture_tk = 0;          // owner (BrushStroke::end/finalize) drops in-flight tickets
    capture_words = 0;
    capture_booked = false;
}

void MoveState::clear() {
    affected_list.clear();
    weights.clear();
    affected_flag.clear();
    captured = false;
    capture_tk = 0;
    capture_words = 0;
    capture_booked = false;
}

void MaskState::reset() {
    delta.clear();
    snap.clear();
    snap_flag.clear();
    snap_list.clear();
}

void MaskState::clear() {
    delta.clear();
    snap.clear();
    snap_flag.clear();
    snap_list.clear();
}

void ColorState::reset() {
    snap.clear();
    snap_flag.clear();
    snap_list.clear();
}
void ColorState::clear() {
    snap.clear();
    snap_flag.clear();
    snap_list.clear();
}

template<typename P>
static void set_area_normal(P& p, float ax, float ay, float az) {
    p.anchor_normal_a_x =  ax;  p.anchor_normal_a_y = ay;  p.anchor_normal_a_z = az;
    p.anchor_normal_b_x = -ax;  p.anchor_normal_b_y = ay;  p.anchor_normal_b_z = az;
}

// --- BrushStroke ---

// anchor_x is the dab's anchor X at dispatch time — passed explicitly because the
// bookkeeping now runs when the dab's async dirty readback lands, by which point
// bs.anchor_pos may already belong to a later dab.
static void snap_and_mirror_dirty(BrushStroke& bs, DabContext& ctx, float anchor_x) {
    ScopedStage _stage(StageTimers::S_SNAP);
    uint32_t vc = ctx.mesh.vertex_count();
    for (uint32_t v : bs.dirty_verts) {
        if (v >= vc) {
            std::printf("[CRASH-GUARD] dirty vert %u >= vc %u\n", v, vc);
            continue;
        }
        if (!bs.snap_flag[v]) {
            bs.snap_flag[v] = true;
            if (bs.stroke_writes_to_base) {
                bs.snap_x[v] = ctx.mesh.pos_x[v];
                bs.snap_y[v] = ctx.mesh.pos_y[v];
                bs.snap_z[v] = ctx.mesh.pos_z[v];
            } else {
                bs.snap_x[v] = ctx.multires.disp[bs.stroke_disp_index][v].x;
                bs.snap_y[v] = ctx.multires.disp[bs.stroke_disp_index][v].y;
                bs.snap_z[v] = ctx.multires.disp[bs.stroke_disp_index][v].z;
            }
            bs.snap_list.push_back(v);
        }
    }
    // Pair-map twin push: only the topological mirror needs it. The geometric
    // mirror's second lobe writes its own vertices, so they arrive in the GPU dirty
    // list on their own and are snapped by the loop above.
    if (ctx.mirror_pairs && !ctx.mesh.mirror_x_map.empty()) {
        size_t n = bs.dirty_verts.size();
        for (size_t i = 0; i < n; i++) {
            uint32_t v = bs.dirty_verts[i];
            if (v >= vc) continue;
            uint32_t mv = ctx.mesh.mirror_x_map[v];
            if (mv == Mesh::MIRROR_UNPAIRED) continue;
            if (mv >= vc) {
                std::printf("[CRASH-GUARD] mirror %u -> %u >= vc %u\n", v, mv, vc);
                continue;
            }
            if (mv == v) continue;
            if (ctx.mesh.pos_x[v] * anchor_x < 0.0f) continue;
            if (!bs.snap_flag[mv]) {
                bs.snap_flag[mv] = true;
                if (bs.stroke_writes_to_base) {
                    bs.snap_x[mv] = ctx.mesh.pos_x[mv];
                    bs.snap_y[mv] = ctx.mesh.pos_y[mv];
                    bs.snap_z[mv] = ctx.mesh.pos_z[mv];
                } else {
                    bs.snap_x[mv] = ctx.multires.disp[bs.stroke_disp_index][mv].x;
                    bs.snap_y[mv] = ctx.multires.disp[bs.stroke_disp_index][mv].y;
                    bs.snap_z[mv] = ctx.multires.disp[bs.stroke_disp_index][mv].z;
                }
                bs.snap_list.push_back(mv);
            }
            bs.dirty_verts.push_back(mv);
        }
    }
}

// Move/limb on the GPU touched list: fold the captured affected set (and its pair-map
// twins, which the mirror sink moves) into the stroke list, once per stroke.
static void fold_move_capture(BrushStroke& bs, DabContext& ctx) {
    if (bs.move.capture_booked) return;
    ComputeState& cs = ctx.compute;
    cs.dispatch_touched_fold(cs.move_affected_ssbo, 0, cs.move_buffers_capacity,
                             cs.touched_mark_ssbo, cs.touched_list_ssbo, cs.touched_stamp,
                             ctx.mesh.vertex_count(), ctx.mirror_pairs);
    bs.move.capture_booked = true;
    bs.touched_any = true;
}

static uint32_t mirror_of(uint32_t v, const Mesh& m) {
    if (!m.mirror_x_map.empty() && v < (uint32_t)m.mirror_x_map.size()) {
        uint32_t mv = m.mirror_x_map[v];
        if (mv < (uint32_t)m.mirror_x_map.size()) return mv;
    }
    return v;
}

// --- Per-dab async dirty readbacks ---

// --- Dirty-read histogram (diagnostic, CHISEL_DIRTY_HIST=1) ---------------
// Measures what a dab ACTUALLY touches, against what kick_dirty_read copies
// (the buffer's whole capacity, sized to vertex_count). Nobody has ever looked
// at the real numbers; they size the entire per-dab readback opportunity.
// Read-only: records counts, changes no behaviour. Delete once the numbers are in.
namespace {
struct DirtyHist {
    bool     on;
    bool     probed;
    uint64_t dabs, words_read, ids_got, zero_dabs;
    uint64_t g_dabs, g_words, g_ids, g_zero;
    uint32_t vc;
    std::vector<uint32_t> counts;   // this stroke, for quantiles

    // --- block-span probe ---------------------------------------------------
    // Derives the CEILING for dispatch culling from lists we already have: how many
    // fixed-size vertex blocks a dab actually spans. No AABBs, no staleness, nothing
    // that can be wrong — if this says a dab lights up 4% of blocks, 4% is what
    // culling can hope to dispatch, and it costs 40 lines instead of a week.
    //
    // It measures 64 and 256 side by side because block size MUST equal the workgroup
    // size, so it is a coordinated change across every culled kernel and worth being
    // right about. The rescue notes' preference for 64 came from wave64 occupancy on
    // an RX 560; this is an Intel Arc and schedules differently, so the number has to
    // be measured here. Lane occupancy is the deciding column: a dab that lights a
    // block but fills a tenth of it is paying for nine tenths of nothing.
    std::vector<uint32_t> stamp64, stamp256;
    uint32_t gen;
    uint64_t blk64_hit, blk256_hit, blk64_all, blk256_all;

    DirtyHist() : on(false), probed(false), dabs(0), words_read(0), ids_got(0),
                  zero_dabs(0), g_dabs(0), g_words(0), g_ids(0), g_zero(0), vc(0),
                  gen(0), blk64_hit(0), blk256_hit(0), blk64_all(0), blk256_all(0) {
        counts.reserve(8192);
    }
    bool enabled() {
        if (!probed) {
            const char* e = getenv("CHISEL_DIRTY_HIST");
            on = e && *e && *e != '0';
            probed = true;
        }
        return on;
    }
    void record(uint32_t count, uint32_t words, uint32_t vertex_count) {
        if (!enabled()) return;
        dabs++; words_read += words; ids_got += count;
        if (count == 0) zero_dabs++;
        if (vertex_count) vc = vertex_count;
        counts.push_back(count);
    }
    // Distinct blocks this dab spans, counted with a generation-stamped array so the
    // probe allocates once per topology rather than per dab.
    void record_blocks(const std::vector<uint32_t>& ids, uint32_t vertex_count) {
        if (!enabled() || ids.empty() || vertex_count == 0) return;
        const uint32_t n64  = (vertex_count + 63u) / 64u;
        const uint32_t n256 = (vertex_count + 255u) / 256u;
        if (stamp64.size() != n64)   { stamp64.assign(n64, 0u);   gen = 0; }
        if (stamp256.size() != n256) { stamp256.assign(n256, 0u); gen = 0; }
        gen++;
        uint32_t t64 = 0, t256 = 0;
        for (uint32_t v : ids) {
            if (v >= vertex_count) continue;
            uint32_t b = v >> 6;
            if (stamp64[b] != gen)  { stamp64[b] = gen;  t64++; }
            uint32_t c = v >> 8;
            if (stamp256[c] != gen) { stamp256[c] = gen; t256++; }
        }
        blk64_hit  += t64;   blk64_all  += n64;
        blk256_hit += t256;  blk256_all += n256;
    }
    static const char* bucket_name(int i) {
        static const char* n[] = {"0","1-255","256-511","512-1K","1K-2K","2K-4K",
                                  "4K-8K","8K-16K","16K-32K","32K-64K","64K-128K",
                                  "128K-256K","256K-512K","512K-1M",">=1M"};
        return n[i];
    }
    static int bucket_of(uint32_t c) {
        if (c == 0) return 0;
        if (c < 256) return 1;
        int b = 2;
        for (uint32_t lim = 512; b < 14; lim <<= 1, b++)
            if (c < lim) return b;
        return 14;
    }
    void report() {
        if (!enabled() || dabs == 0) return;
        std::vector<uint32_t> s = counts;
        std::sort(s.begin(), s.end());
        uint32_t med = s[s.size() / 2];
        uint32_t p95 = s[(size_t)(s.size() * 95 / 100)];
        double read_mb  = (double)words_read * 4.0 / (1024.0 * 1024.0);
        double used_mb  = (double)ids_got    * 4.0 / (1024.0 * 1024.0);
        std::printf("[dirty] stroke: %llu dabs over %u verts | read %.1f MB, payload %.3f MB (%.2f%%) | potential %.0fx\n",
                    (unsigned long long)dabs, vc, read_mb, used_mb,
                    read_mb > 0 ? 100.0 * used_mb / read_mb : 0.0,
                    used_mb > 0 ? read_mb / used_mb : 0.0);
        std::printf("[dirty]   ids/dab: min %u  med %u  p95 %u  max %u  |  empty dabs %llu (%.0f%%)\n",
                    s.front(), med, p95, s.back(), (unsigned long long)zero_dabs,
                    100.0 * (double)zero_dabs / (double)dabs);
        int h[15] = {0};
        for (uint32_t c : counts) h[bucket_of(c)]++;
        std::printf("[dirty]   hist:");
        for (int i = 0; i < 15; i++)
            if (h[i]) std::printf("  %s:%d", bucket_name(i), h[i]);
        std::printf("\n");
        if (blk64_all && blk256_all) {
            double d64  = 100.0 * (double)blk64_hit  / (double)blk64_all;
            double d256 = 100.0 * (double)blk256_hit / (double)blk256_all;
            double o64  = blk64_hit  ? 100.0 * (double)ids_got / ((double)blk64_hit  *  64.0) : 0.0;
            double o256 = blk256_hit ? 100.0 * (double)ids_got / ((double)blk256_hit * 256.0) : 0.0;
            std::printf("[dirty]   blocks@64 : %.2f%% of mesh dispatched (ceiling %.0fx), lane occupancy %.0f%%\n",
                        d64,  d64  > 0 ? 100.0 / d64  : 0.0, o64);
            std::printf("[dirty]   blocks@256: %.2f%% of mesh dispatched (ceiling %.0fx), lane occupancy %.0f%%\n",
                        d256, d256 > 0 ? 100.0 / d256 : 0.0, o256);
        }
        g_dabs += dabs; g_words += words_read; g_ids += ids_got; g_zero += zero_dabs;
        std::printf("[dirty]   session: %llu dabs, read %.2f GB, payload %.2f MB (%.3f%%)\n",
                    (unsigned long long)g_dabs,
                    (double)g_words * 4.0 / (1024.0 * 1024.0 * 1024.0),
                    (double)g_ids * 4.0 / (1024.0 * 1024.0),
                    g_words ? 100.0 * (double)g_ids / (double)g_words : 0.0);
        std::fflush(stdout);
        dabs = words_read = ids_got = zero_dabs = 0;
        blk64_hit = blk256_hit = blk64_all = blk256_all = 0;
        counts.clear();
    }
};
DirtyHist g_dirty_hist;
}  // namespace

// Overflow fallback. A dab whose region was too small had its surplus ids dropped on
// the GPU — they exist nowhere, so there is no way to learn which vertices they were.
// The only exact recovery is to snapshot the whole channel once, which costs a pass
// over the mesh and keeps undo correct. Loud on purpose; it should never be routine.
static void snapshot_whole_mesh(BrushStroke& bs, DabContext& ctx, uint8_t kind) {
    const uint32_t vc = ctx.mesh.vertex_count();
    if (kind == BrushStroke::DAB_GEO) {
        for (uint32_t v = 0; v < vc; v++) {
            if (bs.snap_flag[v]) continue;
            bs.snap_flag[v] = true;
            if (bs.stroke_writes_to_base) {
                bs.snap_x[v] = ctx.mesh.pos_x[v];
                bs.snap_y[v] = ctx.mesh.pos_y[v];
                bs.snap_z[v] = ctx.mesh.pos_z[v];
            } else {
                bs.snap_x[v] = ctx.multires.disp[bs.stroke_disp_index][v].x;
                bs.snap_y[v] = ctx.multires.disp[bs.stroke_disp_index][v].y;
                bs.snap_z[v] = ctx.multires.disp[bs.stroke_disp_index][v].z;
            }
            bs.snap_list.push_back(v);
        }
    } else if (kind == BrushStroke::DAB_MASK) {
        if (bs.mask.snap_flag.empty()) {
            bs.mask.snap_flag.assign(vc, false);
            bs.mask.snap.assign(vc, 0.0f);
        }
        for (uint32_t v = 0; v < vc; v++) {
            if (bs.mask.snap_flag[v]) continue;
            bs.mask.snap_flag[v] = true;
            bs.mask.snap[v] = (v < (uint32_t)ctx.mesh.mask.size()) ? ctx.mesh.mask[v] : 0.0f;
            bs.mask.snap_list.push_back(v);
        }
    } else if (kind == BrushStroke::DAB_COLOR) {
        if (bs.color.snap_flag.empty()) {
            bs.color.snap_flag.assign(vc, false);
            bs.color.snap.assign(vc, 0xFFFFFFFFu);
        }
        for (uint32_t v = 0; v < vc; v++) {
            if (bs.color.snap_flag[v]) continue;
            bs.color.snap_flag[v] = true;
            bs.color.snap[v] = (v < (uint32_t)ctx.mesh.color.size()) ? ctx.mesh.color[v] : 0xFFFFFFFFu;
            bs.color.snap_list.push_back(v);
        }
    } else {
        if (bs.density.snap_flag.empty()) {
            bs.density.snap_flag.assign(vc, false);
            bs.density.snap.assign(vc, 0.5f);
        }
        for (uint32_t v = 0; v < vc; v++) {
            if (bs.density.snap_flag[v]) continue;
            bs.density.snap_flag[v] = true;
            bs.density.snap[v] = (v < (uint32_t)ctx.mesh.density.size()) ? ctx.mesh.density[v] : 0.5f;
            bs.density.snap_list.push_back(v);
        }
    }
}

// Reserve this dab's slice of the dirty arena. Must run before the dab's kernels,
// because they append into whatever region set_dirty_region last published.
void BrushStroke::begin_dab(DabContext& ctx, uint8_t kind) {
    g_stage.begin_stroke();
    ComputeState& cs = ctx.compute;

    // A dab can bail after reserving (spacing, no anchor, fully masked) and never kick
    // a read. Catch that here rather than at every bail site: the region is still the
    // newest one, so it rolls back off the head.
    if (dab_region_valid) {
        cs.dirty_arena_unalloc(dab_footprint);
        dab_region_valid = false;
    }
    dab_base = dab_cap = dab_footprint = 0;
    if (!cs.supported) return;

    const uint32_t vc = ctx.mesh.vertex_count();
    if (vc == 0) return;
    bench::pd_mark("dab: before begin_dab");
    cs.ensure_smooth_dirty_buffer(vc);
    bench::pd_mark("dab: smooth dirty buffer");

    // Once per frame, before that frame's first dab: rebuild every block's AABB from
    // the GPU's own positions and drop the previous frame's selection.
    if ((blocks_need_rebuild || cs.blocks_built_vc != vc) && cs.has_block_cull()) {
        cs.dispatch_block_boxes(ctx.renderer.vbo_pos, vc);
        cs.begin_block_frame();
        blocks_need_rebuild = false;
        bench::pd_mark("dab: block boxes rebuild");
    }

    // GPU touched list: nothing reads this region back, so it costs nothing to make it
    // whole-mesh — which means it can never overflow, and no estimate is needed. The
    // fold in kick_dab_readback consumes it and hands it straight back to the ring, so
    // only one geometry region is ever live.
    if (gpu_touched && kind == DAB_GEO) {
        const uint32_t cap = std::min(vc, cs.dirty_arena_max_cap());
        bool ok = cs.dirty_arena_alloc(cap, dab_base, dab_footprint);
        if (!ok) {
            drain_dab_readbacks(ctx);   // a mask/paint region may still be live
            ok = cs.dirty_arena_alloc(cap, dab_base, dab_footprint);
        }
        if (!ok) {
            touched_lost = true;
            cs.set_dirty_region(0, 0);
            std::printf("[arena] no room for a whole-mesh geometry region (live %u of %u "
                        "words) — stroke falls back to a whole-mesh undo entry\n",
                        cs.dirty_arena_live, cs.dirty_arena_words);
            return;
        }
        dab_cap = cap;
        dab_region_valid = true;
        cs.set_dirty_region(dab_base, dab_cap);
        return;
    }

    // A level switch or a remesh renumbers every vertex, so past counts no longer
    // name anything — but their SIZE still carries: a dab of the same brush covers the
    // same surface, and the vertex count of that surface scales with the mesh's. So
    // rescale the window rather than drop it. Dropping it made the first dab after
    // every level switch reserve a whole-mesh region, which at L10 is the entire ring.
    if (recent_vc != vc) {
        if (recent_vc && recent_n) {
            double ratio = (double)vc / (double)recent_vc;
            for (uint32_t i = 0; i < recent_n; i++)
                recent_counts[i] = (uint32_t)std::min((double)recent_counts[i] * ratio,
                                                      (double)vc);
        }
        recent_vc = vc;
    }
    // Brush size scales a dab's footprint by AREA, so rescale the window instead of
    // relearning it — otherwise growing the brush overflows every region until the
    // window refills, which is the exact failure a previous attempt shipped.
    //
    // This runs BEFORE the dab's set_anchor, so anchor_world_radius still holds the
    // previous stroke's radius here (a stroke's first dab got a 6,800-id region that
    // way). Take the radius set_anchor would start from instead: brush pixels at the
    // orbit target's scale. Under perspective that is not where the dab lands, but it
    // is compared only against itself, so the depth error cancels.
    const float r_now = ctx.win_h > 0
        ? ctx.eff_brush_size * (2.0f * ctx.cam.half_height()) / (float)ctx.win_h : 0.0f;
    if (recent_n && recent_radius > 0.0f && r_now > 0.0f) {
        float ratio = (r_now * r_now) / (recent_radius * recent_radius);
        if (ratio > 1.1f || ratio < 0.9f) {
            for (uint32_t i = 0; i < recent_n; i++) {
                double scaled = (double)recent_counts[i] * (double)ratio;
                recent_counts[i] = (uint32_t)std::min(scaled, (double)vc);
            }
        }
    }
    if (r_now > 0.0f) recent_radius = r_now;

    // Two sizes. `est` is the comfortable region, kCapSlack over the largest recent
    // dab. `need` is the least worth taking — the largest recent dab plus half again,
    // enough to ride out stroke-to-stroke variation. With no history, assume the
    // worst: one full-size region, which self-corrects as soon as the first dab lands.
    uint32_t est = vc, need = vc;
    uint32_t mx = 0;
    for (uint32_t i = 0; i < recent_n; i++)
        if (recent_counts[i] > mx) mx = recent_counts[i];
    // Cold start (fresh session, nothing sculpted yet): guess from geometry instead of
    // reserving the whole mesh. A vertex owns about sqrt(3)/2 * edge^2 of surface, so a
    // dab of radius r covers pi r^2 / that; doubled for surface that folds back inside
    // the sphere. The guess never enters the window — the first real count replaces it.
    // It matters because the whole-mesh first region fills the ring on its own, and
    // with reads landing a frame late (GL tickets are asynchronous too now) every dab
    // behind it found no room: 23 whole-mesh fallbacks on one stroke, 2026-09-23.
    // Edge length is sampled from up to 256 triangles spread over the index buffer,
    // so this costs nothing at any level (the mirror's cached mean edge can belong to
    // a previous level, which would under-guess 4x per level).
    double e = 0.0;
    if (!recent_n && r_now > 0.0f) {
        const Mesh& m = ctx.mesh;
        const uint32_t tc = m.tri_count();
        const uint32_t step = std::max(1u, tc / 256u);
        double sum = 0.0;
        uint32_t n = 0;
        for (uint32_t t = 0; t < tc && n < 256u * 3u; t += step) {
            for (int k = 0; k < 3; k++) {
                uint32_t a = m.indices[t * 3 + k], b = m.indices[t * 3 + (k + 1) % 3];
                if (a >= vc || b >= vc) continue;
                double dx = m.pos_x[a] - m.pos_x[b], dy = m.pos_y[a] - m.pos_y[b],
                       dz = m.pos_z[a] - m.pos_z[b];
                sum += std::sqrt(dx * dx + dy * dy + dz * dz);
                n++;
            }
        }
        if (n) e = sum / n;
    }
    if (!recent_n && r_now > 0.0f && e > 0.0) {
        const double guess = 2.0 * 3.14159265 * (double)r_now * (double)r_now
                           / (0.8660254 * e * e);
        mx = (uint32_t)std::min(guess, (double)vc);
        if (mx == 0) mx = 1;
    }
    // A window of nothing but EMPTY dabs (mx 0, recent_n > 0) is history saying "tiny",
    // not a missing one: it takes the 1024 floor. Falling through to the whole-mesh
    // default here was a trap: paint-smoothing a spot the active layer doesn't cover
    // changes nothing, 32 such dabs zero the window, and every dab after reserved and
    // read back the WHOLE mesh. 1.1 GB of readback for one small stroke at L8, the ring
    // full and grown to 22M words (2026-10-18).
    if (mx || recent_n) {
        est = (mx > vc / kCapSlack) ? vc : mx * kCapSlack;
        need = std::min(vc, mx + mx / 2);
        if (est < 1024u) est = 1024u;
        if (need < 1024u) need = 1024u;
    }
    if (est > vc) est = vc;
    if (need > est) need = est;

    // The ring must hold every dab still waiting on its read, not one: reads land a
    // frame or more late and dabs are batched per frame. How many that is depends on
    // the backend — a handful on GL, dozens in the browser, where the first measured
    // L9 session (2026-09-23) filled a 4-dab sizing and fell back on every dab after.
    // So size from the deepest queue actually seen, never below kDabsInFlight. The
    // arena only grows between reads, and never past the device limit.
    const uint32_t depth = (uint32_t)pending_dabs.size() + 2u;
    if (depth > peak_in_flight) peak_in_flight = depth;
    const uint32_t slots = std::max(kDabsInFlight, peak_in_flight);
    cs.ensure_smooth_dirty_buffer(vc, (uint64_t)slots * (need + 1u));
    const uint32_t max_cap = cs.dirty_arena_max_cap();
    if (need > max_cap) need = max_cap;
    // Don't let one comfortable region crowd out the dabs queued behind it: past a
    // share of the ring, settle for `need`.
    const uint32_t share = cs.dirty_arena_ring_words() / slots;
    if (est > share) est = std::max(need, share);
    if (est > max_cap) est = max_cap;
    if (est == 0) return;

    // Never block waiting for room: on the web the callbacks that retire regions are
    // delivered by the event loop, so spinning here deadlocks the frame. Land whatever
    // is already ready, then take the largest gap that still holds `need`, then give up.
    // (A fixed est/4 retry used to live here. At L10 it handed big dabs a region a
    // third short of their real demand, so every one of them overflowed.)
    uint32_t got = est;
    bool ok = cs.dirty_arena_alloc(est, dab_base, dab_footprint);
    if (!ok) {
        drain_dab_readbacks(ctx);
        ok = cs.dirty_arena_alloc(est, dab_base, dab_footprint);
        if (!ok) {
            uint32_t gap = std::min(cs.dirty_arena_max_free_cap(), est);
            if (gap >= need && cs.dirty_arena_alloc(gap, dab_base, dab_footprint)) {
                ok = true;
                got = gap;
            }
        }
    }
    if (!ok) {
        // No region. The kernels still run, so aim their appends at the bit bucket
        // (cap 0 stores no ids) and take the exact-but-slow path for this stroke.
        dirty_overflowed = true;
        cs.set_dirty_region(0, 0);
        std::printf("[arena] no room for a dab region (need %u, live %u of %u words) — "
                    "stroke falls back to a whole-mesh snapshot\n",
                    need, cs.dirty_arena_live, cs.dirty_arena_words);
        return;
    }

    dab_cap = got;
    dab_region_valid = true;
    cs.set_dirty_region(dab_base, dab_cap);
}

void BrushStroke::kick_dab_readback(DabContext& ctx, uint8_t kind) {
    // Symmetry sink: every geometry dab ends here (draw/smooth/crease/pinch),
    // with this dab's touched verts in the GPU dirty list. Re-impose exact
    // X-mirror symmetry over that set before anything reads positions — one
    // projection instead of per-brush symmetry in every producer kernel.
    if (kind == DAB_GEO && ctx.mirror_pairs)
        ctx.compute.dispatch_mirror_project_header(ctx.renderer.vbo_pos,
                                                   ctx.mesh.vertex_count(),
                                                   ctx.compute.smooth_dirty_ssbo);
    // Queue this dab's one-ring for the frame's normals, straight from its region —
    // after the mirror sink, so the twins it moved are in their final place.
    if (kind == DAB_GEO && dab_region_valid && ctx.compute.has_gpu_normals())
        ctx.compute.expand_normals_from(ctx.compute.smooth_dirty_ssbo, dab_base, dab_cap,
                                        ctx.mesh.vertex_count(), ctx.mirror_pairs,
                                        ctx.renderer.ebo);
    // GPU touched list: fold the region into the stroke list and hand it straight
    // back. Queue order makes the reuse safe — the next dab's counter reset and appends
    // are submitted after this fold.
    if (kind == DAB_GEO && gpu_touched) {
        if (dab_region_valid) {
            ComputeState& cs = ctx.compute;
            cs.dispatch_touched_fold(cs.smooth_dirty_ssbo, dab_base, dab_cap,
                                     cs.touched_mark_ssbo, cs.touched_list_ssbo,
                                     cs.touched_stamp, ctx.mesh.vertex_count(),
                                     ctx.mirror_pairs);
            cs.dirty_arena_unalloc(dab_footprint);
            dab_region_valid = false;
            touched_any = true;
        }
        return;
    }
    uint32_t words = 0;
    gpu::ReadTicket tk = dab_region_valid
                       ? ctx.compute.kick_dirty_read(dab_base, dab_cap, words) : 0;
    if (!tk) {
        if (dab_region_valid) {
            ctx.compute.dirty_arena_unalloc(dab_footprint);
            dab_region_valid = false;
        }
        return;
    }
    PendingDab pd;
    pd.tk = tk;
    pd.words = words;
    pd.anchor_x = anchor_pos.x;
    pd.kind = kind;
    pd.cap = dab_cap;
    pd.footprint = dab_footprint;
    pd.vc = ctx.mesh.vertex_count();
    pending_dabs.push_back(pd);
    dab_region_valid = false;   // the pending dab owns the region until its read lands
}

void BrushStroke::drain_dab_readbacks(DabContext& ctx) {
    // Land the move/limb capture list first — dabs applied while it was in flight
    // skipped their bookkeeping, so catch up once here (the affected set is
    // constant for the whole stroke; snap dedups by flag).
    if (move.capture_tk && gpu::ticket_ready(ctx.compute.gpu_dev, move.capture_tk)) {
        ctx.compute.take_count_list_read(move.capture_tk, move.capture_words,
                                         move.affected_list);
        move.capture_tk = 0;
    }
    if (!gpu_touched && move.captured && move.capture_tk == 0 && !move.capture_booked
        && !move.affected_list.empty()) {
        dirty_verts = move.affected_list;
        snap_and_mirror_dirty(*this, ctx, anchor_pos.x);
        post_dab(ctx);
        dirty_verts.clear();
        move.capture_booked = true;
    }

    // Consume landed dab tickets in FIFO order (dab order matters for first-touch
    // snapshots; queue order means earlier tickets land first anyway).
    while (!pending_dabs.empty()) {
        PendingDab pd = pending_dabs.front();
        if (!gpu::ticket_ready(ctx.compute.gpu_dev, pd.tk)) break;
        pending_dabs.erase(pending_dabs.begin());
        dirty_verts.clear();

        // TRIPWIRE: these ids are indices into the mesh as it was when the dab was
        // issued. If the vertex count has changed since, an undo or level switch has
        // renumbered everything and the ids are meaningless — applying them displaces
        // whatever vertices now happen to hold those indices. Drop the dab instead,
        // and say so: undo is deferred while reads are pending precisely so this
        // cannot happen, so if this ever prints, that deferral has a hole in it.
        if (pd.vc != ctx.mesh.vertex_count()) {
            std::printf("[cull] TRIPWIRE: dab issued at %u verts landed at %u — ids "
                        "dropped rather than applied to a renumbered mesh\n",
                        pd.vc, ctx.mesh.vertex_count());
            ctx.compute.dirty_arena_retire(pd.footprint);
            dirty_overflowed = true;   // force the exact-but-slow whole-mesh snapshot
            continue;
        }

        uint32_t total = 0;
        bool took;
        {
            ScopedStage _stage(StageTimers::S_TAKE);
            took = ctx.compute.take_count_list_read(pd.tk, pd.words, dirty_verts, &total);
        }
        // Retire before any early-out: the region is done either way, and leaving it
        // live is what silently wraps the ring onto a region still being read.
        ctx.compute.dirty_arena_retire(pd.footprint);
        if (!took) continue;
        if (total > pd.cap) {
            // The region was too small and the surplus ids are gone. Recover exactly,
            // once, then carry on with the truncated list — the snapshot is what undo
            // needs; normals re-settle on the next dab.
            std::printf("[arena] dab overflowed its region: %u ids into a %u-id region "
                        "— whole-mesh snapshot for this stroke\n", total, pd.cap);
            dirty_overflowed = true;
            if (!snapped_whole_mesh) {
                snapshot_whole_mesh(*this, ctx, pd.kind);
                snapped_whole_mesh = true;
            }
            // The layer composite missed the surplus too (see composite_after_color_dab).
            if (pd.kind == DAB_COLOR && pd.vc == ctx.mesh.vertex_count())
                ctx.compute.dispatch_color_composite_all(pd.vc);
        }
        // Feed the window from EVERY dab, overflowed ones included. `total` is the true
        // count either way — the counter runs past `cap` on purpose so the CPU can see
        // how short the region was. Learning only from dabs that fit is a trap that
        // sustains itself: once the estimate is too small every dab overflows, none of
        // them corrects it, and the region stays at the floor. A session on 2026-09-17
        // produced 48 consecutive overflows all into the same 1024-id region that way,
        // each one paying for a whole-mesh snapshot.
        recent_counts[recent_head] = total;
        recent_head = (recent_head + 1u) % kCountWindow;
        if (recent_n < kCountWindow) recent_n++;
        g_dirty_hist.record((uint32_t)dirty_verts.size(), pd.words, vertex_count);
        // On the raw GPU list, before snap_and_mirror_dirty appends pair-map twins —
        // the twins are not what the dab's own kernels dispatched over.
        g_dirty_hist.record_blocks(dirty_verts, vertex_count);
        if (dirty_verts.empty()) continue;
        if (pd.kind == DAB_GEO) {
            snap_and_mirror_dirty(*this, ctx, pd.anchor_x);
            post_dab(ctx);
        } else if (pd.kind == DAB_MASK) {
            if (mask.snap_flag.empty()) {
                mask.snap_flag.assign(vertex_count, false);
                mask.snap.assign(vertex_count, 0.0f);
            }
            for (uint32_t v : dirty_verts) {
                if (v >= vertex_count) continue;
                if (!mask.snap_flag[v]) {
                    mask.snap_flag[v] = true;
                    mask.snap[v] = (v < (uint32_t)ctx.mesh.mask.size()) ? ctx.mesh.mask[v] : 0.0f;
                    mask.snap_list.push_back(v);
                }
            }
        } else if (pd.kind == DAB_COLOR) {
            if (color.snap_flag.empty()) {
                color.snap_flag.assign(vertex_count, false);
                color.snap.assign(vertex_count, 0xFFFFFFFFu);
            }
            for (uint32_t v : dirty_verts) {
                if (v >= vertex_count) continue;
                if (!color.snap_flag[v]) {
                    color.snap_flag[v] = true;
                    color.snap[v] = (v < (uint32_t)ctx.mesh.color.size()) ? ctx.mesh.color[v] : 0xFFFFFFFFu;
                    color.snap_list.push_back(v);
                }
            }
        } else {   // DAB_DENSITY — unpainted verts default to the neutral 0.5
            if (density.snap_flag.empty()) {
                density.snap_flag.assign(vertex_count, false);
                density.snap.assign(vertex_count, 0.5f);
            }
            for (uint32_t v : dirty_verts) {
                if (v >= vertex_count) continue;
                if (!density.snap_flag[v]) {
                    density.snap_flag[v] = true;
                    density.snap[v] = (v < (uint32_t)ctx.mesh.density.size()) ? ctx.mesh.density[v] : 0.5f;
                    density.snap_list.push_back(v);
                }
            }
        }
        dirty_verts.clear();
    }
}

BrushStroke::BrushStroke()
    : region_x(0), region_y(0), region_w(0), region_h(0)
    , cached_w(0), cached_h(0)
    , screen_w(0), screen_h(0)
    , anchor_valid(false)
    , anchor_world_radius(0.0f)
    , anchor_cos_tilt(1.0f)
    , crease_axis_valid(false)
    , crease_axis_conf(1.0f)
    , crease_hist_n(0)
    , crease_hist_head(0)
    , crease_path_s(0.0f)
    , cyl_axis_x(0.0f), cyl_axis_y(0.0f), cyl_axis_z(0.0f)
    , screen_slack(1.0f)
    , last_stroke_valid(false)
    , stroke_level(0), stroke_disp_index(-1), stroke_writes_to_base(true), stroke_sign(0)
    , compute(nullptr)
    , gpu_normals_deferred(false)
    , gpu_positions_deferred(false)
    , gpu_mask_deferred(false)
    , gpu_color_deferred(false)
    , gpu_density_deferred(false)
    , phase(StrokePhase::NONE), needs_mesh_update(false), vertex_count(0)
{
    pending_dabs.reserve(64);   // dabs in flight ≈ dabs/frame × readback latency — tiny
}

void BrushStroke::set_anchor(const Mesh& mesh, const Camera& cam,
                              float cursor_x, float cursor_y, float brush_radius,
                              int screen_h, Renderer& renderer, bool want_area_depth,
                              bool want_form) {
    anchor_valid = false;
    area_plane_valid = false;
    int cx = (int)cursor_x;
    int cy = (int)cursor_y;
    if (cx < 0 || cx >= screen_w || cy < 0 || cy >= screen_h) return;

    // Cursor samples come from the renderer's plane cache — no in-frame readback
    // on either backend. Not-landed-yet (1–2 frames after the screen-buffer render)
    // skips the dab.
    uint32_t tid;
    float nx, ny, nz;

    if (!renderer.sample_triid(cx, cy, &tid)) return;
    float norm_pixel[3];
    if (!renderer.sample_normal(cx, cy, norm_pixel)) return;
    nx = norm_pixel[0];
    ny = norm_pixel[1];
    nz = norm_pixel[2];

    // Active entity's tris start at 0 in the pick FBO. tid is just the on-model hit test.
    if (tid == 0xFFFFFFFF || tid >= mesh.tri_count()) return;

    // Anchor world position from the FRESH GPU depth at the cursor pixel, unprojected
    // through the camera (same reconstruction as insert_controller's on-model hit).
    // Sourcing this from the pick FBO instead of interpolating CPU mesh.pos keeps the
    // anchor correct once the pen-up readback is deferred and mesh.pos goes stale
    // (blood-moon 3b-iv 2c): the depth buffer is rendered from the live VBO every
    // pen-down, so it tracks the GPU surface; mesh.pos no longer will. Behavior-neutral
    // while mesh.pos is still fresh — depth and mesh.pos describe the same surface point.
    //
    // NOTE: the lateral screen scale depends on the projection — fixed by the orbit
    // `distance` under ortho, proportional to the per-pixel depth under perspective.
    // Both live behind cam.half_height_at(), so the in-plane offset asks it for the
    // scale AT `hit_depth`; `hit_depth` also places the point along the view axis.
    // (linear depth = fwd · (world − cam_pos), what the pick FBO writes.)
    // Surface normal first: the tilt it implies sizes the sub-pixel depth tap's
    // discontinuity guard below, so it has to be known before the depth is read.
    float nlen = std::sqrt(nx*nx + ny*ny + nz*nz);
    if (nlen > 1e-6f) {
        cyl_axis_x = nx / nlen;
        cyl_axis_y = ny / nlen;
        cyl_axis_z = nz / nlen;
    } else {
        cyl_axis_x = 0.0f; cyl_axis_y = 1.0f; cyl_axis_z = 0.0f;
    }

    float aspect = (float)screen_w / (float)screen_h;
    Vec3 fwd      = cam.get_view_direction();
    Vec3 world_up = {0.0f, 1.0f, 0.0f};
    Vec3 right    = fwd.cross(world_up).normalized();
    Vec3 up       = right.cross(fwd).normalized();
    Vec3 cam_pos  = cam.get_position();

    // Provisional scale, taken at the orbit target. Under ortho this IS the scale at
    // every depth and nothing below revises it. Under perspective the real scale needs
    // hit_depth, which is not sampled yet — but the only consumer before that point is
    // the discontinuity guard, a tolerance that a target-depth estimate serves fine.
    // It also stands as the fallback radius on the guard's early-out path below.
    float world_per_pixel = (2.0f * cam.half_height()) / (float)screen_h;
    anchor_world_radius = brush_radius * world_per_pixel;

    // How far the surface is turned away from the view plane. Drives the sub-pixel
    // guard here, the scan-box slack below, and (via anchor_cos_tilt) the caller's
    // choice of push direction.
    anchor_cos_tilt = std::abs(fwd.x * cyl_axis_x + fwd.y * cyl_axis_y + fwd.z * cyl_axis_z);
    screen_slack = std::min(3.0f, 1.0f / std::max(anchor_cos_tilt, 0.33f));

    // Sub-pixel depth. Nearest-tapping at (int)cursor quantised the anchor onto
    // pixel centres; unprojected onto a surface tilted t away, that error becomes
    // (1 px)/cos(t) of travel ALONG the surface — for a 50 px brush at 80 deg it is
    // ~12% of the brush radius, re-rolled every dab. Crease then differences two
    // consecutive anchors ~0.25 R apart to get its squeeze axis, which turns that
    // 12% into tens of degrees of axis swing. This is the wobble at its source.
    //
    // The guard scales with tilt: a continuous surface legitimately changes depth by
    // world_per_pixel*tan(t) per pixel, so allow several of those before declaring a
    // discontinuity and falling back to the nearest tap.
    float ct        = std::max(anchor_cos_tilt, 0.05f);
    float tan_tilt  = std::sqrt(std::max(0.0f, 1.0f - ct * ct)) / ct;
    float max_spread = world_per_pixel * (4.0f + 4.0f * tan_tilt);

    float hit_depth = 0.0f;
    if (!renderer.sample_depth_bilinear(cursor_x, cursor_y, &hit_depth, max_spread)) return;

    // The depth is known now, so re-take the lateral scale where the dab actually
    // lands. Under ortho half_height_at() ignores its argument and both of these are
    // byte-identical to the provisional pair above; under perspective this is the
    // foreshortening that keeps a dab the same *world* size as the surface recedes.
    float half_h = cam.half_height_at(hit_depth);
    float half_w = half_h * aspect;
    world_per_pixel = (2.0f * half_h) / (float)screen_h;
    anchor_world_radius = brush_radius * world_per_pixel;

    // NDC from the true float cursor, not the truncated pixel — the whole point.
    float ndc_x  = 2.0f * cursor_x / (float)screen_w - 1.0f;
    float ndc_y  = 1.0f - 2.0f * cursor_y / (float)screen_h;
    anchor_pos = cam_pos + fwd * hit_depth
               + right * (ndc_x * half_w) + up * (ndc_y * half_h);

    // Area normal over ~0.6 of the dab. Smaller than the brush on purpose: averaged
    // over the whole footprint the plane stops tracking curvature and large dabs
    // flatten what they should follow. Falls back to the point normal off-model.
    // When asked (Clay), the same disc also averages depth: unprojecting the mean
    // {px, py, depth} gives the mean surface point — exactly, under ortho, because
    // unprojection is linear there and the mean commutes through it. Under perspective
    // it does not: the lateral term is ndc*depth, so the mean of the products is off by
    // the covariance between the two. That vanishes on a flat or symmetric footprint
    // and stays second-order on a curved one over a disc this small (0.6 R), which is
    // why this is left as an average of samples rather than an average of unprojections
    // — the latter would mean unprojecting every pixel in the disc, in the hot path.
    float an[3], avg[3];
    if (renderer.sample_area_normal(cx, cy, (int)(brush_radius * 0.6f), an,
                                    want_area_depth ? avg : nullptr)) {
        area_normal_x = an[0]; area_normal_y = an[1]; area_normal_z = an[2];
        if (want_area_depth) {
            float andc_x = 2.0f * avg[0] / (float)screen_w - 1.0f;
            float andc_y = 1.0f - 2.0f * avg[1] / (float)screen_h;
            float ahalf_h = cam.half_height_at(avg[2]);
            float ahalf_w = ahalf_h * aspect;
            area_plane_point = cam_pos + fwd * avg[2]
                             + right * (andc_x * ahalf_w) + up * (andc_y * ahalf_h);
            area_plane_valid = true;
        }
    } else {
        area_normal_x = cyl_axis_x; area_normal_y = cyl_axis_y; area_normal_z = cyl_axis_z;
    }

    // Inflate's form. Pushing each vert along its own normal blows small detail apart:
    // a wrinkle's walls point every which way, so they get pushed every which way. The
    // swell we want is the FORM's: fit a sphere to the pen-down surface under the whole
    // dab (plane cache taps, unprojected) and push radially from its centre. Nearby
    // verts then move nearly in parallel, so detail rides along unchanged while the
    // area grows. Flat ground: the centre sits far below and the push is nearly
    // straight. Algebraic (Kasa) fit, linear: |q - c|^2 = r^2 becomes
    // 2 c.q - s = |q|^2 with s = |c|^2 - r^2, in dab-local units (q = (p - anchor) / R)
    // so the 4x4 stays well conditioned. On flat data the depth of c is undetermined;
    // a light pull toward a point 4 R below the anchor settles it.
    // That pull is far too strong for a limb thinner than the dab: the centre lands way
    // behind it, everything goes the same way, and the sides stay flat. There each vert's
    // own normal is the right push, all round. So the more the form turns under the brush,
    // the smaller the sphere's share (|form_sign|). The turn comes from a line fitted
    // through normal against position, R / radius on anything round; wrinkles tilt the
    // normals both ways alike and drop out of it.
    form_sign = 0.0f;
    if (want_form && renderer.plane_valid) {
        static const bool form_on = [] {
            const char* e = std::getenv("CHISEL_INFLATE_FORM");
            return !(e && e[0] == '0');
        }();
        const float Rw = anchor_world_radius;
        int r = (int)brush_radius;
        if (r < 2) r = 2;
        const int step = std::max(1, r / 16);           // at most ~33x33 taps
        double M[4][5] = {};                            // normal equations, augmented
        double wsum = 0.0;
        double sq[2] = {}, sn[2] = {}, sqq[3] = {}, sqn[2][2] = {};   // screen right / up
        int hits = 0;
        for (int y = cy - r; form_on && y <= cy + r; y += step) {
            if (y < 0 || y >= renderer.plane_h) continue;
            for (int x = cx - r; x <= cx + r; x += step) {
                if (x < 0 || x >= renderer.plane_w) continue;
                const float dx = (float)(x - cx) / (float)r, dy = (float)(y - cy) / (float)r;
                const float d2 = dx * dx + dy * dy;
                if (d2 > 1.0f) continue;
                const size_t i = (size_t)y * renderer.plane_w + x;
                const float* n = &renderer.plane_norm[i * 3];
                const float l2 = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
                if (!(l2 >= 0.25f && l2 <= 4.0f)) continue;     // background / bad texel
                const float d = renderer.plane_depth[i];
                // Another surface seen past the dab's (a body behind a finger) is not
                // this form: keep taps within a band around the anchor's depth.
                if (!std::isfinite(d) || std::fabs(d - hit_depth) > 1.5f * Rw) continue;
                const float hh = cam.half_height_at(d), hw = hh * aspect;
                const float ndx = 2.0f * ((float)x + 0.5f) / (float)screen_w - 1.0f;
                const float ndy = 1.0f - 2.0f * ((float)y + 0.5f) / (float)screen_h;
                const Vec3 p = cam_pos + fwd * d + right * (ndx * hw) + up * (ndy * hh);
                const Vec3 q = (p - anchor_pos) * (1.0f / Rw);
                const double a[4] = { 2.0 * q.x, 2.0 * q.y, 2.0 * q.z, -1.0 };
                const double t = (double)q.dot(q), w = 1.0 - d2;
                for (int ii = 0; ii < 4; ii++) {
                    for (int jj = 0; jj < 4; jj++) M[ii][jj] += w * a[ii] * a[jj];
                    M[ii][4] += w * a[ii] * t;
                }
                const double il = 1.0 / std::sqrt((double)l2);
                const double qs[2] = { q.dot(right), q.dot(up) };
                const double ns[2] = { (n[0] * right.x + n[1] * right.y + n[2] * right.z) * il,
                                       (n[0] * up.x + n[1] * up.y + n[2] * up.z) * il };
                for (int ii = 0; ii < 2; ii++) {
                    sq[ii] += w * qs[ii];
                    sn[ii] += w * ns[ii];
                    for (int jj = 0; jj < 2; jj++) sqn[ii][jj] += w * qs[ii] * ns[jj];
                }
                sqq[0] += w * qs[0] * qs[0];
                sqq[1] += w * qs[0] * qs[1];
                sqq[2] += w * qs[1] * qs[1];
                wsum += w;
                hits++;
            }
        }
        if (hits >= 12) {
            const double an[3] = { area_normal_x, area_normal_y, area_normal_z };
            const double K = 4.0, lam = 0.01 * wsum;
            for (int k = 0; k < 3; k++) { M[k][k] += lam; M[k][4] += lam * (-an[k] * K); }
            bool ok = true;
            for (int col = 0; col < 4 && ok; col++) {        // Gauss, partial pivot
                int piv = col;
                for (int rr = col + 1; rr < 4; rr++)
                    if (std::fabs(M[rr][col]) > std::fabs(M[piv][col])) piv = rr;
                if (std::fabs(M[piv][col]) < 1e-12 * wsum) { ok = false; break; }
                if (piv != col) for (int k = 0; k < 5; k++) std::swap(M[col][k], M[piv][k]);
                for (int rr = 0; rr < 4; rr++) {
                    if (rr == col) continue;
                    const double f = M[rr][col] / M[col][col];
                    for (int k = col; k < 5; k++) M[rr][k] -= f * M[col][k];
                }
            }
            if (ok) {
                const double c[3] = { M[0][4] / M[0][0], M[1][4] / M[1][1], M[2][4] / M[2][2] };
                if (std::isfinite(c[0]) && std::isfinite(c[1]) && std::isfinite(c[2])) {
                    form_center = anchor_pos + Vec3((float)c[0], (float)c[1], (float)c[2]) * Rw;
                    form_sign = (c[0] * an[0] + c[1] * an[1] + c[2] * an[2]) < 0.0 ? 1.0f : -1.0f;
                    // slope of normal over position (2x2), its most convex direction
                    const double xx = sqq[0] - sq[0] * sq[0] / wsum + 1e-4 * wsum;
                    const double xy = sqq[1] - sq[0] * sq[1] / wsum;
                    const double yy = sqq[2] - sq[1] * sq[1] / wsum + 1e-4 * wsum;
                    double g[2][2];
                    for (int ii = 0; ii < 2; ii++)
                        for (int jj = 0; jj < 2; jj++) g[ii][jj] = sqn[ii][jj] - sq[ii] * sn[jj] / wsum;
                    const double det = xx * yy - xy * xy;
                    const double s00 = (yy * g[0][0] - xy * g[1][0]) / det;
                    const double s11 = (xx * g[1][1] - xy * g[0][1]) / det;
                    const double s01 = 0.5 * ((yy * g[0][1] - xy * g[1][1]) + (xx * g[1][0] - xy * g[0][0])) / det;
                    const double turn = 0.5 * (s00 + s11)
                                      + std::sqrt(0.25 * (s00 - s11) * (s00 - s11) + s01 * s01);
                    // 1.25: a form 1.6 dabs thick, all sphere. 2.5: 0.8 of a dab, all own normal.
                    double f = (turn - 1.25) / 1.25;
                    f = f > 0.0 ? (f < 1.0 ? f : 1.0) : 0.0;
                    form_sign *= (float)(1.0 - f * f * (3.0 - 2.0 * f));
                }
            }
        }
    }

    // (anchor_world_radius / anchor_cos_tilt / screen_slack are computed above — the
    // sub-pixel depth guard needs them before the depth tap.)
    // Backstop: one non-finite number here turns every vert in the dab into NaN (sent
    // to the origin on export) and the next dabs and smooths spread it. The plane-cache
    // readers already refuse bad texels; this catches anything else. Skip the dab.
    if (!(std::isfinite(anchor_pos.x) && std::isfinite(anchor_pos.y) && std::isfinite(anchor_pos.z)
          && std::isfinite(cyl_axis_x) && std::isfinite(cyl_axis_y) && std::isfinite(cyl_axis_z)
          && std::isfinite(area_normal_x) && std::isfinite(area_normal_y) && std::isfinite(area_normal_z)
          && std::isfinite(anchor_world_radius))) {
        static int nan_logs = 0;
        if (nan_logs < 20) { nan_logs++; fprintf(stderr, "[brush] non-finite anchor, dab skipped\n"); }
        return;
    }
    if (area_plane_valid && !(std::isfinite(area_plane_point.x) && std::isfinite(area_plane_point.y)
                              && std::isfinite(area_plane_point.z)))
        area_plane_valid = false;
    anchor_valid = true;
    last_stroke_pos = anchor_pos;
    last_stroke_valid = true;
}

void BrushStroke::blended_push_normal(float out[3]) const {
    // smoothstep(0.30 -> 0.70) on cos(tilt), inverted: 0 face-on, 1 edge-on.
    float t = (0.70f - anchor_cos_tilt) / (0.70f - 0.30f);
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    float k = t * t * (3.0f - 2.0f * t);

    float bx = cyl_axis_x + (area_normal_x - cyl_axis_x) * k;
    float by = cyl_axis_y + (area_normal_y - cyl_axis_y) * k;
    float bz = cyl_axis_z + (area_normal_z - cyl_axis_z) * k;

    float len = std::sqrt(bx*bx + by*by + bz*bz);
    if (len > 1e-6f) {
        out[0] = bx / len; out[1] = by / len; out[2] = bz / len;
    } else {
        // Point and area normal cancelled (the disc straddled a fold). The point
        // normal is at least a real surface direction.
        out[0] = cyl_axis_x; out[1] = cyl_axis_y; out[2] = cyl_axis_z;
    }
}

float BrushStroke::falloff(float dist, float radius, float hardness) const {
    if (dist >= radius) return 0.0f;
    float t = dist / radius;
    float inner = 0.15f + hardness * 0.55f;
    if (t <= inner) return 1.0f;
    float blend = (t - inner) / (1.0f - inner + 1e-6f);
    blend = blend * blend * (3.0f - 2.0f * blend);
    return 1.0f - blend;
}

void BrushStroke::set_alpha_dab(DabContext& ctx, bool allow, bool decal) {
    // Round brush unless the calling brush supports alphas (draw/clay/stipple/mask/paint)
    // AND a stamp is selected AND uploaded (tex_w > 1 means the 1x1 dummy has been
    // replaced). Clay ignores the picker — it always stamps Square (the main loop
    // keeps that uploaded while Clay is current), so active_alpha doesn't gate it.
    // Writing enabled=false keeps the kernels' sample_alpha returning 1.0, so
    // nothing changes for the default brush.
    bool is_clay = ctx.input.current_brush == BrushType::CLAY;
    bool enabled = allow && (is_clay || ctx.input.active_alpha > 0)
                   && ctx.compute.alpha_tex_w > 1;
    if (!enabled || anchor_world_radius <= 0.0f) {
        float t[3] = {1.0f, 0.0f, 0.0f}, b[3] = {0.0f, 1.0f, 0.0f};
        ctx.compute.set_alpha_frame(t, b, 0.0f, false);
        return;
    }

    // A decal is projected from the camera, the way the cursor shows it: its frame is
    // the screen's right and DOWN (image rows run top to bottom), turned by its angle
    // and by Stipple's random spin. No surface tilt, no rake.
    if (decal) {
        float vm[16];
        ctx.cam.get_view_matrix(vm);
        Vec3 t = Vec3(vm[0], vm[4], vm[8]).normalized();
        Vec3 b = (Vec3(vm[1], vm[5], vm[9]) * -1.0f).normalized();
        const float a = ctx.input.decal_angle + stamp_spin, cs = std::cos(a), sn = std::sin(a);
        const Vec3 tr = t * cs + b * sn;
        b = b * cs - t * sn;
        t = tr;
        const float tf[3] = {t.x, t.y, t.z}, bf[3] = {b.x, b.y, b.z};
        ctx.compute.set_alpha_frame(tf, bf, 0.5f / anchor_world_radius, true);
        return;
    }

    // Stamp plane = surface tangent plane at the anchor (cyl_axis is the area normal).
    // Orient it to the screen: project the camera right/up onto that plane so the
    // stamp reads upright from the current view.
    Vec3 n = Vec3(cyl_axis_x, cyl_axis_y, cyl_axis_z).normalized();
    float vm[16];
    ctx.cam.get_view_matrix(vm);
    Vec3 right = {vm[0], vm[4], vm[8]};
    Vec3 up    = {vm[1], vm[5], vm[9]};
    Vec3 t = right - n * right.dot(n);
    if (t.length() < 1e-5f) t = up - n * up.dot(n);
    t = t.normalized();
    Vec3 b = n.cross(t).normalized();

    // Travel since the previous dab, projected into the stamp plane (du along t,
    // dv along b). Drives the rake (stroke-direction follow).
    Vec3 d = stamp_prev_valid ? (anchor_pos - stamp_prev_anchor) : Vec3(0.0f, 0.0f, 0.0f);
    float du = d.dot(t), dv = d.dot(b);

    // Rake (Clay): ease the stamp toward the stroke's travel direction. Dabs closer
    // than 2% of the radius keep the last angle so a resting pen doesn't jitter it.
    if (is_clay && stamp_prev_valid) {
        float min_step = 0.02f * anchor_world_radius;
        if (du * du + dv * dv > min_step * min_step) {
            float target = std::atan2(dv, du);
            if (!stamp_rake_valid) {
                stamp_rake_angle = target;
                stamp_rake_valid = true;
            } else {
                float diff = target - stamp_rake_angle;  // shortest arc, wrapped to [-pi, pi)
                diff -= 6.2831853f * std::floor((diff + 3.14159265f) / 6.2831853f);
                stamp_rake_angle += diff * 0.25f;
            }
        }
    }

    stamp_prev_anchor = anchor_pos;
    stamp_prev_valid = true;

    // Stamp spin: rotate the frame about n by the rake angle. The kernel's mirror-X
    // pass flips tang.x/bitan.x after this, so mirrored dabs get the reflected
    // rotation for free.
    float total = (is_clay && stamp_rake_valid ? stamp_rake_angle : 0.0f) + stamp_spin;
    if (total != 0.0f) {
        float cs = std::cos(total), sn = std::sin(total);
        Vec3 tr = t * cs + b * sn;
        b = b * cs - t * sn;
        t = tr;
    }

    float inv_diam = 0.5f / anchor_world_radius;
    float tf[3] = {t.x, t.y, t.z};
    float bf[3] = {b.x, b.y, b.z};
    ctx.compute.set_alpha_frame(tf, bf, inv_diam, true);
}


void BrushStroke::begin(Renderer& renderer, const Camera& cam,
                        float screen_x, float screen_y, float brush_radius,
                        int screen_w_in, int screen_h_in, uint32_t vert_count,
                        const MultiresStack& multires, BrushType brush_type,
                        uint32_t entity_id, MultiresGPU& mgpu,
                        bool screen_buffers_fresh) {
    phase = StrokePhase::BEGIN;
    needs_mesh_update = false;
    // post_frame is only reached on frames that actually ran dabs, so it cannot be the
    // only thing that re-arms this: an undo or a subdiv switch between strokes would
    // leave the next dab selecting against boxes built before the change.
    blocks_need_rebuild = true;
    // Per-stroke arena state. The count window is deliberately NOT cleared — it
    // carries across strokes so a stroke does not reopen with full-size reads.
    dirty_overflowed = false;
    snapped_whole_mesh = false;
    dab_region_valid = false;
    dab_base = dab_cap = dab_footprint = 0;

    // Drop any leftover async dab tickets from an aborted stroke (mode switches can
    // force phase=NONE without finalize); their bookkeeping context is gone.
    for (PendingDab& pd : pending_dabs)
        gpu::ticket_drop(renderer.gpu_dev, pd.tk);
    pending_dabs.clear();
    if (move.capture_tk) {
        gpu::ticket_drop(renderer.gpu_dev, move.capture_tk);
        move.capture_tk = 0;
    }

    vertex_count = vert_count;
    stroke_entity_id = entity_id;
    last_dab_x = screen_x;
    last_dab_y = screen_y;

    screen_w = screen_w_in;
    screen_h = screen_h_in;

    stroke_level = multires.current_level;
    stroke_writes_to_base = (stroke_level == multires.base_level);
    stroke_disp_index = stroke_writes_to_base ? -1 : (stroke_level - multires.base_level - 1);
    stroke_sign = 0;

    dirty_verts.clear();
    gpu_dirty.clear();

    anchor_valid = false;
    crease_prev_valid = false;
    crease_axis_valid = false;
    crease_axis_conf = 1.0f;
    crease_hist_n = 0;
    crease_hist_head = 0;
    crease_path_s = 0.0f;
    stamp_prev_valid = false;
    stamp_rake_valid = false;
    stamp_rake_angle = 0.0f;
    stamp_spin = 0.0f;
    {
        static uint32_t strokes = 0;
        uint64_t t = (uint64_t)std::chrono::steady_clock::now().time_since_epoch().count();
        uint32_t seed = (uint32_t)(t ^ (t >> 32)) ^ (++strokes * 0x9E3779B9u);
        seed = (uint32_t)recorder::value("stipple_seed", (double)seed);   // a replay scatters the same dots
        stipple_rng = seed ? seed : 0x9E3779B9u;
    }
    stipple_stamp_n = stipple_rng & 1u;

    // GPU touched list: the stroke's touched set is built on the GPU and its undo
    // capture never leaves it. Needs everything the pen-up GPU path uses — the diff
    // against the resident level, the adjacency, and the GPU normals expansion (the
    // undo apply expands normals from ids it never sees on the CPU). Anything missing
    // keeps the per-dab reads for this stroke.
    gpu_touched = compute && compute->supported && compute->has_gpu_touched()
                  && compute->has_gpu_normals() && compute->has_multires_diff()
                  && mgpu.supported && mgpu.level == stroke_level
                  && compute->adjacency_vertex_count == vert_count
                  && brush_type != BrushType::MASK && brush_type != BrushType::PAINT;
    touched_any = touched_lost = false;
    snap_list.clear();
    if (gpu_touched) {
        compute->begin_touched_stroke(vert_count);
        // Nothing reads the per-vertex snapshots on this path. Filling them cost four
        // whole-mesh arrays per pen-down (~136 MB of writes at L10).
        snap_flag.clear();
        snap_x.clear();
        snap_y.clear();
        snap_z.clear();
    } else {
        snap_flag.assign(vert_count, false);
        snap_x.assign(vert_count, 0.0f);
        snap_y.assign(vert_count, 0.0f);
        snap_z.assign(vert_count, 0.0f);
    }
    bench::pd_mark(gpu_touched ? "begin: touched list (gpu)" : "begin: cpu snapshots (NOT gpu)");

    mask.reset();
    color.reset();
    density.reset();

    // The sculpt latch normally guarantees the idle path just rendered these for
    // this exact camera/mesh — reuse them (and the landed plane cache). Only a
    // press that slipped through on a retained latch (stale buffers) re-renders;
    // its first dab then anchors when the re-kicked plane cache lands.
    if (!screen_buffers_fresh)
        renderer.render_screen_buffers(cam, screen_w, screen_h);
    bench::pd_mark(screen_buffers_fresh ? "begin: screen buffers (reused)" : "begin: screen buffers RE-RENDER");

    // Freeze per-vertex normals for the entire stroke. Draw_accum reads
    // displacement direction from this snapshot — without it, each dab would
    // displace along the live vbo_norm, which compute_normals has already
    // tilted toward the camera. That feedback loop produces folded triangles
    // on long strokes near silhouettes.
    if (compute && compute->supported
        && (brush_type == BrushType::DRAW
            || brush_type == BrushType::CLAY
            || brush_type == BrushType::INFLATE
            || brush_type == BrushType::CREASE
            || brush_type == BrushType::PINCH
            || brush_type == BrushType::STIPPLE)) {
        compute->snapshot_stroke_normals(renderer.vbo_norm, vert_count);
    }
    bench::pd_mark("begin: normals snapshot");

    // Phase 2a (GPU-resident undo): snapshot the pen-down VBO positions so the
    // pen-up diff shader can reproject world deltas into disp/base on the GPU.
    // Geometry brushes only — MASK/PAINT don't touch positions. Pure capture for
    // now (no consumer yet), gated on compute support so it's behavior-neutral.
    if (compute && compute->supported && mgpu.supported
        && brush_type != BrushType::MASK
        && brush_type != BrushType::PAINT) {
        mgpu.snapshot_positions(renderer.vbo_pos, vert_count);
    }
    bench::pd_mark("begin: positions snapshot");

    // Only the CPU mask fallback (apply_mask → walk_brush_region) ever reads these
    // full-screen buffers. MOVE gets its anchor from set_anchor's per-dab 1x1 reads,
    // and GPU mask (apply_mask_gpu) paints directly on the VBO — neither consumes
    // cached_triid/cached_bary. So gate the ~100MB blocking read to exactly the case
    // that uses it: MASK with no GPU mask program available. (matches main.cpp:958)
    bool need_fullscreen = (brush_type == BrushType::MASK)
                           && !(compute && compute->supported && compute->has_mask());
    if (need_fullscreen) {
        int total_pixels = screen_w * screen_h;
        cached_triid.resize(total_pixels);
        cached_bary.resize(total_pixels * 2);
        renderer.read_triid_region(0, 0, screen_w, screen_h, cached_triid.data());
        renderer.read_bary_region(0, 0, screen_w, screen_h, cached_bary.data());
    } else {
        cached_triid.clear();
        cached_bary.clear();
    }

    cached_w = screen_w;
    cached_h = screen_h;

    // Move-only CPU fallback buffers
    if (brush_type == BrushType::MOVE) {
        disp_x.assign(vert_count, 0.0f);
        disp_y.assign(vert_count, 0.0f);
        disp_z.assign(vert_count, 0.0f);
        disp_weight.assign(vert_count, 0.0f);
    } else {
        disp_x.clear();
        disp_y.clear();
        disp_z.clear();
        disp_weight.clear();
    }
    // Both grab brushes capture-once; clear the sticky state at stroke start.
    if (brush_type == BrushType::MOVE || brush_type == BrushType::LIMB
        || brush_type == BrushType::POSE || brush_type == BrushType::CLIP) {
        move.reset(vert_count);
        pose.on = false;   // set again by the first pose dab
    }
}


// --- GPU dispatch methods ---

void BrushStroke::apply_smooth(DabContext& ctx, float dab_x, float dab_y,
                                float strength, float hardness) {

    // Reserve this dab's dirty-list region before any kernel can append to it.
    begin_dab(ctx);
    dirty_verts.clear();

    if (!ctx.compute.supported || !ctx.compute.has_smooth()
        || ctx.compute.adjacency_vertex_count == 0) {
        return;
    }

    set_anchor(ctx.mesh, ctx.cam, dab_x, dab_y, ctx.eff_brush_size, ctx.win_h, ctx.renderer);
    if (!anchor_valid) return;

    ctx.compute.ensure_accum_buffer(ctx.vertex_count);

    SmoothAccumParams sp;
    sp.anchor_x = anchor_pos.x;
    sp.anchor_y = anchor_pos.y;
    sp.anchor_z = anchor_pos.z;
    sp.world_radius = anchor_world_radius;
    sp.hardness = hardness;
    sp.strength = strength * 0.64f;
    sp.iterations = 3;
    sp.vertex_count = ctx.mesh.vertex_count();
    sp.tri_count = ctx.mesh.tri_count();
    // Geometric mirror: a second smoothing lobe at the reflected anchor. Unlike the
    // displacement brushes there is no direction to reflect — a Laplacian pulls each
    // vert toward its own 1-ring — so the reflected anchor is the whole of it.
    sp.anchor_b_x = -anchor_pos.x;
    sp.anchor_b_y =  anchor_pos.y;
    sp.anchor_b_z =  anchor_pos.z;
    sp.use_b = (ctx.mirror_x && !ctx.mirror_pairs) ? 1 : 0;
    sp.mirror_pairs = ctx.mirror_pairs;

    BrushRegion rgn = compute_brush_region(dab_x, dab_y, ctx.eff_brush_size, screen_slack, ctx.win_w, ctx.win_h);
    sp.region_x = rgn.x;
    sp.region_y = rgn.y;
    sp.region_w = rgn.w;
    sp.region_h = rgn.h;
    sp.screen_h = ctx.win_h;

    set_alpha_dab(ctx, false);
    ctx.compute.dispatch_smooth(sp, ctx.renderer.vbo_pos, ctx.renderer.ebo);

    // No end-of-dab mirror pass either way. In topological mode dispatch_smooth
    // re-imposes the reflection after every iteration (so the seam band relaxes in
    // lockstep); in geometric mode the far side was smoothed in the same dispatch
    // and there is nothing to reflect.

    // Dirty list lands async (drain_dab_readbacks) → snap + partial normals there.
    kick_dab_readback(ctx, DAB_GEO);

    gpu_positions_deferred = true;
}

void BrushStroke::apply_crease(DabContext& ctx, float dab_x, float dab_y,
                                float strength, float hardness, bool subtract) {

    // Reserve this dab's dirty-list region before any kernel can append to it.
    begin_dab(ctx);
    dirty_verts.clear();

    set_anchor(ctx.mesh, ctx.cam, dab_x, dab_y, ctx.eff_brush_size, ctx.win_h, ctx.renderer);
    if (!ctx.compute.supported || !ctx.compute.has_crease() || !anchor_valid) {
        return;
    }

    float sign = subtract ? 1.0f : -1.0f;
    float base_disp = anchor_world_radius;
    // 0.15 made crease deepen ~3.3x slower than Draw's 0.5 for the same strength and
    // spacing, which read as the brush being weak rather than being a different brush.
    // Kept below Draw's 0.5: the pinch pull below already contributes apparent depth by
    // gathering the band, so matching Draw's constant outright would overshoot.
    //
    // 0.30 -> 0.42 with the V-profile (2026-10-20): the cusp carries less volume than the
    // old flat-topped dab, and this keeps the centre-line depth about where it was.
    // 0.48 with the wide-V body: the user asked for it a bit deeper.
    // 0.60 with the rim-flat body (2026-10-21): asked deeper again.
    float disp_amount = base_disp * strength * sign * 0.60f;
    // Pinch gathers vertices into a narrow band — that gathering is what reads as
    // sharpness, and it's an absolute width, not a ratio. Scaled linearly it made a
    // low-strength crease shallow AND wide (i.e. a Draw dent), because the band never
    // tightened. Compressed so the profile survives down low; still fades out at 0.
    float pinch_amount = base_disp * std::sqrt(strength) * 0.35f;
    Vec3 view_dir = ctx.cam.get_view_direction();

    // Stroke axis from the previous dab, flattened into the anchor's tangent plane.
    // Zero length = first dab of the stroke; the kernel reads that as "no axis" and
    // falls back to the old pull-toward-anchor behaviour for that one dab.
    // ...and smoothed across the stroke. Differencing two anchors ~0.25 R apart is a
    // noise amplifier: a few percent of R of anchor jitter swings the raw direction
    // by tens of degrees, and since the kernel squeezes ACROSS this axis, that swing
    // IS the ridge wandering. Sub-pixel anchoring cut the jitter at source; the EMA
    // takes what survives.
    // The sample is a CHORD, not the last step: from the anchor about 0.6 R back along
    // the stroke to this one. A long baseline divides the jitter down without an EMA's
    // lag; the 0.15 EMA it replaces trailed a turn by ~1.4 R, so a curved crease cut
    // the corner (2026-10-21). The chord lags only ~0.3 R. Where the path folds back
    // (a scribble's turnaround) the chord is much shorter than the path it spans and
    // points nowhere in particular, so it is skipped and the axis holds.
    float sdx = 0.0f, sdy = 0.0f, sdz = 0.0f;
    if (crease_prev_valid) {
        Vec3 d = anchor_pos - crease_prev_anchor;
        float dn = d.x * cyl_axis_x + d.y * cyl_axis_y + d.z * cyl_axis_z;
        d.x -= dn * cyl_axis_x; d.y -= dn * cyl_axis_y; d.z -= dn * cyl_axis_z;
        float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        crease_path_s += len;
        // Oldest remembered anchor within 0.6 R of path (or the oldest there is).
        const float reach = 0.6f * anchor_world_radius;
        int j = crease_hist_head;
        for (int i = 1; i < crease_hist_n; i++) {
            int k = (crease_hist_head - i + kCreaseHist) % kCreaseHist;
            if (crease_path_s - crease_hist_s[k] > reach) break;
            j = k;
        }
        Vec3 ch = anchor_pos - crease_hist_p[j];
        float cn = ch.x * cyl_axis_x + ch.y * cyl_axis_y + ch.z * cyl_axis_z;
        ch.x -= cn * cyl_axis_x; ch.y -= cn * cyl_axis_y; ch.z -= cn * cyl_axis_z;
        const float clen = std::sqrt(ch.x * ch.x + ch.y * ch.y + ch.z * ch.z);
        const float cpath = crease_path_s - crease_hist_s[j];
        // Ignore steps far below the dab spacing — a near-stationary pen produces a
        // pure-noise direction, and feeding that in would corrupt a good axis.
        if (len > 0.02f * anchor_world_radius) {
            float ux = d.x / len, uy = d.y / len, uz = d.z / len;
            if (!crease_axis_valid) {
                crease_axis = Vec3(ux, uy, uz);
                crease_axis_valid = true;
            } else {
                // Flip the incoming sample onto the current axis's hemisphere first:
                // the axis is an orientation, not a heading, and a 180-degree
                // disagreement would otherwise cancel it to zero. Agreement is still
                // judged per step: that's what sees a scribble's sideways turnarounds.
                float dp = crease_axis.x * ux + crease_axis.y * uy + crease_axis.z * uz;
                crease_axis_conf += (dp * dp - crease_axis_conf) * 0.5f;
                if (clen > 0.1f * anchor_world_radius && clen > 0.6f * cpath) {
                    float cx = ch.x / clen, cy = ch.y / clen, cz = ch.z / clen;
                    if (crease_axis.x * cx + crease_axis.y * cy + crease_axis.z * cz < 0.0f) {
                        cx = -cx; cy = -cy; cz = -cz;
                    }
                    const float a = 0.5f;
                    crease_axis.x += (cx - crease_axis.x) * a;
                    crease_axis.y += (cy - crease_axis.y) * a;
                    crease_axis.z += (cz - crease_axis.z) * a;
                }
            }
            float al = std::sqrt(crease_axis.x * crease_axis.x +
                                 crease_axis.y * crease_axis.y +
                                 crease_axis.z * crease_axis.z);
            if (al > 1e-6f) {
                crease_axis.x /= al; crease_axis.y /= al; crease_axis.z /= al;
            } else {
                crease_axis_valid = false;
            }
        }
        if (crease_axis_valid) {
            // Re-flatten into THIS dab's tangent plane — the smoothed axis carries a
            // little of the previous dabs' orientation, and on a curving surface that
            // would tip it out of the local plane.
            Vec3 a2 = crease_axis;
            float an2 = a2.x * cyl_axis_x + a2.y * cyl_axis_y + a2.z * cyl_axis_z;
            a2.x -= an2 * cyl_axis_x; a2.y -= an2 * cyl_axis_y; a2.z -= an2 * cyl_axis_z;
            float l2 = std::sqrt(a2.x * a2.x + a2.y * a2.y + a2.z * a2.z);
            if (l2 > 1e-6f) { sdx = a2.x / l2; sdy = a2.y / l2; sdz = a2.z / l2; }
        }
    }
    crease_prev_anchor = anchor_pos;
    crease_prev_valid = true;
    crease_hist_head = (crease_hist_head + 1) % kCreaseHist;
    crease_hist_p[crease_hist_head] = anchor_pos;
    crease_hist_s[crease_hist_head] = crease_path_s;
    if (crease_hist_n < kCreaseHist) crease_hist_n++;

    ctx.compute.ensure_accum_buffer(ctx.vertex_count);

    CreaseAccumParams params{};
    params.anchor_a_x = anchor_pos.x;
    params.anchor_a_y = anchor_pos.y;
    params.anchor_a_z = anchor_pos.z;
    params.anchor_b_x = -anchor_pos.x;
    params.anchor_b_y =  anchor_pos.y;
    params.anchor_b_z =  anchor_pos.z;
    params.use_b = ctx.mirror_x ? 1 : 0;
    params.world_radius = anchor_world_radius;
    params.disp_amount = disp_amount;
    // Less pull while the axis is unsure (see crease_axis_conf); depth is unaffected.
    params.pinch_amount = pinch_amount * crease_axis_conf;
    params.hardness = hardness;
    params.view_a_x = view_dir.x;
    params.view_a_y = view_dir.y;
    params.view_a_z = view_dir.z;
    params.view_b_x = -view_dir.x;
    params.view_b_y =  view_dir.y;
    params.view_b_z =  view_dir.z;
    // Tilt-blended push direction — see blended_push_normal. Crease leans on this
    // twice (it displaces along it AND projects the pinch tangent against it), so a
    // rattling normal costs double here.
    {
        float pn[3];
        blended_push_normal(pn);
        set_area_normal(params, pn[0], pn[1], pn[2]);
    }
    params.stroke_dir_x = sdx;
    params.stroke_dir_y = sdy;
    params.stroke_dir_z = sdz;
    params.roundness = ctx.input.crease_dot;
    params.vertex_count = ctx.mesh.vertex_count();

    set_alpha_dab(ctx, false);
    ctx.compute.dispatch_crease_accum(params, ctx.renderer.vbo_pos);

    gpu::barrier(ctx.compute.gpu_dev);

    bool use_sym = ctx.mirror_pairs
                   && ctx.compute.has_draw_symmetrize()
                   && ctx.compute.mirror_map_vertex_count == ctx.vertex_count;
    if (use_sym) {
        ctx.compute.dispatch_draw_accum_symmetrize(ctx.mesh.vertex_count());
        ctx.compute.dispatch_draw_apply(ctx.renderer.vbo_pos, ctx.mesh.vertex_count(),
                                         ctx.compute.accum_sym_ssbo);
    } else {
        ctx.compute.dispatch_draw_apply(ctx.renderer.vbo_pos, ctx.mesh.vertex_count());
    }

    kick_dab_readback(ctx, DAB_GEO);   // dirty list lands async → snap + normals

    gpu_positions_deferred = true;
}

void BrushStroke::apply_pinch(DabContext& ctx, float dab_x, float dab_y,
                               float strength, float hardness, bool subtract) {

    // Reserve this dab's dirty-list region before any kernel can append to it.
    begin_dab(ctx);
    dirty_verts.clear();

    set_anchor(ctx.mesh, ctx.cam, dab_x, dab_y, ctx.eff_brush_size, ctx.win_h, ctx.renderer);
    if (!ctx.compute.supported || !ctx.compute.has_pinch() || !anchor_valid) {
        return;
    }

    float sign = subtract ? -1.0f : 1.0f;
    float pinch_amount = anchor_world_radius * 0.5f;
    Vec3 view_dir = ctx.cam.get_view_direction();

    ctx.compute.ensure_accum_buffer(ctx.vertex_count);

    PinchAccumParams params{};
    params.anchor_a_x = anchor_pos.x;
    params.anchor_a_y = anchor_pos.y;
    params.anchor_a_z = anchor_pos.z;
    params.anchor_b_x = -anchor_pos.x;
    params.anchor_b_y =  anchor_pos.y;
    params.anchor_b_z =  anchor_pos.z;
    params.use_b = ctx.mirror_x ? 1 : 0;
    params.world_radius = anchor_world_radius;
    params.pinch_amount = pinch_amount * strength * sign;
    params.hardness = hardness;
    params.view_a_x = view_dir.x;
    params.view_a_y = view_dir.y;
    params.view_a_z = view_dir.z;
    params.view_b_x = -view_dir.x;
    params.view_b_y =  view_dir.y;
    params.view_b_z =  view_dir.z;
    // Tilt-blended push direction — see blended_push_normal. Reverse pinch measures
    // vertex HEIGHT against this vector, so a noisy one moves the cut plane per dab.
    {
        float pn[3];
        blended_push_normal(pn);
        set_area_normal(params, pn[0], pn[1], pn[2]);
    }
    params.vertex_count = ctx.mesh.vertex_count();

    set_alpha_dab(ctx, false);
    ctx.compute.dispatch_pinch_accum(params, ctx.renderer.vbo_pos);

    gpu::barrier(ctx.compute.gpu_dev);

    bool use_sym = ctx.mirror_pairs
                   && ctx.compute.has_draw_symmetrize()
                   && ctx.compute.mirror_map_vertex_count == ctx.vertex_count;
    if (use_sym) {
        ctx.compute.dispatch_draw_accum_symmetrize(ctx.mesh.vertex_count());
        ctx.compute.dispatch_draw_apply(ctx.renderer.vbo_pos, ctx.mesh.vertex_count(),
                                         ctx.compute.accum_sym_ssbo);
    } else {
        ctx.compute.dispatch_draw_apply(ctx.renderer.vbo_pos, ctx.mesh.vertex_count());
    }

    kick_dab_readback(ctx, DAB_GEO);   // dirty list lands async → snap + normals

    gpu_positions_deferred = true;
}

float BrushStroke::stipple_rand() {
    uint32_t x = stipple_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    stipple_rng = x;
    return (x >> 8) * (1.0f / 16777216.0f);
}

void BrushStroke::apply_stipple(DabContext& ctx, float dab_x, float dab_y,
                                float strength, float hardness, bool subtract,
                                const StippleSettings& st, StippleInk ink) {
    // Screen-space placement, like every other dab: the brush disc is ctx.eff_brush_size
    // px in radius, and set_anchor turns each stamp's px radius into its world radius
    // at the depth it lands on. Off-model stamps just fail their anchor and skip.
    constexpr int   kMaxCopies = 64;
    constexpr int   kTries     = 12;     // dart-throwing attempts per copy
    constexpr float kMinPx     = 1.0f;   // never a sub-pixel stamp
    constexpr float kPi        = 3.14159265f;
    const float R = ctx.eff_brush_size;

    const int n = st.scatter ? std::max(1, std::min(st.copies, kMaxCopies)) : 1;
    float cx[kMaxCopies], cy[kMaxCopies], cr[kMaxCopies];
    int placed = 0;
    for (int i = 0; i < n; i++) {
        // Size first: placement needs it to keep the copy inside the disc and apart
        // from the others.
        float r = (st.scatter ? R * st.copy_size : R)
                * (1.0f - st.size_jitter * stipple_rand());
        r = std::max(r, kMinPx);
        float x = dab_x, y = dab_y;
        if (st.scatter && n > 1) {
            // Uniform over the disc the copy's centre may use (so its own footprint
            // stays inside the brush ring), rejecting spots that would bury an earlier
            // copy. A crowded disc runs out of tries and takes the last candidate —
            // more copies than fit just overlap, which is what the user asked for.
            const float reach = std::max(R - r, 0.0f);
            for (int t = 0; t < kTries; t++) {
                const float a = 2.0f * kPi * stipple_rand();
                const float d = reach * std::sqrt(stipple_rand());
                x = dab_x + d * std::cos(a);
                y = dab_y + d * std::sin(a);
                bool clear = true;
                for (int j = 0; j < placed && clear; j++) {
                    const float ex = x - cx[j], ey = y - cy[j];
                    const float min_d = 0.9f * (r + cr[j]);
                    clear = ex * ex + ey * ey >= min_d * min_d;
                }
                if (clear) break;
            }
        }
        cx[placed] = x; cy[placed] = y; cr[placed] = r;
        placed++;
    }

    DabContext sub = ctx;
    for (int i = 0; i < placed; i++) {
        sub.eff_brush_size = cr[i];
        stamp_spin = (2.0f * stipple_rand() - 1.0f) * kPi * st.rot_jitter;
        const float s = strength * (1.0f - st.depth_jitter * stipple_rand());
        // The colour kernel samples the alpha through set_alpha_dab, so stamp_spin turns
        // it the same as Draw's; "depth" jitter there is opacity.
        if (ink == StippleInk::Colour) {
            const float* rgb = nullptr;
            if (st.two_colours && st.scatter)
                rgb = (stipple_stamp_n++ & 1u) ? ctx.input.paint_color_alt : ctx.input.paint_color;
            apply_color_gpu(sub, cx[i], cy[i], s, hardness, subtract, rgb);
        } else if (ink == StippleInk::Density) {
            apply_density_gpu(sub, cx[i], cy[i], s, hardness, subtract);
        } else {
            apply_draw(sub, cx[i], cy[i], s, hardness, subtract);
            post_dab(sub);
        }
    }
    stamp_spin = 0.0f;
}

void BrushStroke::apply_draw(DabContext& ctx, float dab_x, float dab_y,
                              float strength, float hardness, bool subtract,
                              bool inflate, bool clay) {

    // Reserve this dab's dirty-list region before any kernel can append to it.
    begin_dab(ctx);
    dirty_verts.clear();

    set_anchor(ctx.mesh, ctx.cam, dab_x, dab_y, ctx.eff_brush_size, ctx.win_h, ctx.renderer,
               /*want_area_depth=*/clay, /*want_form=*/inflate);
    if (!ctx.compute.supported || !ctx.compute.has_draw() || !anchor_valid) {
        return;
    }

    if (stroke_sign == 0)
        stroke_sign = subtract ? -1 : 1;
    float base_disp = anchor_world_radius;
    // Clay reads disp_amount as the layer's thickness — the height of the plane it
    // levels up to — not as a per-dab push, so it wants a smaller number for the
    // same visual weight. Draw's 0.5 lands as a very thick slab here. 0.12 read as
    // timid by hand (2026-10-21), hence 0.16.
    float disp_scale = clay ? 0.16f : 0.5f;
    float disp_amount = base_disp * strength * (float)stroke_sign * disp_scale;

    // Clay's plane height comes from the disc-AVERAGED surface, not the texel under
    // the cursor: bias the target by the averaged point's height above the anchor
    // along the area normal. Crossing an earlier stroke then raises the plane
    // smoothly with ridge coverage instead of teleporting it a full layer up the
    // moment the cursor pixel lands on the ridge (half-too-high/half-too-low steps).
    // The average reads the pen-down plane cache, so the current stroke's own
    // deposit never lifts its own plane. Capped so a footprint hanging over a deep
    // drop can't yank the plane; the kernel clamps fill/carve by clay_sign, since
    // the bias can legitimately push target_h past zero (anchor on a tall ridge).
    if (clay && area_plane_valid) {
        float bias = (area_plane_point - anchor_pos).dot(
            Vec3(area_normal_x, area_normal_y, area_normal_z));
        float cap = 0.5f * anchor_world_radius;
        bias = bias < -cap ? -cap : (bias > cap ? cap : bias);
        disp_amount += bias;
    }

    Vec3 view_dir = ctx.cam.get_view_direction();

    ctx.compute.ensure_accum_buffer(ctx.vertex_count);
    // With culling on, dispatch_draw_accum clears just this dab's blocks instead —
    // see clear_accum_blocks. Crease and pinch are not culled and still clear in full.
    if (!ctx.compute.has_block_cull())
        ctx.compute.clear_accum_buffer();

    DrawAccumParams params{};
    params.anchor_a_x = anchor_pos.x;
    params.anchor_a_y = anchor_pos.y;
    params.anchor_a_z = anchor_pos.z;
    params.anchor_b_x = -anchor_pos.x;
    params.anchor_b_y =  anchor_pos.y;
    params.anchor_b_z =  anchor_pos.z;
    params.use_b = ctx.mirror_x ? 1 : 0;
    params.world_radius = anchor_world_radius;
    params.disp_amount = disp_amount;
    params.hardness = hardness;
    params.view_a_x = view_dir.x;
    params.view_a_y = view_dir.y;
    params.view_a_z = view_dir.z;
    params.view_b_x = -view_dir.x;
    params.view_b_y =  view_dir.y;
    params.view_b_z =  view_dir.z;
    // Clay levels TO this direction's plane, so a per-pixel normal reads as a fold
    // wherever the dab straddles two strokes. Draw/Inflate keep the point normal —
    // they displace along it rather than measuring height against it, and averaging
    // there would just soften the tip.
    if (clay)
        set_area_normal(params, area_normal_x, area_normal_y, area_normal_z);
    else {
        // Tilt-blended: point normal face-on (unchanged), area normal edge-on where
        // the single texel gets too noisy to displace along. See blended_push_normal.
        float pn[3];
        blended_push_normal(pn);
        set_area_normal(params, pn[0], pn[1], pn[2]);
    }
    params.vertex_count = ctx.mesh.vertex_count();
    params.inflate = inflate ? 1 : 0;
    params.form_center_x = form_center.x;
    params.form_center_y = form_center.y;
    params.form_center_z = form_center.z;
    params.form_sign = inflate ? form_sign : 0.0f;
    params.clay = clay ? 1 : 0;
    params.clay_sign = stroke_sign;
    params.clay_melt = clay ? ctx.input.clay_melt : 0.0f;

    set_alpha_dab(ctx, !inflate);   // Inflate shares this dab; alphas are Draw-only
    ctx.compute.dispatch_draw_accum(params, ctx.renderer.vbo_pos);

    gpu::barrier(ctx.compute.gpu_dev);

    // Symmetrize accum across mirror pairs before apply. Each paired (v, mv)
    // gets out[v] = accum[v] + (-mx, my, mz, mw), so apply produces strictly
    // X-mirror displacements regardless of small tessellation drift between
    // twins. Orphan/seam verts copy through unchanged.
    bool use_sym = ctx.mirror_pairs
                   && ctx.compute.has_draw_symmetrize()
                   && ctx.compute.mirror_map_vertex_count == ctx.vertex_count;
    if (use_sym) {
        ctx.compute.dispatch_draw_accum_symmetrize(ctx.mesh.vertex_count());
        ctx.compute.dispatch_draw_apply(ctx.renderer.vbo_pos, ctx.mesh.vertex_count(),
                                         ctx.compute.accum_sym_ssbo);
    } else {
        ctx.compute.dispatch_draw_apply(ctx.renderer.vbo_pos, ctx.mesh.vertex_count());
    }

    kick_dab_readback(ctx, DAB_GEO);   // dirty list lands async → snap + normals

    gpu_positions_deferred = true;
}

// Move's pinned-normals key (see ComputeState::hold_normals_list): bumped per grab.
static uint32_t g_move_pin_serial = 0;
static uint32_t move_pin_key = 0;

void BrushStroke::apply_move_gpu(DabContext& ctx, float cursor_dx, float cursor_dy,
                                  float strength, float hardness) {
    dirty_verts.clear();

    if (!is_active()) return;

    float dab_x = (float)ctx.input.mouse_x;
    float dab_y = (float)ctx.input.mouse_y;

    if (!move.captured) {
        set_anchor(ctx.mesh, ctx.cam, dab_x, dab_y, ctx.eff_brush_size, ctx.win_h, ctx.renderer);
        if (!anchor_valid) return;

        uint32_t vc = ctx.mesh.vertex_count();
        ctx.compute.ensure_accum_buffer(ctx.vertex_count);
        ctx.compute.ensure_move_buffers(ctx.vertex_count);

        // Capture over the active entity's range. mirror_x reflects the anchor
        // within this same range, so on a symmetric mesh both lobes displace in
        // one pass (the w.x/w.y weight decomposition produces the X-mirror).
        MoveCaptureParams cp;
        cp.anchor_x = anchor_pos.x;
        cp.anchor_y = anchor_pos.y;
        cp.anchor_z = anchor_pos.z;
        cp.world_radius = anchor_world_radius;
        cp.hardness = hardness;
        cp.mirror_x = ctx.mirror_x;
        cp.vertex_count = vc;
        ctx.compute.dispatch_move_capture(cp, ctx.renderer.vbo_pos);

        // 3 Laplacian iterations on weights (matches CPU)
        ctx.compute.dispatch_move_weight_smooth(vc, 3, ctx.renderer.ebo);

        // Capture writes only the active entity's range [0, vc) — no offset filter.
        // Kick the affected-list readback async: the apply below only needs the
        // GPU-side weights, so dabs keep landing while the list is in flight; the
        // snap/normals bookkeeping catches up in drain_dab_readbacks when it lands.
        move.capture_words = 0;
        move.capture_tk = ctx.compute.kick_move_affected_read(move.capture_words);

        move.total_dx = move.total_dy = move.total_dz = 0.0f;
        move.captured = true;
        move_pin_key = ++g_move_pin_serial;   // a new grab: its normals list is built afresh
    }

    if (move.capture_tk && gpu::ticket_ready(ctx.compute.gpu_dev, move.capture_tk)) {
        ctx.compute.take_count_list_read(move.capture_tk, move.capture_words,
                                         move.affected_list);
        move.capture_tk = 0;
    }
    const bool capture_pending = move.capture_tk != 0;
    if (!capture_pending && move.affected_list.empty()) return;

    // Accumulate cursor delta → world-space total. The drag plane is the one the
    // grabbed surface sits on, so the pixels→world scale is taken at the anchor's
    // depth — under perspective a grab far from the orbit target would otherwise
    // travel at the wrong rate. Ortho ignores the depth and this is the old `distance`.
    float scale = 2.0f * ctx.cam.half_height_at(ctx.cam.view_depth(anchor_pos))
                / (float)ctx.win_h;

    Vec3 pos = ctx.cam.get_position();
    Vec3 fwd = (ctx.cam.target - pos).normalized();
    Vec3 world_up = {0, 1, 0};
    Vec3 right = fwd.cross(world_up).normalized();
    Vec3 up = right.cross(fwd).normalized();

    float wdx = cursor_dx * scale * strength;
    float wdy = -cursor_dy * scale * strength;

    move.total_dx += (right.x * wdx + up.x * wdy);
    move.total_dy += (right.y * wdx + up.y * wdy);
    move.total_dz += (right.z * wdx + up.z * wdy);

    MoveApplyParams ap;
    ap.total_dx = move.total_dx;
    ap.total_dy = move.total_dy;
    ap.total_dz = move.total_dz;
    ap.mirror_x = ctx.mirror_x;
    ap.vertex_count = ctx.vertex_count;
    ctx.compute.dispatch_move_apply(ap, ctx.renderer.vbo_pos);

    // Symmetry sink for move (doesn't route through kick_dab_readback): the
    // captured affected list shares the {count, ids[]} layout.
    if (ctx.mirror_pairs)
        ctx.compute.dispatch_mirror_project_header(ctx.renderer.vbo_pos, ctx.vertex_count,
                                                   ctx.compute.move_affected_ssbo);
    // The captured set moves every dab; its one-ring is expanded on the GPU from the
    // same list the apply used, so normals don't wait on the capture readback.
    // The set is fixed for the stroke, so its one-ring is too: expand it once, then
    // hold the list so every later frame recomputes the same ids without re-expanding
    // (the expand was ~27 ms a frame for a 300 px grab at 1.5M tris on a Vega 8).
    if (ctx.compute.has_gpu_normals()) {
        if (!ctx.compute.normals_list_pinned(move_pin_key)) {
            // A previous grab's pinned set may still be in the list (its last flush
            // kept it): start this grab's list clean rather than recompute both.
            if (ctx.compute.norm_pinned) ctx.compute.reset_normals_list();
            ctx.compute.expand_normals_from(ctx.compute.move_affected_ssbo, 0,
                                            ctx.compute.move_buffers_capacity,
                                            ctx.mesh.vertex_count(), ctx.mirror_pairs,
                                            ctx.renderer.ebo);
        }
        ctx.compute.hold_normals_list(move_pin_key);
    }

    // GPU touched list: the captured set is fixed for the stroke, so fold it once.
    // Otherwise the bookkeeping needs the CPU list; while the capture readback is in
    // flight the apply is still correct (cumulative total) and drain catches up.
    if (gpu_touched) {
        fold_move_capture(*this, ctx);
    } else if (!capture_pending) {
        dirty_verts = move.affected_list;
        snap_and_mirror_dirty(*this, ctx, anchor_pos.x);
        move.capture_booked = true;
    }

    gpu_positions_deferred = true;
}

void BrushStroke::apply_limb_gpu(DabContext& ctx, float cursor_dx, float cursor_dy,
                                  float strength, float hardness) {
    // Shaft relax, per brush radius of travel rather than per frame: a still pen does no
    // work and a limb comes out the same at any frame rate.
    const float LIMB_RELAX_PER_RADIUS = 20.0f;
    const int   LIMB_RELAX_MAX_SWEEPS = 6;
    // How much of the off-surface part the relax may use. It rounds off what a tight bend
    // creases, but also skin detail, so it only comes in once the pull is a real limb
    // (1 to 3 radii); a short nudge keeps its pores.
    const float LIMB_ROUND_OFF        = 0.6f;
    // Travel (in brush radii) over which the pull's direction is smoothed, so a shaky hand
    // doesn't wag the tip. The tip turns at most one radian per radius of travel: a limb
    // can't bend tighter than it is thick without folding into itself.
    const float LIMB_DIR_LAG          = 0.5f;
    const float LIMB_MAX_STEP         = 0.25f;
    const int   LIMB_MAX_STEPS        = 8;

    dirty_verts.clear();
    if (!is_active()) return;

    float dab_x = (float)ctx.input.mouse_x;
    float dab_y = (float)ctx.input.mouse_y;

    // Capture once at pen-down — identical to the move brush (sticky set + falloff
    // weights + mirror decomposition). This is what lets the pulled limb keep
    // being driven no matter how far it travels from the anchor.
    if (!move.captured) {
        set_anchor(ctx.mesh, ctx.cam, dab_x, dab_y, ctx.eff_brush_size, ctx.win_h, ctx.renderer);
        if (!anchor_valid) return;

        uint32_t vc = ctx.mesh.vertex_count();
        ctx.compute.ensure_move_buffers(ctx.vertex_count);
        ctx.compute.ensure_limb_buffers(ctx.vertex_count);

        MoveCaptureParams cp;
        cp.anchor_x = anchor_pos.x;
        cp.anchor_y = anchor_pos.y;
        cp.anchor_z = anchor_pos.z;
        cp.world_radius = anchor_world_radius;
        cp.hardness = hardness;
        cp.mirror_x = ctx.mirror_x;
        cp.vertex_count = vc;
        ctx.compute.dispatch_move_capture(cp, ctx.renderer.vbo_pos);
        ctx.compute.dispatch_move_weight_smooth(vc, 3, ctx.renderer.ebo);
        // Async affected-list readback — same scheme as apply_move_gpu.
        move.capture_words = 0;
        move.capture_tk = ctx.compute.kick_move_affected_read(move.capture_words);

        move.limb_dir = Vec3(0.0f, 0.0f, 0.0f);
        move.limb_facing = Vec3(cyl_axis_x, cyl_axis_y, cyl_axis_z);
        move.limb_path = 0.0f;
        move.captured = true;
    }

    if (move.capture_tk && gpu::ticket_ready(ctx.compute.gpu_dev, move.capture_tk)) {
        ctx.compute.take_count_list_read(move.capture_tk, move.capture_words,
                                         move.affected_list);
        move.capture_tk = 0;
    }
    const bool capture_pending = move.capture_tk != 0;
    if (!capture_pending && move.affected_list.empty()) return;

    // This dab's world-space drag increment (screen delta → view plane). Unlike
    // move this is applied incrementally so the relax accumulates frame to frame.
    // Scale taken at the anchor's depth for the same reason as apply_move_gpu.
    float scale = 2.0f * ctx.cam.half_height_at(ctx.cam.view_depth(anchor_pos))
                / (float)ctx.win_h;

    Vec3 pos = ctx.cam.get_position();
    Vec3 fwd = (ctx.cam.target - pos).normalized();
    Vec3 world_up = {0, 1, 0};
    Vec3 right = fwd.cross(world_up).normalized();
    Vec3 up = right.cross(fwd).normalized();

    float wdx = cursor_dx * scale * strength;
    float wdy = -cursor_dy * scale * strength;

    const Vec3  dab = right * wdx + up * wdy;
    const float travel = dab.length() / std::max(anchor_world_radius, 1e-9f);   // in brush radii

    // A fast flick covers several radii in one frame; the grab is only true for short
    // steps (what is near the tip, how far it turned), so split it. Cheap: listed verts only.
    const int  steps = std::clamp((int)std::ceil(travel / LIMB_MAX_STEP), 1, LIMB_MAX_STEPS);
    const Vec3 step = dab * (1.0f / (float)steps);
    const float step_travel = travel / (float)steps;
    for (int i = 0; i < steps && travel > 1e-6f; ++i) {
        LimbDragParams dp;
        dp.dx = step.x; dp.dy = step.y; dp.dz = step.z;
        dp.mirror_x = ctx.mirror_x;
        dp.vertex_count = ctx.vertex_count;
        dp.radius = anchor_world_radius;
        dp.tip[0] = anchor_pos.x + move.total_dx;
        dp.tip[1] = anchor_pos.y + move.total_dy;
        dp.tip[2] = anchor_pos.z + move.total_dz;
        dp.turn[0] = dp.turn[1] = dp.turn[2] = 0.0f;
        dp.turn_cos = 1.0f;

        const Vec3 d = step.normalized();
        const bool first = move.limb_dir.length() < 1e-6f;
        move.limb_dir = first ? d : move.limb_dir + (d - move.limb_dir) * (1.0f - std::exp(-step_travel / LIMB_DIR_LAG));
        const Vec3  want = move.limb_dir.normalized();
        const Vec3  axis = move.limb_facing.cross(want);
        const float sn = axis.length();
        if (sn > 1e-6f) {   // dead ahead or dead back: no axis to turn about
            const float ang = std::min(std::atan2(sn, move.limb_facing.dot(want)), step_travel);
            const Vec3  t = axis * (std::sin(ang) / sn);
            dp.turn[0] = t.x; dp.turn[1] = t.y; dp.turn[2] = t.z;
            dp.turn_cos = std::cos(ang);
            const Vec3 c = t.cross(move.limb_facing);
            move.limb_facing = (move.limb_facing + c + t.cross(c) * (1.0f / (1.0f + dp.turn_cos))).normalized();
        }
        ctx.compute.dispatch_limb_drag(dp, ctx.renderer.vbo_pos);
        move.total_dx += step.x;   // reset by move.reset() at pen-down (begin())
        move.total_dy += step.y;
        move.total_dz += step.z;
    }

    move.limb_path += travel;
    const float r = std::clamp((move.limb_path - 1.0f) * 0.5f, 0.0f, 1.0f);
    const float round_off = LIMB_ROUND_OFF * r * r * (3.0f - 2.0f * r);
    const float relax = LIMB_RELAX_PER_RADIUS * travel;
    const int   sweeps = std::clamp((int)std::ceil(relax / 0.5f), 2, LIMB_RELAX_MAX_SWEEPS);
    const float lambda = std::min(0.5f, relax / (float)sweeps);
    if (lambda > 1e-4f)
        ctx.compute.dispatch_limb_relax(ctx.vertex_count, sweeps, lambda, round_off,
                                        ctx.renderer.vbo_pos, ctx.renderer.vbo_norm, ctx.renderer.ebo);

    // Symmetry sink for limb (drag + relax both move verts; same affected list).
    if (ctx.mirror_pairs)
        ctx.compute.dispatch_mirror_project_header(ctx.renderer.vbo_pos, ctx.vertex_count,
                                                   ctx.compute.move_affected_ssbo);
    // The captured set moves every dab; its one-ring is expanded on the GPU from the
    // same list the apply used, so normals don't wait on the capture readback.
    if (ctx.compute.has_gpu_normals())
        ctx.compute.expand_normals_from(ctx.compute.move_affected_ssbo, 0,
                                        ctx.compute.move_buffers_capacity,
                                        ctx.mesh.vertex_count(), ctx.mirror_pairs,
                                        ctx.renderer.ebo);

    if (gpu_touched) {
        fold_move_capture(*this, ctx);
    } else if (!capture_pending) {
        dirty_verts = move.affected_list;
        snap_and_mirror_dirty(*this, ctx, anchor_pos.x);
        move.capture_booked = true;
    }

    gpu_positions_deferred = true;
}

// Rotation by `angle` about unit `n`, as three columns (Rodrigues).
static void pose_rotation(Vec3 n, float angle, float c0[3], float c1[3], float c2[3]) {
    const float c = std::cos(angle), s = std::sin(angle), t = 1.0f - c;
    const float x = n.x, y = n.y, z = n.z;
    c0[0] = t * x * x + c;     c0[1] = t * x * y + s * z; c0[2] = t * x * z - s * y;
    c1[0] = t * x * y - s * z; c1[1] = t * y * y + c;     c1[2] = t * y * z + s * x;
    c2[0] = t * x * z + s * y; c2[1] = t * y * z - s * x; c2[2] = t * z * z + c;
}

void BrushStroke::apply_pose_gpu(DabContext& ctx, float cursor_dx, float cursor_dy,
                                 float hardness, float strength, PoseHinge& hinge,
                                 const PoseBinding* ready) {
    dirty_verts.clear();

    if (!is_active() || !ctx.compute.has_pose() || !hinge.set) return;

    PoseParamsGPU& P = pose.params;
    if (!move.captured) {
        ctx.compute.ensure_accum_buffer(ctx.vertex_count);
        ctx.compute.ensure_move_buffers(ctx.vertex_count);

        pose.on = true;
        pose.start = hinge.lever;

        // Four lanes, all swinging about the anchor: the same swing at 1/4, 2/4, 3/4
        // and all of its angle (pose_bind spreads each vertex across two of them).
        // No stretch: the limb keeps its length.
        P = PoseParamsGPU{};
        for (int k = 0; k < kPoseGpuBones; k++) {
            PoseBoneGPU& g = P.bones[k];
            g.f[0] = hinge.anchor.x; g.f[1] = hinge.anchor.y; g.f[2] = hinge.anchor.z;
            g.u[0] = 1.0f;
            g.r0[0] = 1.0f; g.r1[1] = 1.0f; g.r2[2] = 1.0f;   // identity until the first swing
            g.r0[3] = 1.0f;
            g.r1[3] = 1.0f;
        }
        P.bone_count = (uint32_t)kPoseGpuBones;

        // Who moves and how much, on the CPU (main.cpp materialised mesh.pos for it at
        // pen-down). It goes up once; the CPU already holds the affected list, so
        // there is no capture readback.
        if (ready) pose.bind = *ready;
        else       pose_bind(ctx.mesh, hinge, hardness, strength, ctx.mirror_x, pose.bind);
        P.affected_count = (uint32_t)pose.bind.ids.size();
        ctx.compute.upload_pose_binding(pose.bind.ids.data(), pose.bind.init.data(),
                                        pose.bind.w.data(), P.affected_count);
        move.affected_list = pose.bind.ids;
        move.capture_tk = 0;
        move.capture_words = 0;
        move.total_dx = move.total_dy = move.total_dz = 0.0f;
        move.captured = true;
        // The mirror sink's pivot and the F-focus point.
        anchor_pos = hinge.anchor;
        anchor_valid = true;
    }
    const bool capture_pending = false;

    // The lever's target tracks the cursor 1:1 in the plane through it, scaled at its
    // own depth (foreshortening: under perspective a far lever needs more world travel
    // per pixel). Strength isn't read: a lever that lags the hand isn't a lever.
    float scale = 2.0f * ctx.cam.half_height_at(ctx.cam.view_depth(pose.start))
                / (float)ctx.win_h;
    Vec3 fwd = ctx.cam.get_view_direction();
    Vec3 right = fwd.cross({0, 1, 0}).normalized();
    Vec3 up = right.cross(fwd).normalized();
    const float wdx = cursor_dx * scale, wdy = -cursor_dy * scale;
    move.total_dx += right.x * wdx + up.x * wdy;
    move.total_dy += right.y * wdx + up.y * wdy;
    move.total_dz += right.z * wdx + up.z * wdy;

    // The swing: the shortest turn about the anchor taking the lever toward the
    // target. Dragged onto the anchor, or folded straight back, it has no direction,
    // so the last swing stays.
    const Vec3 v0 = pose.start - hinge.anchor;
    const Vec3 v1 = pose.start + Vec3(move.total_dx, move.total_dy, move.total_dz) - hinge.anchor;
    const Vec3 cr = v0.cross(v1);
    const float sn = cr.length(), cs = v0.dot(v1);
    if (sn > 1e-9f * v0.length() * v1.length()) {
        const Vec3 n = cr * (1.0f / sn);
        const float angle = std::atan2(sn, cs);
        for (int k = 0; k < kPoseGpuBones; k++) {
            PoseBoneGPU& g = P.bones[k];
            float c0[3], c1[3], c2[3];
            pose_rotation(n, angle * (float)(k + 1) / (float)kPoseGpuBones, c0, c1, c2);
            for (int i = 0; i < 3; i++) { g.r0[i] = c0[i]; g.r1[i] = c1[i]; g.r2[i] = c2[i]; }
        }
        // The lever rides the swing at its own distance (before the empty-binding
        // bail: the handle moves regardless).
        const float* r0 = P.bones[kPoseGpuBones - 1].r0;
        const float* r1 = P.bones[kPoseGpuBones - 1].r1;
        const float* r2 = P.bones[kPoseGpuBones - 1].r2;
        hinge.lever = hinge.anchor + Vec3(r0[0] * v0.x + r1[0] * v0.y + r2[0] * v0.z,
                                          r0[1] * v0.x + r1[1] * v0.y + r2[1] * v0.z,
                                          r0[2] * v0.x + r1[2] * v0.y + r2[2] * v0.z);
    }

    if (move.affected_list.empty()) return;

    ctx.compute.dispatch_pose_apply(P, ctx.renderer.vbo_pos, ctx.mesh.vertex_count());

    // From here it is apply_move_gpu's tail: mirror sink, normals, touched list.
    if (ctx.mirror_pairs)
        ctx.compute.dispatch_mirror_project_header(ctx.renderer.vbo_pos, ctx.vertex_count,
                                                   ctx.compute.move_affected_ssbo);
    if (ctx.compute.has_gpu_normals())
        ctx.compute.expand_normals_from(ctx.compute.move_affected_ssbo, 0,
                                        ctx.compute.move_buffers_capacity,
                                        ctx.mesh.vertex_count(), ctx.mirror_pairs,
                                        ctx.renderer.ebo);
    if (gpu_touched) {
        fold_move_capture(*this, ctx);
    } else if (!capture_pending) {
        dirty_verts = move.affected_list;
        snap_and_mirror_dirty(*this, ctx, anchor_pos.x);
        move.capture_booked = true;
    }

    gpu_positions_deferred = true;
}

uint32_t BrushStroke::apply_clip_gpu(DabContext& ctx, const ClipPath& path, bool flip) {
    dirty_verts.clear();
    if (!is_active() || !ctx.compute.has_pose() || move.captured) return 0;

    ctx.compute.ensure_accum_buffer(ctx.vertex_count);
    ctx.compute.ensure_move_buffers(ctx.vertex_count);

    // One-shot and user-paced like remesh, so a whole-mesh CPU pass is fine here; it
    // is never per frame. The binding's buffers are reused: ids, then the targets
    // where pose_apply reads its pen-down positions, and zero weights, so with no
    // bones each vertex is written exactly where clip_bind put it.
    std::vector<uint32_t>& ids = pose.bind.ids;
    std::vector<float>& targets = pose.bind.init;
    clip_bind(ctx.mesh, ctx.cam, ctx.win_w, ctx.win_h, path, flip, ctx.mirror_x, ids, targets);
    const uint32_t n = (uint32_t)ids.size();
    pose.bind.w.assign((size_t)n * 8u, 0.0f);

    PoseParamsGPU& P = pose.params;
    P = PoseParamsGPU{};
    P.bone_count = 0;
    P.affected_count = n;
    ctx.compute.upload_pose_binding(ids.data(), targets.data(), pose.bind.w.data(), n);
    move.affected_list = ids;
    move.capture_tk = 0;
    move.capture_words = 0;
    move.total_dx = move.total_dy = move.total_dz = 0.0f;
    move.captured = true;
    if (n == 0) return 0;

    // The mirror sink's pivot (the topological pairs copy this side onto the other)
    // and the F-focus point: the first vertex the cut moved.
    anchor_pos = Vec3(targets[0], targets[1], targets[2]);
    anchor_valid = true;

    ctx.compute.dispatch_pose_apply(P, ctx.renderer.vbo_pos, ctx.mesh.vertex_count());

    // apply_pose_gpu's tail: mirror sink, normals, touched list.
    if (ctx.mirror_pairs)
        ctx.compute.dispatch_mirror_project_header(ctx.renderer.vbo_pos, ctx.vertex_count,
                                                   ctx.compute.move_affected_ssbo);
    if (ctx.compute.has_gpu_normals())
        ctx.compute.expand_normals_from(ctx.compute.move_affected_ssbo, 0,
                                        ctx.compute.move_buffers_capacity,
                                        ctx.mesh.vertex_count(), ctx.mirror_pairs,
                                        ctx.renderer.ebo);
    if (gpu_touched) {
        fold_move_capture(*this, ctx);
    } else {
        dirty_verts = move.affected_list;
        snap_and_mirror_dirty(*this, ctx, anchor_pos.x);
        move.capture_booked = true;
    }

    gpu_positions_deferred = true;
    return n;
}

// --- Post-dispatch methods ---

void BrushStroke::post_dab(DabContext& ctx) {
    // main.cpp calls this after every geo dab, but every apply_* clears dirty_verts on
    // entry, so for the async brushes the list is empty here and the real expansion
    // happens when the readback lands. Move and limb are the exception: they fill
    // dirty_verts synchronously from their capture list, and this is their only call.
    if (dirty_verts.empty()) return;
    // The GPU expands the same lists itself (kick_dab_readback / apply_move_gpu).
    if (ctx.compute.has_gpu_normals()) return;
    ScopedStage _stage(StageTimers::S_EXPAND);
    static std::vector<uint32_t> dab_affected;
    ctx.mesh.expand_dirty_to_affected(dirty_verts, dab_affected);
    // Amplification is the number that sizes both this stage and the normals sort that
    // consumes its output, so count it where it is known rather than inferring it.
    g_stage.count_expand(dirty_verts.size(), dab_affected.size());
    gpu_dirty.insert(gpu_dirty.end(), dab_affected.begin(), dab_affected.end());
}

void BrushStroke::post_frame(DabContext& ctx) {
    // Block AABBs are rebuilt once per frame, before that frame's first dab, and the
    // frame's selection is reset with them. Within a frame the only vertices that move
    // are ones an earlier dab displaced, and their blocks are already selected — which
    // is what makes a per-frame sticky set both safe and tight.
    blocks_need_rebuild = true;
    drain_dab_readbacks(ctx);

    if (ctx.compute.has_gpu_normals()) {
        ScopedStage _stage(StageTimers::S_NORMALS);
        if (ctx.compute.flush_gpu_normals(ctx.mesh.vertex_count(), ctx.renderer.vbo_pos,
                                          ctx.renderer.vbo_norm, ctx.renderer.ebo))
            gpu_normals_deferred = true;
        return;
    }
    if (gpu_dirty.empty()) return;

    {
        ScopedStage _stage(StageTimers::S_NORMALS);
        std::sort(gpu_dirty.begin(), gpu_dirty.end());
        gpu_dirty.erase(std::unique(gpu_dirty.begin(), gpu_dirty.end()), gpu_dirty.end());
        ctx.compute.dispatch_compute_normals(gpu_dirty.data(),
                                              (uint32_t)gpu_dirty.size(),
                                              ctx.renderer.vbo_pos, ctx.renderer.vbo_norm,
                                              ctx.renderer.ebo);
    }
    gpu_normals_deferred = true;
    gpu_dirty.clear();
}


// --- Existing methods with member reference updates ---

void BrushStroke::apply_mask_gpu(DabContext& ctx, float dab_x, float dab_y,
                                 float strength, float hardness, bool invert) {

    // Reserve this dab's dirty-list region before any kernel can append to it.
    begin_dab(ctx, DAB_MASK);
    if (!is_active()) return;
    if (!ctx.compute.supported || !ctx.compute.has_mask()) return;

    set_anchor(ctx.mesh, ctx.cam, dab_x, dab_y, ctx.eff_brush_size, ctx.win_h, ctx.renderer);
    if (!anchor_valid) return;

    float paint_strength = invert ? -strength : strength;

    MaskPaintParams p{};
    p.anchor_a_x = anchor_pos.x;
    p.anchor_a_y = anchor_pos.y;
    p.anchor_a_z = anchor_pos.z;
    p.anchor_b_x = -anchor_pos.x;
    p.anchor_b_y =  anchor_pos.y;
    p.anchor_b_z =  anchor_pos.z;
    p.use_b = ctx.mirror_x ? 1 : 0;
    p.world_radius = anchor_world_radius;
    p.hardness = hardness;
    p.paint_strength = paint_strength;
    p.vertex_count = ctx.mesh.vertex_count();

    set_alpha_dab(ctx, true);
    ctx.compute.dispatch_mask_paint(p, ctx.renderer.vbo_pos);

    // Dirty list lands async → mask first-touch snapshots in drain_dab_readbacks.
    // mesh.mask stays pen-down-stale all stroke, so the delayed snapshot reads the
    // same pre-stroke values the synchronous one did.
    kick_dab_readback(ctx, DAB_MASK);

    gpu_mask_deferred = true;
    needs_mesh_update = true;
}

void BrushStroke::apply_mask_smooth_gpu(DabContext& ctx, float dab_x, float dab_y,
                                        float strength, float hardness) {

    // Reserve this dab's dirty-list region before any kernel can append to it.
    begin_dab(ctx, DAB_MASK);
    if (!is_active()) return;
    if (!ctx.compute.supported || !ctx.compute.has_mask_smooth()) return;

    set_anchor(ctx.mesh, ctx.cam, dab_x, dab_y, ctx.eff_brush_size, ctx.win_h, ctx.renderer);
    if (!anchor_valid) return;

    MaskPaintParams p{};
    p.anchor_a_x = anchor_pos.x;
    p.anchor_a_y = anchor_pos.y;
    p.anchor_a_z = anchor_pos.z;
    p.anchor_b_x = -anchor_pos.x;
    p.anchor_b_y =  anchor_pos.y;
    p.anchor_b_z =  anchor_pos.z;
    p.use_b = ctx.mirror_x ? 1 : 0;
    p.world_radius = anchor_world_radius;
    p.hardness = hardness;
    p.paint_strength = strength;        // blend amount toward neighbour average
    p.vertex_count = ctx.mesh.vertex_count();

    ctx.compute.dispatch_mask_smooth(p, ctx.renderer.vbo_pos, ctx.renderer.ebo);

    // Dirty list lands async → mask first-touch snapshots in drain_dab_readbacks.
    kick_dab_readback(ctx, DAB_MASK);

    gpu_mask_deferred = true;
    needs_mesh_update = true;
}

void BrushStroke::apply_density_gpu(DabContext& ctx, float dab_x, float dab_y,
                                    float strength, float hardness, bool invert) {

    // Reserve this dab's dirty-list region before any kernel can append to it.
    begin_dab(ctx, DAB_DENSITY);
    if (!is_active()) return;
    if (!ctx.compute.supported || !ctx.compute.has_density_kernels()) return;

    set_anchor(ctx.mesh, ctx.cam, dab_x, dab_y, ctx.eff_brush_size, ctx.win_h, ctx.renderer);
    if (!anchor_valid) return;

    MaskPaintParams p{};
    p.anchor_a_x = anchor_pos.x;
    p.anchor_a_y = anchor_pos.y;
    p.anchor_a_z = anchor_pos.z;
    p.anchor_b_x = -anchor_pos.x;
    p.anchor_b_y =  anchor_pos.y;
    p.anchor_b_z =  anchor_pos.z;
    p.use_b = ctx.mirror_x ? 1 : 0;
    p.world_radius = anchor_world_radius;
    p.hardness = hardness;
    p.paint_strength = invert ? -strength : strength;   // paint raises, Ctrl lowers
    p.vertex_count = ctx.mesh.vertex_count();

    set_alpha_dab(ctx, true);
    ctx.compute.dispatch_density_paint(p, ctx.renderer.vbo_pos);
    // The density view shows colormap(field) in the colour VBO — refresh it in the
    // same batch cadence as the dab (full pass; micro work).
    ctx.compute.dispatch_density_colormap(p.vertex_count);

    // Dirty list lands async → density first-touch snapshots in drain_dab_readbacks.
    kick_dab_readback(ctx, DAB_DENSITY);

    gpu_density_deferred = true;
    needs_mesh_update = true;
}

void BrushStroke::apply_density_smooth_gpu(DabContext& ctx, float dab_x, float dab_y,
                                           float strength, float hardness) {

    // Reserve this dab's dirty-list region before any kernel can append to it.
    begin_dab(ctx, DAB_DENSITY);
    if (!is_active()) return;
    if (!ctx.compute.supported || !ctx.compute.has_density_smooth()) return;

    set_anchor(ctx.mesh, ctx.cam, dab_x, dab_y, ctx.eff_brush_size, ctx.win_h, ctx.renderer);
    if (!anchor_valid) return;

    MaskPaintParams p{};
    p.anchor_a_x = anchor_pos.x;
    p.anchor_a_y = anchor_pos.y;
    p.anchor_a_z = anchor_pos.z;
    p.anchor_b_x = -anchor_pos.x;
    p.anchor_b_y =  anchor_pos.y;
    p.anchor_b_z =  anchor_pos.z;
    p.use_b = ctx.mirror_x ? 1 : 0;
    p.world_radius = anchor_world_radius;
    p.hardness = hardness;
    p.paint_strength = strength;        // blend amount toward neighbour average
    p.vertex_count = ctx.mesh.vertex_count();

    ctx.compute.dispatch_density_smooth(p, ctx.renderer.vbo_pos, ctx.renderer.ebo);
    ctx.compute.dispatch_density_colormap(p.vertex_count);

    // Dirty list lands async → density first-touch snapshots in drain_dab_readbacks.
    kick_dab_readback(ctx, DAB_DENSITY);

    gpu_density_deferred = true;
    needs_mesh_update = true;
}

// Re-blend the paint layers over what this dab changed. The cheap path walks the dab's
// dirty list, so it only sees the ids that FIT its region: a dab with no region (cap 0)
// or one that overruns it changed colours the list doesn't name, and those stayed on
// screen unblended. That read as "smoothing stopped working" (2026-10-18). With no
// region, re-blend the whole mesh now; an overrun is only known when the read lands,
// so drain_dab_readbacks re-blends then. One pass over the mesh, and rare.
void BrushStroke::composite_after_color_dab(DabContext& ctx, uint32_t vc) {
    if (dab_region_valid) ctx.compute.dispatch_color_composite_dirty(vc);
    else                  ctx.compute.dispatch_color_composite_all(vc);
}

void BrushStroke::apply_color_gpu(DabContext& ctx, float dab_x, float dab_y,
                                  float strength, float hardness, bool erase,
                                  const float* rgb) {

    // Reserve this dab's dirty-list region before any kernel can append to it.
    begin_dab(ctx, DAB_COLOR);
    if (!is_active()) return;
    if (!ctx.compute.supported || !ctx.compute.has_color()) return;

    set_anchor(ctx.mesh, ctx.cam, dab_x, dab_y, ctx.eff_brush_size, ctx.win_h, ctx.renderer);
    if (!anchor_valid) return;

    ColorPaintParams p{};
    p.anchor_a_x = anchor_pos.x;
    p.anchor_a_y = anchor_pos.y;
    p.anchor_a_z = anchor_pos.z;
    p.anchor_b_x = -anchor_pos.x;
    p.anchor_b_y =  anchor_pos.y;
    p.anchor_b_z =  anchor_pos.z;
    p.use_b = ctx.mirror_x ? 1 : 0;
    p.world_radius = anchor_world_radius;
    p.hardness = hardness;
    p.paint_strength = strength;
    if (erase) {
        // Erase = lerp toward transparent. On the Base layer that shows the white the
        // composite starts from (the old "lerp toward white" look); on any other layer
        // it reveals whatever is below.
        p.paint_r = p.paint_g = p.paint_b = 0.0f;
        p.paint_a = 0.0f;
    } else {
        const float* c = rgb ? rgb : ctx.input.paint_color;
        p.paint_r = c[0];
        p.paint_g = c[1];
        p.paint_b = c[2];
    }
    p.vertex_count = ctx.mesh.vertex_count();

    // A decal stamps its own colours (erasing: in its shape). Its rectangle and depth
    // window reach past the brush sphere (corners at up to sqrt(3) radii), so the
    // kernel's outer gate and the block culling get the wider radius; the stamp's
    // own size still comes from the real one, in the alpha frame.
    p.decal = ctx.input.decal_brush && ctx.compute.decal_loaded;
    if (p.decal) p.world_radius = anchor_world_radius * 1.74f;
    set_alpha_dab(ctx, true, p.decal);
    ctx.compute.dispatch_color_paint(p, ctx.renderer.vbo_pos);
    composite_after_color_dab(ctx, p.vertex_count);

    // Dirty list lands async → color first-touch snapshots in drain_dab_readbacks.
    kick_dab_readback(ctx, DAB_COLOR);

    gpu_color_deferred = true;
    needs_mesh_update = true;
}

void BrushStroke::apply_color_smooth_gpu(DabContext& ctx, float dab_x, float dab_y,
                                         float strength, float hardness,
                                         float flow_sx, float flow_sy) {
    // Blend's direction: the screen step between dabs turned into the camera plane,
    // the same right/up frame Move drags in. A tilted surface still reads the right
    // way: the shader only compares it against edge directions.
    const bool blend = flow_sx != 0.0f || flow_sy != 0.0f;
    Vec3 flow = {0, 0, 0};
    if (blend) {
        Vec3 pos = ctx.cam.get_position();
        Vec3 fwd = (ctx.cam.target - pos).normalized();
        Vec3 right = fwd.cross(Vec3{0, 1, 0}).normalized();
        Vec3 up = right.cross(fwd).normalized();
        flow = (right * flow_sx + up * (-flow_sy)).normalized();
    }
    // Each pass is a full dab (its own dirty-list region and readback), as Stipple's
    // stamps are. Spreading further means more passes: one ring per pass.
    const int passes = blend ? 3 : 2;
    for (int pass = 0; pass < passes; pass++) {
        // Reserve this dab's dirty-list region before any kernel can append to it.
        begin_dab(ctx, DAB_COLOR);
        if (!is_active()) return;
        if (!ctx.compute.supported || !ctx.compute.has_color_smooth()) return;

        set_anchor(ctx.mesh, ctx.cam, dab_x, dab_y, ctx.eff_brush_size, ctx.win_h, ctx.renderer);
        if (!anchor_valid) return;

        ColorPaintParams p{};
        p.anchor_a_x = anchor_pos.x;
        p.anchor_a_y = anchor_pos.y;
        p.anchor_a_z = anchor_pos.z;
        p.anchor_b_x = -anchor_pos.x;
        p.anchor_b_y =  anchor_pos.y;
        p.anchor_b_z =  anchor_pos.z;
        p.use_b = ctx.mirror_x ? 1 : 0;
        p.world_radius = anchor_world_radius;
        p.hardness = hardness;
        p.paint_strength = strength;        // blend amount toward neighbour average
        p.vertex_count = ctx.mesh.vertex_count();
        if (blend) {
            p.flow_x = flow.x; p.flow_y = flow.y; p.flow_z = flow.z;
            p.flow_amt = 1.0f;
        }

        ctx.compute.dispatch_color_smooth(p, ctx.renderer.vbo_pos, ctx.renderer.ebo);
        composite_after_color_dab(ctx, p.vertex_count);

        // Dirty list lands async → color first-touch snapshots in drain_dab_readbacks.
        kick_dab_readback(ctx, DAB_COLOR);
    }

    gpu_color_deferred = true;
    needs_mesh_update = true;
}

void BrushStroke::apply_mask(Renderer& renderer, const Camera& cam,
                              const Mesh& mesh,
                              float screen_x, float screen_y,
                              float brush_radius, float strength, float hardness,
                              bool invert, bool mirror_x,
                              int screen_w, int screen_h) {
    if (!is_active()) return;

    set_anchor(mesh, cam, screen_x, screen_y, brush_radius, screen_h, renderer);

    if (mask.delta.empty()) mask.delta.assign(vertex_count, 0.0f);

    float paint_strength = invert ? -strength : strength;
    bool use_mirror = mirror_x && !mesh.mirror_x_map.empty();

    walk_brush_region(mesh, screen_x, screen_y, brush_radius, screen_w, screen_h,
        [&](uint32_t i0, uint32_t i1, uint32_t i2,
            float /*bu*/, float /*bv*/, float /*bw*/, float dist, float eff_radius, int /*stride*/, int /*pixel_idx*/) {
            float w = falloff(dist, eff_radius, hardness);
            if (w <= 0.0f) return;

            float contrib = paint_strength * w;
            mask.delta[i0] += contrib;
            mask.delta[i1] += contrib;
            mask.delta[i2] += contrib;

            if (use_mirror) {
                uint32_t mi0 = mirror_of(i0, mesh);
                uint32_t mi1 = mirror_of(i1, mesh);
                uint32_t mi2 = mirror_of(i2, mesh);
                mask.delta[mi0] += contrib;
                mask.delta[mi1] += contrib;
                mask.delta[mi2] += contrib;
            }
        });
}

void BrushStroke::commit_undo(const Mesh& mesh, UndoStack& stack, const MultiresStack& multires) {
    if (snap_list.empty() && !fin_touched_n) return;

    UndoEntry e;
    e.level        = stroke_level;
    e.targets_base = stroke_writes_to_base;
    e.disp_index   = stroke_disp_index;

    // GPU touched list: the ring span holds (old,new) AND the ids, so the entry
    // carries no CPU arrays at all until something spills it.
    if (fin_touched_n) {
        if (fin_cpu_entry) {
            const size_t n = fin_cpu_ids.size();
            e.verts = fin_cpu_ids;
            e.old_x.resize(n); e.old_y.resize(n); e.old_z.resize(n);
            e.new_x.resize(n); e.new_y.resize(n); e.new_z.resize(n);
            for (size_t k = 0; k < n; k++) {
                const float* p = &fin_cpu_pairs[k * 6];
                e.old_x[k] = p[0]; e.old_y[k] = p[1]; e.old_z[k] = p[2];
                e.new_x[k] = p[3]; e.new_y[k] = p[4]; e.new_z[k] = p[5];
            }
        } else {
            e.ring_offset  = stroke_ring_base;
            e.ring_vcount  = fin_touched_n;
            e.ring_has_ids = true;
        }
        stack.push(std::move(e));
        return;
    }

    size_t n = snap_list.size();

    // When the pen-up diff captured (old,new) into the GPU undo ring, the ring is
    // packed densely by snap_list index and now OWNS the (old,new) values (2c-iii).
    const bool ring = (stroke_ring_base != SIZE_MAX);

    if (ring) {
        // The flip dropped the pen-up readback, so mesh.pos/disp are stale here — do
        // NOT read them. Record the unfiltered snap_list (verts[k] aligns with ring
        // slot k). old_*/new_* stay empty: entry_bytes counts the entry by its vertex
        // count, and every CPU reader spills the real values from the ring first.
        e.verts = snap_list;
        e.ring_offset = stroke_ring_base;
        e.ring_vcount = (uint32_t)n;
    } else {
        // Degrade path (no ring capture): the readback ran, mesh.pos/disp are fresh.
        e.verts.reserve(n);
        e.old_x.reserve(n); e.old_y.reserve(n); e.old_z.reserve(n);
        e.new_x.reserve(n); e.new_y.reserve(n); e.new_z.reserve(n);
        for (uint32_t v : snap_list) {
            float ox = snap_x[v], oy = snap_y[v], oz = snap_z[v];
            float nx, ny, nz;
            if (stroke_writes_to_base) {
                nx = mesh.pos_x[v]; ny = mesh.pos_y[v]; nz = mesh.pos_z[v];
            } else {
                nx = multires.disp[stroke_disp_index][v].x;
                ny = multires.disp[stroke_disp_index][v].y;
                nz = multires.disp[stroke_disp_index][v].z;
            }
            if (ox == nx && oy == ny && oz == nz) continue;
            e.verts.push_back(v);
            e.old_x.push_back(ox); e.old_y.push_back(oy); e.old_z.push_back(oz);
            e.new_x.push_back(nx); e.new_y.push_back(ny); e.new_z.push_back(nz);
        }
    }

    stack.push(std::move(e));
}

void BrushStroke::commit_mask_undo(const Mesh& mesh, UndoStack& stack) {
    if (mask.snap_list.empty()) return;

    UndoEntry e;
    e.kind      = UndoEntry::Kind::MASK;

    for (uint32_t v : mask.snap_list) {
        float old_val = mask.snap[v];
        float new_val = (v < (uint32_t)mesh.mask.size()) ? mesh.mask[v] : 0.0f;
        if (old_val == new_val) continue;
        e.verts.push_back(v);
        e.old_mask.push_back(old_val);
        e.new_mask.push_back(new_val);
    }

    stack.push(std::move(e));
}

void BrushStroke::commit_color_undo(const Mesh& mesh, UndoStack& stack) {
    if (color.snap_list.empty()) return;

    UndoEntry e;
    e.kind = UndoEntry::Kind::PAINT;
    e.paint_layer_id = paint_layers_active_id(mesh.paint_layers);

    for (uint32_t v : color.snap_list) {
        uint32_t old_val = color.snap[v];
        uint32_t new_val = (v < (uint32_t)mesh.color.size()) ? mesh.color[v] : 0xFFFFFFFFu;
        if (old_val == new_val) continue;
        e.verts.push_back(v);
        e.old_color.push_back(old_val);
        e.new_color.push_back(new_val);
    }

    if (e.verts.empty()) return;
    stack.push(std::move(e));
}

void BrushStroke::commit_density_undo(const Mesh& mesh, UndoStack& stack) {
    if (density.snap_list.empty()) return;

    UndoEntry e;
    e.kind = UndoEntry::Kind::DENSITY;

    for (uint32_t v : density.snap_list) {
        float old_val = density.snap[v];
        float new_val = (v < (uint32_t)mesh.density.size()) ? mesh.density[v] : 0.5f;
        if (old_val == new_val) continue;
        e.verts.push_back(v);
        e.old_mask.push_back(old_val);   // DENSITY reuses the MASK float pair
        e.new_mask.push_back(new_val);
    }

    if (e.verts.empty()) return;
    stack.push(std::move(e));
}

void BrushStroke::apply_mask_changes(Mesh& mesh, std::vector<uint32_t>& dirty_verts_out) {
    dirty_verts_out.clear();

    if (mask.delta.empty()) return;

    if (mesh.mask.empty()) {
        mesh.mask.assign(mesh.vertex_count(), 0.0f);
    } else if (mesh.mask.size() < mesh.vertex_count()) {
        mesh.mask.resize(mesh.vertex_count(), 0.0f);
    }

    if (mask.snap_flag.empty()) {
        mask.snap_flag.assign(vertex_count, false);
        mask.snap.assign(vertex_count, 0.0f);
    }

    for (uint32_t v = 0; v < vertex_count; v++) {
        if (v >= mask.delta.size() || mask.delta[v] == 0.0f) continue;

        if (!mask.snap_flag[v]) {
            mask.snap_flag[v] = true;
            mask.snap[v] = mesh.mask[v];
            mask.snap_list.push_back(v);
        }

        float new_val = std::max(0.0f, std::min(1.0f, mesh.mask[v] + mask.delta[v]));
        mesh.mask[v] = new_val;
        dirty_verts_out.push_back(v);
    }

    std::fill(mask.delta.begin(), mask.delta.end(), 0.0f);
}

bool BrushStroke::finalize(DabContext& ctx, Mesh& mesh, UndoStack& stack,
                           MultiresStack& multires, MultiresGPU& mgpu,
                           Renderer& renderer, BrushType brush_type,
                           bool autosmooth, bool& had_update) {
    had_update = false;

    if (fin_state == FinState::IDLE) {
        // Tick 0: stop dab processing and freeze the commit inputs — the user can
        // switch brush/toggles while the reconcile is in flight.
        fin_state = FinState::DRAIN;
        phase = StrokePhase::END;
        fin_brush_type = brush_type;
        fin_autosmooth = autosmooth;
        fin_ring_captured = false;
        fin_whole_mesh = false;
        stroke_ring_base = SIZE_MAX;   // set below iff the pen-up diff captured into the ring (3b-iv)
        g_penup.begin();
    }
    PenTick _pen_tick;

    if (fin_state == FinState::DRAIN) {
        // Stage 1a: land every in-flight dab readback — snap_list must be complete
        // before autosmooth spans it and the ring diff sizes off it. post_frame also
        // dispatches partial normals for the late-landing dabs.
        {
            ScopedPen _p(PenUpProbe::P_DRAIN);
            post_frame(ctx);
        }
        if (dab_readbacks_pending()) return false;   // tick again next frame
        // Every region has retired by here, so the next stroke starts on a clean ring
        // rather than inheriting a head part-way down the buffer.
        ctx.compute.dirty_arena_reset();

        // GPU touched list: the one thing pen-up needs from it is its size — the ring
        // span is reserved from the count. Two header words, read async; finalize
        // already spans frames, so this costs one extra tick at most.
        fin_touched_n = 0;
        fin_cpu_entry = false;
        if (gpu_touched && (touched_any || touched_lost) && compute
            && compute->touched_list_ssbo.handle) {
            fin_touched_tk = gpu::read_buffer_async(compute->gpu_dev, compute->touched_list_ssbo,
                                                    0, 2 * sizeof(uint32_t));
            g_penup.read(2 * sizeof(uint32_t));
        }
        fin_state = FinState::COUNT;
    }

    if (fin_state == FinState::COUNT) {
        if (fin_touched_tk) {
            if (!gpu::ticket_ready(compute->gpu_dev, fin_touched_tk)) return false;
            uint32_t header[2] = { 0, 0 };
            const bool ok = gpu::ticket_take(compute->gpu_dev, fin_touched_tk, header,
                                             sizeof(header));
            fin_touched_tk = 0;
            fin_touched_n = std::min(header[1], vertex_count);
            // A region overflowed (flag) or a dab got none (lost): some changed ids were
            // never recorded, so the only exact entry covers every vertex. Loud; the
            // whole-mesh regions make it unreachable short of a failed read.
            if (!ok || header[0] || touched_lost) {
                std::printf("[touched] %s — whole-mesh undo entry for this stroke\n",
                            !ok ? "header read FAILED" : header[0] ? "a region overflowed"
                                                                   : "a dab had no region");
                static std::vector<uint32_t> all;
                all.resize((size_t)vertex_count + 2);
                all[0] = 0;
                all[1] = vertex_count;
                for (uint32_t v = 0; v < vertex_count; v++) all[(size_t)v + 2] = v;
                gpu::write_buffer(compute->gpu_dev, compute->touched_list_ssbo, 0, all.data(),
                                  ((uint64_t)vertex_count + 2) * sizeof(uint32_t));
                fin_touched_n = vertex_count;
                fin_whole_mesh = true;
            }
        }
        if (snapped_whole_mesh) fin_whole_mesh = true;
        // The list is every vertex so undo stays exact, not because the stroke went there:
        // nothing below may smooth or repair by it. On a 3.3M-vertex mesh the fold guard
        // went over the whole of it, 10 s on a Vega 8.
        if (fin_whole_mesh)
            std::printf("[pen-up] touched list lost: no autosmooth or fold guard for this stroke\n");
        ScopedPen _kick(PenUpProbe::P_KICK);

        // Stage 1b: GPU-side pen-up work, then kick the async buffer reads.
        //
        // Autosmooth: one Laplacian pass over the stroke's affected verts before
        // we read positions back. The smoothed positions become the "after" state
        // recorded in the undo entry. Draw-only — other brushes have their own
        // tuning. Mask gating is built into the shader.
        static constexpr float AUTOSMOOTH_STRENGTH   = 0.3f;
        static constexpr int   AUTOSMOOTH_ITERATIONS = 1;
        // GPU touched list: the pen-up kernels read their ids from dirty_verts_ssbo;
        // put the stroke list there GPU-side instead of uploading snap_list.
        const uint32_t tn = fin_touched_n;
        // Each step below goes to the GPU as its own job (gpu::flush, like the dabs and
        // the Smooth passes). As one job, a big stroke's fold repair can pass 2 s on a
        // Vega 8 iGPU, which trips the amdgpu watchdog: the GPU is reset and the app
        // goes with it.
        if (tn) {
            compute->ensure_dirty_verts(tn);
            compute->copy_touched_ids(compute->dirty_verts_ssbo, 0, tn);
        }
        if (tn && fin_autosmooth && !fin_whole_mesh
            && fin_brush_type == BrushType::DRAW
            && compute->has_stroke_smooth()
            && compute->adjacency_vertex_count > 0) {
            const uint32_t vc_now = mesh.vertex_count();
            for (int it = 0; it < AUTOSMOOTH_ITERATIONS; it++)
                compute->dispatch_stroke_smooth_apply(nullptr, tn, AUTOSMOOTH_STRENGTH,
                                                       renderer.vbo_pos, renderer.ebo);
            if (ctx.mirror_pairs)
                compute->dispatch_mirror_project_ids(renderer.vbo_pos, vc_now, tn);
            // One-ring normals of the smoothed set, expanded from the list on the GPU.
            compute->expand_normals_from(compute->touched_list_ssbo, 1, vc_now, vc_now,
                                         ctx.mirror_pairs, renderer.ebo);
            compute->flush_gpu_normals(vc_now, renderer.vbo_pos, renderer.vbo_norm,
                                       renderer.ebo);
            gpu::flush(compute->gpu_dev);
            gpu_normals_deferred = true;
            gpu_positions_deferred = true;
        }
        if (fin_autosmooth && !fin_whole_mesh
            && fin_brush_type == BrushType::DRAW
            && !snap_list.empty()
            && compute && compute->supported
            && compute->has_stroke_smooth()
            && compute->adjacency_vertex_count > 0) {
            for (int it = 0; it < AUTOSMOOTH_ITERATIONS; it++) {
                compute->dispatch_stroke_smooth_apply(snap_list.data(),
                                                       (uint32_t)snap_list.size(),
                                                       AUTOSMOOTH_STRENGTH,
                                                       renderer.vbo_pos, renderer.ebo);
            }
            // Symmetry sink: autosmooth moved positions after the last per-dab
            // projection, so project once more before normals / undo capture /
            // multires diff read them. snap_list ids are already resident in
            // dirty_verts_ssbo (uploaded by stroke_smooth above).
            if (ctx.mirror_pairs)
                compute->dispatch_mirror_project_ids(renderer.vbo_pos,
                                                     mesh.vertex_count(),
                                                     (uint32_t)snap_list.size());
            // Refresh normals for the smoothed verts so the deferred normal
            // readback below picks up post-smoothing values.
            if (compute->has_normals()) {
                compute->dispatch_compute_normals(snap_list.data(),
                                                   (uint32_t)snap_list.size(),
                                                   renderer.vbo_pos, renderer.vbo_norm,
                                                   renderer.ebo);
                gpu_normals_deferred = true;
            }
            gpu::flush(compute->gpu_dev);
            // Smoothing changed positions on the VBO; force the deferred-readback
            // path below so mesh.pos_* / multires sync to the new state.
            gpu_positions_deferred = true;
        }

        // Fold guard: a fan the stroke folded over itself (crease walls pushed through each
        // other, mostly inflate in a groove) has a noise normal, and the detail the diff
        // below stores against it comes back as a spike on the next level rebuild. Relax
        // just those verts toward their one-ring, a few passes, before anything is stored:
        // the fix is part of this stroke and its undo. Healthy creases don't trip it (the
        // [frames] CHECK test, coherence < 0.5). CHISEL_FOLD_GUARD=0 turns it off (A/B).
        static const bool fold_guard_on = [] {
            const char* e = std::getenv("CHISEL_FOLD_GUARD");
            return !(e && e[0] == '0');
        }();
        const uint32_t fg_n = tn ? tn : (uint32_t)snap_list.size();
        if (fold_guard_on && !fin_whole_mesh && gpu_positions_deferred && fg_n && compute && compute->supported
            && compute->has_fold_guard() && compute->adjacency_vertex_count > 0) {
            const uint32_t vc_now = mesh.vertex_count();
            if (!tn) {   // snap_list path: the ids aren't resident unless autosmooth put them there
                compute->ensure_dirty_verts(fg_n);
                gpu::write_buffer(compute->gpu_dev, compute->dirty_verts_ssbo, 0, snap_list.data(),
                                  (uint64_t)fg_n * sizeof(uint32_t));
            }
            const bool fg_ok = compute->begin_fold_guard(fg_n, vc_now, renderer.vbo_pos, renderer.ebo);
            // Full-strength passes; measured on a crease + inflate replay, folds left
            // after save went 660 -> 265 at 4 passes, ~100 at 8, ~65 at 16 (where it
            // plateaus: what's left is the rim of a patch inverted as a whole, which a
            // local relax only shrinks). Pass 0 looks for folds and lists them with
            // their rings; the rest only visit that list, and do nothing when it is empty
            // (nearly every stroke). One GPU job per pass.
            for (int pass = 0; fg_ok && pass < ComputeState::kFoldGuardPasses; pass++) {
                compute->dispatch_fold_guard(fg_n, vc_now, pass, 1.0f, renderer.vbo_pos, renderer.ebo);
                gpu::flush(compute->gpu_dev);
            }
            if (ctx.mirror_pairs)
                compute->dispatch_mirror_project_ids(renderer.vbo_pos, vc_now, fg_n);
            if (tn) {
                compute->expand_normals_from(compute->touched_list_ssbo, 1, vc_now, vc_now,
                                             ctx.mirror_pairs, renderer.ebo);
                compute->flush_gpu_normals(vc_now, renderer.vbo_pos, renderer.vbo_norm, renderer.ebo);
            } else if (compute->has_normals()) {
                compute->dispatch_compute_normals(snap_list.data(), fg_n, renderer.vbo_pos,
                                                  renderer.vbo_norm, renderer.ebo);
            }
            gpu::flush(compute->gpu_dev);
            gpu_normals_deferred = true;
            if (fg_ok)
                fin_fold_tk = gpu::read_buffer_async(compute->gpu_dev, compute->fold_list_ssbo, sizeof(uint32_t),
                                                     ComputeState::kFoldGuardPasses * sizeof(uint32_t));
            g_penup.read(ComputeState::kFoldGuardPasses * sizeof(uint32_t));
        }

        if (gpu_positions_deferred && tn) {
            // GPU touched list: the same diff, fed from the list. The ring span is 7
            // floats per vert — (old,new) as before, then the ids themselves — so the
            // entry needs nothing on the CPU. Nothing is read back.
            size_t ring_base = compute->undo_ring_reserve((size_t)tn * 7);
            if (ring_base != SIZE_MAX) {
                stroke_ring_base = ring_base;
                stack.ring_evict_overlap(ring_base * sizeof(float),
                                         (size_t)tn * 7 * sizeof(float), *compute);
                compute->dispatch_multires_diff(renderer.vbo_pos, mgpu.disp_ssbo,
                                                mgpu.frames_ssbo, mgpu.snap_pos_ssbo,
                                                mgpu.base_ssbo, nullptr, tn,
                                                stroke_writes_to_base,
                                                compute->undo_ring_ssbo.handle != 0,
                                                (uint32_t)ring_base);
                compute->copy_touched_ids(compute->undo_ring_ssbo,
                                          (ring_base + (size_t)tn * 6) * sizeof(float), tn);
                fin_ring_captured = true;
            } else {
                // Larger than the whole ring. Run the diff in chunks into a scratch
                // buffer and bring (id, old, new) down for a CPU-backed entry. Blocking,
                // but only a stroke that outgrows the ring budget (hundreds of MB) can
                // land here.
                std::printf("[touched] stroke of %u verts outgrows the undo ring — "
                            "chunked readback for a CPU entry\n", tn);
                constexpr uint32_t kChunk = 1u << 20;
                gpu::Buffer scratch = gpu::create_buffer(compute->gpu_dev, nullptr,
                                          (uint64_t)kChunk * 6 * sizeof(float),
                                          gpu::Usage::Storage);
                fin_cpu_ids.resize(tn);
                fin_cpu_pairs.resize((size_t)tn * 6);
                for (uint32_t off = 0; off < tn; off += kChunk) {
                    const uint32_t c = std::min(kChunk, tn - off);
                    gpu::copy_buffer(compute->gpu_dev, compute->touched_list_ssbo,
                                     (uint64_t)(2 + off) * sizeof(uint32_t),
                                     compute->dirty_verts_ssbo, 0,
                                     (uint64_t)c * sizeof(uint32_t));
                    compute->dispatch_multires_diff(renderer.vbo_pos, mgpu.disp_ssbo,
                                                    mgpu.frames_ssbo, mgpu.snap_pos_ssbo,
                                                    mgpu.base_ssbo, nullptr, c,
                                                    stroke_writes_to_base, true, 0, &scratch);
                    gpu::read_buffer(compute->gpu_dev, scratch, 0,
                                     (uint64_t)c * 6 * sizeof(float),
                                     &fin_cpu_pairs[(size_t)off * 6]);
                    gpu::read_buffer(compute->gpu_dev, compute->dirty_verts_ssbo, 0,
                                     (uint64_t)c * sizeof(uint32_t), &fin_cpu_ids[off]);
                }
                gpu::release_buffer(scratch);
                fin_cpu_entry = true;
            }
            // Either way the GPU now holds the truth and the CPU copy is stale for
            // these verts: record them in the entity's GPU-side stale list.
            mgpu.ensure_stale(vertex_count);
            compute->dispatch_touched_fold(compute->touched_list_ssbo, 1, vertex_count,
                                           mgpu.stale_mark_ssbo, mgpu.stale_list_ssbo,
                                           mgpu.stale_stamp, vertex_count, false);
            mgpu.mark_gpu_dirty();
        }

        if (gpu_positions_deferred && !snap_list.empty()) {
            // Phase 2b (GPU-resident undo): reproject the stroke delta into the
            // resident disp/base layer on the GPU, from the pen-down snapshots.
            size_t ring_base = SIZE_MAX;   // float offset of this stroke's span in the undo ring (3b-iii)
            if (compute && compute->supported && mgpu.supported
                && mgpu.level == stroke_level) {
                // Reserve float6 per touched vert; the diff shader fills (old,new). On
                // cap overflow reserve returns SIZE_MAX and we skip ring capture (the
                // CPU path stays authoritative — dual-bookkeeping in 3b-iii).
                ring_base = compute->undo_ring_reserve(snap_list.size() * 6);
                stroke_ring_base = ring_base;   // recorded on the UndoEntry by commit_undo (3b-iv)
                // Circular ring (3b-iv part 2): the span we just reserved may overwrite
                // older entries' bytes. Invalidate them (→ CPU-stage fallback) before the
                // diff fills the span. No-op until the ring wraps at the cap. (NOTE:
                // eviction block-reads the ring on wrap — rare; must leave the frame
                // before the JSPI flip.)
                if (ring_base != SIZE_MAX)
                    stack.ring_evict_overlap(ring_base * sizeof(float),
                                             snap_list.size() * 6 * sizeof(float), *compute);
                bool ring_ssbo = (ring_base != SIZE_MAX) && compute->undo_ring_ssbo.handle != 0;
                compute->dispatch_multires_diff(renderer.vbo_pos, mgpu.disp_ssbo,
                                                mgpu.frames_ssbo, mgpu.snap_pos_ssbo,
                                                mgpu.base_ssbo,
                                                snap_list.data(), (uint32_t)snap_list.size(),
                                                stroke_writes_to_base,
                                                ring_ssbo,
                                                (uint32_t)(ring_base == SIZE_MAX ? 0 : ring_base));
            }
            fin_ring_captured = (ring_base != SIZE_MAX);

#ifdef CHISEL_DEBUG_MULTIRES
            // Truth-check build only: blocking snapshot of the GPU diff result;
            // compared in stage 2 once the CPU result exists. (Debug builds accept
            // the in-frame sync.)
            if (compute && compute->supported && mgpu.supported
                && mgpu.level == stroke_level) {
                fin_gpu_diff_chk.resize(snap_list.size() * 3);
                const gpu::Buffer& src = stroke_writes_to_base ? mgpu.base_ssbo : mgpu.disp_ssbo;
                for (size_t i = 0; i < snap_list.size(); i++) {
                    gpu::read_buffer(compute->gpu_dev, src,
                        (uint64_t)snap_list[i] * 3 * sizeof(float),
                        (uint64_t)3 * sizeof(float), &fin_gpu_diff_chk[i * 3]);
                }
            }
#endif

            // THE FLIP (2c-iii): when the pen-up diff captured (old,new) into the GPU
            // undo ring, the GPU owns this stroke — no CPU position readback at all;
            // stage 2 just marks the CPU copy dirty (Scene materialize choke pulls it
            // down lazily). The degrade path (ring overflow OR no compute / level
            // mismatch) keeps the authoritative readback — kicked async here, landed
            // in stage 2.
            if (!fin_ring_captured) {
                fin_pos_tk = gpu::read_buffer_async(compute->gpu_dev, renderer.vbo_pos,
                                                    0, (uint64_t)vertex_count * 3 * sizeof(float));
                g_penup.read((uint64_t)vertex_count * 3 * sizeof(float));
            }
        }

        // One ticket per deferred buffer: the touched verts packed on the GPU, or the
        // whole buffer when the stroke covered much of the mesh. Never many small reads.
        // The snap lists are final by now (every dab has landed), so stage 2 finds each
        // value at its vert's place in the list.
        auto kick_listed = [&](const gpu::Buffer& src, const std::vector<uint32_t>& ids, bool& packed) {
            const uint32_t n = (uint32_t)ids.size();
            gpu::ReadTicket tk = 0;
            if (ComputeState::list_is_sparse(n, vertex_count))
                tk = compute->gather_async(src, 1, ids.data(), n);
            packed = tk != 0;
            const uint64_t bytes = (uint64_t)(packed ? n : vertex_count) * sizeof(uint32_t);
            if (!packed) tk = gpu::read_buffer_async(compute->gpu_dev, src, 0, bytes);
            g_penup.read(bytes);
            return tk;
        };
        if (gpu_mask_deferred && !mask.snap_list.empty() && compute)
            fin_mask_tk = kick_listed(renderer.vbo_mask, mask.snap_list, fin_mask_packed);
        if (gpu_color_deferred && !color.snap_list.empty() && compute)
            fin_color_tk = kick_listed(compute->color_ssbo, color.snap_list, fin_color_packed);
        if (gpu_density_deferred && !density.snap_list.empty() && compute)
            fin_density_tk = kick_listed(renderer.vbo_density, density.snap_list, fin_density_packed);
        // Normals only when the positions come down too. On the flipped path the CPU
        // positions stay stale and materialize_cpu() recomputes the 1-ring normals from
        // them once they are pulled — so a copy read here was always overwritten
        // unused. It was also the biggest thing pen-up did: the WHOLE normal buffer
        // (vc x 12 B, 120 MB at L10) for a snap-list-sized write, and on GL a blocking
        // read, ~205 ms of every L10 stroke (2026-09-23 [penup] run).
        if (gpu_normals_deferred && !snap_list.empty() && compute && !fin_ring_captured) {
            fin_norm_tk = gpu::read_buffer_async(compute->gpu_dev, renderer.vbo_norm,
                                                 0, (uint64_t)vertex_count * 3 * sizeof(float));
            g_penup.read((uint64_t)vertex_count * 3 * sizeof(float));
        }

        fin_state = FinState::READS;   // fall through — a ticket that has already landed is taken this frame
    }

    // ---- Stage 2: land the reads, sync CPU state, commit the undo entry ----
    if (fin_pos_tk || fin_mask_tk || fin_color_tk || fin_norm_tk || fin_density_tk || fin_fold_tk) {
        gpu::Device& dev = compute->gpu_dev;
        if (!gpu::ticket_ready(dev, fin_pos_tk) || !gpu::ticket_ready(dev, fin_mask_tk)
            || !gpu::ticket_ready(dev, fin_color_tk) || !gpu::ticket_ready(dev, fin_norm_tk)
            || !gpu::ticket_ready(dev, fin_density_tk) || !gpu::ticket_ready(dev, fin_fold_tk))
            return false;   // tick again next frame
    }
    if (fin_fold_tk) {
        uint32_t c[ComputeState::kFoldGuardPasses] = {};
        const bool ok = gpu::ticket_take(compute->gpu_dev, fin_fold_tk, c, sizeof(c));
        fin_fold_tk = 0;
        // Each pass counts the folded verts it met, so the row reads as "found, then what
        // was still folded at each later pass" (the last pass's leftovers aren't measured).
        // Slot 0 is the check, slot 1 the first relax pass, which meets the same folds.
        if (ok && c[0]) {
            std::printf("[fold-guard] %u folded vert(s) relaxed; still folded per pass:", c[0]);
            for (int i = 2; i < ComputeState::kFoldGuardPasses; i++) std::printf(" %u", c[i]);
            std::printf("\n");
        }
    }

    const uint32_t vc = vertex_count;

    // GPU touched list: stage 1 already left the GPU authoritative and folded the
    // stroke into the stale list — there is nothing to land or sync here.
    if (gpu_positions_deferred && fin_touched_n)
        gpu_positions_deferred = false;

    if (gpu_positions_deferred && !snap_list.empty()) {
        ScopedPen _p(PenUpProbe::P_POS);
        if (!fin_ring_captured) {
            // Invariant: this baseline (mesh.pos) is the pre-stroke surface. Staleness
            // only ever comes from a prior flipped stroke, and the flip requires
            // compute — so the only reachable !ring_captured case is !compute->supported
            // (or a never-flipped session), where no prior stroke went stale. Hence
            // mesh.pos is fresh here.
            fin_pos_buf.resize((size_t)vc * 3);
            gpu::ticket_take(compute->gpu_dev, fin_pos_tk, fin_pos_buf.data(),
                             (uint64_t)vc * 3 * sizeof(float));
            fin_pos_tk = 0;
            if (stroke_writes_to_base) {
                for (uint32_t v : snap_list) {
                    mesh.pos_x[v] = fin_pos_buf[(size_t)v * 3 + 0];
                    mesh.pos_y[v] = fin_pos_buf[(size_t)v * 3 + 1];
                    mesh.pos_z[v] = fin_pos_buf[(size_t)v * 3 + 2];
                    multires.base.pos_x[v] = mesh.pos_x[v];
                    multires.base.pos_y[v] = mesh.pos_y[v];
                    multires.base.pos_z[v] = mesh.pos_z[v];
                }
            } else {
                const auto& frames = multires.frames[stroke_disp_index];
                auto& disp = multires.disp[stroke_disp_index];
                for (uint32_t v : snap_list) {
                    float new_x = fin_pos_buf[(size_t)v * 3 + 0];
                    float new_y = fin_pos_buf[(size_t)v * 3 + 1];
                    float new_z = fin_pos_buf[(size_t)v * 3 + 2];
                    float dx = new_x - mesh.pos_x[v];
                    float dy = new_y - mesh.pos_y[v];
                    float dz = new_z - mesh.pos_z[v];
                    const Frame& f = frames[v];
                    disp[v].x += f.t.x*dx + f.t.y*dy + f.t.z*dz;
                    disp[v].y += f.b.x*dx + f.b.y*dy + f.b.z*dz;
                    disp[v].z += f.n.x*dx + f.n.y*dy + f.n.z*dz;
                    mesh.pos_x[v] = new_x;
                    mesh.pos_y[v] = new_y;
                    mesh.pos_z[v] = new_z;
                }
            }
        } else {
            // mesh.pos + disp/base now hold stale (pen-down) values; the ring holds
            // (old,new) and the VBO/SSBO hold the new state. Defer the sync.
            mgpu.mark_cpu_dirty(snap_list);
#ifdef CHISEL_DEBUG_MULTIRES
            // Truth-check build: exercise the real flip, then immediately materialize
            // through the same choke a CPU reader would use, so the diff/capture
            // err-compares below read freshly-materialized mesh.pos/disp (validates the
            // materialize indexing + the ring capture together). Release stays lazy.
            mgpu.materialize_cpu(multires, mesh, renderer.vbo_pos);
#endif
        }
        gpu_positions_deferred = false;

#ifdef CHISEL_DEBUG_MULTIRES
        // Phase 2b validation: GPU diff (snapshotted in stage 1) vs the CPU result we
        // just computed. Both should agree to float noise.
        bool gpu_diff_ran = compute && compute->supported && mgpu.supported
                            && mgpu.level == stroke_level;
        if (gpu_diff_ran) {
            double maxe = 0.0;
            if (stroke_writes_to_base) {
                for (size_t i = 0; i < snap_list.size(); i++) {
                    uint32_t v = snap_list[i];
                    maxe = std::max(maxe, (double)std::fabs(fin_gpu_diff_chk[i*3+0] - multires.base.pos_x[v]));
                    maxe = std::max(maxe, (double)std::fabs(fin_gpu_diff_chk[i*3+1] - multires.base.pos_y[v]));
                    maxe = std::max(maxe, (double)std::fabs(fin_gpu_diff_chk[i*3+2] - multires.base.pos_z[v]));
                }
            } else if (stroke_disp_index >= 0
                       && stroke_disp_index < (int)multires.disp.size()) {
                const auto& disp = multires.disp[stroke_disp_index];
                for (size_t i = 0; i < snap_list.size(); i++) {
                    uint32_t v = snap_list[i];
                    maxe = std::max(maxe, (double)std::fabs(fin_gpu_diff_chk[i*3+0] - disp[v].x));
                    maxe = std::max(maxe, (double)std::fabs(fin_gpu_diff_chk[i*3+1] - disp[v].y));
                    maxe = std::max(maxe, (double)std::fabs(fin_gpu_diff_chk[i*3+2] - disp[v].z));
                }
            }
            std::printf("[mgpu][debug] multires_diff L%d %s max|err|=%.3e (%zu verts)\n",
                        stroke_level, stroke_writes_to_base ? "base" : "disp",
                        maxe, snap_list.size());
        }

        // Phase 3b-iii validation: the (old,new) the diff shader wrote into the undo
        // ring vs the CPU truth — old should match the pen-down snapshot (snap_*),
        // new should match the post-readback CPU disp/pos.
        if (gpu_diff_ran && stroke_ring_base != SIZE_MAX) {
            static std::vector<float> ring_chk;   // 6 floats/vert: old(3) + new(3)
            ring_chk.resize(snap_list.size() * 6);
            compute->undo_ring_read(stroke_ring_base * sizeof(float),
                                    snap_list.size() * 6, ring_chk.data());
            double maxe_old = 0.0, maxe_new = 0.0;
            for (size_t i = 0; i < snap_list.size(); i++) {
                uint32_t v = snap_list[i];
                maxe_old = std::max(maxe_old, (double)std::fabs(ring_chk[i*6+0] - snap_x[v]));
                maxe_old = std::max(maxe_old, (double)std::fabs(ring_chk[i*6+1] - snap_y[v]));
                maxe_old = std::max(maxe_old, (double)std::fabs(ring_chk[i*6+2] - snap_z[v]));
                float nx, ny, nz;
                if (stroke_writes_to_base) {
                    nx = mesh.pos_x[v]; ny = mesh.pos_y[v]; nz = mesh.pos_z[v];
                } else {
                    nx = multires.disp[stroke_disp_index][v].x;
                    ny = multires.disp[stroke_disp_index][v].y;
                    nz = multires.disp[stroke_disp_index][v].z;
                }
                maxe_new = std::max(maxe_new, (double)std::fabs(ring_chk[i*6+3] - nx));
                maxe_new = std::max(maxe_new, (double)std::fabs(ring_chk[i*6+4] - ny));
                maxe_new = std::max(maxe_new, (double)std::fabs(ring_chk[i*6+5] - nz));
            }
            std::printf("[undo-ring][debug] capture L%d %s old|err|=%.3e new|err|=%.3e (%zu verts)\n",
                        stroke_level, stroke_writes_to_base ? "base" : "disp",
                        maxe_old, maxe_new, snap_list.size());
        }
#endif

        // Phase 1: keep the GPU residency mirror in sync with the disp/base edit we
        // just wrote to CPU storage. Active entity is offset 0, so vert index == SSBO
        // index. In the flipped ring path the diff shader already wrote disp_ssbo/
        // base_ssbo and CPU storage is stale, so re-uploading would clobber the GPU
        // truth — skip it (the SSBO is already current there).
        if (!fin_ring_captured)
            mgpu.upload_disp_partial(multires, stroke_level, snap_list);
    }

    // Land a kick_listed ticket: `list[k]`'s value is at k when packed, at the vert's id
    // when the whole buffer came down.
    auto land_listed = [&](gpu::ReadTicket& tk, bool packed, const std::vector<uint32_t>& list,
                           auto& buf, auto& out) {
        const size_t n = packed ? list.size() : (size_t)vc;
        buf.resize(n);
        // A failed read zero-fills: keep the pre-stroke values rather than write zeros.
        const bool ok = gpu::ticket_take(compute->gpu_dev, tk, buf.data(), (uint64_t)n * sizeof(buf[0]));
        tk = 0;
        if (!ok) { std::printf("[penup] a readback FAILED (%zu values)\n", n); return; }
        for (size_t k = 0; k < list.size(); k++) {
            const uint32_t v = list[k];
            if (v < vc) out[v] = buf[packed ? k : v];
        }
    };

    if (gpu_mask_deferred && !mask.snap_list.empty()) {
        ScopedPen _p(PenUpProbe::P_MASK);
        if (mesh.mask.empty()) mesh.mask.assign(mesh.vertex_count(), 0.0f);
        land_listed(fin_mask_tk, fin_mask_packed, mask.snap_list, fin_mask_buf, mesh.mask);
        gpu_mask_deferred = false;
    }

    if (gpu_color_deferred && !color.snap_list.empty()) {
        ScopedPen _p(PenUpProbe::P_COLOR);
        if (mesh.color.empty()) mesh.color.assign(mesh.vertex_count(), 0xFFFFFFFFu);
        else if (mesh.color.size() < mesh.vertex_count())
            mesh.color.resize(mesh.vertex_count(), 0xFFFFFFFFu);
        land_listed(fin_color_tk, fin_color_packed, color.snap_list, fin_color_buf, mesh.color);
        gpu_color_deferred = false;
    }

    if (gpu_density_deferred && !density.snap_list.empty()) {
        ScopedPen _p(PenUpProbe::P_DENSITY);
        if (mesh.density.empty()) mesh.density.assign(mesh.vertex_count(), 0.5f);
        else if (mesh.density.size() < mesh.vertex_count())
            mesh.density.resize(mesh.vertex_count(), 0.5f);
        land_listed(fin_density_tk, fin_density_packed, density.snap_list, fin_density_buf, mesh.density);
        gpu_density_deferred = false;
    }

    // Commit whatever the stroke actually changed, not what the brush type claims:
    // a smooth gesture during a mask/paint stroke (or a compute degrade path) can
    // touch a different category than fin_brush_type, and an entry keyed on the
    // wrong category records nothing — leaving an un-undoable edit on the mesh.
    // Each non-empty snap set gets its own entry; commit_*_undo self-filter
    // unchanged verts and push() drops empties, so pure strokes still push one.
    // Counted before the commits, which may consume the lists.
    const size_t pen_touched = snap_list.size() + fin_touched_n + mask.snap_list.size()
                             + color.snap_list.size() + density.snap_list.size();
    {
        ScopedPen _p(PenUpProbe::P_UNDO);
        if (!mask.snap_list.empty())
            commit_mask_undo(mesh, stack);
        if (!color.snap_list.empty())
            commit_color_undo(mesh, stack);
        if (!density.snap_list.empty())
            commit_density_undo(mesh, stack);
        if (!snap_list.empty() || fin_touched_n) {
            for (int fi = stroke_disp_index + 1; fi < (int)multires.frames.size(); fi++)
                multires.frames[fi].clear();
            commit_undo(mesh, stack, multires);
        }
    }

    if (gpu_normals_deferred) {
        ScopedPen _p(PenUpProbe::P_NORMALS);
        if (!snap_list.empty() && fin_norm_tk) {
            fin_norm_buf.resize((size_t)vc * 3);
            gpu::ticket_take(compute->gpu_dev, fin_norm_tk, fin_norm_buf.data(),
                             (uint64_t)vc * 3 * sizeof(float));
            fin_norm_tk = 0;
            for (uint32_t v : snap_list) {
                mesh.norm_x[v] = fin_norm_buf[(size_t)v * 3 + 0];
                mesh.norm_y[v] = fin_norm_buf[(size_t)v * 3 + 1];
                mesh.norm_z[v] = fin_norm_buf[(size_t)v * 3 + 2];
            }
        }
        gpu_normals_deferred = false;
    }

    had_update = needs_mesh_update;
    fin_state = FinState::IDLE;
    g_penup.report(vc, pen_touched);
    end();
    return true;
}

void BrushStroke::end() {
    g_stage.report();
    g_dirty_hist.report();
    phase = StrokePhase::NONE;
    needs_mesh_update = false;
    cached_triid.clear();
    cached_bary.clear();
    cached_w = 0;
    cached_h = 0;
    disp_x.clear();
    disp_y.clear();
    disp_z.clear();
    disp_weight.clear();
    dirty_verts.clear();
    gpu_dirty.clear();
    move.clear();
    snap_flag.clear();
    snap_x.clear();
    snap_y.clear();
    snap_z.clear();
    snap_list.clear();
    mask.clear();
    color.clear();
    density.clear();
    fin_touched_n = 0;
    fin_cpu_entry = false;
    std::vector<uint32_t>().swap(fin_cpu_ids);     // only the rare chunked path fills
    std::vector<float>().swap(fin_cpu_pairs);      // these, and they can be huge
}
