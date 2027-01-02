#pragma once
#include "mesh.h"
#include "camera.h"
#include "bake.h"
#include <cstdint>
#include <functional>
#include <string>
#include <algorithm>
#include <array>
#include <memory>
#include <vector>

// Retopo mode (key 0): the user sketches fat strokes on the sculpt, Build turns each
// into a ribbon of quads lying on the surface. A closed stroke is a donut (concentric
// loops round an eye or a mouth), an open one a strip. Both are the same construction:
// spokes across the stroke, loops along it. The result is a separate low-poly mesh,
// CPU-side, that never enters the sculpt engine.
//
// Strokes are vector data in world space, not paint: they survive level switches and
// remeshes of the sculpt, and Build re-snaps them to whatever surface is there now.

struct RetopoStroke {
    std::vector<Vec3>  pts;      // centreline, on the surface (world)
    std::vector<Vec3>  nrm;      // surface normal at each point
    std::vector<float> half_w;   // half the band's width at each point (world)
    bool closed  = false;        // donut (true) or strip (false)
    // Its eye. Hidden: no band, no wireframe, and picking, Grab, Smooth and welds pass
    // it by; Build and Export still take it (it's out of sight, not out of the mesh).
    bool visible = true;
    // Its quads were grabbed, smoothed or welded: they're geometry now, not a sketch.
    // Build keeps them as they are (visible or not) and the band stops drawing.
    bool frozen  = false;
    bool selected = false;       // the bar's sliders and the right-click menu act on these
    // Its own build settings, taken from the bar's at pen-up; the sliders change them
    // only while it's selected.
    int   rings   = 1;           // quads across the band (1..8)
    float density = 1.0f;        // quads along it: 1 = about square, 0.1 to 2
    float width   = 1.0f;        // band width as drawn x this (0.1..2): rescues a stroke
                                 // whose path is right but whose brush was too fat
    uint32_t id  = 0;
    std::string name;
};

// What was made inside the mouth, in its flat view (retopo_mouth_sheet).
// What's painted inside it: a picture of its flat sheet, N x N over -R..R both ways, the top row at the
// top lip's end. The bake turns the bumps into normals; they never move the mouth itself. Kept in strips,
// shared with every history step that has the same ones: a stroke costs the strips it touched.
struct MouthPaint {
    static constexpr int N = 1024;
    template <typename T> struct Picture {
        static constexpr size_t kStrip = 32 * N;   // pixels
        std::array<std::shared_ptr<const std::vector<T>>, N / 32> strip;   // all there, or none
        explicit operator bool() const { return strip[0] != nullptr; }
        T operator[](size_t i) const { return (*strip[i / kStrip])[i % kStrip]; }
        bool operator==(const Picture& o) const { return strip == o.strip; }   // the same strips, not just alike
        // What `all` (N x N) holds, strips no different from `was`'s shared with it.
        static Picture of(const std::vector<T>& all, const Picture& was) {
            Picture p;
            for (size_t s = 0; s < p.strip.size(); s++) {
                const auto a = all.begin() + s * kStrip, b = a + kStrip;
                p.strip[s] = was && std::equal(a, b, was.strip[s]->begin()) ? was.strip[s] : std::make_shared<const std::vector<T>>(a, b);
            }
            return p;
        }
        size_t bytes() const {   // its share of them
            size_t n = 0;
            for (const auto& s : strip) if (s) n += kStrip * sizeof(T) / (size_t)std::max(1L, (long)s.use_count());
            return n;
        }
    };
    static constexpr float R = 1.5f;
    static constexpr float kBump = 0.5f;           // the height of a full 32767, in the sheet's units
    static constexpr uint32_t kFlesh = 0xFF3A3478u;   // where nobody painted: (120, 52, 58)
    Picture<int16_t>  bump;                        // none = flat
    Picture<uint32_t> color;                       // 0xAABBGGRR, none = all kFlesh
    uint64_t key = 0;                              // of what's in them (seal)
    bool empty() const { return !bump && !color; }
    void seal();
    float height(float u, float v) const;          // at a point of the sheet, in its units
    void  rgb(float u, float v, float out[3]) const;   // 0..255
};
// The same, being painted: floats, so soft strokes add up. Nothing is allocated during a stroke.
struct MouthCanvas {
    enum Tool { Raise, Lower, Smooth, Color, SmoothColor };
    struct Box { int x0 = 0, y0 = 0, x1 = 0, y1 = 0; bool empty() const { return x0 >= x1; } void add(const Box& b); };
    MouthPaint from;                               // what it was loaded from or last stored as
    std::vector<float> h, c, tmp, col;             // height, colour (3 a pixel, 0..255), Smooth's means and sums
    void load(const MouthPaint& p);
    // One dab at (u, v), and with `mirror` at (-u, v), where they meet only once. Returns the pixels it changed.
    Box dab(Tool t, float u, float v, float radius, float amount, const float rgb[3], bool mirror);
    MouthPaint store(bool bump, bool color);       // into new pictures, the other kept as it was
    void shade(const Box& b, uint8_t* rgba) const;    // lit, for the panel: N x N x 4, only the box written
};

struct MouthWork {
    MouthPaint paint;
    uint32_t at = ~0u;       // a vertex of the mouth seam it belongs to
    uint32_t middle = ~0u;   // the side point the mouth middle runs from, on the -X half, ~0u = no middle
    // Edge loops inside the lips, one after another inwards, and how far out each is: 2 = on the
    // lips, 1 = where the gums start out, 0 = at the centre of the mouth.
    std::vector<float> loops;
    int columns = 1;         // quads across each row, either side of x = 0
    float depth = 1.0f;      // how far the pocket opens up behind the lips, 0 = flat between them
    // A point dragged from where the sheet put it, by (du, dv); its twin goes the mirrored way. The
    // point: in from lip vertex v (-X half); row 1.. = that loop, 0 = on x = 0, -1.. = that many
    // columns in from the innermost loop.
    struct Move { uint32_t v; int row; float du, dv; };
    std::vector<Move> moves;
};

// The low-poly result. Faces have any number of corners: Build makes quads, Cut keeps
// to quads where it can, the eraser merges faces into bigger ones. Face f's corners are
// faces[face_off[f] .. face_off[f + 1]), wound so its normal faces out of the sculpt.
// Edges are kept unique for the wireframe overlay.
struct RetopoMesh {
    std::vector<Vec3>     v;
    std::vector<Vec3>     n;       // surface normal per vertex (overlay back-face test)
    std::vector<uint32_t> faces;
    std::vector<uint32_t> face_off{0};  // face count + 1
    std::vector<uint32_t> edges;   // 2 per edge
    std::vector<uint32_t> edge_owner;  // per edge: the RetopoStroke::id it came from (twins share it)
    std::vector<uint32_t> v_owner;     // per vertex, the same (a welded vertex keeps the survivor's)
    std::vector<uint32_t> face_owner;  // per face, the same
    // Per vertex, its mirror twin (built as its exact reflection), itself on the x = 0
    // seam, ~0u when it has none. Mirrored edits move pairs by this, never by position.
    std::vector<uint32_t> mirror;
    // Per vertex, the mask (M in mode 0): 0 free .. 1 frozen against Grab, Smooth and
    // Erase. Shorter than v means the rest are 0: vertices are only ever appended, so a
    // new one starts free without every builder having to grow this.
    std::vector<float> mask;
    float mask_at(uint32_t i) const { return i < mask.size() ? mask[i] : 0.0f; }
    // UV seams (painted in UV mode, key 9): 2 vertex ids per edge, lower id first, sorted.
    // Unwrap always cuts there. Ids ride along when vertices are renumbered (Build, prune);
    // a pair that has stopped being an edge (a Cut split it, a weld retired an end) is
    // skipped by its users: see retopo_seam_edges.
    std::vector<uint32_t> seams;
    // UV mode's selection of edges (chalk: painted, double-clicked loops, Shift+Ctrl+click
    // paths), the same layout. Unwrap ignores it; Cut (C) makes its edges seams, Weld (W)
    // makes them plain edges again. It may hold edges that are already seams (picked to
    // weld); a click off the model drops it.
    std::vector<uint32_t> marks;
    // Mouth seam: the loop between the outer lips and the inside of the mouth, the same layout.
    // Its edges are UV seams too, for as long as they're in here. Two of its vertices only weld
    // if an edge of it joins them: along the lip, never the top lip to the bottom one.
    std::vector<uint32_t> mouth;
    MouthWork mouth_work;
    // For Smooth: edge neighbours (CSR), and for a border vertex its two border
    // neighbours (pinned = a corner, or not a simple border: it never moves).
    std::vector<uint32_t> nb_off, nb;
    std::vector<uint32_t> border_nb;   // 2 per vertex; ~0u for interior vertices
    std::vector<uint8_t>  pinned;
    // Every closed outline, walked round (rim r = rim[rim_off[r] .. rim_off[r + 1]), as
    // many sides as vertices), and whether it's a hole: any outline of a piece but its
    // longest, which is the piece's outer edge. Found with the rest of the topology.
    std::vector<uint32_t> rim_off{0}, rim;
    std::vector<uint8_t>  rim_hole;
    uint32_t rim_count() const { return (uint32_t)rim_hole.size(); }
    void clear() {
        v.clear(); n.clear(); faces.clear(); face_off.assign(1, 0); edges.clear(); edge_owner.clear();
        v_owner.clear(); face_owner.clear(); mirror.clear(); mask.clear(); seams.clear(); marks.clear(); mouth.clear(); mouth_work = {};
        nb_off.clear(); nb.clear(); border_nb.clear(); pinned.clear();
        rim_off.assign(1, 0); rim.clear(); rim_hole.clear();
    }
    void add_face(const uint32_t* p, int k, uint32_t owner) {
        faces.insert(faces.end(), p, p + k);
        face_off.push_back((uint32_t)faces.size());
        face_owner.push_back(owner);
    }
    uint32_t face_count() const { return (uint32_t)face_owner.size(); }
    uint32_t face_size(size_t f) const { return face_off[f + 1] - face_off[f]; }
    const uint32_t* face(size_t f) const { return faces.data() + face_off[f]; }
};

