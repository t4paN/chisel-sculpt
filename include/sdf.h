#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "mesh.h"   // Vec3

class Scene;
struct ComputeState;

// SDF voxel-merge: join an arbitrary selection of mesh entities into ONE
// watertight manifold for export / 3D printing. GPU-native (three compute
// dispatches, flat SSBOs); the only CPU touch is a hash-weld on the final
// readback. Robust to non-watertight input via the generalized winding number.
// See sdf-remesh-spec.md for the full derivation.

// Marching-cubes corner grid spanning the soup AABB (with padding).
// Cell (i,j,k) corner index = i + (R+1)*(j + (R+1)*k).
struct SdfGrid {
    Vec3     origin;        // world pos of corner (0,0,0)
    float    voxel = 0.0f;  // edge length of one cell
    uint32_t R = 0;         // cells per axis (corners = R+1)
    uint32_t corners() const { return (R+1)*(R+1)*(R+1); }
    uint32_t cells()   const { return R*R*R; }
};

// ---- Pattern block of the SDF dialog (Mode / Pattern / Poles) ---------------
// How the merge lays its triangles, split into choices like a slicer's infill
// patterns. One table feeds the dialog (every skin), the keys and the settings
// file. Each row marks the entry that ships as the default; the dialog tags it
// "(default)". New entries go at the END of a row so a saved index keeps meaning the
// same thing. Only Pattern is shown since 2026-12-01: the Mode row (Surface Nets, its
// code still here, cleanup owed) and the Poles row (one choice) left the dialog.
enum class SdfPattern { CurvatureNudge = 0, Plain = 1, Curvature6 = 2, GraphPaper = 3, Flow = 4, QuadFlow = 5, PatchLayout = 6 };
enum class SdfPoles   { WalkCancel = 0 };

struct SdfChoice { const char* name; const char* tip; };
// count = entries the UI offers and settings accept; all = every entry the dev env hooks
// may pick (special projects parked past count), 0 = same as count.
// shown: which entries the dialog, the G key and saved settings offer (null = all of them); a
// hidden one stays reachable through its env hook (all). Lets a later entry show while the
// ones before it stay parked (Patch Layout past Flow and Quad flow).
struct SdfRow    { const char* label; const SdfChoice* items; int count; int def; int all = 0; bool (*shown)(int) = nullptr; };
inline bool sdf_row_shown(const SdfRow& r, int k) { return k >= 0 && k < r.count && (!r.shown || r.shown(k)); }
const SdfRow& sdf_mode_row();
const SdfRow& sdf_pattern_row();
const SdfRow& sdf_poles_row();

// Quad flow dev panel (special projects only): the knobs the CHISEL_QUAD_* / CHISEL_FLOW_*
// env hooks set, live in the merge dialog so combos can be tried by hand. The env vars give
// the starting values, read once. CHISEL_FLOW_LINES and CHISEL_QUAD_POLE_SPOTS may list
// several files, ':'-separated; the panel picks one.
struct QuadFlowDev {
    std::vector<std::string> line_files, spot_files;
    int   lines = 0;          // -1 none, 0 the model's own (drawn with U), i + 1 = line_files[i]
    int   spots = 0;          // 0 none, i + 1 = spot_files[i]
    int   soft = 0;           // lines: 0 hard, 1 soft, 2 small ones soft, 3 soft unless on a crease
    float soft_r0 = 0.35f;    // "small" = under this share of the model's size
    float crease_deg = 55.0f; // "crease" = the surface turns more than this across the line
    float spot_r = 2.5f;      // spot ring's outer edge, grid steps
    int   spot_lv = 99;       // lock the ring on the N coarsest levels only
    bool  spot_phase = false; // start each twist where the free field's rows run
    int   clean = 60;         // grid clean-up rounds, 0 = off
    int   tri_de = 2;         // a travelling tri's step may cost this much valence
    float min_turn = 0.1f;    // corners must turn at least this (sine), ~6 degrees
    float place_k = 1.0f;     // pole price strength (needs lines)
    float place_r0 = 0.35f;   // line size where the price flips from dear to cheap
    bool  pairs = false;      // pairs travel (measured no gain)
    bool  sym = false;        // symmetric solve: whole model, each pass averaged with its x-mirror
    int   subdiv = 2;         // grid splits after the first solve; 3 = wider start grid, fewer poles
    bool  split_snap = false; // each split casts its new points onto the surface (fills sockets)
    int   spring = 0;         // spring-relax rounds (one rest length) after the plain ones
    bool  mid_relax = false;  // also relax (plain + spring) after each split but the last
    float refine_sag = 0.0f;  // split squares bridging a crest/socket (middle this far off, x size); 0 = off
    int   preset = 0;         // which kQuadFlowPresets entry the knobs match, -1 = hand-set (env)
    std::vector<uint8_t> line_hard;   // per line of the last dev lines file: "# hard" header = always hard
};
QuadFlowDev& quad_flow_dev();
// Dev presets: whole knob sets with names, so the panel is a row of choices instead
// of sliders. They leave Lines and Pole spots alone (those are per-model input).
// CHISEL_QUAD_PRESET=n picks one at startup (default 4 = Crests), before the single-knob env hooks.
struct QuadFlowPreset { const char* name; const char* tip; };
int quad_flow_preset_count();
const QuadFlowPreset& quad_flow_preset_info(int which);
void quad_flow_preset(int which);

