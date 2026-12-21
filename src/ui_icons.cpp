#include "ui_icons.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cctype>

// Icon paths, verbatim from the handoff's icons-vector/svg/*.svg (24-unit grid,
// stroke 1.75, round caps). Each icon is a few parts; a part is an SVG path, a
// circle or a (rounded) rect. Brush Inflate is the one redraw: the handoff flagged
// its sun-with-rays as reading like "brightness" and colliding with the lighting
// slider's sun glyph. It is now a round form with a smaller one swelling out of its
// shoulder (the user's sketch, 2026-10-08): the outline of the two together, plus
// a short stretch of the small one's edge running back inside the big one.

namespace {

enum class Kind { Path, FillPath, DashPath, Circle, Rect };

struct Part {
    Kind kind;
    const char* d;                       // Path / FillPath / DashPath
    float x, y, w, h, r;                 // Circle: x,y = centre, r. Rect: x,y,w,h, r = rx
};

constexpr Part P(const char* d)  { return {Kind::Path, d, 0, 0, 0, 0, 0}; }
constexpr Part F(const char* d)  { return {Kind::FillPath, d, 0, 0, 0, 0, 0}; }
constexpr Part D(const char* d)  { return {Kind::DashPath, d, 0, 0, 0, 0, 0}; }
constexpr Part C(float cx, float cy, float r) { return {Kind::Circle, nullptr, cx, cy, 0, 0, r}; }
constexpr Part R(float x, float y, float w, float h, float rx) {
    return {Kind::Rect, nullptr, x, y, w, h, rx};
}

struct IconDef { Part parts[4]; int n; };

const IconDef kIcons[(int)Icon::Count] = {
    /* BrushDraw    */ {{P("M3 17h4c2 0 2.5-7 5-7s3 7 5 7h4")}, 1},
    /* BrushClay    */ {{P("M3 18h3l2-4h8l2 4h3"), P("M9.5 14l1.5-3h2l1.5 3")}, 2},
    /* BrushInflate */ {{P("M12.12 5.68A4.8 4.8 0 1 1 18 12.86A7.5 7.5 0 1 1 12.12 5.68"),
                         P("M12.12 5.68A4.8 4.8 0 0 0 11.21 8.83")}, 2},
    /* BrushCrease  */ {{P("M3 8h5l4 9 4-9h5")}, 1},
    /* BrushPinch   */ {{F("M8.5 3.5H15.5C13.4 7 13 10 13 12C13 14 13.4 17 15.5 20.5H8.5C10.6 17 11 14 11 12C11 10 10.6 7 8.5 3.5Z"),
                         P("M2.5 12H9M6 8.5l3.5 3.5-3.5 3.5"), P("M21.5 12H15M18 8.5l-3.5 3.5 3.5 3.5")}, 3},
    /* BrushMove    */ {{P("M12 3v18M3 12h18"),
                         P("M9 6l3-3 3 3M9 18l3 3 3-3M6 9l-3 3 3 3M18 9l3 3-3 3")}, 2},
    /* BrushLimb    */ {{P("M3 20h5c0-7 3-11 9-13"), P("M13.5 4.5L17 7l-2.5 3.5")}, 2},
    /* BrushPose    */ {{C(5.5f, 17.5f, 2.5f), C(9.5f, 6.5f, 2.5f), C(18.5f, 12, 2.5f),
                         P("M6.4 15.1L8.6 8.9M11.7 7.8L16.3 10.7")}, 4},
    /* BrushSmooth  */ {{P("M3 12c1.5-3 3 3 4.5 0s3-3 4.5 0c1 1.6 2 0 3 0h6")}, 1},
    /* BrushMask    */ {{C(12, 12, 8), F("M12 4a8 8 0 0 0 0 16z")}, 2},
    /* ModeSculpt   */ {{P("M14 4l6 6-9 9H5v-6z"), P("M11 7l6 6")}, 2},
    /* ModeInsert   */ {{P("M12 3l8 4.5v9L12 21l-8-4.5v-9z"),
                         P("M12 12v9M12 12l8-4.5M12 12L4 7.5")}, 2},
    /* ModeSelect   */ {{P("M5 3l14 7-6 2-2 6z")}, 1},
    /* ModePaint    */ {{P("M12 3s6 6.5 6 11a6 6 0 0 1-12 0c0-4.5 6-11 6-11z")}, 1},
    /* ViewMirrorX  */ {{D("M12 3v18"), P("M9 7L4 17h5z"), P("M15 7l5 10h-5z")}, 3},
    /* ViewPaintShow*/ {{P("M2 12s3.5-7 10-7 10 7 10 7-3.5 7-10 7S2 12 2 12z"), C(12, 12, 3)}, 2},
    /* ViewPaintHide*/ {{P("M2 12s3.5-7 10-7 10 7 10 7-3.5 7-10 7S2 12 2 12z"), C(12, 12, 3),
                         P("M4 4l16 16")}, 3},
    /* UiShortcuts  */ {{R(2.5f, 6, 19, 12, 2), P("M6 10h1M9.5 10h1M13 10h1M16.5 10h1M7 14h10")}, 2},
    /* UiMenu       */ {{P("M4 6h16M4 12h16M4 18h16")}, 1},
    /* CmdUndo      */ {{P("M9 14L4 9l5-5"), P("M4 9h10.5a5.5 5.5 0 0 1 0 11H11")}, 2},
    /* CmdRedo      */ {{P("M15 14l5-5-5-5"), P("M20 9H9.5a5.5 5.5 0 0 0 0 11H13")}, 2},
    /* CmdLevelDown */ {{R(4, 4, 16, 16, 2), P("M12 4v16M4 12h16")}, 2},
    /* CmdLevelUp   */ {{R(4, 4, 16, 16, 2), P("M9.3 4v16M14.7 4v16M4 9.3h16M4 14.7h16")}, 2},
    /* CmdSave      */ {{P("M5 4h11l3 3v13H5z"), P("M8 4v5h7V4"), R(8, 13, 8, 7, 0)}, 3},
    /* CmdSaveCopy  */ {{P("M13 20H5V4h11l3 3v5"), P("M8 4v5h7V4"), P("M18 15v6M15 18h6")}, 3},
    /* CmdOpen      */ {{P("M3 6.5A1.5 1.5 0 0 1 4.5 5H9l2 2.5h8.5A1.5 1.5 0 0 1 21 9v9.5"
                           "a1.5 1.5 0 0 1-1.5 1.5h-15A1.5 1.5 0 0 1 3 18.5z")}, 1},
    /* CmdExport    */ {{P("M12 15V3M7 8l5-5 5 5"), P("M5 13v7h14v-7")}, 2},
    // A box merging into a ball: the box's right corners round off straight into the
    // ball's outline, so the two read as one welded surface.
    // Both rest on one floor (y 20); the box stands as tall as the dyntopo cell (18), the ball's outline runs from
    // the box's side round to where it touches the floor, and the floor line joins them.
    /* CmdMerge     */ {{P("M3 2H13.5a1.5 1.5 0 0 1 1.5 1.5V9.46A5.5 5.5 0 1 1 17.2 20H3"
                           "a1.5 1.5 0 0 1-1.5-1.5V3.5A1.5 1.5 0 0 1 3 2z")}, 1},
    /* UiFullscreen    */ {{P("M4 9V4h5M15 4h5v5M20 15v5h-5M9 20H4v-5")}, 1},
    /* UiFullscreenExit*/ {{P("M9 4v5H4M20 9h-5V4M15 20v-5h5M4 15h5v5")}, 1},
    // Drawn here, not from the handoff: a tipped bucket half full, a drop off its lip.
    /* PaintBucket  */ {{P("M10 4l7.5 7.5-7.5 7.5-7.5-7.5z"), F("M2.5 11.5h15L10 19z"),
                         F("M19.5 14s2 2.4 2 3.8a2 2 0 0 1-4 0c0-1.4 2-3.8 2-3.8z")}, 3},
    // Drawn here: an eyedropper in the picker cursor's pose (tip bottom-left).
    /* PaintPicker  */ {{P("M4 20l1.15-2.85 7.5-7.5 1.7 1.7-7.5 7.5z"), P("M11.5 8.5l4 4"),
                         C(17.2f, 6.8f, 3.2f)}, 3},
    // Drawn here: a patch of quads bowed over a form — two loops, three spokes.
    /* ModeRetopo   */ {{P("M3 8c3-3 15-3 18 0"), P("M3 16c3-3 15-3 18 0"),
                         P("M3 8v8M12 5.75v8M21 8v8")}, 3},
    // Drawn here: a pencil, tip bottom-left, the band of its ferrule across it.
    /* RetopoPencil */ {{P("M4 20l1.2-4.4L16 4.8l3.2 3.2L8.4 18.8z"), P("M13.6 7.2l3.2 3.2"),
                         P("M5.2 15.6l3.2 3.2")}, 3},
    // Drawn here: a bougatsa knife (the user's), tip to the left: one flat line from the
    // tip to the handle's end, the edge a quarter circle back from the tip, the heel
    // straight up to the handle, which runs on back along the spine's line. Turned 45
    // degrees so the tip points at half past seven (user, 2026-11-02): the flat original
    // M4 7H21v3h-7v7a10 10 0 0 1-10-10z rotated about the centre and grown to fill 19
    // units. Filled, as its pixel twin is: as a 1.6 px outline its long flat lines
    // pulsed bright and dim while the hover swell slid them across pixel rows.
    /* RetopoCut    */ {{F("M3.01 17.78L18.29 2.5L20.99 5.2L14.7 11.49L20.99 17.78A12.71 12.71 0 0 1 3.01 17.78z")}, 1},
    /* UiTrash      */ {{P("M4 7h16M9.5 7V4.5h5V7"), P("M6 7l1 13h10l1-13"), P("M10 11v5.5M14 11v5.5")}, 3},
    // Drawn here: an eraser block tipped over, its rubber end bottom-left, on the line it rubs.
    /* RetopoErase  */ {{P("M4 14L13 5l6 6-9 9z"), P("M8 10l6 6"), P("M10 20h10")}, 3},
    // Drawn here: a wand, tip top-right, a four-point spark off the tip.
    /* RetopoWand   */ {{P("M3.5 20.5L13 11"), P("M16.5 2.5v3M16.5 9.5v3M11.5 7.5h3M18.5 7.5h3")}, 2},
    // Drawn here: a square of texture, two of its four squares filled (a checker).
    /* ModeUv       */ {{R(4, 4, 16, 16, 2), F("M6 6h6v6H6z"), F("M12 12h6v6h-6z")}, 3},
    // Drawn here: a tube lying on its side, its open end a full ring, two more rings round it.
    /* RetopoContour*/ {{P("M5 7h15M5 17h15"), P("M5 7c-2.4 0-2.4 10 0 10c2.4 0 2.4-10 0-10z"),
                         P("M11 7c2.4 0 2.4 10 0 10M17 7c2.4 0 2.4 10 0 10")}, 3},
    // Drawn here: a seam chalked on, dashed along a curve, the chalk's round tip at its end.
    /* UvSeamMark   */ {{D("M3.5 20.5C6 13 10 9 17.5 6.5"), C(19.5, 5, 2)}, 2},
    // Drawn here: scissors, rings on the left, blades crossing to the right.
    /* UvSeamCut    */ {{C(6.5, 6.5, 3), C(6.5, 17.5, 3), P("M8.7 8.7L20.5 20.5M8.7 15.3L20.5 3.5")}, 3},
    // Drawn here: a seam sewn shut, three stitches across the line.
    /* UvSeamWeld   */ {{P("M3 12h18"), P("M5.5 7l3 10M10.5 7l3 10M15.5 7l3 10")}, 2},
    // Drawn here: a scatter of dots of a few sizes, what one Stipple dab with Scatter leaves.
    /* BrushStipple */ {{C(7, 7.5f, 2.6f), C(15.5f, 15, 3.4f), C(17, 5.5f, 1.4f), C(6, 17.5f, 1.4f)}, 4},
    // Drawn here: a yin-yang, two colours folding into each other. The fill is the dark
    // lobe (concave, along the S); the dot sits in the light one.
    /* PaintBlend   */ {{C(12, 12, 9), F("M12 3a9 9 0 0 1 0 18a4.5 4.5 0 0 1 0-9a4.5 4.5 0 0 0 0-9z"),
                         F("M12 6.2a1.3 1.3 0 1 0 0 2.6a1.3 1.3 0 1 0 0-2.6z")}, 3},
    // Drawn here: three corners clicked and joined, the quad's last two sides dashed
    // toward the fourth, still to come.
    /* RetopoPoints */ {{P("M7.4 5H16.6M19 7.4V16.6"), D("M16.6 19H5V7.4"),
                         C(5, 5, 2.4f), P("M16.6 5a2.4 2.4 0 1 0 4.8 0a2.4 2.4 0 1 0-4.8 0"
                                          "M16.6 19a2.4 2.4 0 1 0 4.8 0a2.4 2.4 0 1 0-4.8 0")}, 4},
    // Drawn here: a ball with the front half of its equator; a can, its top a full ring.
    /* ShapeSphere  */ {{C(12, 12, 8.5f), P("M3.5 12a8.5 3.2 0 0 0 17 0")}, 2},
    /* ShapeCylinder*/ {{P("M5 6.5a7 2.8 0 1 0 14 0a7 2.8 0 1 0-14 0"), P("M5 6.5v11M19 6.5v11"),
                         P("M5 17.5a7 2.8 0 0 0 14 0")}, 3},
    // Drawn here: a small box with an arrow out of its corner; a ring turning, arrowhead on.
    /* ObjScale     */ {{R(3, 12, 9, 9, 1.5f), P("M12 12L20 4"), P("M14 4h6v6")}, 3},
    /* ObjRotate    */ {{P("M19.5 12a7.5 7.5 0 1 1-2.2-5.3"), P("M13.5 7L17.3 6.7L17.6 2.9")}, 2},
    // Drawn here: a ball with its top cut off flat, the cut's line running on past it.
    /* BrushClip    */ {{P("M6 9A7.5 7.5 0 1 0 18 9Z"), P("M2 9h2M20 9h2")}, 2},
    // Drawn here: a quad cell split off-centre, three small quarters and a big one split
    // again (what dyntopo does where the stroke stretched it).
    /* CmdDyntopo   */ {{R(3, 3, 18, 18, 1.5f), P("M10 3v18M3 10h18"), P("M15.5 10v11M10 15.5h11")}, 3},
    /* CmdMinus     */ {{P("M6 12h12")}, 1},
    /* CmdPlus      */ {{P("M6 12h12M12 6v12")}, 1},
    // A ring seen from a little above: the outer and inner rims, the near half of the tube's top.
    /* ShapeTorus   */ {{P("M2.5 12a9.5 5.5 0 1 0 19 0a9.5 5.5 0 1 0-19 0"), P("M8 11a4 1.8 0 1 0 8 0a4 1.8 0 1 0-8 0"),
                         P("M5 14.5a7 3 0 0 0 14 0")}, 3},
    // A pyramid seen from a little to the side: two faces, the far base edge dashed out.
    /* ShapePyramid */ {{P("M12 3L3 18l8 3 10-4.5z"), P("M12 3l-1 18")}, 2},
    // Drawn here, for the file dialogs: back / forward / up, a folder with a plus.
    // Drawn here: a quad grid inside a dashed box (the masked part, laid as quads).
    /* RetopoPatch  */ {{D("M3 3h18v18H3z"), P("M7 7h10v10H7zM12 7v10M7 12h10")}, 2},
    /* NavBack      */ {{P("M15 5l-7 7 7 7")}, 1},
    /* NavForward   */ {{P("M9 5l7 7-7 7")}, 1},
    /* NavUp        */ {{P("M12 19V5M6 11l6-6 6 6")}, 1},
    /* NewFolder    */ {{P("M3 6.5A1.5 1.5 0 0 1 4.5 5H9l2 2.5h8.5A1.5 1.5 0 0 1 21 9v9.5"
                           "a1.5 1.5 0 0 1-1.5 1.5h-15A1.5 1.5 0 0 1 3 18.5z"), P("M12 11v6M9 14h6")}, 2},
    // The Places pane: a house, a monitor, a page, a tray with an arrow in, a framed
    // landscape, a drive, a bookmark ribbon, a clock.
    /* PlaceHome    */ {{P("M3 11l9-7.5 9 7.5"), P("M5.5 9.5V20h13V9.5"), P("M10 20v-5h4v5")}, 3},
    /* PlaceDesktop */ {{R(3, 4, 18, 12, 1.5f), P("M12 16v4M8 20h8")}, 2},
    /* PlaceDocuments*/{{P("M6 3h8l4 4v14H6z"), P("M14 3v4h4"), P("M9 12h6M9 16h6")}, 3},
    /* PlaceDownloads*/{{P("M12 3v11M7 9.5l5 5 5-5"), P("M4 16v4h16v-4")}, 2},
    /* PlacePictures*/ {{R(3, 5, 18, 14, 1.5f), P("M4 17l5-5 4 4 2.5-2.5L20 18"), C(16, 9.5f, 1.5f)}, 3},
    /* PlaceDrive   */ {{R(3, 7, 18, 10, 2), P("M6.5 12h6"), C(17, 12, 1.2f)}, 3},
    /* PlaceBookmark*/ {{P("M7 3h10v18l-5-4-5 4z")}, 1},
    /* PlaceRecent  */ {{C(12, 12, 9), P("M12 7v5l3.5 2")}, 2},
};

// ---- Minimal SVG path interpreter -------------------------------------------
// Covers what the set uses: M L H V C S A Z, absolute and relative, implicit
// command repeats, and packed numbers ("2.5-7", ".8"). Arcs are circular (rx==ry,
// no rotation), which is all the set contains.

struct PathCursor {
    const char* s;
    bool more_numbers() {
        while (*s == ' ' || *s == ',') s++;
        return *s == '-' || *s == '+' || *s == '.' || std::isdigit((unsigned char)*s);
    }
    float num() {
        while (*s == ' ' || *s == ',') s++;
        char* end = nullptr;
        float v = std::strtof(s, &end);
        s = end;
        return v;
    }
};

struct Emitter {
    ImDrawList* dl;
    ImVec2 origin;
    float  k;          // px per grid unit
    ImU32  col;
    float  thick;
    Kind   kind;
    bool   open = false;