// UV mode's (key 9) layout of `result`, made by uv_unwrap (uv_unwrap.h). UVs belong to
// face corners, not vertices: a vertex on a seam sits in two islands at once and has a
// different UV in each. So it runs parallel to RetopoMesh::faces, the way an OBJ's
// "f v/vt" does.
// What the packer gives a mesh's islands beyond their plain size. Set in the UV panel. It belongs to the low, so a
// new layout for the same low takes it over (clear() leaves it alone).
struct UvSquare {
    float density  = 1.0f;   // pixels per unit against the other meshes in the square: 2 = twice as many across
    int   floor_px = 0;      // no island shorter than this along its longer side, in pixels at the bake size; 0 = off
    bool  stale    = false;  // changed since the last pack, so Atlas packs even when nothing overlaps
    bool is_default() const { return density == 1.0f && floor_px == 0 && !stale; }
};
constexpr float kUvDensities[5] = {0.25f, 0.5f, 1.0f, 2.0f, 4.0f};
constexpr int   kUvFloorMax = 128;

struct UvLayout {
    std::vector<float>    uv;          // 2 per face corner, parallel to RetopoMesh::faces; 0..1, v up (OBJ); faces run counter-clockwise, as in 3D
    std::vector<uint32_t> face_chart;  // per face, the island it landed in (~0u = none: degenerate)
    uint32_t charts = 0;
    float    used = 0.0f;              // how much of the square the islands cover, 0..1
    // The topology it was made for (uv_topology_key). Moving vertices keeps a layout
    // usable (just stretched); adding, cutting or erasing faces doesn't.
    uint64_t key = 0;
    // The seams it was cut along (uv_seam_key): different now = painted since, worth an
    // Unwrap again (the layout itself still works).
    uint64_t seam_key = 0;
    // Island names (the UV panel's layer list, double-click renames): one per island,
    // empty = not named, shown as "Island N".
    std::vector<std::string> names;
    // Per island, from the unwrap (not saved): 1 = it came out folded over itself (or is
    // closed, with no border at all); a seam across it would open it.
    std::vector<uint8_t> needs_cut;
    // Per island: 1 = pinned. Re-pack leaves it exactly where it is, and so does Unwrap while its
    // own faces and seams are the same. Shorter than `charts` (empty, mostly) = the rest aren't.
    std::vector<uint8_t> pins;
    // Islands moved, turned or scaled by hand since the last pack (not saved): a Padding
    // change then shrinks them in place rather than re-packing the arrangement away.
    bool hand_placed = false;
    UvSquare square;
    // The inside of the mouth (retopo_mouth_pocket): that many quads after the mesh's own faces, together
    // the last island. mouth_sheet: where each of their corners is on the mouth's flat sheet, 2 per corner.
    // The island is that sheet, moved, turned and scaled (uv_mouth_sync), so changing the inside keeps its place.
    uint32_t mouth_faces = 0;
    std::vector<float> mouth_sheet;
    bool empty() const { return uv.empty(); }
    bool pinned(uint32_t c) const { return c < pins.size() && pins[c]; }
    uint32_t pin_count() const { uint32_t n = 0; for (uint32_t c = 0; c < charts; c++) n += pinned(c); return n; }
    void clear() { pins.clear(); mouth_faces = 0; mouth_sheet.clear(); uv.clear(); face_chart.clear(); names.clear(); needs_cut.clear(); charts = 0; used = 0.0f; key = 0; seam_key = 0; hand_placed = false; }
    // Sized for rm (a cheap guard for a file or a bug; the key is the real test).
    bool fits(const RetopoMesh& rm) const {
        return uv.size() == (rm.faces.size() + mouth_faces * (size_t)4) * 2 && face_chart.size() == rm.face_count() + mouth_faces;
    }
};

// One step of retopo history: everything an edit can change. Retopo is small (a few
// thousand vertices), so a whole copy per step costs ~100 KB and can't drift the way a
// diff can. Eyes and selection aren't history: undo leaves them as they are. The picked
// loop is: after an extrude or a line gone wrong, undo hands it back to try again.
struct SculptHold;   // twins.h

struct RetopoSnapshot {
    std::vector<RetopoStroke> strokes;
    RetopoMesh result;
    bool built = false;
    uint32_t next_id = 1;
    std::vector<uint32_t> loop_edges;   // the pick, by `result`'s vertices (RetopoState::loop_edges)
    // History steps carry it too: islands moved, turned, scaled or re-packed by hand are
    // edits, and an undo of a mesh edit brings back the layout that went with that mesh.
    UvLayout uv;
    // History only: this step replaced the sculpt too (Symmetrize on twins), and this is the one it
    // took. Not in bytes(): push_capped keeps two at most instead.
    std::shared_ptr<SculptHold> sculpt;
    size_t bytes() const;
};

struct RetopoState {
    std::vector<RetopoStroke> strokes;
    RetopoStroke live;                // the stroke under the pen
    bool drawing = false;
    // Draw started on an edited island (its id): the live stroke is a bridge, not a band.
    uint32_t bridge_from = 0;
    // The live stroke shows as squares this frame, so the overlay leaves its line out.
    bool live_squares = false;
    // Draw started on a picked outline loop: the live stroke extrudes it (a bare line).
    bool extruding = false;
    // Draw started on a hole's rim vertex (its id, ~0u = not): if the line runs through
    // the hole to another vertex of that rim, it's a spine (retopo_spine), not a bridge.
    uint32_t spine_from = ~0u;
    // Cut: a bare line on the surface (no band), under the pen while `cutting`.
    std::vector<Vec3> cut_pts, cut_nrm;
    bool cutting = false;
    // Cut's vertex snap: the built vertex under the pointer (lit while hovering), and the
    // ones the line started and ended on (~0u = it started / ended on no vertex).
    uint32_t snap_v = ~0u, cut_from_v = ~0u, cut_to_v = ~0u;
    // UV mode: the vertex nearest the pointer (a marker in the overlay only while a Shift+Ctrl
    // path is ready, as the brush has its own ring), and whether the brush erases.
    uint32_t seam_v = ~0u;
    bool seam_erase = false;
    // The vertex the last seam stroke ended on: a Shift+Ctrl+click marks the shortest way
    // from it (drawn while Shift+Ctrl is held, seam_path_ready). ~0u = none yet.
    uint32_t seam_anchor = ~0u;
    bool seam_path_ready = false;
    bool seam_painting = false;   // a seam stroke is under the pen (the bake preview shows seams then)
    // UV mode: the island the pointer is on in the panel (list or preview) and the one
    // picked there; ~0u = none. The overlay lights them on the model.
    uint32_t uv_hover = ~0u, uv_sel = ~0u;
    // Draw's snap (retopo_draw_snap): the vertex a line would start or end on (orange
    // dot), else the edge (bold blue, draw_t = how far along it from draw_ea).
    uint32_t draw_v = ~0u, draw_ea = ~0u, draw_eb = ~0u;
    float draw_t = 0.0f;
    // The vertex the live line started on (its press was on an orange dot), ~0u = none.
    uint32_t line_from_v = ~0u;
    // Wand drag: the lasso so far, screen x, y pairs (empty = none).
    std::vector<float> lasso;
    // ...or the edge it started on (its press was on a bold blue edge).
    uint32_t line_from_ea = ~0u, line_from_eb = ~0u;
    // Ctrl + Erase: the face that would go, outlined red while Ctrl is held (~0u = none).
    uint32_t face_hover = ~0u;
    // Edge loops picked by double-click (Draw): 2 vertex ids per edge, mirror twins
    // included. They index `result`, so whatever renumbers it (Build, prune, any
    // checkpointed change) drops them, and undo / redo bring back that step's; an edge that stops existing (a weld, Erase) just
    // stops drawing.
    std::vector<uint32_t> loop_edges;
    // The edge a Shift+Ctrl+click path starts from: the last one clicked to pick. Only
    // trusted while it's still in loop_edges (whatever renumbers clears those). Grab goes
    // vertex to vertex: then both are that vertex, which may not have an edge picked yet
    // (path_rev: good until the mesh changes).
    uint32_t path_a = ~0u, path_b = ~0u;
    uint64_t path_rev = ~0ull;
    bool path_ready = false;   // Grab with Shift+Ctrl held: the overlay marks the start (and snap_v)
    float last_sx = 0, last_sy = 0;   // screen position of the last captured point
    uint32_t next_id = 1;
    // Bumped by every change (each undo step taken, undo, redo, a load): main compares it
    // with its value at the last save to know there's unsaved retopo work.
    uint64_t rev = 0;