struct SdfPatternOpts {
    int  pattern  = (int)SdfPattern::CurvatureNudge;
    int  poles    = (int)SdfPoles::WalkCancel;
    bool poles_on = true;   // off: no pole walk (valence flips still run)
    int  levels_after = 0;  // the dialog's "Levels after": Flow lays its grid so its coarse form is L0
    int  quad_rings = 0;    // Patch Layout's "Rings" row: 0 fewest poles, 1 balanced, 2 even (sdf.cpp)
    bool quad_fast  = false; // Patch Layout's "Quality" row: Fast = one size-fit pass instead of two (High)
    bool quads_or_nothing = false; // a layout that fails fails the merge, instead of keeping its triangles (the Remesh key)
    bool cut_parts = true;  // Cut meshes that reach the selection carve it (off: the Remesh key)
};

// After a Flow merge with "Levels after": the coarse grid to install as L0 (xyz per
// vert, 3 indices per tri), the level count it was laid for, its mean edge. Once.
bool sdf_take_flow_base(std::vector<float>& pos, std::vector<uint32_t>& idx, int& levels, float& edge);

struct VoxelMergeResult {
    bool        success = false;
    std::string error;
    double      elapsed_ms = 0.0;
    uint32_t    in_entities = 0, in_tris = 0, out_verts = 0, out_tris = 0;
    uint32_t    R = 0;
    bool        wrapped = false;   // thin skin: the result is a shell round it, not its true surface
    std::string note;              // for the user: where the merge did less than asked (Flow stepping aside)
    // Manifold report (chunk 4): surfaced so a bad merge is visible before print.
    // flipped = edges whose two tris run the same way: one of them faces inward.
    uint32_t    boundary_edges = 0, nonmanifold_edges = 0, flipped_edges = 0, components = 0;
};

// Merge the current selection (scene.selected_ids()) into one watertight mesh,
// splicing the welded result back into the scene as the merged entity (it
// consumes the selection; unselected entities are preserved). Caller is
// responsible for the post-merge mirror refresh + scene.sync().
// `resolution` = target cells along the longest AABB axis (clamped to [16,256]).
// `mirror` = extract only the +x half and reflect it across x=0 (swapped winding)
// so the result is tessellation-symmetric about the app's mirror plane — exact
// vertex partner map, mirror-editable. Default (false) keeps the faithful,
// possibly-asymmetric union (correct for a pure print export).
//
// Synchronous convenience: drives the tick-based job below to completion in one
// call (blocks for the whole merge). Still used by any caller that wants the old
// one-shot behaviour; the interactive path uses the begin/tick split instead.
// `surface_nets` = extract with Surface Nets (smoother, more uniform, quad-dominant,
// fewer slivers) instead of the default Marching Cubes. MC stays the default because
// the naive Surface Nets vertex-per-cell can be non-manifold on thin/ambiguous cells.
// Works with mirror too: rather than MC's keep-+x-and-reflect seam (SN has no vertex
// on the plane), the SN mirror path symmetrises the field about x=0 and extracts the
// whole surface, yielding exact mirror-paired verts continuous through the plane.
// `subtract` = treat every UNSELECTED (red) committed entity as a cutter: the
// merge unions the selection, then carves those cutters out (boolean A − B),
// achieved by feeding the cutter triangles into the soup with reversed winding.
// Cutters are not consumed (only the selection is spliced out for the result).
VoxelMergeResult voxel_merge_selected(Scene& scene, ComputeState& cs,
                                      int resolution, bool mirror = false,
                                      bool surface_nets = false,
                                      bool subtract = false);