    ImVec2 map(float x, float y) const { return ImVec2(origin.x + x * k, origin.y + y * k); }

    void flush(bool closed) {
        if (!open) return;
        // A path whose last curve lands back on its start repeats that point. A fill's
        // ear-clipper reads it as a zero-area ear; a closed stroke gets a zero-length
        // side whose direction is rounding noise, and the join there leans the line's
        // width along it (the knife's top line came out 1 to 2 px thick at the tip,
        // flickering as the dock's springs moved it by fractions of a pixel). Drop it.
        ImVector<ImVec2>& pts = dl->_Path;
        // The same inside a path: an arc starts on the point the line before it ended on
        // (PathArcTo emits its first point), so a line-then-arc corner repeats a point and
        // gets the same rounding-noise join. Squeeze out every consecutive repeat.
        if (pts.Size > 2) {
            int w = 1;
            for (int i = 1; i < pts.Size; i++)
                if (std::fabs(pts[i].x - pts[w - 1].x) >= 0.01f || std::fabs(pts[i].y - pts[w - 1].y) >= 0.01f)
                    pts[w++] = pts[i];
            pts.resize(w);
        }
        if ((kind == Kind::FillPath || closed) && pts.Size > 3
            && std::fabs(pts.back().x - pts[0].x) < 0.01f && std::fabs(pts.back().y - pts[0].y) < 0.01f)
            pts.pop_back();
        if (kind == Kind::FillPath) dl->PathFillConcave(col);   // concave (Pinch's waisted bar)
        else dl->PathStroke(col, closed ? ImDrawFlags_Closed : ImDrawFlags_None, thick);
        open = false;
    }
};

// SVG endpoint arc -> centre parameterisation (circular, unrotated).
void arc_to(Emitter& e, float x1, float y1, float r, bool large, bool sweep, float x2, float y2) {
    if (r <= 0.0f || (x1 == x2 && y1 == y2)) { e.dl->PathLineTo(e.map(x2, y2)); return; }
    float dx = (x1 - x2) * 0.5f, dy = (y1 - y2) * 0.5f;
    float d2 = dx * dx + dy * dy;
    if (d2 > r * r) r = std::sqrt(d2);                      // radius too small: scale up
    float num = r * r * r * r - r * r * d2;
    float coef = (num > 0.0f && d2 > 0.0f) ? std::sqrt(num / (r * r * d2)) : 0.0f;
    if (large == sweep) coef = -coef;
    float cxp = coef * dy, cyp = -coef * dx;
    float cx = cxp + (x1 + x2) * 0.5f, cy = cyp + (y1 + y2) * 0.5f;
    float a0 = std::atan2((dy - cyp) / r, (dx - cxp) / r);
    float a1 = std::atan2((-dy - cyp) / r, (-dx - cxp) / r);
    float da = a1 - a0;
    const float kTau = 6.28318530718f;
    if (!sweep && da > 0.0f) da -= kTau;
    else if (sweep && da < 0.0f) da += kTau;
    e.dl->PathArcTo(e.map(cx, cy), r * e.k, a0, a0 + da);
}

void run_path(Emitter& e, const char* d) {
    PathCursor pc{d};
    float x = 0, y = 0, sx = 0, sy = 0;        // current point, subpath start
    float lcx = 0, lcy = 0;                    // last cubic's 2nd control (for S)
    char cmd = 0, prev = 0;
    for (;;) {
        while (*pc.s == ' ' || *pc.s == ',') pc.s++;
        if (!*pc.s) break;
        if (std::isalpha((unsigned char)*pc.s)) cmd = *pc.s++;
        else if (!cmd) break;                  // malformed: numbers before any command
        bool rel = std::islower((unsigned char)cmd) != 0;
        float ox = rel ? x : 0.0f, oy = rel ? y : 0.0f;
        switch (std::toupper((unsigned char)cmd)) {
            case 'M': {
                e.flush(false);
                x = ox + pc.num(); y = oy + pc.num();
                sx = x; sy = y;
                e.dl->PathLineTo(e.map(x, y));
                e.open = true;
                cmd = rel ? 'l' : 'L';         // implicit repeats after M are linetos
                prev = 'M';
                continue;
            }
            case 'L': x = ox + pc.num(); y = oy + pc.num(); e.dl->PathLineTo(e.map(x, y)); break;
            case 'H': x = ox + pc.num();                     e.dl->PathLineTo(e.map(x, y)); break;
            case 'V': y = oy + pc.num();                     e.dl->PathLineTo(e.map(x, y)); break;
            case 'C': {
                float c1x = ox + pc.num(), c1y = oy + pc.num();
                float c2x = ox + pc.num(), c2y = oy + pc.num();
                float ex = ox + pc.num(), ey = oy + pc.num();
                e.dl->PathBezierCubicCurveTo(e.map(c1x, c1y), e.map(c2x, c2y), e.map(ex, ey));
                lcx = c2x; lcy = c2y; x = ex; y = ey;
                prev = 'C';
                if (!pc.more_numbers()) cmd = 0;
                continue;
            }
            case 'S': {
                float c1x = x, c1y = y;
                if (prev == 'C') { c1x = 2 * x - lcx; c1y = 2 * y - lcy; }
                float c2x = ox + pc.num(), c2y = oy + pc.num();
                float ex = ox + pc.num(), ey = oy + pc.num();
                e.dl->PathBezierCubicCurveTo(e.map(c1x, c1y), e.map(c2x, c2y), e.map(ex, ey));
                lcx = c2x; lcy = c2y; x = ex; y = ey;
                prev = 'C';                    // an S chain reflects off the S too
                if (!pc.more_numbers()) cmd = 0;
                continue;
            }
            case 'A': {
                float r = pc.num();
                pc.num();                      // ry (== rx throughout the set)
                pc.num();                      // x-axis rotation (always 0)
                bool large = pc.num() != 0.0f;
                bool sweep = pc.num() != 0.0f;
                float ex = ox + pc.num(), ey = oy + pc.num();
                arc_to(e, x, y, r, large, sweep, ex, ey);
                x = ex; y = ey;
                break;
            }
            case 'Z':
                x = sx; y = sy;
                e.flush(true);
                prev = 'Z';
                cmd = 0;
                continue;
            default:
                return;                        // unsupported command: stop, don't spin
        }
        prev = (char)std::toupper((unsigned char)cmd);
        if (!pc.more_numbers()) cmd = 0;
    }
    e.flush(false);
}

// Dashed vertical/horizontal segment (only the mirror icon's centre line uses it):
// "M x y v len", dash 2 / gap 2.6, as in the SVG's stroke-dasharray.
void run_dashed(Emitter& e, const char* d) {
    PathCursor pc{d + 1};                      // skip 'M'
    float x = pc.num(), y = pc.num();
    while (*pc.s == ' ') pc.s++;
    char c = *pc.s++;
    float len = pc.num();
    bool vert = (c == 'v' || c == 'V');
    for (float t = 0.0f; t < len; t += 4.6f) {
        float t1 = std::min(t + 2.0f, len);
        ImVec2 a = vert ? e.map(x, y + t)  : e.map(x + t, y);
        ImVec2 b = vert ? e.map(x, y + t1) : e.map(x + t1, y);
        e.dl->AddLine(a, b, e.col, e.thick);
    }
}

} // namespace