    RetopoMesh result;
    bool built = false;
    // UV mode's layout of `result` (empty = never unwrapped). Not history; see UvLayout.
    UvLayout uv;
    // UV mode's bake of the sculpt onto that layout (bake.h). Not history either.
    BakeState bake;
    // Wand: a hole clicked, its fills worked out whole at the click (see retopo_wand_open).
    // While open, `result` shows wand_base or one option swapped in; nothing is history
    // until one is kept.
    struct WandOption {
        char label[32];
        char counts[48];
        RetopoSnapshot after;
    };
    std::vector<WandOption> wand_opts;
    RetopoSnapshot wand_base;
    bool wand_open = false;
    int  wand_shown = -1;           // the option swapped in, -1 = the hole as it was
    bool wand_keep_shown = false;   // opened by a spine: closing it keeps what's shown
    bool show_result = true;
    bool show_strokes = true;
    bool mouth_tint = true;         // the mouth in violet; off = it looks like the rest, but for while it's worked on
    // Where the last press of any retopo tool landed on the sculpt: F frames the piece
    // nearest it (the island being worked on, not its mirror twin).
    Vec3 work_pos;
    bool work_valid = false;

    // Copy / paste (Wand right-click). The clipboard: one piece's faces as they were,
    // and the sculpt's pose under it (retopo_measure, looking down the piece's own axis,
    // so the view it was copied from doesn't matter). Session only: not history, not saved.
    struct Clip {
        std::vector<Vec3> v, n;
        std::vector<uint32_t> faces, face_off{0};
        Vec3 c, a;                    // the sculpt under it: centre and axis
        float size = 0.0f;            // and its spread round that axis
        std::string name;
        bool closed = false;
    } clip;
    bool has_clip() const { return !clip.v.empty(); }
    // The edges the right-click menu's mouth seam row works on: the pick, else the mouth seam
    // under the pointer; and whether they're one already (the row then takes it off).
    std::vector<uint32_t> menu_edges;
    bool menu_mouth = false;
    // The mouth, each named by a vertex of its seam, ~0u = none: the one open in the flat view,
    // the one under the Wand; and the seam vertex pointed at in that view (lit on the model).
    uint32_t mouth_open = ~0u, mouth_hover = ~0u, mouth_lit = ~0u;
    uint32_t mouth_point = ~0u;       // the other way: the one the Wand is over on the model
    // The side point of the open mouth, picked there or on the model, on the -X half, ~0u = none.
    uint32_t mouth_side = ~0u;
    bool mouth_auto_side = false;     // nothing picked: take the farthest point out (off, t4paN 2026-12-26)
    uint32_t clip_face = ~0u;         // the face a wand right-click landed on (Copy takes its piece)
    // The paste target: a wand lasso let go on bare sculpt while something's copied,
    // measured at release. Its outline draws only while the view is where it was drawn
    // (paste_eye); the target holds until it's pasted on or another lasso replaces it.
    std::vector<float> paste_lasso;
    Vec3 paste_eye;
    Vec3 paste_c, paste_a;
    float paste_size = 0.0f;
    bool paste_ready = false;
    // A paste just made: the panel's sliders re-make it from paste_base (one undo step
    // whatever they do) until the panel closes.
    bool paste_open = false;
    RetopoSnapshot paste_base;
    uint32_t paste_id = 0;            // the pasted island's stroke id
    float paste_scale = 1.0f;         // x the size the fit worked out
    float paste_twist = 0.0f;         // degrees round the target's axis
    float paste_offset = 0.0f;        // along the axis, x the target's size
    bool paste_mirror = false;        // mirror was on at the paste: a twin comes along
    // Lasso grid: a wand lasso let go on bare sculpt fills its outline with a new island
    // of quads. While open the wheel re-makes it from grid_base with more or fewer
    // sides round the outline (one undo step whatever it does); the next press, edit or
    // mode change keeps it.
    bool grid_open = false;
    RetopoSnapshot grid_base;
    uint64_t grid_seen = 0;                 // the state as the grid left it (retopo_grid_live)
    uint32_t grid_id = 0;
    std::vector<Vec3> grid_pts, grid_nrm;   // the outline on the sculpt, as lassoed
    int grid_sides = 0;                     // vertices round the outline (even)
    bool grid_mirror = false;
    float grid_wheel = 0.0f;                // notches waiting: main.cpp adds, retopo_frame takes
    // Contours (C) ride the same open / wheel / one-undo-step: grid_pts is then the line
    // drawn along the limb, grid_tris the sculpt triangle under each of its points,
    // grid_edge the world size of a quad at its first count round.
    // Contours own both counts: grid_sides round (the lines along the limb, Ctrl+wheel)
    // and grid_rings along (the loops across it, the wheel); 0 = worked out at the start.
    bool grid_contour = false;
    std::vector<uint32_t> grid_tris;
    float grid_edge = 0.0f;
    int grid_rings = 0;
    float grid_wheel_ctrl = 0.0f;           // Ctrl+wheel notches waiting, as grid_wheel
    // Closed tip: the tube runs on past the line's end until the finger does, and a row of quads caps it.
    bool contour_tip = false;               // what the next line gets (retopo_frame sets it, from input.retopo_contour_tip)
    bool grid_tip = false;                  // this tube's: open after all when there was no tip to find
    int grid_tip_from = -1;                 // which ring its middle line was found from, -1 = not yet (contour_apply)
    int grid_tip_set = -1;                  // the panel's click waiting: 0 open, 1 closed
    const char* grid_tip_why = nullptr;     // why it stayed open, for the toast
    // Q / E while the panel is up turn the tube about the limb: a part of a full turn, 0 to 1, each new tube from 0.
    float grid_turn = 0.0f;
    // Joints scribbled into the line, as points of grid_pts, and how many of them the tube has (one on the very tip
    // or back in the palm gets none).
    std::vector<int> grid_joints;
    int grid_joints_laid = 0;
    bool grid_knee = false;   // the one joint is a kneecap, not a fan
    // Contour drag: the line so far, screen x, y pairs (empty = none), and the joints seen in it: x, y, radius each.
    std::vector<float> contour, contour_dots;
    // Points (V): the clicks so far toward the next quad, each a built vertex (v) or a
    // new spot on the sculpt (v = ~0u: p, n). The fourth makes the quad. Not history:
    // any change to the retopo that isn't a point's own (an undo, an edit, a Build:
    // points_rev no longer matches rev) drops them, since a renumber could leave v
    // pointing anywhere.
    struct PointPick { uint32_t v = ~0u; Vec3 p, n; };
    std::vector<PointPick> points;
    uint64_t points_rev = 0;
    uint32_t point_v = ~0u;           // the built vertex a click would take (lit)