// ---- Tick-driven (multi-frame) merge --------------------------------------
// The merge is a multi-second GPU job (the winding-sign pass alone is seconds at
// R≥128). Running it in one frame freezes the window and, unsliced, trips the GPU
// watchdog. So it is structured as an enqueue (`begin`) + per-frame advance
// (`tick`) job: the dominant winding-sign pass is budgeted across frames so the
// window keeps pumping events and the progress HUD animates. This split is also
// the structural prerequisite for the WebGPU port, where the readbacks become
// async `mapAsync` promises and the merge MUST span frames regardless.
struct VoxelMergeJob;   // opaque; defined in sdf.cpp (owns the cross-frame GL state)

enum class VoxelMergeStatus { Working, Done, Failed };

// Gather the soup, build the grid, allocate SSBOs and compile the programs, then
// return a heap-owned job (never null). Setup failures don't throw — the job's
// first `tick` reports Failed with the error in the result, so all error handling
// funnels through one path. Caller owns the job; free it with voxel_merge_destroy.
VoxelMergeJob* voxel_merge_begin(Scene& scene, ComputeState& cs,
                                 int resolution, bool mirror, bool surface_nets,
                                 bool subtract = false,
                                 bool keep_detail = true,   // snap the result back onto the source meshes
                                 int close_holes = 0,       // thin skin: how wide a gap the flood bridges, 0..2
                                 SdfPatternOpts pattern = {});   // Pattern / Poles rows of the dialog

// Advance one budgeted step. Returns Working until the job completes; on the final
// step it runs the CPU tail (weld → relax → mirror seam → manifold gate → scene
// splice) and fills `out`. Returns Done (out.success true) or Failed (out.error).
// On Done/Failed the caller should run its post-merge refresh and then destroy the
// job. GL state is fully re-established each tick (the render loop clobbers it).
VoxelMergeStatus voxel_merge_tick(Scene& scene, ComputeState& cs,
                                  VoxelMergeJob& job, VoxelMergeResult& out);

// Progress in [0,1] for the HUD.
float voxel_merge_progress(const VoxelMergeJob& job);
// True while the job only waits on its own thread (the patch layout): nothing on screen
// moves for it, so the main loop may skip frames meanwhile (main.cpp, the idle skip).
bool voxel_merge_waiting(const VoxelMergeJob& job);

// The resolution steps behind the merge prompt's Detail control. The cap is lower on
// the web (32-bit heap) and on any device whose buffers can't hold one grid.
int voxel_merge_max_resolution();
int voxel_merge_step_resolution(int resolution, int dir);   // dir: +1 finer, -1 coarser

// What the prompt shows before anything runs. Measure once when it opens: it walks every
// selected triangle. The estimate is rough: rough surfaces and overlaps lose area.
void voxel_merge_measure_selection(const Scene& scene, double& area, float& extent, uint64_t& tris);
// What a merge carves with: every visible Cut mesh (MeshEntity::cut), selected or not, and with `unselected` (the
// dialog's Subtract) every other unselected mesh too. Only those whose box reaches the
// selection's. One outside it can't carve anything, but used to be splatted, indexed and
// searched for paint all the same (a far 6.5M-tri head cost seconds). Walks every vertex
// of the scene: call it once, when the prompt opens and when the merge starts.
void voxel_merge_cutters(const Scene& scene, bool unselected, std::vector<uint32_t>& out);
uint64_t voxel_merge_estimate_tris(double area, float extent, int resolution);
// The other way round: the grid that makes about `tris` triangles, any size (not one of the prompt's steps, not
// held to the cap).
int voxel_merge_resolution_for(double area, float extent, double tris);
// Open or paper-thin (ext = the longest side): a merge doesn't trust such a surface's inside and wraps it in a shell.
bool voxel_merge_would_wrap(const std::vector<float>& pos, const std::vector<uint32_t>& idx, float ext,
                            float* thin_share = nullptr, float* open_ratio = nullptr);
float voxel_merge_estimate_seconds(int resolution);          // from this session's last merge; 0 = none yet

void voxel_merge_destroy(VoxelMergeJob* job);

#ifdef CHISEL_LAYOUT_GPU_WEB
#include <functional>
// The web has no threads: the Patch Layout fiber (sdf.cpp, pumped a slice at a time between frames, the
// layout's GPU stages on the app's device) runs job instead. False = it's busy (a merge's layout).
bool web_layout_run_job(std::function<void()> job);
#endif