void draw_icon(ImDrawList* dl, Icon icon, ImVec2 center, float size, ImU32 col, float stroke) {
    if ((int)icon < 0 || icon >= Icon::Count) return;
    const float k = size / 24.0f;
    Emitter e{dl, ImVec2(center.x - size * 0.5f, center.y - size * 0.5f), k, col,
              std::max(1.0f, stroke * k), Kind::Path};
    const IconDef& def = kIcons[(int)icon];
    for (int i = 0; i < def.n; i++) {
        const Part& p = def.parts[i];
        e.kind = p.kind;
        switch (p.kind) {
            case Kind::Path:
            case Kind::FillPath: run_path(e, p.d); break;
            case Kind::DashPath: run_dashed(e, p.d); break;
            case Kind::Circle:
                dl->AddCircle(e.map(p.x, p.y), p.r * k, col, 0, e.thick);
                break;
            case Kind::Rect:
                dl->AddRect(e.map(p.x, p.y), e.map(p.x + p.w, p.y + p.h), col, p.r * k,
                            ImDrawFlags_None, e.thick);
                break;
        }
    }
}

void draw_droplet_swirl(ImDrawList* dl, ImVec2 center, float size, float turn, bool lit) {
    const float k = size / 24.0f;
    const ImVec2 o(center.x - size * 0.5f, center.y - size * 0.5f);
    // The ModePaint path: from the tip (12,3) a curve down to (18,14), a half circle of
    // radius 6 round (12,14), and the curve mirrored.
    constexpr int N = 12, A = 20;
    ImVec2 pts[2 * N + A];
    int n = 0;
    auto side = [&](float t, float sx) {
        const float u = 1.0f - t;
        const float x = 3.0f * u * t * t * 6.0f + t * t * t * 6.0f;
        const float y = 3.0f * u * t * t * 6.5f + t * t * t * 11.0f;
        pts[n++] = ImVec2(o.x + (12.0f + sx * x) * k, o.y + (3.0f + y) * k);
    };
    for (int i = 0; i < N; i++) side((float)i / N, 1.0f);
    for (int i = 0; i <= A; i++) {
        const float a = 3.14159265f * i / A;
        pts[n++] = ImVec2(o.x + (12.0f + 6.0f * std::cos(a)) * k, o.y + (14.0f + 6.0f * std::sin(a)) * k);
    }
    for (int i = N - 1; i > 0; i--) side((float)i / N, -1.0f);

    const float thick = std::max(1.0f, 2.2f * k);   // a touch over the set's 1.75: colour needs width
    if (lit) dl->AddPolyline(pts, n, IM_COL32(0, 0, 0, 150), ImDrawFlags_Closed, thick + 2.0f);
    const int v0 = dl->VtxBuffer.Size;
    dl->AddPolyline(pts, n, IM_COL32_WHITE, ImDrawFlags_Closed, thick);
    // One stroke, then each vertex takes the hue of its angle round the drop: no seams.
    const float cx = o.x + 12.0f * k, cy = o.y + 13.0f * k;
    for (int v = v0; v < dl->VtxBuffer.Size; v++) {
        ImDrawVert& q = dl->VtxBuffer[v];
        float h = std::atan2(q.pos.y - cy, q.pos.x - cx) / 6.2831853f - turn;
        h -= std::floor(h);
        ImVec4 c(0, 0, 0, 1);
        ImGui::ColorConvertHSVtoRGB(h, 0.85f, 1.0f, c.x, c.y, c.z);
        q.col = (ImGui::ColorConvertFloat4ToU32(c) & ~IM_COL32_A_MASK) | (q.col & IM_COL32_A_MASK);
    }
}