    // Pen-up of a line (spine, notch, edge to vertex, extrude, bridge): drop it and
    // everything its press recorded, whichever rule took it.
    void end_line() {
        live = RetopoStroke{};
        drawing = extruding = false;
        bridge_from = 0;
        spine_from = line_from_v = line_from_ea = line_from_eb = ~0u;
    }
    // Pen-up: keep the stroke if it has enough to build on, decide donut vs strip.
    // Returns false (and drops it) for a tap.
    bool finish_live(int rings, float density);
    // History (Ctrl+Z / Ctrl+Shift+Z in mode 0, never the sculpt's), one stack for every
    // island: welds, bridges and cuts share vertices between islands, so undoing one
    // alone could tear its neighbour. checkpoint() before any change; `tag` != 0 folds
    // repeats of the same change into one step (a slider drag) until the tag is reset.
    std::vector<RetopoSnapshot> undo_stack, redo_stack;
    // An undo or redo that crossed a step with a sculpt in it: the app puts it back
    // (app_twins_frame) and leaves the one it took out in the step on the other stack.
    std::shared_ptr<SculptHold> sculpt_due;
    bool sculpt_due_undo = false;
    int last_tag = 0;
    void checkpoint(int tag = 0);
    // Grab and Smooth: the press takes the step, the release keeps it only if the
    // quads moved (a press on empty space isn't an undo step).
    RetopoSnapshot pending;
    bool has_pending = false;
    void begin_edit();
    void end_edit();
    bool undo();
    bool redo();
    // Drop the quads of strokes that no longer exist (trash, undo), right away rather
    // than at the next Build. Welded neighbours keep the vertices they share.
    void prune();
    RetopoStroke* find(uint32_t id) {
        for (RetopoStroke& s : strokes) if (s.id == id) return &s;
        return nullptr;
    }
    // Owner id -> hidden by its eye, for the per-vertex checks (a table, not a search
    // per vertex). The dock refreshes it every frame; an id past its end is visible.
    std::vector<uint8_t> hidden_ids;
    bool hidden(uint32_t owner) const { return owner < hidden_ids.size() && hidden_ids[owner]; }
    void refresh_hidden() {
        hidden_ids.assign(next_id, 0);
        for (const RetopoStroke& s : strokes) if (s.id < next_id) hidden_ids[s.id] = !s.visible;
    }
    void clear_all();
    // A mesh's low-poly is one piece. Only a strip just drawn is apart from it, while its
    // sliders are up: `selected` marks it. select_only(0) lets go of it, and the next
    // retopo_settle makes it part of the rest.
    void select_only(uint32_t id) { for (RetopoStroke& s : strokes) s.selected = s.id == id; }
    // The selected strip and its quads go, as one undo step.
    void delete_selected();
    RetopoStroke* first_selected() {
        for (RetopoStroke& s : strokes) if (s.selected) return &s;
        return nullptr;
    }
};

// The island under screen point (x, y): a built quad (nearest the eye), else an unbuilt
// stroke's band, mirror twins included. Returns its stroke id, 0 for none.
uint32_t retopo_pick(const RetopoState& st, const Camera& cam, int win_w, int win_h,
                     float x, float y, bool mirror);

// Rebuild state.result from every visible stroke against the sculpt `m` (positions
// must be current on the CPU: call Scene::materialize_active_cpu first). With
// `mirror`, a stroke lying wholly on one side of x=0 gets a twin: its exact reflection,
// paired vertex by vertex. Donuts build first, then strips in drawing order; a strip end
// on (or just short of) an island already built joins its outer edge.
// User-paced and CPU-only; returns the build time in ms.
double retopo_build(RetopoState& st, const Mesh& m, bool mirror);

// Everything built on the mesh becomes one piece (the oldest row's), edited geometry from here
// on. Left out: the strip whose sliders are up, hidden rows of an older file, and sketches
// with no quads yet. Call it between edits only: it renames owners. Returns how many rows went.
int retopo_settle(RetopoState& st);
// The built vertex a line let go at (x, y) lands on: a corner of the face there, else the
// lit vertex or edge (st.draw_*, as retopo_draw_snap left it). ~0u = open sculpt.
uint32_t retopo_land_vertex(const RetopoState& st, const Camera& cam, int win_w, int win_h, float x, float y);
// Whether faces join a to b, however far round.
bool retopo_connected(const RetopoState& st, uint32_t a, uint32_t b);
// Every face joined to face f goes, and with mirror its twin's. One undo step. Returns how many.
int retopo_delete_piece(RetopoState& st, uint32_t f, bool mirror);

// Editing the built quads. retopo_edit_begin at pen-down for Smooth and Grab alike:
// it re-reads the sculpt for snapping (must be current on the CPU).
// Both freeze every stroke whose quads they move (and every island joined to it: a
// joined group is one piece of geometry), and both weld: an outer-edge vertex
// that comes within ~0.4 of an edge of another outer-edge vertex (another island, or a
// part of its own island that isn't its immediate neighbourhood) snaps onto it and the
// two become one. Inner vertices never weld.
// Smooth (Shift / double Shift in mode 0): dab every frame
// with the cursor: vertices under the ring slide toward their neighbours' average
// along the surface (interior) or along the border (edges — so a strip keeps its
// width and a donut its hole), then snap back onto the sculpt. Corners stay put. With
// mirror, each moved vertex's twin is set to its reflection (welds mirror too).
// Returns how many vertices moved. A rebuild throws the smoothing away.
void retopo_edit_begin(RetopoState& st, const Mesh& m);
int  retopo_smooth_dab(RetopoState& st, const Camera& cam, int win_w, int win_h,
                       float cx, float cy, float radius_px, float strength, bool mirror);

// Grab (G in mode 0): at the press, take every vertex under the ring with a soft
// falloff (mirror: their twins follow as reflections); while dragging, move each by the
// pointer's screen offset since the press, carried into the world at that vertex's
// depth, then snap onto the sculpt. A press on picked edges (a loop, a run, one edge) takes
// those instead, all by the same distance, and nothing beside them. One edge goes as a piece:
// the surface under the pointer says how far, for both its ends. Returns how many vertices it holds.
int  retopo_grab_begin(RetopoState& st, const Camera& cam, int win_w, int win_h,
                       float cx, float cy, float radius_px, bool mirror);
void retopo_grab_drag(RetopoState& st, const Camera& cam, int win_w, int win_h,
                      float dx_px, float dy_px,
                      const std::function<bool(float, float, Vec3&, Vec3&)>& surface_at = nullptr);

// Mask (M in mode 0), the sculpt Mask brush on the built vertices: each dab adds
// strength x falloff (the sculpt brush's curve, its hardness) within radius_px, or takes
// it away (unmask = Ctrl), clamped to 0..1. Smooth (Shift) blends each vertex's mask
// toward its neighbours' average instead: a soft edge. Mirror: twins take the same
// value. Masked vertices hold still under Grab and Smooth (by 1 - mask) and Erase
// leaves anything touching them. Painting freezes the island, like any edit, so the
// next Build keeps it. Returns how many vertices changed.
int retopo_mask_dab(RetopoState& st, const Camera& cam, int win_w, int win_h, float cx, float cy,
                    float radius_px, float strength, float hardness, bool unmask, bool mirror);
int retopo_mask_smooth_dab(RetopoState& st, const Camera& cam, int win_w, int win_h, float cx, float cy,
                           float radius_px, float strength, float hardness, bool mirror);
// Ctrl+I / Ctrl+A in mode 0: every built vertex's mask flipped / zeroed. One undo step.
void retopo_mask_invert(RetopoState& st);
void retopo_mask_clear(RetopoState& st);

// Cut (C in mode 0): the knife, along st.cut_pts (on the sculpt, as drawn). Every built
// edge the line crosses, on the side facing the eye, gets a new vertex, pulled most of
// the way to the edge's middle (the line is drawn by hand, the loop it makes is wanted
// straight), and every face around a cut edge splits into quads: across = two, a corner
// clipped = three round a new turning vertex, crossed 4 times = four round a middle. A
// line that stops inside the island runs on through edge middles to its border (or round
// to meet itself): a dead end inside quads always costs a triangle, a support edge run
// through doesn't. No vertex is left hanging on an edge. With mirror, each cut edge's twin is cut too,
// as its exact reflection. A line that starts (st.cut_from_v) or ends (st.cut_to_v) on a
// vertex cuts from that vertex itself: the face it leaves splits along a chord from the
// corner, triangles and all, and the supports leave that face alone. Start and end on
// two corners of one face and that face splits along the chord between them.
// Freezes what it cuts. Returns how many faces it split.
int retopo_cut(RetopoState& st, const Mesh& m, const Camera& cam, int win_w, int win_h,
               bool mirror);

// The built vertex within kRetopoDrawSnapPx of screen point (x, y), facing the eye and
// not hidden, nearest first; ~0u for none. `px` > 0 sets another reach. `keep` (the
// vertex lit last frame) holds on until another is a few pixels nearer, or it's a few
// past the reach: a pen's hover jitter between two vertices flipped it every frame.
uint32_t retopo_snap_vertex(const RetopoState& st, const Camera& cam, int win_w, int win_h,
                            float x, float y, float px = 0.0f, uint32_t keep = ~0u);

// The one screen snap reach, every retopo tool (Draw's dots, Cut's vertex ends, edge
// and loop picks). It was 8 px; hitting a vertex by hand at that took several tries.
constexpr float kRetopoDrawSnapPx = 14.0f;

// What a Draw line starting or ending at (x, y) lands on, into st.draw_v (a vertex,
// preferred) or st.draw_ea/eb/t (an edge). `any` = everything in reach (the end of a
// line already drawing); else only what a press there would draw a line from: an edited
// island's vertices and edges, any hole's rim vertices. retopo_draw_snap_point: where
// that is on the surface; false = nothing lit.
void retopo_draw_snap(RetopoState& st, const Camera& cam, int win_w, int win_h,
                      float x, float y, bool any);
bool retopo_draw_snap_point(const RetopoState& st, Vec3& p, Vec3& n);

// Click (Draw): the edge under (x, y), and with mirror its twin, is the pick; add (Ctrl) puts
// it in or takes it out. Nothing there clears the pick, unless add. False = no edge there.
bool retopo_select_edge(RetopoState& st, const Camera& cam, int win_w, int win_h,
                        float x, float y, bool add, bool mirror);
// The pick is one edge (and its mirror twin): a line off it is a bridge, not an extrude.
bool retopo_one_edge_picked(const RetopoState& st);

// Double-click in Draw: the edge loop through the built edge nearest screen point
// (x, y) into st.loop_edges. An inner edge runs straight on through every vertex with
// four quads round it and stops at anything else (a pole, a triangle, the outline); an
// outline edge follows the outline all the way round (a hole's rim, a strip's edge).
// `add` (Ctrl) keeps the loops already picked, or takes this one out if it's one of
// them. With mirror, the twin loop comes along. Returns its edges, 0 = no edge there.
int retopo_select_loop(RetopoState& st, const Camera& cam, int win_w, int win_h,
                       float x, float y, bool add, bool mirror);

// Shift+Ctrl+click in Draw: the shortest run of edges from the last edge picked to the
// edge under (x, y) joins st.loop_edges, and that edge is the next run's start. Both on
// one outline: the run stays on it, the short way round, so Extrude can take it. With
// nothing picked yet it picks just that edge. Returns the edges added (0 = none), -1 =
// nothing joins the two (separate islands). `to_vertex` (Grab): a vertex in snap reach is
// taken before an edge. The first is only where the run starts, the next ones carry it on.
int retopo_select_path(RetopoState& st, const Camera& cam, int win_w, int win_h,
                       float x, float y, bool mirror, bool to_vertex = false);
// The vertex the next run starts from, ~0u = none (or it starts from an edge).
uint32_t retopo_path_vertex(const RetopoState& st);

// Erase (E in mode 0): a round brush. Each dab takes the inner edge whose middle is
// nearest the ring's centre (inside the ring; the island's outline stays): its two
// faces become one, of any size. An end left as a point on a straight line dissolves,
// so a whole support line erased gives its quads back. With mirror, the twin edge goes
// too. Freezes what it touches. Returns edges removed.
int retopo_erase_dab(RetopoState& st, const Camera& cam, int win_w, int win_h,
                     float cx, float cy, float radius_px, bool mirror);

// Ctrl + Erase: whole faces. The face under the ring's centre (nearest the eye), else
// the one whose middle is nearest it inside the ring; ~0u for none. The dab deletes it
// (and, with mirror, its twin), outline faces too; vertices only it used go with it.
uint32_t retopo_face_at(const RetopoState& st, const Camera& cam, int win_w, int win_h,
                        float cx, float cy, float radius_px);

// Del with edges picked: each picked edge goes and the faces either side become one;
// then the picked edges' vertices left with only two edges go too, joining those two
// (a dissolved row: the edges across it run straight through). Mirror takes the twins.
// Outline edges are refused. One undo step; freezes what it touches. Returns nullptr
// when done (`dissolved` = edges taken), else why not.
const char* retopo_dissolve(RetopoState& st, bool mirror, int& dissolved);

// The alarm for faces laid over faces (2026-10-25: a double-layered patch, cause unknown):
// two faces running the same side the same way, or a side under three or more faces.
// Prints [retopo-audit] with the first few faces' corners when it finds any; silent when
// clean. main runs it once per change (st.rev). Returns how many sides were bad.
int retopo_audit(const RetopoState& st);
int retopo_erase_face_dab(RetopoState& st, const Camera& cam, int win_w, int win_h,
                          float cx, float cy, float radius_px, bool mirror);

// Bridge: a Draw stroke that started on an edited island (st.bridge_from, the line in
// st.live). One strip, one quad wide, from the edge the line first crosses out of that
// island to the edge it last crosses into `to_id` (another edited island, or the same
// one), its ends the two edges' own vertices, its width eased from one edge's length to
// the other's, its steps the size of the quads it joins. to_id 0 = a loose strip grown
// out of the edge to the line's end. The islands and the bridge become one island (the
// oldest keeps its name). Mirror: a twin bridge, or, from an island to its own twin, a
// bridge that is its own twin. A line that only reaches the middle goes on to the twin edge
// too, and to_id then says whose that is. Returns nullptr when built, else why not (nothing done).
// Pen-up on a stroke that started on an edited island: true when most of the line ran
// along an island's outer edge (within a band's width, near parallel) rather than out
// of it. The live line is then slid off the island, its band's near edge onto the
// island's, to be kept as a plain strip that Build zips on (join_side). False = a bridge.
bool retopo_alongside(RetopoState& st, bool mirror);

// The strip the live line would grow out of the edge it crosses first, for the preview: its
// centreline from that edge's middle to the line's end (the middle of the lit edge, if one
// is), the width at both ends and a quad's length, by retopo_bridge's own rules. False until
// it has crossed one.
struct RetopoLinePlan { std::vector<Vec3> pts, nrm; float w0 = 0.0f, w1 = 0.0f, step = 0.0f; };
bool retopo_line_plan(const RetopoState& st, const Camera& cam, int win_w, int win_h, RetopoLinePlan& plan);

const char* retopo_bridge(RetopoState& st, const Mesh& m, const Camera& cam, int win_w, int win_h,
                          uint32_t& to_id, bool mirror);

// Fill (H in mode 0, the dock's Fill): quads over holes. With edge loops picked
// (double-click), every picked loop that is a whole outline, hole or outer edge; else
// every hole. A rim of N = 2(m + n) sides becomes an m x n grid: four corners where the
// rim turns most (sides as near square as they allow), the inside spread from the four
// sides and snapped onto the sculpt `m` (current on the CPU). An odd rim can't be all
// quads: left alone, counted in `odd`. Mirror: a hole's twin gets the reflected fill, a
// hole across x = 0 a symmetric one. The islands round a hole become one island and
// freeze. One undo step. Returns the faces made; `rims` = how many rims they filled.
int retopo_fill(RetopoState& st, const Mesh& m, bool mirror, int& rims, int& odd);
// A piece's longest rim is its outer edge, unless it's a mouth: a tube capped at one end
// (a cylinder wrapped, its top filled) has only the open end left. That rim is a hole when
// the sculpt across its middle faces out through it, against the way its faces run. Scans
// the sculpt's triangles, so it runs at user-paced moments (Fill, Wand, an edit settling).
void retopo_mark_mouths(RetopoState& st, const Mesh& m);

// Extrude: a Draw stroke that started on a picked loop (st.extruding, the line in
// st.live). The picked loop nearest the line's start, an outline (open or closed), grows
// new loops outward across the surface, away from the faces it borders, as far as the line
// went out: one loop for a short line, more for a long one so the quads stay about square,
// every loop with the same count of vertices. The outermost new loop becomes the pick, so
// the next stroke carries on from it. Mirror: a loop across x = 0 grows symmetric, a loop
// with a twin grows a twin. Freezes its island. Returns nullptr when done, else why not.
// The press at screen point (x, y) lands on a picked loop (within half an edge's screen
// length of one of its edges, a few pixels at least, facing the eye): Draw extrudes it
// rather than drawing.
bool retopo_on_loop(const RetopoState& st, const Camera& cam, int win_w, int win_h, float x, float y);
// The owner of the picked edge nearest (x, y) on screen, and the point on it: a line from a picked loop to
// another island is a bridge out of there. 0 = nothing picked.
uint32_t retopo_loop_point(const RetopoState& st, const Camera& cam, int win_w, int win_h, float x, float y,
                           Vec3& p, Vec3& n);
const char* retopo_extrude(RetopoState& st, const Mesh& m, const Camera& cam, int win_w, int win_h,
                           bool mirror);