// ---- Pixel set (the DOS skin) ------------------------------------------------
// The same icons as 16x16 one-bit art, from the handoff's cga-pixel/icons
// (pixel_icons.json, converted to row masks: bit 15 = leftmost pixel). Mirror X,
// Smooth and Merge were hand-drawn there; Inflate is redrawn here to match the
// vector set (rasterised from the same two circles).
namespace {
const unsigned short kPixel[(int)Icon::Count][16] = {
    /* brush-draw      */ {0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,0x0180,0x03C0,0x0660,0x0660,0x3E7C,0x7C3E,0x0000,0x0000,0x0000,0x0000},
    /* brush-clay      */ {0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,0x0180,0x03C0,0x07E0,0x0FF0,0x0C30,0x781E,0x781E,0x0000,0x0000,0x0000},
    /* brush-inflate   */ {0x0000,0x0078,0x00FC,0x038E,0x1F86,0x3F86,0x3006,0x600E,0x601C,0x6018,0x6018,0x7038,0x3070,0x1FE0,0x0FC0,0x0000},   // redrawn: swelling circle
    /* brush-crease    */ {0x0000,0x0000,0x0000,0x0000,0x381C,0x7C3E,0x0660,0x0660,0x03C0,0x03C0,0x0180,0x0180,0x0000,0x0000,0x0000,0x0000},
    /* brush-pinch     */ {0x0000,0x07E0,0x07E0,0x03C0,0x03C0,0x318C,0x1998,0xFDBF,0xFDBF,0x1998,0x318C,0x03C0,0x03C0,0x07E0,0x07E0,0x0000},   // redrawn: waisted bar
    /* brush-move      */ {0x0000,0x0180,0x03C0,0x07E0,0x07E0,0x1998,0x399C,0x7FFE,0x7FFE,0x399C,0x1998,0x07E0,0x07E0,0x03C0,0x0180,0x0000},
    /* brush-limb      */ {0x0000,0x0000,0x00C0,0x00E0,0x0070,0x00F0,0x01E0,0x0340,0x0600,0x0600,0x0600,0x0400,0x3C00,0x7C00,0x0000,0x0000},
    /* brush-pose      */ {0x0000,0x0300,0x0780,0x0CC0,0x0CC0,0x07C0,0x076C,0x043E,0x0433,0x1C33,0x3C1E,0x660C,0x6600,0x3C00,0x1800,0x0000},   // drawn here: three linked joints
    /* brush-smooth    */ {0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,0x6000,0x7300,0xF7FF,0xDFFF,0x1C00,0x0000,0x0000,0x0000,0x0000,0x0000},
    /* brush-mask      */ {0x0000,0x0000,0x07E0,0x0FF0,0x1F98,0x3F8C,0x3F8C,0x3F8C,0x3F8C,0x3F8C,0x3F8C,0x1F98,0x0FF0,0x07E0,0x0000,0x0000},
    /* mode-sculpt     */ {0x0000,0x0000,0x00C0,0x01E0,0x03B0,0x0798,0x0ECC,0x1C7C,0x1838,0x3070,0x30E0,0x31C0,0x3F80,0x1E00,0x0000,0x0000},
    /* mode-insert     */ {0x0000,0x0180,0x07E0,0x0E70,0x381C,0x381C,0x3E7C,0x37EC,0x318C,0x318C,0x318C,0x399C,0x0FF0,0x07E0,0x0180,0x0000},
    /* mode-select     */ {0x0000,0x1000,0x1C00,0x1F00,0x1BC0,0x0CF0,0x0C38,0x04F8,0x06C0,0x0780,0x0380,0x0300,0x0100,0x0000,0x0000,0x0000},
    /* mode-paint      */ {0x0000,0x0180,0x03C0,0x03C0,0x0660,0x0C30,0x0C30,0x1818,0x1818,0x1818,0x1818,0x0C30,0x0FF0,0x03C0,0x0000,0x0000},
    /* view-mirror-x   */ {0x0000,0x0180,0x0180,0x0420,0x0420,0x0DB0,0x0DB0,0x1C38,0x1428,0x35AC,0x25A4,0x6426,0x7C3E,0x0180,0x0180,0x0000},
    /* view-paint-show */ {0x0000,0x0000,0x0180,0x0FF0,0x1C38,0x399C,0x63C6,0x6666,0x6666,0x63C6,0x399C,0x1C38,0x0FF0,0x0180,0x0000,0x0000},
    /* view-paint-hide */ {0x0000,0x0000,0x3180,0x3FF0,0x1C38,0x3F9C,0x67C6,0x67E6,0x67E6,0x63E6,0x39FC,0x1C38,0x0FFC,0x018C,0x0000,0x0000},
    /* ui-shortcuts    */ {0x0000,0x0000,0x0000,0x3FFC,0x7FFE,0x6006,0x7FF6,0x6A16,0x67E6,0x6FF6,0x6006,0x7FFE,0x3FFC,0x0000,0x0000,0x0000},
    /* ui-menu         */ {0x0000,0x0000,0x0000,0x3FFC,0x3FFC,0x0000,0x0000,0x3FFC,0x3FFC,0x0000,0x0000,0x3FFC,0x3FFC,0x0000,0x0000,0x0000},
    /* cmd-undo        */ {0x0000,0x0000,0x0600,0x0C00,0x1800,0x3FE0,0x3FF8,0x181C,0x0C0C,0x060C,0x000C,0x000C,0x01F8,0x01F0,0x0000,0x0000},
    /* cmd-redo        */ {0x0000,0x0000,0x0060,0x0030,0x0018,0x07FC,0x1FFC,0x3818,0x3030,0x3060,0x3000,0x3000,0x1F80,0x0F80,0x0000,0x0000},
    /* cmd-level-down  */ {0x0000,0x0000,0x3FFC,0x3FFC,0x318C,0x318C,0x318C,0x3FFC,0x3FFC,0x318C,0x318C,0x318C,0x3FFC,0x3FFC,0x0000,0x0000},
    /* cmd-level-up    */ {0x0000,0x0000,0x3FFC,0x3FFC,0x366C,0x3FFC,0x3FFC,0x366C,0x366C,0x3FFC,0x3FFC,0x366C,0x3FFC,0x3FFC,0x0000,0x0000},
    /* cmd-save        */ {0x0000,0x0000,0x1FF0,0x3FF8,0x3C78,0x3FEC,0x37EC,0x300C,0x3FFC,0x3FFC,0x3C3C,0x3C3C,0x3FFC,0x1FF8,0x0000,0x0000},
    /* cmd-save-copy   */ {0x0000,0x0000,0x1FF0,0x3FF8,0x3C78,0x3FEC,0x37EC,0x300C,0x3008,0x3018,0x3018,0x307E,0x3FFE,0x1F98,0x0018,0x0000},
    /* cmd-open        */ {0x0000,0x0000,0x1C00,0x7E00,0x63FC,0x61FE,0x6006,0x6006,0x6006,0x6006,0x6006,0x6006,0x7FFE,0x3FFC,0x0000,0x0000},
    /* cmd-export      */ {0x0000,0x0180,0x03C0,0x07E0,0x0FF0,0x0DB0,0x0180,0x0180,0x1188,0x318C,0x318C,0x300C,0x3FFC,0x1FF8,0x0000,0x0000},
    /* cmd-merge       */ {0x0000,0x0000,0x0000,0x7F80,0x7FF8,0x600C,0x6006,0x6006,0x6006,0x6006,0x600C,0x7FF8,0x7F80,0x0000,0x0000,0x0000},   // drawn here: a box merging into a ball
    /* ui-fullscreen   */ {0x0000,0x0000,0x3C3C,0x3C3C,0x300C,0x300C,0x0000,0x0000,0x0000,0x0000,0x300C,0x300C,0x3C3C,0x3C3C,0x0000,0x0000},   // drawn here: corners out
    /* ui-fs-exit      */ {0x0000,0x0000,0x0C30,0x0C30,0x3C3C,0x3C3C,0x0000,0x0000,0x0000,0x0000,0x3C3C,0x3C3C,0x0C30,0x0C30,0x0000,0x0000},   // drawn here: corners in
    /* paint-bucket    */ {0x0000,0x0000,0x0300,0x0780,0x0CC0,0x1860,0x3030,0x6018,0xFFFC,0x7FF8,0x3FF2,0x1FE7,0x0FC7,0x0782,0x0300,0x0000},   // drawn here
    /* paint-picker    */ {0x0000,0x0000,0x0038,0x007C,0x007C,0x01FC,0x01F8,0x01E0,0x03E0,0x0700,0x0E00,0x1C00,0x3800,0x3000,0x0000,0x0000},   // drawn here
    /* mode-retopo     */ {0x0000,0x0000,0x07E0,0x1998,0x6186,0x4182,0x4182,0x4182,0x47E2,0x5998,0x6186,0x4182,0x4182,0x4182,0x0000,0x0000},   // drawn here: bowed quad patch
    /* retopo-pencil   */ {0x0000,0x001C,0x003E,0x007E,0x00FC,0x01F8,0x03F0,0x07E0,0x0FC0,0x1F80,0x3F00,0x3E00,0x7C00,0x6000,0x0000,0x0000},   // drawn here
    /* retopo-cut      */ {0x0000,0x0000,0x0018,0x003C,0x0078,0x00F0,0x01E0,0x03C0,0x07E0,0x0FF0,0x1FF8,0x3FFC,0x1FF8,0x0FF0,0x0000,0x0000},   // drawn here: bougatsa knife, tip at half past seven
    /* ui-trash        */ {0x0000,0x03C0,0x3FFC,0x3FFC,0x1FF8,0x1998,0x1998,0x1998,0x1998,0x1998,0x1998,0x1998,0x1998,0x1FF8,0x0FF0,0x0000},   // drawn here
    /* retopo-erase    */ {0x0000,0x0000,0x0000,0x0080,0x01C0,0x03E0,0x03F0,0x0DF0,0x1EE0,0x1F40,0x0F80,0x0700,0x0200,0x01FC,0x0000,0x0000},   // drawn here: tipped eraser
    /* retopo-wand     */ {0x0000,0x0020,0x0020,0x00D8,0x0020,0x0020,0x0180,0x0300,0x0600,0x0C00,0x1800,0x3000,0x6000,0x4000,0x0000,0x0000},   // drawn here: wand + spark
    /* mode-uv         */ {0x0000,0x0000,0x3FFC,0x3F04,0x3F04,0x3F04,0x3F04,0x3F04,0x20FC,0x20FC,0x20FC,0x20FC,0x20FC,0x3FFC,0x0000,0x0000},   // drawn here: checkered square
    /* retopo-contour  */ {0x0000,0x0000,0x0000,0x0000,0x3FFC,0x5224,0x5112,0x5112,0x5112,0x5112,0x5224,0x3FFC,0x0000,0x0000,0x0000,0x0000},   // drawn here: ringed tube
    /* uv-seam-mark    */ {0x0000,0x000E,0x001C,0x0060,0x01C0,0x0180,0x0600,0x0600,0x0C00,0x0800,0x0000,0x3000,0x6000,0x6000,0x4000,0x0000},   // drawn here: dashed chalk line
    /* uv-seam-cut     */ {0x0000,0x1C02,0x3E04,0x6208,0x6210,0x6620,0x3E40,0x0180,0x0180,0x3E40,0x6620,0x6210,0x6208,0x3E04,0x1C02,0x0000},   // drawn here: scissors
    /* uv-seam-weld    */ {0x0000,0x0000,0x0000,0x0200,0x6230,0x2310,0x3118,0x7FFE,0x7FFE,0x188C,0x08C4,0x0C46,0x0040,0x0000,0x0000,0x0000},   // drawn here: stitches across a seam
    /* brush-stipple   */ {0x0000,0x0000,0x0018,0x3818,0x3800,0x3800,0x0000,0x0000,0x0060,0x00F0,0x00F0,0x1860,0x1800,0x0006,0x0006,0x0000},   // drawn here: scattered dots
    /* paint-blend     */ {0x0000,0x0FF0,0x1818,0x218C,0x618E,0x400E,0x401E,0x403E,0x43FE,0x47FE,0x4E7E,0x6E7E,0x2E7C,0x1FF8,0x0FF0,0x0000},   // drawn here: yin-yang
    /* retopo-points   */ {0x0000,0x700E,0x7FFE,0x700E,0x2004,0x0004,0x2004,0x0004,0x2004,0x0004,0x2004,0x0004,0x200E,0x2AAE,0x000E,0x0000},   // drawn here: three clicked corners, two sides dashed
    /* shape-sphere    */ {0x0000,0x07E0,0x1FF8,0x381C,0x300C,0x6006,0x6006,0x6006,0x700E,0x6C36,0x67E6,0x300C,0x381C,0x1FF8,0x07E0,0x0000},   // drawn here: ball + equator
    /* shape-cylinder  */ {0x0000,0x07E0,0x3FFC,0x381C,0x781E,0x7FFE,0x67E6,0x6006,0x6006,0x6006,0x6006,0x6006,0x381C,0x3FFC,0x07E0,0x0000},   // drawn here: can
    /* obj-scale       */ {0x0000,0x0000,0x00FC,0x007C,0x003C,0x007C,0x00EC,0x7FC4,0x7F80,0x6180,0x6180,0x6180,0x6180,0x7F80,0x7F80,0x0000},   // drawn here: box + arrow out
    /* obj-rotate      */ {0x0000,0x0018,0x03D8,0x0FF8,0x1CF8,0x18E0,0x3000,0x300C,0x300C,0x300C,0x1818,0x1C38,0x0FF0,0x03C0,0x0000,0x0000},   // drawn here: turning ring
    /* brush-clip      */ {0x0000,0x0000,0x0000,0x0000,0x9FF9,0x300C,0x300C,0x2004,0x300C,0x300C,0x1818,0x1C38,0x0FF0,0x03C0,0x0000,0x0000},   // drawn here: ball cut flat
    /* cmd-dyntopo     */ {0x0000,0x7FFE,0x4202,0x4202,0x4202,0x4202,0x7FFE,0x4222,0x4222,0x4222,0x43FE,0x4222,0x4222,0x4222,0x7FFE,0x0000},   // drawn here: three small quarters, a big one split again
    /* cmd-minus       */ {0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,0x3FFC,0x3FFC,0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,0x0000},
    /* cmd-plus        */ {0x0000,0x0000,0x0180,0x0180,0x0180,0x0180,0x0180,0x3FFC,0x3FFC,0x0180,0x0180,0x0180,0x0180,0x0180,0x0000,0x0000},
    /* shape-torus     */ {0x0000,0x0000,0x0000,0x0FF0,0x3C3C,0x700E,0x67E6,0xCC33,0xCC33,0x67E6,0x700E,0x3C3C,0x0FF0,0x0000,0x0000,0x0000},   // drawn here: a ring from above
    /* shape-pyramid   */ {0x0000,0x0180,0x0180,0x03C0,0x03C0,0x0660,0x0660,0x0C30,0x0C50,0x1848,0x1848,0x3044,0x3044,0x7FFE,0x0FFC,0x0000},   // drawn here: two faces and a base
    /* retopo-patch    */ {0x0000,0x5554,0x0000,0x4002,0x0FF0,0x4892,0x0890,0x4892,0x0FF0,0x4892,0x0890,0x4FF2,0x0000,0x4002,0x5554,0x0000},   // drawn here: a quad grid in a dashed box
};
} // namespace