// The Wand's Flow fill (retopo_flow.cpp): the sculpt inside a hole's loop laid as quads that follow the loop and the
// shape, poles where they're needed, the loop itself held point for point. `rim`: the loop, the hole on its left seen
// from outside. An odd count gets one triangle, touching the loop. False = no clean fill there. out.v starts with the loop's own points, as given; the
// rest are on the coarsened sculpt, not snapped yet. All wound like the sculpt's triangles.
// retopo.cpp only calls it through retopo_flow_fn, which the app sets: null (the windowless tests) = no Flow option.
// across: the sculpt inside is a deep pocket (an eye socket), so the fill closes the opening and stays off the sculpt.
struct RetopoFlow { std::vector<Vec3> v; std::vector<uint32_t> quads, tris; bool across = false; };
constexpr float kRetopoFlowDeep = 2.5f;     // a pocket: this many times the opening's own area
constexpr float kRetopoFlowDetail = 0.6f;   // the surface it's laid on: its edges, in mean loop sides
bool retopo_flow_lay(const Mesh& m, const std::vector<Vec3>& rim, RetopoFlow& out);
extern bool (*retopo_flow_fn)(const Mesh& m, const std::vector<Vec3>& rim, RetopoFlow& out);

// Wand (Q in mode 0): the hole under screen point (x, y) (the nearest one whose rim,
// as seen, contains the point), and every way it can be filled, each applied to a copy
// and kept whole in st.wand_opts, so hovering one is a swap, not a rebuild. Flow
// comes first (off x = 0 only, when it can lay the hole). Even rims get Fill's grid; with mirror, a hole across x = 0 also gets ladders, which add no
// vertices, only edges between the rim's own:
//   Columns: the rim's two seam points joined, then pairs outward along both halves
//            (top i with bottom i) until they meet at the sides: a triangle there when
//            a half's count is even, one in the middle when the rim's is odd.
//   Shifted: the same with one half started a step on, which moves the triangles from
//            the sides to the middle or away entirely.
//   Rows:    each rim vertex to its twin, straight across the seam.
// `m` must be current on the CPU (the grid snaps onto it). Returns nullptr when the menu
// has options, else why not (nothing changes).
const char* retopo_wand_open(RetopoState& st, const Mesh& m, const Camera& cam, int win_w, int win_h,
                             float x, float y, bool mirror);
// Show option k (-1 = the hole as it was) while the menu is open.
void retopo_wand_show(RetopoState& st, int k);
// Close the menu: keep option k as one undo step, or k = -1 to leave the hole open.
void retopo_wand_close(RetopoState& st, int keep);

// Spine: a Draw line from a hole's rim vertex (st.spine_from) across the hole to another
// vertex of the same rim. The line becomes a run of edges (its vertices on the line, as
// many as the shorter side of the rim has edges, less two), and each of its vertices gets
// a rung out to the rim on both sides, so the quads grow from the line toward the ring.
// The faces at its two ends each take two rim edges, so they're quads too; a side with
// more edges than the other folds the extra into a triangle against the rim. Mirror: a
// spine from seam vertex to seam vertex of a hole across x = 0 lies on the seam and is
// its own twin; a hole with a twin elsewhere gets the reflection. One undo step.
// retopo_hole_vertex: the hole rim vertex within a few pixels of (x, y), ~0u for none.
// retopo_spine_gesture: whether the live line (released at ex, ey) ran through that
// hole and ended on its rim; false = it's an ordinary stroke (nothing judged yet).
// retopo_wand_open_spine: the wand's menu over that hole with the spine's fills first
// ("Your line", and the same with triangles at its ends), the first already shown and
// kept unless another is picked (closing the menu keeps it, Esc takes it back). `m` as
// for retopo_wand_open. nullptr when open, else why not (nothing changed).
uint32_t retopo_hole_vertex(const RetopoState& st, const Camera& cam, int win_w, int win_h, float x, float y);
bool retopo_spine_gesture(const RetopoState& st, const Camera& cam, int win_w, int win_h, float ex, float ey);
const char* retopo_wand_open_spine(RetopoState& st, const Mesh& m, const Camera& cam, int win_w, int win_h,
                                   float ex, float ey, bool mirror);

// Notch: a Draw line from one outline vertex (st.line_from_v, the press's orange dot) to
// another of the same outline (st.draw_v at pen-up), across open space. The notch is the
// short way round the outline between them, plus its legs: the outline carried on past
// both ends, in step, while it keeps heading out of the notch (a Pi's walls below the
// line). A flat mouth joins the legs' feet with new vertices, as many as close it in
// quads, and the line runs through it as a spine. No legs (the line drawn across the
// mouth itself): the line is the mouth. Mirror: across the seam its halves are twins;
// off it, the twin notch gets the same faces. retopo_notch_gesture: whether the live line
// makes one (logs why not); retopo_wand_open_notch: the wand's menu over it, the first
// fill shown and kept, as for a spine. `m` as for retopo_wand_open.
bool retopo_notch_gesture(const RetopoState& st, const Camera& cam, int win_w, int win_h, bool mirror);
const char* retopo_wand_open_notch(RetopoState& st, const Mesh& m, const Camera& cam, int win_w, int win_h,
                                   bool mirror);

// Edge to vertex: a Draw line from a lit outline edge (st.line_from_ea/eb) to a lit
// outline vertex (st.draw_v at pen-up), or the other way round, across open space. The
// vertex brings both its outline neighbours (user's rule): a quad from the edge to the
// vertex and the neighbour with the shorter uncrossed rungs, and a triangle from the
// edge's near corner to the vertex and its other neighbour. The wand's menu has that,
// the same flipped, and the quad alone. Mirror: the twin too, unless it's its own.
// retopo_edge_vertex_gesture logs why not.
bool retopo_edge_vertex_gesture(const RetopoState& st, const Camera& cam, int win_w, int win_h);

// Wand drag = lasso (xy = screen points, x, y pairs): topology cleanup inside it. The
// vertices it holds (facing, in use; with mirror their twins too) weld when closer than
// ~1/3 of their edges' mean length, each group at its middle (on x = 0 if it's on the
// seam); faces left with under three corners or pinched go, as do second copies; edges
// are re-derived from the faces, so ones between welded vertices go with them. Then
// holes of 3 or 4 sides wholly inside get a face. One undo step (none if nothing
// changed). Returns the toast text.
const char* retopo_lasso_cleanup(RetopoState& st, const Camera& cam, int win_w, int win_h,
                                 const std::vector<float>& xy, bool mirror);
const char* retopo_wand_open_edge_vertex(RetopoState& st, const Camera& cam, int win_w, int win_h, bool mirror);

// Symmetrize (the panel's button): keep one half (keep > 0: +X, screen right seen from
// the front; < 0: -X), throw the other away and rebuild it as the kept half's exact
// reflection, every vertex paired with its twin. Vertices on the seam (their own twins,
// or a hair from x = 0 with no twin) go onto x = 0. A face across the seam stays as it is
// when its far corners have partners on the kept side (their twins, else the kept vertex
// nearest their reflection); a piece where any doesn't is cut at x = 0 instead, the new
// seam vertices snapped onto the sculpt `m` (current on the CPU). Islands wholly on the
// far side go, the rest freeze. One undo step. nullptr when done (`faces` = the count
// now), else why not (nothing changed).
const char* retopo_symmetrize(RetopoState& st, const Mesh& m, int keep, int& faces);
// The low-poly's part of Symmetrize on twins (twins.h), after `m` had one half copied over: it slides
// along (`shift` on x) and is symmetrized, and an up-to-date UV layout comes with it, each kept island
// with a reflected copy (not packed yet: `laid` = there is one to pack). Always one undo step, which
// carries `was`, the sculpt before. faces = 0: there was nothing to symmetrize.
void retopo_symmetrize_twins(RetopoState& st, const Mesh& m, int keep, float shift,
                             std::shared_ptr<SculptHold> was, int& faces, bool& laid);

// A saved project's retopo (strokes + result as saved) becomes the session's: history,
// picks and tools start fresh, edges / outlines / holes are worked out again from the
// faces. The view toggles (Strokes, Wire) are kept. An empty snapshot clears retopo.
void retopo_load(RetopoState& st, RetopoSnapshot&& s);

// An OBJ object exported as a retopo (our <mesh>-LO) back into one, to hand retopo_load:
// faces as written, mirror twins paired by position (x = 0 within a hair = on the seam),
// and its vt, if every corner has one, as the UV layout, islands and seams read off where
// the UVs split. Strokes don't survive an OBJ: it comes back as one edited island, which
// Build keeps. False if the object has no faces.
bool retopo_from_obj(const ObjPart& p, RetopoSnapshot& out);