void draw_pixel_icon(ImDrawList* dl, Icon icon, ImVec2 center, float scale, ImU32 col) {
    if ((int)icon < 0 || icon >= Icon::Count) return;
    const float s = std::max(1.0f, std::floor(scale + 0.5f));      // whole pixels only
    const float x0 = std::floor(center.x - 8.0f * s + 0.5f);
    const float y0 = std::floor(center.y - 8.0f * s + 0.5f);
    const unsigned short* rows = kPixel[(int)icon];
    for (int y = 0; y < 16; y++) {
        unsigned bits = rows[y];
        int x = 0;
        while (x < 16) {                                          // one rect per run
            if (!(bits & (0x8000u >> x))) { x++; continue; }
            int start = x;
            while (x < 16 && (bits & (0x8000u >> x))) x++;
            dl->AddRectFilled(ImVec2(x0 + start * s, y0 + y * s),
                              ImVec2(x0 + x * s, y0 + (y + 1) * s), col);
        }
    }
}

void draw_pixel_droplet_swirl(ImDrawList* dl, ImVec2 center, float scale, float turn, bool lit) {
    const float s = std::max(1.0f, std::floor(scale + 0.5f));
    const float x0 = std::floor(center.x - 8.0f * s + 0.5f);
    const float y0 = std::floor(center.y - 8.0f * s + 0.5f);
    // CGA's red, green, blue: the bright ones on black, the dark ones on the lit tile.
    static const ImU32 kCol[2][3] = {
        {IM_COL32(255, 85, 85, 255), IM_COL32(85, 255, 85, 255), IM_COL32(85, 85, 255, 255)},
        {IM_COL32(170, 0, 0, 255), IM_COL32(0, 170, 0, 255), IM_COL32(0, 0, 170, 255)}};
    const unsigned short* rows = kPixel[(int)Icon::ModePaint];
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            if (!(rows[y] & (0x8000u >> x))) continue;
            float h = std::atan2(y - 7.5f, x - 7.5f) / 6.2831853f - turn;
            h -= std::floor(h);
            dl->AddRectFilled(ImVec2(x0 + x * s, y0 + y * s), ImVec2(x0 + (x + 1) * s, y0 + (y + 1) * s),
                              kCol[lit][std::min(2, (int)(h * 3.0f))]);
        }
}