// Select mode moved, scaled or turned the sculpt: its retopo goes along, history and any
// open menu's options included, or an undo would put it back where the sculpt no longer
// is. `run` is the very map the sculpt just got (live or replayed), handed every point as
// a scratch Mesh: positions in pos_*, their normals in norm_*. `size` multiplies world
// widths (a stroke's half_w): the scale factor, else 1.
void retopo_transform(RetopoState& st, const std::function<void(Mesh&)>& run, float size);

// SDF merge welded `from`'s sculpt into `into`'s: its retopo joins too, as one undo step
// on `into`. Ids are renumbered past `into`'s, so strokes, eyes and twins stay apart.
// A UV layout survives only when one side had faces (two layouts would overlap in the
// square); returns false when one was dropped, so the caller can say re-unwrap.
bool retopo_absorb(RetopoState& into, RetopoState& from);

// The other way: the session's retopo into a project about to be saved. An open wand
// menu is settled first (a plain preview goes, a spine's fill stays).
void retopo_save(RetopoState& st, RetopoSnapshot& out);

// Write rm as one "o" block of an OBJ that may hold several, every face as it is (quads,
// triangles, bigger ones), with retopo_smooth_normals as its vn. With uv (a layout made for
// rm: the caller checks it's current), each corner gets its vt too. v / vn indices start
// after v_base vertices already in the file, vt after vt_base. Adds what it wrote to both.
void retopo_write_obj(std::FILE* f, const RetopoMesh& rm, const UvLayout* uv, const char* object,
                      uint32_t& v_base, uint32_t& vt_base);
// PLY (Z-up like the sculpt's, faces as they are, no colour, no UVs: those are per
// corner and PLY's are per vertex) and binary STL (faces fanned into triangles).
bool retopo_export_ply(const RetopoMesh& rm, const char* path);
bool retopo_export_stl(const RetopoMesh& rm, const char* path);
// The low's own smooth normal per vertex: its faces' normals, each weighted by the
// corner's angle (zero for a vertex no face uses). Not RetopoMesh::n, the sculpt's normal
// under it: a normal map is decoded against the low's shading normals, so the bake and
// the exported vn must both be these.
void retopo_smooth_normals(const RetopoMesh& rm, std::vector<Vec3>& out);

// UV seams, in two steps as a tailor works: mark (chalk), then cut, or weld back. Painting
// hops vertex to vertex: retopo_seam_path marks the shortest run of edges from a to b
// (erase: unmarks them), and with mirror their twins; seams or not, they're marked. Like
// any edit it freezes the islands it touches, so Build keeps their vertices, and the
// seams with them. Returns how many edges changed.
int retopo_seam_path(RetopoState& st, uint32_t a, uint32_t b, bool erase, bool mirror);
// The same for a list of edges (2 ids each; a double-clicked loop), mirror twins included
// by the caller. Returns how many changed.
int retopo_seam_mark_edges(RetopoState& st, const std::vector<uint32_t>& edges, bool erase);
// The seams (cut) that are still edges of rm, 2 ids each: what Unwrap cuts and the
// overlay draws. retopo_mark_edges: the same for the marks.
void retopo_seam_edges(const RetopoMesh& rm, std::vector<uint32_t>& out);
void retopo_mark_edges(const RetopoMesh& rm, std::vector<uint32_t>& out);
void retopo_mouth_edges(const RetopoMesh& rm, std::vector<uint32_t>& out);
// Edges (2 ids each) into the mouth seam and the UV seams, or out of both. One undo step.
// Returns how many changed.
int retopo_mouth_seam(RetopoState& st, const std::vector<uint32_t>& edges, bool on);
// Whether every one of them is mouth seam already.
bool retopo_is_mouth(const RetopoMesh& rm, const std::vector<uint32_t>& edges);
// The mouth seam under screen point (x, y), every edge joined to that one. Empty = none there.
std::vector<uint32_t> retopo_mouth_at(const RetopoState& st, const Camera& cam, int win_w, int win_h, float x, float y);
// Each mouth seam that is one closed loop, its vertices in order.
std::vector<std::vector<uint32_t>> retopo_mouth_loops(const RetopoMesh& rm);
// The mouth under screen point (x, y), inside it or on its seam, as a vertex of that; ~0u = none.
uint32_t retopo_mouth_under(const RetopoState& st, const Camera& cam, int win_w, int win_h, float x, float y);
// A mouth's two lips, each from one side point (-X) to its twin (+X); those are in both.
struct MouthLips {
    std::vector<uint32_t> top, bottom;
    size_t top_mid = 0, bottom_mid = 0;   // where each lip crosses x = 0
    bool picked = false;                  // the side is the one asked for, not the farthest out
};
// Fills `out` for the mouth vertex v is on; else why not. `side`: RetopoState::mouth_side (one that
// isn't on this mouth any more counts as not picked).
const char* retopo_mouth_lips(const RetopoMesh& rm, uint32_t v, uint32_t side, MouthLips& out);
// Makes v (and its twin) the open mouth's side; else why not.
const char* retopo_mouth_pick_side(RetopoState& st, uint32_t v);
// The open mouth's seam vertex nearest screen point (x, y); ~0u = none close by.
uint32_t retopo_mouth_point_at(const RetopoState& st, const Camera& cam, int win_w, int win_h, float x, float y);
// The mouth laid flat, opened out around its middle: u across (x = 0 at 0, the sides at -1 and 1),
// v up, the sides at 0. Each lip is seen square on, so from its own direction: the line from the
// sides to the lip's middle point is straight up (down) in it.
// Points: the top lip, the bottom lip (its two ends unused, they're the top one's), then with
// loops the points of those, and with a middle the rows across. A loop runs all the way round. The
// first, the gums, starts out as far in as the lips' points are apart on average, every one past it
// halfway from the one before to the centre; each has a point for every one of the lips'. Every point of the innermost joins its twin straight across, `columns` quads either side
// of x = 0. Then the points dragged by hand go where they were put.
struct MouthSheet {
    std::vector<uint32_t> id;          // the mesh vertex, ~0u = a point that's only in the sheet
    std::vector<float> uv;             // two per point
    std::vector<uint32_t> quads;       // four points each
    std::vector<uint32_t> middle;      // the mouth middle's points, side to side
    // Where the loops can be, on the -X half from x = 0 at the top by the side to x = 0 at the
    // bottom (u, v pairs): the lips, the gums, and those with their bumps eased for further in.
    std::vector<float> lip, gum, eased;
    std::vector<uint32_t> from;        // the lip vertex of each
    // How it sits on the model: the point between the sides, the size of 1 in u and v there, and
    // which way "up" is for the top lip (first) and "down" for the bottom one.
    Vec3 centre, up[2];
    float scale = 1.0f;
    // Point i of a loop that's `out` out (MouthWork::loops).
    void loop_point(size_t i, float out, float& u, float& v) const;
    // Which point it is, as MouthWork::Move names them; v = ~0u for the lips' own (not movable here).
    struct Name { uint32_t v = ~0u; int row = 0; int side = 0; };   // side: -1 = -X, 1 = its twin, 0 = on x = 0
    std::vector<Name> name;
};
// Else why it can't have loops or a middle (`out` is then the lips alone).
const char* retopo_mouth_sheet(const RetopoMesh& rm, const MouthLips& lips, const MouthWork& work, MouthSheet& out);
// A mouth nobody had to paint: a dark throat, waves on the roof, a creased tongue, to the size of this
// sheet's outline. The same sheet always gives the same picture (its key tells if it's been painted on).
MouthPaint retopo_mouth_ready(const MouthSheet& sheet);
// The inside of the mouth on the model: the sheet folded back along the mouth middle, a pocket
// behind the lips with a roof, a floor and a throat. It hangs on the lips and takes its shape from
// the sheet; it's never part of RetopoMesh, so no tool can move, weld or snap a point of it.
struct MouthPocket {
    MouthSheet sheet;                  // quads point into v; a lip's point is the mesh's own vertex
    std::vector<Vec3> v;               // one per point of the sheet
    std::vector<uint32_t> quads;       // the sheet's, wound to carry on from the faces round the lips
    std::vector<uint32_t> edges;       // two points each, once
    bool closed = false;               // it has a middle: no hole left in it
};
// Kept until something in it changes. No quads = nothing made in a mouth.
const MouthPocket& retopo_mouth_pocket(const RetopoMesh& rm);
// rm with its mouth's inside as faces of its own, for export; rm as it is if there's none, or a
// hole left in it. The faces added come last.
RetopoMesh retopo_with_mouth(const RetopoMesh& rm);
// Edges and topology from the faces: a mesh straight out of a file has none, and the mouth is found by them.
void retopo_rebuild_edges(RetopoMesh& rm);
// Its smooth normals, as every export and the bake use them: the lips keep the ones they have without the inside.
void retopo_with_mouth_normals(const RetopoMesh& rm, const RetopoMesh& with, std::vector<Vec3>& out);
// The work on the mouth vertex v is on; a fresh one if there's none.
MouthWork retopo_mouth_work(const RetopoMesh& rm, uint32_t v);
// Changes to it that take the dragged points along: a loop more (it starts out shaped like the one
// before; false = no room), one less, another number of columns, one point moved by (du, dv).
bool retopo_mouth_add_loop(MouthWork& w);
void retopo_mouth_remove_loop(MouthWork& w);
void retopo_mouth_set_columns(MouthWork& w, int columns);
void retopo_mouth_move(MouthWork& w, const MouthSheet::Name& p, float du, float dv);
// Slides a loop in or out to where its point p comes nearest (u, v), between the loops either side.
void retopo_mouth_slide(MouthWork& w, const MouthSheet& s, const MouthSheet::Name& p, float u, float v);
// Opens it in the flat view; else why not.
const char* retopo_mouth_open(RetopoState& st, uint32_t v);
// Cut (C): every marked edge becomes a seam; Weld (W): every marked seam a plain edge
// again. The marks go either way (one undo step). Return how many edges changed, -1 = no
// marks.
int retopo_seams_cut(RetopoState& st);
int retopo_seams_weld(RetopoState& st);
// A click off the model: the marks go (one undo step). False if there were none.
bool retopo_marks_clear(RetopoState& st);
// Every seam and mark gone (one undo step). False if there were none.
bool retopo_seams_clear(RetopoState& st);

// Copy / paste an island (Wand right-click), fitted onto another part of the sculpt.
// retopo_measure: the sculpt's pose over a patch of triangles, given their centres p
// and area-weighted normals n (the cross product, length = 2 x area): centre and axis
// (area-weighted means) and size (RMS distance from the axis through the centre).
// False when the patch is empty or faces every way at once.
bool retopo_measure(const std::vector<Vec3>& p, const std::vector<Vec3>& n, Vec3& c, Vec3& a, float& size);
// Copy: the piece holding face f (its faces joined through shared vertices: a mirror twin
// is a piece of its own) into st.clip, with the pose of the sculpt `m` inside its outer
// outline seen down the piece's own axis (a donut round a horn: the horn and the ring).
// nullptr when copied, else why not.
const char* retopo_copy(RetopoState& st, const Mesh& m, uint32_t f);
// Paste: st.clip onto the target (st.paste_c / paste_a / paste_size): moved, tilted from
// its old axis onto the new one, scaled by size, mirrored instead of turned when the
// target is across x = 0 from where it was copied; then snapped onto `m` (current on the
// CPU) and smoothed a few passes. A new edited island; with mirror, its twin too. One
// undo step; the panel's sliders call retopo_paste_redo, which makes it again from
// before the paste with st.paste_scale / twist / offset. retopo_paste_close ends that.
const char* retopo_paste(RetopoState& st, const Mesh& m, bool mirror);
void retopo_paste_redo(RetopoState& st, const Mesh& m);
void retopo_paste_close(RetopoState& st);
// Lasso grid: the outline `pts` (on the sculpt, with its normals, in order round) as a
// new edited island, all quads: `sides` vertices round it, a ring just inside, and
// Fill's grid in the rest (corners where the ring turns most, sides as near square as
// they allow, aimed down the outline's facing onto `m` and relaxed along it). With
// mirror and the outline wholly on one side, its twin too. One undo step; the wheel
// calls retopo_grid_redo with a new count until retopo_grid_close. retopo_grid_cancel
// takes an open grid back whole, history included (a paste onto the same lasso).
const char* retopo_grid(RetopoState& st, const Mesh& m, const std::vector<Vec3>& pts,
                        const std::vector<Vec3>& nrm, int sides, bool mirror);
// Contours: the line `pts` drawn along a limb (on the sculpt, `tris` the triangle under
// each point) as a new edited island, a tube of rings round the limb square to the
// line, bridged ring to ring, the line itself one edge run down it. Count round from
// the limb's girth (quads about `edge` wide), rings as far apart as quads are wide;
// each ring is the sculpt's own cross-section, so it hugs the limb whatever its shape.
// With mirror and the tube wholly on one side, its twin too. Opens as a lasso grid does
// (retopo_grid_redo re-makes it, retopo_grid_close keeps it): the wheel sets
// st.grid_rings, Ctrl+wheel the count round. `joints`: points of the line where the limb bends; each gets a fan,
// three rows of quads over the side the line is on, closing into one on the other. `knee`: a lone one gets a kneecap
// instead, an oval patch with loops running round it, over the same one row.
const char* retopo_contour(RetopoState& st, const Mesh& m, const std::vector<Vec3>& pts,
                           const std::vector<uint32_t>& tris, float edge, bool mirror,
                           const std::vector<int>& joints = {}, bool knee = false);
// The joints in a contour line on screen (x, y pairs): a heartbeat (out to one side, across, back), or a spot where
// the pen went round or to and fro in a small patch. `dots`: x, y, radius each. `line`: the path with the scribbles taken out, `at`: where in it each joint is.
// False = none (`line` is the path as it was).
bool retopo_scribbles(const std::vector<float>& path, std::vector<float>& dots, std::vector<float>* line = nullptr,
                      std::vector<int>* at = nullptr);
// Points (V): st.points holds four picks; they become one quad, in whichever order
// they went round (a bowtie is untangled), facing out of the sculpt. Built vertices
// among them are shared, so a quad clicked onto an island's edge joins it (islands it
// touches merge). Mirror: a twin too, when it sits on one side (corners on x = 0 are
// shared with it). nullptr = made (one undo step), else why not (nothing changed).
const char* retopo_point_quad(RetopoState& st, bool mirror);
// Partial quad retopo: a ready-made patch (points, normals, faces as offsets + local indices) as one new edited
// island; with `twin`, its faces from twin_f0 on (points from twin_v0 on, shared with nothing earlier) are reflected
// across x = 0 too. One undo step. nullptr = added.
const char* retopo_add_island(RetopoState& st, const std::vector<Vec3>& v, const std::vector<Vec3>& n,
                              const std::vector<uint32_t>& face_off, const std::vector<uint32_t>& faces,
                              const char* name, bool twin, uint32_t twin_v0, uint32_t twin_f0,
                              const std::vector<char>* seam = nullptr, const std::vector<int32_t>* pair = nullptr);
void retopo_grid_redo(RetopoState& st, const Mesh& m, int sides);
// An open tube's tip closed or opened, from fresh counts; also what the next line gets. No tip there: it stays
// open and st.grid_tip_why says so.
void retopo_contour_tip(RetopoState& st, const Mesh& m, bool closed);
void retopo_grid_close(RetopoState& st);
void retopo_grid_cancel(RetopoState& st);
// Open, and nothing changed since it was made or re-made. The dock, the mask keys and undo edit the state on
// their own; re-making the grid from grid_base after that would take their work back.
bool retopo_grid_live(const RetopoState& st);

// ---- The main loop's side (retopo_input.cpp) ----
struct InputState;
class Scene;
struct Renderer;
struct Tablet;
// F in mode 0: frames the piece being worked on. False = nothing to frame, the
// sculpt's own framing applies.
bool retopo_focus(const RetopoState& retopo, Camera& camera, float mesh_radius);
// Once a frame, every mode (a stroke still drawing ends when the mode changes under
// it): pen and clicks, retopo's own undo, Build / Fill / Symmetrize / Dissolve
// requests, then the hover snaps for the overlay.
void retopo_frame(RetopoState& retopo, InputState& input, Scene& scene, Mesh& mesh,
                  Renderer& renderer, const Camera& camera, const Tablet& tablet,
                  int win_w, int win_h, bool screen_buffers_dirty, bool imgui_wants_mouse);
// Draw: the quad a stroke would lay, with its trail. Else the green ring (red for the eraser,
// a dot for Cut and the wand; UV's seam brush is red too).
void draw_retopo_cursor(Renderer& renderer, const Camera& camera, const InputState& input,
                        const RetopoState& retopo, float cursor_x, float cursor_y, int win_w, int win_h);
// The dock and the overlay, mode 0 and UV mode (whose panel lists the meshes: uv_rows).
struct UvMeshRow;
void draw_retopo_ui(InputState& input, RetopoState& retopo, UvMeshRow* uv_rows, int uv_n, Renderer& renderer,
                    const Camera& camera, int win_w, int win_h, bool screen_buffers_dirty);
